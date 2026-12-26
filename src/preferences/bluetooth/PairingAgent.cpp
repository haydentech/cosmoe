/*
 * BlueZ pairing agent for the Cosmoe Bluetooth preflet.
 *
 * The agent registers an org.bluez.Agent1 object on a private system bus
 * connection. BlueZ calls it when a device asks for confirmation, a PIN code
 * or a passkey. The agent sends the request to the UI and waits for the user
 * to answer.
 */


#include "PairingAgent.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

#include "defs.h"


#ifdef __linux__

#include <gio/gio.h>


static const char* const kAgentObjectPath = "/org/cosmoe/Bluetooth/agent";
static const char* const kAgentCapability = "KeyboardDisplay";

static const char kAgentIntrospectionXml[] =
	"<node>"
	"  <interface name='org.bluez.Agent1'>"
	"    <method name='Release'/>"
	"    <method name='RequestPinCode'>"
	"      <arg type='o' name='device' direction='in'/>"
	"      <arg type='s' name='pincode' direction='out'/>"
	"    </method>"
	"    <method name='DisplayPinCode'>"
	"      <arg type='o' name='device' direction='in'/>"
	"      <arg type='s' name='pincode' direction='in'/>"
	"    </method>"
	"    <method name='RequestPasskey'>"
	"      <arg type='o' name='device' direction='in'/>"
	"      <arg type='u' name='passkey' direction='out'/>"
	"    </method>"
	"    <method name='DisplayPasskey'>"
	"      <arg type='o' name='device' direction='in'/>"
	"      <arg type='u' name='passkey' direction='in'/>"
	"      <arg type='q' name='entered' direction='in'/>"
	"    </method>"
	"    <method name='RequestConfirmation'>"
	"      <arg type='o' name='device' direction='in'/>"
	"      <arg type='u' name='passkey' direction='in'/>"
	"    </method>"
	"    <method name='RequestAuthorization'>"
	"      <arg type='o' name='device' direction='in'/>"
	"    </method>"
	"    <method name='AuthorizeService'>"
	"      <arg type='o' name='device' direction='in'/>"
	"      <arg type='s' name='uuid' direction='in'/>"
	"    </method>"
	"    <method name='Cancel'/>"
	"  </interface>"
	"</node>";


struct PendingRequest {
	GDBusMethodInvocation*	invocation;
	int32					kind;
};


struct PairingAgent::Private {
	GMainContext*			context = NULL;
	GMainLoop*				loop = NULL;
	GDBusNodeInfo*			nodeInfo = NULL;
	GDBusConnection*		connection = NULL;
	guint					registrationId = 0;
	std::thread				thread;

	mutable std::mutex		mutex;
	std::condition_variable	condition;

	bool					started = false;
	bool					startFinished = false;
	bool					startOk = false;
	bool					registered = false;
	bool					stopRequested = false;
	BString					startError;

	BMessenger				promptTarget;
	int32					nextRequestId = 1;
	std::map<int32, PendingRequest> pending;
};


static BString
AddressFromDevicePath(const char* path)
{
	BString address;
	if (path == NULL)
		return address;

	const char* marker = strstr(path, "/dev_");
	if (marker == NULL) {
		address = path;
		return address;
	}

	const char* p = marker + 5;
	bool first = true;
	while (isxdigit((unsigned char)p[0]) && isxdigit((unsigned char)p[1])) {
		if (!first)
			address << ":";
		address << p[0] << p[1];
		first = false;
		p += 2;
		if (*p == '_')
			p++;
		else
			break;
	}

	if (address.Length() == 0)
		address = path;
	return address;
}


static void
SetPromptHeader(BMessage& message, int32 id, int32 kind,
	const char* devicePath)
{
	BString address = AddressFromDevicePath(devicePath);
	message.AddInt32("id", id);
	message.AddInt32("kind", kind);
	message.AddString("device", address.String());
	message.AddString("path", devicePath != NULL ? devicePath : "");
}


