/*
 * Copyright 2010-2015, Axel Dörfler, axeld@pinc-software.de.
 * Distributed under the terms of the MIT License.
 */

/*!	Cosmoe runs the network stack of the host. Device information comes from
	the host's sockets and from sysfs on Linux; the wireless ioctls of the
	Haiku net80211 layer do not exist here, so those calls report
	B_NOT_SUPPORTED until a host backend is added.
*/


#include <NetworkDevice.h>

#include <errno.h>

#ifndef _WIN32
#include <net/if.h>
#include <net/if_media.h>
#include <sys/ioctl.h>
#include <unistd.h>
#else
#include <winsock2.h>
#include <iphlpapi.h>
#include <vector>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <NetworkAddress.h>

#if !defined(__HAIKU__) && !defined(_WIN32)

#include <fcntl.h>

#if defined(__linux__)
#	include <net/if_arp.h>
#endif
#if defined(__APPLE__) || defined(__FreeBSD__)
#	include <sys/types.h>
#	include <ifaddrs.h>
#	include <net/if_dl.h>
#endif
#if defined(__FreeBSD__)
#	include <net/if_types.h>
#endif


namespace {


status_t
do_request(struct ifreq& request, const char* name, int option)
{
	int socket = ::socket(AF_INET, SOCK_DGRAM, 0);
	if (socket < 0)
		return errno;

	strlcpy(request.ifr_name, name, IF_NAMESIZE);

	int result = ioctl(socket, option, &request, sizeof(request));
	int error = errno;
	close(socket);

	return result < 0 ? error : B_OK;
}


#if defined(__linux__)


//! Reads one line from a sysfs attribute of the interface.
bool
read_sysfs_attribute(const char* name, const char* attribute, char* buffer,
	size_t size)
{
	char path[256];
	snprintf(path, sizeof(path), "/sys/class/net/%s/%s", name, attribute);

	int file = open(path, O_RDONLY);
	if (file < 0)
		return false;

	ssize_t bytes = read(file, buffer, size - 1);
	close(file);
	if (bytes <= 0)
		return false;

	buffer[bytes] = '\0';
	return true;
}


int32
media_subtype_for_speed(int32 speed)
{
	switch (speed) {
		case 10:
			return IFM_10_T;
		case 100:
			return IFM_100_TX;
		case 1000:
			return IFM_1000_T;
		case 10000:
			return IFM_10G_T;
		default:
			return IFM_UNKNOWN;
	}
}


#endif	// __linux__


}	// namespace

#endif	// !__HAIKU__

namespace {

#ifdef _WIN32

struct WindowsAdapter {
	uint32 index;
	uint32 flags;
	uint32 type;
	uint8 hardwareAddress[16];
	size_t hardwareAddressLength;
};


bool
find_adapter(const char* name, WindowsAdapter& result)
{
	if (name == NULL || name[0] == '\0')
		return false;

	ULONG size = 15000;
	for (int attempt = 0; attempt < 3; attempt++) {
		std::vector<unsigned char> buffer(size);
		ULONG status = GetAdaptersAddresses(AF_UNSPEC,
			GAA_FLAG_INCLUDE_PREFIX, NULL,
			reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()), &size);
		if (status == ERROR_BUFFER_OVERFLOW)
			continue;
		if (status != NO_ERROR)
			return false;

		PIP_ADAPTER_ADDRESSES adapter
			= reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data());
		for (; adapter != NULL; adapter = adapter->Next) {
			if (adapter->AdapterName != NULL
				&& strcmp(adapter->AdapterName, name) == 0) {
				memset(&result, 0, sizeof(result));
				result.index = adapter->IfIndex;
				result.flags = adapter->OperStatus == IfOperStatusUp
					? IFF_RUNNING : 0;
				result.type = adapter->IfType;
				result.hardwareAddressLength = adapter->PhysicalAddressLength;
				if (result.hardwareAddressLength > sizeof(result.hardwareAddress))
					result.hardwareAddressLength = sizeof(result.hardwareAddress);
				memcpy(result.hardwareAddress, adapter->PhysicalAddress,
					result.hardwareAddressLength);
				return true;
			}
		}
		return false;
	}
	return false;
}

#endif	// _WIN32

}	// namespace


//	#pragma mark -


BNetworkDevice::BNetworkDevice()
{
	Unset();
}


BNetworkDevice::BNetworkDevice(const char* name)
{
	SetTo(name);
}


BNetworkDevice::~BNetworkDevice()
{
}


