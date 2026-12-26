/*
 * Copyright 2008, François Revol, revol@free.fr. All rights reserved.
 * Distributed under the terms of the MIT License.
 */


#include "SystemInfoHandler.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifdef __FreeBSD__
#	include <sys/sysctl.h>
#endif

#include <Catalog.h>
#include <Clipboard.h>
#include <Handler.h>
#include <List.h>
#include <Messenger.h>
#include <Roster.h>

#undef B_TRANSLATION_CONTEXT
#define B_TRANSLATION_CONTEXT "SystemInfoHandler"


static bool
ReadFileString(const char* path, BString& contents)
{
	FILE* file = fopen(path, "re");
	if (file == NULL)
		return false;

	char buffer[256];
	size_t bytesRead;
	while ((bytesRead = fread(buffer, 1, sizeof(buffer), file)) > 0)
		contents.Append(buffer, (int32)bytesRead);

	fclose(file);
	return true;
}


SystemInfoHandler::SystemInfoHandler()
	:
	fRunningApps(0),
	fClipboardSize(0),
	fClipboardTextSize(0),
	fMediaNodes(0),
	fMediaConnections(0),
	fMediaBuffers(0),
	fHasThermalSensor(false)
{
	fThermalZoneName = B_TRANSLATE("No thermal sensor");
	_FindThermalZone();
}


SystemInfoHandler::~SystemInfoHandler()
{
}


void
SystemInfoHandler::_FindThermalZone()
{
#ifdef __linux__
	// Prefer the generic thermal zone interface.
	for (int index = 0; index < 16; index++) {
		BString directory;
		directory.SetToFormat("/sys/class/thermal/thermal_zone%d", index);

		BString typePath = directory;
		typePath << "/type";
		BString type;
		if (!ReadFileString(typePath.String(), type))
			continue;

		BString temperaturePath = directory;
		temperaturePath << "/temp";
		BString temperature;
		if (!ReadFileString(temperaturePath.String(), temperature))
			continue;

		type.Trim();
		if (type.Length() > 0)
			fThermalZoneName = type;
		fThermalTemperaturePath = temperaturePath;
		fHasThermalSensor = true;
		return;
	}

	// Fall back to hwmon sensors.
	for (int index = 0; index < 16; index++) {
		BString directory;
		directory.SetToFormat("/sys/class/hwmon/hwmon%d", index);

		BString temperaturePath = directory;
		temperaturePath << "/temp1_input";
		BString temperature;
		if (!ReadFileString(temperaturePath.String(), temperature))
			continue;

		BString namePath = directory;
		namePath << "/name";
		BString name;
		if (ReadFileString(namePath.String(), name)) {
			name.Trim();
			if (name.Length() > 0)
				fThermalZoneName = name;
		}
		fThermalTemperaturePath = temperaturePath;
		fHasThermalSensor = true;
		return;
	}
#elif defined(__FreeBSD__)
	int temperature = 0;
	size_t size = sizeof(temperature);
	if (sysctlbyname("hw.acpi.thermal.tz0.temperature", &temperature,
			&size, NULL, 0) == 0) {
		fThermalZoneName = B_TRANSLATE("ACPI thermal zone");
		fHasThermalSensor = true;
	}
#endif
}


status_t
SystemInfoHandler::Archive(BMessage* data, bool deep) const
{
	// we don't want ourselves to be archived at all...
	return B_OK;
}


void
SystemInfoHandler::StartWatching()
{
	fRunningApps = 0;
	fClipboardSize = 0;
	fClipboardTextSize = 0;
	fMediaNodes = 0;
	fMediaConnections = 0;
	fMediaBuffers = 0;

	// running applications count
	BList teamList;
	if (be_roster != NULL) {
		be_roster->StartWatching(BMessenger(this),
			B_REQUEST_LAUNCHED | B_REQUEST_QUIT);
		be_roster->GetAppList(&teamList);
		fRunningApps = teamList.CountItems();
	}

	if (be_clipboard != NULL) {
		be_clipboard->StartWatching(BMessenger(this));
		_UpdateClipboardData();
	}
}


void
SystemInfoHandler::StopWatching()
{
	if (be_clipboard != NULL)
		be_clipboard->StopWatching(BMessenger(this));
	if (be_roster != NULL)
		be_roster->StopWatching(BMessenger(this));
}


void
SystemInfoHandler::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case B_SOME_APP_LAUNCHED:
			fRunningApps++;
			break;
		case B_SOME_APP_QUIT:
			if (fRunningApps > 0)
				fRunningApps--;
			break;
		case B_CLIPBOARD_CHANGED:
			_UpdateClipboardData();
			break;
		default:
			BHandler::MessageReceived(message);
	}
}


uint32
SystemInfoHandler::RunningApps() const
{
	return fRunningApps;
}


uint32
SystemInfoHandler::ClipboardSize() const
{
	return fClipboardSize;
}


uint32
SystemInfoHandler::ClipboardTextSize() const
{
	return fClipboardTextSize;
}


uint32
SystemInfoHandler::MediaNodes() const
{
	return fMediaNodes;
}


uint32
SystemInfoHandler::MediaConnections() const
{
	return fMediaConnections;
}


uint32
SystemInfoHandler::MediaBuffers() const
{
	return fMediaBuffers;
}


float
SystemInfoHandler::Temperature() const
{
	if (!fHasThermalSensor)
		return std::nanf("");

#ifdef __linux__
	BString contents;
	if (!ReadFileString(fThermalTemperaturePath.String(), contents))
		return std::nanf("");

	// sysfs reports millidegrees Celsius.
	double millidegrees = strtod(contents.String(), NULL);
	return (float)(millidegrees / 1000.0);
#elif defined(__FreeBSD__)
	int temperature = 0;
	size_t size = sizeof(temperature);
	if (sysctlbyname("hw.acpi.thermal.tz0.temperature", &temperature,
			&size, NULL, 0) != 0 || temperature <= 0)
		return std::nanf("");

	// ACPI reports temperature in tenths of Kelvin.
	return (float)(temperature / 10.0 - 273.15);
#else
	return std::nanf("");
#endif
}


const BString&
SystemInfoHandler::ThermalZone() const
{
	return fThermalZoneName;
}


void
SystemInfoHandler::_UpdateClipboardData()
{
	fClipboardSize = 0;
	fClipboardTextSize = 0;

	if (be_clipboard == NULL || !be_clipboard->Lock())
		return;

	BMessage* data = be_clipboard->Data();
	if (data != NULL) {
		ssize_t size = data->FlattenedSize();
		fClipboardSize = size < 0 ? 0 : (uint32)size;

		const void* text;
		ssize_t textSize;
		if (data->FindData("text/plain", B_MIME_TYPE, &text, &textSize)
				>= B_OK)
			fClipboardTextSize = textSize;
	}

	be_clipboard->Unlock();
}
