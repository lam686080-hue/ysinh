#include "esp01.h"
#include <stdio.h>
#include <string.h>

/* Bo dem vong nhan UART1 tu ESP-01 */
#define RING_BUF_SIZE 1024
static volatile uint8_t ring_buf[RING_BUF_SIZE];
static volatile uint16_t rx_head = 0;
static volatile uint16_t rx_tail = 0;

static char wifi_ssid[36] = ESP01_DEFAULT_SSID;
static char wifi_pass[36] = ESP01_DEFAULT_PASS;
static char status_str[24] = "WIFI: TIM MANG";

/* Bo dem luu mau song 25Hz truoc khi dong goi JSON */
#define WAVE_BATCH_SIZE 32
static int16_t wave_batch[WAVE_BATCH_SIZE];
static volatile uint8_t wave_wr = 0;
static uint8_t wave_rd = 0;
static int16_t last_wave_sample = 0;
static bool has_new_sample = false;

void ESP01_AddWaveSample(int16_t sample)
{
    uint8_t next_wr = (wave_wr + 1) % WAVE_BATCH_SIZE;
    if (next_wr == wave_rd) {
        wave_rd = (wave_rd + 1) % WAVE_BATCH_SIZE;
    }
    wave_batch[wave_wr] = sample;
    wave_wr = next_wr;
    last_wave_sample = sample;
    has_new_sample = true;
}

/* Cac trang thai ket noi AT va truyen MQTT */
typedef enum {
    ST_UNINIT = 0,
    ST_ESCAPE_SILENCE_1,
    ST_ESCAPE_SILENCE_2,
    ST_CMD_ATE0,
    ST_CMD_CIPMODE0,
    ST_CMD_CIPSERVER0,
    ST_CMD_CIPCLOSE,
    ST_CMD_CIPMUX0,
    ST_CMD_CWMODE1,
    ST_WAIT_CWMODE1,
    ST_CHECK_WIFI_SEND,
    ST_CHECK_WIFI_WAIT,
    ST_WIFI_JOIN_SEND,
    ST_WIFI_JOIN_WAIT,
    ST_TCP_CIPMODE1_SEND,
    ST_TCP_CIPMODE1_WAIT,
    ST_TCP_CONNECT_SEND,
    ST_TCP_CONNECT_WAIT,
    ST_CIPSEND_ENTER,
    ST_CIPSEND_WAIT_GT,
    ST_MQTT_CONN_SEND,
    ST_MQTT_CONN_WAIT,
    ST_MQTT_ONLINE,
    ST_RETRY_COOLDOWN
} mqtt_fsm_state_t;

static volatile mqtt_fsm_state_t fsm_state = ST_UNINIT;
static uint32_t state_tick = 0;
static uint32_t last_pub_tick = 0;
static uint32_t last_ping_tick = 0;
static uint32_t last_pong_tick = 0;

static char at_rx_buf[512];
static uint16_t at_rx_len = 0;
static uint8_t win4[4] = {0, 0, 0, 0};
static char online_ascii_win[32];
static uint8_t online_ascii_len = 0;

/* Ngat nhan UART1 */
void USART1_IRQHandler(void)
{
    uint32_t sr = USART1->SR;
    uint32_t dr = USART1->DR;

    if (sr & (USART_SR_RXNE | USART_SR_ORE)) {
        uint8_t b = (uint8_t)(dr & 0xFF);
        uint16_t next_head = (rx_head + 1) % RING_BUF_SIZE;
        if (next_head != rx_tail) {
            ring_buf[rx_head] = b;
            rx_head = next_head;
        }
    }
}

static void UART1_SetBaud(uint32_t baudrate)
{
    uint32_t pclk2 = HAL_RCC_GetPCLK2Freq();
    uint32_t usartdiv = (25u * pclk2) / (4u * baudrate);
    uint32_t mantissa = usartdiv / 100u;
    uint32_t fraction = ((usartdiv - (mantissa * 100u)) * 16u + 50u) / 100u;
    if (fraction >= 16u) {
        mantissa += 1u;
        fraction -= 16u;
    }
    USART1->BRR = (mantissa << 4) | (fraction & 0x0Fu);
}

static void ESP01_SendByte(uint8_t b)
{
    while (!(USART1->SR & USART_SR_TXE));
    USART1->DR = b;
}

static void ESP01_SendBytes(const uint8_t *buf, uint16_t len)
{
    for (uint16_t i = 0; i < len; i++) {
        ESP01_SendByte(buf[i]);
    }
}

static void ESP01_SendString(const char *str)
{
    if (str == NULL) return;
    while (*str) {
        ESP01_SendByte((uint8_t)(*str++));
    }
}

