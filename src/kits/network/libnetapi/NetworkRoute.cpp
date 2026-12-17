/*
 * Copyright 2013-2015 Haiku, Inc. All rights reserved.
 * Distributed under the terms of the MIT License.
 */

#include <NetworkRoute.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <net/if.h>
#include <netinet/in.h>
#endif
#include <errno.h>
#if defined(__FreeBSD__) || defined(__APPLE__)
#include <sys/param.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <net/route.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <new>
#include <vector>

#include <AutoDeleter.h>


#if defined(__APPLE__)
// Darwin reserves 0x40000000 for RTF_GLOBAL.
#define RTF_DEFAULT 0x80000000u
#elif defined(__FreeBSD__)
#ifndef RTF_DEFAULT
#define RTF_DEFAULT 0x40000000
#endif
#endif


// Linux's sockaddr has no sa_len: the length follows from the family.
static size_t
address_length(const sockaddr& address)
{
	switch (address.sa_family) {
		case AF_INET:
			return sizeof(sockaddr_in);
		case AF_INET6:
			return sizeof(sockaddr_in6);
		default:
			return sizeof(sockaddr);
	}
}


BNetworkRoute::BNetworkRoute()
{
	memset(&fRouteEntry, 0, sizeof(route_entry));
}


BNetworkRoute::~BNetworkRoute()
{
	UnsetDestination();
	UnsetMask();
	UnsetGateway();
	UnsetSource();
}


status_t
BNetworkRoute::SetTo(const BNetworkRoute& other)
{
	return SetTo(other.RouteEntry());
}


status_t
BNetworkRoute::SetTo(const route_entry& routeEntry)
{
	#define SET_ADDRESS(address, setFunction) \
		if (routeEntry.address != NULL) { \
			result = setFunction(*routeEntry.address); \
			if (result != B_OK) \
				return result; \
		}

	status_t result;
	SET_ADDRESS(destination, SetDestination)
	SET_ADDRESS(mask, SetMask)
	SET_ADDRESS(gateway, SetGateway)
	SET_ADDRESS(source, SetSource)

	SetFlags(routeEntry.flags);
	SetMTU(routeEntry.mtu);
	return B_OK;
}


void
BNetworkRoute::Adopt(BNetworkRoute& other)
{
	memcpy(&fRouteEntry, &other.fRouteEntry, sizeof(route_entry));
	memset(&other.fRouteEntry, 0, sizeof(route_entry));
}


const route_entry&
BNetworkRoute::RouteEntry() const
{
	return fRouteEntry;
}


const sockaddr*
BNetworkRoute::Destination() const
{
	return fRouteEntry.destination;
}


status_t
BNetworkRoute::SetDestination(const sockaddr& destination)
{
	return _AllocateAndSetAddress(destination, fRouteEntry.destination);
}


void
BNetworkRoute::UnsetDestination()
{
	_FreeAndUnsetAddress(fRouteEntry.destination);
}


const sockaddr*
BNetworkRoute::Mask() const
{
	return fRouteEntry.mask;
}


status_t
BNetworkRoute::SetMask(const sockaddr& mask)
{
	return _AllocateAndSetAddress(mask, fRouteEntry.mask);
}


void
BNetworkRoute::UnsetMask()
{
	_FreeAndUnsetAddress(fRouteEntry.mask);
}


const sockaddr*
BNetworkRoute::Gateway() const
{
	return fRouteEntry.gateway;
}


status_t
BNetworkRoute::SetGateway(const sockaddr& gateway)
{
	return _AllocateAndSetAddress(gateway, fRouteEntry.gateway);
}


void
BNetworkRoute::UnsetGateway()
{
	_FreeAndUnsetAddress(fRouteEntry.gateway);
}


const sockaddr*
BNetworkRoute::Source() const
{
	return fRouteEntry.source;
}


status_t
BNetworkRoute::SetSource(const sockaddr& source)
{
	return _AllocateAndSetAddress(source, fRouteEntry.source);
}


void
BNetworkRoute::UnsetSource()
{
	_FreeAndUnsetAddress(fRouteEntry.source);
}


uint32
BNetworkRoute::Flags() const
{
	return fRouteEntry.flags;
}


void
BNetworkRoute::SetFlags(uint32 flags)
{
	fRouteEntry.flags = flags;
}


uint32
BNetworkRoute::MTU() const
{
	return fRouteEntry.mtu;
}


void
BNetworkRoute::SetMTU(uint32 mtu)
{
	fRouteEntry.mtu = mtu;
}


int
BNetworkRoute::AddressFamily() const
{
	#define RETURN_FAMILY_IF_SET(address) \
		if (fRouteEntry.address != NULL \
			&& fRouteEntry.address->sa_family != AF_UNSPEC) { \
			return fRouteEntry.address->sa_family; \
		}

	RETURN_FAMILY_IF_SET(destination)
	RETURN_FAMILY_IF_SET(mask)
	RETURN_FAMILY_IF_SET(gateway)
	RETURN_FAMILY_IF_SET(source)

	return AF_UNSPEC;
}


