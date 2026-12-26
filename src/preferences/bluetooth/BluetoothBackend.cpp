/*
 * Platform Bluetooth backend for the Cosmoe Bluetooth preflet.
 *
 * Linux: talks to BlueZ over the system D-Bus.
 * FreeBSD: lists adapters with ngctl/hccontrol and reads known devices
 * from /etc/bluetooth/hcsecd.conf and /etc/bluetooth/hosts.
 */


#include "BluetoothBackend.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <mutex>

#include "defs.h"
#include "PairingAgent.h"

#ifdef __linux__
#	include <gio/gio.h>
#endif


BluetoothBackend* gBluetoothBackend = NULL;


BluetoothBackend::~BluetoothBackend()
{
}


#ifdef __linux__

static bool
GetStringProperty(GVariant* properties, const char* name, BString& value)
{
	GVariant* item = g_variant_lookup_value(properties, name,
		G_VARIANT_TYPE_STRING);
	if (item == NULL)
		return false;

	value = g_variant_get_string(item, NULL);
	g_variant_unref(item);
	return true;
}


static bool
GetBoolProperty(GVariant* properties, const char* name, bool& value)
{
	GVariant* item = g_variant_lookup_value(properties, name,
		G_VARIANT_TYPE_BOOLEAN);
	if (item == NULL)
		return false;

	value = g_variant_get_boolean(item);
	g_variant_unref(item);
	return true;
}


static bool
GetUInt32Property(GVariant* properties, const char* name, uint32& value)
{
	GVariant* item = g_variant_lookup_value(properties, name,
		G_VARIANT_TYPE_UINT32);
	if (item == NULL)
		return false;

	value = g_variant_get_uint32(item);
	g_variant_unref(item);
	return true;
}


static bool
GetInt16Property(GVariant* properties, const char* name, int16& value)
{
	GVariant* item = g_variant_lookup_value(properties, name,
		G_VARIANT_TYPE_INT16);
	if (item == NULL)
		return false;

	value = g_variant_get_int16(item);
	g_variant_unref(item);
	return true;
}


static bool
GetPathProperty(GVariant* properties, const char* name, BString& value)
{
	GVariant* item = g_variant_lookup_value(properties, name,
		G_VARIANT_TYPE_OBJECT_PATH);
	if (item == NULL)
		return false;

	value = g_variant_get_string(item, NULL);
	g_variant_unref(item);
	return true;
}


class BluezBackend : public BluetoothBackend {
public:
								BluezBackend();
	virtual						~BluezBackend();

	virtual	bool				IsAvailable() const { return fAvailable; }
	virtual	const char*			StatusMessage() const
									{ return fStatus.String(); }
	virtual	BString				LastError() const;

	virtual	status_t			ListAdapters(
									std::vector<BluetoothAdapterInfo>& adapters);
	virtual	status_t			ListDevices(
									std::vector<BluetoothDeviceInfo>& devices);

	virtual	status_t			SetAdapterAlias(
									const BluetoothAdapterInfo& adapter,
									const char* alias);
	virtual	status_t			SetAdapterPowered(
									const BluetoothAdapterInfo& adapter,
									bool powered);
	virtual	status_t			SetAdapterDiscoverable(
									const BluetoothAdapterInfo& adapter,
									bool discoverable);
	virtual	status_t			SetAdapterDeviceClass(
									const BluetoothAdapterInfo& adapter,
									uint32 deviceClass);

	virtual	status_t			StartDiscovery(
									const BluetoothAdapterInfo& adapter);
	virtual	status_t			StopDiscovery(
									const BluetoothAdapterInfo& adapter);

	virtual	status_t			RemoveDevice(
									const BluetoothDeviceInfo& device);
	virtual	status_t			DisconnectDevice(
									const BluetoothDeviceInfo& device);
	virtual	status_t			PairDevice(
									const BluetoothDeviceInfo& device);

virtual	void				SetPairingPrompt(const BMessenger& target);
virtual	void				AnswerPairingRequest(int32 requestId,
									bool accepted,
									const char* value);

private:
			GVariant*			_GetManagedObjects();
			void				_SetError(GError* error,
									const char* fallback);
			void				_SetLastError(const char* message);
			status_t			_SetProperty(const char* path,
									const char* interface,
									const char* property, GVariant* value);
			status_t			_CallMethod(const char* path,
									const char* interface,
									const char* method,
									GVariant* parameters = NULL,
									int timeout = 5000);

