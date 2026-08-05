// GBARunner2 doesn't link standard libc — provide minimal implementations
// (compiled with -nostdlib -nodefaultlibs -fno-builtin)

typedef unsigned char u8;
typedef unsigned int u32;

extern "C" void* memcpy(void* dst, const void* src, u32 n)
{
    u8* d = (u8*)dst;
    const u8* s = (const u8*)src;
    while (n--) *d++ = *s++;
    return dst;
}

extern "C" void* memset(void* dst, int val, u32 n)
{
    u8* d = (u8*)dst;
    while (n--) *d++ = (u8)val;
    return dst;
}

typedef volatile unsigned int vu32;
#include "../../common/fifo.h"

#define CAP_FRAME_WIDTH   240
#define CAP_FRAME_HEIGHT  160
#define CAP_FRAME_SIZE    (CAP_FRAME_WIDTH * CAP_FRAME_HEIGHT) // RGB332: 1 byte/pixel

// Buffer compartido en main RAM, accesible por el ARM7 (el .bss del ARM9 vive
// en VRAM). Misma dirección que usó el M3 (0x023EC400). OJO: solapa con la
// zona de save (0x023E0000-0x02400000) — tolerable para la demo de color bars
// con ROMs de prueba; la Fase 3 debe reubicarlo antes de capturar con saves
// que importen.
#define CAP_FRAME_BUFFER_ADDR  0x023EC400
static u8* const sFrameBuffer = (u8*)CAP_FRAME_BUFFER_ADDR;

// setup.s la llama en el arranque, después de sd_init (y el flush de caché
// que le sigue en setup.s deja el buffer visible para el ARM7)
extern "C" void uvc_setup_colorbars(void)
{
    // 8 barras SMPTE en RGB332 (RRRGGGBB)
    static const u8 bars[8] = {
        0xFF, // blanco
        0xFC, // amarillo
        0x1F, // cyan
        0x1C, // verde
        0xE3, // magenta
        0xE0, // rojo
        0x03, // azul
        0x00, // negro
    };

    u32 barWidth = CAP_FRAME_WIDTH / 8; // 30 pixels por barra

    for (u32 y = 0; y < CAP_FRAME_HEIGHT; y++)
    {
        u8* row = sFrameBuffer + y * CAP_FRAME_WIDTH;
        for (u32 x = 0; x < CAP_FRAME_WIDTH; x++)
        {
            u32 barIdx = x / barWidth;
            if (barIdx > 7) barIdx = 7;
            row[x] = bars[barIdx];
        }
    }

    // Ceder el Slot-1 al ARM7 ANTES de que inicialice USB: los comandos al
    // DSpico (sendCommand → card_romWaitBusy) giran para siempre si el ARM9
    // sigue siendo dueño del bus. Es lo que hace el ejemplo mass-storage.
    // OJO: desde aquí el DLDI del ARM9 pierde el bus — con ROMs que escriben
    // save esto cuelga; la Fase 3 debe arbitrar (RPC o toggle de EXMEMCNT).
    #define REG_EXMEMCNT (*(volatile unsigned short*)0x04000204)
    REG_EXMEMCNT |= (1 << 11); // Slot-1 → ARM7

    // Mandar la dirección del buffer al ARM7 (comando 0xAA550200)
    REG_SEND_FIFO = 0xAA550200;
    REG_SEND_FIFO = (u32)sFrameBuffer;
}
