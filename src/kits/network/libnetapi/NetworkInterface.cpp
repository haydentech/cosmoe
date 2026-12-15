/*
 * Copyright 2010, Axel Dörfler, axeld@pinc-software.de.
 * Distributed under the terms of the MIT License.
 */


#include <NetworkInterface.h>

#include <errno.h>
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#	include <winsock2.h>
#	include <iphlpapi.h>
#	undef interface
#	undef SendMessage
#else
#	include <ifaddrs.h>
#	include <net/if.h>
#	include <sys/ioctl.h>
#	include <unistd.h>
#endif

#ifdef __linux__
#	include <limits.h>
#	include <net/if_arp.h>
#endif

#include <vector>

#include <AutoDeleter.h>
#include <NetworkDevice.h>
#include <NetworkRoute.h>


/*!	Cosmoe uses the network stack of the host kernel, not the Haiku stack. The
	BSD ioctls that Haiku uses for interface addresses (ifaliasreq and
	B_SOCKET_GET_ALIAS) and for route changes (ifr_route) do not exist here.
	Addresses are therefore read with getifaddrs(), and Linux statistics come
	from sysfs. Calls that would change the configuration of the host need
	rtnetlink (RTM_NEWADDR, RTM_NEWROUTE); until that is ported they return
	B_NOT_SUPPORTED.
*/


namespace {

const uint32 kMaxCounterValue = 0xffffffff;


/*! One address of an interface, with the data BSD reports for it. */
struct InterfaceAddressInfo {
	BNetworkAddress	address;
	BNetworkAddress	mask;
	BNetworkAddress	broadcast;
	uint32			flags;
};


/*! Frees the list that getifaddrs() filled in. */
#ifndef _WIN32
struct IfAddrsDeleter {
	ifaddrs*	list;

	~IfAddrsDeleter()
	{
		if (list != NULL)
			freeifaddrs(list);
	}
};


/*! Collects the IPv4 and IPv6 addresses of one interface, in the order the
	kernel reports them.
*/
status_t
collect_addresses(const char* name, std::vector<InterfaceAddressInfo>& addresses)
{
	if (name == NULL || name[0] == '\0')
		return B_BAD_VALUE;

	ifaddrs* list = NULL;
	if (getifaddrs(&list) != 0)
		return errno;

	IfAddrsDeleter deleter = { list };

	for (ifaddrs* current = list; current != NULL; current = current->ifa_next) {
		if (current->ifa_name == NULL || strcmp(current->ifa_name, name) != 0
			|| current->ifa_addr == NULL) {
			continue;
		}

		// Link-level entries are no interface addresses
		int family = current->ifa_addr->sa_family;
		if (family != AF_INET && family != AF_INET6)
			continue;

		InterfaceAddressInfo info;
		info.address.SetTo(*current->ifa_addr);

		if (current->ifa_netmask != NULL)
			info.mask.SetTo(*current->ifa_netmask);

		if ((current->ifa_flags & IFF_POINTOPOINT) != 0) {
			if (current->ifa_dstaddr != NULL)
				info.broadcast.SetTo(*current->ifa_dstaddr);
		} else if ((current->ifa_flags & IFF_BROADCAST) != 0) {
			if (current->ifa_broadaddr != NULL)
				info.broadcast.SetTo(*current->ifa_broadaddr);
		}

		info.flags = current->ifa_flags;

		addresses.push_back(info);
	}

	return B_OK;
}

#else

status_t
collect_addresses(const char* name, std::vector<InterfaceAddressInfo>& addresses)
{
	if (name == NULL || name[0] == '\0')
		return B_BAD_VALUE;

	ULONG size = 15000;
	for (int attempt = 0; attempt < 3; attempt++) {
		std::vector<unsigned char> buffer(size);
		ULONG status = GetAdaptersAddresses(AF_UNSPEC,
			GAA_FLAG_INCLUDE_PREFIX, NULL,
			reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()), &size);
		if (status == ERROR_BUFFER_OVERFLOW)
			continue;
		if (status != NO_ERROR)
			return B_ERROR;

		PIP_ADAPTER_ADDRESSES adapter
			= reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data());
		for (; adapter != NULL; adapter = adapter->Next) {
			if (adapter->AdapterName == NULL
				|| strcmp(adapter->AdapterName, name) != 0)
				continue;

			for (PIP_ADAPTER_UNICAST_ADDRESS address
				= adapter->FirstUnicastAddress;
				address != NULL; address = address->Next) {
				sockaddr* socketAddress = address->Address.lpSockaddr;
				if (socketAddress == NULL)
					continue;
				int family = socketAddress->sa_family;
				if (family != AF_INET && family != AF_INET6)
					continue;

				InterfaceAddressInfo info;
				info.address.SetTo(*socketAddress);
				info.mask.SetToMask(family, address->OnLinkPrefixLength);
				info.flags = adapter->OperStatus == IfOperStatusUp
					? IFF_RUNNING : 0;
				addresses.push_back(info);
			}
			return B_OK;
		}
		return B_ENTRY_NOT_FOUND;
	}
	return B_ERROR;
}

