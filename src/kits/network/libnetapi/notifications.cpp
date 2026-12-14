/*
 * Copyright 2008, Haiku, Inc. All Rights Reserved.
 * Distributed under the terms of the MIT License.
 */

/*!	On Haiku the notifications API uses the generic syscall interface of the
	network stack's notification module. Cosmoe has no net_server and no such
	syscall, so the watch runs in-process: a thread listens to the kernel's
	route netlink socket and sends B_NETWORK_MONITOR messages to the target.
*/


#include <NetworkNotifications.h>

#include <string.h>

#include <Messenger.h>

#if defined(__HAIKU__)

#include <net_notifications.h>

#include <MessengerPrivate.h>
#include <generic_syscall_defs.h>
#include <syscalls.h>


static status_t
check_for_notifications_syscall(void)
{
	uint32 version = 0;
	return _kern_generic_syscall(NET_NOTIFICATIONS_SYSCALLS, B_SYSCALL_INFO,
		&version, sizeof(version));
}


//	#pragma mark -


status_t
start_watching_network(uint32 flags, const BMessenger& target)
{
	if (check_for_notifications_syscall() != B_OK)
		return B_NOT_SUPPORTED;

	BMessenger::Private targetPrivate(const_cast<BMessenger&>(target));
	net_notifications_control control;
	control.flags = flags;
	control.port = targetPrivate.Port();
	control.token = targetPrivate.Token();

	return _kern_generic_syscall(NET_NOTIFICATIONS_SYSCALLS,
		NET_NOTIFICATIONS_CONTROL_WATCHING, &control,
		sizeof(net_notifications_control));
}


status_t
start_watching_network(uint32 flags, const BHandler* handler,
	const BLooper* looper)
{
	const BMessenger target(handler, looper);
	return start_watching_network(flags, target);
}


status_t
stop_watching_network(const BMessenger& target)
{
	return start_watching_network(0, target);
		// start_watching_network() without flags just stops everything
}


status_t
stop_watching_network(const BHandler* handler, const BLooper* looper)
{
	const BMessenger target(handler, looper);
	return stop_watching_network(target);
}

#elif defined(__linux__)

#include <errno.h>
#include <net/if.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <sys/socket.h>
#include <unistd.h>

#include <linux/netlink.h>
#include <linux/rtnetlink.h>

#include <vector>


namespace {


/*! Listens to the kernel's route netlink socket and forwards interface events
	to a messenger.
*/
class NetworkWatcher {
public:
								NetworkWatcher(const BMessenger& target,
									uint32 eventMask);
								~NetworkWatcher();

			status_t			InitCheck() const { return fInitStatus; }

			status_t			Start();
			void				Stop();

