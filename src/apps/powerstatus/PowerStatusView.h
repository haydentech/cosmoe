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
 * Cosmoe port: uses the Linux sysfs battery backend instead of the Haiku
 * ACPI/APM driver interfaces.
 */
#ifndef POWER_STATUS_VIEW_H
#define POWER_STATUS_VIEW_H


#include <View.h>

#include "BatteryBackend.h"


class BFile;
class BMessageRunner;


class PowerStatusReplicant : public BView {
public:
							PowerStatusReplicant(BRect frame,
								int32 resizingMode, bool inDeskbar);
							PowerStatusReplicant(BMessage* archive);
virtual						~PowerStatusReplicant();

static	PowerStatusReplicant* Instantiate(BMessage* archive);
virtual	status_t			Archive(BMessage* archive, bool deep = true) const;

virtual	void				AttachedToWindow();
virtual	void				DetachedFromWindow();
virtual	void				MessageReceived(BMessage* message);
virtual	void				MouseDown(BPoint where);
virtual	void				Draw(BRect updateRect);

private:
			void				_Init();
			void				_LoadSettings();
			void				_SaveSettings();
			status_t			_GetSettings(BFile& file, int mode);
			void				_FromMessage(const BMessage* archive);
			status_t			_ToMessage(BMessage* archive) const;

			void				_Update(bool force = false,
									bool notify = true);
			void				_GetBatteryInfo(battery_info* info);
			void				_SetLabel(char* buffer, size_t size) const;
			void				_DrawBattery(BView* view, BRect rect);
			void				_ShowBatteryInfo();
			void				_AboutRequested();
			void				_Quit();

private:
			BatteryBackend*		fBackend;
			BMessageRunner*		fUpdateRunner;

			bool				fShowLabel;
			bool				fShowTime;
			bool				fShowStatusIcon;
			bool				fInDeskbar;

			battery_info		fBatteryInfo;

			double				fPercent;
			time_t				fTimeLeft;
			bool				fHasBattery;
			bool				fHasNotifiedLowBattery;
};


#endif	// POWER_STATUS_VIEW_H
