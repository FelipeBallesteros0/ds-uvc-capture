#include <nds.h>
#include <string.h>
#include "timer.h"
#include "sound.h"
#include "gbsound.h"
#include "save.h"
#include "dldi_handler.h"
#include "../../common/fifo.h"
#include "../../common/common_defs.s"
#include "rtc.h"
#include "tusb.h"
#include "usb_descriptors.h"

// RTC command bytes (removed from newer libnds/calico)
#ifndef READ_TIME_AND_DATE
#define READ_TIME_AND_DATE 0x65
#endif
#ifndef READ_STATUS_REG1
#define READ_STATUS_REG1 0x61
#endif

// RGB332: 1 byte por pixel
#define CDC_FRAME_SIZE (FRAME_WIDTH * FRAME_HEIGHT)
#define CDC_HEADER_SIZE 12

// Frame buffer compartido en main RAM - el ARM9 lo llena y manda la dirección
// por FIFO (0xAA550200). El .bss del ARM9 vive en VRAM, que el ARM7 no ve.
static u8* sFrameBuffer = nullptr;
static volatile bool sUsbInitialized = false;
static volatile bool sCardIrqPending = false;

// Estado del streaming DSFC: posición dentro de header+payload del frame actual
static u32 sTxOffset = 0;
static u32 sFrameNum = 0;
static u8 sHeader[CDC_HEADER_SIZE];

static bool sPrevTouchDown = false;

// USB event processing (bare-metal, defined in dspico_dcd.cpp)
extern "C" void dspico_process_usb_events(void);

// ---- Diagnóstico visual: parpadeo de backlights vía PMIC (SPI) ----
// libnds7 no está linkeado, así que acceso SPI directo. Quitar cuando la
// Fase 2 quede verificada.
#define DEBUG_LUCES 1
#if DEBUG_LUCES
#define REG_SPICNT  (*(vu16*)0x040001C0)
#define REG_SPIDATA (*(vu16*)0x040001C2)

static void spi_wait() { while (REG_SPICNT & 0x80); }

static u8 pmic_read(u8 reg)
{
	spi_wait();
	REG_SPICNT = 0x8802;        // SPI on, dispositivo PMIC, mantener CS, 1MHz
	REG_SPIDATA = 0x80 | reg;
	spi_wait();
	REG_SPICNT = 0x8002;        // último byte, soltar CS
	REG_SPIDATA = 0;
	spi_wait();
	return REG_SPIDATA & 0xFF;
}

static void pmic_write(u8 reg, u8 val)
{
	spi_wait();
	REG_SPICNT = 0x8802;
	REG_SPIDATA = reg & 0x7F;
	spi_wait();
	REG_SPICNT = 0x8002;
	REG_SPIDATA = val;
	spi_wait();
}

// n parpadeos de ambos backlights (bits 2-3 del registro 0 del PMIC)
static void debug_blink(int n, u32 medio_ciclo)
{
	u8 pm = pmic_read(0);
	for (int i = 0; i < n; i++)
	{
		pmic_write(0, pm & ~0x0C);
		for (volatile u32 j = 0; j < medio_ciclo; j++);
		pmic_write(0, pm | 0x0C);
		for (volatile u32 j = 0; j < medio_ciclo; j++);
	}
}
#else
static void debug_blink(int, u32) {}
#endif

extern "C" void __libnds_exit()
{
}

extern "C" void irq_vblank()
{
	u16 keyXY = REG_KEYXY;
	vram_cd->extKeys = ((keyXY & 3) << 10) | ((keyXY & 0xC0) << 6);
	bool touchDown = (keyXY & (1 << 6)) == 0;
	if(!sPrevTouchDown && touchDown)
	{
		vram_cd->openMenuIrqFlag = 1;
		REG_IPC_SYNC |= IPC_SYNC_IRQ_REQUEST;
	}
	sPrevTouchDown = touchDown;
}

extern "C" void irq_card()
{
	sCardIrqPending = true;
}

extern "C" void my_irq_handler();

static void usb_init(void)
{
	tusb_rhport_init_t dev_init = {
		.role = TUSB_ROLE_DEVICE,
		.speed = TUSB_SPEED_AUTO
	};
	tusb_init(0, &dev_init);
	sUsbInitialized = true;
}

static void cdc_build_header(void)
{
	// Formato DSFC (lo decodifica gba_capture_viewer.py):
	// magic(4) + width(2) + height(2) + frame_num(4), todo little-endian
	sHeader[0] = 'D'; sHeader[1] = 'S'; sHeader[2] = 'F'; sHeader[3] = 'C';
	sHeader[4] = FRAME_WIDTH & 0xFF;  sHeader[5] = FRAME_WIDTH >> 8;
	sHeader[6] = FRAME_HEIGHT & 0xFF; sHeader[7] = FRAME_HEIGHT >> 8;
	sHeader[8]  = sFrameNum & 0xFF;
	sHeader[9]  = (sFrameNum >> 8) & 0xFF;
	sHeader[10] = (sFrameNum >> 16) & 0xFF;
	sHeader[11] = (sFrameNum >> 24) & 0xFF;
}

