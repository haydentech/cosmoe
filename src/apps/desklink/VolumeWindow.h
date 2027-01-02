/*
 * Copyright 2003-2026, Haiku, Inc. All rights reserved.
 * Distributed under the terms of the MIT license.
 *
 * Authors:
 *		Jérôme Duval
 *		François Revol
 *		Axel Dörfler, axeld@pinc-software.de.
 *		John Scipione, jscipione@gmail.com
 *
 * Cosmoe port: shown as a borderless popup below the Deskbar tray.
 */
#ifndef VOLUME_WINDOW_H
#define VOLUME_WINDOW_H


#include <Window.h>


class BMessageRunner;
class VolumeControl;

class VolumeWindow : public BWindow {
public:
							VolumeWindow(BWindow* parent, BRect frame);
virtual						~VolumeWindow();

static	VolumeWindow*		Instance() { return sInstance; }

			VolumeControl*	VolumeSlider() const { return fVolumeSlider; };

protected:
virtual	void				MessageReceived(BMessage* message);

private:
	static	const uint32		kMsgCheckOutside = 'ckou';

			VolumeControl*	fVolumeSlider;
			BMessageRunner*	fClickMonitor;
			uint32			fClickSequence;

			int32			fUpdatedCount;

	static	VolumeWindow*		sInstance;
};


#endif	// VOLUME_WINDOW_H