static bool
SendPromptMessage(PairingAgent::Private* self, BMessage& message)
{
	BMessenger target;
	{
		std::lock_guard<std::mutex> lock(self->mutex);
		target = self->promptTarget;
	}
	if (!target.IsValid())
		return false;
	return target.SendMessage(&message) == B_OK;
}


static int32
AddPendingRequest(PairingAgent::Private* self,
	GDBusMethodInvocation* invocation, int32 kind)
{
	std::lock_guard<std::mutex> lock(self->mutex);
	int32 id = self->nextRequestId++;
	PendingRequest request;
	request.invocation = invocation;
	request.kind = kind;
	self->pending[id] = request;
	return id;
}


static void
RemovePendingAndReject(PairingAgent::Private* self, int32 id,
	GDBusMethodInvocation* invocation)
{
	bool removed = false;
	{
		std::lock_guard<std::mutex> lock(self->mutex);
		std::map<int32, PendingRequest>::iterator it =
			self->pending.find(id);
		if (it != self->pending.end()) {
			self->pending.erase(it);
			removed = true;
		}
	}
	if (removed) {
		g_dbus_method_invocation_return_dbus_error(invocation,
			"org.bluez.Error.Rejected", "No pairing dialog is available");
	}
}


static void
StartPendingPrompt(PairingAgent::Private* self,
	GDBusMethodInvocation* invocation, int32 kind, const char* devicePath,
	BMessage& message)
{
	int32 id = AddPendingRequest(self, invocation, kind);
	SetPromptHeader(message, id, kind, devicePath);
	if (!SendPromptMessage(self, message))
		RemovePendingAndReject(self, id, invocation);
}


static void
ReleaseThreadResources(PairingAgent::Private* self)
{
	if (self->loop != NULL) {
		g_main_loop_unref(self->loop);
		self->loop = NULL;
	}
	if (self->context != NULL) {
		g_main_context_unref(self->context);
		self->context = NULL;
	}
	if (self->nodeInfo != NULL) {
		g_dbus_node_info_unref(self->nodeInfo);
		self->nodeInfo = NULL;
	}
}


static void
RejectAllPending(PairingAgent::Private* self, const char* reason)
{
	std::vector<GDBusMethodInvocation*> invocations;
	{
		std::lock_guard<std::mutex> lock(self->mutex);
		for (std::map<int32, PendingRequest>::iterator it =
				self->pending.begin(); it != self->pending.end(); ++it) {
			invocations.push_back(it->second.invocation);
		}
		self->pending.clear();
	}

	for (size_t i = 0; i < invocations.size(); i++) {
		g_dbus_method_invocation_return_dbus_error(invocations[i],
			"org.bluez.Error.Rejected", reason);
	}
}


static void
CompleteInvocation(GDBusMethodInvocation* invocation, int32 kind,
	bool accepted, const char* value)
{
	if (!accepted) {
		g_dbus_method_invocation_return_dbus_error(invocation,
			"org.bluez.Error.Rejected",
			"The user canceled the pairing request");
		return;
	}

	switch (kind) {
		case kPairingRequestPinCode:
			g_dbus_method_invocation_return_value(invocation,
				g_variant_new("(s)", value != NULL ? value : ""));
			break;

		case kPairingRequestPasskey:
		{
			if (value == NULL || value[0] == '\0') {
				g_dbus_method_invocation_return_dbus_error(invocation,
					"org.bluez.Error.Rejected", "No passkey was entered");
				break;
			}
			guint32 passkey = (guint32)strtoul(value, NULL, 10);
			g_dbus_method_invocation_return_value(invocation,
				g_variant_new("(u)", passkey));
			break;
		}

		default:
			g_dbus_method_invocation_return_value(invocation, NULL);
			break;
	}
}


static void
SendCancelMessage(PairingAgent::Private* self)
{
	BMessage message(kMsgPairingRequest);
	message.AddInt32("id", -1);
	message.AddInt32("kind", kPairingRequestCancel);
	SendPromptMessage(self, message);
}


