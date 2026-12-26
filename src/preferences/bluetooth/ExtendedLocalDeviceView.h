#ifndef EXTENDED_LOCAL_DEVICE_VIEW_H
#define EXTENDED_LOCAL_DEVICE_VIEW_H


#include <View.h>

#include "BluetoothBackend.h"
#include "BluetoothDeviceView.h"


class BCheckBox;


class ExtendedLocalDeviceView : public BView {
public:
								ExtendedLocalDeviceView(
									uint32 flags = B_WILL_DRAW);
	virtual						~ExtendedLocalDeviceView();

			void				SetAdapter(const BluetoothAdapterInfo& adapter);
			void				ClearAdapter();

	virtual	void				AttachedToWindow();
	virtual	void				MessageReceived(BMessage* message);
	virtual	void				SetEnabled(bool value);

private:
			void				_ShowError(const char* message);

			BluetoothAdapterInfo fAdapter;
			bool				fHasAdapter;

			BCheckBox*			fDiscoverable;
			BCheckBox*			fPowered;
			BluetoothDeviceView* fDeviceView;
};


#endif	// EXTENDED_LOCAL_DEVICE_VIEW_H
