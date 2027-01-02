/*
 * Copyright 2006-2026, Haiku, Inc. All Rights Reserved.
 * Distributed under the terms of the MIT License.
 *
 * Authors:
 *		Axel Dörfler, axeld@pinc-software.de
 *		Clemens Zeidler, haiku@Clemens-Zeidler.de
 *		Alexander von Gluck, kallisti5@unixzen.com
 *		Kacper Kasper, kacperkasper@gmail.com
 *
 * Cosmoe port: borderless tray drawing and Linux sysfs battery backend.
 */

#include "PowerStatusView.h"

#include <algorithm>
#include <math.h>
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <AboutWindow.h>
#include <Alert.h>
#include <Application.h>
#include <Beep.h>
#include <Catalog.h>
#include <Deskbar.h>
#include <File.h>
#include <FindDirectory.h>
#include <GradientLinear.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <Path.h>
#include <PopUpMenu.h>
#include <Roster.h>
#include <String.h>

#include "PowerStatus.h"


#undef B_TRANSLATION_CONTEXT
#define B_TRANSLATION_CONTEXT "PowerStatus"


extern "C" _EXPORT BView* instantiate_deskbar_item(float maxWidth,
	float maxHeight);

const uint32 kMsgUpdate = 'updt';
const uint32 kMsgToggleLabel = 'tglb';
const uint32 kMsgToggleTime = 'tgtm';
const uint32 kMsgToggleStatusIcon = 'tgsi';
const uint32 kMsgToggleExtInfo = 'texi';

const double kLowBatteryPercentage = 0.15;
const double kNoteBatteryPercentage = 0.3;
const double kFullBatteryPercentage = 1.0;

const time_t kLowBatteryTimeLeft = 30 * 60;


PowerStatusReplicant::PowerStatusReplicant(BRect frame, int32 resizingMode,
	bool inDeskbar)
	:
	BView(frame, kDeskbarItemName, resizingMode,
		B_WILL_DRAW | B_TRANSPARENT_BACKGROUND | B_FULL_UPDATE_ON_RESIZE),
	fBackend(NULL),
	fUpdateRunner(NULL),
	fInDeskbar(inDeskbar)
{
	_Init();
	_LoadSettings();
}


PowerStatusReplicant::PowerStatusReplicant(BMessage* archive)
	:
	BView(archive),
	fBackend(NULL),
	fUpdateRunner(NULL),
	fInDeskbar(false)
{
	app_info info;
	if (be_app != NULL && be_app->GetAppInfo(&info) == B_OK
		&& !strcasecmp(info.signature, "application/x-vnd.Be-TSKB"))
		fInDeskbar = true;

	_Init();
	_FromMessage(archive);
	_LoadSettings();
}


PowerStatusReplicant::~PowerStatusReplicant()
{
	_SaveSettings();
	delete fBackend;
}


void
PowerStatusReplicant::_Init()
{
	fShowLabel = false;
	fShowTime = false;
	fShowStatusIcon = true;

	fPercent = 1.0;
	fTimeLeft = 0;
	fHasBattery = false;
	fHasNotifiedLowBattery = false;
	memset(&fBatteryInfo, 0, sizeof(fBatteryInfo));

	add_system_beep_event("Battery critical");
	add_system_beep_event("Battery low");
	add_system_beep_event("Battery charged");
}


PowerStatusReplicant*
PowerStatusReplicant::Instantiate(BMessage* archive)
{
	if (!validate_instantiation(archive, "PowerStatusReplicant"))
		return NULL;

	return new(std::nothrow) PowerStatusReplicant(archive);
}


status_t
PowerStatusReplicant::Archive(BMessage* archive, bool deep) const
{
	status_t status = BView::Archive(archive, deep);
	if (status == B_OK)
		status = _ToMessage(archive);
	if (status == B_OK)
		status = archive->AddString("add_on", kSignature);
	if (status == B_OK)
		status = archive->AddString("class", "PowerStatusReplicant");

	return status;
}


void
PowerStatusReplicant::AttachedToWindow()
{
	BView::AttachedToWindow();

	AdoptParentColors();
	SetViewColor(B_TRANSPARENT_COLOR);
	SetDrawingMode(B_OP_OVER);

	if (fBackend == NULL)
		fBackend = new BatteryBackend();
	fBackend->Connect();

	if (fUpdateRunner == NULL) {
		fUpdateRunner = new BMessageRunner(BMessenger(this),
			new BMessage(kMsgUpdate), 2000000);
	}

	_Update(true, false);
}