static void
AgentMethodCall(GDBusConnection* connection, const gchar* sender,
	const gchar* objectPath, const gchar* interfaceName,
	const gchar* methodName, GVariant* parameters,
	GDBusMethodInvocation* invocation, gpointer userData)
{
	PairingAgent::Private* self =
		static_cast<PairingAgent::Private*>(userData);

	if (strcmp(methodName, "Release") == 0) {
		RejectAllPending(self, "The pairing agent was released");
		SendCancelMessage(self);
		g_dbus_method_invocation_return_value(invocation, NULL);
		return;
	}

	if (strcmp(methodName, "Cancel") == 0) {
		RejectAllPending(self, "Pairing was canceled");
		SendCancelMessage(self);
		g_dbus_method_invocation_return_value(invocation, NULL);
		return;
	}

	if (strcmp(methodName, "AuthorizeService") == 0) {
		g_dbus_method_invocation_return_value(invocation, NULL);
		return;
	}

	if (strcmp(methodName, "DisplayPinCode") == 0) {
		gchar* devicePath = NULL;
		gchar* pinCode = NULL;
		g_variant_get(parameters, "(os)", &devicePath, &pinCode);

		BMessage message(kMsgPairingRequest);
		SetPromptHeader(message, -1, kPairingInfoPinCode, devicePath);
		message.AddString("pin", pinCode != NULL ? pinCode : "");
		SendPromptMessage(self, message);

		g_free(devicePath);
		g_free(pinCode);
		g_dbus_method_invocation_return_value(invocation, NULL);
		return;
	}

	if (strcmp(methodName, "DisplayPasskey") == 0) {
		gchar* devicePath = NULL;
		guint32 passkey = 0;
		guint16 entered = 0;
		g_variant_get(parameters, "(ouq)", &devicePath, &passkey, &entered);

		if (entered == 0) {
			BMessage message(kMsgPairingRequest);
			SetPromptHeader(message, -1, kPairingInfoPasskey, devicePath);
			message.AddUInt32("passkey", passkey);
			SendPromptMessage(self, message);
		}

		g_free(devicePath);
		g_dbus_method_invocation_return_value(invocation, NULL);
		return;
	}

	if (strcmp(methodName, "RequestConfirmation") == 0) {
		gchar* devicePath = NULL;
		guint32 passkey = 0;
		g_variant_get(parameters, "(ou)", &devicePath, &passkey);

		BMessage message(kMsgPairingRequest);
		message.AddUInt32("passkey", passkey);
		StartPendingPrompt(self, invocation,
			kPairingRequestConfirmation, devicePath, message);

		g_free(devicePath);
		return;
	}

	if (strcmp(methodName, "RequestAuthorization") == 0) {
		gchar* devicePath = NULL;
		g_variant_get(parameters, "(o)", &devicePath);

		BMessage message(kMsgPairingRequest);
		StartPendingPrompt(self, invocation, kPairingRequestAuthorization,
			devicePath, message);

		g_free(devicePath);
		return;
	}

	if (strcmp(methodName, "RequestPinCode") == 0) {
		gchar* devicePath = NULL;
		g_variant_get(parameters, "(o)", &devicePath);

		BMessage message(kMsgPairingRequest);
		StartPendingPrompt(self, invocation, kPairingRequestPinCode,
			devicePath, message);

		g_free(devicePath);
		return;
	}

	if (strcmp(methodName, "RequestPasskey") == 0) {
		gchar* devicePath = NULL;
		g_variant_get(parameters, "(o)", &devicePath);

		BMessage message(kMsgPairingRequest);
		StartPendingPrompt(self, invocation, kPairingRequestPasskey,
			devicePath, message);

		g_free(devicePath);
		return;
	}

	g_dbus_method_invocation_return_dbus_error(invocation,
		"org.freedesktop.DBus.Error.UnknownMethod",
		"Unknown Bluetooth pairing agent method");
}


static const GDBusInterfaceVTable kAgentVTable = {
	AgentMethodCall,
	NULL,
	NULL,
	{ 0 }
};