	GDBusConnection*			fConnection;
	PairingAgent*			fAgent;
	bool						fAvailable;
	BString						fStatus;
	mutable std::mutex			fErrorMutex;
	BString						fLastError;
};


BluezBackend::BluezBackend()
	:
	fConnection(NULL),
	fAgent(NULL),
	fAvailable(false)
{
	GError* error = NULL;
	fConnection = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, &error);
	if (fConnection == NULL) {
		fStatus = "Cannot connect to the system bus";
		_SetError(error, NULL);
		return;
	}

	GVariant* reply = g_dbus_connection_call_sync(fConnection,
		"org.freedesktop.DBus", "/org/freedesktop/DBus",
		"org.freedesktop.DBus", "NameHasOwner",
		g_variant_new("(s)", "org.bluez"), G_VARIANT_TYPE("(b)"),
		G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &error);

	bool hasOwner = false;
	if (reply != NULL) {
		gboolean owned = FALSE;
		g_variant_get(reply, "(b)", &owned);
		hasOwner = owned;
		g_variant_unref(reply);
	} else
		_SetError(error, "Cannot contact the system bus");

	if (hasOwner) {
		fAvailable = true;
		fStatus = "BlueZ is available";

		fAgent = new PairingAgent();
		BString agentError;
		fAgent->Start(agentError);
	} else {
		fAvailable = false;
		fStatus = "The BlueZ Bluetooth service is not running";
	}
}


BluezBackend::~BluezBackend()
{
	delete fAgent;
	fAgent = NULL;
	if (fConnection != NULL)
		g_object_unref(fConnection);
}


BString
BluezBackend::LastError() const
{
	std::lock_guard<std::mutex> lock(fErrorMutex);
	return fLastError;
}


void
BluezBackend::_SetError(GError* error, const char* fallback)
{
	std::lock_guard<std::mutex> lock(fErrorMutex);
	if (error != NULL) {
		fLastError = error->message;
		g_error_free(error);
	} else if (fallback != NULL)
		fLastError = fallback;
}


void
BluezBackend::_SetLastError(const char* message)
{
	std::lock_guard<std::mutex> lock(fErrorMutex);
	fLastError = message;
}


GVariant*
BluezBackend::_GetManagedObjects()
{
	if (!fAvailable)
		return NULL;

	GError* error = NULL;
	GVariant* reply = g_dbus_connection_call_sync(fConnection,
		"org.bluez", "/", "org.freedesktop.DBus.ObjectManager",
		"GetManagedObjects", NULL, G_VARIANT_TYPE("(a{oa{sa{sv}}})"),
		G_DBUS_CALL_FLAGS_NONE, 5000, NULL, &error);
	if (reply == NULL) {
		_SetError(error, "Cannot get Bluetooth objects from BlueZ");
		return NULL;
	}

	GVariant* objects = g_variant_get_child_value(reply, 0);
	g_variant_unref(reply);
	return objects;
}


status_t
BluezBackend::ListAdapters(std::vector<BluetoothAdapterInfo>& adapters)
{
	adapters.clear();
	GVariant* objects = _GetManagedObjects();
	if (objects == NULL)
		return B_ERROR;

	GVariantIter objectIterator;
	g_variant_iter_init(&objectIterator, objects);

	const gchar* objectPath;
	GVariant* interfaces;
	while (g_variant_iter_next(&objectIterator, "{&o@a{sa{sv}}}",
			&objectPath, &interfaces)) {
		GVariantIter interfaceIterator;
		g_variant_iter_init(&interfaceIterator, interfaces);

		const gchar* interfaceName;
		GVariant* properties;
		while (g_variant_iter_next(&interfaceIterator, "{&s@a{sv}}",
				&interfaceName, &properties)) {
			if (strcmp(interfaceName, "org.bluez.Adapter1") == 0) {
				BluetoothAdapterInfo adapter;
				adapter.path = objectPath;
				GetStringProperty(properties, "Address", adapter.address);
				GetStringProperty(properties, "Name", adapter.name);
				GetStringProperty(properties, "Alias", adapter.alias);
				GetUInt32Property(properties, "Class", adapter.deviceClass);
				GetBoolProperty(properties, "Powered", adapter.powered);
				GetBoolProperty(properties, "Discoverable",
					adapter.discoverable);
				GetBoolProperty(properties, "Discovering",
					adapter.discovering);
				adapters.push_back(adapter);
			}
			g_variant_unref(properties);
		}
		g_variant_unref(interfaces);
	}

	g_variant_unref(objects);
	return B_OK;
}


