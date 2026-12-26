/*
 * Platform network backend for the Cosmoe Network preflet.
 *
 * Linux: talks to NetworkManager over the system D-Bus. NetworkManager runs
 * as root and applies the settings. The preflet does not need root rights.
 */


#include "NetworkBackend.h"

#include <string.h>

#include <algorithm>
#include <chrono>
#include <vector>


NetworkBackend* gNetworkBackend = NULL;


NetworkBackend::~NetworkBackend()
{
}


#ifdef __linux__

#include <arpa/inet.h>

#include <gio/gio.h>


static const char* const kNetworkManagerName =
	"org.freedesktop.NetworkManager";
static const char* const kNetworkManagerPath =
	"/org/freedesktop/NetworkManager";
static const char* const kNetworkManagerInterface =
	"org.freedesktop.NetworkManager";
static const char* const kDeviceInterface =
	"org.freedesktop.NetworkManager.Device";
static const char* const kActiveConnectionInterface =
	"org.freedesktop.NetworkManager.Connection.Active";
static const char* const kSettingsPath =
	"/org/freedesktop/NetworkManager/Settings";
static const char* const kSettingsInterface =
	"org.freedesktop.NetworkManager.Settings";
static const char* const kConnectionInterface =
	"org.freedesktop.NetworkManager.Settings.Connection";
static const char* const kWirelessInterface =
	"org.freedesktop.NetworkManager.Device.Wireless";
static const char* const kAccessPointInterface =
	"org.freedesktop.NetworkManager.AccessPoint";
static const char* const kPropertiesInterface =
	"org.freedesktop.DBus.Properties";

static const uint32 kDeviceTypeEthernet = 1;
static const uint32 kDeviceTypeWifi = 2;


static bool
IsIPv4Address(const char* text)
{
	if (text == NULL || text[0] == '\0')
		return false;

	struct in_addr address;
	return inet_pton(AF_INET, text, &address) == 1;
}


static bool
NetmaskToPrefix(const char* text, guint32& prefix)
{
	if (!IsIPv4Address(text))
		return false;

	struct in_addr parsed;
	if (inet_pton(AF_INET, text, &parsed) != 1)
		return false;

	guint32 mask = ntohl(parsed.s_addr);
	guint32 bits = 0;
	bool zeroSeen = false;
	for (int i = 31; i >= 0; i--) {
		if ((mask & (1u << i)) != 0) {
			if (zeroSeen)
				return false;
			bits++;
		} else
			zeroSeen = true;
	}

	if (bits == 0)
		return false;

	prefix = bits;
	return true;
}


static bool
PrefixToNetmask(guint32 prefix, BString& netmask)
{
	if (prefix > 32)
		return false;

	guint32 mask = prefix == 0 ? 0 : 0xFFFFFFFFu << (32 - prefix);
	struct in_addr address;
	address.s_addr = htonl(mask);

	char buffer[INET_ADDRSTRLEN];
	if (inet_ntop(AF_INET, &address, buffer, sizeof(buffer)) == NULL)
		return false;

	netmask = buffer;
	return true;
}


class NetworkManagerBackend : public NetworkBackend {
public:
								NetworkManagerBackend();
	virtual						~NetworkManagerBackend();

	virtual	bool				IsAvailable() const { return fAvailable; }
	virtual	const char*			StatusMessage() const
									{ return fStatus.String(); }
	virtual	BString				LastError() const { return fLastError; }

	virtual	status_t			GetIPv4Settings(const char* interface,
									NetworkIPv4Settings& settings);
	virtual	status_t			ApplyIPv4Settings(const char* interface,
									const NetworkIPv4Settings& settings);
		virtual	status_t		SetInterfaceEnabled(const char* interface,
									bool enabled);
	virtual	status_t		ListWifiNetworks(const char* interface,
									std::vector<WifiNetworkInfo>& networks);
	virtual	status_t		ConnectWifi(const char* interface, const char* ssid,
									bool secured, const char* password);

private:
			GVariant*			_Call(const char* path,
									const char* interface,
									const char* method,
									GVariant* parameters,
									const GVariantType* replyType,
									int timeout, GError** error);
			status_t			_FindDevice(const char* interface,
									BString& devicePath);
			status_t			_FindConnection(const char* interface,
									const char* devicePath,
									BString& connectionPath, bool& active);
			status_t			_FindWifiConnection(const char* interface,
									const char* ssid,
									BString& connectionPath);
			status_t			_CreateConnection(const char* interface,
									const char* devicePath,
									const NetworkIPv4Settings& settings);
			status_t			_GetDeviceType(const char* devicePath,
									uint32& type);
			void				_SetError(GError* error,
									const char* fallback);
			void				_SetLastError(const char* message);

			GDBusConnection*	fConnection;
			std::chrono::steady_clock::time_point fLastScan;
			bool				fAvailable;
			BString				fStatus;
			BString				fLastError;
};


