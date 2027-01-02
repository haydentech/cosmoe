/*
 * Copyright 2003-2026, Haiku. All rights reserved.
 * Distributed under the terms of the MIT License.
 *
 * Authors:
 *		Jérôme Duval
 *		François Revol
 *		Marcus Overhagen
 *		Jonas Sundström
 *		Axel Dörfler, axeld@pinc-software.de.
 *		Stephan Aßmus <superstippi@gmx.de>
 *		Puck Meerburg, puck@puckipedia.nl
 *		John Scipione, jscipione@gmail.com
 *
 * Cosmoe port: no media server or tooltip support.
 */

//! Volume control in Deskbar


#include "desklink.h"

#include <algorithm>
#include <new>
#include <stdio.h>

#include <Alert.h>
#include <Bitmap.h>
#include <Catalog.h>
#include <Entry.h>
#include <FindDirectory.h>
#include <IconUtils.h>
#include <MenuItem.h>
#include <Path.h>
#include <PopUpMenu.h>
#include <Resources.h>
#include <Roster.h>
#include <Screen.h>
#include <String.h>
#include <TypeConstants.h>

#include "MixerControl.h"
#include "VolumeControl.h"
#include "VolumeWindow.h"


#undef B_TRANSLATION_CONTEXT
#define B_TRANSLATION_CONTEXT "MediaReplicant"


static const uint32 kMsgOpenSoundSettings = 'osnd';

static const char* kReplicantName = "MediaReplicant";
	// R5 name needed, Media prefs panel removes by name


class MediaReplicant : public BView {
public:
							MediaReplicant(BRect frame, const char* name,
								uint32 resizeMask = B_FOLLOW_ALL,
								uint32 flags = B_WILL_DRAW | B_NAVIGABLE
									| B_PULSE_NEEDED);
							MediaReplicant(BMessage* archive);

virtual						~MediaReplicant();

	// archiving overrides
static	MediaReplicant*		Instantiate(BMessage* data);
virtual	status_t			Archive(BMessage* data, bool deep = true) const;

	// BView overrides
virtual void				AttachedToWindow();
virtual void				MouseDown(BPoint point);
virtual void				Draw(BRect updateRect);
virtual void				MessageReceived(BMessage* message);

private:
			status_t			_LaunchByPath(const char* path);
			status_t			_LaunchBySignature(const char* signature);
			void				_Launch(const char* prettyName,
									const char* signature,
									directory_which base,
									const char* fileName);
			void				_Init();
			BBitmap*			_LoadIcon(BResources& resources,
									const char* name);

			status_t			_DisconnectMixer();
			status_t			_ConnectMixer();

			MixerControl*		fMixerControl;
			BBitmap*			fIcon;
			BBitmap*			fMutedIcon;
};


//	#pragma mark -


MediaReplicant::MediaReplicant(BRect frame, const char* name,
	uint32 resizeMask, uint32 flags)
	:
	BView(frame, name, resizeMask, flags),
	fMixerControl(NULL),
	fIcon(NULL),
	fMutedIcon(NULL)
{
	_Init();
}


MediaReplicant::MediaReplicant(BMessage* message)
	:
	BView(message),
	fMixerControl(NULL),
	fIcon(NULL),
	fMutedIcon(NULL)
{
	_Init();
}


MediaReplicant::~MediaReplicant()
{
	delete fIcon;
	delete fMutedIcon;

	_DisconnectMixer();
}


MediaReplicant*
MediaReplicant::Instantiate(BMessage* data)
{
	if (!validate_instantiation(data, kReplicantName))
		return NULL;

	return new(std::nothrow) MediaReplicant(data);
}


status_t
MediaReplicant::Archive(BMessage* data, bool deep) const
{
	status_t status = BView::Archive(data, deep);
	if (status < B_OK)
		return status;

	return data->AddString("add_on", kAppSignature);
}


void
MediaReplicant::AttachedToWindow()
{
	AdoptParentColors();
	SetDrawingMode(B_OP_OVER);

	_ConnectMixer();

	BView::AttachedToWindow();
}


void
MediaReplicant::Draw(BRect rect)
{
	bool isMuted = false;
	if (fMixerControl != NULL && fMixerControl->IsConnected())
		isMuted = fMixerControl->IsMuted();

	BBitmap* icon = isMuted ? fMutedIcon : fIcon;
	if (icon != NULL)
		DrawBitmap(icon);
}