void
PowerStatusReplicant::DetachedFromWindow()
{
	delete fUpdateRunner;
	fUpdateRunner = NULL;

	BView::DetachedFromWindow();
}


void
PowerStatusReplicant::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kMsgUpdate:
			_Update();
			break;

		case kMsgToggleLabel:
			if (fShowStatusIcon)
				fShowLabel = !fShowLabel;
			else
				fShowLabel = true;

			_Update(true);
			break;

		case kMsgToggleTime:
			fShowTime = !fShowTime;
			_Update(true);
			break;

		case kMsgToggleStatusIcon:
			if (fShowLabel)
				fShowStatusIcon = !fShowStatusIcon;
			else
				fShowStatusIcon = true;

			_Update(true);
			break;

		case kMsgToggleExtInfo:
			_ShowBatteryInfo();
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
PowerStatusReplicant::MouseDown(BPoint where)
{
	uint32 buttons = 0;
	if (Window() != NULL && Window()->CurrentMessage() != NULL) {
		Window()->CurrentMessage()->FindInt32("buttons",
			(int32*)&buttons);
	}

	if ((buttons & B_TERTIARY_MOUSE_BUTTON) != 0) {
		_ShowBatteryInfo();
		return;
	}

	BPopUpMenu* menu = new BPopUpMenu(B_EMPTY_STRING, false, false);
	menu->SetFont(be_plain_font);

	BMenuItem* item;
	menu->AddItem(item = new BMenuItem(B_TRANSLATE("Show text label"),
		new BMessage(kMsgToggleLabel)));
	if (fShowLabel)
		item->SetMarked(true);

	menu->AddItem(item = new BMenuItem(B_TRANSLATE("Show status icon"),
		new BMessage(kMsgToggleStatusIcon)));
	if (fShowStatusIcon)
		item->SetMarked(true);

	menu->AddItem(new BMenuItem(!fShowTime ? B_TRANSLATE("Show time")
		: B_TRANSLATE("Show percent"), new BMessage(kMsgToggleTime)));

	menu->AddSeparatorItem();
	menu->AddItem(new BMenuItem(B_TRANSLATE("Battery info" B_UTF8_ELLIPSIS),
		new BMessage(kMsgToggleExtInfo)));

	menu->AddSeparatorItem();
	menu->AddItem(new BMenuItem(B_TRANSLATE("About" B_UTF8_ELLIPSIS),
		new BMessage(B_ABOUT_REQUESTED)));
	menu->AddItem(new BMenuItem(B_TRANSLATE("Quit"),
		new BMessage(B_QUIT_REQUESTED)));
	menu->SetTargetForItems(this);

	ConvertToScreen(&where);
	menu->Go(where, true, false, true);
}


