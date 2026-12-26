#ifndef BLUETOOTH_SETTINGS_H
#define BLUETOOTH_SETTINGS_H


#include <String.h>

#include "DeviceClass.h"


class BluetoothSettings {
public:
								BluetoothSettings();

			const char*			PickedDevice() const
									{ return fPickedDevice.String(); }
			DeviceClass			LocalDeviceClass() const
									{ return fLocalDeviceClass; }
			int32				InquiryTime() const { return fInquiryTime; }

			void				SetPickedDevice(const char* address);
			void				SetLocalDeviceClass(DeviceClass deviceClass);
			void				SetInquiryTime(int32 inquiryTime);

			void				LoadSettings();
			void				SaveSettings();

private:
			BString				fPickedDevice;
			DeviceClass			fLocalDeviceClass;
			int32				fInquiryTime;
};


#endif	// BLUETOOTH_SETTINGS_H