static void
AgentThreadMain(PairingAgent::Private* self)
{
	g_main_context_push_thread_default(self->context);

	GError* error = NULL;
	gchar* address = g_dbus_address_get_for_bus_sync(G_BUS_TYPE_SYSTEM,
		NULL, &error);
	if (address == NULL) {
		self->startError = error != NULL
			? error->message : "Cannot get the system bus address";
	} else {
		self->connection = g_dbus_connection_new_for_address_sync(address,
			(GDBusConnectionFlags)(
				G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT
				| G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION),
			NULL, NULL, &error);
		g_free(address);
		if (self->connection == NULL) {
			self->startError = error != NULL
				? error->message : "Cannot connect to the system bus";
		}
	}
	if (error != NULL) {
		g_error_free(error);
		error = NULL;
	}

	bool ok = false;
	if (self->connection != NULL && self->nodeInfo != NULL) {
		self->registrationId = g_dbus_connection_register_object(
			self->connection, kAgentObjectPath,
			self->nodeInfo->interfaces[0], &kAgentVTable, self, NULL,
			&error);
		if (self->registrationId == 0) {
			self->startError = error != NULL
				? error->message : "Cannot register the pairing agent";
		} else {
			GVariant* reply = g_dbus_connection_call_sync(
				self->connection, "org.bluez", "/org/bluez",
				"org.bluez.AgentManager1", "RegisterAgent",
				g_variant_new("(os)", kAgentObjectPath,
					kAgentCapability),
				NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL, &error);
			if (reply == NULL) {
				self->startError = error != NULL
					? error->message
					: "BlueZ did not accept the pairing agent";
			} else {
				g_variant_unref(reply);
				ok = true;
			}
		}
	}
	if (error != NULL)
		g_error_free(error);

	if (ok) {
		// Make this agent the default one so BlueZ sends requests to it.
		GVariant* reply = g_dbus_connection_call_sync(self->connection,
			"org.bluez", "/org/bluez", "org.bluez.AgentManager1",
			"RequestDefaultAgent", g_variant_new("(o)", kAgentObjectPath),
			NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL, NULL);
		if (reply != NULL)
			g_variant_unref(reply);
	}

	{
		std::lock_guard<std::mutex> lock(self->mutex);
		self->startOk = ok;
		self->registered = ok;
		self->startFinished = true;
		if (!ok)
			self->stopRequested = true;
	}
	self->condition.notify_all();

	if (ok) {
		std::unique_lock<std::mutex> lock(self->mutex);
		if (!self->stopRequested) {
			lock.unlock();
			g_main_loop_run(self->loop);
			lock.lock();
		}
	}

	{
		std::lock_guard<std::mutex> lock(self->mutex);
		self->registered = false;
	}

	if (self->registrationId != 0 && self->connection != NULL) {
		g_dbus_connection_unregister_object(self->connection,
			self->registrationId);
		self->registrationId = 0;
	}

	if (ok && self->connection != NULL) {
		GVariant* reply = g_dbus_connection_call_sync(self->connection,
			"org.bluez", "/org/bluez", "org.bluez.AgentManager1",
			"UnregisterAgent", g_variant_new("(o)", kAgentObjectPath),
			NULL, G_DBUS_CALL_FLAGS_NONE, 2000, NULL, NULL);
		if (reply != NULL)
			g_variant_unref(reply);
	}

	if (self->connection != NULL) {
		g_dbus_connection_flush_sync(self->connection, NULL, NULL);
		g_object_unref(self->connection);
		self->connection = NULL;
	}

	g_main_context_pop_thread_default(self->context);
}


PairingAgent::PairingAgent()
	:
	fPrivate(new Private())
{
}


PairingAgent::~PairingAgent()
{
	Stop();
	delete fPrivate;
	fPrivate = NULL;
}


void
PairingAgent::SetPromptTarget(const BMessenger& target)
{
	std::lock_guard<std::mutex> lock(fPrivate->mutex);
	fPrivate->promptTarget = target;
}


