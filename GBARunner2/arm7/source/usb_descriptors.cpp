#include <nds.h>
#include "dspico/usb_string_desc.h"
#include "tusb.h"
#include "usb_descriptors.h"

#define USB_VID   0xCafe
#define USB_PID   0x4001
#define USB_BCD   0x0200

enum
{
	STRID_LANGID = 0,
	STRID_MANUFACTURER,
	STRID_PRODUCT,
	STRID_SERIAL,
	STRID_CDC_INTERFACE
};

const u8* tud_descriptor_device_cb(void)
{
	static const tusb_desc_device_t deviceDescriptor =
	{
		.bLength            = sizeof(tusb_desc_device_t),
		.bDescriptorType    = TUSB_DESC_DEVICE,
		.bcdUSB             = USB_BCD,
		.bDeviceClass       = TUSB_CLASS_MISC,
		.bDeviceSubClass    = MISC_SUBCLASS_COMMON,
		.bDeviceProtocol    = MISC_PROTOCOL_IAD,
		.bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,
		.idVendor           = USB_VID,
		.idProduct          = USB_PID,
		.bcdDevice          = 0x0100,
		.iManufacturer      = STRID_MANUFACTURER,
		.iProduct           = STRID_PRODUCT,
		.iSerialNumber      = STRID_SERIAL,
		.bNumConfigurations = 0x01
	};
	return (const u8*)&deviceDescriptor;
}

enum
{
	ITF_NUM_CDC = 0,
	ITF_NUM_CDC_DATA,
	ITF_NUM_TOTAL
};

#define EPNUM_CDC_NOTIF   0x81
#define EPNUM_CDC_OUT     0x02
#define EPNUM_CDC_IN      0x82

#define CONFIG_TOTAL_LEN  (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN)

const u8* tud_descriptor_configuration_cb(u8 index)
{
	(void)index;

	static const u8 configDescriptor[] =
	{
		TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_TOTAL_LEN, 0x00, 100),
		TUD_CDC_DESCRIPTOR(ITF_NUM_CDC, STRID_CDC_INTERFACE, EPNUM_CDC_NOTIF, 8, EPNUM_CDC_OUT, EPNUM_CDC_IN, 64),
	};

	return configDescriptor;
}

const u16* tud_descriptor_string_cb(u8 index, u16 langid)
{
	switch (index)
	{
		case STRID_LANGID:
		{
			static const UsbStringDescriptor<2> descriptor(0x0409);
			return (const u16*)&descriptor;
		}
		case STRID_MANUFACTURER:
			return USB_STRING_DESCRIPTOR(u"GBARunner2-CDC");
		case STRID_PRODUCT:
			return USB_STRING_DESCRIPTOR(u"GBA Capture CDC");
		case STRID_SERIAL:
			return USB_STRING_DESCRIPTOR(u"000000001");
		case STRID_CDC_INTERFACE:
			return USB_STRING_DESCRIPTOR(u"GBA Capture CDC Data");
		default:
			return nullptr;
	}
}
