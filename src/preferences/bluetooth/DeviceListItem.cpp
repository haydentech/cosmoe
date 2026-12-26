#include "DeviceListItem.h"

#include <algorithm>
#include <string.h>

#include <View.h>

#include "DeviceClass.h"


#define INSETS 5
#define TEXT_ROWS 2

namespace Bluetooth {


DeviceListItem::DeviceListItem(const BluetoothDeviceInfo& device)
	:
	BListItem(),
	fDevice(device),
	fConnectionState(DISCONNECTED)
{
}


DeviceListItem::~DeviceListItem()
{
}


void
DeviceListItem::SetDevice(const BluetoothDeviceInfo& device)
{
	fDevice = device;
}


void
DeviceListItem::DrawItem(BView* owner, BRect itemRect, bool complete)
{
	rgb_color kBlack = { 0, 0, 0, 255 };
	rgb_color kHighlight = { 156, 154, 156, 255 };

	if (IsSelected() || complete) {
		rgb_color color;
		if (IsSelected())
			color = kHighlight;
		else
			color = owner->ViewColor();

		owner->SetHighColor(color);
		owner->SetLowColor(color);
		owner->FillRect(itemRect);
		owner->SetHighColor(kBlack);
	} else {
		owner->SetLowColor(owner->ViewColor());
	}

	font_height fontInfo;
	be_plain_font->GetHeight(&fontInfo);

	BPoint point = BPoint(itemRect.left + DeviceClass::PixelsForIcon
		+ 2 * INSETS, itemRect.bottom - fontInfo.descent + 1);
	owner->SetFont(be_fixed_font);
	owner->SetHighColor(kBlack);
	owner->MovePenTo(point);

	BString secondLine;
	secondLine << fDevice.address << "   ";
	DeviceClass deviceClass(fDevice.deviceClass);
	deviceClass.GetMajorDeviceClass(secondLine);
	secondLine << " / ";
	deviceClass.GetMinorDeviceClass(secondLine);

	owner->DrawString(secondLine.String());

	point -= BPoint(0, (fontInfo.ascent + fontInfo.descent
		+ fontInfo.leading) + INSETS);

	owner->SetFont(be_plain_font);
	owner->MovePenTo(point);
	owner->DrawString(fDevice.DisplayName().String());

	deviceClass.Draw(owner, BPoint(itemRect.left, itemRect.top));

	owner->SetHighColor(kBlack);
}


void
DeviceListItem::Update(BView* owner, const BFont* font)
{
	BListItem::Update(owner, font);

	font_height height;
	font->GetHeight(&height);
	float textHeight = (height.ascent + height.descent + height.leading)
		* TEXT_ROWS + (TEXT_ROWS + 1) * INSETS;
	SetHeight(std::max(textHeight, DeviceClass::PixelsForIcon
		+ 2 * INSETS));
}


int
DeviceListItem::Compare(const void* firstArg, const void* secondArg)
{
	const DeviceListItem* item1 = *static_cast<const DeviceListItem* const *>
		(firstArg);
	const DeviceListItem* item2 = *static_cast<const DeviceListItem* const *>
		(secondArg);

	return strcmp(item1->fDevice.address.String(),
		item2->fDevice.address.String());
}


void
DeviceListItem::SetConnectionState(ConnectionState connectionState)
{
	fConnectionState = connectionState;
}


DeviceListItem::ConnectionState
DeviceListItem::GetConnectionState() const
{
	return fConnectionState;
}


}	// namespace Bluetooth
