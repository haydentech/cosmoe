/*
 * Platform network backend for the Cosmoe Network preflet.
 *
 * Linux: talks to NetworkManager over the system D-Bus.
 */


#ifndef NETWORK_BACKEND_H
#define NETWORK_BACKEND_H


#include <vector>

#include <String.h>
#include <SupportDefs.h>


struct NetworkIPv4Settings {
	enum Mode {
		MODE_AUTO = 0,
		MODE_STATIC,
		MODE_DISABLED
	};

	Mode	mode = MODE_AUTO;
	BString	address;
	BString	netmask;
	BString	gateway;

	bool operator==(const NetworkIPv4Settings& other) const
	{
		return mode == other.mode && address == other.address
			&& netmask == other.netmask && gateway == other.gateway;
	}

	bool operator!=(const NetworkIPv4Settings& other) const
	{
		return !(*this == other);
	}
};


struct WifiNetworkInfo {
	BString	ssid;
	uint8	strength = 0;
	bool	secured = false;
	bool	active = false;
};


class NetworkBackend {
public:
	virtual					~NetworkBackend();

	virtual	bool			IsAvailable() const = 0;
	virtual	const char*		StatusMessage() const = 0;
	virtual	BString			LastError() const = 0;

	virtual	status_t		GetIPv4Settings(const char* interface,
								NetworkIPv4Settings& settings) = 0;
	virtual	status_t		ApplyIPv4Settings(const char* interface,
								const NetworkIPv4Settings& settings) = 0;
	virtual	status_t		SetInterfaceEnabled(const char* interface,
								bool enabled) = 0;

	virtual	status_t		ListWifiNetworks(const char* interface,
								std::vector<WifiNetworkInfo>& networks)
									{ return B_UNSUPPORTED; }
	virtual	status_t		ConnectWifi(const char* interface, const char* ssid,
								bool secured, const char* password)
									{ return B_UNSUPPORTED; }
};


NetworkBackend* CreateNetworkBackend();


extern NetworkBackend* gNetworkBackend;


#endif	// NETWORK_BACKEND_H
