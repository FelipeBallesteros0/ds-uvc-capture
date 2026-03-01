# DS UVC Capture - Plan Completo

## Proyecto: Capturar GBA (GBARunner2) via DSpico como webcam UVC real

## MILESTONE 1 - COMPLETADO

### Resultados:
- devkitPro instalado: devkitARM r67.1, arm-none-eabi-gcc 15.2.0
- libnds: v1.8.3 pre-calico (REQUERIDO por dspico-usb-examples)
- ds_rules: v1.5.0 pre-calico (sin inyección de calico)
- fat.h: stub minimal compatible
- GBARunner2.nds: COMPILADO (265 KB) - usa ndstool bundled v2.0.3
- usb-speaker.nds: COMPILADO (70 KB)
- usb-video.nds: COMPILADO (95 KB) - REFERENCIA CLAVE para UVC

### Fixes aplicados durante M1:
1. `arm9/Makefile`: `arm-none-eabi-objcopy.exe` → `$(DEVKITARM)/bin/arm-none-eabi-objcopy`
2. `Makefile`: `ndstool` → `$(TOPDIR)/ndstool` (usa el bundled v2.0.3 por bug PHDR en v2.3.1)
3. `arm7/source/main.cpp`: Agregados `#define READ_TIME_AND_DATE 0x65` y `READ_STATUS_REG1 0x61`
4. `arm7/source/rtc.cpp`: Agregado `#define RTC_CR8 (*(volatile uint8*)0x04000138)`
5. Downgrade a libnds 1.8.3 + ds_rules 1.5.0 (pre-calico) - necesario para libtwl

### Comandos USB del DSpico (de docs/commands.md):
- `E8 01`: USB_INIT
- `E8 04`: USB_CONNECT
- `E8 0D PP xT xx xx xS SS`: EP_OPEN (T=1 isochronous, SSS=max packet size)
- `E8 10 PP xI LL LL LL LL`: BEGIN_TRANSFER (endpoint PP, buffer I, length L)
- `E9 xI PP xT LL LL LL LL`: USB_WRITE_DATA (512B a endpoint, I=buffer, T=start xfer)
- `EA xx PP xI`: USB_READ_DATA (512B desde endpoint)
- `EB`: USB_GET_EVENT

### Estructura del repo usb-video (referencia directa):
```
dspico-usb-examples/examples/usb-video/
├── arm7/source/   ← TinyUSB + platform DSpico (USB corre en ARM7)
├── arm9/source/   ← UI + captura cámara DSi
└── Makefile
```

---

## A) ARQUITECTURA COMPLETA (3 piezas)

```
┌─────────────────────────────────────────────────────────────────────┐
│                        NINTENDO DS LITE                             │
│                                                                     │
│  ┌─────────────────────────────────────────┐                        │
│  │         ARM9 - GBARunner2 mod           │                        │
│  │                                         │                        │
│  │  GBA Game (pokeemerald ROM)             │                        │
│  │       ↓                                 │                        │
│  │  GBA VRAM (0x06000000) 240x160 RGB565   │                        │
│  │       ↓                                 │                        │
│  │  DS Display Capture (REG_DISPCAPCNT)    │                        │
│  │       ↓                                 │                        │
│  │  VRAM_C capture buffer (256x192 RGB555) │                        │
│  │       ↓                                 │                        │
│  │  Crop 240x160 + convert RGB555→YUY2     │                        │
│  │       ↓                                 │                        │
│  │  Frame buffer (76800 bytes YUY2)        │                        │
│  │       ↓ (envía via FIFO al ARM7)        │                        │
│  └────────────┬────────────────────────────┘                        │
│               │ IPC FIFO                                            │
│  ┌────────────▼────────────────────────────┐                        │
│  │         ARM7 - Puente DS→DSpico         │                        │
│  │                                         │                        │
│  │  Recibe ptr del frame buffer            │                        │
│  │       ↓                                 │                        │
│  │  Envía chunks de 512B via cmd E8        │                        │
│  │  (76800 / 512 = 150 chunks por frame)   │                        │
│  │       ↓                                 │                        │
│  │  Slot-1 Card Bus → DSpico RP2040        │                        │
│  └─────────────────────────────────────────┘                        │
└─────────────────────────────────────────────────────────────────────┘
                              │ USB cable
                              ▼
┌─────────────────────────────────────────────────────────────────────┐
│                    DSpico (RP2040 firmware)                          │
│                                                                     │
│  Card Bus PIO ← recibe chunks E8 de 512B                           │
│       ↓                                                             │
│  Double buffer en SRAM (2x 76800 bytes)                             │
│  Buffer A: llenándose (recibiendo)                                  │
│  Buffer B: enviándose por USB                                       │
│       ↓                                                             │
│  TinyUSB UVC Device (isochronous IN)                                │
│  - Formato: YUY2 uncompressed                                      │
│  - Resolución: 240x160                                              │
│  - Frame interval: 5-10 fps                                         │
│  - Max packet: 1023 bytes (USB Full-Speed)                          │
│       ↓                                                             │
│  USB Full-Speed → PC detecta "USB Video Device"                     │
└─────────────────────────────────────────────────────────────────────┘
                              │ USB
                              ▼
┌─────────────────────────────────────────────────────────────────────┐
│                    PC (Windows 11)                                   │
│                                                                     │
│  Inbox driver: usbvideo.sys (UVC class driver)                      │
│  Detectado como: "USB Video Device"                                 │
│  Visible en: App Cámara, OBS, Discord                               │
│                                                                     │
│  Si Discord no acepta 240x160:                                      │
│    OBS captura UVC real → OBS Virtual Camera (escalada a 640x480)   │
└─────────────────────────────────────────────────────────────────────┘
```

