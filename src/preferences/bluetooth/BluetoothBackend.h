#ifndef BLUETOOTH_BACKEND_H
#define BLUETOOTH_BACKEND_H


#include <vector>

#include <Messenger.h>
#include <SupportDefs.h>
#include <String.h>


struct BluetoothAdapterInfo {
	BString	path;
	BString	address;
	BString	name;
	BString	alias;
	uint32	deviceClass = 0;
	bool	powered = false;
	bool	discoverable = false;
	bool	discovering = false;

	BString	DisplayName() const
	{
		if (alias.Length() > 0)
			return alias;
		if (name.Length() > 0)
			return name;
		return address;
	}
};


struct BluetoothDeviceInfo {
	BString	path;
	BString	adapterPath;
	BString	address;
	BString	name;
	uint32	deviceClass = 0;
	bool	paired = false;
	bool	connected = false;
	bool	trusted = false;
	bool	hasRSSI = false;
	int16	rssi = 0;

	BString	DisplayName() const
	{
		if (name.Length() > 0)
			return name;
		return address;
	}
};


class BluetoothBackend {
public:
	virtual						~BluetoothBackend();

	virtual	bool				IsAvailable() const = 0;
	virtual	const char*			StatusMessage() const = 0;
	virtual	BString				LastError() const = 0;

	virtual	status_t			ListAdapters(
									std::vector<BluetoothAdapterInfo>& adapters) = 0;
	virtual	status_t			ListDevices(
									std::vector<BluetoothDeviceInfo>& devices) = 0;

	virtual	status_t			SetAdapterAlias(
									const BluetoothAdapterInfo& adapter,
									const char* alias) = 0;
	virtual	status_t			SetAdapterPowered(
									const BluetoothAdapterInfo& adapter,
									bool powered) = 0;
	virtual	status_t			SetAdapterDiscoverable(
									const BluetoothAdapterInfo& adapter,
									bool discoverable) = 0;
	virtual	status_t			SetAdapterDeviceClass(
									const BluetoothAdapterInfo& adapter,
									uint32 deviceClass) = 0;

	virtual	status_t			StartDiscovery(
									const BluetoothAdapterInfo& adapter) = 0;
	virtual	status_t			StopDiscovery(
									const BluetoothAdapterInfo& adapter) = 0;

	virtual	status_t			RemoveDevice(
									const BluetoothDeviceInfo& device) = 0;
	virtual	status_t			DisconnectDevice(
									const BluetoothDeviceInfo& device) = 0;
	virtual	status_t			PairDevice(
									const BluetoothDeviceInfo& device) = 0;

virtual	void				SetPairingPrompt(const BMessenger& target) {}
virtual	void				AnswerPairingRequest(int32 requestId,
									bool accepted,
									const char* value = NULL) {}
};


BluetoothBackend* CreateBluetoothBackend();


#endif	// BLUETOOTH_BACKEND_H
