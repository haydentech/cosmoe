#include "ExtendedLocalDeviceView.h"

#include <Alert.h>
#include <Catalog.h>
#include <CheckBox.h>
#include <LayoutBuilder.h>

#include "defs.h"


#undef B_TRANSLATION_CONTEXT
#define B_TRANSLATION_CONTEXT "Extended local device view"


ExtendedLocalDeviceView::ExtendedLocalDeviceView(uint32 flags)
	:
	BView("ExtendedLocalDeviceView", flags | B_WILL_DRAW),
	fHasAdapter(false)
{
	fDeviceView = new BluetoothDeviceView();

	fDiscoverable = new BCheckBox("Discoverable",
		B_TRANSLATE("Discoverable"), new BMessage(SET_DISCOVERABLE));
	fPowered = new BCheckBox("Powered",
		B_TRANSLATE("Powered"), new BMessage(SET_POWERED));

	SetEnabled(false);

	BLayoutBuilder::Group<>(this, B_VERTICAL, 0)
		.SetInsets(5)
		.Add(fDeviceView)
		.AddGroup(B_HORIZONTAL, 0)
			.SetInsets(5)
			.Add(fDiscoverable)
			.Add(fPowered)
		.End()
	.End();
}


ExtendedLocalDeviceView::~ExtendedLocalDeviceView()
{
}


void
ExtendedLocalDeviceView::SetAdapter(const BluetoothAdapterInfo& adapter)
{
	fAdapter = adapter;
	fHasAdapter = true;

	fDeviceView->SetAdapter(adapter);
	fDiscoverable->SetValue(adapter.discoverable ? 1 : 0);
	fPowered->SetValue(adapter.powered ? 1 : 0);
	SetEnabled(true);
}


void
ExtendedLocalDeviceView::ClearAdapter()
{
	fHasAdapter = false;
	fAdapter = BluetoothAdapterInfo();

	fDeviceView->Clear();
	fDiscoverable->SetValue(0);
	fPowered->SetValue(0);
	SetEnabled(false);
}


void
ExtendedLocalDeviceView::AttachedToWindow()
{
	fDiscoverable->SetTarget(this);
	fPowered->SetTarget(this);
}


void
ExtendedLocalDeviceView::_ShowError(const char* message)
{
	if (message == NULL || message[0] == '\0')
		message = B_TRANSLATE("The Bluetooth operation failed.");

	BAlert* alert = new BAlert(B_TRANSLATE("Bluetooth"), message,
		B_TRANSLATE("OK"));
	alert->Go();
}


void
ExtendedLocalDeviceView::MessageReceived(BMessage* message)
{
	if (!fHasAdapter || gBluetoothBackend == NULL) {
		BView::MessageReceived(message);
		return;
	}

	switch (message->what) {
		case SET_DISCOVERABLE:
		{
			bool discoverable = fDiscoverable->Value() != 0;
			if (gBluetoothBackend->SetAdapterDiscoverable(fAdapter,
					discoverable) != B_OK) {
				_ShowError(gBluetoothBackend->LastError().String());
				fDiscoverable->SetValue(fAdapter.discoverable ? 1 : 0);
			} else
				fAdapter.discoverable = discoverable;
			break;
		}

		case SET_POWERED:
		{
			bool powered = fPowered->Value() != 0;
			if (gBluetoothBackend->SetAdapterPowered(fAdapter, powered)
					!= B_OK) {
				_ShowError(gBluetoothBackend->LastError().String());
				fPowered->SetValue(fAdapter.powered ? 1 : 0);
			} else
				fAdapter.powered = powered;
			break;
		}

		default:
			BView::MessageReceived(message);
			break;
	}
}


void
ExtendedLocalDeviceView::SetEnabled(bool value)
{
	if (fDiscoverable != NULL)
		fDiscoverable->SetEnabled(value);
	if (fPowered != NULL)
		fPowered->SetEnabled(value);
}