NetworkManagerBackend::NetworkManagerBackend()
	:
	fConnection(NULL),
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
		g_variant_new("(s)", kNetworkManagerName), G_VARIANT_TYPE("(b)"),
		G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &error);
	if (reply == NULL) {
		fStatus = "Cannot contact the system bus";
		_SetError(error, NULL);
		return;
	}

	gboolean owned = FALSE;
	g_variant_get(reply, "(b)", &owned);
	g_variant_unref(reply);

	if (owned) {
		fAvailable = true;
		fStatus = "NetworkManager is available";
	} else {
		fStatus = "The NetworkManager service is not running";
	}
}


NetworkManagerBackend::~NetworkManagerBackend()
{
	if (fConnection != NULL)
		g_object_unref(fConnection);
}


void
NetworkManagerBackend::_SetError(GError* error, const char* fallback)
{
	if (error != NULL) {
		fLastError = error->message;
		g_error_free(error);
	} else if (fallback != NULL)
		fLastError = fallback;
}


void
NetworkManagerBackend::_SetLastError(const char* message)
{
	fLastError = message;
}


GVariant*
NetworkManagerBackend::_Call(const char* path, const char* interface,
	const char* method, GVariant* parameters, const GVariantType* replyType,
	int timeout, GError** error)
{
	return g_dbus_connection_call_sync(fConnection, kNetworkManagerName,
		path, interface, method, parameters, replyType,
		G_DBUS_CALL_FLAGS_NONE, timeout, NULL, error);
}


static GVariant*
GetPropertyValue(GDBusConnection* connection, const char* path,
	const char* interface, const char* property)
{
	GError* error = NULL;
	GVariant* reply = g_dbus_connection_call_sync(connection,
		kNetworkManagerName, path, kPropertiesInterface, "Get",
		g_variant_new("(ss)", interface, property),
		G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, 5000, NULL, &error);
	if (reply == NULL) {
		if (error != NULL)
			g_error_free(error);
		return NULL;
	}

	GVariant* wrapped = g_variant_get_child_value(reply, 0);
	g_variant_unref(reply);
	GVariant* value = g_variant_get_variant(wrapped);
	g_variant_unref(wrapped);
	return value;
}


static BString
GetStringProperty(GDBusConnection* connection, const char* path,
	const char* interface, const char* property)
{
	GVariant* value = GetPropertyValue(connection, path, interface,
		property);
	if (value == NULL)
		return BString();

	BString result;
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING)
		|| g_variant_is_of_type(value, G_VARIANT_TYPE_OBJECT_PATH)) {
		result = g_variant_get_string(value, NULL);
	}
	g_variant_unref(value);
	return result;
}


static bool
GetUInt32Property(GDBusConnection* connection, const char* path,
	const char* interface, const char* property, uint32& value)
{
	GVariant* variant = GetPropertyValue(connection, path, interface,
		property);
	if (variant == NULL)
		return false;

	bool result = false;
	if (g_variant_is_of_type(variant, G_VARIANT_TYPE_UINT32)) {
		value = g_variant_get_uint32(variant);
		result = true;
	}
	g_variant_unref(variant);
	return result;
}


static bool
GetByteProperty(GDBusConnection* connection, const char* path,
	const char* interface, const char* property, uint8& value)
{
	GVariant* variant = GetPropertyValue(connection, path, interface,
		property);
	if (variant == NULL)
		return false;

	bool result = false;
	if (g_variant_is_of_type(variant, G_VARIANT_TYPE_BYTE)) {
		value = g_variant_get_byte(variant);
		result = true;
	}
	g_variant_unref(variant);
	return result;
}


static bool
GetBytesProperty(GDBusConnection* connection, const char* path,
	const char* interface, const char* property, BString& value)
{
	GVariant* variant = GetPropertyValue(connection, path, interface,
		property);
	if (variant == NULL)
		return false;

	bool result = false;
	if (g_variant_is_of_type(variant, G_VARIANT_TYPE_BYTESTRING)) {
		gsize length = 0;
		const guint8* data = (const guint8*)g_variant_get_fixed_array(
			variant, &length, 1);
		if (data != NULL && length > 0) {
			value.SetTo((const char*)data, (int32)length);
			result = true;
		}
	}
	g_variant_unref(variant);
	return result;
}


status_t
NetworkManagerBackend::_FindDevice(const char* interface, BString& devicePath)
{
	GError* error = NULL;
	GVariant* reply = _Call(kNetworkManagerPath, kNetworkManagerInterface,
		"GetDevices", NULL, G_VARIANT_TYPE("(ao)"), 5000, &error);
	if (reply == NULL) {
		_SetError(error, "Cannot list network devices");
		return B_ERROR;
	}

	GVariant* paths = g_variant_get_child_value(reply, 0);
	g_variant_unref(reply);

	bool found = false;
	GVariantIter iterator;
	g_variant_iter_init(&iterator, paths);
	const gchar* path;
	while (g_variant_iter_next(&iterator, "&o", &path)) {
		BString name = GetStringProperty(fConnection, path, kDeviceInterface,
			"Interface");
		if (name == interface) {
			devicePath = path;
			found = true;
			break;
		}
	}
	g_variant_unref(paths);

	if (!found) {
		BString message;
		message.SetToFormat("NetworkManager does not manage interface %s",
			interface);
		_SetLastError(message.String());
		return B_ENTRY_NOT_FOUND;
	}
	return B_OK;
}