status_t
BNetworkRoute::GetDefaultRoute(int family, const char* interfaceName,
	BNetworkRoute& route)
{
#ifdef _WIN32
	(void)family;
	(void)interfaceName;
	(void)route;
	return B_NOT_SUPPORTED;
#else
	BObjectList<BNetworkRoute, true> routes(1);
	status_t result = GetRoutes(family, interfaceName, RTF_DEFAULT, routes);
	if (result != B_OK)
		return result;

	if (routes.CountItems() == 0)
		return B_ENTRY_NOT_FOUND;

	route.Adopt(*routes.ItemAt(0));
	return B_OK;
#endif
}


status_t
BNetworkRoute::GetDefaultGateway(int family, const char* interfaceName,
	sockaddr& gateway)
{
#ifdef _WIN32
	(void)family;
	(void)interfaceName;
	(void)gateway;
	return B_NOT_SUPPORTED;
#else
	BNetworkRoute route;
	status_t result = GetDefaultRoute(family, interfaceName, route);
	if (result != B_OK)
		return result;

	const sockaddr* defaultGateway = route.Gateway();
	if (defaultGateway == NULL)
		return B_ENTRY_NOT_FOUND;

	memcpy(&gateway, defaultGateway, address_length(*defaultGateway));
	return B_OK;
#endif
}


status_t
BNetworkRoute::GetRoutes(int family, BObjectList<BNetworkRoute, true>& routes)
{
	return GetRoutes(family, NULL, 0, routes);
}


status_t
BNetworkRoute::GetRoutes(int family, const char* interfaceName,
	BObjectList<BNetworkRoute, true>& routes)
{
	return GetRoutes(family, interfaceName, 0, routes);
}


