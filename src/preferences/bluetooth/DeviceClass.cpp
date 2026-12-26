#include "DeviceClass.h"

#include <View.h>


DeviceClass::DeviceClass(uint32 value)
	:
	fValue(value)
{
}


void
DeviceClass::GetMajorDeviceClass(BString& text) const
{
	const char* name = "Miscellaneous";
	switch (MajorDeviceClass()) {
		case 0x00: name = "Miscellaneous"; break;
		case 0x01: name = "Computer"; break;
		case 0x02: name = "Phone"; break;
		case 0x03: name = "LAN/Network Access Point"; break;
		case 0x04: name = "Audio/Video"; break;
		case 0x05: name = "Peripheral"; break;
		case 0x06: name = "Imaging"; break;
		case 0x07: name = "Wearable"; break;
		case 0x08: name = "Toy"; break;
		case 0x09: name = "Health"; break;
		case 0x1f: name = "Uncategorized"; break;
	}
	text << name;
}


void
DeviceClass::GetMinorDeviceClass(BString& text) const
{
	uint8 major = MajorDeviceClass();
	uint8 minor = MinorDeviceClass();
	const char* name = "Unknown";

	switch (major) {
		case 0x01:
			switch (minor) {
				case 0x01: name = "Desktop workstation"; break;
				case 0x02: name = "Server-class computer"; break;
				case 0x03: name = "Laptop"; break;
				case 0x04: name = "Handheld PC/PDA"; break;
				case 0x05: name = "Palmtop PC/PDA"; break;
				case 0x06: name = "Wearable computer"; break;
				case 0x07: name = "Tablet"; break;
				default: name = "Computer"; break;
			}
			break;
		case 0x02:
			switch (minor) {
				case 0x01: name = "Cellular"; break;
				case 0x02: name = "Cordless"; break;
				case 0x03: name = "Smart phone"; break;
				case 0x04: name = "Wired modem or voice gateway"; break;
				case 0x05: name = "Common ISDN access"; break;
				default: name = "Phone"; break;
			}
			break;
		case 0x04:
			switch (minor) {
				case 0x01: name = "Wearable headset"; break;
				case 0x02: name = "Hands-free"; break;
				case 0x03: name = "Microphone"; break;
				case 0x04: name = "Loudspeaker"; break;
				case 0x05: name = "Headphones"; break;
				case 0x06: name = "Portable audio"; break;
				case 0x07: name = "Car audio"; break;
				case 0x08: name = "Set-top box"; break;
				case 0x09: name = "HiFi audio device"; break;
				case 0x0a: name = "VCR"; break;
				case 0x0b: name = "Video camera"; break;
				case 0x0c: name = "Camcorder"; break;
				case 0x0d: name = "Video monitor"; break;
				case 0x0e: name = "Video display and loudspeaker"; break;
				case 0x0f: name = "Video conferencing"; break;
				case 0x10: name = "Gaming/Toy"; break;
				default: name = "Audio/Video"; break;
			}
			break;
		case 0x05:
			if (minor & 0x04) name = "Keyboard";
			else if (minor & 0x08) name = "Pointing device";
			else if (minor & 0x10) name = "Combo keyboard/pointing device";
			else name = "Peripheral";
			break;
		case 0x06:
			switch (minor) {
				case 0x01: name = "Display"; break;
				case 0x02: name = "Camera"; break;
				case 0x03: name = "Scanner"; break;
				case 0x04: name = "Printer"; break;
				default: name = "Imaging"; break;
			}
			break;
		default:
			name = "Uncategorized";
			break;
	}

	text << name;
}


void
DeviceClass::GetServiceClass(BString& text) const
{
	static const struct {
		uint16 bit;
		const char* name;
	} services[] = {
		{ 0x0001, "Limited Discoverable" },
		{ 0x0008, "Positioning" },
		{ 0x0010, "Networking" },
		{ 0x0020, "Rendering" },
		{ 0x0040, "Capturing" },
		{ 0x0080, "Object Transfer" },
		{ 0x0100, "Audio" },
		{ 0x0200, "Telephony" },
		{ 0x0400, "Information" },
	};

	uint16 value = ServiceClass();
	bool first = true;
	for (size_t i = 0; i < sizeof(services) / sizeof(services[0]); i++) {
		if ((value & services[i].bit) == 0)
			continue;
		if (!first)
			text << ", ";
		text << services[i].name;
		first = false;
	}

	if (first)
		text << "None";
}


void
DeviceClass::Draw(BView* owner, BPoint where) const
{
	BRect rect(where.x + 4, where.y + 4, where.x + 27, where.y + 27);

	rgb_color oldHighColor = owner->HighColor();
	float oldPenSize = owner->PenSize();

	owner->SetHighColor(38, 110, 190);
	owner->FillRoundRect(rect, 5, 5);

	// Draw a simple Bluetooth rune.
	owner->SetHighColor(255, 255, 255);
	owner->SetPenSize(2);
	float centerX = (rect.left + rect.right) / 2;
	owner->StrokeLine(BPoint(centerX, rect.top + 5),
		BPoint(centerX, rect.bottom - 5));
	owner->StrokeLine(BPoint(centerX, rect.top + 5),
		BPoint(rect.right - 6, rect.top + 10));
	owner->StrokeLine(BPoint(rect.right - 6, rect.top + 10),
		BPoint(rect.left + 6, rect.bottom - 10));
	owner->StrokeLine(BPoint(centerX, rect.bottom - 5),
		BPoint(rect.right - 6, rect.bottom - 10));
	owner->StrokeLine(BPoint(rect.right - 6, rect.bottom - 10),
		BPoint(rect.left + 6, rect.top + 10));

	owner->SetPenSize(oldPenSize);
	owner->SetHighColor(oldHighColor);
}
