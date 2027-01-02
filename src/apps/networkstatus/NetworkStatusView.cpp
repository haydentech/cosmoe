/*
 * Copyright 2006-2026, Haiku, Inc. All rights reserved.
 * Distributed under the terms of the MIT License.
 *
 * Authors:
 *		Dario Casalinuovo
 *		Axel Dörfler, axeld@pinc-software.de
 *		Rene Gollent, rene@gollent.com
 *		Hugo Santos, hugosantos@gmail.com
 *
 * Cosmoe port: uses the host network interfaces through libbnetapi.
 */

#include "NetworkStatusView.h"

#include <net/if.h>

#include <algorithm>
#include <new>
#include <set>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <AboutWindow.h>
#include <Alert.h>
#include <Application.h>
#include <Bitmap.h>
#include <Catalog.h>
#include <Deskbar.h>
#include <File.h>
#include <IconUtils.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <NetworkDevice.h>
#include <NetworkRoster.h>
#include <NetworkNotifications.h>
#include <PopUpMenu.h>
#include <Resources.h>
#include <Roster.h>
#include <SeparatorItem.h>
#include <String.h>

#include "NetworkStatus.h"
#include "NetworkStatusIcons.h"


#undef B_TRANSLATION_CONTEXT
#define B_TRANSLATION_CONTEXT "NetworkStatusView"


static const char* kStatusDescriptions[] = {
	B_TRANSLATE("Unknown"),
	B_TRANSLATE("No link"),
	B_TRANSLATE("No configuration"),
	B_TRANSLATE("Configuring"),
	B_TRANSLATE("Connected")
};

extern "C" _EXPORT BView* instantiate_deskbar_item(float maxWidth,
	float maxHeight);


const uint32 kMsgShowConfiguration = 'shcf';
const uint32 kMsgOpenNetworkPreferences = 'onwp';
const uint32 kMsgUpdate = 'updt';

const uint32 kMinIconWidth = 16;
const uint32 kMinIconHeight = 16;


NetworkStatusView::NetworkStatusView(BRect frame, int32 resizingMode,
	bool inDeskbar)
	:
	BView(frame, kDeskbarItemName, resizingMode,
		B_WILL_DRAW | B_TRANSPARENT_BACKGROUND | B_FRAME_EVENTS),
	fInDeskbar(inDeskbar),
	fUpdateRunner(NULL)
{
	_Init();
}


NetworkStatusView::NetworkStatusView(BMessage* archive)
	:
	BView(archive),
	fInDeskbar(false),
	fUpdateRunner(NULL)
{
	app_info info;
	if (be_app != NULL && be_app->GetAppInfo(&info) == B_OK
		&& !strcasecmp(info.signature, "application/x-vnd.Be-TSKB"))
		fInDeskbar = true;

	_Init();
}


NetworkStatusView::~NetworkStatusView()
{
	for (int i = 0; i < kStatusCount; i++)
		delete fTrayIcons[i];
}


void
NetworkStatusView::_Init()
{
	for (int i = 0; i < kStatusCount; i++)
		fTrayIcons[i] = NULL;

	_UpdateBitmaps();
}


void
NetworkStatusView::_UpdateBitmaps()
{
	for (int i = 0; i < kStatusCount; i++) {
		delete fTrayIcons[i];
		fTrayIcons[i] = NULL;
	}

	image_info info;
	if (our_image(info) != B_OK)
		return;

	BFile file(info.name, B_READ_ONLY);
	if (file.InitCheck() < B_OK)
		return;

	BResources resources(&file);

	for (int i = 0; i < kStatusCount; i++) {
		size_t size;
		const void* data = resources.LoadResource(B_VECTOR_ICON_TYPE,
			kNetworkStatusNoDevice + i, &size);
		if (data == NULL)
			continue;

		BBitmap* trayIcon = new BBitmap(Bounds(), B_RGBA32);
		if (trayIcon->InitCheck() == B_OK
			&& BIconUtils::GetVectorIcon((const uint8*)data, size,
				trayIcon) == B_OK) {
			fTrayIcons[i] = trayIcon;
		} else
			delete trayIcon;
	}
}


void
NetworkStatusView::_Quit()
{
	if (fInDeskbar) {
		BDeskbar deskbar;
		deskbar.RemoveItem(kDeskbarItemName);
	} else if (be_app != NULL)
		be_app->PostMessage(B_QUIT_REQUESTED);
}