struct WindowsInterfaceAdapter {
	uint32 index;
	uint32 flags;
	uint32 mtu;
	uint32 type;
	uint8 hardwareAddress[16];
	size_t hardwareAddressLength;
};


bool
find_windows_adapter(const char* name, uint32 index,
	WindowsInterfaceAdapter& result)
{
	if ((name == NULL || name[0] == '\0') && index == 0)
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
			bool matchesName = name != NULL && name[0] != '\0'
				&& adapter->AdapterName != NULL
				&& strcmp(adapter->AdapterName, name) == 0;
			bool matchesIndex = index != 0
				&& (adapter->IfIndex == index || adapter->Ipv6IfIndex == index);
			if (!matchesName && !matchesIndex)
				continue;

			memset(&result, 0, sizeof(result));
			result.index = adapter->IfIndex;
			result.flags = adapter->OperStatus == IfOperStatusUp
				? IFF_RUNNING : 0;
			result.mtu = adapter->Mtu;
			result.type = adapter->IfType;
			result.hardwareAddressLength = adapter->PhysicalAddressLength;
			if (result.hardwareAddressLength > sizeof(result.hardwareAddress))
				result.hardwareAddressLength = sizeof(result.hardwareAddress);
			memcpy(result.hardwareAddress, adapter->PhysicalAddress,
				result.hardwareAddressLength);
			return true;
		}
		return false;
	}
	return false;
}

#endif	// _WIN32

#ifndef _WIN32

void
prepare_request(ifreq& request, const char* name)
{
	memset(&request, 0, sizeof(request));
	strlcpy(request.ifr_name, name, IF_NAMESIZE);
}


status_t
perform_ioctl(ifreq& request, int option, int family = AF_INET)
{
	FileDescriptorCloser socket(::socket(family, SOCK_DGRAM, 0));
	if (!socket.IsSet())
		return errno;

	if (ioctl(socket.Get(), option, &request, sizeof(request)) < 0)
		return errno;

	return B_OK;
}


status_t
do_request(ifreq& request, const char* name, int option, int family = AF_INET)
{
	prepare_request(request, name);
	return perform_ioctl(request, option, family);
}

#endif	// !_WIN32


#ifdef __linux__

/*! Reads one counter of an interface from sysfs. */
status_t
read_counter(const char* name, const char* counter, uint64& value)
{
	char path[PATH_MAX];
	int length = snprintf(path, sizeof(path), "/sys/class/net/%s/statistics/%s",
		name, counter);
	if (length < 0 || (size_t)length >= sizeof(path))
		return B_NAME_TOO_LONG;

	FILE* file = fopen(path, "r");
	if (file == NULL)
		return errno;

	unsigned long long number = 0;
	int result = fscanf(file, "%llu", &number);
	fclose(file);

	if (result != 1)
		return B_ERROR;

	value = number;
	return B_OK;
}


/*! Fills in the interface statistics from the sysfs counters. */
status_t
read_statistics(const char* name, ifreq_stats& stats)
{
	// if_nametoindex() rejects a name that holds a slash, so the name is safe
	// to use as one path component.
	if (name == NULL || name[0] == '\0' || if_nametoindex(name) == 0)
		return B_BAD_VALUE;

	memset(&stats, 0, sizeof(stats));

	uint64 value;
	status_t status;

#define STORE_COUNTER(target, counterName)							\
	do {															\
		status = read_counter(name, counterName, value);			\
		if (status != B_OK)											\
			return status;											\
		if (value > kMaxCounterValue)								\
			target = kMaxCounterValue;								\
		else														\
			target = (uint32)value;									\
	} while (0)

	STORE_COUNTER(stats.receive.packets, "rx_packets");
	STORE_COUNTER(stats.receive.errors, "rx_errors");
	STORE_COUNTER(stats.receive.multicast_packets, "multicast");
	STORE_COUNTER(stats.receive.dropped, "rx_dropped");
	STORE_COUNTER(stats.send.packets, "tx_packets");
	STORE_COUNTER(stats.send.errors, "tx_errors");
	STORE_COUNTER(stats.send.dropped, "tx_dropped");
	STORE_COUNTER(stats.collisions, "collisions");

#undef STORE_COUNTER

	status = read_counter(name, "rx_bytes", value);
	if (status != B_OK)
		return status;
	stats.receive.bytes = value;

	status = read_counter(name, "tx_bytes", value);
	if (status != B_OK)
		return status;
	stats.send.bytes = value;

	return B_OK;
}