status_t
PairingAgent::Start(BString& error)
{
	Private* p = fPrivate;
	std::unique_lock<std::mutex> lock(p->mutex);

	if (p->started && p->startOk && p->registered)
		return B_OK;

	// Wait for and clear a failed previous start.
	if (p->started) {
		std::thread old = std::move(p->thread);
		p->started = false;
		lock.unlock();
		if (old.joinable())
			old.join();
		lock.lock();
		ReleaseThreadResources(p);
	}

	if (p->nodeInfo == NULL) {
		GError* gerror = NULL;
		p->nodeInfo = g_dbus_node_info_new_for_xml(kAgentIntrospectionXml,
			&gerror);
		if (p->nodeInfo == NULL) {
			error = gerror != NULL ? gerror->message
				: "Invalid pairing agent interface";
			if (gerror != NULL)
				g_error_free(gerror);
			return B_ERROR;
		}
	}

	p->context = g_main_context_new();
	p->loop = g_main_loop_new(p->context, FALSE);
	p->startFinished = false;
	p->startOk = false;
	p->registered = false;
	p->stopRequested = false;
	p->startError = "";

	p->thread = std::thread(AgentThreadMain, p);
	p->started = true;
	p->condition.wait(lock, [p] { return p->startFinished; });

	bool ok = p->startOk;
	if (!ok) {
		error = p->startError;
		std::thread failed = std::move(p->thread);
		p->started = false;
		lock.unlock();
		if (failed.joinable())
			failed.join();
		lock.lock();
		ReleaseThreadResources(p);
	}

	return ok ? B_OK : B_ERROR;
}


bool
PairingAgent::IsRunning() const
{
	std::lock_guard<std::mutex> lock(fPrivate->mutex);
	return fPrivate->started && fPrivate->startOk && fPrivate->registered;
}


void
PairingAgent::Stop()
{
	Private* p = fPrivate;
	if (p == NULL)
		return;

	std::thread thread;
	std::vector<GDBusMethodInvocation*> invocations;
	GMainLoop* loop = NULL;
	{
		std::unique_lock<std::mutex> lock(p->mutex);
		p->stopRequested = true;
		for (std::map<int32, PendingRequest>::iterator it =
				p->pending.begin(); it != p->pending.end(); ++it) {
			invocations.push_back(it->second.invocation);
		}
		p->pending.clear();
		loop = p->loop;
		thread = std::move(p->thread);
		p->started = false;
		p->startOk = false;
		lock.unlock();

		for (size_t i = 0; i < invocations.size(); i++) {
			g_dbus_method_invocation_return_dbus_error(invocations[i],
				"org.bluez.Error.Rejected", "The pairing agent stopped");
		}

		if (loop != NULL)
			g_main_loop_quit(loop);
		if (thread.joinable())
			thread.join();

		lock.lock();
		p->registered = false;
		ReleaseThreadResources(p);
	}
}


void
PairingAgent::Respond(int32 requestId, bool accepted, const char* value)
{
	PendingRequest request;
	{
		std::lock_guard<std::mutex> lock(fPrivate->mutex);
		std::map<int32, PendingRequest>::iterator it =
			fPrivate->pending.find(requestId);
		if (it == fPrivate->pending.end())
			return;
		request = it->second;
		fPrivate->pending.erase(it);
	}

	CompleteInvocation(request.invocation, request.kind, accepted, value);
}


#else

struct PairingAgent::Private {
};


PairingAgent::PairingAgent()
	:
	fPrivate(NULL)
{
}


PairingAgent::~PairingAgent()
{
}


void
PairingAgent::SetPromptTarget(const BMessenger& target)
{
}


status_t
PairingAgent::Start(BString& error)
{
	error = "Pairing is not supported on this platform";
	return B_UNSUPPORTED;
}


bool
PairingAgent::IsRunning() const
{
	return false;
}


void
PairingAgent::Respond(int32 requestId, bool accepted, const char* value)
{
}


#endif	// __linux__