### Pieza 1: Lado DS (GBARunner2 modificado) - Productor de frames

**Ubicación del framebuffer en GBARunner2:**

GBARunner2 NO mantiene un framebuffer RGB software propio. En su lugar:
- El juego GBA escribe directamente al VRAM emulado (`0x06000000-0x06017FFF`)
- GBARunner2 mapea este VRAM a bloques de VRAM del DS (Blocks B/C/D)
- El hardware de display del DS renderiza directamente desde estos bloques
- GBARunner2 configura **Display Capture** (registro `0x4000064` / `REG_DISPCAPCNT`) en `arm9/source/setup.s:143-146` y `arm9/source/emu/irq.s:412-457`

**Estrategia de captura del frame:**

Usaremos el **Display Capture Unit** del DS que ya está configurado por GBARunner2:
1. `REG_DISPCAPCNT` captura la pantalla principal renderizada
2. La captura va a **VRAM_C** (o VRAM_D según la config)
3. El frame capturado está en formato **RGB555** a resolución **256x192** (resolución nativa DS)
4. Necesitamos **recortar** a 240x160 (la región GBA, centrada o en esquina superior)
5. Convertir RGB555 → YUY2 en el ARM9

**Archivos clave a modificar:**
- `arm9/source/emu/irq.s` - hook en VBlank para capturar frame
- `arm9/source/setup.s` - configuración de display capture
- Nuevo: `arm9/source/usb_uvc/` - módulo de captura y envío

### Pieza 2: Puente DS→DSpico (comandos E8/E9)

**Protocolo de transferencia:**
- El ARM7 del DS se comunica con el RP2040 via el bus de cartucho Slot-1
- Comando **E8**: DS → RP2040 (enviar datos, e.g., frames de video)
- Comando **E9**: RP2040 → DS (recibir datos, e.g., status/control)
- Cada transferencia: **512 bytes** (0x200) por comando
- Ancho de banda del bus: hasta ~6 MB/s pico

**Cálculo de transferencia por frame:**
```
Frame YUY2 240x160 = 76,800 bytes
Chunks de 512B = 76800 / 512 = 150 chunks
A 6 MB/s teórico: 76800 / 6000000 = ~12.8ms por frame
Teórico máximo: ~78 fps (limitado por bus)
Real estimado: ~30-40 fps (overhead de comandos, compartido con emulación)
```

El cuello de botella NO es el bus DS→DSpico, sino el USB Full-Speed del lado RP2040.

**Implementación:**
- La carpeta `platform/` de dspico-usb-examples ya contiene el código de plataforma TinyUSB
- El ARM7 ejecuta los comandos E8 para enviar chunks
- Se usa un protocolo simple: header de 4 bytes (frame_id, chunk_index) + 508 bytes de datos

### Pieza 3: Lado RP2040 (firmware DSpico) - Dispositivo UVC

**Double buffer en RP2040 (recomendado aquí, no en el DS):**

Razón: el RP2040 tiene 264 KB de SRAM. Dos frames YUY2 de 240x160 = 2 x 76,800 = 153,600 bytes. Cabe perfectamente.

```
Buffer A (76800B): ← recibiendo chunks del DS via card bus
Buffer B (76800B): → enviando al host via USB isochronous

Cuando Buffer A está completo:
  swap(A, B)  // intercambio atómico de punteros
```

El DS sigue llenando el nuevo Buffer A mientras TinyUSB envía el Buffer B.

**TinyUSB UVC config:**
- `CFG_TUD_VIDEO = 1`
- `CFG_TUD_VIDEO_STREAMING = 1`
- Formato: YUY2 (GUID `{32595559-0000-0010-8000-00AA00389B71}`)
- Resolución: 240x160
- Frame interval: 200000 (100ns units = 50ms = 20fps) o 333333 (30fps teórico)
- wMaxPacketSize: 1023 (max para isochronous Full-Speed)
- Endpoint: Isochronous IN

---

## B) PLAN POR ETAPAS (Milestones)

### MILESTONE 1: Toolchain y builds funcionando en WSL
**Objetivo:** Compilar GBARunner2 stock y un ejemplo USB del DSpico