status_t
NetworkManagerBackend::_FindWifiConnection(const char* interface,
	const char* ssid, BString& connectionPath)
{
	connectionPath = "";

	GError* error = NULL;
	GVariant* reply = _Call(kSettingsPath, kSettingsInterface,
		"ListConnections", NULL, G_VARIANT_TYPE("(ao)"), 5000, &error);
	if (reply == NULL) {
		_SetError(error, "Cannot list network connections");
		return B_ERROR;
	}

	GVariant* paths = g_variant_get_child_value(reply, 0);
	g_variant_unref(reply);

	status_t result = B_ENTRY_NOT_FOUND;
	GVariantIter iterator;
	g_variant_iter_init(&iterator, paths);
	const gchar* path;
	while (g_variant_iter_next(&iterator, "&o", &path)) {
		GError* settingsError = NULL;
		GVariant* settingsReply = _Call(path, kConnectionInterface,
			"GetSettings", NULL, G_VARIANT_TYPE("(a{sa{sv}})"), 5000,
			&settingsError);
		if (settingsReply == NULL) {
			if (settingsError != NULL)
				g_error_free(settingsError);
			continue;
		}

		GVariant* settings = g_variant_get_child_value(settingsReply, 0);
		g_variant_unref(settingsReply);

		GVariant* connectionSection = NULL;
		GVariant* wirelessSection = NULL;
		const gchar* type = NULL;
		const gchar* interfaceName = NULL;
		GVariant* ssidValue = NULL;

		bool match = g_variant_lookup(settings, "connection", "@a{sv}",
				&connectionSection)
			&& g_variant_lookup(connectionSection, "type", "&s", &type)
			&& strcmp(type, "802-11-wireless") == 0
			&& g_variant_lookup(connectionSection, "interface-name", "&s",
				&interfaceName)
			&& strcmp(interfaceName, interface) == 0
			&& g_variant_lookup(settings, "802-11-wireless", "@a{sv}",
				&wirelessSection)
			&& g_variant_lookup(wirelessSection, "ssid", "@ay",
				&ssidValue);

		if (match && ssidValue != NULL
			&& g_variant_is_of_type(ssidValue, G_VARIANT_TYPE_BYTESTRING)) {
			gsize length = 0;
			const guint8* data = (const guint8*)g_variant_get_fixed_array(
				ssidValue, &length, 1);
			if (data != NULL && length == strlen(ssid)
				&& memcmp(data, ssid, length) == 0) {
				connectionPath = path;
				result = B_OK;
			}
		}

		if (ssidValue != NULL)
			g_variant_unref(ssidValue);
		if (wirelessSection != NULL)
			g_variant_unref(wirelessSection);
		if (connectionSection != NULL)
			g_variant_unref(connectionSection);
		g_variant_unref(settings);

		if (result == B_OK)
			break;
	}
	g_variant_unref(paths);
	return result;
}


status_t
NetworkManagerBackend::_GetDeviceType(const char* devicePath, uint32& type)
{
	if (!GetUInt32Property(fConnection, devicePath, kDeviceInterface,
			"DeviceType", type)) {
		_SetLastError("Cannot read the network device type");
		return B_ERROR;
	}
	return B_OK;
}


status_t
NetworkManagerBackend::_FindConnection(const char* interface,
	const char* devicePath, BString& connectionPath, bool& active)
{
	connectionPath = "";
	active = false;

	BString activePath = GetStringProperty(fConnection, devicePath,
		kDeviceInterface, "ActiveConnection");
	if (activePath.Length() > 0 && activePath != "/") {
		BString path = GetStringProperty(fConnection, activePath.String(),
			kActiveConnectionInterface, "Connection");
		if (path.Length() > 0 && path != "/") {
			connectionPath = path;
			active = true;
			return B_OK;
		}
	}

	GError* error = NULL;
	GVariant* reply = _Call(kSettingsPath, kSettingsInterface,
		"ListConnections", NULL, G_VARIANT_TYPE("(ao)"), 5000, &error);
	if (reply == NULL) {
		_SetError(error, "Cannot list network connections");
		return B_ERROR;
	}

	GVariant* paths = g_variant_get_child_value(reply, 0);
	g_variant_unref(reply);

	GVariantIter iterator;
	g_variant_iter_init(&iterator, paths);
	const gchar* path;
	while (g_variant_iter_next(&iterator, "&o", &path)) {
		GError* settingsError = NULL;
		GVariant* settingsReply = _Call(path, kConnectionInterface,
			"GetSettings", NULL, G_VARIANT_TYPE("(a{sa{sv}})"), 5000,
			&settingsError);
		if (settingsReply == NULL) {
			if (settingsError != NULL)
				g_error_free(settingsError);
			continue;
		}

		GVariant* settings = g_variant_get_child_value(settingsReply, 0);
		g_variant_unref(settingsReply);

		GVariant* connectionSection = NULL;
		const gchar* connectionInterfaceName = NULL;
		if (g_variant_lookup(settings, "connection", "@a{sv}",
				&connectionSection)
			&& g_variant_lookup(connectionSection, "interface-name", "&s",
				&connectionInterfaceName)
			&& strcmp(connectionInterfaceName, interface) == 0) {
			connectionPath = path;
			g_variant_unref(connectionSection);
			g_variant_unref(settings);
			break;
		}

		if (connectionSection != NULL)
			g_variant_unref(connectionSection);
		g_variant_unref(settings);
	}
	g_variant_unref(paths);

	return B_OK;
}


