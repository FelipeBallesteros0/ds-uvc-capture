#include <nds.h>
#include "dspico_card.h"
#include "dspico_usb.h"
#include "tusb.h"

#if CFG_TUD_ENABLED && CFG_TUSB_MCU == OPT_MCU_DSPICO

#include "device/dcd.h"
#include "dspico_usb_in_ep.h"
#include "dspico_usb_out_ep.h"

// El port original del M3 tenía 2 endpoints por dirección (UVC solo usaba
// el 0x81) y CDC necesita hasta el número 2 (0x81 notif, 0x02 OUT, 0x82 IN).
// El firmware soporta 16 por dirección (sUsbDataBuffers[32]); el límite era
// solo de este lado. Mantener en sintonía con TUP_DCD_ENDPOINT_MAX.
static DSPicoUsbInEndpoint sInEndpoints[3] = {
    DSPicoUsbInEndpoint(TUSB_DIR_IN_MASK | 0),
    DSPicoUsbInEndpoint(TUSB_DIR_IN_MASK | 1),
    DSPicoUsbInEndpoint(TUSB_DIR_IN_MASK | 2),
};

static DSPicoUsbOutEndpoint sOutEndpoints[3] = {
    DSPicoUsbOutEndpoint(0),
    DSPicoUsbOutEndpoint(1),
    DSPicoUsbOutEndpoint(2),
};

static void sendCommand(u64 command)
{
    card_romSetCmd(command);
    card_romStartXfer(DSPICO_USB_DEFAULT_COMMAND_SETTINGS, false);
    card_romWaitBusy();
}

// Called from main loop when card IRQ flag is set
extern "C" void dspico_process_usb_events(void)
{
    u32 event;
    bool lastEvent;
    do
    {
        card_romSetCmd(DSPICO_CMD_USB_GET_EVENT);
        card_romStartXfer(MCCNT1_DIR_READ | MCCNT1_RESET_OFF | MCCNT1_CLK_6_7_MHZ | MCCNT1_LEN_4 | MCCNT1_CMD_SCRAMBLE |
            MCCNT1_LATENCY2(4) | MCCNT1_CLOCK_SCRAMBLER | MCCNT1_READ_DATA_DESCRAMBLE | MCCNT1_LATENCY1(0), false);
        card_romCpuRead(&event, 1);

        lastEvent = (event >> 31) != 0;
        event &= ~(1u << 31);

        if (event == 0)
        {
            break;
        }
        else if ((event >> 30) == 1)
        {
            // USB_EVENT_SETUP_RECEIVED
            tusb_control_request_t setup;
            setup.wLength = (event >> 16) & 0x1FFF;
            u32 direction = (event >> 29) & 1;
            setup.wIndex = event & 0xFFFF;

            card_romSetCmd(DSPICO_CMD_USB_GET_EVENT);
            card_romStartXfer(MCCNT1_DIR_READ | MCCNT1_RESET_OFF | MCCNT1_CLK_6_7_MHZ | MCCNT1_LEN_4 | MCCNT1_CMD_SCRAMBLE |
                MCCNT1_LATENCY2(4) | MCCNT1_CLOCK_SCRAMBLER | MCCNT1_READ_DATA_DESCRAMBLE | MCCNT1_LATENCY1(0), false);
            card_romCpuRead(&event, 1);

            lastEvent = (event >> 31) != 0;
            event &= ~(1u << 31);
            setup.wValue = event & 0xFFFF;
            setup.bRequest = (event >> 16) & 0xFF;
            setup.bmRequestType = (event >> 24) & 0x7F;
            setup.bmRequestType_bit.direction = direction;
            dcd_event_setup_received(0, (const u8*)&setup, false);
        }
        else if ((event >> 28) == 2)
        {
            // USB_EVENT_SOF
            dcd_event_sof(0, event & 0x7FF, false);
        }
        else if ((event >> 28) == 3)
        {
            // USB_EVENT_XFER_COMPLETE
            u32 endpoint = event & 0xFF;
            u32 transferredBytes = (event >> 8) & 0x1FFF;
            if (tu_edpt_dir(endpoint) == TUSB_DIR_IN)
            {
                sInEndpoints[endpoint & 0x0F].ProcessTransferCompleteEvent(transferredBytes);
            }
            else
            {
                sOutEndpoints[endpoint & 0x0F].ProcessTransferCompleteEvent(transferredBytes);
            }
        }
        else if (event == 1)
        {
            dcd_event_bus_reset(0, TUSB_SPEED_FULL, false);
        }
        else if (event == 2)
        {
            dcd_event_bus_signal(0, DCD_EVENT_UNPLUGGED, false);
        }
        else if (event == 3)
        {
            dcd_event_bus_signal(0, DCD_EVENT_SUSPEND, false);
        }
        else if (event == 4)
        {
            dcd_event_bus_signal(0, DCD_EVENT_RESUME, false);
        }
    } while (!lastEvent);
}