void
BNetworkDevice::Unset()
{
	fName[0] = '\0';
}


void
BNetworkDevice::SetTo(const char* name)
{
	if (name == NULL) {
		Unset();
		return;
	}

#ifdef _WIN32
	snprintf(fName, sizeof(fName), "%s", name);
#else
	strlcpy(fName, name, IF_NAMESIZE);
#endif
}


const char*
BNetworkDevice::Name() const
{
	return fName;
}


bool
BNetworkDevice::Exists() const
{
#if defined(__HAIKU__)
	struct ifreq request;
	return do_request(request, Name(), SIOCGIFINDEX) == B_OK;
#elif defined(_WIN32)
	WindowsAdapter adapter;
	return find_adapter(Name(), adapter);
#else
	struct ifreq request;
	return do_request(request, Name(), SIOCGIFINDEX) == B_OK;
#endif
}


uint32
BNetworkDevice::Index() const
{
#ifdef _WIN32
	WindowsAdapter adapter;
	return find_adapter(Name(), adapter) ? adapter.index : 0;
#else
	struct ifreq request;
	if (do_request(request, Name(), SIOCGIFINDEX) != B_OK)
		return 0;

#if defined(__APPLE__) || defined(__FreeBSD__)
	return request.ifr_index;
#else
	return request.ifr_ifindex;
#endif
#endif
}


uint32
BNetworkDevice::Flags() const
{
#ifdef _WIN32
	WindowsAdapter adapter;
	return find_adapter(Name(), adapter) ? adapter.flags : 0;
#else
	struct ifreq request;
	if (do_request(request, Name(), SIOCGIFFLAGS) != B_OK)
		return 0;

	return request.ifr_flags;
#endif
}


bool
BNetworkDevice::HasLink() const
{
#if defined(__HAIKU__)
	return (Flags() & IFF_LINK) != 0;
#elif defined(_WIN32)
	return (Flags() & IFF_RUNNING) != 0;
#else
	// The host has no IFF_LINK; IFF_RUNNING means the link is up.
	return (Flags() & IFF_RUNNING) != 0;
#endif
}


int32
BNetworkDevice::Media() const
{
#if defined(__HAIKU__)
	struct ifreq request;
	if (do_request(request, Name(), SIOCGIFMEDIA) != B_OK)
		return -1;

	return request.ifr_media;
#elif defined(__linux__)
	if (fName[0] == '\0')
		return -1;

	char buffer[32];
	int32 speed = -1;
	if (read_sysfs_attribute(Name(), "speed", buffer, sizeof(buffer)))
		speed = atoi(buffer);
	if (speed <= 0)
		return -1;

	int32 media = IFM_ETHER | media_subtype_for_speed(speed);

	if (read_sysfs_attribute(Name(), "duplex", buffer, sizeof(buffer))) {
		if (strncmp(buffer, "full", 4) == 0)
			media |= IFM_FULL_DUPLEX;
		else if (strncmp(buffer, "half", 4) == 0)
			media |= IFM_HALF_DUPLEX;
	}

	if ((Flags() & IFF_RUNNING) != 0)
		media |= IFM_ACTIVE;

	return media;
#else
	return -1;
#endif
}


status_t
BNetworkDevice::SetMedia(int32 media)
{
#if defined(__HAIKU__)
	struct ifreq request;
	memset(&request, 0, sizeof(request));
	request.ifr_media = media;
	return do_request(request, Name(), SIOCSIFMEDIA);
#else
	// The host offers no ioctl to select the media type.
	return B_NOT_SUPPORTED;
#endif
}