static void ESP01_ClearRxState(void)
{
    __disable_irq();
    rx_head = 0;
    rx_tail = 0;
    __enable_irq();
    at_rx_len = 0;
    at_rx_buf[0] = '\0';
    memset(win4, 0, sizeof(win4));
    online_ascii_len = 0;
    online_ascii_win[0] = '\0';
}

static void ESP01_PumpAtText(void)
{
    while (rx_tail != rx_head) {
        uint8_t b = ring_buf[rx_tail];
        rx_tail = (rx_tail + 1) % RING_BUF_SIZE;
        if (b == 0x00) continue;

        if (at_rx_len < sizeof(at_rx_buf) - 1) {
            at_rx_buf[at_rx_len++] = (char)b;
            at_rx_buf[at_rx_len] = '\0';
        } else {
            memmove(at_rx_buf, at_rx_buf + 256, sizeof(at_rx_buf) - 257);
            at_rx_len = sizeof(at_rx_buf) - 257;
            at_rx_buf[at_rx_len++] = (char)b;
            at_rx_buf[at_rx_len] = '\0';
        }
    }
}

static void ESP01_SetStatus(const char *s)
{
    if (strcmp(status_str, s) != 0) {
        snprintf(status_str, sizeof(status_str), "%s", s);
    }
}

/* Tao goi tin MQTT CONNECT (v3.1.1) */
static uint16_t MQTT_BuildConnectPacket(uint8_t *pkt, uint16_t keepalive_sec)
{
    char client_id[28];
    uint32_t id_num = (*(volatile uint32_t *)0x1FFFF7E8UL) & 0xFFFFUL;
    snprintf(client_id, sizeof(client_id), "stm32_ysinh_%04lX", (unsigned long)id_num);
    uint16_t cid_len = (uint16_t)strlen(client_id);

    uint16_t rem_len = 10u + 2u + cid_len;
    uint16_t idx = 0;

    pkt[idx++] = 0x10;
    pkt[idx++] = (uint8_t)rem_len;

    pkt[idx++] = 0x00;
    pkt[idx++] = 0x04;
    pkt[idx++] = 'M';
    pkt[idx++] = 'Q';
    pkt[idx++] = 'T';
    pkt[idx++] = 'T';
    pkt[idx++] = 0x04;
    pkt[idx++] = 0x02;
    pkt[idx++] = (uint8_t)((keepalive_sec >> 8) & 0xFF);
    pkt[idx++] = (uint8_t)(keepalive_sec & 0xFF);

    pkt[idx++] = (uint8_t)((cid_len >> 8) & 0xFF);
    pkt[idx++] = (uint8_t)(cid_len & 0xFF);
    memcpy(&pkt[idx], client_id, cid_len);
    idx += cid_len;

    return idx;
}

/* Tao goi tin MQTT PUBLISH (QoS 0) */
static uint16_t MQTT_BuildPublishPacket(uint8_t *pkt, const char *topic, const char *payload, uint16_t payload_len)
{
    uint16_t topic_len = (uint16_t)strlen(topic);
    uint32_t rem_len = 2u + (uint32_t)topic_len + (uint32_t)payload_len;
    uint16_t idx = 0;

    pkt[idx++] = 0x30;
    do {
        uint8_t encoded = (uint8_t)(rem_len % 128u);
        rem_len /= 128u;
        if (rem_len > 0) {
            encoded |= 0x80u;
        }
        pkt[idx++] = encoded;
    } while (rem_len > 0);

    pkt[idx++] = (uint8_t)((topic_len >> 8) & 0xFF);
    pkt[idx++] = (uint8_t)(topic_len & 0xFF);
    memcpy(&pkt[idx], topic, topic_len);
    idx += topic_len;

    memcpy(&pkt[idx], payload, payload_len);
    idx += payload_len;

    return idx;
}

