/*
 * Copyright 2026, Cosmoe project.
 * Distributed under the terms of the MIT License.
 *
 * Reads battery state from the Linux sysfs power_supply class.
 */
#ifndef BATTERY_BACKEND_H
#define BATTERY_BACKEND_H


#include <SupportDefs.h>
#include <String.h>

#include <vector>


enum battery_state_bits {
	BATTERY_DISCHARGING		= 0x01,
	BATTERY_CHARGING		= 0x02,
	BATTERY_CRITICAL_STATE	= 0x04,
	BATTERY_NOT_CHARGING	= 0x08
};


struct battery_info {
	int8		state;
	int32		capacity;
	int32		full_capacity;
	time_t		time_left;
	int32		current_rate;
};


struct battery_extended_info {
	char		name[64];
	char		manufacturer[64];
	char		model[64];
	char		serial[64];
	char		technology[64];
	char		status[32];
	int32		capacity_percent;
	int32		energy_full_design;
	int32		energy_full;
	int32		voltage_now;
	int32		power_now;
	int32		cycle_count;
};


class BatteryBackend {
public:
								BatteryBackend();
								~BatteryBackend();

			status_t			Connect();
			void				Disconnect();
			bool				IsConnected() const
									{ return !fPaths.empty(); }

			int32				GetBatteryCount() const
									{ return (int32)fPaths.size(); }

			status_t			GetBatteryInfo(int32 index,
									battery_info* info) const;
			status_t			GetExtendedBatteryInfo(int32 index,
									battery_extended_info* info) const;

private:
			std::vector<BString>	fPaths;
};


#endif	// BATTERY_BACKEND_H
