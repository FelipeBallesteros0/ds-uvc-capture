#include <nds.h>
#include "dspico_card.h"
#include "dspico_usb.h"
#include "tusb.h"
#include "device/dcd.h"
#include "dspico_usb_out_ep.h"

void DSPicoUsbOutEndpoint::BeginTransfer(u8* buffer, u32 length)
{
    _buffer = buffer;
    _bufferLength = length;
    _bufferOffset = 0;
    _totalReceived = 0;
    _currentDSPicoBuffer = 0;
    _transferActive = true;
    u32 firstReceiveLength = _bufferLength;
    if (firstReceiveLength > 512) firstReceiveLength = 512;

    card_romSetCmd(DSPICO_CMD_USB_COMMAND_BEGIN_TRANSFER(_endpointAddress, _currentDSPicoBuffer, firstReceiveLength));
    card_romStartXfer(DSPICO_USB_DEFAULT_COMMAND_SETTINGS, false);
    card_romWaitBusy();
}

void DSPicoUsbOutEndpoint::ProcessTransferCompleteEvent(u32 transferredBytes)
{
    if (_transferActive)
    {
        _totalReceived += transferredBytes;
        int length = _bufferLength - _bufferOffset - 512;
        if (length > 512) length = 512;

        if (transferredBytes == 512 && length > 0)
        {
            card_romSetCmd(DSPICO_CMD_USB_COMMAND_BEGIN_TRANSFER(_endpointAddress, 1 - _currentDSPicoBuffer, length));
            card_romStartXfer(DSPICO_USB_DEFAULT_COMMAND_SETTINGS, false);
            card_romWaitBusy();
        }

        ReceiveUsbBlock();

        if (transferredBytes < 512 || length <= 0)
        {
            dcd_event_xfer_complete(0, _endpointAddress, _bufferOffset, XFER_RESULT_SUCCESS, false);
            _transferActive = false;
        }
    }
    else
    {
        dcd_event_xfer_complete(0, _endpointAddress, transferredBytes, XFER_RESULT_SUCCESS, false);
    }
}

void DSPicoUsbOutEndpoint::ReceiveUsbBlock()
{
    u32 length = _totalReceived - _bufferOffset;
    if (length > 0)
    {
        if (length > 512) length = 512;

        if (length == 512)
        {
            REG_DMA3SAD = (u32)&REG_MCD1;
            REG_DMA3DAD = (u32)(_buffer + _bufferOffset);
            REG_DMA3CNT = 0xA7000001;
        }
        card_romSetCmd(DSPICO_CMD_USB_READ_DATA(_currentDSPicoBuffer, _endpointAddress));
        card_romStartXfer(MCCNT1_DIR_READ | MCCNT1_RESET_OFF | MCCNT1_CLK_6_7_MHZ | MCCNT1_LEN_512 | MCCNT1_CMD_SCRAMBLE |
            MCCNT1_LATENCY2(4) | MCCNT1_CLOCK_SCRAMBLER | MCCNT1_LATENCY1(0), false);
        if (length == 512)
        {
            card_romWaitBusy();
            REG_DMA3CNT = 0;
        }
        else
        {
            card_romCpuRead((u32*)(_buffer + _bufferOffset), (length + 3) >> 2);
        }

        _bufferOffset += length;
        _currentDSPicoBuffer = 1 - _currentDSPicoBuffer;
    }
}