#endif	// __linux__

}	// namespace


//	#pragma mark - BNetworkInterfaceAddress


BNetworkInterfaceAddress::BNetworkInterfaceAddress()
	:
	fIndex(-1),
	fFlags(0)
{
}


BNetworkInterfaceAddress::~BNetworkInterfaceAddress()
{
}


status_t
BNetworkInterfaceAddress::SetTo(const BNetworkInterface& interface, int32 index)
{
	if (index < 0)
		return B_BAD_INDEX;

	std::vector<InterfaceAddressInfo> addresses;
	status_t status = collect_addresses(interface.Name(), addresses);
	if (status != B_OK)
		return status;

	if ((size_t)index >= addresses.size())
		return B_BAD_INDEX;

	const InterfaceAddressInfo& info = addresses[index];
	fIndex = index;
	fAddress = info.address;
	fMask = info.mask;
	fBroadcast = info.broadcast;
	fFlags = info.flags;

	return B_OK;
}


void
BNetworkInterfaceAddress::SetAddress(const BNetworkAddress& address)
{
	fAddress = address;
}


void
BNetworkInterfaceAddress::SetMask(const BNetworkAddress& mask)
{
	fMask = mask;
}


void
BNetworkInterfaceAddress::SetBroadcast(const BNetworkAddress& broadcast)
{
	fBroadcast = broadcast;
}


void
BNetworkInterfaceAddress::SetDestination(const BNetworkAddress& destination)
{
	fBroadcast = destination;
}


void
BNetworkInterfaceAddress::SetFlags(uint32 flags)
{
	fFlags = flags;
}


//	#pragma mark - BNetworkInterface


BNetworkInterface::BNetworkInterface()
{
	Unset();
}


BNetworkInterface::BNetworkInterface(const char* name)
{
	SetTo(name);
}


BNetworkInterface::BNetworkInterface(uint32 index)
{
	SetTo(index);
}


BNetworkInterface::~BNetworkInterface()
{
}


void
BNetworkInterface::Unset()
{
	fName[0] = '\0';
}


void
BNetworkInterface::SetTo(const char* name)
{
	if (name == NULL)
		Unset();
	else {
#ifdef _WIN32
		snprintf(fName, sizeof(fName), "%s", name);
#else
		strlcpy(fName, name, IF_NAMESIZE);
#endif
	}
}


status_t
BNetworkInterface::SetTo(uint32 index)
{
#ifdef _WIN32
	WindowsInterfaceAdapter adapter;
	if (!find_windows_adapter(NULL, index, adapter))
		return B_ENTRY_NOT_FOUND;

	ULONG size = 15000;
	std::vector<unsigned char> buffer(size);
	ULONG status = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_PREFIX,
		NULL, reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()), &size);
	if (status == ERROR_BUFFER_OVERFLOW) {
		buffer.resize(size);
		status = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_PREFIX,
			NULL, reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()), &size);
	}
	if (status != NO_ERROR)
		return B_ERROR;

	PIP_ADAPTER_ADDRESSES current
		= reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data());
	for (; current != NULL; current = current->Next) {
		if (current->IfIndex == index || current->Ipv6IfIndex == index) {
			snprintf(fName, sizeof(fName), "%s", current->AdapterName);
			return B_OK;
		}
	}
	return B_ENTRY_NOT_FOUND;
#else
	char name[IF_NAMESIZE];
	if (if_indextoname(index, name) == NULL) {
		Unset();
		return errno;
	}

	SetTo(name);
	return B_OK;
#endif
}


bool
BNetworkInterface::Exists() const
{
#ifdef _WIN32
	WindowsInterfaceAdapter adapter;
	return find_windows_adapter(fName, 0, adapter);
#else
	return fName[0] != '\0' && if_nametoindex(fName) != 0;
#endif
}