static GVariant*
BuildIPv4Section(GVariant* existing, const NetworkIPv4Settings& settings)
{
	GVariantBuilder builder;
	g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

	if (existing != NULL) {
		GVariantIter iterator;
		g_variant_iter_init(&iterator, existing);
		const gchar* key;
		GVariant* value;
		while (g_variant_iter_next(&iterator, "{&sv}", &key, &value)) {
			bool controlled = strcmp(key, "method") == 0
				|| strcmp(key, "address-data") == 0
				|| strcmp(key, "addresses") == 0
				|| strcmp(key, "gateway") == 0;
			if (!controlled)
				g_variant_builder_add(&builder, "{sv}", key, value);
			g_variant_unref(value);
		}
	}

	const char* method = "auto";
	if (settings.mode == NetworkIPv4Settings::MODE_STATIC)
		method = "manual";
	else if (settings.mode == NetworkIPv4Settings::MODE_DISABLED)
		method = "disabled";
	g_variant_builder_add(&builder, "{sv}", "method",
		g_variant_new_string(method));

	if (settings.mode == NetworkIPv4Settings::MODE_STATIC) {
		guint32 prefix = 0;
		if (NetmaskToPrefix(settings.netmask.String(), prefix)) {
			GVariantBuilder addressBuilder;
			g_variant_builder_init(&addressBuilder,
				G_VARIANT_TYPE("aa{sv}"));
			g_variant_builder_open(&addressBuilder,
				G_VARIANT_TYPE("a{sv}"));
			g_variant_builder_add(&addressBuilder, "{sv}", "address",
				g_variant_new_string(settings.address.String()));
			g_variant_builder_add(&addressBuilder, "{sv}", "prefix",
				g_variant_new_uint32(prefix));
			g_variant_builder_close(&addressBuilder);
			g_variant_builder_add(&builder, "{sv}", "address-data",
				g_variant_builder_end(&addressBuilder));
		}

		if (settings.gateway.Length() > 0) {
			g_variant_builder_add(&builder, "{sv}", "gateway",
				g_variant_new_string(settings.gateway.String()));
		}
	}

	return g_variant_builder_end(&builder);
}


static GVariant*
ReplaceIPv4Section(GVariant* allSettings,
	const NetworkIPv4Settings& settings)
{
	GVariantBuilder builder;
	g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sa{sv}}"));

	GVariantIter iterator;
	g_variant_iter_init(&iterator, allSettings);
	const gchar* sectionName;
	GVariant* section;
	bool foundIPv4 = false;
	while (g_variant_iter_next(&iterator, "{&s@a{sv}}", &sectionName,
			&section)) {
		if (strcmp(sectionName, "ipv4") == 0) {
			GVariant* newSection = BuildIPv4Section(section, settings);
			g_variant_unref(section);
			g_variant_builder_add(&builder, "{s@a{sv}}", "ipv4",
				newSection);
			foundIPv4 = true;
		} else {
			g_variant_builder_add(&builder, "{s@a{sv}}", sectionName,
				section);
		}
	}

	if (!foundIPv4) {
		GVariant* newSection = BuildIPv4Section(NULL, settings);
		g_variant_builder_add(&builder, "{s@a{sv}}", "ipv4", newSection);
	}

	return g_variant_builder_end(&builder);
}


status_t
NetworkManagerBackend::GetIPv4Settings(const char* interface,
	NetworkIPv4Settings& settings)
{
	settings = NetworkIPv4Settings();
	if (!fAvailable) {
		_SetLastError("The NetworkManager service is not running");
		return B_ERROR;
	}

	BString devicePath;
	status_t status = _FindDevice(interface, devicePath);
	if (status != B_OK)
		return status;

	BString connectionPath;
	bool active = false;
	status = _FindConnection(interface, devicePath.String(), connectionPath,
		active);
	if (status != B_OK)
		return status;
	if (connectionPath.Length() == 0)
		return B_OK;

	GError* error = NULL;
	GVariant* reply = _Call(connectionPath.String(), kConnectionInterface,
		"GetSettings", NULL, G_VARIANT_TYPE("(a{sa{sv}})"), 5000, &error);
	if (reply == NULL) {
		_SetError(error, "Cannot read the network connection settings");
		return B_ERROR;
	}

	GVariant* allSettings = g_variant_get_child_value(reply, 0);
	g_variant_unref(reply);

	GVariant* ipv4 = NULL;
	if (!g_variant_lookup(allSettings, "ipv4", "@a{sv}", &ipv4)) {
		g_variant_unref(allSettings);
		return B_OK;
	}

	const gchar* method = NULL;
	if (g_variant_lookup(ipv4, "method", "&s", &method)) {
		if (strcmp(method, "manual") == 0)
			settings.mode = NetworkIPv4Settings::MODE_STATIC;
		else if (strcmp(method, "disabled") == 0)
			settings.mode = NetworkIPv4Settings::MODE_DISABLED;
		else
			settings.mode = NetworkIPv4Settings::MODE_AUTO;
	}

	if (settings.mode == NetworkIPv4Settings::MODE_STATIC) {
		GVariant* addresses = NULL;
		if (g_variant_lookup(ipv4, "address-data", "@aa{sv}",
				&addresses)) {
			if (g_variant_n_children(addresses) > 0) {
				GVariant* entry = g_variant_get_child_value(addresses, 0);
				const gchar* address = NULL;
				guint32 prefix = 0;
				if (g_variant_lookup(entry, "address", "&s", &address))
					settings.address = address;
				if (g_variant_lookup(entry, "prefix", "u", &prefix))
					PrefixToNetmask(prefix, settings.netmask);
				g_variant_unref(entry);
			}
			g_variant_unref(addresses);
		}

		const gchar* gateway = NULL;
		if (g_variant_lookup(ipv4, "gateway", "&s", &gateway))
			settings.gateway = gateway;
	}

	g_variant_unref(ipv4);
	g_variant_unref(allSettings);
	return B_OK;
}