namespace {

#ifndef _WIN32
struct RouteData {
	char		interface[IF_NAMESIZE];
	sockaddr_storage destination;
	sockaddr_storage mask;
	sockaddr_storage gateway;
	bool		hasGateway;
	uint32		flags;
	uint32		mtu;
	uint32		metric;
};


#if defined(__FreeBSD__) || defined(__APPLE__)
static void
copy_route_address(sockaddr_storage& storage, const struct sockaddr* address,
	int family)
{
	memset(&storage, 0, sizeof(storage));
	if (address != NULL && address->sa_family == family) {
		size_t length = address->sa_len;
		if (length > sizeof(storage))
			length = sizeof(storage);
		memcpy(&storage, address, length);
	} else {
		struct sockaddr* sa = (struct sockaddr*)&storage;
		sa->sa_len = family == AF_INET
			? sizeof(struct sockaddr_in) : sizeof(struct sockaddr_in6);
		sa->sa_family = family;
	}
}


static bool
route_address_is_zero(const sockaddr_storage& storage, int family)
{
	if (family == AF_INET) {
		const sockaddr_in& in = (const sockaddr_in&)storage;
		return in.sin_addr.s_addr == 0;
	}
	if (family == AF_INET6) {
		const sockaddr_in6& in6 = (const sockaddr_in6&)storage;
		for (int i = 0; i < 16; i++) {
			if (in6.sin6_addr.s6_addr[i] != 0)
				return false;
		}
		return true;
	}
	return false;
}


void
read_bsd_routes(int family, std::vector<RouteData>& routes)
{
	int mib[6] = { CTL_NET, PF_ROUTE, 0, family, NET_RT_DUMP, 0 };
	size_t length = 0;
	if (sysctl(mib, 6, NULL, &length, NULL, 0) != 0 || length == 0)
		return;

	size_t capacity = length * 4 / 3 + sizeof(struct rt_msghdr) * 4;
	char* buffer = (char*)malloc(capacity);
	if (buffer == NULL)
		return;

	length = capacity;
	if (sysctl(mib, 6, buffer, &length, NULL, 0) != 0) {
		free(buffer);
		return;
	}

	size_t offset = 0;
	while (offset + sizeof(struct rt_msghdr) <= length) {
		struct rt_msghdr* header
			= (struct rt_msghdr*)(buffer + offset);
		size_t messageLength = header->rtm_msglen;
		if (messageLength < sizeof(struct rt_msghdr)
			|| offset + messageLength > length)
			break;
		offset += messageLength;

		if (header->rtm_version != RTM_VERSION)
			continue;
		if ((header->rtm_flags & RTF_UP) == 0)
			continue;
		if (family == AF_INET6 && (header->rtm_flags & RTF_REJECT) != 0)
			continue;

		const struct sockaddr* destination = NULL;
		const struct sockaddr* mask = NULL;
		const struct sockaddr* gateway = NULL;
		char* address = (char*)(header + 1);
		char* end = (char*)header + messageLength;
		for (int i = 0; i < RTAX_MAX; i++) {
			if ((header->rtm_addrs & (1 << i)) == 0)
				continue;
			// Route netmasks may omit the family and trailing zero bytes.
			if (end - address < 2)
				break;
			const struct sockaddr* sa = (const struct sockaddr*)address;
			if (sa->sa_len > end - address)
				break;
			if (i == RTAX_DST)
				destination = sa;
			else if (i == RTAX_GATEWAY)
				gateway = sa;
			else if (i == RTAX_NETMASK)
				mask = sa;

#ifdef __APPLE__
			const size_t alignment = sizeof(uint32);
#else
			const size_t alignment = sizeof(long);
#endif
			size_t step = sa->sa_len == 0 ? alignment
				: (sa->sa_len + alignment - 1) & ~(alignment - 1);
			if (step > (size_t)(end - address))
				break;
			address += step;
		}

		if (destination == NULL || destination->sa_family != family)
			continue;

		RouteData route;
		memset(&route, 0, sizeof(route));
		if (if_indextoname(header->rtm_index, route.interface) == NULL)
			route.interface[0] = '\0';
		copy_route_address(route.destination, destination, family);
		copy_route_address(route.mask, mask, family);
		if (mask != NULL && mask->sa_family == AF_UNSPEC && mask->sa_len > 2) {
			memcpy((char*)&route.mask + 2, (const char*)mask + 2,
				std::min((size_t)mask->sa_len, sizeof(route.mask)) - 2);
		}

		bool hasGateway = gateway != NULL && gateway->sa_family == family;
		copy_route_address(route.gateway, hasGateway ? gateway : NULL, family);
		route.hasGateway = (header->rtm_flags & RTF_GATEWAY) != 0
			&& hasGateway;
		route.flags = header->rtm_flags;
		if (route_address_is_zero(route.destination, family)
			&& route_address_is_zero(route.mask, family)) {
			route.flags |= RTF_DEFAULT;
		}
		route.mtu = (uint32)header->rtm_rmx.rmx_mtu;
#ifdef __APPLE__
		// Prefer a system-wide route over one scoped to a single interface.
		route.metric = (header->rtm_flags & RTF_IFSCOPE) != 0;
#else
		route.metric = (uint32)header->rtm_rmx.rmx_metric;
#endif
		routes.push_back(route);
	}

	free(buffer);
}


void
read_ipv4_routes(std::vector<RouteData>& routes)
{
	read_bsd_routes(AF_INET, routes);
}


void
read_ipv6_routes(std::vector<RouteData>& routes)
{
	read_bsd_routes(AF_INET6, routes);
}
#else
void
set_ipv4(sockaddr_storage& storage, uint32 address)
{
	memset(&storage, 0, sizeof(storage));
	sockaddr_in& in = (sockaddr_in&)storage;
	in.sin_family = AF_INET;
	in.sin_addr.s_addr = address;
		// /proc/net/route prints the address as it is stored
}


bool
parse_ipv6(const char* hex, sockaddr_storage& storage)
{
	memset(&storage, 0, sizeof(storage));
	sockaddr_in6& in6 = (sockaddr_in6&)storage;
	in6.sin6_family = AF_INET6;
	for (int i = 0; i < 16; i++) {
		unsigned int byte;
		if (sscanf(hex + 2 * i, "%2x", &byte) != 1)
			return false;
		in6.sin6_addr.s6_addr[i] = (uint8)byte;
	}
	return true;
}


void
set_ipv6_mask(sockaddr_storage& storage, unsigned int prefixLength)
{
	memset(&storage, 0, sizeof(storage));
	sockaddr_in6& in6 = (sockaddr_in6&)storage;
	in6.sin6_family = AF_INET6;
	for (unsigned int i = 0; i < 16 && prefixLength > 0; i++) {
		unsigned int bits = std::min(prefixLength, 8u);
		in6.sin6_addr.s6_addr[i] = (uint8)(0xff << (8 - bits));
		prefixLength -= bits;
	}
}


// IPv4 routes from /proc/net/route:
// Iface Destination Gateway Flags RefCnt Use Metric Mask MTU Window IRTT
void
read_ipv4_routes(std::vector<RouteData>& routes)
{
	FILE* file = fopen("/proc/net/route", "r");
	if (file == NULL)
		return;

	char line[256];
	if (fgets(line, sizeof(line), file) != NULL) {
		while (fgets(line, sizeof(line), file) != NULL) {
			char interface[IF_NAMESIZE + 1];
			unsigned int destination, gateway, flags, refCount, use, metric,
				mask, mtu;
			if (sscanf(line, "%16s %x %x %x %u %u %u %x %u", interface,
					&destination, &gateway, &flags, &refCount, &use, &metric,
					&mask, &mtu) != 9) {
				continue;
			}

			RouteData route;
			memset(&route, 0, sizeof(route));
			strlcpy(route.interface, interface, sizeof(route.interface));
			set_ipv4(route.destination, destination);
			set_ipv4(route.mask, mask);
			set_ipv4(route.gateway, gateway);
			route.hasGateway = (flags & RTF_GATEWAY) != 0;
			route.flags = flags;
			if (destination == 0 && mask == 0)
				route.flags |= RTF_DEFAULT;
			route.mtu = mtu;
			route.metric = metric;
			routes.push_back(route);
		}
	}
	fclose(file);
}


// IPv6 routes from /proc/net/ipv6_route:
// dest dest-len src src-len next-hop metric refcnt use flags iface
void
read_ipv6_routes(std::vector<RouteData>& routes)
{
	FILE* file = fopen("/proc/net/ipv6_route", "r");
	if (file == NULL)
		return;

	char line[256];
	while (fgets(line, sizeof(line), file) != NULL) {
		char destination[33], source[33], nextHop[33];
		char interface[IF_NAMESIZE + 1];
		unsigned int destinationLength, sourceLength, metric, refCount, use,
			flags;
		if (sscanf(line, "%32s %x %32s %x %32s %x %x %x %x %16s",
				destination, &destinationLength, source, &sourceLength,
				nextHop, &metric, &refCount, &use, &flags, interface) != 10) {
			continue;
		}
		if ((flags & RTF_REJECT) != 0)
			continue;

		RouteData route;
		memset(&route, 0, sizeof(route));
		strlcpy(route.interface, interface, sizeof(route.interface));
		if (!parse_ipv6(destination, route.destination)
			|| !parse_ipv6(nextHop, route.gateway)) {
			continue;
		}
		set_ipv6_mask(route.mask, destinationLength);
		route.hasGateway = (flags & RTF_GATEWAY) != 0;
		route.flags = flags;
		if (destinationLength == 0)
			route.flags |= RTF_DEFAULT;
		route.metric = metric;
		routes.push_back(route);
	}
	fclose(file);
}
#endif
	#endif	// !_WIN32

}	// namespace


