#include "RemoteDevicesView.h"

#include <stdio.h>

#include <thread>

#include <Alert.h>
#include <Button.h>
#include <Catalog.h>
#include <LayoutBuilder.h>
#include <ListView.h>
#include <Messenger.h>
#include <ScrollBar.h>
#include <ScrollView.h>
#include <String.h>

#include "BluetoothBackend.h"
#include "defs.h"
#include "DeviceListItem.h"
#include "InquiryPanel.h"
#include "PairingDialog.h"


#undef B_TRANSLATION_CONTEXT
#define B_TRANSLATION_CONTEXT "Remote devices"

static const uint32 kMsgAddDevices = 'ddDv';
static const uint32 kMsgRemoveDevice = 'rmDv';
static const uint32 kMsgPairDevice = 'trDv';
static const uint32 kMsgDisconnectDevice = 'dsDv';
static const uint32 kMsgCancelConn = 'cnDv';


struct PairingTask {
	BMessenger			target;
	BluetoothDeviceInfo device;
};


static void
PairingThread(PairingTask* task)
{
	status_t status = B_ERROR;
	BString error;
	if (gBluetoothBackend != NULL) {
		status = gBluetoothBackend->PairDevice(task->device);
		error = gBluetoothBackend->LastError();
	}

	BMessage message(kMsgPairingFinished);
	message.AddString("address", task->device.address.String());
	message.AddString("name", task->device.DisplayName().String());
	message.AddInt32("status", (int32)status);
	message.AddString("error", error.String());
	task->target.SendMessage(&message);
	delete task;
}


class DeviceListView : public BListView {
public:
								DeviceListView(RemoteDevicesView* owner,
									const char* name, list_view_type type)
									:
									BListView(name, type),
									fOwner(owner)
									{
									}

	virtual	void				SelectionChanged()
									{
										if (fOwner != NULL)
											fOwner->DeviceSelected();
									}

private:
			RemoteDevicesView*	fOwner;
};


static void
ShowError(const char* message)
{
	if (message == NULL || message[0] == '\0')
		message = B_TRANSLATE("The Bluetooth operation failed.");

	BAlert* alert = new BAlert(B_TRANSLATE("Bluetooth"), message,
		B_TRANSLATE("OK"));
	alert->Go();
}


RemoteDevicesView::RemoteDevicesView(const char* name, uint32 flags)
	:
	BView(name, flags),
	fPairing(false)
{
	addButton = new BButton("add", B_TRANSLATE("Add" B_UTF8_ELLIPSIS),
		new BMessage(kMsgAddDevices));

	removeButton = new BButton("remove", B_TRANSLATE("Remove"),
		new BMessage(kMsgRemoveDevice));

	pairButton = new BButton("pair", B_TRANSLATE("Pair" B_UTF8_ELLIPSIS),
		new BMessage(kMsgPairDevice));
	pairButton->SetEnabled(false);

	disconnectButton = new BButton("disconnect", B_TRANSLATE("Disconnect"),
		new BMessage(kMsgDisconnectDevice));
	disconnectButton->SetEnabled(false);

	cancelButton = new BButton("cancel", B_TRANSLATE("Cancel"),
		new BMessage(kMsgCancelConn));
	cancelButton->SetEnabled(false);

	fDeviceList = new DeviceListView(this, "DeviceList",
		B_SINGLE_SELECTION_LIST);
	fScrollView = new BScrollView("ScrollView", fDeviceList, 0, false, true);

	BLayoutBuilder::Group<>(this, B_HORIZONTAL, 10)
		.SetInsets(5)
		.Add(fScrollView)
		.AddGroup(B_VERTICAL)
			.SetInsets(0, 15, 0, 15)
			.Add(addButton)
			.Add(removeButton)
			.AddGlue()
			.Add(pairButton)
			.Add(disconnectButton)
			.Add(cancelButton)
			.AddGlue()
		.End()
	.End();
}


RemoteDevicesView::~RemoteDevicesView()
{
}


void
RemoteDevicesView::AttachedToWindow()
{
	fDeviceList->SetTarget(this);
	addButton->SetTarget(this);
	removeButton->SetTarget(this);
	pairButton->SetTarget(this);
	disconnectButton->SetTarget(this);
	cancelButton->SetTarget(this);

	if (gBluetoothBackend != NULL)
		gBluetoothBackend->SetPairingPrompt(BMessenger(this));

	LoadRemoteDevices();
}


