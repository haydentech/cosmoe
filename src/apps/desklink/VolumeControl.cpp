/*
 * Copyright 2003-2026, Haiku. All rights reserved.
 * Distributed under the terms of the MIT license.
 *
 * Authors:
 *		Jérôme Duval
 *		François Revol
 *		Axel Dörfler, axeld@pinc-software.de.
 *		John Scipione, jscipione@gmail.com
 *
 * Cosmoe port: no media server watching and no tooltips. Volume is shown
 * as a percentage instead of dB.
 */

#include "VolumeControl.h"

#include <math.h>
#include <string.h>
#include <stdio.h>

#include <Application.h>
#include <Beep.h>
#include <Catalog.h>
#include <ControlLook.h>
#include <Dragger.h>
#include <InterfaceDefs.h>
#include <Mime.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <Resources.h>

#include "desklink.h"
#include "MixerControl.h"
#include "VolumeWindow.h"


#undef B_TRANSLATION_CONTEXT
#define B_TRANSLATION_CONTEXT "VolumeControl"


static const char* kSpeakerWithCancellationStroke = "\xF0\x9F\x94\x87";
static const char* kSpeakerWithOneSoundWave = "\xF0\x9F\x94\x89";
static const char* kSpeakerWithThreeSoundWaves = "\xF0\x9F\x94\x8A";


VolumeControl::VolumeControl()
	:
	BSlider("VolumeControl", B_TRANSLATE("Volume"),
		new BMessage(kMsgVolumeChanged), 0, 100, B_HORIZONTAL),
	fMixerControl(NULL),
	fOriginalValue(0),
	fSnapping(false),
	fMinSnap(0),
	fMaxSnap(0)
{
	_Init();

	font_height fontHeight;
	GetFontHeight(&fontHeight);
	SetBarThickness(ceilf((fontHeight.ascent + fontHeight.descent) * 0.7));

	BRect rect(Bounds());
	rect.top = rect.bottom - 7;
	rect.left = rect.right - 7;
	BDragger* dragger = new BDragger(rect, this,
		B_FOLLOW_RIGHT | B_FOLLOW_BOTTOM);
	AddChild(dragger);
}


VolumeControl::VolumeControl(BMessage* archive)
	:
	BSlider(archive),
	fMixerControl(NULL),
	fOriginalValue(0),
	fSnapping(false),
	fMinSnap(0),
	fMaxSnap(0)
{
	_Init();

	BMessage message(B_QUIT_REQUESTED);
	archive->SendReply(&message);
}


VolumeControl::~VolumeControl()
{
	delete fMixerControl;
}


status_t
VolumeControl::Archive(BMessage* into, bool deep) const
{
	status_t result = B_ERROR;

	result = BView::Archive(into, deep);
	if (result != B_OK)
		return result;

	result = into->AddString("add_on", kAppSignature);
	if (result != B_OK)
		return result;

	if (fMixerControl != NULL)
		result = into->AddBool("beep", fMixerControl->Beep());

	return result;
}


VolumeControl*
VolumeControl::Instantiate(BMessage* archive)
{
	if (!validate_instantiation(archive, "VolumeControl"))
		return NULL;

	return new VolumeControl(archive);
}


void
VolumeControl::AttachedToWindow()
{
	BSlider::AttachedToWindow();

	if (_IsReplicant()) {
		SetEventMask(0, 0);
		SetDrawingMode(B_OP_ALPHA);
		SetFlags(Flags() | B_TRANSPARENT_BACKGROUND);
		SetViewColor(B_TRANSPARENT_COLOR);
	} else {
		SetEventMask(B_POINTER_EVENTS, B_NO_POINTER_HISTORY);
	}

	_ConnectVolume();
}


void
VolumeControl::DetachedFromWindow()
{
	BSlider::DetachedFromWindow();
}


/*!	Since we have set a mouse event mask, we don't want to forward all
	mouse downs to the slider - instead, we only invoke it, which causes a
	message to our target. Within the VolumeWindow, this will actually
	cause the window to close.
	Also, we need to mask out the dragger in this case, or else dragging
	us will also cause a volume update.
*/
void
VolumeControl::MouseDown(BPoint where)
{
	if (Looper() == NULL || Looper()->CurrentMessage() == NULL)
		return;

	if (BView* dragger = ChildAt(0)) {
		if (!dragger->IsHidden() && dragger->Frame().Contains(where))
			return;
	}

	uint32 buttons;
	if (Looper()->CurrentMessage()->FindInt32("buttons", (int32*)&buttons) != B_OK)
		buttons = 0;

	if (IsEnabled()) {
		if (BRect(B_ORIGIN, BControlLook::ComposeIconSize(B_MINI_ICON))
				.Contains(where)) {
			Looper()->PostMessage(kMsgToggleMute, this);
			return; // do not invoke
		}
	}

	if (!IsEnabled() || !Bounds().Contains(where)) {
		Invoke();
		return;
	}

	BSlider::MouseDown(where);
}


void
VolumeControl::MouseUp(BPoint where)
{
	fSnapping = false;
	BSlider::MouseUp(where);
}


/*!	Override the BSlider functionality to be able to grab the knob when
	it's over the maximum for some pixels.
*/
void
VolumeControl::MouseMoved(BPoint where, uint32 transit,
	const BMessage* dragMessage)
{
	if (!IsTracking()) {
		BSlider::MouseMoved(where, transit, dragMessage);
		return;
	}

	float cursorPosition = Orientation() == B_HORIZONTAL ? where.x : where.y;

	if (fSnapping && cursorPosition >= fMinSnap && cursorPosition <= fMaxSnap) {
		// Don't move the slider, keep the current value for a few
		// more pixels
		return;
	}

	fSnapping = false;

	int32 oldValue = Value();
	int32 newValue = ValueForPoint(where);
	if (oldValue == newValue) {
		BSlider::MouseMoved(where, transit, dragMessage);
		return;
	}

	BSlider::MouseMoved(where, transit, dragMessage);
}


