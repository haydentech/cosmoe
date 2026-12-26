#ifndef REMOTE_DEVICES_VIEW_H_
#define REMOTE_DEVICES_VIEW_H_


#include <vector>

#include <Messenger.h>
#include <View.h>

#include "BluetoothBackend.h"


class BButton;
class BListView;
class BScrollView;
class BScrollBar;


class RemoteDevicesView : public BView {
public:
								RemoteDevicesView(const char* name,
									uint32 flags);
								~RemoteDevicesView();

	virtual	void				AttachedToWindow();
	virtual	void				MessageReceived(BMessage* message);

			void				DeviceSelected();
			void				LoadRemoteDevices();

protected:
			void				_StartPairing(
									const BluetoothDeviceInfo& device);
			void				_ShowPairingRequest(BMessage* message);
			void				_HandlePairingResult(BMessage* message);
			void				_PairingFinished(BMessage* message);
			void				_ClosePairingDialogs();

			BButton*			addButton;
			BButton*			removeButton;
			BButton*			pairButton;
			BButton*			disconnectButton;
			BButton*			cancelButton;

			BListView*			fDeviceList;
			BScrollView*		fScrollView;
			bool				fPairing;
			std::vector<BMessenger>	fPairingDialogs;
};


#endif	// REMOTE_DEVICES_VIEW_H_
