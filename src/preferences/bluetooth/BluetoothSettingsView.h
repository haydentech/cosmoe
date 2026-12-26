#ifndef BLUETOOTH_SETTINGS_VIEW_H
#define BLUETOOTH_SETTINGS_VIEW_H


#include <View.h>

#include "BluetoothBackend.h"
#include "BluetoothSettings.h"


class BMenuField;
class BPopUpMenu;
class BSlider;
class BTextControl;
class ExtendedLocalDeviceView;


class BluetoothSettingsView : public BView {
public:
								BluetoothSettingsView(const char* name);
	virtual						~BluetoothSettingsView();

	virtual	void				AttachedToWindow();
	virtual	void				MessageReceived(BMessage* message);

private:
			void				_BuildLocalDevicesMenu();
			void				_UpdateActiveAdapter();
			void				_ShowError(const char* message);

			BluetoothSettings	fSettings;
			BluetoothAdapterInfo fActiveAdapter;
			bool				fHasActiveAdapter;

			BMenuField*			fLocalDevicesMenuField;
			BPopUpMenu*			fLocalDevicesMenu;
			BTextControl*		fFriendlyName;
			BSlider*			fInquiryTimeControl;
			ExtendedLocalDeviceView* fExtDeviceView;
};


#endif	// BLUETOOTH_SETTINGS_VIEW_H
