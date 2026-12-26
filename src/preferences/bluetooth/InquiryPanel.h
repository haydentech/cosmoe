#ifndef INQUIRY_WINDOW_H
#define INQUIRY_WINDOW_H


#include <Messenger.h>
#include <Window.h>

#include "BluetoothBackend.h"


class BButton;
class BListView;
class BScrollView;
class BStatusBar;
class BTextView;


class InquiryPanel : public BWindow {
public:
								InquiryPanel(BRect frame,
									const BluetoothAdapterInfo* adapter = NULL);
	virtual	bool				QuitRequested();
	virtual	void				MessageReceived(BMessage* message);

private:
			void				_StartScan();
			void				_StopScan(bool canceled);
			void				_AddDevicesFromBackend();
			void				_UpdateListStatus();

			BStatusBar*			fScanProgress;
			BButton*			fAddButton;
			BButton*			fScanButton;
			BButton*			fCancelButton;
			BTextView*			fMessage;
			BListView*			fRemoteList;
			BScrollView*		fScrollView;

			BMessenger			fMessenger;
			BluetoothAdapterInfo fAdapter;
			bool				fHasAdapter;
			bool				fScanning;
			int32				fElapsed;
			int32				fInquiryTime;
};


#endif	// INQUIRY_WINDOW_H