void
PowerStatusReplicant::_DrawBattery(BView* view, BRect rect)
{
	BRect lightningRect = rect;
	BRect pauseRect = rect;
	float margin = floorf((rect.Height() + 1) / 4.5f);
	rect.top += margin;
	rect.bottom -= margin;

	rect.InsetBy(2, 0);

	float left = rect.left;
	rect.left += rect.Width() / 11;
	lightningRect.left = rect.left;
	lightningRect.InsetBy(0.0f, rect.Height() * 0.25f);
	pauseRect.left = rect.left;
	pauseRect.InsetBy(rect.Width() * 0.1f, rect.Height() * 0.4f);

	if (view->LowColor().IsLight())
		view->SetHighColor(0, 0, 0);
	else
		view->SetHighColor(128, 128, 128);

	float gap = 1;
	if (rect.Height() > 8) {
		gap = fmaxf(1.0f, floorf((rect.left - left) / 2));

		// left
		view->FillRect(BRect(rect.left, rect.top, rect.left + gap - 1,
			rect.bottom));
		// right
		view->FillRect(BRect(rect.right - gap + 1, rect.top, rect.right,
			rect.bottom));
		// top
		view->FillRect(BRect(rect.left + gap, rect.top, rect.right - gap,
			rect.top + gap - 1));
		// bottom
		view->FillRect(BRect(rect.left + gap, rect.bottom + 1 - gap,
			rect.right - gap, rect.bottom));
	} else
		view->StrokeRect(rect);

	view->FillRect(BRect(left, floorf(rect.top + rect.Height() / 4) + 1,
		rect.left - 1, floorf(rect.bottom - rect.Height() / 4)));

	double percent = fPercent;
	if (percent > 1.0)
		percent = 1.0;
	else if (percent < 0.0 || !fHasBattery)
		percent = 0.0;

	rect.InsetBy(gap, gap);

	if (fHasBattery) {
		// draw unfilled area
		rgb_color unfilledColor = make_color(0x4c, 0x4c, 0x4c);
		if (view->LowColor().IsDark())
			unfilledColor = make_color(0xb4, 0xb4, 0xb4);

		BRect unfilled = rect;
		if (percent > 0.0)
			unfilled.right = unfilled.left + unfilled.Width() * (1 - percent);

		view->SetHighColor(unfilledColor);
		view->FillRect(unfilled);

		if (percent > 0.0) {
			// draw filled area
			rgb_color fillColor = make_color(20, 180, 0);
			if (percent <= kLowBatteryPercentage) {
				fillColor.set_to(180, 0, 0);
			} else if (percent <= kNoteBatteryPercentage) {
				fillColor.set_to(200, 140, 0);
			} else if ((fBatteryInfo.state & ~BATTERY_NOT_CHARGING) == 0) {
				// When a battery is not in use at all, draw it in blue.
				fillColor.set_to(50, 150, 255, 255);
			}

			BRect fill = rect;
			fill.left += fill.Width() * (1 - percent);

			// draw bevel
			rgb_color bevelLightColor = tint_color(fillColor, 0.2);
			rgb_color bevelShadowColor = tint_color(fillColor, 1.08);

			view->BeginLineArray(4);
			view->AddLine(BPoint(fill.left, fill.bottom),
				BPoint(fill.left, fill.top), bevelLightColor);
			view->AddLine(BPoint(fill.left, fill.top),
				BPoint(fill.right, fill.top), bevelLightColor);
			view->AddLine(BPoint(fill.right, fill.top),
				BPoint(fill.right, fill.bottom), bevelShadowColor);
			view->AddLine(BPoint(fill.left, fill.bottom),
				BPoint(fill.right, fill.bottom), bevelShadowColor);
			view->EndLineArray();

			fill.InsetBy(1, 1);

			// draw gradient
			float topTint = 0.49;
			float middleTint1 = 0.62;
			float middleTint2 = 0.76;
			float bottomTint = 0.90;

			BGradientLinear gradient;
			gradient.AddColor(tint_color(fillColor, topTint), 0);
			gradient.AddColor(tint_color(fillColor, middleTint1), 132);
			gradient.AddColor(tint_color(fillColor, middleTint2), 136);
			gradient.AddColor(tint_color(fillColor, bottomTint), 255);
			gradient.SetStart(fill.LeftTop());
			gradient.SetEnd(fill.LeftBottom());

			view->FillRect(fill, gradient);
		}
	}

	if ((fBatteryInfo.state & BATTERY_CHARGING) != 0) {
		// When charging, draw a lightning symbol over the battery.
		view->SetHighColor(255, 255, 0, 180);
		view->SetDrawingMode(B_OP_ALPHA);

		static const BPoint points[] = {
			BPoint(3, 14),
			BPoint(10, 6),
			BPoint(10, 8),
			BPoint(17, 3),
			BPoint(9, 12),
			BPoint(9, 10)
		};
		view->FillPolygon(points, 6, lightningRect);

		view->SetDrawingMode(B_OP_OVER);
	} else if ((fBatteryInfo.state & BATTERY_CRITICAL_STATE) != 0) {
		// When a battery is damaged or missing, draw an X over it
		view->SetHighColor(200, 0, 0, 96);
		view->SetDrawingMode(B_OP_ALPHA);

		static const BPoint points[] = {
			BPoint(1, 1),
			BPoint(1, 2),
			BPoint(20, 6),
			BPoint(22, 6),
			BPoint(22, 5),
			BPoint(3, 1),

			BPoint(20, 1),
			BPoint(1, 5),
			BPoint(1, 6),
			BPoint(3, 6),
			BPoint(22, 2),
			BPoint(22, 1)
		};
		view->FillPolygon(points, 12, lightningRect);

		view->SetDrawingMode(B_OP_OVER);
	}

	view->SetHighColor(0, 0, 0);
}


