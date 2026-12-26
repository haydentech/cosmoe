#include "InquiryPanel.h"

#include <string.h>

#include <Alert.h>
#include <Application.h>
#include <Button.h>
#include <Catalog.h>
#include <LayoutBuilder.h>
#include <ListView.h>
#include <MessageRunner.h>
#include <ScrollView.h>
#include <StatusBar.h>
#include <String.h>
#include <TextView.h>

#include "BluetoothSettings.h"
#include "defs.h"
#include "DeviceListItem.h"


#undef B_TRANSLATION_CONTEXT
#define B_TRANSLATION_CONTEXT "Inquiry panel"

using Bluetooth::DeviceListItem;

static const uint32 kMsgInquiry = 'iQbt';
static const uint32 kMsgTick = 'tICK';
static const uint32 kMsgCancel = 'InCl';
static const uint32 kMsgSelected = 'isLt';


InquiryPanel::InquiryPanel(BRect frame, const BluetoothAdapterInfo* adapter)
	:
	BWindow(frame, B_TRANSLATE_SYSTEM_NAME("Bluetooth"), B_FLOATING_WINDOW,
		B_NOT_ZOOMABLE | B_AUTO_UPDATE_SIZE_LIMITS),
	fMessenger(this),
	fHasAdapter(adapter != NULL),
	fScanning(false),
	fElapsed(0)
{
	if (adapter != NULL)
		fAdapter = *adapter;

	if (!fHasAdapter && gBluetoothBackend != NULL
		&& gBluetoothBackend->IsAvailable()) {
		std::vector<BluetoothAdapterInfo> adapters;
		if (gBluetoothBackend->ListAdapters(adapters) == B_OK
			&& !adapters.empty()) {
			fAdapter = adapters[0];
			fHasAdapter = true;
		}
	}

	BluetoothSettings settings;
	settings.LoadSettings();
	fInquiryTime = settings.InquiryTime();
	if (fInquiryTime < 15)
		fInquiryTime = 15;
	if (fInquiryTime > 61)
		fInquiryTime = 61;

	fScanProgress = new BStatusBar("status",
		B_TRANSLATE("Scanning progress:"), "");

	fMessage = new BTextView("description", B_WILL_DRAW);
	fMessage->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
	fMessage->SetLowColor(fMessage->ViewColor());
	fMessage->MakeEditable(false);
	fMessage->MakeSelectable(false);

	fScanButton = new BButton("Scan", B_TRANSLATE("Scan"),
		new BMessage(kMsgInquiry), B_WILL_DRAW);

	fCancelButton = new BButton("cancel", B_TRANSLATE("Cancel"),
		new BMessage(kMsgCancel), B_WILL_DRAW);
	fCancelButton->SetEnabled(false);

	fAddButton = new BButton("add", B_TRANSLATE("Add device to list"),
		new BMessage(kMsgAddToRemoteList), B_WILL_DRAW);
	fAddButton->SetEnabled(false);

	fRemoteList = new BListView("AttributeList", B_SINGLE_SELECTION_LIST);
	fRemoteList->SetSelectionMessage(new BMessage(kMsgSelected));

	fScrollView = new BScrollView("ScrollView", fRemoteList, 0, false, true);
	fScrollView->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);

	if (gBluetoothBackend == NULL || !gBluetoothBackend->IsAvailable()) {
		fMessage->SetText(gBluetoothBackend != NULL
			? gBluetoothBackend->StatusMessage()
			: B_TRANSLATE("This computer doesn't seem to have "
				"Bluetooth support."));
		fScanButton->SetEnabled(false);
	} else if (!fHasAdapter) {
		fMessage->SetText(B_TRANSLATE("No Bluetooth adapter was found."));
		fScanButton->SetEnabled(false);
	} else {
		fMessage->SetText(B_TRANSLATE(
			"Make sure Bluetooth capabilities of the remote device are "
			"activated before starting the scan."));
		fScanButton->SetEnabled(true);
		SetTitle(fAdapter.DisplayName().String());
	}

	BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_SMALL_SPACING)
		.SetInsets(B_USE_SMALL_SPACING)
		.Add(fMessage, 0)
		.Add(fScanProgress, 10)
		.Add(fScrollView, 20)
		.AddGroup(B_HORIZONTAL, 10)
			.Add(fAddButton)
			.AddGlue()
			.Add(fCancelButton)
			.Add(fScanButton)
		.End()
	.End();
}


