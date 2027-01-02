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
#ifndef NETWORK_STATUS_VIEW_H
#define NETWORK_STATUS_VIEW_H


#include <Bitmap.h>
#include <NetworkInterface.h>
#include <ObjectList.h>
#include <String.h>
#include <View.h>

#include <map>


class BMessageRunner;


enum {
	kStatusUnknown = 0,
	kStatusNoLink,
	kStatusLinkNoConfig,
	kStatusConnecting,
	kStatusReady,

	kStatusCount
};


class NetworkStatusView : public BView {
public:
							NetworkStatusView(BRect frame, int32 resizingMode,
								bool inDeskbar = false);
							NetworkStatusView(BMessage* archive);
virtual						~NetworkStatusView();

static	NetworkStatusView*	Instantiate(BMessage* archive);
virtual	status_t			Archive(BMessage* archive, bool deep = true) const;

virtual	void				AttachedToWindow();
virtual	void				DetachedFromWindow();
virtual	void				MessageReceived(BMessage* message);
virtual	void				FrameResized(float width, float height);
virtual	void				MouseDown(BPoint where);
virtual	void				Draw(BRect updateRect);

private:
			void				_AboutRequested();
			void				_Quit();
			void				_Init();
			void				_UpdateBitmaps();
			void				_ShowConfiguration(BMessage* message);
			int32				_DetermineInterfaceStatus(
									const BNetworkInterface& interface);
			void				_Update(bool force = false);
			void				_OpenNetworksPreferences();

private:
			std::map<BString, int32> fInterfaceStatuses;
			bool				fInDeskbar;
			BBitmap*			fTrayIcons[kStatusCount];

			BMessageRunner*		fUpdateRunner;
};


#endif	// NETWORK_STATUS_VIEW_H