static void ESP01_StepStateMachine(uint8_t bpm, uint8_t spo2, uint8_t finger, bool allow_publish)
{
    uint32_t now = HAL_GetTick();

    switch (fsm_state) {
    case ST_UNINIT:
        break;

    case ST_ESCAPE_SILENCE_1:
        if (now - state_tick >= 300u) {
            ESP01_SendString("+++");
            state_tick = now;
            fsm_state = ST_ESCAPE_SILENCE_2;
        }
        break;

    case ST_ESCAPE_SILENCE_2:
        if (now - state_tick >= 1100u) {
            ESP01_ClearRxState();
            ESP01_SendString("AT\r\n");
            state_tick = now;
            fsm_state = ST_CMD_ATE0;
        }
        break;

    case ST_CMD_ATE0:
        if (now - state_tick >= 200u) {
            ESP01_ClearRxState();
            ESP01_SendString("ATE0\r\n");
            state_tick = now;
            fsm_state = ST_CMD_CIPMODE0;
        }
        break;

    case ST_CMD_CIPMODE0:
        if (now - state_tick >= 220u) {
            ESP01_ClearRxState();
            ESP01_SendString("AT+CIPMODE=0\r\n");
            state_tick = now;
            fsm_state = ST_CMD_CIPSERVER0;
        }
        break;

    case ST_CMD_CIPSERVER0:
        if (now - state_tick >= 250u) {
            ESP01_ClearRxState();
            ESP01_SendString("AT+CIPSERVER=0\r\n");
            state_tick = now;
            fsm_state = ST_CMD_CIPCLOSE;
        }
        break;

    case ST_CMD_CIPCLOSE:
        if (now - state_tick >= 300u) {
            ESP01_ClearRxState();
            ESP01_SendString("AT+CIPCLOSE\r\n");
            state_tick = now;
            fsm_state = ST_CMD_CIPMUX0;
        }
        break;

    case ST_CMD_CIPMUX0:
        if (now - state_tick >= 250u) {
            ESP01_ClearRxState();
            ESP01_SendString("AT+CIPMUX=0\r\n");
            state_tick = now;
            fsm_state = ST_CMD_CWMODE1;
        }
        break;

    case ST_CMD_CWMODE1:
        if (now - state_tick >= 300u) {
            ESP01_ClearRxState();
            ESP01_SendString("AT+CWMODE=1\r\n");
            state_tick = now;
            fsm_state = ST_WAIT_CWMODE1;
        }
        break;

    case ST_WAIT_CWMODE1:
        ESP01_PumpAtText();
        if ((strstr(at_rx_buf, "OK") != NULL && (now - state_tick >= 350u)) ||
            (now - state_tick >= 700u)) {
            ESP01_SendString("AT+CWDHCP=1,1\r\n");
            state_tick = now;
            fsm_state = ST_CHECK_WIFI_SEND;
        }
        break;

    case ST_CHECK_WIFI_SEND:
        if (now - state_tick >= 250u) {
            ESP01_ClearRxState();
            ESP01_SendString("AT+CWJAP?\r\n");
            state_tick = now;
            fsm_state = ST_CHECK_WIFI_WAIT;
        }
        break;

    case ST_CHECK_WIFI_WAIT:
        ESP01_PumpAtText();
        if (strstr(at_rx_buf, wifi_ssid) != NULL && strstr(at_rx_buf, "OK") != NULL) {
            ESP01_SetStatus("MQTT: KET NOI");
            state_tick = now;
            fsm_state = ST_TCP_CIPMODE1_SEND;
        } else if (strstr(at_rx_buf, "No AP") != NULL ||
                   strstr(at_rx_buf, "OK") != NULL ||
                   (now - state_tick >= 500u)) {
            fsm_state = ST_WIFI_JOIN_SEND;
        }
        break;

    case ST_WIFI_JOIN_SEND: {
        ESP01_SetStatus("WIFI: TIM MANG");
        ESP01_ClearRxState();
        char cmd[112];
        snprintf(cmd, sizeof(cmd), "AT+CWJAP=\"%s\",\"%s\"\r\n", wifi_ssid, wifi_pass);
        ESP01_SendString(cmd);
        state_tick = now;
        fsm_state = ST_WIFI_JOIN_WAIT;
        break;
    }

    case ST_WIFI_JOIN_WAIT:
        ESP01_PumpAtText();
        if (strstr(at_rx_buf, "OK") != NULL &&
            (strstr(at_rx_buf, "GOT IP") != NULL || strstr(at_rx_buf, "CONNECTED") != NULL)) {
            ESP01_SetStatus("MQTT: KET NOI");
            state_tick = now;
            fsm_state = ST_TCP_CIPMODE1_SEND;
        } else if (strstr(at_rx_buf, "FAIL") != NULL ||
                   strstr(at_rx_buf, "ERROR") != NULL ||
                   (now - state_tick >= 15000u)) {
            state_tick = now;
            fsm_state = ST_RETRY_COOLDOWN;
        }
        break;

    case ST_TCP_CIPMODE1_SEND:
        if (now - state_tick >= 250u) {
            ESP01_ClearRxState();
            ESP01_SendString("AT+CIPMODE=1\r\n");
            state_tick = now;
            fsm_state = ST_TCP_CIPMODE1_WAIT;
        }
        break;

    case ST_TCP_CIPMODE1_WAIT:
        ESP01_PumpAtText();
        if (strstr(at_rx_buf, "OK") != NULL || (now - state_tick >= 400u)) {
            state_tick = now;
            fsm_state = ST_TCP_CONNECT_SEND;
        }
        break;

    case ST_TCP_CONNECT_SEND:
        if (now - state_tick >= 150u) {
            ESP01_ClearRxState();
            char cmd[96];
            snprintf(cmd, sizeof(cmd), "AT+CIPSTART=\"TCP\",\"%s\",%u\r\n",
                     MQTT_BROKER_HOST, (unsigned)MQTT_BROKER_PORT);
            ESP01_SendString(cmd);
            state_tick = now;
            fsm_state = ST_TCP_CONNECT_WAIT;
        }
        break;

    case ST_TCP_CONNECT_WAIT:
        ESP01_PumpAtText();
        if (strstr(at_rx_buf, "CONNECT") != NULL) {
            state_tick = now;
            fsm_state = ST_CIPSEND_ENTER;
        } else if (strstr(at_rx_buf, "ERROR") != NULL ||
                   strstr(at_rx_buf, "CLOSED") != NULL ||
                   strstr(at_rx_buf, "DNS Fail") != NULL ||
                   (now - state_tick >= 8000u)) {
            state_tick = now;
            fsm_state = ST_RETRY_COOLDOWN;
        }
        break;

    case ST_CIPSEND_ENTER:
        if (now - state_tick >= 120u) {
            ESP01_ClearRxState();
            ESP01_SendString("AT+CIPSEND\r\n");
            state_tick = now;
            fsm_state = ST_CIPSEND_WAIT_GT;
        }
        break;

    case ST_CIPSEND_WAIT_GT:
        ESP01_PumpAtText();
        if (strchr(at_rx_buf, '>') != NULL) {
            state_tick = now;
            fsm_state = ST_MQTT_CONN_SEND;
        } else if (strstr(at_rx_buf, "ERROR") != NULL || (now - state_tick >= 2500u)) {
            state_tick = now;
            fsm_state = ST_ESCAPE_SILENCE_1;
        }
        break;

    case ST_MQTT_CONN_SEND:
        if (now - state_tick >= 80u) {
            ESP01_ClearRxState();
            uint8_t conn_pkt[48];
            uint16_t pkt_len = MQTT_BuildConnectPacket(conn_pkt, 60u);
            ESP01_SendBytes(conn_pkt, pkt_len);
            state_tick = now;
            fsm_state = ST_MQTT_CONN_WAIT;
        }
        break;

    case ST_MQTT_CONN_WAIT:
        while (rx_tail != rx_head) {
            uint8_t b = ring_buf[rx_tail];
            rx_tail = (rx_tail + 1) % RING_BUF_SIZE;
            win4[0] = win4[1];
            win4[1] = win4[2];
            win4[2] = win4[3];
            win4[3] = b;
            /* Phan hoi CONNACK hop le: 0x20 0x02 0x00 0x00 */
            if (win4[0] == 0x20u && win4[1] == 0x02u && win4[2] == 0x00u && win4[3] == 0x00u) {
                ESP01_SetStatus("MQTT: ONLINE");
                last_pub_tick = now;
                last_ping_tick = now;
                last_pong_tick = now;
                online_ascii_len = 0;
                online_ascii_win[0] = '\0';
                wave_rd = wave_wr;
                fsm_state = ST_MQTT_ONLINE;
                return;
            }
        }
        if (now - state_tick >= 5000u) {
            state_tick = now;
            fsm_state = ST_ESCAPE_SILENCE_1;
        }
        break;

    case ST_MQTT_ONLINE: {
        while (rx_tail != rx_head) {
            uint8_t b = ring_buf[rx_tail];
            rx_tail = (rx_tail + 1) % RING_BUF_SIZE;

            win4[2] = win4[3];
            win4[3] = b;
            if (win4[2] == 0xD0u && win4[3] == 0x00u) {
                last_pong_tick = now;
            }

            if (b == '\r' || b == '\n') {
                online_ascii_len = 0;
                online_ascii_win[0] = '\0';
            } else if (b >= 32u && b <= 126u) {
                if (online_ascii_len < sizeof(online_ascii_win) - 1) {
                    online_ascii_win[online_ascii_len++] = (char)b;
                    online_ascii_win[online_ascii_len] = '\0';
                } else {
                    memmove(online_ascii_win, online_ascii_win + 16, sizeof(online_ascii_win) - 17);
                    online_ascii_len = sizeof(online_ascii_win) - 17;
                    online_ascii_win[online_ascii_len++] = (char)b;
                    online_ascii_win[online_ascii_len] = '\0';
                }
                if (strstr(online_ascii_win, "CLOSED") != NULL ||
                    strstr(online_ascii_win, "DISCONNECT") != NULL) {
                    ESP01_SetStatus("MQTT: MAT MANG");
                    state_tick = now;
                    fsm_state = ST_ESCAPE_SILENCE_1;
                    return;
                }
            }
        }

        if ((now - last_ping_tick >= 15000u) && (now - last_pub_tick >= 35u) && (now - last_pub_tick < 95u)) {
            last_ping_tick = now;
            const uint8_t ping_pkt[2] = { 0xC0u, 0x00u };
            ESP01_SendBytes(ping_pkt, 2u);
        }
        if (now - last_pong_tick >= 45000u) {
            ESP01_SetStatus("MQTT: KET NOI");
            state_tick = now;
            fsm_state = ST_ESCAPE_SILENCE_1;
            return;
        }

        /* Gui du lieu JSON len topic moi 120ms */
        if (allow_publish && (now - last_pub_tick >= 120u)) {
            last_pub_tick = now;

            int16_t samples[8];
            uint8_t n_samples = 0;
            while (wave_rd != wave_wr && n_samples < 8u) {
                samples[n_samples++] = wave_batch[wave_rd];
                wave_rd = (wave_rd + 1) % WAVE_BATCH_SIZE;
            }
            if (n_samples == 0 && has_new_sample) {
                samples[0] = last_wave_sample;
                n_samples = 1;
                has_new_sample = false;
            }
            if (n_samples == 0) {
                break;
            }

            char json[220];
            int pos = snprintf(json, sizeof(json), "{\"b\":%u,\"s\":%u,\"f\":%u,\"w\":[",
                               bpm, spo2, finger);
            for (uint8_t i = 0; i < n_samples; i++) {
                if (i > 0) json[pos++] = ',';
                pos += snprintf(json + pos, sizeof(json) - (size_t)pos, "%d", (int)samples[i]);
            }
            json[pos++] = ']';
            json[pos++] = '}';
            json[pos] = '\0';

            uint8_t pub_pkt[260];
            uint16_t pkt_len = MQTT_BuildPublishPacket(pub_pkt, MQTT_PUB_TOPIC, json, (uint16_t)pos);
            ESP01_SendBytes(pub_pkt, pkt_len);
        }
        break;
    }

    case ST_RETRY_COOLDOWN:
        if (now - state_tick >= 2500u) {
            state_tick = now;
            fsm_state = ST_ESCAPE_SILENCE_1;
        }
        break;
    }
}

