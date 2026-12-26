#include "BluetoothSettings.h"

#include <File.h>
#include <FindDirectory.h>
#include <Message.h>
#include <Path.h>


static const char* kSettingsFileName = "Bluetooth settings";


BluetoothSettings::BluetoothSettings()
	:
	fLocalDeviceClass(0),
	fInquiryTime(15)
{
}


void
BluetoothSettings::SetPickedDevice(const char* address)
{
	fPickedDevice = address != NULL ? address : "";
}


void
BluetoothSettings::SetLocalDeviceClass(DeviceClass deviceClass)
{
	fLocalDeviceClass = deviceClass;
}


void
BluetoothSettings::SetInquiryTime(int32 inquiryTime)
{
	fInquiryTime = inquiryTime;
}


void
BluetoothSettings::LoadSettings()
{
	fPickedDevice = "";
	fLocalDeviceClass = DeviceClass(0);
	fInquiryTime = 15;

	BPath path;
	if (find_directory(B_USER_SETTINGS_DIRECTORY, &path, true) != B_OK)
		return;

	path.Append(kSettingsFileName);

	BFile file;
	if (file.SetTo(path.Path(), B_READ_ONLY) != B_OK)
		return;

	BMessage settings;
	if (settings.Unflatten(&file) != B_OK)
		return;

	const char* address;
	if (settings.FindString("picked device", &address) == B_OK)
		fPickedDevice = address;

	int32 value;
	if (settings.FindInt32("device class", &value) == B_OK)
		fLocalDeviceClass = DeviceClass((uint32)value);
	if (settings.FindInt32("inquiry time", &value) == B_OK
		&& value >= 15 && value <= 61)
		fInquiryTime = value;
}


void
BluetoothSettings::SaveSettings()
{
	BPath path;
	if (find_directory(B_USER_SETTINGS_DIRECTORY, &path, true) != B_OK)
		return;

	path.Append(kSettingsFileName);

	BFile file;
	if (file.SetTo(path.Path(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE)
			!= B_OK)
		return;

	BMessage settings('btsm');
	settings.AddString("picked device", fPickedDevice.String());
	settings.AddInt32("device class", (int32)fLocalDeviceClass.Value());
	settings.AddInt32("inquiry time", fInquiryTime);
	settings.Flatten(&file);
}