**Criterio de "done":**
- [ ] devkitARM instalado y `arm-none-eabi-gcc --version` funciona
- [ ] `make` en GBARunner2/ produce `GBARunner2.nds`
- [ ] El ejemplo `usb-speaker` compila y produce un `.nds`
- [ ] (Opcional) Flash `usb-speaker.nds` al DSpico y verificar que Windows enumera un dispositivo USB de audio

**Pasos de instalación (WSL Ubuntu):**

```bash
# 1. Instalar dependencias base
sudo apt update && sudo apt install -y build-essential git wget \
  pkg-config libarchive-tools dkp-pacman

# 2. Instalar devkitPro pacman (si no tienes dkp-pacman)
wget https://apt.devkitpro.org/install-devkitpro-pacman.sh
chmod +x install-devkitpro-pacman.sh
sudo ./install-devkitpro-pacman.sh

# 3. Instalar devkitARM + libnds
sudo dkp-pacman -S nds-dev
# Esto instala: devkitARM, libnds, libfat-nds, dstools, ndstool, etc.

# 4. Configurar variables de entorno
echo 'export DEVKITPRO=/opt/devkitpro' >> ~/.bashrc
echo 'export DEVKITARM=${DEVKITPRO}/devkitARM' >> ~/.bashrc
echo 'export PATH=${DEVKITPRO}/tools/bin:${DEVKITARM}/bin:$PATH' >> ~/.bashrc
source ~/.bashrc

# 5. Verificar instalación
arm-none-eabi-gcc --version
ndstool --version
```

**Compilar GBARunner2:**
```bash
cd /home/user/projects/ds-uvc-capture/GBARunner2
make clean && make
# Resultado esperado: GBARunner2.nds
```

**Clonar y compilar dspico-usb-examples:**
```bash
cd /home/user/projects/ds-uvc-capture
git clone https://github.com/LNH-team/dspico-usb-examples.git
cd dspico-usb-examples/usb-speaker
make
# Resultado esperado: usb-speaker.nds
```

**Clonar dspico-firmware (referencia docs):**
```bash
cd /home/user/projects/ds-uvc-capture
git clone https://github.com/LNH-team/dspico-firmware.git
# Revisar: cat dspico-firmware/docs/commands.md
```

---

### MILESTONE 2: UVC dummy funcionando (color bars)
**Objetivo:** Windows detecta DSpico como webcam con barras de color

**Criterio de "done":**
- [ ] Nuevo ejemplo `usb-uvc/` compilado como `.nds`
- [ ] Al ejecutar en DS con DSpico, Windows enumera "USB Video Device"
- [ ] OBS / App Cámara de Windows muestra barras de color estáticas
- [ ] USBView muestra descriptors UVC válidos (VC + VS interfaces)

**Crear ejemplo usb-uvc:**

```bash
cd /home/user/projects/ds-uvc-capture/dspico-usb-examples
mkdir -p usb-uvc/arm9/source usb-uvc/arm7/source
```

**Estructura de archivos:**
```
usb-uvc/
├── Makefile              # Basado en usb-speaker/Makefile
├── arm9/
│   ├── Makefile
│   └── source/
│       ├── main.cpp          # Loop principal: tud_task() + fill_color_bar()
│       ├── tusb_config.h     # Config TinyUSB con CFG_TUD_VIDEO
│       └── usb_descriptors.c # UVC descriptors (YUY2, 240x160)
└── arm7/
    ├── Makefile
    └── source/
        └── main.cpp          # ARM7: puente card bus ↔ TinyUSB platform
```

**Descriptors UVC mínimos para Windows (usb_descriptors.c):**
```c
// Device descriptor
// bDeviceClass = 0xEF (Misc), bDeviceSubClass = 0x02, bDeviceProtocol = 0x01 (IAD)

// IAD: bFunctionClass = 0x0E (Video), bFunctionSubClass = 0x03

// VC Interface (SubClass 0x01):
//   - VC Header (clock: 48000000 Hz)
//   - Input Terminal (Camera, type 0x0201)
//   - Output Terminal (USB Streaming, type 0x0101)

// VS Interface (SubClass 0x02):
//   Alt Setting 0: zero bandwidth (REQUERIDO por spec)
//   Alt Setting 1: isochronous endpoint, wMaxPacketSize = 1023
//   - VS Input Header
//   - VS_FORMAT_UNCOMPRESSED (YUY2 GUID, bBitsPerPixel = 16)
//   - VS_FRAME_UNCOMPRESSED:
//       wWidth = 240, wHeight = 160
//       dwMinBitRate  = 240*160*16*5  = 3,072,000 (5 fps)
//       dwMaxBitRate  = 240*160*16*15 = 9,216,000 (15 fps)
//       dwMaxVideoFrameBufferSize = 76800
//       dwDefaultFrameInterval = 1000000 (100ns units = 10 fps)
//       dwFrameInterval[] = {2000000, 1000000, 666666}  // 5, 10, 15 fps
//   - Color Matching Descriptor (BT.601, sRGB)

// Isochronous Endpoint:
//   bEndpointAddress = 0x81 (IN)
//   bmAttributes = 0x05 (Isochronous, Async)
//   wMaxPacketSize = 1023
//   bInterval = 1
```

