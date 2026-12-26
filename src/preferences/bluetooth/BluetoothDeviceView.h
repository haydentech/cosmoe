#ifndef BLUETOOTH_DEVICE_VIEW_H
#define BLUETOOTH_DEVICE_VIEW_H


#include <View.h>

#include "BluetoothBackend.h"


class BStringView;


class BluetoothDeviceView : public BView {
public:
								BluetoothDeviceView(uint32 flags = B_WILL_DRAW);
	virtual						~BluetoothDeviceView();

			void				SetAdapter(const BluetoothAdapterInfo& adapter);
			void				SetDevice(const BluetoothDeviceInfo& device);
			void				Clear();

private:
			void				_SetClass(uint32 deviceClass);

			BStringView*		fName;
			BStringView*		fBdaddr;
			BStringView*		fClass;
			BStringView*		fClassService;
			BStringView*		fStatus;
			BView*				fIcon;
};


#endif	// BLUETOOTH_DEVICE_VIEW_H