const char*
BNetworkInterface::Name() const
{
	return fName;
}


uint32
BNetworkInterface::Index() const
{
#ifdef _WIN32
	WindowsInterfaceAdapter adapter;
	return find_windows_adapter(fName, 0, adapter) ? adapter.index : 0;
#else
	return if_nametoindex(fName);
#endif
}


uint32
BNetworkInterface::Flags() const
{
#ifdef _WIN32
	WindowsInterfaceAdapter adapter;
	return find_windows_adapter(fName, 0, adapter) ? adapter.flags : 0;
#else
	ifreq request;
	if (do_request(request, Name(), SIOCGIFFLAGS) != B_OK)
		return 0;

	return request.ifr_flags;
#endif
}


uint32
BNetworkInterface::MTU() const
{
#ifdef _WIN32
	WindowsInterfaceAdapter adapter;
	return find_windows_adapter(fName, 0, adapter) ? adapter.mtu : 0;
#else
	ifreq request;
	if (do_request(request, Name(), SIOCGIFMTU) != B_OK)
		return 0;

	return request.ifr_mtu;
#endif
}


int32
BNetworkInterface::Media() const
{
#ifdef __linux__
	// Haiku reports the media through SIOCGIFMEDIA. Linux has none; BNetworkDevice
	// reads the speed and duplex from sysfs instead.
	return BNetworkDevice(fName).Media();
#else
	// Haiku reports the media through SIOCGIFMEDIA. The host has no such ioctl;
	// ethtool is needed instead.
	return -1;
#endif
}


uint32
BNetworkInterface::Metric() const
{
#ifdef _WIN32
	return 0;
#else
	ifreq request;
	if (do_request(request, Name(), SIOCGIFMETRIC) != B_OK)
		return 0;

	return request.ifr_metric;
#endif
}


uint32
BNetworkInterface::Type() const
{
	// Haiku returns IFT_* values. Linux reports ARPHRD_* values, and Cosmoe
	// has no mapping between the two yet.
	return 0;
}


status_t
BNetworkInterface::GetStats(ifreq_stats& stats)
{
#ifdef __linux__
	return read_statistics(Name(), stats);
#else
	return B_NOT_SUPPORTED;
#endif
}


bool
BNetworkInterface::HasLink() const
{
#ifdef _WIN32
	return (Flags() & IFF_RUNNING) != 0;
#else
	// IFF_RUNNING is the host's name for a link that carries traffic
	return (Flags() & IFF_RUNNING) != 0;
#endif
}


status_t
BNetworkInterface::SetFlags(uint32 flags)
{
#ifdef _WIN32
	(void)flags;
	return B_NOT_SUPPORTED;
#else
	ifreq request;
	prepare_request(request, Name());
	request.ifr_flags = flags;

	return perform_ioctl(request, SIOCSIFFLAGS);
#endif
}


status_t
BNetworkInterface::SetMTU(uint32 mtu)
{
#ifdef _WIN32
	(void)mtu;
	return B_NOT_SUPPORTED;
#else
	ifreq request;
	prepare_request(request, Name());
	request.ifr_mtu = mtu;

	return perform_ioctl(request, SIOCSIFMTU);
#endif
}


status_t
BNetworkInterface::SetMedia(int32 /*media*/)
{
	// See Media(): Linux sets the media through ethtool, not through an ioctl
	return B_NOT_SUPPORTED;
}


status_t
BNetworkInterface::SetMetric(uint32 metric)
{
#ifdef _WIN32
	(void)metric;
	return B_NOT_SUPPORTED;
#else
	ifreq request;
	prepare_request(request, Name());
	request.ifr_metric = metric;

	return perform_ioctl(request, SIOCSIFMETRIC);
#endif
}


int32
BNetworkInterface::CountAddresses() const
{
	std::vector<InterfaceAddressInfo> addresses;
	if (collect_addresses(Name(), addresses) != B_OK)
		return 0;

	return (int32)addresses.size();
}


status_t
BNetworkInterface::GetAddressAt(int32 index, BNetworkInterfaceAddress& address)
{
	return address.SetTo(*this, index);
}


int32
BNetworkInterface::FindAddress(const BNetworkAddress& address)
{
	std::vector<InterfaceAddressInfo> addresses;
	if (collect_addresses(Name(), addresses) != B_OK)
		return -1;

	for (size_t index = 0; index < addresses.size(); index++) {
		if (addresses[index].address.Equals(address, false))
			return (int32)index;
	}

	return -1;
}