status_t
BNetworkRoute::GetRoutes(int family, const char* interfaceName,
	uint32 filterFlags, BObjectList<BNetworkRoute, true>& routes)
{
#ifdef _WIN32
	(void)family;
	(void)interfaceName;
	(void)filterFlags;
	(void)routes;
	return B_NOT_SUPPORTED;
#else
	// Haiku asks the stack with SIOCGRTTABLE; Linux uses /proc and BSD hosts
	// uses a NET_RT_DUMP sysctl.
	std::vector<RouteData> found;
	if (family == AF_INET)
		read_ipv4_routes(found);
	else if (family == AF_INET6)
		read_ipv6_routes(found);
	else
		return B_NOT_SUPPORTED;

	// The preferred route first, so GetDefaultRoute() picks what the kernel uses
	std::stable_sort(found.begin(), found.end(),
		[](const RouteData& a, const RouteData& b) {
			return a.metric < b.metric;
		});

	for (size_t i = 0; i < found.size(); i++) {
		const RouteData& routeData = found[i];
		if ((interfaceName != NULL
				&& strcmp(routeData.interface, interfaceName) != 0)
			|| (filterFlags != 0 && (routeData.flags & filterFlags) == 0)) {
			continue;
		}

		route_entry entry;
		memset(&entry, 0, sizeof(entry));
		entry.destination = (sockaddr*)&routeData.destination;
		entry.mask = (sockaddr*)&routeData.mask;
		if (routeData.hasGateway)
			entry.gateway = (sockaddr*)&routeData.gateway;
		entry.flags = routeData.flags;
		entry.mtu = routeData.mtu;

		BNetworkRoute* route = new(std::nothrow) BNetworkRoute;
		if (route == NULL)
			return B_NO_MEMORY;

		status_t result = route->SetTo(entry);
		if (result != B_OK) {
			delete route;
			return result;
		}

		if (!routes.AddItem(route)) {
			delete route;
			return B_NO_MEMORY;
		}
	}

	return B_OK;
#endif
}


status_t
BNetworkRoute::_AllocateAndSetAddress(const sockaddr& from,
	sockaddr*& to)
{

	if (to == NULL) {
		to = (sockaddr*)malloc(sizeof(sockaddr_storage));
		if (to == NULL)
			return B_NO_MEMORY;
	}

	memcpy(to, &from, address_length(from));
	return B_OK;
}


void
BNetworkRoute::_FreeAndUnsetAddress(sockaddr*& address)
{
	free(address);
	address = NULL;
}