status_t
NetworkManagerBackend::_CreateConnection(const char* interface,
	const char* devicePath, const NetworkIPv4Settings& settings)
{
	uint32 deviceType = 0;
	if (_GetDeviceType(devicePath, deviceType) != B_OK)
		return B_ERROR;
	if (deviceType != kDeviceTypeEthernet) {
		if (deviceType == kDeviceTypeWifi)
			_SetLastError("Select a wireless network first");
		else
			_SetLastError("This interface type is not supported");
		return B_ERROR;
	}

	GVariantBuilder settingsBuilder;
	g_variant_builder_init(&settingsBuilder, G_VARIANT_TYPE("a{sa{sv}}"));

	GVariantBuilder connectionBuilder;
	g_variant_builder_init(&connectionBuilder, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&connectionBuilder, "{sv}", "id",
		g_variant_new_string(interface));
	g_variant_builder_add(&connectionBuilder, "{sv}", "type",
		g_variant_new_string("802-3-ethernet"));
	g_variant_builder_add(&connectionBuilder, "{sv}", "interface-name",
		g_variant_new_string(interface));
	g_variant_builder_add(&connectionBuilder, "{sv}", "autoconnect",
		g_variant_new_boolean(TRUE));
	g_variant_builder_add(&settingsBuilder, "{s@a{sv}}", "connection",
		g_variant_builder_end(&connectionBuilder));

	GVariant* ipv4 = BuildIPv4Section(NULL, settings);
	g_variant_builder_add(&settingsBuilder, "{s@a{sv}}", "ipv4", ipv4);

	GVariantBuilder ipv6Builder;
	g_variant_builder_init(&ipv6Builder, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&ipv6Builder, "{sv}", "method",
		g_variant_new_string("auto"));
	g_variant_builder_add(&settingsBuilder, "{s@a{sv}}", "ipv6",
		g_variant_builder_end(&ipv6Builder));

	GVariant* newSettings = g_variant_builder_end(&settingsBuilder);

	GError* error = NULL;
	GVariant* reply = _Call(kNetworkManagerPath, kNetworkManagerInterface,
		"AddAndActivateConnection",
		g_variant_new("(@a{sa{sv}}oo)", newSettings, devicePath, "/"),
		G_VARIANT_TYPE("(oo)"), 20000, &error);
	if (reply == NULL) {
		_SetError(error, "Cannot create the network connection");
		return B_ERROR;
	}

	g_variant_unref(reply);
	return B_OK;
}


status_t
NetworkManagerBackend::ApplyIPv4Settings(const char* interface,
	const NetworkIPv4Settings& settings)
{
	if (!fAvailable) {
		_SetLastError("The NetworkManager service is not running");
		return B_ERROR;
	}

	if (settings.mode == NetworkIPv4Settings::MODE_STATIC) {
		guint32 prefix = 0;
		if (!IsIPv4Address(settings.address.String())
			|| !NetmaskToPrefix(settings.netmask.String(), prefix)) {
			_SetLastError("Enter a valid IPv4 address and netmask");
			return B_BAD_VALUE;
		}
		if (settings.gateway.Length() > 0
			&& !IsIPv4Address(settings.gateway.String())) {
			_SetLastError("Enter a valid IPv4 gateway");
			return B_BAD_VALUE;
		}
	}

	BString devicePath;
	status_t status = _FindDevice(interface, devicePath);
	if (status != B_OK)
		return status;

	BString connectionPath;
	bool active = false;
	status = _FindConnection(interface, devicePath.String(), connectionPath,
		active);
	if (status != B_OK)
		return status;

	if (connectionPath.Length() == 0)
		return _CreateConnection(interface, devicePath.String(), settings);

	GError* error = NULL;
	GVariant* settingsReply = _Call(connectionPath.String(),
		kConnectionInterface, "GetSettings", NULL,
		G_VARIANT_TYPE("(a{sa{sv}})"), 5000, &error);
	if (settingsReply == NULL) {
		_SetError(error, "Cannot read the network connection settings");
		return B_ERROR;
	}

	GVariant* allSettings = g_variant_get_child_value(settingsReply, 0);
	g_variant_unref(settingsReply);
	GVariant* updated = ReplaceIPv4Section(allSettings, settings);
	g_variant_unref(allSettings);

	GVariant* updateReply = _Call(connectionPath.String(),
		kConnectionInterface, "Update",
		g_variant_new("(@a{sa{sv}})", updated),
		G_VARIANT_TYPE("()"), 10000, &error);
	if (updateReply == NULL) {
		_SetError(error, "Cannot change the network settings");
		return B_ERROR;
	}
	g_variant_unref(updateReply);

	GVariant* activateReply = _Call(kNetworkManagerPath,
		kNetworkManagerInterface, "ActivateConnection",
		g_variant_new("(ooo)", connectionPath.String(),
			devicePath.String(), "/"),
		G_VARIANT_TYPE("(o)"), 15000, &error);
	if (activateReply == NULL) {
		_SetError(error, "Cannot activate the network connection");
		return B_ERROR;
	}
	g_variant_unref(activateReply);

	return B_OK;
}


