#include "BluetoothDeviceView.h"

#include <Catalog.h>
#include <LayoutBuilder.h>
#include <String.h>
#include <StringView.h>

#include "DeviceClass.h"


#undef B_TRANSLATION_CONTEXT
#define B_TRANSLATION_CONTEXT "Device View"


class ClassIconView : public BView {
public:
								ClassIconView()
									:
									BView("Icon", B_WILL_DRAW),
									fClass(0)
									{
										SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
									}

			void				SetClass(uint32 deviceClass)
									{
										fClass = deviceClass;
										Invalidate();
									}

	virtual	void				Draw(BRect updateRect)
									{
										DeviceClass(fClass).Draw(this,
											BPoint(0, 0));
									}

private:
			uint32				fClass;
};


BluetoothDeviceView::BluetoothDeviceView(uint32 flags)
	:
	BView("BluetoothDeviceView", flags | B_WILL_DRAW)
{
	fName = new BStringView("name", "");
	fName->SetFont(be_bold_font);
	fName->SetExplicitAlignment(BAlignment(B_ALIGN_LEFT, B_ALIGN_MIDDLE));

	fBdaddr = new BStringView("bdaddr", "");
	fBdaddr->SetExplicitAlignment(BAlignment(B_ALIGN_LEFT, B_ALIGN_MIDDLE));

	fClass = new BStringView("class", "- / -");
	fClass->SetExplicitAlignment(BAlignment(B_ALIGN_LEFT, B_ALIGN_MIDDLE));

	fClassService = new BStringView("ServiceClass",
		B_TRANSLATE("Service classes: "));
	fClassService->SetExplicitAlignment(BAlignment(B_ALIGN_LEFT,
		B_ALIGN_MIDDLE));

	fStatus = new BStringView("status", "");
	fStatus->SetExplicitAlignment(BAlignment(B_ALIGN_LEFT, B_ALIGN_MIDDLE));

	ClassIconView* icon = new ClassIconView();
	icon->SetExplicitMinSize(BSize(32, 32));
	icon->SetExplicitMaxSize(BSize(32, 32));
	fIcon = icon;

	BLayoutBuilder::Group<>(this, B_HORIZONTAL, 5)
		.SetInsets(10)
		.Add(fIcon)
		.AddGroup(B_VERTICAL, 0)
			.SetInsets(5)
			.Add(fName)
			.Add(fBdaddr)
			.Add(fClass)
			.Add(fClassService)
			.Add(fStatus)
		.End()
		.AddGlue()
	.End();
}


BluetoothDeviceView::~BluetoothDeviceView()
{
}


void
BluetoothDeviceView::_SetClass(uint32 deviceClass)
{
	DeviceClass deviceClassInfo(deviceClass);

	BString string(B_TRANSLATE("Service classes: "));
	deviceClassInfo.GetServiceClass(string);
	fClassService->SetText(string.String());

	string = "";
	deviceClassInfo.GetMajorDeviceClass(string);
	string << " / ";
	deviceClassInfo.GetMinorDeviceClass(string);
	fClass->SetText(string.String());

	static_cast<ClassIconView*>(fIcon)->SetClass(deviceClass);
}


void
BluetoothDeviceView::SetAdapter(const BluetoothAdapterInfo& adapter)
{
	if (adapter.address.Length() == 0 && adapter.path.Length() == 0)
		return;

	BString name = adapter.DisplayName();
	SetName(name.String());
	fName->SetText(name.String());
	fBdaddr->SetText(adapter.address.String());
	_SetClass(adapter.deviceClass);

	BString status;
	status << B_TRANSLATE("Powered: ")
		<< (adapter.powered ? B_TRANSLATE("yes") : B_TRANSLATE("no"))
		<< "   " << B_TRANSLATE("Discoverable: ")
		<< (adapter.discoverable ? B_TRANSLATE("yes") : B_TRANSLATE("no"));
	if (adapter.discovering)
		status << "   " << B_TRANSLATE("Discovering");
	fStatus->SetText(status.String());
}


void
BluetoothDeviceView::SetDevice(const BluetoothDeviceInfo& device)
{
	BString name = device.DisplayName();
	SetName(name.String());
	fName->SetText(name.String());
	fBdaddr->SetText(device.address.String());
	_SetClass(device.deviceClass);

	BString status;
	status << B_TRANSLATE("Paired: ")
		<< (device.paired ? B_TRANSLATE("yes") : B_TRANSLATE("no"))
		<< "   " << B_TRANSLATE("Connected: ")
		<< (device.connected ? B_TRANSLATE("yes") : B_TRANSLATE("no"))
		<< "   " << B_TRANSLATE("Trusted: ")
		<< (device.trusted ? B_TRANSLATE("yes") : B_TRANSLATE("no"));
	if (device.hasRSSI) {
		BString rssi;
		rssi.SetToFormat("   RSSI: %d dBm", (int)device.rssi);
		status << rssi;
	}
	fStatus->SetText(status.String());
}


void
BluetoothDeviceView::Clear()
{
	SetName("");
	fName->SetText("");
	fBdaddr->SetText("");
	fClass->SetText("- / -");
	fClassService->SetText(B_TRANSLATE("Service classes: "));
	fStatus->SetText("");
	static_cast<ClassIconView*>(fIcon)->SetClass(0);
}