status_t
BluezBackend::ListDevices(std::vector<BluetoothDeviceInfo>& devices)
{
	devices.clear();
	GVariant* objects = _GetManagedObjects();
	if (objects == NULL)
		return B_ERROR;

	GVariantIter objectIterator;
	g_variant_iter_init(&objectIterator, objects);

	const gchar* objectPath;
	GVariant* interfaces;
	while (g_variant_iter_next(&objectIterator, "{&o@a{sa{sv}}}",
			&objectPath, &interfaces)) {
		GVariantIter interfaceIterator;
		g_variant_iter_init(&interfaceIterator, interfaces);

		const gchar* interfaceName;
		GVariant* properties;
		while (g_variant_iter_next(&interfaceIterator, "{&s@a{sv}}",
				&interfaceName, &properties)) {
			if (strcmp(interfaceName, "org.bluez.Device1") == 0) {
				BluetoothDeviceInfo device;
				device.path = objectPath;
				GetStringProperty(properties, "Address", device.address);
				GetStringProperty(properties, "Alias", device.name);
				if (device.name.Length() == 0)
					GetStringProperty(properties, "Name", device.name);
				GetUInt32Property(properties, "Class", device.deviceClass);
				GetBoolProperty(properties, "Paired", device.paired);
				GetBoolProperty(properties, "Connected", device.connected);
				GetBoolProperty(properties, "Trusted", device.trusted);
				GetPathProperty(properties, "Adapter", device.adapterPath);
				device.hasRSSI = GetInt16Property(properties, "RSSI",
					device.rssi);
				devices.push_back(device);
			}
			g_variant_unref(properties);
		}
		g_variant_unref(interfaces);
	}

	g_variant_unref(objects);
	return B_OK;
}


status_t
BluezBackend::_SetProperty(const char* path, const char* interface,
	const char* property, GVariant* value)
{
	if (!fAvailable)
		return B_ERROR;

	GError* error = NULL;
	GVariant* reply = g_dbus_connection_call_sync(fConnection,
		"org.bluez", path, "org.freedesktop.DBus.Properties", "Set",
		g_variant_new("(ssv)", interface, property, value), NULL,
		G_DBUS_CALL_FLAGS_NONE, 5000, NULL, &error);
	if (reply == NULL) {
		_SetError(error, "Cannot set Bluetooth property");
		return B_ERROR;
	}

	g_variant_unref(reply);
	return B_OK;
}


status_t
BluezBackend::_CallMethod(const char* path, const char* interface,
	const char* method, GVariant* parameters, int timeout)
{
	if (!fAvailable)
		return B_ERROR;

	GError* error = NULL;
	GVariant* reply = g_dbus_connection_call_sync(fConnection,
		"org.bluez", path, interface, method, parameters, NULL,
		G_DBUS_CALL_FLAGS_NONE, timeout, NULL, &error);
	if (reply == NULL) {
		_SetError(error, "Bluetooth method call failed");
		return B_ERROR;
	}

	g_variant_unref(reply);
	return B_OK;
}


status_t
BluezBackend::SetAdapterAlias(const BluetoothAdapterInfo& adapter,
	const char* alias)
{
	return _SetProperty(adapter.path.String(), "org.bluez.Adapter1",
		"Alias", g_variant_new_string(alias));
}


status_t
BluezBackend::SetAdapterPowered(const BluetoothAdapterInfo& adapter,
	bool powered)
{
	return _SetProperty(adapter.path.String(), "org.bluez.Adapter1",
		"Powered", g_variant_new_boolean(powered));
}


status_t
BluezBackend::SetAdapterDiscoverable(const BluetoothAdapterInfo& adapter,
	bool discoverable)
{
	return _SetProperty(adapter.path.String(), "org.bluez.Adapter1",
		"Discoverable", g_variant_new_boolean(discoverable));
}


status_t
BluezBackend::SetAdapterDeviceClass(const BluetoothAdapterInfo& adapter,
	uint32 deviceClass)
{
	_SetLastError("BlueZ does not allow changing the device class");
	return B_UNSUPPORTED;
}


status_t
BluezBackend::StartDiscovery(const BluetoothAdapterInfo& adapter)
{
	return _CallMethod(adapter.path.String(), "org.bluez.Adapter1",
		"StartDiscovery", NULL, 10000);
}


