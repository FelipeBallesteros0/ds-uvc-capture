#pragma once
#include "usb_descriptors.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef BOARD_TUD_RHPORT
#define BOARD_TUD_RHPORT      0
#endif

#ifndef BOARD_TUD_MAX_SPEED
#define BOARD_TUD_MAX_SPEED   OPT_MODE_DEFAULT_SPEED
#endif

#ifndef CFG_TUSB_MCU
#define CFG_TUSB_MCU          OPT_MCU_DSPICO
#endif

// CDC usa endpoints hasta el número 2 (0x81 notif, 0x02 OUT, 0x82 IN);
// con 2 solo se cubría EP0+EP1 (lo que necesitaba UVC)
#define TUP_DCD_ENDPOINT_MAX    3

#ifndef CFG_TUSB_OS
#define CFG_TUSB_OS           OPT_OS_CUSTOM
#endif

#ifndef CFG_TUSB_DEBUG
#define CFG_TUSB_DEBUG        0
#endif

#define CFG_TUD_ENABLED       1

#define CFG_TUD_MAX_SPEED     BOARD_TUD_MAX_SPEED

#ifndef CFG_TUSB_MEM_SECTION
#define CFG_TUSB_MEM_SECTION
#endif

#ifndef CFG_TUSB_MEM_ALIGN
#define CFG_TUSB_MEM_ALIGN          __attribute__ ((aligned(4)))
#endif

#ifndef CFG_TUD_ENDPOINT0_SIZE
#define CFG_TUD_ENDPOINT0_SIZE    64
#endif

// Clase CDC para el streaming de captura (el UVC de M3 queda para la Fase 5).
// TX de 512: el commit "CDC screen capture: 5 FPS" encontró óptimo ese tamaño.
#define CFG_TUD_CDC              1
#define CFG_TUD_CDC_RX_BUFSIZE   64
#define CFG_TUD_CDC_TX_BUFSIZE   512
#define CFG_TUD_CDC_EP_BUFSIZE   64

#ifdef __cplusplus
}
#endif