			const BMessenger&	Target() const { return fTarget; }
			void				SetEventMask(uint32 eventMask)
									{ fEventMask = eventMask; }

private:
	static	void*				_ThreadEntry(void* argument);
			void				_Run();
			void				_HandleMessage(struct nlmsghdr* header);
			void				_GetInterfaceName(struct nlmsghdr* header,
									int32 index, char* name, size_t size);
			void				_SendEvent(int32 opcode,
									const char* interfaceName);

private:
			BMessenger			fTarget;
			uint32				fEventMask;
			int					fSocket;
			int					fShutdownPipe[2];
			pthread_t			fThread;
			bool				fRunning;
			status_t			fInitStatus;
};


NetworkWatcher::NetworkWatcher(const BMessenger& target, uint32 eventMask)
	:
	fTarget(target),
	fEventMask(eventMask),
	fSocket(-1),
	fThread(0),
	fRunning(false),
	fInitStatus(B_OK)
{
	fShutdownPipe[0] = -1;
	fShutdownPipe[1] = -1;

	fSocket = socket(AF_NETLINK, SOCK_RAW, NETLINK_ROUTE);
	if (fSocket < 0) {
		fInitStatus = errno;
		return;
	}

	sockaddr_nl address;
	memset(&address, 0, sizeof(address));
	address.nl_family = AF_NETLINK;
	address.nl_groups = RTMGRP_LINK | RTMGRP_IPV4_IFADDR
		| RTMGRP_IPV6_IFADDR;

	if (bind(fSocket, (struct sockaddr*)&address, sizeof(address)) < 0) {
		fInitStatus = errno;
		close(fSocket);
		fSocket = -1;
		return;
	}

	if (pipe(fShutdownPipe) < 0) {
		fInitStatus = errno;
		close(fSocket);
		fSocket = -1;
		fShutdownPipe[0] = -1;
		fShutdownPipe[1] = -1;
		return;
	}
}


NetworkWatcher::~NetworkWatcher()
{
	Stop();
}


status_t
NetworkWatcher::Start()
{
	if (fInitStatus != B_OK)
		return fInitStatus;

	if (pthread_create(&fThread, NULL, _ThreadEntry, this) != 0) {
		fThread = 0;
		return B_ERROR;
	}

	fRunning = true;
	return B_OK;
}


void
NetworkWatcher::Stop()
{
	if (fRunning) {
		char stop = 'q';
		ssize_t written = write(fShutdownPipe[1], &stop, 1);
		if (written < 0) {
			// The thread has probably stopped on its own
		}

		pthread_join(fThread, NULL);
		fThread = 0;
		fRunning = false;
	}

	if (fSocket >= 0) {
		close(fSocket);
		fSocket = -1;
	}
	if (fShutdownPipe[0] >= 0) {
		close(fShutdownPipe[0]);
		close(fShutdownPipe[1]);
		fShutdownPipe[0] = -1;
		fShutdownPipe[1] = -1;
	}
}


/*static*/ void*
NetworkWatcher::_ThreadEntry(void* argument)
{
	((NetworkWatcher*)argument)->_Run();
	return NULL;
}


void
NetworkWatcher::_Run()
{
	for (;;) {
		struct pollfd descriptors[2];
		descriptors[0].fd = fSocket;
		descriptors[0].events = POLLIN;
		descriptors[0].revents = 0;
		descriptors[1].fd = fShutdownPipe[0];
		descriptors[1].events = POLLIN;
		descriptors[1].revents = 0;

		int result = poll(descriptors, 2, -1);
		if (result < 0) {
			if (errno == EINTR)
				continue;
			break;
		}

		if ((descriptors[1].revents & POLLIN) != 0)
			break;
		if ((descriptors[0].revents & POLLIN) == 0)
			continue;

		char buffer[8192];
		ssize_t bytes = recv(fSocket, buffer, sizeof(buffer), 0);
		if (bytes < 0) {
			// ENOBUFS means the kernel dropped events; carry on listening
			if (errno == EINTR || errno == ENOBUFS)
				continue;
			break;
		}
		if (bytes == 0)
			continue;

		int remaining = (int)bytes;
		for (struct nlmsghdr* header = (struct nlmsghdr*)buffer;
				NLMSG_OK(header, remaining);
				header = NLMSG_NEXT(header, remaining)) {
			if (header->nlmsg_type == NLMSG_DONE)
				break;
			if (header->nlmsg_type == NLMSG_ERROR)
				continue;

			_HandleMessage(header);
		}
	}
}


void
NetworkWatcher::_HandleMessage(struct nlmsghdr* header)
{
	int32 interfaceIndex = -1;
	size_t headerSize;

	switch (header->nlmsg_type) {
		case RTM_NEWLINK:
		case RTM_DELLINK:
			headerSize = sizeof(struct ifinfomsg);
			break;
		case RTM_NEWADDR:
		case RTM_DELADDR:
			headerSize = sizeof(struct ifaddrmsg);
			break;
		default:
			return;
	}

	if (header->nlmsg_len < NLMSG_LENGTH(headerSize))
		return;

	if (headerSize == sizeof(struct ifinfomsg)) {
		interfaceIndex = ((struct ifinfomsg*)NLMSG_DATA(header))->ifi_index;
	} else
		interfaceIndex = ((struct ifaddrmsg*)NLMSG_DATA(header))->ifa_index;

	char interfaceName[IF_NAMESIZE];
	_GetInterfaceName(header, interfaceIndex, interfaceName,
		sizeof(interfaceName));
	if (interfaceName[0] == '\0')
		return;

	int32 opcode;
	switch (header->nlmsg_type) {
		case RTM_NEWLINK:
			opcode = B_NETWORK_DEVICE_LINK_CHANGED;
			break;
		case RTM_DELLINK:
			opcode = B_NETWORK_INTERFACE_REMOVED;
			break;
		default:
			opcode = B_NETWORK_INTERFACE_CHANGED;
			break;
	}

	_SendEvent(opcode, interfaceName);
}


void
NetworkWatcher::_GetInterfaceName(struct nlmsghdr* header, int32 index,
	char* name, size_t size)
{
	name[0] = '\0';

	if (header->nlmsg_type == RTM_NEWLINK || header->nlmsg_type == RTM_DELLINK) {
		struct ifinfomsg* info = (struct ifinfomsg*)NLMSG_DATA(header);
		int length = header->nlmsg_len - NLMSG_LENGTH(sizeof(*info));
		for (struct rtattr* attribute = IFLA_RTA(info);
				RTA_OK(attribute, length);
				attribute = RTA_NEXT(attribute, length)) {
			if (attribute->rta_type == IFLA_IFNAME) {
				strncpy(name, (char*)RTA_DATA(attribute), size - 1);
				name[size - 1] = '\0';
				return;
			}
		}
	}

	if (index >= 0 && if_indextoname(index, name) == NULL)
		name[0] = '\0';
}


void
NetworkWatcher::_SendEvent(int32 opcode, const char* interfaceName)
{
	if ((fEventMask & (uint32)opcode) == 0)
		return;

	BMessage message(B_NETWORK_MONITOR);
	if (message.AddInt32("opcode", opcode) != B_OK
		|| message.AddString("interface", interfaceName) != B_OK)
		return;

	fTarget.SendMessage(&message);
}


pthread_mutex_t sWatchLock = PTHREAD_MUTEX_INITIALIZER;
std::vector<NetworkWatcher*>* sWatchers = NULL;


NetworkWatcher*
find_watcher(const BMessenger& target)
{
	if (sWatchers == NULL)
		return NULL;

	for (size_t index = 0; index < sWatchers->size(); index++) {
		NetworkWatcher* watcher = (*sWatchers)[index];
		if (watcher->Target() == target)
			return watcher;
	}

	return NULL;
}


}	// namespace