**Nota sobre TinyUSB macros:** Usar las macros de `video.h`:
```c
#include "tusb.h"

// El descriptor completo se puede construir con:
// TUD_VIDEO_CAPTURE_DESCRIPTOR_UNCOMPR(...)
// o manualmente con las macros individuales:
// TUD_VIDEO_DESC_IAD(...)
// TUD_VIDEO_DESC_STD_VC(...)
// TUD_VIDEO_DESC_CS_VC_HEADER(...)
// TUD_VIDEO_DESC_INPUT_TERM(...)
// TUD_VIDEO_DESC_OUTPUT_TERM(...)
// TUD_VIDEO_DESC_STD_VS(...)
// TUD_VIDEO_DESC_CS_VS_INPUT(...)
// TUD_VIDEO_DESC_CS_VS_FMT_UNCOMPR(...)
// TUD_VIDEO_DESC_CS_VS_FRM_UNCOMPR(...)
// TUD_VIDEO_DESC_CS_VS_COLOR_MATCHING(...)
// TUD_VIDEO_DESC_EP_ISO(...)
```

**Loop principal para color bars:**
```c
// En video_task() - llamar frecuentemente desde main loop
void video_task(void) {
    if (!tud_video_n_streaming(0, 0)) return;

    static uint8_t frame_buf[240 * 160 * 2]; // YUY2
    fill_color_bar_yuy2(frame_buf, 240, 160);
    tud_video_n_frame_xfer(0, 0, frame_buf, sizeof(frame_buf));
}

void fill_color_bar_yuy2(uint8_t* buf, int w, int h) {
    // 8 barras verticales: blanco, amarillo, cyan, verde, magenta, rojo, azul, negro
    static const uint8_t bars[][4] = { // Y0, Cb, Y1, Cr
        {235, 128, 235, 128}, // blanco
        {210, 16,  210, 146}, // amarillo
        {170, 166, 170, 16},  // cyan
        {145, 54,  145, 34},  // verde
        {106, 202, 106, 222}, // magenta
        {81,  90,  81,  240}, // rojo
        {41,  240, 41,  110}, // azul
        {16,  128, 16,  128}, // negro
    };
    int bar_w = w / 8;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x += 2) {
            int bar = (x / bar_w) % 8;
            int offset = (y * w + x) * 2;
            buf[offset + 0] = bars[bar][0]; // Y0
            buf[offset + 1] = bars[bar][1]; // Cb
            buf[offset + 2] = bars[bar][2]; // Y1
            buf[offset + 3] = bars[bar][3]; // Cr
        }
    }
}
```

**Checklist de pruebas Windows:**
1. Conectar DSpico via USB al PC
2. Encender DS con el `.nds` cargado
3. Abrir **Administrador de dispositivos** → buscar "USB Video Device" en "Cámaras"
4. Abrir **App Cámara** de Windows → debe mostrar barras de color
5. Abrir **OBS** → agregar fuente "Dispositivo de captura de vídeo" → seleccionar USB Video Device
6. Si no aparece: usar **USBView** (descargar de Microsoft) para inspeccionar descriptors
7. Verificar en USBView:
   - IAD con bFunctionClass = 0x0E
   - VC Interface con Input/Output terminals
   - VS Interface con Format (YUY2) y Frame (240x160) descriptors
   - Endpoint isochronous con wMaxPacketSize = 1023

---

### MILESTONE 3: Integrar UVC en GBARunner2
**Objetivo:** GBARunner2 compila con soporte UVC, emulador fluido, USB enumerado

**Criterio de "done":**
- [ ] GBARunner2 modificado compila sin errores
- [ ] ROM GBA se ejecuta con fluidez comparable al stock
- [ ] Windows enumera "USB Video Device" mientras el emulador corre
- [ ] OBS muestra color bars (aún no frame real)

**Estructura de carpetas dentro de GBARunner2:**
```
GBARunner2/
├── arm9/
│   ├── Makefile                    # MODIFICAR: agregar source/usb_uvc a SOURCES
│   └── source/
│       ├── usb_uvc/
│       │   ├── uvc_capture.h       # API pública: uvc_init(), uvc_send_frame()
│       │   ├── uvc_capture.cpp     # Implementación: init, video_task, frame_xfer
│       │   ├── uvc_descriptors.c   # Descriptors UVC (copiados del M2)
│       │   └── tusb_config.h       # Configuración TinyUSB
│       ├── emu/
│       │   └── irq.s              # MODIFICAR: hook VBlank para captura
│       └── ...
├── platform/                       # COPIAR de dspico-usb-examples/platform/
│   └── (archivos de plataforma TinyUSB para DSpico)
└── ...
```

