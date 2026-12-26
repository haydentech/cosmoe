#include "BluetoothSettingsView.h"

#include <Alert.h>
#include <Catalog.h>
#include <LayoutBuilder.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <Slider.h>
#include <String.h>
#include <TextControl.h>

#include <string.h>

#include "defs.h"
#include "ExtendedLocalDeviceView.h"


#undef B_TRANSLATION_CONTEXT
#define B_TRANSLATION_CONTEXT "Settings view"


BluetoothSettingsView::BluetoothSettingsView(const char* name)
	:
	BView(name, 0),
	fHasActiveAdapter(false),
	fLocalDevicesMenu(NULL)
{
	fSettings.LoadSettings();

	fLocalDevicesMenu = new BPopUpMenu(B_TRANSLATE("Pick device"
		B_UTF8_ELLIPSIS));
	fLocalDevicesMenuField = new BMenuField("devices",
		B_TRANSLATE("Local devices found on system:"),
		fLocalDevicesMenu);

	fFriendlyName = new BTextControl("FriendlyName",
		B_TRANSLATE("Friendly name:"), "",
		new BMessage(kMsgSetFriendlyName));

	BString label(B_TRANSLATE("Default inquiry time:"));
	label << " " << fSettings.InquiryTime();
	fInquiryTimeControl = new BSlider("time", label.String(),
		new BMessage(kMsgSetInquiryTime), 15, 61, B_HORIZONTAL);
	fInquiryTimeControl->SetLimitLabels(B_TRANSLATE("15 secs"),
		B_TRANSLATE("61 secs"));
	fInquiryTimeControl->SetHashMarks(B_HASH_MARKS_BOTTOM);
	fInquiryTimeControl->SetHashMarkCount(20);
	fInquiryTimeControl->SetEnabled(true);
	fInquiryTimeControl->SetValue(fSettings.InquiryTime());

	fExtDeviceView = new ExtendedLocalDeviceView();

	_BuildLocalDevicesMenu();

	BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_SMALL_SPACING)
		.SetInsets(B_USE_WINDOW_SPACING)
		.Add(fFriendlyName)
		.Add(fInquiryTimeControl)
		.Add(fLocalDevicesMenuField)
		.Add(fExtDeviceView)
		.End();
}


BluetoothSettingsView::~BluetoothSettingsView()
{
	fSettings.SaveSettings();
}


void
BluetoothSettingsView::AttachedToWindow()
{
	if (Parent() != NULL)
		SetViewColor(Parent()->ViewColor());
	else
		SetViewUIColor(B_PANEL_BACKGROUND_COLOR);

	fLocalDevicesMenu->SetTargetForItems(this);
	fInquiryTimeControl->SetTarget(this);
	fFriendlyName->SetTarget(this);
}


void
BluetoothSettingsView::_ShowError(const char* message)
{
	if (message == NULL || message[0] == '\0')
		message = B_TRANSLATE("The Bluetooth operation failed.");

	BAlert* alert = new BAlert(B_TRANSLATE("Bluetooth"), message,
		B_TRANSLATE("OK"));
	alert->Go();
}


void
BluetoothSettingsView::_UpdateActiveAdapter()
{
	if (fHasActiveAdapter) {
		fFriendlyName->SetEnabled(true);
		fFriendlyName->SetText(fActiveAdapter.DisplayName().String());
		fExtDeviceView->SetAdapter(fActiveAdapter);
		fSettings.SetPickedDevice(fActiveAdapter.address.String());
	} else {
		fFriendlyName->SetEnabled(false);
		fFriendlyName->SetText("");
		fExtDeviceView->ClearAdapter();
	}
}