void
VolumeControl::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case B_MOUSE_WHEEL_CHANGED:
		{
			if (fMixerControl == NULL || !fMixerControl->IsConnected())
				return;

			// Even though the volume bar is horizontal, we use the more common
			// vertical mouse wheel change
			float deltaY = 0.0f;
			message->FindFloat("be:wheel_delta_y", &deltaY);
			if (deltaY == 0.0f)
				return;

			int32 currentValue = Value();
			int32 newValue = currentValue - int32(deltaY) * 3;

			if (newValue != currentValue) {
				SetValue(newValue);
				InvokeNotify(ModificationMessage(), B_CONTROL_MODIFIED);
			}
			break;
		}

		case B_QUIT_REQUESTED:
			Window()->MessageReceived(message);
			break;

		case B_WORKSPACE_ACTIVATED:
			if (_IsReplicant())
				Invalidate();
			break;

		case kMsgToggleMute:
			if (fMixerControl == NULL)
				break;

			fMixerControl->SetMuted(!fMixerControl->IsMuted());
			Invalidate();
			break;

		default:
			return BView::MessageReceived(message);
	}
}


status_t
VolumeControl::Invoke(BMessage* message)
{
	if (fMixerControl != NULL) {
		if (fMixerControl->Beep() && fOriginalValue != Value()
			&& message == NULL) {
			beep();
			fOriginalValue = Value();
		}
		fMixerControl->SetVolume((float)Value());
	}

	return BSlider::Invoke(message);
}


void
VolumeControl::DrawBar()
{
	BRect frame = BarFrame();
	BView* view = OffscreenView();

	uint32 flags = be_control_look->Flags(this);
	rgb_color base = LowColor();
	rgb_color rightFillColor;
	rgb_color leftFillColor;

	bool isMuted = false;
	if (fMixerControl != NULL && fMixerControl->IsConnected())
		isMuted = fMixerControl->IsMuted();

	if (isMuted) {
		// draw shades of gray when muted
		rightFillColor = make_color(127, 127, 127, 255); // 50% gray
		leftFillColor = make_color(191, 191, 191, 255); // 75% gray
	} else {
		rightFillColor = make_color(255, 109, 38, 255); // orange
		leftFillColor = make_color(116, 224, 0, 255); // green
	}

	int32 min, max;
	GetLimits(&min, &max);
	float position = (float)min / (min - max);

	be_control_look->DrawSliderBar(view, frame, frame, base, leftFillColor,
		rightFillColor, position, flags, Orientation());
}


void
VolumeControl::DrawText()
{
	BRect bounds(Bounds());
	BView* view = OffscreenView();
	rgb_color base = view->LowColor();
	rgb_color textColor = view->HighColor();
	uint32 flags = be_control_look->Flags(this);

	font_height fontHeight;
	GetFontHeight(&fontHeight);

	float iconWidth = 0.0f;

	bool isMuted = false;
	if (fMixerControl != NULL && fMixerControl->IsConnected())
		isMuted = fMixerControl->IsMuted();

	BString iconString;
	if (isMuted)
		iconString << kSpeakerWithCancellationStroke;
	else if (Value() <= 0)
		iconString << kSpeakerWithOneSoundWave;
	else
		iconString << kSpeakerWithThreeSoundWaves;

	iconWidth = BControlLook::ComposeIconSize(B_MINI_ICON).Width()
		+ be_control_look->DefaultLabelSpacing();
	BPoint labelLoc = BPoint(0, ceilf(fontHeight.ascent));
	be_control_look->DrawLabel(view, iconString, base, flags, labelLoc,
		&textColor);

	if (Label() != NULL) {
		labelLoc = BPoint(iconWidth, ceilf(fontHeight.ascent));
		be_control_look->DrawLabel(view, Label(), base, flags, labelLoc,
			&textColor);
	}

	if (!fText.IsEmpty()) {
		float stringWidth = StringWidth(fText);
		labelLoc = BPoint(bounds.right - stringWidth, ceilf(fontHeight.ascent));
		be_control_look->DrawLabel(view, fText, base, flags, labelLoc,
			&textColor);
	}
}


const char*
VolumeControl::UpdateText() const
{
	if (!IsEnabled())
		return NULL;

	fText.SetToFormat("%" B_PRId32 "%%", Value());
	return fText.String();
}


void
VolumeControl::_ConnectVolume()
{
	const char* errorString = NULL;
	float volume = 0.0f;
	fMixerControl->Connect(&volume, &errorString);

	if (errorString != NULL) {
		SetLabel(errorString);
		SetLimits(0, 100);
	} else {
		SetLabel(B_TRANSLATE("Volume"));
		SetLimits((int32)floorf(fMixerControl->Minimum()),
			(int32)ceilf(fMixerControl->Maximum()));
	}

	SetEnabled(errorString == NULL);

	fOriginalValue = (int32)volume;
	SetValue((int32)volume);
}


float
VolumeControl::_PointForValue(int32 value) const
{
	int32 min, max;
	GetLimits(&min, &max);

	if (Orientation() == B_HORIZONTAL) {
		return ceilf(1.0f * (value - min) / (max - min)
			* (BarFrame().Width() - 2) + BarFrame().left + 1);
	}

	return ceilf(BarFrame().top - 1.0f * (value - min) / (max - min)
		* BarFrame().Height());
}


bool
VolumeControl::_IsReplicant() const
{
	return dynamic_cast<VolumeWindow*>(Window()) == NULL;
}


void
VolumeControl::_Init()
{
	fMixerControl = new MixerControl();
}