bool ESP01_InitWiFi(const char *ssid, const char *pass)
{
    if (ssid != NULL && ssid[0] != '\0') {
        snprintf(wifi_ssid, sizeof(wifi_ssid), "%s", ssid);
    }
    if (pass != NULL && pass[0] != '\0') {
        snprintf(wifi_pass, sizeof(wifi_pass), "%s", pass);
    }

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_USART1_CLK_ENABLE();

    /* PA9: TX (AF Push-Pull), PA10: RX (Input Pull-up) */
    GPIOA->CRH &= ~(0x0Fu << 4);
    GPIOA->CRH |= (0x0Bu << 4);

    GPIOA->CRH &= ~(0x0Fu << 8);
    GPIOA->CRH |= (0x08u << 8);
    GPIOA->ODR |= (1u << 10);

    UART1_SetBaud(115200u);
    USART1->CR1 = USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE | USART_CR1_UE;

    NVIC_SetPriority(USART1_IRQn, 0);
    NVIC_EnableIRQ(USART1_IRQn);

    HAL_Delay(600);

    ESP01_ClearRxState();
    ESP01_SetStatus("WIFI: TIM MANG");
    state_tick = HAL_GetTick();
    fsm_state = ST_ESCAPE_SILENCE_1;

    uint32_t t_boot = HAL_GetTick();
    while ((fsm_state != ST_MQTT_ONLINE) && (HAL_GetTick() - t_boot < 8500u)) {
        ESP01_StepStateMachine(0, 0, 0, false);
        HAL_Delay(10);
    }

    return (fsm_state == ST_MQTT_ONLINE);
}

void ESP01_ProcessMQTT(uint8_t bpm, uint8_t spo2, uint8_t finger)
{
    if (fsm_state == ST_UNINIT) return;
    ESP01_StepStateMachine(bpm, spo2, finger, true);
}

const char* ESP01_GetStatus(void)
{
    return status_str;
}

bool ESP01_IsReady(void)
{
    return (fsm_state == ST_MQTT_ONLINE);
}
