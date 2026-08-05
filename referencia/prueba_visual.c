// ROM GBA de prueba visual, compilada con el crt0 estándar de devkitARM
// (gba.specs). Alterna mitad superior rojo/azul con mitad inferior blanca —
// si se ve el vaivén, el emulador corre el juego. Ver hacer_rom_prueba.sh
typedef volatile unsigned short vu16;
#define REG_DISPCNT (*(vu16*)0x04000000)

int main(void)
{
    REG_DISPCNT = 0x0403; // modo 3 + BG2
    vu16* vram = (vu16*)0x06000000;
    unsigned frame = 0;
    for (;;)
    {
        unsigned short color = (frame & 1) ? 0x7C00 : 0x001F; // azul : rojo
        for (int i = 0; i < 240 * 160; i++)
            vram[i] = (i < 240 * 80) ? color : 0x7FFF;
        for (volatile int d = 0; d < 2000000; d++)
            ;
        frame++;
    }
    return 0;
}