**Cambios al Makefile del ARM9:**
```makefile
# En arm9/Makefile, agregar a SOURCES:
SOURCES := source source/emu source/gui source/gui/core \
           source/fat source/save source/bios \
           source/usb_uvc

# Agregar include paths para TinyUSB y platform:
INCLUDES := include $(TOPDIR)/platform \
            $(TOPDIR)/tinyusb/src \
            ... (paths existentes)

# Agregar al LIBS si es necesario:
# (TinyUSB se compila como source, no como librería externa)
```

**Integración con el loop del emulador:**

GBARunner2 ejecuta el emulador en un loop tight en assembly (ARM9). Para mantener USB vivo:

```c
// En el hook de VBlank (cada ~16.7ms = 60 Hz)
// Llamar en irq.s dentro del handler de VBlank del emulador:
extern "C" void uvc_vblank_hook(void) {
    tud_task();  // Procesar USB (DEBE llamarse frecuentemente)

    static int frame_skip = 0;
    if (++frame_skip >= 6) {  // Cada 6 VBlanks ≈ 10 fps
        frame_skip = 0;
        uvc_trigger_capture();  // Señalar que queremos capturar este frame
    }
}
```

**Consideraciones de rendimiento:**
- `tud_task()` debe llamarse al menos cada 1ms para mantener USB. En VBlank (cada 16.7ms) es suficiente para control, pero el streaming necesita más frecuencia
- Opción: llamar `tud_task()` también en HBlank cada N scanlines, o usar un timer del ARM9
- Alternativamente: mover TODO el USB al ARM7 (donde ya corren los USB examples), y solo enviar el frame via FIFO ARM9→ARM7
- **Recomendación:** USB en ARM7 (como hacen los dspico-usb-examples), frame capture en ARM9

---

### MILESTONE 4: Capturar el frame real 240x160
**Objetivo:** La webcam UVC muestra la imagen real del juego GBA

**Criterio de "done":**
- [ ] OBS / App Cámara muestra el juego GBA en vivo
- [ ] Frame rate estable de 5-10 fps
- [ ] Sin artefactos visuales graves (tearing aceptable inicialmente)
- [ ] El emulador no pierde velocidad perceptiblemente

**Localizar el frame final en GBARunner2:**

El frame renderizado existe en VRAM como resultado del hardware de display del DS. GBARunner2 ya usa **Display Capture** (ver `setup.s:143-146` y `irq.s:412-457`):

```assembly
// setup.s:143-146 - configura display capture
ldr r0,= (0x320000 | (1 << 19))  // DCAP_ENABLE | format flags
ldr r1,= 0x4000064               // REG_DISPCAPCNT
str r0, [r1]
```

**Punto de extracción recomendado:**

Opción A (RECOMENDADA): **Leer VRAM_C después del Display Capture**
```c
// Después de que display capture termine (en VBlank):
// VRAM_C está mapeada a 0x06840000 cuando se usa como LCD capture dest
// El frame está en formato RGB555 (15-bit), resolución 256x192

void uvc_capture_frame(void) {
    volatile uint16_t* capture_buf = (uint16_t*)0x06840000; // VRAM_C
    static uint8_t yuy2_buf[240 * 160 * 2];

    // Recortar 240x160 del frame 256x192 y convertir RGB555→YUY2
    for (int y = 0; y < 160; y++) {
        for (int x = 0; x < 240; x += 2) {
            uint16_t px0 = capture_buf[y * 256 + x];     // RGB555
            uint16_t px1 = capture_buf[y * 256 + x + 1];

            // RGB555 → RGB888
            uint8_t r0 = (px0 & 0x1F) << 3;
            uint8_t g0 = ((px0 >> 5) & 0x1F) << 3;
            uint8_t b0 = ((px0 >> 10) & 0x1F) << 3;
            uint8_t r1 = (px1 & 0x1F) << 3;
            uint8_t g1 = ((px1 >> 5) & 0x1F) << 3;
            uint8_t b1 = ((px1 >> 10) & 0x1F) << 3;

            // RGB888 → YCbCr (BT.601)
            uint8_t Y0  = ((66*r0 + 129*g0 + 25*b0 + 128) >> 8) + 16;
            uint8_t Y1  = ((66*r1 + 129*g1 + 25*b1 + 128) >> 8) + 16;
            int Cb = (((-38*r0 - 74*g0 + 112*b0) + (-38*r1 - 74*g1 + 112*b1) + 256) >> 9) + 128;
            int Cr = (((112*r0 - 94*g0 - 18*b0) + (112*r1 - 94*g1 - 18*b1) + 256) >> 9) + 128;

            int off = (y * 240 + x) * 2;
            yuy2_buf[off + 0] = Y0;
            yuy2_buf[off + 1] = (uint8_t)Cb;
            yuy2_buf[off + 2] = Y1;
            yuy2_buf[off + 3] = (uint8_t)Cr;
        }
    }

    // Enviar al ARM7 para transferencia via E8 al DSpico
    uvc_send_frame(yuy2_buf, sizeof(yuy2_buf));
}
```

Opción B: **Leer directamente de los bloques VRAM de GBA**
- Problema: los datos en VRAM son tiles/paletas/OAM, no un framebuffer lineal (excepto modos bitmap 3-5)
- Solo funciona para modos bitmap de GBA
- NO recomendada para juegos que usan modos tile (como Pokemon Emerald)

