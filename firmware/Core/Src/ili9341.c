#include "main.h"
#include "ili9341.h"
#include <stdlib.h>

#define DMA_BUFFER_SIZE 1024 /* 1024 bytes = 512 RGB565 pixels */

static volatile bool is_dma_busy = false;
static uint8_t dma_buf[DMA_BUFFER_SIZE];

/* -------------------------------------------------------------------------- */
/* Static helpers                                                             */
/* -------------------------------------------------------------------------- */

static inline void SPI1_SendByteFast(uint8_t b)
{
    uint32_t t = 10000u;
    while (!(SPI1->SR & SPI_SR_TXE) && --t);
    *((__IO uint8_t *)&SPI1->DR) = b;
}

static inline void SPI1_WaitIdleFast(void)
{
    uint32_t t = 10000u;
    while (!(SPI1->SR & SPI_SR_TXE) && --t);
    t = 10000u;
    while ((SPI1->SR & SPI_SR_BSY) && --t);
    (void)SPI1->DR;
    (void)SPI1->SR;
}

static inline void ILI9341_DrawPixelFastUnlocked(uint16_t x, uint16_t y, uint8_t c_hi, uint8_t c_lo)
{
    if ((x >= ILI9341_WIDTH) || (y >= ILI9341_HEIGHT)) return;

    TFT_DC_CMD();
    SPI1_SendByteFast(0x2A);
    SPI1_WaitIdleFast();

    TFT_DC_DATA();
    SPI1_SendByteFast((uint8_t)(x >> 8));
    SPI1_SendByteFast((uint8_t)(x & 0xFF));
    SPI1_SendByteFast((uint8_t)(x >> 8));
    SPI1_SendByteFast((uint8_t)(x & 0xFF));
    SPI1_WaitIdleFast();

    TFT_DC_CMD();
    SPI1_SendByteFast(0x2B);
    SPI1_WaitIdleFast();

    TFT_DC_DATA();
    SPI1_SendByteFast((uint8_t)(y >> 8));
    SPI1_SendByteFast((uint8_t)(y & 0xFF));
    SPI1_SendByteFast((uint8_t)(y >> 8));
    SPI1_SendByteFast((uint8_t)(y & 0xFF));
    SPI1_WaitIdleFast();

    TFT_DC_CMD();
    SPI1_SendByteFast(0x2C);
    SPI1_WaitIdleFast();

    TFT_DC_DATA();
    SPI1_SendByteFast(c_hi);
    SPI1_SendByteFast(c_lo);
    SPI1_WaitIdleFast();
}

static void ILI9341_Reset(void)
{
    ILI9341_Unselect(); /* Keep CS high during hardware reset pulse */
    TFT_RST_HIGH();
    HAL_Delay(5);
    TFT_RST_LOW();
    HAL_Delay(20);
    TFT_RST_HIGH();
    HAL_Delay(120);
}

static void ILI9341_WriteCommand(uint8_t cmd)
{
    ILI9341_WaitDMA();
    TFT_DC_CMD();
    HAL_SPI_Transmit(&ILI9341_SPI_PORT, &cmd, 1, 100);
}

static void ILI9341_WriteData(uint8_t *buff, size_t buff_size)
{
    ILI9341_WaitDMA();
    TFT_DC_DATA();
    HAL_SPI_Transmit(&ILI9341_SPI_PORT, buff, (uint16_t)buff_size, 100);
}

static void ILI9341_SetAddressWindow(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    ILI9341_WriteCommand(0x2A); /* Column address set (CASET) */
    {
        uint8_t data[] = { (uint8_t)(x0 >> 8), (uint8_t)(x0 & 0xFF), (uint8_t)(x1 >> 8), (uint8_t)(x1 & 0xFF) };
        ILI9341_WriteData(data, sizeof(data));
    }

    ILI9341_WriteCommand(0x2B); /* Row address set (RASET) */
    {
        uint8_t data[] = { (uint8_t)(y0 >> 8), (uint8_t)(y0 & 0xFF), (uint8_t)(y1 >> 8), (uint8_t)(y1 & 0xFF) };
        ILI9341_WriteData(data, sizeof(data));
    }

    ILI9341_WriteCommand(0x2C); /* Memory write (RAMWR) */
}