void
MediaReplicant::MouseDown(BPoint where)
{
	if (Looper() == NULL || Looper()->CurrentMessage() == NULL)
		return;

	uint32 buttons;
	if (Looper()->CurrentMessage()->FindInt32("buttons", (int32*)&buttons) != B_OK)
		buttons = 0;

	BPoint whereScreen;
	if (Looper()->CurrentMessage()->FindPoint("screen_where", &whereScreen) != B_OK)
		whereScreen = ConvertToScreen(where);

	if ((buttons & B_SECONDARY_MOUSE_BUTTON) != 0) {
		BPopUpMenu* menu = new BPopUpMenu("", false, false);
		menu->SetFont(be_plain_font);

		menu->AddItem(new BMenuItem(
			B_TRANSLATE("Sounds preferences" B_UTF8_ELLIPSIS),
			new BMessage(kMsgOpenSoundSettings)));

		menu->AddSeparatorItem();

		BMenuItem* item;

		item = new BMenuItem(B_TRANSLATE("Beep"), new BMessage(kMsgToggleBeep));
		if (fMixerControl != NULL)
			item->SetMarked(fMixerControl->Beep());
		menu->AddItem(item);

		item = new BMenuItem(B_TRANSLATE("Mute"), new BMessage(kMsgToggleMute));
		if (fMixerControl != NULL)
			item->SetMarked(fMixerControl->IsMuted());
		menu->AddItem(item);

		menu->SetTargetForItems(this);
		BRect menuFrame(whereScreen - BPoint(4, 4), whereScreen + BPoint(4, 4));
		menu->Go(whereScreen, true, false, menuFrame, true);
	} else if ((buttons & B_TERTIARY_MOUSE_BUTTON) != 0) {
		if (fMixerControl != NULL) {
			fMixerControl->SetMuted(!fMixerControl->IsMuted());
			Invalidate();
		}
	} else {
		// Click on the icon while the popup is open closes it.
		if (VolumeWindow::Instance() != NULL)
			return;

		const float popupWidth = 300.0f;
		const float popupHeight = 50.0f;

		BRect screenFrame(BScreen(Window()).Frame());
		BPoint topLeft = ConvertToScreen(Bounds().LeftTop());
		BPoint bottomRight = ConvertToScreen(Bounds().RightBottom());
		BRect iconScreen(topLeft, bottomRight);
		BRect barFrame = Window() != NULL ? Window()->Frame() : iconScreen;

		BPoint position;
		bool horizontal
			= barFrame.Width() >= screenFrame.Width() * 0.6f;
		if (horizontal) {
			bool atTop = (barFrame.top + barFrame.bottom) / 2
				< (screenFrame.top + screenFrame.bottom) / 2;
			position.y = atTop ? barFrame.bottom + 2
				: barFrame.top - popupHeight - 2;
			position.x = iconScreen.left
				+ (iconScreen.Width() + 1 - popupWidth) / 2;
		} else {
			bool atLeft = (barFrame.left + barFrame.right) / 2
				< (screenFrame.left + screenFrame.right) / 2;
			position.x = atLeft ? barFrame.right + 2
				: barFrame.left - popupWidth - 2;
			position.y = iconScreen.top;
		}

		position.x = std::max(screenFrame.left + 2,
			std::min(position.x, screenFrame.right - popupWidth - 1));
		position.y = std::max(screenFrame.top + 2,
			std::min(position.y, screenFrame.bottom - popupHeight - 1));

		BRect popupFrame(position.x, position.y,
			position.x + popupWidth - 1, position.y + popupHeight - 1);

		VolumeWindow* window = new VolumeWindow(Window(), popupFrame);
		window->Show();
		window->MoveTo(popupFrame.LeftTop());
	}

	BView::MouseDown(where);
}