void
PowerStatusReplicant::_SetLabel(char* buffer, size_t bufferLength) const
{
	if (bufferLength < 1)
		return;

	buffer[0] = '\0';

	if (!fShowLabel)
		return;

	const char* open = "";
	const char* close = "";
	if ((fBatteryInfo.state & BATTERY_DISCHARGING) == 0) {
		// surround the percentage with () if the battery is not discharging
		open = "(";
		close = ")";
	}

	if (!fShowTime && fPercent >= 0) {
		snprintf(buffer, bufferLength, "%s%d%%%s", open,
			(int32)(fPercent * 100), close);
	} else if (fShowTime && fTimeLeft >= 0) {
		snprintf(buffer, bufferLength, "%s%ld:%02ld%s", open,
			(long)(fTimeLeft / 3600), (long)((fTimeLeft / 60) % 60), close);
	}
}


void
PowerStatusReplicant::Draw(BRect updateRect)
{
	BRect rect(Bounds());

	font_height fontHeight;
	GetFontHeight(&fontHeight);
	float baseLine = ceilf(fontHeight.ascent);

	char text[64];
	_SetLabel(text, sizeof(text));

	float textHeight = ceilf(fontHeight.descent + fontHeight.ascent);
	float textWidth = StringWidth(text);
	bool showLabel = fShowLabel && text[0];

	BRect iconRect;
	if (fShowStatusIcon) {
		iconRect = rect;
		if (showLabel)
			iconRect.right -= textWidth + 2;

		_DrawBattery(this, iconRect);
	}

	if (showLabel) {
		SetDrawingMode(B_OP_OVER);
		if (LowColor().IsLight())
			SetHighColor(0, 0, 0);
		else
			SetHighColor(255, 255, 255);

		BPoint point(0, baseLine);
		if (iconRect.IsValid()) {
			point.x = rect.left + iconRect.Width() + 2;
			point.y += (iconRect.Height() - textHeight) / 2;
		} else {
			point.x = rect.left + (rect.Width() - textWidth) / 2;
			point.y += (rect.Height() - textHeight) / 2;
		}
		DrawString(text, point);
	}
}


void
PowerStatusReplicant::_GetBatteryInfo(battery_info* batteryInfo)
{
	memset(batteryInfo, 0, sizeof(battery_info));

	if (fBackend == NULL || fBackend->GetBatteryCount() == 0)
		return;

	if (fBackend->GetBatteryCount() == 1) {
		fBackend->GetBatteryInfo(0, batteryInfo);
		return;
	}

	bool first = true;
	battery_info firstInfo;
	memset(&firstInfo, 0, sizeof(firstInfo));

	for (int32 i = 0; i < fBackend->GetBatteryCount(); i++) {
		battery_info info;
		if (fBackend->GetBatteryInfo(i, &info) != B_OK
			|| info.full_capacity <= 0)
			continue;

		if (first) {
			*batteryInfo = info;
			firstInfo = info;
			first = false;
		} else {
			if ((batteryInfo->state & BATTERY_CRITICAL_STATE) == 0)
				batteryInfo->state |= info.state;
			batteryInfo->capacity += info.capacity;
			batteryInfo->full_capacity += info.full_capacity;
			batteryInfo->current_rate += info.current_rate;
		}
	}

	if (first)
		return;

	if (batteryInfo->current_rate > 0) {
		if ((batteryInfo->state & BATTERY_CHARGING) != 0) {
			batteryInfo->time_left = 3600 * (batteryInfo->full_capacity
				- batteryInfo->capacity) / batteryInfo->current_rate;
		} else {
			batteryInfo->time_left = 3600 * batteryInfo->capacity
				/ batteryInfo->current_rate;
		}
	} else
		batteryInfo->time_left = firstInfo.time_left;
}