static void ILI9341_WriteChar(uint16_t x, uint16_t y, char ch, FontDef font, uint16_t color, uint16_t bgcolor)
{
    uint8_t uc = (uint8_t)ch;
    if (uc < 32u || uc > 126u) {
        return;
    }

    uint16_t total_pixels = (uint16_t)(font.width * font.height);
    if ((uint32_t)total_pixels * 2u > DMA_BUFFER_SIZE) return;

    ILI9341_SetAddressWindow(x, y, (uint16_t)(x + font.width - 1), (uint16_t)(y + font.height - 1));

    uint8_t c_msb = (uint8_t)(color >> 8), c_lsb = (uint8_t)(color & 0xFF);
    uint8_t bg_msb = (uint8_t)(bgcolor >> 8), bg_lsb = (uint8_t)(bgcolor & 0xFF);
    uint32_t pixel_idx = 0;

    for (uint32_t i = 0; i < font.height; i++) {
        uint32_t b = font.data[(uc - 32u) * font.height + i];
        for (uint32_t j = 0; j < font.width; j++) {
            if ((b << j) & 0x8000u) {
                dma_buf[pixel_idx++] = c_msb;
                dma_buf[pixel_idx++] = c_lsb;
            } else {
                dma_buf[pixel_idx++] = bg_msb;
                dma_buf[pixel_idx++] = bg_lsb;
            }
        }
    }

    TFT_DC_DATA();
    HAL_SPI_Transmit(&ILI9341_SPI_PORT, dma_buf, (uint16_t)pixel_idx, 100);
}

/* -------------------------------------------------------------------------- */
/* Public APIs & HAL callbacks                                                */
/* -------------------------------------------------------------------------- */

void ILI9341_Select(void)
{
    TFT_CS_LOW();
}

void ILI9341_Unselect(void)
{
    TFT_CS_HIGH();
}

void ILI9341_WaitDMA(void)
{
    uint32_t t0 = HAL_GetTick();
    while (is_dma_busy) {
        if (HAL_GetTick() - t0 >= 50u) {
            HAL_SPI_Abort(&ILI9341_SPI_PORT);
            is_dma_busy = false;
            break;
        }
    }
}

void HAL_SPI_TxCpltCallback(SPI_HandleTypeDef *hspi)
{
    if (hspi->Instance == SPI1) {
        is_dma_busy = false;
    }
}