NetworkStatusView*
NetworkStatusView::Instantiate(BMessage* archive)
{
	if (!validate_instantiation(archive, "NetworkStatusView"))
		return NULL;

	return new(std::nothrow) NetworkStatusView(archive);
}


status_t
NetworkStatusView::Archive(BMessage* archive, bool deep) const
{
	status_t status = BView::Archive(archive, deep);
	if (status == B_OK)
		status = archive->AddString("add_on", kSignature);
	if (status == B_OK)
		status = archive->AddString("class", "NetworkStatusView");

	return status;
}


void
NetworkStatusView::AttachedToWindow()
{
	BView::AttachedToWindow();

	AdoptParentColors();
	SetViewColor(B_TRANSPARENT_COLOR);
	SetDrawingMode(B_OP_OVER);

	if (fTrayIcons[0] == NULL)
		_UpdateBitmaps();

	start_watching_network(
		B_WATCH_NETWORK_INTERFACE_CHANGES | B_WATCH_NETWORK_LINK_CHANGES,
		this);

	if (fUpdateRunner == NULL) {
		fUpdateRunner = new BMessageRunner(BMessenger(this),
			new BMessage(kMsgUpdate), 3000000);
	}

	_Update(true);
}


void
NetworkStatusView::DetachedFromWindow()
{
	delete fUpdateRunner;
	fUpdateRunner = NULL;

	stop_watching_network(this);

	BView::DetachedFromWindow();
}


void
NetworkStatusView::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case B_NETWORK_MONITOR:
		case kMsgUpdate:
			_Update();
			break;

		case kMsgShowConfiguration:
			_ShowConfiguration(message);
			break;

		case kMsgOpenNetworkPreferences:
			_OpenNetworksPreferences();
			break;

		case B_ABOUT_REQUESTED:
			_AboutRequested();
			break;

		case B_QUIT_REQUESTED:
			_Quit();
			break;

		default:
			BView::MessageReceived(message);
			break;
	}
}


void
NetworkStatusView::FrameResized(float width, float height)
{
	_UpdateBitmaps();
	Invalidate();
}


void
NetworkStatusView::Draw(BRect updateRect)
{
	int32 status = kStatusUnknown;
	for (std::map<BString, int32>::const_iterator it
			= fInterfaceStatuses.begin();
			it != fInterfaceStatuses.end(); ++it) {
		if (it->second > status)
			status = it->second;
	}

	if (fTrayIcons[status] == NULL)
		return;

	SetDrawingMode(B_OP_ALPHA);
	DrawBitmap(fTrayIcons[status]);
	SetDrawingMode(B_OP_COPY);
}


void
NetworkStatusView::_ShowConfiguration(BMessage* message)
{
	const char* name;
	if (message->FindString("interface", &name) != B_OK)
		return;

	BNetworkInterface networkInterface(name);
	if (!networkInterface.Exists())
		return;

	BString text(B_TRANSLATE("%ifaceName information:\n"));
	text.ReplaceFirst("%ifaceName", name);

	int32 numAddrs = networkInterface.CountAddresses();
	for (int32 i = 0; i < numAddrs; i++) {
		BNetworkInterfaceAddress address;
		networkInterface.GetAddressAt(i, address);
		switch (address.Address().Family()) {
			case AF_INET:
				text << "\n" << B_TRANSLATE("IPv4 address:") << " "
					<< address.Address().ToString()
					<< "\n" << B_TRANSLATE("Broadcast:") << " "
					<< address.Broadcast().ToString()
					<< "\n" << B_TRANSLATE("Netmask:") << " "
					<< address.Mask().ToString()
					<< "\n";
				break;
			case AF_INET6:
				text << "\n" << B_TRANSLATE("IPv6 address:") << " "
					<< address.Address().ToString()
					<< "/" << address.Mask().PrefixLength()
					<< "\n";
				break;
			default:
				break;
		}
	}

	BAlert* alert = new BAlert(name, text.String(), B_TRANSLATE("OK"));
	alert->SetFlags(alert->Flags() | B_CLOSE_ON_ESCAPE);
	alert->Go(NULL);
}