status_t
NetworkManagerBackend::SetInterfaceEnabled(const char* interface,
	bool enabled)
{
	if (!fAvailable) {
		_SetLastError("The NetworkManager service is not running");
		return B_ERROR;
	}

	BString devicePath;
	status_t status = _FindDevice(interface, devicePath);
	if (status != B_OK)
		return status;

	if (!enabled) {
		BString activePath = GetStringProperty(fConnection,
			devicePath.String(), kDeviceInterface, "ActiveConnection");
		if (activePath.Length() == 0 || activePath == "/")
			return B_OK;

		GError* error = NULL;
		GVariant* reply = _Call(devicePath.String(), kDeviceInterface,
			"Disconnect", NULL, G_VARIANT_TYPE("()"), 10000, &error);
		if (reply == NULL) {
			_SetError(error, "Cannot disconnect the network device");
			return B_ERROR;
		}
		g_variant_unref(reply);
		return B_OK;
	}

	BString connectionPath;
	bool active = false;
	status = _FindConnection(interface, devicePath.String(), connectionPath,
		active);
	if (status != B_OK)
		return status;
	if (active)
		return B_OK;

	if (connectionPath.Length() > 0) {
		GError* error = NULL;
		GVariant* reply = _Call(kNetworkManagerPath,
			kNetworkManagerInterface, "ActivateConnection",
			g_variant_new("(ooo)", connectionPath.String(),
				devicePath.String(), "/"),
			G_VARIANT_TYPE("(o)"), 15000, &error);
		if (reply == NULL) {
			_SetError(error, "Cannot activate the network connection");
			return B_ERROR;
		}
		g_variant_unref(reply);
		return B_OK;
	}

	NetworkIPv4Settings settings;
	settings.mode = NetworkIPv4Settings::MODE_AUTO;
	return _CreateConnection(interface, devicePath.String(), settings);
}


static GVariant*
NewByteArray(const char* text)
{
	return g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, text,
		strlen(text), 1);
}


static GVariant*
BuildWifiSecuritySection(const char* password)
{
	GVariantBuilder builder;
	g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&builder, "{sv}", "key-mgmt",
		g_variant_new_string("wpa-psk"));
	g_variant_builder_add(&builder, "{sv}", "psk",
		g_variant_new_string(password != NULL ? password : ""));
	return g_variant_builder_end(&builder);
}


static GVariant*
BuildWirelessSection(GVariant* existing, const char* ssid, bool secured)
{
	GVariantBuilder builder;
	g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

	if (existing != NULL) {
		GVariantIter iterator;
		g_variant_iter_init(&iterator, existing);
		const gchar* key;
		GVariant* value;
		while (g_variant_iter_next(&iterator, "{&sv}", &key, &value)) {
			if (strcmp(key, "security") != 0)
				g_variant_builder_add(&builder, "{sv}", key, value);
			g_variant_unref(value);
		}
	} else {
		g_variant_builder_add(&builder, "{sv}", "ssid",
			NewByteArray(ssid));
		g_variant_builder_add(&builder, "{sv}", "mode",
			g_variant_new_string("infrastructure"));
	}

	if (secured) {
		g_variant_builder_add(&builder, "{sv}", "security",
			g_variant_new_string("802-11-wireless-security"));
	}
	return g_variant_builder_end(&builder);
}