status_t
BluezBackend::StopDiscovery(const BluetoothAdapterInfo& adapter)
{
	return _CallMethod(adapter.path.String(), "org.bluez.Adapter1",
		"StopDiscovery", NULL, 10000);
}


status_t
BluezBackend::RemoveDevice(const BluetoothDeviceInfo& device)
{
	if (device.adapterPath.Length() == 0) {
		_SetLastError("Device has no adapter");
		return B_ERROR;
	}

	return _CallMethod(device.adapterPath.String(), "org.bluez.Adapter1",
		"RemoveDevice", g_variant_new("(o)", device.path.String()), 10000);
}


status_t
BluezBackend::DisconnectDevice(const BluetoothDeviceInfo& device)
{
	return _CallMethod(device.path.String(), "org.bluez.Device1",
		"Disconnect", NULL, 10000);
}


status_t
BluezBackend::PairDevice(const BluetoothDeviceInfo& device)
{
	if (!fAvailable || fAgent == NULL) {
		_SetLastError("The BlueZ Bluetooth service is not running");
		return B_ERROR;
	}

	BString agentError;
	if (fAgent->Start(agentError) != B_OK) {
		BString message("Cannot start the Bluetooth pairing agent");
		if (agentError.Length() > 0)
			message << ": " << agentError;
		_SetLastError(message.String());
		return B_ERROR;
	}

	return _CallMethod(device.path.String(), "org.bluez.Device1",
		"Pair", NULL, 90000);
}


void
BluezBackend::SetPairingPrompt(const BMessenger& target)
{
	if (fAgent != NULL)
		fAgent->SetPromptTarget(target);
}


void
BluezBackend::AnswerPairingRequest(int32 requestId, bool accepted,
	const char* value)
{
	if (fAgent != NULL)
		fAgent->Respond(requestId, accepted, value);
}

#endif	// __linux__


#ifdef __FreeBSD__

static BString
ReadTextFile(const char* path)
{
	BString contents;
	FILE* file = fopen(path, "r");
	if (file == NULL)
		return contents;

	char buffer[512];
	while (fgets(buffer, sizeof(buffer), file) != NULL)
		contents << buffer;
	fclose(file);
	return contents;
}


static BString
RunCommand(const char* command)
{
	BString output;
	FILE* pipe = popen(command, "r");
	if (pipe == NULL)
		return output;

	char buffer[512];
	while (fgets(buffer, sizeof(buffer), pipe) != NULL)
		output << buffer;
	pclose(pipe);
	return output;
}


static bool
ExtractAddress(const BString& text, BString& address)
{
	const char* string = text.String();
	for (const char* c = string; *c != '\0'; c++) {
		if (!isxdigit((unsigned char)c[0]))
			continue;

		bool match = true;
		for (int i = 0; i < 17 && match; i++) {
			if (c[i] == '\0')
				match = false;
			else if (i % 3 == 2) {
				if (c[i] != ':')
					match = false;
			} else if (!isxdigit((unsigned char)c[i]))
				match = false;
		}
		if (match) {
			address.SetTo(c, 17);
			return true;
		}
	}
	return false;
}


static BString
ExtractValue(const BString& text, const char* key)
{
	int32 start = text.FindFirst(key);
	if (start < 0)
		return BString();

	const char* string = text.String() + start + strlen(key);
	while (*string == ' ' || *string == '\t' || *string == ':')
		string++;

	const char* end = string;
	while (*end != '\0' && *end != '\n' && *end != '\r')
		end++;

	BString value;
	value.SetTo(string, (int32)(end - string));
	value.Trim();
	return value;
}


class FreeBSDBluetoothBackend : public BluetoothBackend {
public:
								FreeBSDBluetoothBackend();

	virtual	bool				IsAvailable() const { return fAvailable; }
	virtual	const char*			StatusMessage() const
									{ return fStatus.String(); }
	virtual	BString				LastError() const
									{ return fLastError; }

	virtual	status_t			ListAdapters(
									std::vector<BluetoothAdapterInfo>& adapters);
	virtual	status_t			ListDevices(
									std::vector<BluetoothDeviceInfo>& devices);

	virtual	status_t			SetAdapterAlias(
									const BluetoothAdapterInfo& adapter,
									const char* alias);
	virtual	status_t			SetAdapterPowered(
									const BluetoothAdapterInfo& adapter,
									bool powered);
	virtual	status_t			SetAdapterDiscoverable(
									const BluetoothAdapterInfo& adapter,
									bool discoverable);
	virtual	status_t			SetAdapterDeviceClass(
									const BluetoothAdapterInfo& adapter,
									uint32 deviceClass);