**Decisión: Convertir en DS (ARM9) vs en RP2040**

| Factor | En DS (ARM9) | En RP2040 |
|--------|-------------|-----------|
| CPU disponible | ARM9 946E-S ~67MHz (compartida con emulador) | Cortex-M0+ 133MHz (2 cores) |
| Impacto en emulación | ALTO: roba ciclos al emulador GBA | NINGUNO: procesamiento independiente |
| Datos en bus DS→RP2040 | 76,800 B/frame (YUY2 ya convertido) | 76,800 B/frame (RGB555 raw, misma cantidad) |
| Complejidad | Conversión en VBlank ISR (ajustado) | Segundo core del RP2040 convierte |

**Recomendación: Convertir en el RP2040** usando el segundo core (Core 1). Enviar RGB555 raw desde el DS y que el RP2040 convierta a YUY2. Así:
- El DS solo copia 240x160 x 2 bytes = 76,800 bytes (sin overhead de conversión)
- El RGB555 es el mismo tamaño que YUY2 (ambos 2 bytes/pixel)
- El RP2040 Core 0 maneja USB, Core 1 convierte RGB555→YUY2

**Control de rate (frame skipping):**
```c
// En el handler de VBlank del ARM9 (cada 16.7ms)
static volatile int uvc_frame_counter = 0;
#define UVC_FRAME_SKIP 6  // Capturar cada 6 VBlanks = ~10 fps

void vblank_handler(void) {
    // ... (código existente de GBARunner2) ...

    if (++uvc_frame_counter >= UVC_FRAME_SKIP) {
        uvc_frame_counter = 0;
        if (uvc_is_streaming() && !uvc_is_sending()) {
            uvc_capture_and_send();  // DMA copy + signal ARM7
        }
    }
}
```

---

## C) FORMATOS Y LIMITACIONES

### Justificación de resolución y fps

**Cuello de botella: USB Full-Speed (12 Mbps)**

```
Isochronous: max 1023 bytes por frame USB (1 frame = 1ms)
UVC header: 2 bytes por paquete
Payload efectivo: 1021 bytes/ms = 1,021,000 bytes/segundo
```

| Resolución | Bytes/frame | Packets/frame | FPS teórico max | FPS práctico |
|-----------|-------------|---------------|-----------------|--------------|
| 160x120   | 38,400 B    | 38 (38ms)     | ~26 fps         | 20-25 fps    |
| 240x160   | 76,800 B    | 76 (76ms)     | ~13 fps         | 10-12 fps    |
| 320x240   | 153,600 B   | 151 (151ms)   | ~6.6 fps        | 5-6 fps      |

**Cuello de botella: Bus DS→DSpico**

```
Bus teórico: ~6 MB/s
Frame 240x160 = 76,800 B
76800 / 6000000 = 12.8ms → teórico max ~78 fps
Overhead real (comandos, etc.): estimado ~30-40 fps posible
```

**Conclusión:** El bus DS→DSpico NO es limitante. USB Full-Speed es el cuello de botella.

**Recomendación de inicio:**
- **Empezar con: 240x160 @ 10 fps** (resolución nativa GBA, aspecto correcto)
- Después optimizar a 12-13 fps si es posible
- Si se necesitan más fps: bajar a 160x120 y escalar en OBS

### Workaround Discord (240x160 no estándar)

Discord y muchas apps esperan resoluciones estándar (640x480, 1280x720, etc.). Si 240x160 no es aceptado:

1. **OBS captura la UVC real** (240x160 nativa) como fuente de video
2. **OBS "Canvas" a 640x480** con la fuente escalada (nearest-neighbor para pixel art)
3. **OBS Virtual Camera** como salida → Discord ve una "webcam" de 640x480
4. La UVC real sigue existiendo como dispositivo USB nativo

```
DSpico UVC (240x160) → OBS input → Scale 640x480 → OBS Virtual Camera → Discord
```

Esto NO reemplaza ni elimina la UVC real. Solo agrega una capa de compatibilidad.

---

## D) PASOS CONCRETOS (comandos y estructura)

### Paso 1: Setup del entorno (WSL Ubuntu)

```bash
# === INSTALAR DEVKITPRO ===
# Descargar e instalar el gestor de paquetes
wget https://apt.devkitpro.org/install-devkitpro-pacman.sh
chmod +x install-devkitpro-pacman.sh
sudo ./install-devkitpro-pacman.sh

# Instalar toolchain NDS
sudo dkp-pacman -Syu
sudo dkp-pacman -S nds-dev

# Variables de entorno
cat >> ~/.bashrc << 'ENVEOF'
export DEVKITPRO=/opt/devkitpro
export DEVKITARM=${DEVKITPRO}/devkitARM
export PATH=${DEVKITPRO}/tools/bin:${DEVKITARM}/bin:$PATH
ENVEOF
source ~/.bashrc

# Verificar
arm-none-eabi-gcc --version
```

