#ifndef DEVICE_LIST_ITEM_H_
#define DEVICE_LIST_ITEM_H_


#include <ListItem.h>

#include "BluetoothBackend.h"


namespace Bluetooth {


class DeviceListItem : public BListItem {
public:
	enum ConnectionState {
		CONNECTING,
		CONNECTED,
		DISCONNECTED
	};

								DeviceListItem(
									const BluetoothDeviceInfo& device);
	virtual						~DeviceListItem();

	virtual	void				DrawItem(BView* owner, BRect frame,
									bool complete = false);
	virtual	void				Update(BView* owner, const BFont* font);

	static	int					Compare(const void* firstArg,
									const void* secondArg);

			void				SetDevice(const BluetoothDeviceInfo& device);
			const BluetoothDeviceInfo& Device() const { return fDevice; }

			void				SetConnectionState(
									ConnectionState connectionState);
			ConnectionState		GetConnectionState() const;

private:
			BluetoothDeviceInfo	fDevice;
			ConnectionState		fConnectionState;
};


}	// namespace Bluetooth


#endif	// DEVICE_LIST_ITEM_H_