void
BluetoothSettingsView::_BuildLocalDevicesMenu()
{
	while (fLocalDevicesMenu->CountItems() > 0) {
		BMenuItem* item = fLocalDevicesMenu->RemoveItem((int32)0);
		delete item;
	}

	fHasActiveAdapter = false;
	fActiveAdapter = BluetoothAdapterInfo();

	std::vector<BluetoothAdapterInfo> adapters;
	if (gBluetoothBackend != NULL && gBluetoothBackend->IsAvailable())
		gBluetoothBackend->ListAdapters(adapters);

	int32 activeIndex = -1;
	if (!adapters.empty()) {
		const char* picked = fSettings.PickedDevice();
		for (size_t i = 0; i < adapters.size(); i++) {
			if (adapters[i].address.Length() > 0
				&& strcmp(adapters[i].address.String(), picked) == 0) {
				activeIndex = (int32)i;
				break;
			}
		}
		if (activeIndex < 0)
			activeIndex = 0;
	}

	for (size_t i = 0; i < adapters.size(); i++) {
		BString label = adapters[i].DisplayName();
		if (adapters[i].address.Length() > 0) {
			label << " (" << adapters[i].address << ")";
		}

		BMessage* message = new BMessage(kMsgLocalSwitched);
		message->AddString("address", adapters[i].address.String());
		message->AddString("path", adapters[i].path.String());

		BMenuItem* item = new BMenuItem(label.String(), message);
		if ((int32)i == activeIndex)
			item->SetMarked(true);
		fLocalDevicesMenu->AddItem(item);
	}

	if (activeIndex >= 0) {
		fActiveAdapter = adapters[activeIndex];
		fHasActiveAdapter = true;
	} else {
		const char* text = B_TRANSLATE("No Bluetooth adapters found");
		if (gBluetoothBackend != NULL && !gBluetoothBackend->IsAvailable())
			text = gBluetoothBackend->StatusMessage();

		BMenuItem* item = new BMenuItem(text, NULL);
		item->SetEnabled(false);
		fLocalDevicesMenu->AddItem(item);
	}

	fLocalDevicesMenu->SetTargetForItems(this);
	_UpdateActiveAdapter();
}


void
BluetoothSettingsView::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kMsgLocalSwitched:
		{
			const char* address = NULL;
			const char* path = NULL;
			if (message->FindString("address", &address) != B_OK
				&& message->FindString("path", &path) != B_OK)
				break;

			std::vector<BluetoothAdapterInfo> adapters;
			if (gBluetoothBackend != NULL
				&& gBluetoothBackend->ListAdapters(adapters) == B_OK) {
				for (size_t i = 0; i < adapters.size(); i++) {
					bool matches = false;
					if (path != NULL && adapters[i].path == path)
						matches = true;
					else if (address != NULL
						&& adapters[i].address == address)
						matches = true;
					if (!matches)
						continue;

					fActiveAdapter = adapters[i];
					fHasActiveAdapter = true;
					_UpdateActiveAdapter();
					fSettings.SaveSettings();
					break;
				}
			}
			break;
		}

		case kMsgSetInquiryTime:
		{
			fSettings.SetInquiryTime(fInquiryTimeControl->Value());
			BString label(B_TRANSLATE("Default inquiry time:"));
			label << " " << fInquiryTimeControl->Value();
			fInquiryTimeControl->SetLabel(label.String());
			fSettings.SaveSettings();
			break;
		}

		case kMsgSetFriendlyName:
		{
			if (!fHasActiveAdapter || gBluetoothBackend == NULL)
				break;

			BString friendlyName = fFriendlyName->Text();
			if (friendlyName.Length() == 0)
				break;

			if (gBluetoothBackend->SetAdapterAlias(fActiveAdapter,
					friendlyName.String()) != B_OK) {
				_ShowError(gBluetoothBackend->LastError().String());
				break;
			}

			fActiveAdapter.alias = friendlyName;
			_BuildLocalDevicesMenu();
			fLocalDevicesMenu->SetTargetForItems(this);
			fSettings.SaveSettings();
			break;
		}

		case kMsgRefresh:
		{
			_BuildLocalDevicesMenu();
			fLocalDevicesMenu->SetTargetForItems(this);
			break;
		}

		default:
			BView::MessageReceived(message);
			break;
	}
}