status_t
BNetworkDevice::GetHardwareAddress(BNetworkAddress& address)
{
#if defined(__HAIKU__)
	struct ifreq request;
	status_t status = do_request(request, Name(), SIOCGIFADDR);
	if (status != B_OK)
		return status;

	address.SetTo(request.ifr_addr);
	return B_OK;
#elif defined(_WIN32)
	WindowsAdapter adapter;
	if (!find_adapter(Name(), adapter))
		return B_ENTRY_NOT_FOUND;
	if (adapter.hardwareAddressLength == 0)
		return B_NOT_SUPPORTED;
	address.SetToLinkLevel(adapter.hardwareAddress,
		adapter.hardwareAddressLength);
	address.SetLinkLevelIndex(adapter.index);
	return B_OK;
#elif defined(__APPLE__) || defined(__FreeBSD__)
	ifaddrs* list = NULL;
	if (getifaddrs(&list) != 0)
		return errno;

	for (ifaddrs* current = list; current != NULL;
			current = current->ifa_next) {
		if (current->ifa_name == NULL
			|| strcmp(current->ifa_name, Name()) != 0
			|| current->ifa_addr == NULL
			|| current->ifa_addr->sa_family != AF_LINK)
			continue;

		sockaddr_dl* link = reinterpret_cast<sockaddr_dl*>(current->ifa_addr);
		address.SetToLinkLevel(reinterpret_cast<const uint8*>(LLADDR(link)),
			link->sdl_alen);
		address.SetLinkLevelIndex(link->sdl_index);
		freeifaddrs(list);
		return B_OK;
	}
	freeifaddrs(list);
	return B_ENTRY_NOT_FOUND;
#else
	struct ifreq request;
	memset(&request, 0, sizeof(request));
	status_t status = do_request(request, Name(), SIOCGIFHWADDR);
	if (status != B_OK)
		return status;

	if (request.ifr_hwaddr.sa_family != ARPHRD_ETHER
		&& request.ifr_hwaddr.sa_family != ARPHRD_LOOPBACK)
		return B_NOT_SUPPORTED;

	address.SetToLinkLevel((const uint8*)request.ifr_hwaddr.sa_data, 6);
	return B_OK;
#endif
}


bool
BNetworkDevice::IsEthernet()
{
#if defined(__HAIKU__)
	return IFM_TYPE(Media()) == IFM_ETHER;
#elif defined(_WIN32)
	WindowsAdapter adapter;
	return find_adapter(Name(), adapter)
		&& adapter.type == IF_TYPE_ETHERNET_CSMACD;
#elif defined(__APPLE__) || defined(__FreeBSD__)
	ifaddrs* list = NULL;
	if (getifaddrs(&list) != 0)
		return false;
	for (ifaddrs* current = list; current != NULL;
			current = current->ifa_next) {
		if (current->ifa_name == NULL
			|| strcmp(current->ifa_name, Name()) != 0
			|| current->ifa_addr == NULL
			|| current->ifa_addr->sa_family != AF_LINK)
			continue;
		sockaddr_dl* link = reinterpret_cast<sockaddr_dl*>(current->ifa_addr);
		bool ethernet = link->sdl_type == IFT_ETHER;
		freeifaddrs(list);
		return ethernet;
	}
	freeifaddrs(list);
	return false;
#else
	struct ifreq request;
	memset(&request, 0, sizeof(request));
	if (do_request(request, Name(), SIOCGIFHWADDR) != B_OK)
		return false;

	return request.ifr_hwaddr.sa_family == ARPHRD_ETHER;
#endif
}


bool
BNetworkDevice::IsWireless()
{
#if defined(__HAIKU__)
	return IFM_TYPE(Media()) == IFM_IEEE80211;
#elif defined(_WIN32)
	WindowsAdapter adapter;
	return find_adapter(Name(), adapter)
		&& adapter.type == IF_TYPE_IEEE80211;
#elif defined(__linux__)
	if (fName[0] == '\0')
		return false;

	char path[256];
	snprintf(path, sizeof(path), "/sys/class/net/%s/wireless", Name());
	return access(path, F_OK) == 0;

#else
	return false;
#endif
}


status_t
BNetworkDevice::Control(int option, void* request)
{
#if defined(__HAIKU__)
	switch (IFM_TYPE(Media())) {
		case IFM_ETHER:
			return do_request(*reinterpret_cast<ifreq*>(request),
				&fName[0], option);

		case IFM_IEEE80211:
			return do_request(*reinterpret_cast<ieee80211req*>(request),
				&fName[0], option);

		default:
			return B_ERROR;
	}
#else
	return B_NOT_SUPPORTED;
#endif
}


status_t
BNetworkDevice::Scan(bool wait, bool forceRescan)
{
	// The wireless stack of the host has no scan ioctl we can use yet.
	return B_NOT_SUPPORTED;
}


status_t
BNetworkDevice::GetNetworks(wireless_network*& networks, uint32& count)
{
	return B_NOT_SUPPORTED;
}


status_t
BNetworkDevice::GetNetwork(const char* name, wireless_network& network)
{
	return B_NOT_SUPPORTED;
}


status_t
BNetworkDevice::GetNetwork(const BNetworkAddress& address,
	wireless_network& network)
{
	return B_NOT_SUPPORTED;
}