void
PowerStatusReplicant::_Update(bool force, bool notify)
{
	double previousPercent = fPercent;
	time_t previousTimeLeft = fTimeLeft;
	bool wasCharging = (fBatteryInfo.state & BATTERY_CHARGING);
	bool hadBattery = fHasBattery;

	_GetBatteryInfo(&fBatteryInfo);
	fHasBattery = fBatteryInfo.full_capacity > 0
		&& fBatteryInfo.state != BATTERY_CRITICAL_STATE;

	if (fBatteryInfo.full_capacity > 0 && fHasBattery) {
		fPercent = (double)fBatteryInfo.capacity
			/ fBatteryInfo.full_capacity;
		fTimeLeft = fBatteryInfo.time_left;
	} else {
		fPercent = 0.0;
		fTimeLeft = -1;
	}

	if (fHasBattery && (fPercent <= 0 || fPercent > 1.0)) {
		// Ignore this probe -- it returned invalid values
		fPercent = previousPercent;
		fTimeLeft = previousTimeLeft;
		fHasBattery = hadBattery;

		if (!force)
			return;
	}

	if (fInDeskbar) {
		// make sure the tray icon is (just) large enough
		float width = fShowStatusIcon ? floorf(Bounds().Height() * 1.15f) : 0;

		if (fShowLabel) {
			char text[64];
			_SetLabel(text, sizeof(text));
			if (text[0])
				width += ceilf(StringWidth(text)) + 2;
		}
		if (width < 8) {
			// make sure we're not going away completely
			width = 8;
		}

		if (width != Bounds().Width()) {
			ResizeTo(width, Bounds().Height());

			// inform Deskbar that it needs to realign its replicants
			BWindow* window = Window();
			if (window != NULL) {
				BView* view = window->FindView("Status");
				if (view != NULL) {
					BMessenger target((BHandler*)view);
					BMessage realignReplicants('Algn');
					target.SendMessage(&realignReplicants);
				}
			}
		}
	}

	if (force || wasCharging != (fBatteryInfo.state & BATTERY_CHARGING)
		|| (fShowTime && fTimeLeft != previousTimeLeft)
		|| (!fShowTime && fPercent != previousPercent)) {
		Invalidate();
	}

	if (fPercent > kLowBatteryPercentage && fTimeLeft > kLowBatteryTimeLeft)
		fHasNotifiedLowBattery = false;

	bool justTurnedLowBattery = (previousPercent > kLowBatteryPercentage
			&& fPercent <= kLowBatteryPercentage)
		|| (fTimeLeft <= kLowBatteryTimeLeft
			&& previousTimeLeft > kLowBatteryTimeLeft);

	if ((fBatteryInfo.state & BATTERY_DISCHARGING) != 0 && notify
		&& fHasBattery && !fHasNotifiedLowBattery
		&& justTurnedLowBattery) {
		system_beep("Battery low");
		fHasNotifiedLowBattery = true;
	}

	if ((fBatteryInfo.state & BATTERY_CHARGING) != 0
		&& fPercent >= kFullBatteryPercentage
		&& previousPercent < kFullBatteryPercentage) {
		system_beep("Battery charged");
	}
}


void
PowerStatusReplicant::_FromMessage(const BMessage* archive)
{
	bool value;
	if (archive->FindBool("show label", &value) == B_OK)
		fShowLabel = value;
	if (archive->FindBool("show icon", &value) == B_OK)
		fShowStatusIcon = value;
	if (archive->FindBool("show time", &value) == B_OK)
		fShowTime = value;

	// In case we have a bad saving and nothing is shown
	if (!fShowLabel && !fShowStatusIcon)
		fShowLabel = true;
}


status_t
PowerStatusReplicant::_ToMessage(BMessage* archive) const
{
	status_t status = archive->AddBool("show label", fShowLabel);
	if (status == B_OK)
		status = archive->AddBool("show icon", fShowStatusIcon);
	if (status == B_OK)
		status = archive->AddBool("show time", fShowTime);

	return status;
}


status_t
PowerStatusReplicant::_GetSettings(BFile& file, int mode)
{
	BPath path;
	status_t status = find_directory(B_USER_SETTINGS_DIRECTORY, &path,
		(mode & O_ACCMODE) != O_RDONLY);
	if (status != B_OK)
		return status;

	path.Append("PowerStatus settings");

	return file.SetTo(path.Path(), mode);
}


