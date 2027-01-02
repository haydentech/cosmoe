/*
 * Copyright 2026, Cosmoe project.
 * Distributed under the terms of the MIT License.
 *
 * Reads battery state from the Linux sysfs power_supply class.
 */

#include "BatteryBackend.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <File.h>


static const char* kPowerSupplyPath = "/sys/class/power_supply";


static bool
read_line(const BString& path, BString& value)
{
	BFile file(path.String(), B_READ_ONLY);
	if (file.InitCheck() != B_OK)
		return false;

	char buffer[256];
	ssize_t bytes = file.Read(buffer, sizeof(buffer) - 1);
	if (bytes <= 0)
		return false;

	buffer[bytes] = '\0';
	while (bytes > 0 && (buffer[bytes - 1] == '\n'
			|| buffer[bytes - 1] == '\r' || buffer[bytes - 1] == ' '))
		buffer[--bytes] = '\0';

	value = buffer;
	return true;
}


static bool
read_int(const BString& path, int64& value)
{
	BString text;
	if (!read_line(path, text))
		return false;

	return sscanf(text.String(), "%lld", (long long*)&value) == 1;
}


static bool
read_int(const BString& path, int32& value)
{
	int64 big;
	if (!read_int(path, big))
		return false;

	value = (int32)big;
	return true;
}


static void
copy_string(char* destination, size_t size, const BString& source)
{
	if (size == 0)
		return;

	strlcpy(destination, source.String(), size);
}


static void
append_attribute(const BString& base, const char* attribute, BString& path)
{
	path = base;
	path.Append("/");
	path.Append(attribute);
}


BatteryBackend::BatteryBackend()
{
}


BatteryBackend::~BatteryBackend()
{
	Disconnect();
}


status_t
BatteryBackend::Connect()
{
	fPaths.clear();

	DIR* directory = opendir(kPowerSupplyPath);
	if (directory == NULL)
		return B_DEVICE_NOT_FOUND;

	struct dirent* entry;
	while ((entry = readdir(directory)) != NULL) {
		if (entry->d_name[0] == '.')
			continue;

		BString base(kPowerSupplyPath);
		base.Append("/");
		base.Append(entry->d_name);

		BString path;
		append_attribute(base, "type", path);
		BString type;
		if (!read_line(path, type) || type != "Battery")
			continue;

		// Peripheral batteries (mouse, keyboard) are not system batteries.
		append_attribute(base, "scope", path);
		BString scope;
		if (read_line(path, scope) && scope == "Device")
			continue;

		// Ignore entries that cannot report a charge level.
		bool hasLevel = false;
		append_attribute(base, "capacity", path);
		if (read_line(path, type))
			hasLevel = true;

		if (!hasLevel) {
			append_attribute(base, "energy_now", path);
			if (read_line(path, type)) {
				append_attribute(base, "energy_full", path);
				if (read_line(path, type))
					hasLevel = true;
			}
		}

		if (!hasLevel) {
			append_attribute(base, "charge_now", path);
			if (read_line(path, type)) {
				append_attribute(base, "charge_full", path);
				if (read_line(path, type))
					hasLevel = true;
			}
		}

		if (hasLevel)
			fPaths.push_back(base);
	}

	closedir(directory);

	return fPaths.empty() ? B_DEVICE_NOT_FOUND : B_OK;
}


void
BatteryBackend::Disconnect()
{
	fPaths.clear();
}