status_t
BNetworkDevice::JoinNetwork(const char* name, const char* password)
{
#if defined(__HAIKU__)
	if (name == NULL || name[0] == '\0')
		return B_BAD_VALUE;

	BMessage message(kMsgJoinNetwork);
	status_t status = message.AddString("device", Name());

	if (status == B_OK)
		status = message.AddString("name", name);
	if (status == B_OK && password != NULL)
		status = message.AddString("password", password);
	if (status != B_OK)
		return status;

	// Send message to the net_server

	BMessenger networkServer(kNetServerSignature);
	BMessage reply;
	status = networkServer.SendMessage(&message, &reply);
	if (status == B_OK)
		reply.FindInt32("status", &status);

	return status;
#else
	// There is no net_server to join a network for us.
	return B_NOT_SUPPORTED;
#endif
}


status_t
BNetworkDevice::JoinNetwork(const wireless_network& network,
	const char* password)
{
	return JoinNetwork(network.address, password);
}


status_t
BNetworkDevice::JoinNetwork(const BNetworkAddress& address,
	const char* password)
{
#if defined(__HAIKU__)
	if (address.InitCheck() != B_OK)
		return B_BAD_VALUE;

	BMessage message(kMsgJoinNetwork);
	status_t status = message.AddString("device", Name());

	if (status == B_OK) {
		status = message.AddFlat("address",
			const_cast<BNetworkAddress*>(&address));
	}
	if (status == B_OK && password != NULL)
		status = message.AddString("password", password);
	if (status != B_OK)
		return status;

	// Send message to the net_server

	BMessenger networkServer(kNetServerSignature);
	BMessage reply;
	status = networkServer.SendMessage(&message, &reply);
	if (status == B_OK)
		reply.FindInt32("status", &status);

	return status;
#else
	return B_NOT_SUPPORTED;
#endif
}


status_t
BNetworkDevice::LeaveNetwork(const char* name)
{
#if defined(__HAIKU__)
	BMessage message(kMsgLeaveNetwork);
	status_t status = message.AddString("device", Name());
	if (status == B_OK)
		status = message.AddString("name", name);
	if (status == B_OK)
		status = message.AddInt32("reason", IEEE80211_REASON_UNSPECIFIED);
	if (status != B_OK)
		return status;

	BMessenger networkServer(kNetServerSignature);
	BMessage reply;
	status = networkServer.SendMessage(&message, &reply);
	if (status == B_OK)
		reply.FindInt32("status", &status);

	return status;
#else
	return B_NOT_SUPPORTED;
#endif
}


status_t
BNetworkDevice::LeaveNetwork(const wireless_network& network)
{
	return LeaveNetwork(network.address);
}


status_t
BNetworkDevice::LeaveNetwork(const BNetworkAddress& address)
{
#if defined(__HAIKU__)
	BMessage message(kMsgLeaveNetwork);
	status_t status = message.AddString("device", Name());
	if (status == B_OK) {
		status = message.AddFlat("address",
			const_cast<BNetworkAddress*>(&address));
	}
	if (status == B_OK)
		status = message.AddInt32("reason", IEEE80211_REASON_UNSPECIFIED);
	if (status != B_OK)
		return status;

	BMessenger networkServer(kNetServerSignature);
	BMessage reply;
	status = networkServer.SendMessage(&message, &reply);
	if (status == B_OK)
		reply.FindInt32("status", &status);

	return status;
#else
	return B_NOT_SUPPORTED;
#endif
}


status_t
BNetworkDevice::GetNextAssociatedNetwork(uint32& cookie,
	wireless_network& network)
{
	BNetworkAddress address;
	status_t status = GetNextAssociatedNetwork(cookie, address);
	if (status != B_OK)
		return status;

	return GetNetwork(address, network);
}


status_t
BNetworkDevice::GetNextAssociatedNetwork(uint32& cookie,
	BNetworkAddress& address)
{
#if defined(__HAIKU__)
	// We currently support only a single associated network
	if (cookie != 0)
		return B_ENTRY_NOT_FOUND;

	uint8 mac[IEEE80211_ADDR_LEN];
	int32 length = IEEE80211_ADDR_LEN;
	status_t status = get_80211(Name(), IEEE80211_IOC_BSSID, mac, length);
	if (status != B_OK)
		return status;

	if (mac[0] == 0 && mac[1] == 0 && mac[2] == 0 && mac[3] == 0 && mac[4] == 0
			&& mac[5] == 0) {
		return B_ENTRY_NOT_FOUND;
	}

	address.SetToLinkLevel(mac, IEEE80211_ADDR_LEN);
	cookie++;
	return B_OK;
#else
	return B_NOT_SUPPORTED;
#endif
}