void
InquiryPanel::_StartScan()
{
	if (fScanning || !fHasAdapter || gBluetoothBackend == NULL)
		return;

	if (gBluetoothBackend->StartDiscovery(fAdapter) != B_OK) {
		BAlert* alert = new BAlert(B_TRANSLATE("Bluetooth"),
			gBluetoothBackend->LastError().String(), B_TRANSLATE("OK"));
		alert->Go();
		return;
	}

	while (fRemoteList->CountItems() > 0) {
		DeviceListItem* item = static_cast<DeviceListItem*>(
			fRemoteList->RemoveItem((int32)0));
		delete item;
	}

	fElapsed = 0;
	fScanning = true;
	fScanProgress->Reset(B_TRANSLATE("Scanning progress:"));
	fScanProgress->SetMaxValue(fInquiryTime);
	fScanProgress->SetTo(1);
	fScanProgress->SetTrailingText(B_TRANSLATE("Starting scan"
		B_UTF8_ELLIPSIS));

	fAddButton->SetEnabled(false);
	fScanButton->SetEnabled(false);
	fCancelButton->SetEnabled(true);

	BMessageRunner::StartSending(fMessenger, new BMessage(kMsgTick),
		1000000, fInquiryTime + 1);
}


void
InquiryPanel::_StopScan(bool canceled)
{
	if (!fScanning)
		return;

	fScanning = false;

	if (gBluetoothBackend != NULL && fHasAdapter)
		gBluetoothBackend->StopDiscovery(fAdapter);

	fScanProgress->SetTo(100);
	fScanProgress->SetTrailingText(canceled
		? B_TRANSLATE("Scan canceled") : B_TRANSLATE("Scan finished"));
	fScanButton->SetEnabled(true);
	fCancelButton->SetEnabled(false);
	_UpdateListStatus();
}


void
InquiryPanel::_AddDevicesFromBackend()
{
	if (gBluetoothBackend == NULL)
		return;

	std::vector<BluetoothDeviceInfo> devices;
	if (gBluetoothBackend->ListDevices(devices) != B_OK)
		return;

	for (size_t i = 0; i < devices.size(); i++) {
		const BluetoothDeviceInfo& device = devices[i];
		if (device.adapterPath.Length() > 0 && fAdapter.path.Length() > 0
			&& device.adapterPath != fAdapter.path)
			continue;

		bool exists = false;
		for (int32 j = 0; j < fRemoteList->CountItems(); j++) {
			DeviceListItem* item = static_cast<DeviceListItem*>(
				fRemoteList->ItemAt(j));
			if (item != NULL && item->Device().address == device.address) {
				exists = true;
				break;
			}
		}

		if (!exists)
			fRemoteList->AddItem(new DeviceListItem(device));
	}

	fRemoteList->Invalidate();
	_UpdateListStatus();
}


void
InquiryPanel::_UpdateListStatus()
{
	if (fRemoteList->CurrentSelection(0) < 0 || fScanning)
		fAddButton->SetEnabled(false);
	else
		fAddButton->SetEnabled(true);
}


void
InquiryPanel::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kMsgInquiry:
			_StartScan();
			break;

		case kMsgTick:
		{
			if (!fScanning)
				break;

			_AddDevicesFromBackend();
			fElapsed++;
			if (fElapsed >= fInquiryTime) {
				_StopScan(false);
				break;
			}

			fScanProgress->SetTo(
				fElapsed * 100.0f / fInquiryTime);
			BString text;
			text.SetToFormat(B_TRANSLATE("%d secs remaining"),
				(int)(fInquiryTime - fElapsed));
			fScanProgress->SetTrailingText(text.String());
			break;
		}

		case kMsgCancel:
			_StopScan(true);
			break;

		case kMsgSelected:
			_UpdateListStatus();
			break;

		case kMsgAddToRemoteList:
		{
			int32 index = fRemoteList->CurrentSelection(0);
			if (index < 0)
				break;

			DeviceListItem* item = static_cast<DeviceListItem*>(
				fRemoteList->ItemAt(index));
			if (item == NULL)
				break;

			BMessage addMessage(kMsgAddToRemoteList);
			addMessage.AddString("address",
				item->Device().address.String());
			be_app->PostMessage(&addMessage);
			break;
		}

		default:
			BWindow::MessageReceived(message);
			break;
	}
}


bool
InquiryPanel::QuitRequested()
{
	if (fScanning) {
		fScanning = false;
		if (gBluetoothBackend != NULL && fHasAdapter)
			gBluetoothBackend->StopDiscovery(fAdapter);
	}

	return true;
}