int32
BNetworkInterface::FindFirstAddress(int family)
{
	std::vector<InterfaceAddressInfo> addresses;
	if (collect_addresses(Name(), addresses) != B_OK)
		return -1;

	for (size_t index = 0; index < addresses.size(); index++) {
		if (family == AF_UNSPEC || addresses[index].address.Family() == family)
			return (int32)index;
	}

	return -1;
}


status_t
BNetworkInterface::AddAddress(const BNetworkInterfaceAddress& /*address*/)
{
	// The host configures addresses through rtnetlink (RTM_NEWADDR), not
	// through the BSD SIOCAIFADDR ioctl.
	return B_NOT_SUPPORTED;
}


status_t
BNetworkInterface::AddAddress(const BNetworkAddress& /*local*/)
{
	return B_NOT_SUPPORTED;
}


status_t
BNetworkInterface::SetAddress(const BNetworkInterfaceAddress& /*address*/)
{
	return B_NOT_SUPPORTED;
}


status_t
BNetworkInterface::RemoveAddress(const BNetworkInterfaceAddress& /*address*/)
{
	// The host removes addresses through rtnetlink (RTM_DELADDR)
	return B_NOT_SUPPORTED;
}


status_t
BNetworkInterface::RemoveAddress(const BNetworkAddress& /*address*/)
{
	return B_NOT_SUPPORTED;
}


status_t
BNetworkInterface::RemoveAddressAt(int32 /*index*/)
{
	return B_NOT_SUPPORTED;
}


status_t
BNetworkInterface::GetHardwareAddress(BNetworkAddress& address)
{
#ifdef _WIN32
	WindowsInterfaceAdapter adapter;
	if (!find_windows_adapter(fName, 0, adapter))
		return B_ENTRY_NOT_FOUND;
	if (adapter.hardwareAddressLength == 0)
		return B_NOT_SUPPORTED;
	address.SetToLinkLevel(adapter.hardwareAddress,
		adapter.hardwareAddressLength);
	address.SetLinkLevelIndex(adapter.index);
	return B_OK;
#else
#ifdef __APPLE__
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
#ifdef __linux__
	ifreq request;
	status_t status = do_request(request, Name(), SIOCGIFHWADDR);
	if (status != B_OK)
		return status;

	// The host fills sa_family with the ARPHRD_* type of the device
	int type = request.ifr_hwaddr.sa_family;
	if (type != ARPHRD_ETHER && type != ARPHRD_LOOPBACK)
		return B_NOT_SUPPORTED;

	address.SetToLinkLevel((const uint8*)request.ifr_hwaddr.sa_data, 6);
	address.SetLinkLevelIndex(Index());

	return B_OK;
#else
	return B_NOT_SUPPORTED;
#endif
#endif
#endif
}


status_t
BNetworkInterface::AddRoute(const BNetworkRoute& /*route*/)
{
	// The host adds routes through rtnetlink (RTM_NEWROUTE)
	return B_NOT_SUPPORTED;
}


status_t
BNetworkInterface::AddDefaultRoute(const BNetworkAddress& /*gateway*/)
{
	return B_NOT_SUPPORTED;
}


status_t
BNetworkInterface::RemoveRoute(const BNetworkRoute& /*route*/)
{
	// The host removes routes through rtnetlink (RTM_DELROUTE)
	return B_NOT_SUPPORTED;
}


status_t
BNetworkInterface::RemoveRoute(int /*family*/, const BNetworkRoute& /*route*/)
{
	return B_NOT_SUPPORTED;
}


status_t
BNetworkInterface::RemoveDefaultRoute(int /*family*/)
{
	return B_NOT_SUPPORTED;
}


status_t
BNetworkInterface::GetRoutes(int family,
	BObjectList<BNetworkRoute, true>& routes) const
{
	return BNetworkRoute::GetRoutes(family, Name(), routes);
}


status_t
BNetworkInterface::GetDefaultRoute(int family, BNetworkRoute& route) const
{
	return BNetworkRoute::GetDefaultRoute(family, Name(), route);
}


status_t
BNetworkInterface::GetDefaultGateway(int family, BNetworkAddress& gateway) const
{
	return BNetworkRoute::GetDefaultGateway(family, Name(), gateway);
}


status_t
BNetworkInterface::AutoConfigure(int /*family*/)
{
	// Haiku asks the net_server to configure the interface. Cosmoe has no
	// net_server, and no DHCP client runs in the process yet.
	return B_NOT_SUPPORTED;
}
