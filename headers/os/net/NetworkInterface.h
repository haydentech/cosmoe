/*
 * Copyright 2010, Haiku, Inc. All Rights Reserved.
 * Distributed under the terms of the MIT License.
 */
#ifndef _NETWORK_INTERFACE_H
#define _NETWORK_INTERFACE_H


#ifndef _WIN32
#include <net/if.h>
#if defined(__APPLE__)
#include <net/if_types.h>
#endif
#else
// Windows doesn't have IF_NAMESIZE, define a reasonable value
#undef IF_NAMESIZE
#define IF_NAMESIZE 256
#ifndef IFF_RUNNING
#define IFF_RUNNING 0x0001
#endif
#endif

#include <ObjectList.h>
#include <NetworkAddress.h>

#ifdef _WIN32
// Windows headers define 'interface' as a macro, which conflicts with parameter names
#undef interface
#endif


class BNetworkInterface;
class BNetworkRoute;


#ifndef __HAIKU__
// Haiku declares the interface statistics in <net/if.h>; the host headers do
// not, so Cosmoe declares the same structures here.
struct ifreq_stream_stats {	uint32_t	packets;
	uint32_t	errors;
	uint64_t	bytes;
	uint32_t	multicast_packets;
	uint32_t	dropped;
};

struct ifreq_stats {
	struct ifreq_stream_stats	receive;
	struct ifreq_stream_stats	send;
	uint32_t					collisions;
};

// Flag bits that only Haiku defines. The values match Haiku's <net/if.h>.
#ifndef IFF_LINK
#	define IFF_LINK				0x1000	/* link is up */
#endif
#ifndef IFF_RUNNING
#	define IFF_RUNNING			0x0001	/* interface is running */
#endif
#ifndef IFF_AUTO_CONFIGURED
#	define IFF_AUTO_CONFIGURED	0x2000	/* address was configured */
#endif
#ifndef IFF_CONFIGURING
#	define IFF_CONFIGURING		0x4000	/* address is being configured */
#endif
#ifndef IFF_MEDIA
#	define IFF_MEDIA			0x8000	/* media is known */
#endif
#endif


class BNetworkInterfaceAddress {
public:
								BNetworkInterfaceAddress();
								~BNetworkInterfaceAddress();

			status_t			SetTo(const BNetworkInterface& interface,
									int32 index);

			void				SetAddress(const BNetworkAddress& address);
			void				SetMask(const BNetworkAddress& mask);
			void				SetBroadcast(const BNetworkAddress& broadcast);
			void				SetDestination(
									const BNetworkAddress& destination);

			BNetworkAddress&	Address() { return fAddress; }
			BNetworkAddress&	Mask() { return fMask; }
			BNetworkAddress&	Broadcast() { return fBroadcast; }
			BNetworkAddress&	Destination() { return fBroadcast; }

			const BNetworkAddress& Address() const { return fAddress; }
			const BNetworkAddress& Mask() const { return fMask; }
			const BNetworkAddress& Broadcast() const { return fBroadcast; }
			const BNetworkAddress& Destination() const { return fBroadcast; }

			void				SetFlags(uint32 flags);
			uint32				Flags() const { return fFlags; }

			int32				Index() const { return fIndex; }

private:
			int32				fIndex;
			BNetworkAddress		fAddress;
			BNetworkAddress		fMask;
			BNetworkAddress		fBroadcast;
			uint32				fFlags;
};


class BNetworkInterface {
public:
								BNetworkInterface();
								BNetworkInterface(const char* name);
								BNetworkInterface(uint32 index);
								~BNetworkInterface();

			void				Unset();
			void				SetTo(const char* name);
			status_t			SetTo(uint32 index);

			bool				Exists() const;

			const char*			Name() const;
			uint32				Index() const;
			uint32				Flags() const;
			uint32				MTU() const;
			int32				Media() const;
			uint32				Metric() const;
			uint32				Type() const;
			status_t			GetStats(ifreq_stats& stats);
			bool				HasLink() const;

			status_t			SetFlags(uint32 flags);
			status_t			SetMTU(uint32 mtu);
			status_t			SetMedia(int32 media);
			status_t			SetMetric(uint32 metric);

			int32				CountAddresses() const;
			status_t			GetAddressAt(int32 index,
									BNetworkInterfaceAddress& address);
			int32				FindAddress(const BNetworkAddress& address);
			int32				FindFirstAddress(int family);

			status_t			AddAddress(
									const BNetworkInterfaceAddress& address);
			status_t			AddAddress(const BNetworkAddress& address);
			status_t			SetAddress(
									const BNetworkInterfaceAddress& address);
			status_t			RemoveAddress(
									const BNetworkInterfaceAddress& address);
			status_t			RemoveAddress(const BNetworkAddress& address);
			status_t			RemoveAddressAt(int32 index);

			status_t			GetHardwareAddress(BNetworkAddress& address);

			status_t			AddRoute(const BNetworkRoute& route);
			status_t			AddDefaultRoute(const BNetworkAddress& gateway);
			status_t			RemoveRoute(const BNetworkRoute& route);
			status_t			RemoveRoute(int family,
									const BNetworkRoute& route);
			status_t			RemoveDefaultRoute(int family);
			status_t			GetRoutes(int family,
									BObjectList<BNetworkRoute, true>& routes) const;
			status_t			GetDefaultRoute(int family,
									BNetworkRoute& route) const;
			status_t			GetDefaultGateway(int family,
									BNetworkAddress& gateway) const;

			status_t			AutoConfigure(int family);

private:
			char				fName[IF_NAMESIZE];
			BList				fAddresses;
};


#endif	// _NETWORK_INTERFACE_H