static void usb_process(void)
{
	if (!sUsbInitialized)
		return;

	// Process card bus IRQ events
	if (sCardIrqPending)
	{
#if DEBUG_LUCES
		// Primer IRQ del cartucho (típicamente al conectar el cable):
		// 1 parpadeo corto
		static bool sFirstCardIrq = true;
		if (sFirstCardIrq)
		{
			sFirstCardIrq = false;
			debug_blink(1, 400000);
		}
#endif
		sCardIrqPending = false;
		dspico_process_usb_events();
	}
	else
	{
		// Sondeo de respaldo: la entrega del IRQ (IREQ_MC) no está llegando
		// en este entorno. Durante la enumeración (aún sin montar) sondeamos
		// en CADA pasada — Windows abandona si la respuesta a los SETUP
		// tarda; con "no reconocido" a 2048 pasadas quedó demostrado que el
		// sondeo lento no alcanza. Ya montado, bajamos el ritmo.
		static u32 sPollCounter = 0;
		u32 umbral = tud_mounted() ? 512 : 0;
		if (++sPollCounter > umbral)
		{
			sPollCounter = 0;
			dspico_process_usb_events();
		}
	}

	// Process TinyUSB event queue
	tud_task_ext(0, false);

	// Streaming continuo de frames DSFC mientras el host tenga el puerto abierto
	if (!sFrameBuffer || !tud_cdc_n_connected(0))
		return;

	while (true)
	{
		u32 avail = tud_cdc_n_write_available(0);
		if (avail == 0)
			break;

		if (sTxOffset < CDC_HEADER_SIZE)
		{
			if (sTxOffset == 0)
				cdc_build_header();
			u32 n = CDC_HEADER_SIZE - sTxOffset;
			if (n > avail) n = avail;
			sTxOffset += tud_cdc_n_write(0, &sHeader[sTxOffset], n);
		}
		else
		{
			u32 off = sTxOffset - CDC_HEADER_SIZE;
			u32 n = CDC_FRAME_SIZE - off;
			if (n > avail) n = avail;
			sTxOffset += tud_cdc_n_write(0, sFrameBuffer + off, n);
			if (sTxOffset >= CDC_HEADER_SIZE + CDC_FRAME_SIZE)
			{
				sTxOffset = 0;
				sFrameNum++;
			}
		}
	}
	tud_cdc_n_write_flush(0);
}