void
RemoteDevicesView::LoadRemoteDevices()
{
	while (fDeviceList->CountItems() > 0) {
		Bluetooth::DeviceListItem* item =
			static_cast<Bluetooth::DeviceListItem*>(
				fDeviceList->RemoveItem((int32)0));
		delete item;
	}

	if (gBluetoothBackend != NULL && gBluetoothBackend->IsAvailable()) {
		std::vector<BluetoothDeviceInfo> devices;
		if (gBluetoothBackend->ListDevices(devices) == B_OK) {
			for (size_t i = 0; i < devices.size(); i++) {
				Bluetooth::DeviceListItem* item =
					new Bluetooth::DeviceListItem(devices[i]);
				item->SetConnectionState(devices[i].connected
					? Bluetooth::DeviceListItem::CONNECTED
					: Bluetooth::DeviceListItem::DISCONNECTED);
				fDeviceList->AddItem(item);
			}
		}
	}

	if (fDeviceList->CountItems() > 0)
		fDeviceList->Select(0);

	fDeviceList->Invalidate();
	DeviceSelected();
}


void
RemoteDevicesView::DeviceSelected()
{
	Bluetooth::DeviceListItem* device =
		static_cast<Bluetooth::DeviceListItem*>(
			fDeviceList->ItemAt(fDeviceList->CurrentSelection(0)));

	if (device == NULL) {
		pairButton->SetEnabled(false);
		disconnectButton->SetEnabled(false);
		cancelButton->SetEnabled(false);
		removeButton->SetEnabled(!fPairing);
		return;
	}

	bool connected = device->GetConnectionState()
		== Bluetooth::DeviceListItem::CONNECTED;
	bool paired = device->Device().paired;
	pairButton->SetEnabled(!connected && !paired && !fPairing);
	disconnectButton->SetEnabled(connected && !fPairing);
	cancelButton->SetEnabled(false);
	removeButton->SetEnabled(!fPairing);
}


void
RemoteDevicesView::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kMsgAddDevices:
		{
			InquiryPanel* inquiryPanel = new InquiryPanel(
				BRect(120, 120, 470, 470));
			inquiryPanel->Show();
			break;
		}

		case kMsgRemoveDevice:
		{
			Bluetooth::DeviceListItem* device =
				static_cast<Bluetooth::DeviceListItem*>(
					fDeviceList->ItemAt(
						fDeviceList->CurrentSelection(0)));
			if (device == NULL || gBluetoothBackend == NULL)
				break;

			if (gBluetoothBackend->RemoveDevice(device->Device()) != B_OK)
				ShowError(gBluetoothBackend->LastError().String());

			LoadRemoteDevices();
			break;
		}

		case kMsgPairDevice:
		{
			if (gBluetoothBackend == NULL || fPairing)
				break;

			Bluetooth::DeviceListItem* device =
				static_cast<Bluetooth::DeviceListItem*>(
					fDeviceList->ItemAt(
						fDeviceList->CurrentSelection(0)));
			if (device == NULL)
				break;

			_StartPairing(device->Device());
			break;
		}

		case kMsgDisconnectDevice:
		{
			Bluetooth::DeviceListItem* device =
				static_cast<Bluetooth::DeviceListItem*>(
					fDeviceList->ItemAt(
						fDeviceList->CurrentSelection(0)));
			if (device == NULL || gBluetoothBackend == NULL)
				break;

			if (gBluetoothBackend->DisconnectDevice(device->Device())
					!= B_OK)
				ShowError(gBluetoothBackend->LastError().String());

			LoadRemoteDevices();
			break;
		}

		case kMsgPairingRequest:
			_ShowPairingRequest(message);
			break;

		case kMsgPairingDialogResult:
			_HandlePairingResult(message);
			break;

		case kMsgPairingFinished:
			_PairingFinished(message);
			break;

		case kMsgCancelConn:
		case kMsgAddToRemoteList:
		case kMsgRefresh:
			LoadRemoteDevices();
			break;

		default:
			BView::MessageReceived(message);
			break;
	}
}


void
RemoteDevicesView::_StartPairing(const BluetoothDeviceInfo& device)
{
	fPairing = true;
	pairButton->SetLabel(B_TRANSLATE("Pairing" B_UTF8_ELLIPSIS));
	DeviceSelected();

	PairingTask* task = new PairingTask;
	task->target = BMessenger(this);
	task->device = device;
	std::thread(PairingThread, task).detach();
}