status_t
BatteryBackend::GetBatteryInfo(int32 index, battery_info* info) const
{
	if (info == NULL)
		return B_BAD_VALUE;
	if (index < 0 || (size_t)index >= fPaths.size())
		return B_BAD_INDEX;

	const BString& base = fPaths[index];
	BString path;

	memset(info, 0, sizeof(battery_info));

	// State
	append_attribute(base, "status", path);
	BString status;
	if (read_line(path, status)) {
		if (status == "Charging")
			info->state = BATTERY_CHARGING;
		else if (status == "Discharging")
			info->state = BATTERY_DISCHARGING;
		else if (status == "Not charging")
			info->state = BATTERY_NOT_CHARGING;
	}

	// Charge level in percent
	int32 percent = -1;
	append_attribute(base, "capacity", path);
	if (!read_int(path, percent)) {
		int64 now = 0;
		int64 full = 0;
		append_attribute(base, "energy_now", path);
		bool haveNow = read_int(path, now);
		append_attribute(base, "energy_full", path);
		bool haveFull = read_int(path, full);
		if (!haveNow || !haveFull || full <= 0) {
			append_attribute(base, "charge_now", path);
			haveNow = read_int(path, now);
			append_attribute(base, "charge_full", path);
			haveFull = read_int(path, full);
		}
		if (haveNow && haveFull && full > 0)
			percent = (int32)(now * 100 / full);
	}

	if (percent < 0)
		percent = 0;
	if (percent > 100)
		percent = 100;

	info->capacity = percent;
	info->full_capacity = 100;

	// Rate in percent per hour, used for the aggregate battery.
	int64 energyFull = 0;
	int64 energyNow = 0;
	int64 powerNow = 0;
	int64 chargeFull = 0;
	int64 chargeNow = 0;
	int64 currentNow = 0;

	append_attribute(base, "energy_full", path);
	bool haveEnergyFull = read_int(path, energyFull);
	append_attribute(base, "energy_now", path);
	bool haveEnergyNow = read_int(path, energyNow);
	append_attribute(base, "power_now", path);
	bool havePower = read_int(path, powerNow);

	append_attribute(base, "charge_full", path);
	bool haveChargeFull = read_int(path, chargeFull);
	append_attribute(base, "charge_now", path);
	bool haveChargeNow = read_int(path, chargeNow);
	append_attribute(base, "current_now", path);
	bool haveCurrent = read_int(path, currentNow);

	if (haveEnergyFull && havePower && energyFull > 0 && powerNow > 0)
		info->current_rate = (int32)(100 * powerNow / energyFull);
	else if (haveChargeFull && haveCurrent && chargeFull > 0
		&& currentNow > 0)
		info->current_rate = (int32)(100 * currentNow / chargeFull);

	// Time left in seconds
	int32 seconds = -1;
	if ((info->state & BATTERY_CHARGING) != 0) {
		append_attribute(base, "time_to_full_now", path);
		if (!read_int(path, seconds) || seconds < 0)
			seconds = -1;
		if (seconds < 0 && info->current_rate > 0)
			seconds = 3600 * (100 - percent) / info->current_rate;
	} else if ((info->state & BATTERY_DISCHARGING) != 0) {
		append_attribute(base, "time_to_empty_now", path);
		if (!read_int(path, seconds) || seconds < 0)
			seconds = -1;
		if (seconds < 0 && info->current_rate > 0)
			seconds = 3600 * percent / info->current_rate;
		if (seconds < 0 && haveEnergyNow && havePower && powerNow > 0)
			seconds = (int32)(3600 * energyNow / powerNow);
		if (seconds < 0 && haveChargeNow && haveCurrent && currentNow > 0)
			seconds = (int32)(3600 * chargeNow / currentNow);
	}

	info->time_left = seconds;

	return B_OK;
}


status_t
BatteryBackend::GetExtendedBatteryInfo(int32 index,
	battery_extended_info* info) const
{
	if (info == NULL)
		return B_BAD_VALUE;
	if (index < 0 || (size_t)index >= fPaths.size())
		return B_BAD_INDEX;

	const BString& base = fPaths[index];
	BString path;
	BString text;

	memset(info, 0, sizeof(battery_extended_info));

	const char* lastSlash = strrchr(base.String(), '/');
	copy_string(info->name, sizeof(info->name),
		lastSlash != NULL ? lastSlash + 1 : base.String());

	append_attribute(base, "manufacturer", path);
	if (read_line(path, text))
		copy_string(info->manufacturer, sizeof(info->manufacturer), text);

	append_attribute(base, "model_name", path);
	if (read_line(path, text))
		copy_string(info->model, sizeof(info->model), text);

	append_attribute(base, "serial_number", path);
	if (read_line(path, text))
		copy_string(info->serial, sizeof(info->serial), text);

	append_attribute(base, "technology", path);
	if (read_line(path, text))
		copy_string(info->technology, sizeof(info->technology), text);

	append_attribute(base, "status", path);
	if (read_line(path, text))
		copy_string(info->status, sizeof(info->status), text);

	append_attribute(base, "capacity", path);
	read_int(path, info->capacity_percent);
	append_attribute(base, "energy_full_design", path);
	read_int(path, info->energy_full_design);
	append_attribute(base, "energy_full", path);
	read_int(path, info->energy_full);
	append_attribute(base, "voltage_now", path);
	read_int(path, info->voltage_now);
	append_attribute(base, "power_now", path);
	read_int(path, info->power_now);
	append_attribute(base, "cycle_count", path);
	read_int(path, info->cycle_count);

	return B_OK;
}