	virtual	status_t			StartDiscovery(
									const BluetoothAdapterInfo& adapter);
	virtual	status_t			StopDiscovery(
									const BluetoothAdapterInfo& adapter);

	virtual	status_t			RemoveDevice(
									const BluetoothDeviceInfo& device);
	virtual	status_t			DisconnectDevice(
									const BluetoothDeviceInfo& device);
	virtual	status_t			PairDevice(
									const BluetoothDeviceInfo& device);

private:
			status_t			_Unsupported(const char* what);

	bool						fAvailable;
	BString						fStatus;
	BString						fLastError;
};


FreeBSDBluetoothBackend::FreeBSDBluetoothBackend()
	:
	fAvailable(false)
{
	if (access("/usr/sbin/ngctl", X_OK) == 0
		&& access("/usr/sbin/hccontrol", X_OK) == 0) {
		fAvailable = true;
		fStatus = "FreeBSD Bluetooth tools are available";
	} else {
		fAvailable = false;
		fStatus = "FreeBSD Bluetooth tools (ngctl/hccontrol) are not installed";
	}
}


status_t
FreeBSDBluetoothBackend::_Unsupported(const char* what)
{
	fLastError.SetToFormat("%s is not supported on FreeBSD yet", what);
	return B_UNSUPPORTED;
}


status_t
FreeBSDBluetoothBackend::ListAdapters(
	std::vector<BluetoothAdapterInfo>& adapters)
{
	adapters.clear();
	if (!fAvailable)
		return B_ERROR;

	BString output = RunCommand("/usr/sbin/ngctl list 2>/dev/null");
	char* text = strdup(output.String());
	if (text == NULL)
		return B_NO_MEMORY;

	char* savePointer = NULL;
	for (char* line = strtok_r(text, "\n", &savePointer);
			line != NULL; line = strtok_r(NULL, "\n", &savePointer)) {
		char* namePosition = strstr(line, "Name:");
		char* typePosition = strstr(line, "Type:");
		if (namePosition == NULL || typePosition == NULL)
			continue;

		char nodeName[64];
		char nodeType[64];
		if (sscanf(namePosition + 5, "%63s", nodeName) != 1
			|| sscanf(typePosition + 5, "%63s", nodeType) != 1)
			continue;
		if (strcmp(nodeType, "hci") != 0)
			continue;

		BluetoothAdapterInfo adapter;
		adapter.path = nodeName;

		BString command;
		command.SetToFormat("/usr/sbin/hccontrol -n %s read_bd_addr "
			"2>/dev/null", nodeName);
		ExtractAddress(RunCommand(command.String()), adapter.address);

		command.SetToFormat("/usr/sbin/hccontrol -n %s read_local_name "
			"2>/dev/null", nodeName);
		adapter.name = ExtractValue(RunCommand(command.String()), "Name");
		if (adapter.name.Length() == 0)
			adapter.name = nodeName;

		command.SetToFormat("/usr/sbin/hccontrol -n %s read_class "
			"2>/dev/null", nodeName);
		BString classValue = ExtractValue(RunCommand(command.String()),
			"Class");
		if (classValue.Length() == 0)
			classValue = ExtractValue(RunCommand(command.String()),
				"Device Class");
		if (classValue.Length() > 0) {
			char* end;
			unsigned long value = strtoul(classValue.String(), &end, 16);
			adapter.deviceClass = (uint32)value;
		}

		adapter.powered = true;
		adapters.push_back(adapter);
	}

	free(text);
	fStatus = adapters.empty()
		? "No FreeBSD Bluetooth HCI adapters found (check ngctl list)"
		: "FreeBSD Bluetooth adapters found";
	return B_OK;
}