void
PowerStatusReplicant::_LoadSettings()
{
	BFile file;
	if (_GetSettings(file, B_READ_ONLY) != B_OK)
		return;

	BMessage settings;
	if (settings.Unflatten(&file) < B_OK)
		return;

	_FromMessage(&settings);
}


void
PowerStatusReplicant::_SaveSettings()
{
	BFile file;
	if (_GetSettings(file, B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE)
			!= B_OK)
		return;

	BMessage settings('pwst');
	_ToMessage(&settings);

	ssize_t size = 0;
	settings.Flatten(&file, &size);
}


void
PowerStatusReplicant::_ShowBatteryInfo()
{
	BString text;
	text = B_TRANSLATE("PowerStatus");

	if (fBackend == NULL || fBackend->GetBatteryCount() == 0) {
		text << "\n\n" << B_TRANSLATE("No battery detected.");
	} else {
		for (int32 i = 0; i < fBackend->GetBatteryCount(); i++) {
			battery_info info;
			battery_extended_info extended;
			fBackend->GetBatteryInfo(i, &info);
			fBackend->GetExtendedBatteryInfo(i, &extended);

			char line[256];
			text << "\n\n";
			if (extended.model[0] != '\0') {
				text << extended.model;
				if (extended.manufacturer[0] != '\0')
					text << " (" << extended.manufacturer << ")";
				text << "\n";
			} else
				text << extended.name << "\n";

			snprintf(line, sizeof(line), "%s: %d%%\n",
				B_TRANSLATE("Charge"), (int)info.capacity);
			text << line;

			if (extended.status[0] != '\0') {
				snprintf(line, sizeof(line), "%s: %s\n",
					B_TRANSLATE("Status"), extended.status);
				text << line;
			}

			if (info.time_left >= 0) {
				snprintf(line, sizeof(line), "%s: %ld:%02ld\n",
					B_TRANSLATE("Time left"),
					(long)(info.time_left / 3600),
					(long)((info.time_left / 60) % 60));
				text << line;
			}

			if (extended.technology[0] != '\0') {
				snprintf(line, sizeof(line), "%s: %s\n",
					B_TRANSLATE("Technology"), extended.technology);
				text << line;
			}
			if (extended.serial[0] != '\0') {
				snprintf(line, sizeof(line), "%s: %s\n",
					B_TRANSLATE("Serial number"), extended.serial);
				text << line;
			}
			if (extended.energy_full_design > 0) {
				snprintf(line, sizeof(line), "%s: %.1f Wh\n",
					B_TRANSLATE("Design capacity"),
					extended.energy_full_design / 1000000.0);
				text << line;
			}
			if (extended.energy_full > 0) {
				snprintf(line, sizeof(line), "%s: %.1f Wh\n",
					B_TRANSLATE("Last full charge"),
					extended.energy_full / 1000000.0);
				text << line;
			}
			if (extended.cycle_count > 0) {
				snprintf(line, sizeof(line), "%s: %d\n",
					B_TRANSLATE("Cycle count"), (int)extended.cycle_count);
				text << line;
			}
		}
	}

	BAlert* alert = new BAlert(B_TRANSLATE("Battery info"), text.String(),
		B_TRANSLATE("OK"), NULL, NULL, B_WIDTH_AS_USUAL, B_INFO_ALERT);
	alert->SetFlags(alert->Flags() | B_CLOSE_ON_ESCAPE);
	alert->Go(NULL);
}


void
PowerStatusReplicant::_AboutRequested()
{
	BAboutWindow* window = new BAboutWindow("PowerStatus", kSignature);

	const char* authors[] = {
		"Axel Dörfler",
		"Alexander von Gluck",
		"Clemens Zeidler",
		NULL
	};

	window->AddCopyright(2006, "Haiku, Inc.");
	window->AddAuthors(authors);

	window->Show();
}


void
PowerStatusReplicant::_Quit()
{
	if (fInDeskbar) {
		BDeskbar deskbar;
		deskbar.RemoveItem(kDeskbarItemName);
	} else if (be_app != NULL)
		be_app->PostMessage(B_QUIT_REQUESTED);
}


//	#pragma mark -


extern "C" _EXPORT BView*
instantiate_deskbar_item(float maxWidth, float maxHeight)
{
	return new PowerStatusReplicant(BRect(0, 0, maxWidth - 1, maxHeight - 1),
		B_FOLLOW_TOP, true);
}
