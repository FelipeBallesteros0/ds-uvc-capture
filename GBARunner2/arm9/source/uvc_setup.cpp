#include "../../common/fifo.h"

typedef unsigned char u8;
typedef unsigned int u32;
typedef volatile unsigned int vu32;

#define UVC_FRAME_WIDTH   240
#define UVC_FRAME_HEIGHT  160
#define UVC_FRAME_SIZE    (UVC_FRAME_WIDTH * UVC_FRAME_HEIGHT * 2)

// Color bar frame buffer in main RAM - must be accessible by ARM7
// .bss goes to VRAM in GBARunner2's linker script, which ARM7 cannot access
// Use a fixed address at the end of EWRAM (0x02000000 + 4MB - 4K = 0x023FF000)
// Buffer is 76800 bytes (0x12C00), placed at 0x023EC400
#define UVC_FRAME_BUFFER_ADDR  0x023EC400
static u8* const sUvcFrameBuffer = (u8*)UVC_FRAME_BUFFER_ADDR;

extern "C" void uvc_setup_colorbars(void)
{
    // YUV values for 8 SMPTE color bars
    static const struct { u8 y, u, v; } bars[8] = {
        { 235, 128, 128 }, // White
        { 210, 16,  146 }, // Yellow
        { 170, 166, 16  }, // Cyan
        { 145, 54,  34  }, // Green
        { 107, 202, 222 }, // Magenta
        {  82, 90,  240 }, // Red
        {  41, 240, 110 }, // Blue
        {  16, 128, 128 }, // Black
    };

    u32 barWidth = UVC_FRAME_WIDTH / 8; // 30 pixels per bar

    for (u32 y = 0; y < UVC_FRAME_HEIGHT; y++)
    {
        u8* row = sUvcFrameBuffer + y * UVC_FRAME_WIDTH * 2;
        for (u32 x = 0; x < UVC_FRAME_WIDTH; x += 2)
        {
            u32 barIdx = x / barWidth;
            if (barIdx > 7) barIdx = 7;

            u8* pixel = row + x * 2;
            pixel[0] = bars[barIdx].y; // Y0
            pixel[1] = bars[barIdx].u; // U
            pixel[2] = bars[barIdx].y; // Y1
            pixel[3] = bars[barIdx].v; // V
        }
    }

    // Send buffer address to ARM7 via FIFO command 0xAA550200
    REG_SEND_FIFO = 0xAA550200;
    REG_SEND_FIFO = (u32)sUvcFrameBuffer;
}