/*------------------------------------------------------------------*/
/* Device API
 *------------------------------------------------------------------*/

bool dcd_init(uint8_t rhport, const tusb_rhport_init_t* rh_init)
{
    (void)rhport;
    (void)rh_init;

    // Habilitar el slot con IRQ de fin-de-transferencia (bit 19): así cada
    // comando nuestro encadena el procesado de eventos — la dinámica con la
    // que el M3 sí enumeraba. irq.s despacha bits 19 y 20 a irq_card.
    REG_MCCNT0 |= MCCNT0_ROM_XFER_IRQ | MCCNT0_ENABLE;

    sendCommand(DSPICO_CMD_USB_COMMAND_INIT);
    return true;
}

bool dcd_deinit(uint8_t rhport)
{
    (void)rhport;
    sendCommand(DSPICO_CMD_USB_COMMAND_DEINIT);
    return true;
}

void dcd_int_enable(uint8_t rhport)
{
    (void)rhport;
    sendCommand(DSPICO_CMD_USB_COMMAND_INTERRUPT_ENABLE);
    // Bit 20 = línea IREQ_MC del cartucho (RTOS_IRQ_DS_SLOTA_IREQ en
    // libtwl); bit 19 = fin de transferencia propia (encadena eventos)
    REG_IE |= (1 << 20) | (1 << 19);
}

void dcd_int_disable(uint8_t rhport)
{
    (void)rhport;
    REG_IE &= ~(1 << 20);
    sendCommand(DSPICO_CMD_USB_COMMAND_INTERRUPT_DISABLE);
}

void dcd_set_address(uint8_t rhport, uint8_t dev_addr)
{
    (void)rhport;
    (void)dev_addr;
    sendCommand(DSPICO_CMD_USB_COMMAND_BEGIN_SET_ADDRESS);
}

void dcd_remote_wakeup(uint8_t rhport)
{
    (void)rhport;
    sendCommand(DSPICO_CMD_USB_COMMAND_REMOTE_WAKEUP);
}

void dcd_connect(uint8_t rhport)
{
    (void)rhport;
    sendCommand(DSPICO_CMD_USB_COMMAND_CONNECT);
}

void dcd_disconnect(uint8_t rhport)
{
    (void)rhport;
    sendCommand(DSPICO_CMD_USB_COMMAND_DISCONNECT);
}

void dcd_sof_enable(uint8_t rhport, bool en)
{
    (void)rhport;
    sendCommand(en ? DSPICO_CMD_USB_COMMAND_SOF_ENABLE : DSPICO_CMD_USB_COMMAND_SOF_DISABLE);
}

/*------------------------------------------------------------------*/
/* Endpoint API
 *------------------------------------------------------------------*/

void dcd_edpt0_status_complete(uint8_t rhport, tusb_control_request_t const* request)
{
    (void)rhport;
    if (request->bmRequestType_bit.recipient == TUSB_REQ_RCPT_DEVICE &&
        request->bmRequestType_bit.type == TUSB_REQ_TYPE_STANDARD &&
        request->bRequest == TUSB_REQ_SET_ADDRESS)
    {
        sendCommand(DSPICO_CMD_USB_COMMAND_FINISH_SET_ADDRESS((u8)request->wValue));
    }
}

bool dcd_edpt_open(uint8_t rhport, tusb_desc_endpoint_t const* ep_desc)
{
    (void)rhport;
    sendCommand(DSPICO_CMD_USB_COMMAND_EP_OPEN(
        ep_desc->bEndpointAddress, ep_desc->wMaxPacketSize, ep_desc->bmAttributes.xfer));
    return true;
}

void dcd_edpt_close_all(uint8_t rhport)
{
    (void)rhport;
    sendCommand(DSPICO_CMD_USB_COMMAND_EP_CLOSE_ALL);
}

bool dcd_edpt_xfer(uint8_t rhport, uint8_t ep_addr, uint8_t* buffer, uint16_t total_bytes)
{
    (void)rhport;
    if (tu_edpt_dir(ep_addr) == TUSB_DIR_IN)
    {
        sInEndpoints[ep_addr & 0x0F].BeginTransfer(buffer, total_bytes);
    }
    else
    {
        sOutEndpoints[ep_addr & 0x0F].BeginTransfer(buffer, total_bytes);
    }
    return true;
}

void dcd_edpt_stall(uint8_t rhport, uint8_t ep_addr)
{
    (void)rhport;
    sendCommand(DSPICO_CMD_USB_COMMAND_EP_STALL(ep_addr));
}

void dcd_edpt_clear_stall(uint8_t rhport, uint8_t ep_addr)
{
    (void)rhport;
    sendCommand(DSPICO_CMD_USB_COMMAND_EP_CLEAR_STALL(ep_addr));
}

void dcd_edpt_close(uint8_t rhport, uint8_t ep_addr)
{
    (void)rhport;
    sendCommand(DSPICO_CMD_USB_COMMAND_EP_CLOSE(ep_addr));
}

#endif