static GVariant*
UpdateWifiSecurity(GVariant* allSettings, const char* ssid,
	const char* password)
{
	GVariantBuilder builder;
	g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sa{sv}}"));
	bool foundWireless = false;
	bool foundSecurity = false;

	GVariantIter iterator;
	g_variant_iter_init(&iterator, allSettings);
	const gchar* sectionName;
	GVariant* section;
	while (g_variant_iter_next(&iterator, "{&s@a{sv}}", &sectionName,
			&section)) {
		if (strcmp(sectionName, "802-11-wireless") == 0) {
			GVariant* newSection = BuildWirelessSection(section, ssid, true);
			g_variant_unref(section);
			g_variant_builder_add(&builder, "{s@a{sv}}",
				"802-11-wireless", newSection);
			foundWireless = true;
		} else if (strcmp(sectionName, "802-11-wireless-security") == 0) {
			g_variant_unref(section);
			g_variant_builder_add(&builder, "{s@a{sv}}",
				"802-11-wireless-security",
				BuildWifiSecuritySection(password));
			foundSecurity = true;
		} else {
			g_variant_builder_add(&builder, "{s@a{sv}}", sectionName,
				section);
		}
	}

	if (!foundWireless) {
		g_variant_builder_add(&builder, "{s@a{sv}}", "802-11-wireless",
			BuildWirelessSection(NULL, ssid, true));
	}
	if (!foundSecurity) {
		g_variant_builder_add(&builder, "{s@a{sv}}",
			"802-11-wireless-security",
			BuildWifiSecuritySection(password));
	}
	return g_variant_builder_end(&builder);
}


static GVariant*
BuildWifiConnectionSettings(const char* interface, const char* ssid,
	bool secured, const char* password)
{
	GVariantBuilder settingsBuilder;
	g_variant_builder_init(&settingsBuilder, G_VARIANT_TYPE("a{sa{sv}}"));

	GVariantBuilder connectionBuilder;
	g_variant_builder_init(&connectionBuilder, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&connectionBuilder, "{sv}", "id",
		g_variant_new_string(ssid));
	g_variant_builder_add(&connectionBuilder, "{sv}", "type",
		g_variant_new_string("802-11-wireless"));
	g_variant_builder_add(&connectionBuilder, "{sv}", "interface-name",
		g_variant_new_string(interface));
	g_variant_builder_add(&connectionBuilder, "{sv}", "autoconnect",
		g_variant_new_boolean(TRUE));
	g_variant_builder_add(&settingsBuilder, "{s@a{sv}}", "connection",
		g_variant_builder_end(&connectionBuilder));

	g_variant_builder_add(&settingsBuilder, "{s@a{sv}}", "802-11-wireless",
		BuildWirelessSection(NULL, ssid, secured));
	if (secured) {
		g_variant_builder_add(&settingsBuilder, "{s@a{sv}}",
			"802-11-wireless-security",
			BuildWifiSecuritySection(password));
	}

	GVariantBuilder ipv4Builder;
	g_variant_builder_init(&ipv4Builder, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&ipv4Builder, "{sv}", "method",
		g_variant_new_string("auto"));
	g_variant_builder_add(&settingsBuilder, "{s@a{sv}}", "ipv4",
		g_variant_builder_end(&ipv4Builder));

	GVariantBuilder ipv6Builder;
	g_variant_builder_init(&ipv6Builder, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&ipv6Builder, "{sv}", "method",
		g_variant_new_string("auto"));
	g_variant_builder_add(&settingsBuilder, "{s@a{sv}}", "ipv6",
		g_variant_builder_end(&ipv6Builder));

	return g_variant_builder_end(&settingsBuilder);
}


status_t
NetworkManagerBackend::ListWifiNetworks(const char* interface,
	std::vector<WifiNetworkInfo>& networks)
{
	networks.clear();
	if (!fAvailable) {
		_SetLastError("The NetworkManager service is not running");
		return B_ERROR;
	}

	BString devicePath;
	status_t status = _FindDevice(interface, devicePath);
	if (status != B_OK)
		return status;

	uint32 deviceType = 0;
	if (_GetDeviceType(devicePath.String(), deviceType) != B_OK)
		return B_ERROR;
	if (deviceType != kDeviceTypeWifi) {
		_SetLastError("This interface is not a wireless device");
		return B_ERROR;
	}

	std::chrono::steady_clock::time_point now =
		std::chrono::steady_clock::now();
	if (fLastScan.time_since_epoch().count() == 0
		|| now - fLastScan > std::chrono::seconds(10)) {
		GVariantBuilder options;
		g_variant_builder_init(&options, G_VARIANT_TYPE("a{sv}"));
		GError* scanError = NULL;
		GVariant* scanReply = _Call(devicePath.String(),
			kWirelessInterface, "RequestScan",
			g_variant_new("(@a{sv})", g_variant_builder_end(&options)),
			G_VARIANT_TYPE("()"), 10000, &scanError);
		if (scanReply != NULL)
			g_variant_unref(scanReply);
		else if (scanError != NULL)
			g_error_free(scanError);
		fLastScan = now;
	}

	GError* error = NULL;
	GVariant* reply = _Call(devicePath.String(), kWirelessInterface,
		"GetAccessPoints", NULL, G_VARIANT_TYPE("(ao)"), 10000,
		&error);
	if (reply == NULL) {
		_SetError(error, "Cannot list wireless networks");
		return B_ERROR;
	}

	GVariant* paths = g_variant_get_child_value(reply, 0);
	g_variant_unref(reply);

	BString activePath = GetStringProperty(fConnection,
		devicePath.String(), kWirelessInterface, "ActiveAccessPoint");

	GVariantIter iterator;
	g_variant_iter_init(&iterator, paths);
	const gchar* path;
	while (g_variant_iter_next(&iterator, "&o", &path)) {
		BString ssid;
		if (!GetBytesProperty(fConnection, path, kAccessPointInterface,
				"Ssid", ssid) || ssid.Length() == 0)
			continue;

		uint8 strength = 0;
		GetByteProperty(fConnection, path, kAccessPointInterface,
			"Strength", strength);

		uint32 flags = 0;
		uint32 wpaFlags = 0;
		uint32 rsnFlags = 0;
		GetUInt32Property(fConnection, path, kAccessPointInterface,
			"Flags", flags);
		GetUInt32Property(fConnection, path, kAccessPointInterface,
			"WpaFlags", wpaFlags);
		GetUInt32Property(fConnection, path, kAccessPointInterface,
			"RsnFlags", rsnFlags);

		bool secured = (flags & 0x1) != 0 || wpaFlags != 0
			|| rsnFlags != 0;
		bool active = activePath == path;

		bool merged = false;
		for (size_t i = 0; i < networks.size(); i++) {
			if (networks[i].ssid != ssid)
				continue;
			if (strength > networks[i].strength)
				networks[i].strength = strength;
			networks[i].secured = networks[i].secured || secured;
			networks[i].active = networks[i].active || active;
			merged = true;
			break;
		}
		if (!merged) {
			WifiNetworkInfo network;
			network.ssid = ssid;
			network.strength = strength;
			network.secured = secured;
			network.active = active;
			networks.push_back(network);
		}
	}
	g_variant_unref(paths);

	std::sort(networks.begin(), networks.end(),
		[](const WifiNetworkInfo& a, const WifiNetworkInfo& b) {
			return a.strength > b.strength;
		});
	return B_OK;
}