void
RemoteDevicesView::_ShowPairingRequest(BMessage* message)
{
	int32 kind = 0;
	int32 id = 0;
	const char* device = NULL;
	if (message->FindInt32("kind", &kind) != B_OK)
		return;
	if (kind == kPairingRequestCancel) {
		_ClosePairingDialogs();
		return;
	}

	message->FindInt32("id", &id);
	if (message->FindString("device", &device) != B_OK || device == NULL)
		device = "";

	BString text;
	const char* inputLabel = NULL;
	const char* acceptLabel = NULL;
	PairingDialog::Mode mode = PairingDialog::MODE_CONFIRM;
	bool numericInput = false;

	switch (kind) {
		case kPairingRequestConfirmation:
		{
			uint32 passkey = 0;
			message->FindUInt32("passkey", &passkey);
			text.SetToFormat(B_TRANSLATE("Device: %s\n\nPasskey: %06u\n\n"
				"Compare this passkey with the one on the other device. "
				"Click Confirm if the numbers match."), device, passkey);
			acceptLabel = B_TRANSLATE("Confirm");
			mode = PairingDialog::MODE_CONFIRM;
			break;
		}

		case kPairingRequestAuthorization:
			text.SetToFormat(B_TRANSLATE("Device: %s\n\nThe device asks to pair "
				"with this computer. Click Allow to pair."), device);
			acceptLabel = B_TRANSLATE("Allow");
			mode = PairingDialog::MODE_CONFIRM;
			break;

		case kPairingRequestPinCode:
			text.SetToFormat(B_TRANSLATE("Device: %s\n\n"
				"Enter the PIN code for the device."), device);
			inputLabel = B_TRANSLATE("PIN code:");
			acceptLabel = B_TRANSLATE("Pair");
			mode = PairingDialog::MODE_INPUT;
			break;

		case kPairingRequestPasskey:
			text.SetToFormat(B_TRANSLATE("Device: %s\n\n"
				"Enter the passkey shown on the other device."), device);
			inputLabel = B_TRANSLATE("Passkey:");
			acceptLabel = B_TRANSLATE("Pair");
			mode = PairingDialog::MODE_INPUT;
			numericInput = true;
			break;

		case kPairingInfoPinCode:
		{
			const char* pin = NULL;
			message->FindString("pin", &pin);
			text.SetToFormat(B_TRANSLATE("Enter this PIN code on the other device:\n\n"
				"%s"), pin != NULL ? pin : "");
			acceptLabel = B_TRANSLATE("OK");
			mode = PairingDialog::MODE_INFO;
			break;
		}

		case kPairingInfoPasskey:
		{
			uint32 passkey = 0;
			message->FindUInt32("passkey", &passkey);
			text.SetToFormat(B_TRANSLATE("Enter this passkey on the other device:\n\n"
				"%06u"), passkey);
			acceptLabel = B_TRANSLATE("OK");
			mode = PairingDialog::MODE_INFO;
			break;
		}

		default:
			return;
	}

	// Drop dialogs that have already closed.
	for (std::vector<BMessenger>::iterator it = fPairingDialogs.begin();
			it != fPairingDialogs.end();) {
		if (!it->IsValid())
			it = fPairingDialogs.erase(it);
		else
			++it;
	}

	PairingDialog* dialog = new PairingDialog(BMessenger(this), id, mode,
		text.String(), inputLabel, numericInput, acceptLabel);
	dialog->Show();
	fPairingDialogs.push_back(BMessenger(dialog));
}


void
RemoteDevicesView::_ClosePairingDialogs()
{
	for (size_t i = 0; i < fPairingDialogs.size(); i++) {
		BMessage message(kMsgPairingDialogClose);
		fPairingDialogs[i].SendMessage(&message);
	}
	fPairingDialogs.clear();
}


void
RemoteDevicesView::_HandlePairingResult(BMessage* message)
{
	int32 id = 0;
	bool accepted = false;
	const char* value = NULL;
	message->FindInt32("id", &id);
	message->FindBool("accepted", &accepted);
	message->FindString("value", &value);

	if (gBluetoothBackend != NULL)
		gBluetoothBackend->AnswerPairingRequest(id, accepted, value);
}


void
RemoteDevicesView::_PairingFinished(BMessage* message)
{
	fPairing = false;
	pairButton->SetLabel(B_TRANSLATE("Pair" B_UTF8_ELLIPSIS));
	_ClosePairingDialogs();

	int32 status = B_ERROR;
	message->FindInt32("status", &status);
	const char* error = NULL;
	message->FindString("error", &error);
	const char* name = NULL;
	message->FindString("name", &name);

	LoadRemoteDevices();

	if (status != B_OK) {
		ShowError(error != NULL && error[0] != '\0'
			? error : B_TRANSLATE("Pairing failed."));
		return;
	}

	BString success;
	success.SetToFormat(B_TRANSLATE("Pairing with \"%s\" succeeded."),
		name != NULL ? name : "");
	BAlert* alert = new BAlert(B_TRANSLATE("Bluetooth"), success.String(),
		B_TRANSLATE("OK"));
	alert->Go();
}