//	#pragma mark -


status_t
start_watching_network(uint32 flags, const BMessenger& target)
{
	if (!target.IsValid())
		return B_BAD_VALUE;

	pthread_mutex_lock(&sWatchLock);

	NetworkWatcher* watcher = find_watcher(target);
	if (watcher != NULL) {
		// Already watching; just change what we report
		watcher->SetEventMask(flags);
		pthread_mutex_unlock(&sWatchLock);
		return B_OK;
	}

	watcher = new NetworkWatcher(target, flags);
	status_t status = watcher->InitCheck();
	if (status == B_OK)
		status = watcher->Start();

	if (status != B_OK) {
		delete watcher;
		pthread_mutex_unlock(&sWatchLock);
		return status;
	}

	if (sWatchers == NULL)
		sWatchers = new std::vector<NetworkWatcher*>();
	sWatchers->push_back(watcher);

	pthread_mutex_unlock(&sWatchLock);
	return B_OK;
}


status_t
start_watching_network(uint32 flags, const BHandler* handler,
	const BLooper* looper)
{
	const BMessenger target(handler, looper);
	return start_watching_network(flags, target);
}


status_t
stop_watching_network(const BMessenger& target)
{
	pthread_mutex_lock(&sWatchLock);

	NetworkWatcher* watcher = find_watcher(target);
	if (watcher == NULL) {
		pthread_mutex_unlock(&sWatchLock);
		return B_BAD_VALUE;
	}

	for (size_t index = 0; index < sWatchers->size(); index++) {
		if ((*sWatchers)[index] == watcher) {
			sWatchers->erase(sWatchers->begin() + index);
			break;
		}
	}

	pthread_mutex_unlock(&sWatchLock);

	delete watcher;
	return B_OK;
}


status_t
stop_watching_network(const BHandler* handler, const BLooper* looper)
{
	const BMessenger target(handler, looper);
	return stop_watching_network(target);
}

#else	// __HAIKU__ / __linux__

status_t
start_watching_network(uint32 flags, const BMessenger& target)
{
	return B_NOT_SUPPORTED;
}


status_t
start_watching_network(uint32 flags, const BHandler* handler,
	const BLooper* looper)
{
	return B_NOT_SUPPORTED;
}


status_t
stop_watching_network(const BMessenger& target)
{
	return B_NOT_SUPPORTED;
}


status_t
stop_watching_network(const BHandler* handler, const BLooper* looper)
{
	return B_NOT_SUPPORTED;
}

#endif