void ILI9341_Init(void)
{
    ILI9341_Reset();
    ILI9341_Select();

    /* Software reset */
    ILI9341_WriteCommand(0x01);
    HAL_Delay(120);

    /* Power control A */
    ILI9341_WriteCommand(0xCB);
    {
        uint8_t data[] = { 0x39, 0x2C, 0x00, 0x34, 0x02 };
        ILI9341_WriteData(data, sizeof(data));
    }

    /* Power control B */
    ILI9341_WriteCommand(0xCF);
    {
        uint8_t data[] = { 0x00, 0xC1, 0x30 };
        ILI9341_WriteData(data, sizeof(data));
    }

    /* Driver timing control A */
    ILI9341_WriteCommand(0xE8);
    {
        uint8_t data[] = { 0x85, 0x00, 0x78 };
        ILI9341_WriteData(data, sizeof(data));
    }

    /* Driver timing control B */
    ILI9341_WriteCommand(0xEA);
    {
        uint8_t data[] = { 0x00, 0x00 };
        ILI9341_WriteData(data, sizeof(data));
    }

    /* Power-on sequence control */
    ILI9341_WriteCommand(0xED);
    {
        uint8_t data[] = { 0x64, 0x03, 0x12, 0x81 };
        ILI9341_WriteData(data, sizeof(data));
    }

    /* Pump ratio control */
    ILI9341_WriteCommand(0xF7);
    {
        uint8_t data[] = { 0x20 };
        ILI9341_WriteData(data, sizeof(data));
    }

    /* Power control VRH[5:0] */
    ILI9341_WriteCommand(0xC0);
    {
        uint8_t data[] = { 0x23 };
        ILI9341_WriteData(data, sizeof(data));
    }

    /* Power control SAP[2:0]; BT[3:0] */
    ILI9341_WriteCommand(0xC1);
    {
        uint8_t data[] = { 0x10 };
        ILI9341_WriteData(data, sizeof(data));
    }

    /* VCM control 1 & 2 */
    ILI9341_WriteCommand(0xC5);
    {
        uint8_t data[] = { 0x3E, 0x28 };
        ILI9341_WriteData(data, sizeof(data));
    }
    ILI9341_WriteCommand(0xC7);
    {
        uint8_t data[] = { 0x86 };
        ILI9341_WriteData(data, sizeof(data));
    }

    /* Memory access control & 16-bit RGB565 pixel format */
    ILI9341_WriteCommand(0x36);
    {
        uint8_t data[] = { 0x48 };
        ILI9341_WriteData(data, sizeof(data));
    }
    ILI9341_WriteCommand(0x3A);
    {
        uint8_t data[] = { 0x55 };
        ILI9341_WriteData(data, sizeof(data));
    }

    /* Frame rate & display function control */
    ILI9341_WriteCommand(0xB1);
    {
        uint8_t data[] = { 0x00, 0x18 };
        ILI9341_WriteData(data, sizeof(data));
    }
    ILI9341_WriteCommand(0xB6);
    {
        uint8_t data[] = { 0x08, 0x82, 0x27 };
        ILI9341_WriteData(data, sizeof(data));
    }

    /* Gamma curve configuration */
    ILI9341_WriteCommand(0xF2);
    {
        uint8_t data[] = { 0x00 };
        ILI9341_WriteData(data, sizeof(data));
    }
    ILI9341_WriteCommand(0x26);
    {
        uint8_t data[] = { 0x01 };
        ILI9341_WriteData(data, sizeof(data));
    }
    ILI9341_WriteCommand(0xE0);
    {
        uint8_t data[] = { 0x0F, 0x31, 0x2B, 0x0C, 0x0E, 0x08, 0x4E, 0xF1,
                           0x37, 0x07, 0x10, 0x03, 0x0E, 0x09, 0x00 };
        ILI9341_WriteData(data, sizeof(data));
    }
    ILI9341_WriteCommand(0xE1);
    {
        uint8_t data[] = { 0x00, 0x0E, 0x14, 0x03, 0x11, 0x07, 0x31, 0xC1,
                           0x48, 0x08, 0x0F, 0x0C, 0x31, 0x36, 0x0F };
        ILI9341_WriteData(data, sizeof(data));
    }

    /* Exit sleep & turn on display */
    ILI9341_WriteCommand(0x11);
    HAL_Delay(120);
    ILI9341_WriteCommand(0x29);

    /* Apply target screen rotation */
    ILI9341_WriteCommand(0x36);
    {
        uint8_t data[] = { ILI9341_ROTATION };
        ILI9341_WriteData(data, sizeof(data));
    }

    ILI9341_Unselect();
}

