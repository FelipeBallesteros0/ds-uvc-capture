# Nota de rescate (2026-08-05)

Al retomar el proyecto se encontró que parte del trabajo de marzo de 2026 se perdió.
Esta nota documenta qué, por qué, y qué lo reemplaza.

## Qué se perdió

El **encoder de captura** (crop 240×160, RGB332, delta por bloques) que logró 13 FPS
vivía en commits **locales** del submódulo `dspico-usb-examples` — apuntaba al SHA
`dedd6f30`, que nunca se subió a ningún remoto (el submódulo apunta a
`LNH-team/dspico-usb-examples`, repo ajeno, y no existía fork propio). Al perderse el
clon local del entorno anterior, esos commits se perdieron con él. Los SHAs intermedios
(`9e4ab8fe`, `7ecbed14`, `42216fe4`) tampoco existen.

También se perdieron los **hooks de captura del ARM9** (irq.s, sd_access.cpp), que
nunca se commitearon: el commit `61a1ddff` los menciona al eliminarlos del working tree.

**Lección: forkear los submódulos donde se trabaja y pushear, siempre.**

## Qué sobrevivió

- `GBARunner2/arm7/source/dspico/` — el DCD TinyUSB ↔ bus DSpico, completo.
- `GBARunner2/arm7/source/usb_descriptors.cpp.disabled` — descriptors CDC (rescatados
  del working tree por el commit de strip).
- Los descriptors UVC de 281 líneas — recuperables de `5c295237`.
- `gba_capture_viewer.py` (este repo, 10.5 KB) — rescatado de la microSD del DSpico,
  más nuevo que el que estaba commiteado. Su decodificador es la **especificación del
  protocolo**: header DSFD de 36 bytes, 150 bloques de 16×16, bitmap de 20 bytes,
  encodings RAW (0x00) y RLE. El encoder se reescribe contra esto.
- `ds_capture_viewer.py` — versión previa (captura DS genérica, solo frames DSFC).
- `referencia/usb-uvc.nds` — binario del Milestone 2 (color bars UVC), rescatado de la
  microSD; sirve para revalidar la enumeración UVC sin compilar nada.

## Estado del submódulo

El puntero de `dspico-usb-examples` se reseteó a `651084bb` (último commit real del
upstream, Milestone 1). El trabajo posterior sobre el submódulo se rehará aquí y, esta
vez, en un fork propio.