status_t
NetworkManagerBackend::ConnectWifi(const char* interface, const char* ssid,
	bool secured, const char* password)
{
	if (!fAvailable) {
		_SetLastError("The NetworkManager service is not running");
		return B_ERROR;
	}
	if (ssid == NULL || ssid[0] == '\0') {
		_SetLastError("Choose a wireless network");
		return B_BAD_VALUE;
	}

	BString devicePath;
	status_t status = _FindDevice(interface, devicePath);
	if (status != B_OK)
		return status;

	uint32 deviceType = 0;
	if (_GetDeviceType(devicePath.String(), deviceType) != B_OK)
		return B_ERROR;
	if (deviceType != kDeviceTypeWifi) {
		_SetLastError("This interface is not a wireless device");
		return B_ERROR;
	}

	BString passwordText = password != NULL ? password : "";

	BString connectionPath;
	status = _FindWifiConnection(interface, ssid, connectionPath);
	if (status != B_OK && status != B_ENTRY_NOT_FOUND)
		return status;

	if (connectionPath.Length() > 0) {
		if (secured && passwordText.Length() > 0) {
			GError* error = NULL;
			GVariant* reply = _Call(connectionPath.String(),
				kConnectionInterface, "GetSettings", NULL,
				G_VARIANT_TYPE("(a{sa{sv}})"), 5000, &error);
			if (reply == NULL) {
				_SetError(error,
					"Cannot read the wireless connection settings");
				return B_ERROR;
			}
			GVariant* allSettings = g_variant_get_child_value(reply, 0);
			g_variant_unref(reply);
			GVariant* updated = UpdateWifiSecurity(allSettings, ssid,
				passwordText.String());
			g_variant_unref(allSettings);

			GVariant* updateReply = _Call(connectionPath.String(),
				kConnectionInterface, "Update",
				g_variant_new("(@a{sa{sv}})", updated),
				G_VARIANT_TYPE("()"), 10000, &error);
			if (updateReply == NULL) {
				_SetError(error,
					"Cannot change the wireless connection settings");
				return B_ERROR;
			}
			g_variant_unref(updateReply);
		}

		GError* error = NULL;
		GVariant* activateReply = _Call(kNetworkManagerPath,
			kNetworkManagerInterface, "ActivateConnection",
			g_variant_new("(ooo)", connectionPath.String(),
				devicePath.String(), "/"),
			G_VARIANT_TYPE("(o)"), 15000, &error);
		if (activateReply == NULL) {
			_SetError(error, "Cannot activate the wireless network");
			return B_ERROR;
		}
		g_variant_unref(activateReply);
		return B_OK;
	}

	if (secured && passwordText.Length() == 0) {
		_SetLastError("Enter the network password");
		return B_BAD_VALUE;
	}

	GVariant* settings = BuildWifiConnectionSettings(interface, ssid,
		secured, passwordText.String());
	GError* error = NULL;
	GVariant* reply = _Call(kNetworkManagerPath, kNetworkManagerInterface,
		"AddAndActivateConnection",
		g_variant_new("(@a{sa{sv}}oo)", settings, devicePath.String(), "/"),
		G_VARIANT_TYPE("(oo)"), 20000, &error);
	if (reply == NULL) {
		_SetError(error, "Cannot connect to the wireless network");
		return B_ERROR;
	}
	g_variant_unref(reply);
	return B_OK;
}

#endif	// __linux__


NetworkBackend*
CreateNetworkBackend()
{
#ifdef __linux__
	return new NetworkManagerBackend();
#else
	return NULL;
#endif
}