void ILI9341_FillRectangleDMA(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color)
{
    if (w == 0 || h == 0) return;
    if ((x >= ILI9341_WIDTH) || (y >= ILI9341_HEIGHT)) return;
    if ((x + w - 1) >= ILI9341_WIDTH) w = ILI9341_WIDTH - x;
    if ((y + h - 1) >= ILI9341_HEIGHT) h = ILI9341_HEIGHT - y;

    ILI9341_WaitDMA();
    ILI9341_Select();
    ILI9341_SetAddressWindow(x, y, x + w - 1, y + h - 1);

    uint32_t total_pixels = (uint32_t)w * h;
    uint8_t msb = (uint8_t)(color >> 8);
    uint8_t lsb = (uint8_t)(color & 0xFF);

    /* Pre-fill DMA staging buffer with target RGB565 color */
    uint32_t fill_bytes = (total_pixels * 2u < DMA_BUFFER_SIZE) ? (total_pixels * 2u) : DMA_BUFFER_SIZE;
    for (uint32_t i = 0; i < fill_bytes; i += 2) {
        dma_buf[i]     = msb;
        dma_buf[i + 1] = lsb;
    }

    TFT_DC_DATA();

    /* Stream pixel chunks over SPI1 DMA */
    while (total_pixels > 0) {
        uint32_t pixels_to_send = total_pixels;
        if (pixels_to_send > (DMA_BUFFER_SIZE / 2)) {
            pixels_to_send = DMA_BUFFER_SIZE / 2;
        }

        ILI9341_WaitDMA();
        is_dma_busy = true;

        if (HAL_SPI_Transmit_DMA(&ILI9341_SPI_PORT, dma_buf, (uint16_t)(pixels_to_send * 2u)) != HAL_OK) {
            is_dma_busy = false;
            HAL_SPI_Transmit(&ILI9341_SPI_PORT, dma_buf, (uint16_t)(pixels_to_send * 2u), 100);
        }

        total_pixels -= pixels_to_send;
    }

    ILI9341_WaitDMA();
    ILI9341_Unselect();
}

void ILI9341_FillScreen(uint16_t color)
{
    ILI9341_FillRectangleDMA(0, 0, ILI9341_WIDTH, ILI9341_HEIGHT, color);
}

void ILI9341_DrawPixel(uint16_t x, uint16_t y, uint16_t color)
{
    if ((x >= ILI9341_WIDTH) || (y >= ILI9341_HEIGHT)) return;
    ILI9341_WaitDMA();
    ILI9341_Select();
    ILI9341_DrawPixelFastUnlocked(x, y, (uint8_t)(color >> 8), (uint8_t)(color & 0xFF));
    ILI9341_Unselect();
}

void ILI9341_DrawLine(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1, uint16_t color)
{
    int16_t dx = abs((int)x1 - (int)x0), sx = x0 < x1 ? 1 : -1;
    int16_t dy = -abs((int)y1 - (int)y0), sy = y0 < y1 ? 1 : -1;
    int16_t err = dx + dy, e2;
    uint8_t c_hi = (uint8_t)(color >> 8);
    uint8_t c_lo = (uint8_t)(color & 0xFF);

    ILI9341_WaitDMA();
    ILI9341_Select();
    while (1) {
        ILI9341_DrawPixelFastUnlocked(x0, y0, c_hi, c_lo);
        if (x0 == x1 && y0 == y1) break;
        e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 = (uint16_t)((int)x0 + sx); }
        if (e2 <= dx) { err += dx; y0 = (uint16_t)((int)y0 + sy); }
    }
    ILI9341_Unselect();
}

void ILI9341_DrawText(const char *str, uint16_t x, uint16_t y, uint16_t color, uint16_t bgcolor, FontDef font)
{
    if (str == NULL) return;

    ILI9341_Select();
    while (*str) {
        if (x + font.width >= ILI9341_WIDTH) {
            x = 0;
            y = (uint16_t)(y + font.height);
            if (y + font.height >= ILI9341_HEIGHT) {
                break;
            }
            if (*str == ' ') {
                str++;
                continue;
            }
        }
        ILI9341_WriteChar(x, y, *str, font, color, bgcolor);
        x = (uint16_t)(x + font.width);
        str++;
    }
    ILI9341_Unselect();
}
