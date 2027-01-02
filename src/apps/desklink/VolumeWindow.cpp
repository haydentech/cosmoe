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
 * Cosmoe port: borderless popup window (menu window feel), no title bar,
 * closes when another window of the application is clicked.
 */

#include "VolumeWindow.h"

#include <Box.h>
#include <GroupLayout.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <WindowPrivate.h>

#include "VolumeControl.h"


VolumeWindow* VolumeWindow::sInstance = NULL;


VolumeWindow::VolumeWindow(BWindow* parent, BRect frame)
	:
	BWindow(frame, "VolumeWindow", B_NO_BORDER_WINDOW_LOOK,
		kMenuWindowFeel,
		B_NOT_MOVABLE | B_NOT_ZOOMABLE | B_NOT_RESIZABLE | B_NOT_CLOSABLE
			| B_AVOID_FOCUS | B_ASYNCHRONOUS_CONTROLS),
	fVolumeSlider(NULL),
	fClickMonitor(NULL),
	fClickSequence(0),
	fUpdatedCount(0)
{
	sInstance = this;

	if (parent != NULL)
		_WindowSetParentWindow(this, parent);

	SetLayout(new BGroupLayout(B_HORIZONTAL));

	BGroupLayout* layout = new BGroupLayout(B_HORIZONTAL);
	layout->SetInsets(5, 5, 5, 5);

	BBox* box = new BBox("sliderbox");
	box->SetLayout(layout);
	box->SetBorder(B_PLAIN_BORDER);
	AddChild(box);

	fVolumeSlider = new VolumeControl();
	fVolumeSlider->SetModificationMessage(new BMessage(kMsgVolumeUpdate));
	box->AddChild(fVolumeSlider);

	fVolumeSlider->SetTarget(this);

	fClickSequence = BWindow::GetNonMenuClickSequence();
	fClickMonitor = new BMessageRunner(BMessenger(this),
		new BMessage(kMsgCheckOutside), 100000);
}


VolumeWindow::~VolumeWindow()
{
	if (sInstance == this)
		sInstance = NULL;

	delete fClickMonitor;
}


void
VolumeWindow::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kMsgVolumeUpdate:
			fUpdatedCount++;
			break;

		case kMsgCheckOutside:
			if (BWindow::GetNonMenuClickSequence() != fClickSequence)
				Quit();
			break;

		case kMsgVolumeChanged:
			if (fUpdatedCount < 2) {
				// If the slider was set by click only, wait a bit until
				// closing the window to give some feedback that how volume
				// was changed, and that it is.
				BMessage quit(B_QUIT_REQUESTED);
				BMessageRunner::StartSending(this, &quit, 150000, 1);
			} else
				Quit();
			break;

		case B_QUIT_REQUESTED:
			Quit();
			break;

		default:
			BWindow::MessageReceived(message);
			break;
	}
}
