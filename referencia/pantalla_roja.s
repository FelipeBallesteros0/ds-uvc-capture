@ ROM GBA mínima de diagnóstico: alterna la pantalla entre rojo y azul en
@ modo 3. Si se ve el vaivén de colores, el emulador está corriendo el juego.
@ Se ensambla en 0x080000C0 y se concatena tras el header de test_gba.gba
@ (que ya tiene logo válido y entry `b 0xC0`). Ver herramientas/hacer_rom_prueba.sh
    .arm
    .global _start
_start:
    ldr r0, =0x04000000
    ldr r1, =0x0403          @ modo 3 + BG2
    str r1, [r0]
    ldr r4, =0x06000000
bucle:
    ldr r5, =0x001F001F      @ rojo (RGB555, R en bits 0-4)
    bl llenar
    bl esperar
    ldr r5, =0x7C007C00      @ azul (bits 10-14)
    bl llenar
    bl esperar
    b bucle

llenar:
    mov r2, r4
    ldr r3, =19200           @ 240*160*2 bytes / 4
1:  str r5, [r2], #4
    subs r3, r3, #1
    bne 1b
    bx lr

esperar:
    ldr r3, =3000000
2:  subs r3, r3, #1
    bne 2b
    bx lr

    .pool