static void process_fifo_command(u32 cmd)
{
	u32 val;
	switch (cmd)
	{
		case 0xAA5500C4:
			gba_sound_notify_reset();
			break;
#ifdef ARM7_DLDI
		case 0xAA5500DF:
		{
			while (REG_FIFO_CNT & FIFO_CNT_EMPTY);
			uint32_t sector = REG_RECV_FIFO;
			while (REG_FIFO_CNT & FIFO_CNT_EMPTY);
			uint32_t count = REG_RECV_FIFO;
			while (REG_FIFO_CNT & FIFO_CNT_EMPTY);
			uint8_t* dst = (uint8_t*)REG_RECV_FIFO;
			dldi_handler_read_sectors(sector, count, dst);
			REG_SEND_FIFO = 0x55AAAA55;
			break;
		}
		case 0xAA5500F0:
		{
			while (REG_FIFO_CNT & FIFO_CNT_EMPTY);
			uint32_t sector = REG_RECV_FIFO;
			while (REG_FIFO_CNT & FIFO_CNT_EMPTY);
			uint32_t count = REG_RECV_FIFO;
			while (REG_FIFO_CNT & FIFO_CNT_EMPTY);
			uint8_t* src = (uint8_t*)REG_RECV_FIFO;
			dldi_handler_write_sectors(sector, count, src);
			REG_SEND_FIFO = 0x55AAAA55;
			break;
		}
#endif
		case 0xAA5500F8:
			while (REG_FIFO_CNT & FIFO_CNT_EMPTY);
			val = REG_RECV_FIFO;
			gba_sound_set_src(val);
			break;
		case 0xAA5500F9:
			gba_sound_fifo_update();
			break;
		case 0xAA5500FA:
		{
			while (REG_FIFO_CNT & FIFO_CNT_EMPTY);
			val = REG_RECV_FIFO;
			int reg = val & 0xFF;
			int len = (val >> 8) & 0x7;
			while (REG_FIFO_CNT & FIFO_CNT_EMPTY);
			val = REG_RECV_FIFO;
			for (int i = 0; i < len; i++)
			{
				if (reg == 0x82)
				{
					gbs_setMixVolume(val & 3);
					gbas_updateVolume(val & 0xFF);
				}
				else if (reg == 0x83)
					gbas_updateMixConfig(val & 0xFF);
				else
					gbs_writeReg(reg, val & 0xFF);
				reg++;
				val >>= 8;
			}
			break;
		}
		case 0xAA5500FF:
		{
			while (REG_FIFO_CNT & FIFO_CNT_EMPTY);
			val = REG_RECV_FIFO;
			if (val & 0x80000000)
				gba_sound_resync();
			int volume = val & 0x7F;
			REG_SOUNDCNT = (REG_SOUNDCNT & ~0x7F) | volume;
			break;
		}
		case 0xAA550100:
		{
			u8 dateTime[8];
			u8 cmd2 = READ_TIME_AND_DATE;
			rtc_doTransfer(&cmd2, 1, dateTime, 7);
			cmd2 = READ_STATUS_REG1;
			rtc_doTransfer(&cmd2, 1, &dateTime[7], 1);
			REG_SEND_FIFO = *(u32*)&dateTime[0];
			REG_SEND_FIFO = *(u32*)&dateTime[4];
			break;
		}
		case 0x040000A0:
			while (REG_FIFO_CNT & FIFO_CNT_EMPTY);
			val = REG_RECV_FIFO;
			gba_sound_fifo_write(val);
			break;
		case 0x04000100:
		{
			while (REG_FIFO_CNT & FIFO_CNT_EMPTY);
			val = REG_RECV_FIFO;
			gbas_soundTimerUpdated(0, val >> 16, val & 0xFFFF);
			break;
		}
		case 0x04000102:
		{
			while (REG_FIFO_CNT & FIFO_CNT_EMPTY);
			val = REG_RECV_FIFO;
			gbas_soundTimerControlUpdated(0, val & 0xFFFF);
			break;
		}
		case 0x04000104:
		{
			while (REG_FIFO_CNT & FIFO_CNT_EMPTY);
			val = REG_RECV_FIFO;
			gbas_soundTimerUpdated(1, val >> 16, val & 0xFFFF);
			break;
		}
		case 0x04000106:
		{
			while (REG_FIFO_CNT & FIFO_CNT_EMPTY);
			val = REG_RECV_FIFO;
			gbas_soundTimerControlUpdated(1, val & 0xFFFF);
			break;
		}
		case 0x04000108:
		case 0x0400010A:
		case 0x0400010C:
		case 0x0400010E:
		{
			while (REG_FIFO_CNT & FIFO_CNT_EMPTY);
			val = REG_RECV_FIFO;
			break;
		}
		// Frame buffer de captura: el ARM9 manda la dirección DESPUÉS de
		// cedernos el Slot-1 (EXMEMCNT). Recién aquí es seguro tocar el bus
		// del cartucho — usb_init en el arranque giraba para siempre porque
		// el ARM9 aún era dueño del bus (pantallas negras).
		case 0xAA550200:
		{
			while (REG_FIFO_CNT & FIFO_CNT_EMPTY);
			sFrameBuffer = (u8*)REG_RECV_FIFO;
			// 1 parpadeo largo: comando recibido (el ARM9 cedió el bus)
			debug_blink(1, 3000000);
			if (!sUsbInitialized)
				usb_init();
			// 2 parpadeos: usb_init (dcd_init + sendCommand) sobrevivió
			debug_blink(2, 1200000);
			break;
		}
	}
}

int main()
{
	REG_IME = 0;
	REG_IE = 0;
	REG_IF = ~0;

	*((vu32*)0x0380FFFC) = (vu32)&my_irq_handler;

#if defined(USE_DSI_16MB)
	*((vu32*)0x04004008) = (*((vu32*)0x04004008) & ~(3 << 14)) | (2 << 14);
#elif defined(USE_3DS_32MB)
	*((vu32*)0x04004008) = (*((vu32*)0x04004008) & ~(3 << 14)) | (3 << 14);
#endif

	REG_IME = 1;

	REG_IPC_FIFO_CR = IPC_FIFO_ENABLE | IPC_FIFO_SEND_CLEAR;
	do
	{
		while (REG_FIFO_CNT & FIFO_CNT_EMPTY);
	}
	while (REG_RECV_FIFO != 0xAA5555AA);

#ifdef ARM7_DLDI
	while (REG_FIFO_CNT & FIFO_CNT_EMPTY);
	uint8_t* dldi_src = (uint8_t*)REG_RECV_FIFO;
	memcpy((void*)0x0380A800, dldi_src, 16 * 1024);
	if (!dldi_handler_init())
	{
		REG_SEND_FIFO = 0x46494944;
		while (1);
	}
#endif

	gba_sound_init();
	gbs_init();
	gba_save_init();

	// Enable VBlank IRQ
	REG_DISPSTAT |= DISP_VBLANK_IRQ;
	REG_IE |= IRQ_VBLANK;

	// USB NO se inicializa aquí: el ARM9 todavía es dueño del Slot-1 (menú,
	// carga de ROM). Se inicializa al recibir 0xAA550200, cuando el ARM9 ya
	// cedió el bus. El card IRQ lo habilita dcd_int_enable en ese momento.

	// Send ready signal to ARM9
	REG_SEND_FIFO = 0x55AAAA55;

	// Main loop - non-blocking polling
	while (1)
	{
		// Process USB
		usb_process();

		// Process FIFO commands from ARM9 (non-blocking)
		if (!(REG_FIFO_CNT & FIFO_CNT_EMPTY))
		{
			u32 cmd = REG_RECV_FIFO;
			process_fifo_command(cmd);
		}
	}
	return 0;
}