### Paso 2: Clonar repos

```bash
cd /home/user/projects/ds-uvc-capture

# GBARunner2 ya está copiado en ./GBARunner2/

# DSpico USB examples
git clone https://github.com/LNH-team/dspico-usb-examples.git

# DSpico firmware (para docs)
git clone https://github.com/LNH-team/dspico-firmware.git

# TinyUSB (referencia)
git clone --depth 1 https://github.com/hathach/tinyusb.git tinyusb-ref
```

### Paso 3: Compilar GBARunner2 stock

```bash
cd /home/user/projects/ds-uvc-capture/GBARunner2
make clean && make -j$(nproc)
# Output esperado: GBARunner2.nds
ls -la GBARunner2.nds
```

### Paso 4: Compilar usb-speaker (validar toolchain USB)

```bash
cd /home/user/projects/ds-uvc-capture/dspico-usb-examples/usb-speaker
make clean && make -j$(nproc)
# Output esperado: usb-speaker.nds
```

### Paso 5: Estudiar usb-video existente

```bash
# IMPORTANTE: ya existe un ejemplo usb-video en dspico-usb-examples
# que usa la cámara DSi/3DS. Estudiar su estructura:
ls -la /home/user/projects/ds-uvc-capture/dspico-usb-examples/usb-video/
# Este ejemplo es la referencia MÁS directa para nuestro proyecto
```

### Paso 6: Crear usb-uvc dummy (Milestone 2)

```bash
cd /home/user/projects/ds-uvc-capture/dspico-usb-examples

# Copiar usb-video como base (ya tiene la infraestructura UVC)
cp -r usb-video usb-uvc

# Modificar para emitir color bars en vez de cámara DSi
# Editar: usb-uvc/arm9/source/main.cpp
# - Reemplazar captura de cámara por fill_color_bar_yuy2()
# - Mantener toda la infraestructura USB/UVC intacta
```

### Paso 7: Integrar en GBARunner2 (Milestone 3)

```bash
cd /home/user/projects/ds-uvc-capture/GBARunner2

# Copiar platform TinyUSB
cp -r ../dspico-usb-examples/platform/ ./platform/

# Crear directorio UVC
mkdir -p arm9/source/usb_uvc

# Copiar archivos UVC del dummy (adaptados)
# cp ../dspico-usb-examples/usb-uvc/arm9/source/usb_*.c arm9/source/usb_uvc/
# cp ../dspico-usb-examples/usb-uvc/arm9/source/tusb_config.h arm9/source/usb_uvc/

# Editar arm9/Makefile: agregar source/usb_uvc a SOURCES
# Editar arm9/Makefile: agregar includes para platform/ y tinyusb
```

### Paso 8: Hook de captura en GBARunner2 (Milestone 4)

Archivos a modificar:
1. `arm9/source/emu/irq.s` - Agregar call a `uvc_vblank_hook` en el handler VBlank
2. `arm9/source/usb_uvc/uvc_capture.cpp` - Implementar captura desde VRAM_C
3. `arm7/source/main.cpp` - Agregar handling de FIFO para envío USB
4. `common/fifo.h` - Agregar comando FIFO para UVC frame data

---

## E) ESTABILIDAD Y DEBUG

### Bug "USB crash after reset"

Documentado en dspico-usb-examples. Mitigaciones:

1. **Siempre hacer power cycle completo** (apagar DS, desconectar USB, reconectar)
2. **NO usar soft-reset** del DS mientras USB está activo
3. **Secuencia de desarrollo recomendada:**
   ```
   1. Apagar DS
   2. Copiar .nds al SD del DSpico
   3. Conectar cable USB DSpico→PC
   4. Encender DS
   5. Cargar .nds desde menú DSpico
   6. Verificar enumeración USB en PC
   7. Para re-flash: APAGAR DS primero, luego repetir desde paso 2
   ```
4. Si Windows no enumera después de crash:
   - Desconectar USB
   - Apagar DS (quitar batería si es necesario)
   - Esperar 5 segundos
   - Reconectar todo

### Verificar enumeración USB en Windows

**Herramientas:**
1. **Administrador de dispositivos** (devmgmt.msc)
   - Buscar en "Cámaras" o "Dispositivos de imagen"
   - Debe aparecer "USB Video Device"
   - Si aparece con icono de error: problema de descriptors

2. **USBView** (Microsoft, gratuito)
   - Descarga: Microsoft Store o GitHub microsoft/Windows-driver-samples
   - Muestra todos los descriptors USB raw
   - Verificar: IAD, VC/VS interfaces, format/frame descriptors
   - Comparar con un webcam real para validar estructura

3. **USBTreeView** (alternativa a USBView, más amigable)
   - https://www.uwe-sieber.de/usbtreeview_e.html

4. **Wireshark + USBPcap** (captura de tráfico USB)
   - Instalar USBPcap durante instalación de Wireshark
   - Filtro: `usb.transfer_type == 0x00` (control), `usb.transfer_type == 0x03` (isochronous)
   - Útil para debug de negociación probe/commit