void
NetworkStatusView::MouseDown(BPoint point)
{
	BPopUpMenu* menu = new BPopUpMenu(B_EMPTY_STRING, false, false);
	menu->SetAsyncAutoDestruct(true);
	menu->SetFont(be_plain_font);

	// add action menu items
	menu->AddItem(new BMenuItem(B_TRANSLATE(
		"Open network preferences" B_UTF8_ELLIPSIS),
		new BMessage(kMsgOpenNetworkPreferences)));

	if (fInDeskbar) {
		menu->AddItem(new BMenuItem(B_TRANSLATE("Quit"),
			new BMessage(B_QUIT_REQUESTED)));
	}

	// Add interfaces to top of menu
	if (!fInterfaceStatuses.empty()) {
		int32 wiredCount = 0;
		for (std::map<BString, int32>::const_iterator it
				= fInterfaceStatuses.begin();
				it != fInterfaceStatuses.end(); ++it) {
			const BString& name = it->first;

			BString label = name;
			label += ": ";
			label += kStatusDescriptions[
				_DetermineInterfaceStatus(BNetworkInterface(name))];

			BMessage* info = new BMessage(kMsgShowConfiguration);
			info->AddString("interface", name.String());
			menu->AddItem(new BMenuItem(label.String(), info), wiredCount);
			wiredCount++;
		}

		// add separator item between interfaces and actions
		if (wiredCount > 0)
			menu->AddItem(new BSeparatorItem(), wiredCount);
	}

	menu->SetTargetForItems(this);

	ConvertToScreen(&point);
	menu->Go(point, true, true, true);
}


void
NetworkStatusView::_AboutRequested()
{
	BAboutWindow* window = new BAboutWindow("NetworkStatus", kSignature);

	const char* authors[] = {
		"Axel Dörfler",
		"Hugo Santos",
		NULL
	};

	window->AddCopyright(2007, "Haiku, Inc.");
	window->AddAuthors(authors);

	window->Show();
}


int32
NetworkStatusView::_DetermineInterfaceStatus(
	const BNetworkInterface& interface)
{
	uint32 flags = interface.Flags();

	if ((flags & IFF_UP) == 0 || !interface.HasLink())
		return kStatusNoLink;
	if (interface.CountAddresses() == 0)
		return kStatusLinkNoConfig;

	return kStatusReady;
}


void
NetworkStatusView::_Update(bool force)
{
	BNetworkRoster& roster = BNetworkRoster::Default();
	BNetworkInterface interface;
	uint32 cookie = 0;
	std::set<BString> currentInterfaces;

	while (roster.GetNextInterface(&cookie, interface) == B_OK) {
		if ((interface.Flags() & IFF_LOOPBACK) != 0)
			continue;

		currentInterfaces.insert((BString)interface.Name());
		int32 oldStatus = kStatusUnknown;
		std::map<BString, int32>::iterator found
			= fInterfaceStatuses.find(interface.Name());
		if (found != fInterfaceStatuses.end())
			oldStatus = found->second;

		int32 status = _DetermineInterfaceStatus(interface);
		if (force || oldStatus != status)
			Invalidate();
		fInterfaceStatuses[interface.Name()] = status;
	}

	// Remove interfaces that are gone.
	std::map<BString, int32>::iterator it = fInterfaceStatuses.begin();
	while (it != fInterfaceStatuses.end()) {
		std::map<BString, int32>::iterator backupIt = it;
		if (currentInterfaces.find(it->first) == currentInterfaces.end()) {
			fInterfaceStatuses.erase(it);
			Invalidate();
		}
		it = ++backupIt;
	}
}


void
NetworkStatusView::_OpenNetworksPreferences()
{
	status_t status = be_roster->Launch("application/x-vnd.Haiku-Network");
	if (status != B_OK && status != B_ALREADY_RUNNING) {
		BString errorMessage(B_TRANSLATE("Launching the network preferences "
			"failed.\n\nError: "));
		errorMessage << strerror(status);
		BAlert* alert = new BAlert("launch error", errorMessage.String(),
			B_TRANSLATE("OK"));
		alert->SetFlags(alert->Flags() | B_CLOSE_ON_ESCAPE);
		alert->Go(NULL);
	}
}


//	#pragma mark -


extern "C" _EXPORT BView*
instantiate_deskbar_item(float maxWidth, float maxHeight)
{
	return new NetworkStatusView(BRect(0, 0, maxHeight - 1, maxHeight - 1),
		B_FOLLOW_LEFT | B_FOLLOW_TOP, true);
}