status_t
FreeBSDBluetoothBackend::ListDevices(
	std::vector<BluetoothDeviceInfo>& devices)
{
	devices.clear();

	BString adapterPath;
	std::vector<BluetoothAdapterInfo> adapters;
	if (ListAdapters(adapters) == B_OK && !adapters.empty())
		adapterPath = adapters[0].path;

	// Read link keys configured for hcsecd.
	BString contents = ReadTextFile("/etc/bluetooth/hcsecd.conf");
	char* text = strdup(contents.String());
	if (text != NULL) {
		bool inDevice = false;
		BluetoothDeviceInfo device;
		char* savePointer = NULL;
		for (char* line = strtok_r(text, "\n", &savePointer);
				line != NULL; line = strtok_r(NULL, "\n", &savePointer)) {
			char* trimmed = line;
			while (*trimmed == ' ' || *trimmed == '\t')
				trimmed++;

			if (!inDevice) {
				if (strncmp(trimmed, "device", 6) == 0
					&& strchr(trimmed, '{') != NULL) {
					inDevice = true;
					device = BluetoothDeviceInfo();
					device.adapterPath = adapterPath;
					device.paired = true;
				}
				continue;
			}

			if (strchr(trimmed, '}') != NULL) {
				if (device.address.Length() > 0)
					devices.push_back(device);
				inDevice = false;
				continue;
			}

			if (strncmp(trimmed, "bdaddr", 6) == 0) {
				char address[64];
				if (sscanf(trimmed + 6, "%63[^;\n \t]", address) == 1)
					device.address = address;
			} else if (strncmp(trimmed, "name", 4) == 0) {
				char name[256];
				const char* value = trimmed + 4;
				while (*value == ' ' || *value == '\t')
					value++;
				if (*value == '"') {
					value++;
					const char* end = strchr(value, '"');
					if (end != NULL) {
						device.name.SetTo(value, (int32)(end - value));
						continue;
					}
				}
				if (sscanf(value, "%255[^;\n]", name) == 1) {
					device.name = name;
					device.name.Trim();
				}
			}
		}
		if (inDevice && device.address.Length() > 0)
			devices.push_back(device);
		free(text);
	}

	// Read names from the Bluetooth hosts file as well.
	contents = ReadTextFile("/etc/bluetooth/hosts");
	text = strdup(contents.String());
	if (text != NULL) {
		char* savePointer = NULL;
		for (char* line = strtok_r(text, "\n", &savePointer);
				line != NULL; line = strtok_r(NULL, "\n", &savePointer)) {
			if (line[0] == '#' || line[0] == '\0')
				continue;

			char address[64];
			char name[256];
			if (sscanf(line, "%63s %255[^\n]", address, name) != 2)
				continue;

			BString addressString(address);
			bool exists = false;
			for (size_t i = 0; i < devices.size(); i++) {
				if (devices[i].address == addressString) {
					if (devices[i].name.Length() == 0)
						devices[i].name = name;
					devices[i].name.Trim();
					exists = true;
					break;
				}
			}
			if (exists)
				continue;

			BluetoothDeviceInfo device;
			device.address = addressString;
			device.name = name;
			device.name.Trim();
			device.adapterPath = adapterPath;
			devices.push_back(device);
		}
		free(text);
	}

	return B_OK;
}


status_t
FreeBSDBluetoothBackend::SetAdapterAlias(const BluetoothAdapterInfo& adapter,
	const char* alias)
{
	return _Unsupported("Changing the adapter name");
}


status_t
FreeBSDBluetoothBackend::SetAdapterPowered(const BluetoothAdapterInfo& adapter,
	bool powered)
{
	return _Unsupported("Power control");
}


status_t
FreeBSDBluetoothBackend::SetAdapterDiscoverable(
	const BluetoothAdapterInfo& adapter, bool discoverable)
{
	return _Unsupported("Discoverable mode");
}


status_t
FreeBSDBluetoothBackend::SetAdapterDeviceClass(
	const BluetoothAdapterInfo& adapter, uint32 deviceClass)
{
	return _Unsupported("Setting the device class");
}


status_t
FreeBSDBluetoothBackend::StartDiscovery(const BluetoothAdapterInfo& adapter)
{
	return _Unsupported("Device discovery");
}


status_t
FreeBSDBluetoothBackend::StopDiscovery(const BluetoothAdapterInfo& adapter)
{
	return _Unsupported("Device discovery");
}


status_t
FreeBSDBluetoothBackend::RemoveDevice(const BluetoothDeviceInfo& device)
{
	return _Unsupported("Removing devices");
}


status_t
FreeBSDBluetoothBackend::DisconnectDevice(const BluetoothDeviceInfo& device)
{
	return _Unsupported("Disconnecting devices");
}


status_t
FreeBSDBluetoothBackend::PairDevice(const BluetoothDeviceInfo& device)
{
	return _Unsupported("Pairing");
}

#endif	// __FreeBSD__


BluetoothBackend*
CreateBluetoothBackend()
{
#ifdef __linux__
	return new BluezBackend();
#elif defined(__FreeBSD__)
	return new FreeBSDBluetoothBackend();
#else
	return NULL;
#endif
}