### Diagnóstico de problemas

| Síntoma | Causa probable | Solución |
|---------|---------------|----------|
| No aparece en devmgmt | Descriptors inválidos o USB no inicializado | Revisar IAD, verificar `tud_task()` se llama |
| Aparece con error (!) | Descriptor malformado | Comparar con USBView contra webcam real |
| Enumera pero no hay video | Probe/Commit negotiation falla | Verificar `GET_CUR`/`SET_CUR` de VS_PROBE_CONTROL |
| Video corrupto/verde | Formato incorrecto (no YUY2 válido) | Verificar conversión RGB→YUY2, byte order |
| Se congela después de N frames | Buffer overrun o falta `tud_task()` | Verificar double buffer, rate de llamadas |
| DS se congela | Stack overflow o conflicto de memoria | Verificar tamaño de buffers, linker script |
| USB se desconecta solo | Bug de reset del DSpico | Power cycle completo |

### Indicadores de problemas por capa

**Problema en DESCRIPTORS:**
- USBView muestra estructura incompleta o campos con valores 0
- Windows carga driver genérico (WinUSB) en vez de usbvideo.sys
- `dmesg` en Linux mostraría "unknown device class"

**Problema en STREAMING:**
- Descriptors se ven bien en USBView
- App Cámara abre pero pantalla negra
- Wireshark muestra paquetes isochronous vacíos o sin UVC payload header

**Problema en TIMING:**
- Video se ve pero con artefactos, tearing, o frame drops
- Wireshark muestra gaps en transferencias isochronous
- Solución: ajustar frame_skip, verificar que `tud_task()` se llama suficientemente seguido

---

## ESTRUCTURA FINAL DE CARPETAS

```
/home/user/projects/ds-uvc-capture/
├── GBARunner2/                      # Fork modificado
│   ├── Makefile
│   ├── platform/                    # TinyUSB platform (copiado de dspico-usb-examples)
│   ├── arm9/
│   │   ├── Makefile                 # Modificado: agregar usb_uvc sources
│   │   └── source/
│   │       ├── usb_uvc/
│   │       │   ├── uvc_capture.h
│   │       │   ├── uvc_capture.cpp
│   │       │   ├── uvc_descriptors.c
│   │       │   └── tusb_config.h
│   │       └── emu/
│   │           └── irq.s           # Modificado: hook VBlank
│   ├── arm7/
│   │   └── source/
│   │       └── main.cpp            # Modificado: agregar FIFO USB handler
│   └── common/
│       └── fifo.h                  # Modificado: agregar UVC FIFO commands
├── dspico-usb-examples/             # Clonado, referencia + usb-uvc dummy
│   ├── platform/
│   ├── usb-speaker/
│   ├── usb-video/                   # REFERENCIA CLAVE
│   └── usb-uvc/                     # Nuestro dummy de color bars
├── dspico-firmware/                 # Clonado, para docs/commands.md
└── tinyusb-ref/                     # Clonado, referencia de video_capture example
```

---

## RESUMEN DE ORDEN DE TRABAJO

```
Milestone 1 (Toolchain)
  └─ Instalar devkitPro → Compilar GBARunner2 → Compilar usb-speaker
      └─ Estudiar usb-video existente y platform/

Milestone 2 (UVC Dummy)
  └─ Crear usb-uvc basado en usb-video → Color bars
      └─ Probar en DS real → Windows detecta webcam

Milestone 3 (Integrar en GBARunner2)
  └─ Copiar platform + UVC al build de GBARunner2
      └─ Asegurar que emulador + USB coexisten

Milestone 4 (Frame real)
  └─ Hook VBlank → Leer VRAM_C → RGB555 via E8 al RP2040
      └─ RP2040 convierte a YUY2 → USB → OBS muestra juego real
```

---

## SIGUIENTE INFO QUE NECESITO DE TI (opcional)

Una vez que completes el Milestone 1, necesitaré que me confirmes:

1. **¿Qué contiene exactamente `dspico-usb-examples/usb-video/`?** - Si ya tiene UVC descriptors y streaming, podemos reusar el 90% del código para el Milestone 2 en vez de escribir desde cero.

2. **¿Qué contiene `dspico-firmware/docs/commands.md`?** - Los comandos E8/E9 exactos, sus parámetros, y si hay un comando específico para "start USB mode" o similar.

3. **¿Qué contiene `dspico-usb-examples/platform/`?** - Es el glue entre TinyUSB y el card bus del DS. Necesitamos saber si soporta endpoints isochronous o solo bulk.

4. **Confirmar mapeo de VRAM_C en GBARunner2** - Necesito verificar que VRAM_C no esté siendo usada para otra cosa por el emulador. Revisar `arm9/source/setup.s` y los bloques VRAM asignados.

5. **Versión de firmware DSpico** - Algunas versiones más recientes del firmware pueden tener mejor soporte USB. Verificar qué versión tienes flasheada.