void
MediaReplicant::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kMsgOpenSoundSettings:
			_Launch("Sounds Preferences", "application/x-vnd.Haiku-Sounds",
				B_SYSTEM_PREFERENCES_DIRECTORY, "Sounds");
			break;

		case kMsgToggleBeep:
		{
			if (fMixerControl == NULL)
				break;

			BMenuItem* item;
			if (message->FindPointer("source", (void**)&item) != B_OK)
				break;

			if (!item->IsEnabled())
				break;

			item->SetMarked(!item->IsMarked());
			fMixerControl->SetBeep(item->IsMarked());
			break;
		}

		case kMsgToggleMute:
		{
			if (fMixerControl == NULL)
				break;

			BMenuItem* item;
			if (message->FindPointer("source", (void**)&item) != B_OK)
				break;

			if (!item->IsEnabled())
				break;

			item->SetMarked(!item->IsMarked());
			fMixerControl->SetMuted(item->IsMarked());
			Invalidate();
			break;
		}

		case B_MOUSE_WHEEL_CHANGED:
		{
			float deltaY;
			if (message->FindFloat("be:wheel_delta_y", &deltaY) == B_OK
				&& deltaY != 0 && fMixerControl != NULL) {
				fMixerControl->ChangeVolumeBy(deltaY < 0 ? 6 : -6);
				Invalidate();
			}
			break;
		}

		default:
			BView::MessageReceived(message);
			break;
	}
}


status_t
MediaReplicant::_LaunchByPath(const char* path)
{
	entry_ref ref;
	status_t status = get_ref_for_path(path, &ref);
	if (status != B_OK)
		return status;

	status = be_roster->Launch(&ref);
	if (status != B_ALREADY_RUNNING)
		return status;

	// The application runs already, bring it to front

	app_info appInfo;
	status = be_roster->GetAppInfo(&ref, &appInfo);
	if (status != B_OK)
		return status;

	return be_roster->ActivateApp(appInfo.team);
}


status_t
MediaReplicant::_LaunchBySignature(const char* signature)
{
	status_t status = be_roster->Launch(signature);
	if (status != B_ALREADY_RUNNING)
		return status;

	// The application runs already, bring it to front

	app_info appInfo;
	status = be_roster->GetAppInfo(signature, &appInfo);
	if (status != B_OK)
		return status;

	return be_roster->ActivateApp(appInfo.team);
}


void
MediaReplicant::_Launch(const char* prettyName, const char* signature,
	directory_which base, const char* fileName)
{
	BPath path;
	status_t status = find_directory(base, &path);
	if (status == B_OK)
		path.Append(fileName);

	// launch the application
	if (_LaunchBySignature(signature) != B_OK
		&& _LaunchByPath(path.Path()) != B_OK) {
		BString message = B_TRANSLATE("Couldn't launch ");
		message << prettyName;

		BAlert* alert = new BAlert(
			B_TRANSLATE_COMMENT("desklink", "Title of an alert box"),
			message.String(), B_TRANSLATE("OK"));
		alert->SetFlags(alert->Flags() | B_CLOSE_ON_ESCAPE);
		alert->Go();
	}
}


void
MediaReplicant::_Init()
{
	image_info info;
	if (our_image(info) == B_OK) {
		BFile file(info.name, B_READ_ONLY);
		if (file.InitCheck() == B_OK) {
			BResources resources(&file);
			fIcon = _LoadIcon(resources, "SpeakerBox");
			fMutedIcon = _LoadIcon(resources, "SpeakerBoxMuted");
		}
	}
}


BBitmap*
MediaReplicant::_LoadIcon(BResources& resources, const char* name)
{
	size_t size;
	const void* data = resources.LoadResource(B_VECTOR_ICON_TYPE, name, &size);
	if (data == NULL)
		return NULL;

	// Scale tray icon
	BBitmap* icon = new BBitmap(Bounds(), B_RGBA32);
	if (icon->InitCheck() != B_OK
		|| BIconUtils::GetVectorIcon((const uint8*)data, size, icon) != B_OK) {
		delete icon;
		return NULL;
	}

	return icon;
}


status_t
MediaReplicant::_DisconnectMixer()
{
	if (fMixerControl == NULL)
		return B_OK;

	delete fMixerControl;
	fMixerControl = NULL;

	return B_OK;
}


status_t
MediaReplicant::_ConnectMixer()
{
	_DisconnectMixer();

	fMixerControl = new(std::nothrow) MixerControl();
	if (fMixerControl == NULL)
		return B_NO_MEMORY;

	const char* errorString = NULL;
	float volume = 0.0f;
	if (!fMixerControl->Connect(&volume, &errorString)) {
		delete fMixerControl;
		fMixerControl = NULL;
		return B_ERROR;
	}

	return B_OK;
}


//	#pragma mark -


extern "C" BView*
instantiate_deskbar_item(float maxWidth, float maxHeight)
{
	return new MediaReplicant(BRect(0, 0, maxHeight - 1, maxHeight - 1),
		kReplicantName);
}
