/*
 * Copyright 2010, Axel Dörfler, axeld@pinc-software.de.
 * Distributed under the terms of the MIT License.
 */


#include <NetworkRoster.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <new>
#include <set>
#include <string>

#ifdef _WIN32
#include <winsock2.h>
#include <iphlpapi.h>
#else
#include <ifaddrs.h>
#include <net/if.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#if defined(__linux__)
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <poll.h>
#include <pthread.h>
#include <vector>
#endif

#include <NetworkDevice.h>
#include <NetworkInterface.h>

#include <AutoDeleter.h>
#include <Autolock.h>
#include <Directory.h>
#include <File.h>
#include <FindDirectory.h>
#include <Locker.h>
#include <Messenger.h>
#include <ObjectList.h>
#include <Path.h>
#include <String.h>


// TODO: using AF_INET for the socket isn't really a smart idea, as one
// could completely remove IPv4 support from the stack easily.
// Since in the stack, device_interfaces are pretty much interfaces now, we
// could get rid of them more or less, and make AF_LINK provide the same
// information as AF_INET for the interface functions mostly.


namespace {

// Cosmoe has no net_server: the persistent network list is stored in a
// per-user settings file that this class reads and writes directly.
// NetworkSettings.cpp should use the same file when it is ported.
static const char* kSettingsDirectoryName = "network";
static const char* kPersistentNetworksFileName = "wireless_networks";

const size_t kMaxPersistentNetworksFileSize = 1024 * 1024;
const size_t kMaxStoredAddressSize = sizeof(sockaddr_storage);

static BLocker sSettingsLock("network roster settings");


//	#pragma mark - persistent network storage


static status_t
persistent_networks_path(BPath& path)
{
	if (find_directory(B_USER_SETTINGS_DIRECTORY, &path, true) != B_OK)
		return B_ERROR;

	path.Append(kSettingsDirectoryName);
	return B_OK;
}


/*! Percent-encodes the network name so that no tab or newline can break the
	line format of the settings file.
*/
static void
encode_network_name(const char* name, BString& encoded)
{
	encoded.Truncate(0);

	size_t length = 0;
	while (length < 32 && name[length] != '\0')
		length++;

	for (size_t index = 0; index < length; index++) {
		uint8 c = (uint8)name[index];
		if (c <= ' ' || c >= 0x7f || c == '%') {
			char buffer[4];
			snprintf(buffer, sizeof(buffer), "%%%02x", c);
			encoded.Append(buffer, 3);
		} else
			encoded.Append((char)c, 1);
	}
}


static void
decode_network_name(const char* encoded, char* name, size_t size)
{
	size_t written = 0;
	for (size_t index = 0; encoded[index] != '\0' && written + 1 < size;
			index++) {
		uint8 c = (uint8)encoded[index];
		if (c == '%' && encoded[index + 1] != '\0'
			&& encoded[index + 2] != '\0') {
			char hex[3] = { encoded[index + 1], encoded[index + 2], '\0' };
			unsigned int value;
			if (sscanf(hex, "%2x", &value) == 1) {
				c = (uint8)value;
				index += 2;
			}
		}
		name[written++] = (char)c;
	}
	name[written] = '\0';
}


// BNetworkAddress has no text form for link-level addresses, so the flattened
// address is stored as hex digits.
static void
encode_network_address(const BNetworkAddress& address, BString& encoded)
{
	encoded.Truncate(0);

	if (address.IsEmpty())
		return;

	ssize_t size = address.FlattenedSize();
	if (size < 2 || (size_t)size > kMaxStoredAddressSize)
		return;

	uint8 buffer[kMaxStoredAddressSize];
	if (address.Flatten(buffer, size) != B_OK)
		return;

	for (ssize_t index = 0; index < size; index++) {
		char hex[4];
		snprintf(hex, sizeof(hex), "%02x", buffer[index]);
		encoded.Append(hex, 2);
	}
}


static void
decode_network_address(const char* encoded, BNetworkAddress& address)
{
	address.Unset();

	size_t length = strlen(encoded);
	if (length < 4 || (length % 2) != 0
		|| length > kMaxStoredAddressSize * 2) {
		return;
	}

	uint8 buffer[kMaxStoredAddressSize];
	for (size_t index = 0; index < length / 2; index++) {
		char hex[3] = { encoded[index * 2], encoded[index * 2 + 1], '\0' };
		unsigned int value;
		if (sscanf(hex, "%2x", &value) != 1)
			return;
		buffer[index] = (uint8)value;
	}

	address.Unflatten(address.TypeCode(), buffer, length / 2);
}


static char*
next_field(char** line)
{
	char* field = *line;
	if (field == NULL)
		return NULL;

	char* tab = strchr(field, '\t');
	if (tab != NULL) {
		*tab = '\0';
		*line = tab + 1;
	} else
		*line = NULL;

	return field;
}


static uint32
parse_uint32(const char* value)
{
	return value != NULL ? (uint32)strtoul(value, NULL, 10) : 0;
}


static void
parse_network_line(char* line, BObjectList<wireless_network, true>& networks)
{
	if (line[0] == '\0' || line[0] == '#')
		return;

	char* remaining = line;
	const char* name = next_field(&remaining);
	const char* address = next_field(&remaining);
	const char* flags = next_field(&remaining);
	const char* authenticationMode = next_field(&remaining);
	const char* cipher = next_field(&remaining);
	const char* groupCipher = next_field(&remaining);
	const char* keyMode = next_field(&remaining);

	if (name == NULL || keyMode == NULL)
		return;

	wireless_network* network = new(std::nothrow) wireless_network;
	if (network == NULL)
		return;

	network->name[0] = '\0';
	network->noise_level = 0;
	network->signal_strength = 0;
	network->flags = parse_uint32(flags);
	network->authentication_mode = parse_uint32(authenticationMode);
	network->cipher = parse_uint32(cipher);
	network->group_cipher = parse_uint32(groupCipher);
	network->key_mode = parse_uint32(keyMode);

	decode_network_name(name, network->name, sizeof(network->name));
	if (address != NULL && address[0] != '\0')
		decode_network_address(address, network->address);

	if (!networks.AddItem(network))
		delete network;
}


static status_t
load_persistent_networks(BObjectList<wireless_network, true>& networks)
{
	BPath path;
	status_t status = persistent_networks_path(path);
	if (status != B_OK)
		return status;

	path.Append(kPersistentNetworksFileName);

	BFile file(path.Path(), B_READ_ONLY);
	status = file.InitCheck();
	if (status == B_ENTRY_NOT_FOUND || status == B_NAME_NOT_FOUND
		|| status == B_NOT_A_DIRECTORY) {
		// No settings stored yet
		return B_OK;
	}
	if (status != B_OK)
		return status;

	off_t size;
	status = file.GetSize(&size);
	if (status != B_OK)
		return status;
	if (size < 0 || (uint64)size > kMaxPersistentNetworksFileSize)
		return B_BAD_DATA;
	if (size == 0)
		return B_OK;

	char* buffer = (char*)malloc(size + 1);
	if (buffer == NULL)
		return B_NO_MEMORY;
	MemoryDeleter deleter(buffer);

	ssize_t bytesRead = file.Read(buffer, size);
	if (bytesRead < 0)
		return bytesRead;
	buffer[bytesRead] = '\0';

	char* line = buffer;
	while (line != NULL && line[0] != '\0') {
		char* next = NULL;
		char* end = strchr(line, '\n');
		if (end != NULL) {
			*end = '\0';
			next = end + 1;
		}

		size_t lineLength = strlen(line);
		if (lineLength > 0 && line[lineLength - 1] == '\r')
			line[lineLength - 1] = '\0';

		parse_network_line(line, networks);
		line = next;
	}

	return B_OK;
}


static status_t
save_persistent_networks(const BObjectList<wireless_network, true>& networks)
{
	BPath path;
	status_t status = persistent_networks_path(path);
	if (status != B_OK)
		return status;

	status = create_directory(path.Path(), 0755);
	if (status != B_OK && status != B_FILE_EXISTS)
		return status;

	path.Append(kPersistentNetworksFileName);

	BString data;
	data << "# Persistent wireless networks, written by BNetworkRoster.\n"
		<< "# name<TAB>address<TAB>flags<TAB>authentication_mode<TAB>cipher"
			"<TAB>group_cipher<TAB>key_mode\n";

	for (int32 index = 0; index < networks.CountItems(); index++) {
		const wireless_network* network = networks.ItemAt(index);
		if (network == NULL)
			continue;

		BString encodedName;
		BString encodedAddress;
		encode_network_name(network->name, encodedName);
		encode_network_address(network->address, encodedAddress);

		data << encodedName << '\t' << encodedAddress << '\t'
			<< (int32)network->flags << '\t'
			<< (int32)network->authentication_mode << '\t'
			<< (int32)network->cipher << '\t'
			<< (int32)network->group_cipher << '\t'
			<< (int32)network->key_mode << '\n';
	}

	BFile file(path.Path(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
	status = file.InitCheck();
	if (status != B_OK)
		return status;

	ssize_t written = file.Write(data.String(), data.Length());
	if (written < 0)
		return written;
	if (written != (ssize_t)data.Length())
		return B_ERROR;

	return B_OK;
}


static int32
find_network_index(const BObjectList<wireless_network, true>& networks,
	const char* name)
{
	for (int32 index = 0; index < networks.CountItems(); index++) {
		const wireless_network* network = networks.ItemAt(index);
		if (network != NULL && strncmp(network->name, name,
				sizeof(network->name)) == 0) {
			return index;
		}
	}

	return -1;
}


static void
copy_network(wireless_network& target, const wireless_network& source)
{
	strlcpy(target.name, source.name, sizeof(target.name));
	target.address = source.address;
	target.noise_level = source.noise_level;
	target.signal_strength = source.signal_strength;
	target.flags = source.flags;
	target.authentication_mode = source.authentication_mode;
	target.cipher = source.cipher;
	target.group_cipher = source.group_cipher;
	target.key_mode = source.key_mode;
}


//	#pragma mark - interface watching (Linux)


#if defined(__linux__)


/*! Listens to the kernel's route netlink socket and forwards interface events
	to a messenger. Cosmoe has no net_server, so the watch runs in-process.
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

			bool				_IsKnownInterface(int32 index);
			void				_RememberInterface(int32 index);
			void				_ForgetInterface(int32 index);

private:
			BMessenger			fTarget;
			uint32				fEventMask;
			int					fSocket;
			int					fShutdownPipe[2];
			pthread_t			fThread;
			bool				fRunning;
			status_t			fInitStatus;
			std::vector<int32>	fKnownInterfaces;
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
	address.nl_groups = RTMGRP_LINK | RTMGRP_IPV4_IFADDR | RTMGRP_IPV6_IFADDR;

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

	// Remember the interfaces that already exist, so that only interfaces
	// that appear later are reported as added.
	struct if_nameindex* interfaces = if_nameindex();
	if (interfaces != NULL) {
		for (size_t index = 0; interfaces[index].if_index != 0
				&& interfaces[index].if_name != NULL; index++) {
			fKnownInterfaces.push_back((int32)interfaces[index].if_index);
		}
		if_freenameindex(interfaces);
	}

	int error = pthread_create(&fThread, NULL, _ThreadEntry, this);
	if (error != 0) {
		fInitStatus = error;
		return fInitStatus;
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
		fRunning = false;
	}

	if (fSocket >= 0) {
		close(fSocket);
		fSocket = -1;
	}
	if (fShutdownPipe[0] >= 0) {
		close(fShutdownPipe[0]);
		fShutdownPipe[0] = -1;
	}
	if (fShutdownPipe[1] >= 0) {
		close(fShutdownPipe[1]);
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
			if (_IsKnownInterface(interfaceIndex))
				opcode = B_NETWORK_DEVICE_LINK_CHANGED;
			else {
				_RememberInterface(interfaceIndex);
				opcode = B_NETWORK_INTERFACE_ADDED;
			}
			break;

		case RTM_DELLINK:
			_ForgetInterface(interfaceIndex);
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
		int length = header->nlmsg_len
			- NLMSG_LENGTH(sizeof(struct ifinfomsg));
		struct rtattr* attribute = IFLA_RTA(info);
		for (; RTA_OK(attribute, length);
				attribute = RTA_NEXT(attribute, length)) {
			if (attribute->rta_type == IFLA_IFNAME) {
				strlcpy(name, (const char*)RTA_DATA(attribute), size);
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
		|| message.AddString("interface", interfaceName) != B_OK) {
		return;
	}

	fTarget.SendMessage(&message);
}


bool
NetworkWatcher::_IsKnownInterface(int32 index)
{
	for (size_t i = 0; i < fKnownInterfaces.size(); i++) {
		if (fKnownInterfaces[i] == index)
			return true;
	}

	return false;
}


void
NetworkWatcher::_RememberInterface(int32 index)
{
	if (!_IsKnownInterface(index))
		fKnownInterfaces.push_back(index);
}


void
NetworkWatcher::_ForgetInterface(int32 index)
{
	for (std::vector<int32>::iterator iterator = fKnownInterfaces.begin();
			iterator != fKnownInterfaces.end(); iterator++) {
		if (*iterator == index) {
			fKnownInterfaces.erase(iterator);
			return;
		}
	}
}


static BLocker sWatcherLock("network roster watchers");
static BObjectList<NetworkWatcher, true> sWatchers;


static NetworkWatcher*
find_watcher(const BMessenger& target)
{
	for (int32 index = 0; index < sWatchers.CountItems(); index++) {
		NetworkWatcher* watcher = sWatchers.ItemAt(index);
		if (watcher != NULL && watcher->Target() == target)
			return watcher;
	}

	return NULL;
}


static status_t
start_watching(const BMessenger& target, uint32 eventMask)
{
	BAutolock locker(sWatcherLock);
	if (!locker.IsLocked())
		return B_ERROR;

	NetworkWatcher* watcher = find_watcher(target);
	if (watcher != NULL) {
		// Watching the same target again updates the event mask
		watcher->SetEventMask(eventMask);
		return B_OK;
	}

	watcher = new(std::nothrow) NetworkWatcher(target, eventMask);
	if (watcher == NULL)
		return B_NO_MEMORY;

	status_t status = watcher->InitCheck();
	if (status == B_OK)
		status = watcher->Start();
	if (status != B_OK) {
		delete watcher;
		return status;
	}

	if (!sWatchers.AddItem(watcher)) {
		delete watcher;
		return B_NO_MEMORY;
	}

	return B_OK;
}


static status_t
stop_watching(const BMessenger& target)
{
	NetworkWatcher* watcher = NULL;
	{
		BAutolock locker(sWatcherLock);
		if (!locker.IsLocked())
			return B_ERROR;

		watcher = find_watcher(target);
		if (watcher == NULL)
			return B_BAD_VALUE;

		// The watch is stopped outside of the lock
		sWatchers.RemoveItem(watcher, false);
	}

	delete watcher;
	return B_OK;
}


#endif	// __linux__


}	// namespace


//	#pragma mark - BNetworkRoster


BNetworkRoster BNetworkRoster::sDefault;


/*static*/ BNetworkRoster&
BNetworkRoster::Default()
{
	return sDefault;
}


size_t
BNetworkRoster::CountInterfaces() const
{
#ifdef _WIN32
	ULONG bufferSize = 16 * 1024;
	IP_ADAPTER_ADDRESSES* addresses
		= (IP_ADAPTER_ADDRESSES*)malloc(bufferSize);
	if (addresses == NULL)
		return 0;

	ULONG result = GetAdaptersAddresses(AF_UNSPEC, 0, NULL, addresses,
		&bufferSize);
	if (result == ERROR_BUFFER_OVERFLOW) {
		free(addresses);
		addresses = (IP_ADAPTER_ADDRESSES*)malloc(bufferSize);
		if (addresses == NULL)
			return 0;
		result = GetAdaptersAddresses(AF_UNSPEC, 0, NULL, addresses,
			&bufferSize);
	}

	if (result != NO_ERROR) {
		free(addresses);
		return 0;
	}

	size_t count = 0;
	for (IP_ADAPTER_ADDRESSES* current = addresses; current != NULL;
			current = current->Next) {
		if (current->AdapterName != NULL && current->AdapterName[0] != '\0')
			count++;
	}

	free(addresses);
	return count;
#else
	ifaddrs* list = NULL;
	if (getifaddrs(&list) != 0)
		return 0;

	std::set<std::string> names;
	for (ifaddrs* current = list; current != NULL; current = current->ifa_next) {
		if (current->ifa_name != NULL && current->ifa_name[0] != '\0')
			names.insert(current->ifa_name);
	}

	freeifaddrs(list);
	return names.size();
#endif
}


status_t
BNetworkRoster::GetNextInterface(uint32* cookie,
	BNetworkInterface& interface) const
{
	if (cookie == NULL)
		return B_BAD_VALUE;

#ifdef _WIN32
	ULONG bufferSize = 16 * 1024;
	IP_ADAPTER_ADDRESSES* addresses
		= (IP_ADAPTER_ADDRESSES*)malloc(bufferSize);
	if (addresses == NULL)
		return B_NO_MEMORY;

	ULONG result = GetAdaptersAddresses(AF_UNSPEC, 0, NULL, addresses,
		&bufferSize);
	if (result == ERROR_BUFFER_OVERFLOW) {
		free(addresses);
		addresses = (IP_ADAPTER_ADDRESSES*)malloc(bufferSize);
		if (addresses == NULL)
			return B_NO_MEMORY;
		result = GetAdaptersAddresses(AF_UNSPEC, 0, NULL, addresses,
			&bufferSize);
	}

	if (result != NO_ERROR) {
		free(addresses);
		return B_ERROR;
	}

	for (uint32 index = 0, seen = 0; ; index++) {
		IP_ADAPTER_ADDRESSES* current = addresses;
		for (uint32 i = 0; i < index && current != NULL; i++)
			current = current->Next;

		if (current == NULL)
			break;
		if (current->AdapterName == NULL || current->AdapterName[0] == '\0')
			continue;

		if (seen == *cookie) {
			interface.SetTo(current->AdapterName);
			(*cookie)++;
			free(addresses);
			return B_OK;
		}
		seen++;
	}

	free(addresses);
	return B_BAD_VALUE;
#else
	ifaddrs* list = NULL;
	if (getifaddrs(&list) != 0)
		return errno;

	std::set<std::string> names;
	for (ifaddrs* current = list; current != NULL; current = current->ifa_next) {
		if (current->ifa_name != NULL && current->ifa_name[0] != '\0')
			names.insert(current->ifa_name);
	}

	uint32 index = 0;
	for (std::set<std::string>::const_iterator it = names.begin();
			it != names.end(); ++it, ++index) {
		if (index == *cookie) {
			interface.SetTo(it->c_str());
			(*cookie)++;
			freeifaddrs(list);
			return B_OK;
		}
	}

	freeifaddrs(list);
	return B_BAD_VALUE;
#endif
}


status_t
BNetworkRoster::AddInterface(const char* name)
{
	if (name == NULL || name[0] == '\0')
		return B_BAD_VALUE;

	// The host kernel owns the interface list, so Cosmoe cannot create an
	// interface in-process. Adding one that already exists is a no-op.
#ifdef _WIN32
	return B_NOT_SUPPORTED;
#else
	return if_nametoindex(name) != 0 ? B_OK : B_NOT_SUPPORTED;
#endif
}


status_t
BNetworkRoster::AddInterface(const BNetworkInterface& interface)
{
	return AddInterface(interface.Name());
}


status_t
BNetworkRoster::RemoveInterface(const char* name)
{
	if (name == NULL || name[0] == '\0')
		return B_BAD_VALUE;

	// Deleting an interface would remove a real device owned by the host
	// kernel. Use BNetworkInterface::RemoveAddress() to unconfigure it.
	return B_NOT_SUPPORTED;
}


status_t
BNetworkRoster::RemoveInterface(const BNetworkInterface& interface)
{
	return RemoveInterface(interface.Name());
}


int32
BNetworkRoster::CountPersistentNetworks() const
{
	BAutolock locker(sSettingsLock);
	if (!locker.IsLocked())
		return 0;

	BObjectList<wireless_network, true> networks;
	if (load_persistent_networks(networks) != B_OK)
		return 0;

	return networks.CountItems();
}


status_t
BNetworkRoster::GetNextPersistentNetwork(uint32* cookie,
	wireless_network& network) const
{
	if (cookie == NULL)
		return B_BAD_VALUE;

	BAutolock locker(sSettingsLock);
	if (!locker.IsLocked())
		return B_ERROR;

	BObjectList<wireless_network, true> networks;
	status_t status = load_persistent_networks(networks);
	if (status != B_OK)
		return status;

	wireless_network* found = networks.ItemAt(*cookie);
	if (found == NULL)
		return B_BAD_VALUE;

	copy_network(network, *found);
	(*cookie)++;
	return B_OK;
}


status_t
BNetworkRoster::AddPersistentNetwork(const wireless_network& network)
{
	if (network.name[0] == '\0')
		return B_BAD_VALUE;

	BAutolock locker(sSettingsLock);
	if (!locker.IsLocked())
		return B_ERROR;

	BObjectList<wireless_network, true> networks;
	status_t status = load_persistent_networks(networks);
	if (status != B_OK)
		return status;

	int32 index = find_network_index(networks, network.name);
	if (index >= 0)
		delete networks.RemoveItemAt(index);

	wireless_network* copy = new(std::nothrow) wireless_network;
	if (copy == NULL)
		return B_NO_MEMORY;

	copy_network(*copy, network);
	if (!networks.AddItem(copy)) {
		delete copy;
		return B_NO_MEMORY;
	}

	return save_persistent_networks(networks);
}


status_t
BNetworkRoster::RemovePersistentNetwork(const char* name)
{
	if (name == NULL || name[0] == '\0')
		return B_BAD_VALUE;

	BAutolock locker(sSettingsLock);
	if (!locker.IsLocked())
		return B_ERROR;

	BObjectList<wireless_network, true> networks;
	status_t status = load_persistent_networks(networks);
	if (status != B_OK)
		return status;

	int32 index = find_network_index(networks, name);
	if (index < 0)
		return B_ENTRY_NOT_FOUND;

	delete networks.RemoveItemAt(index);
	return save_persistent_networks(networks);
}


status_t
BNetworkRoster::StartWatching(const BMessenger& target, uint32 eventMask)
{
	if (!target.IsValid())
		return B_BAD_VALUE;

#if defined(__linux__)
	return start_watching(target, eventMask);
#else
	return B_NOT_SUPPORTED;
#endif
}


void
BNetworkRoster::StopWatching(const BMessenger& target)
{
#if defined(__linux__)
	stop_watching(target);
#endif
}


//	#pragma mark - private


BNetworkRoster::BNetworkRoster()
{
}


BNetworkRoster::~BNetworkRoster()
{
}
