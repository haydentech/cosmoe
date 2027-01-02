/*
 * Copyright 2003-2026, Haiku. All rights reserved.
 * Distributed under the terms of the MIT license.
 *
 * Cosmoe port: instead of talking to the Haiku media server through
 * BMediaRoster and BParameterWeb, this implementation uses the system
 * mixer command line tools on the host platform:
 *   Linux:   wpctl (PipeWire), pactl (PulseAudio), amixer (ALSA)
 *   macOS:   osascript
 *   FreeBSD: mixer
 *   Windows: not supported yet
 */

#include "MixerControl.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <String.h>


namespace {

enum Backend {
	kNoBackend,
	kPwCtl,
	kPactl,
	kAmixer,
	kMacOS,
	kFreeBSDMixer
};


bool
run_command(const char* command, BString& output)
{
	output = "";
#ifdef _WIN32
	(void)command;
	return false;
#else
	FILE* pipe = popen(command, "r");
	if (pipe == NULL)
		return false;

	char buffer[512];
	while (fgets(buffer, sizeof(buffer), pipe) != NULL)
		output << buffer;

	int status = pclose(pipe);
	return status == 0 && !output.IsEmpty();
#endif
}


bool
run_command_ok(const char* command)
{
#ifdef _WIN32
	(void)command;
	return false;
#else
	return system(command) == 0;
#endif
}


bool
parse_percent(const char* text, float& percent)
{
	const char* cursor = text;
	while ((cursor = strchr(cursor, '%')) != NULL) {
		const char* start = cursor;
		while (start > text
			&& ((start[-1] >= '0' && start[-1] <= '9') || start[-1] == '.'))
			start--;

		if (start < cursor && cursor - start < 31) {
			char number[32];
			memcpy(number, start, cursor - start);
			number[cursor - start] = '\0';
			percent = (float)atof(number);
			return true;
		}
		cursor++;
	}

	return false;
}

}	// namespace


MixerControl::MixerControl()
	:
	fBackend(kNoBackend),
	fConnected(false),
	fBeep(true),
	fMuted(false),
	fVolume(0.0f)
{
}


MixerControl::~MixerControl()
{
}


bool
MixerControl::Connect(float* _value, const char** _error)
{
	if (_error != NULL)
		*_error = NULL;

	fConnected = false;
	fVolume = 0.0f;
	fMuted = false;

	BString output;
#if defined(__linux__)
	if (run_command("wpctl get-volume @DEFAULT_AUDIO_SINK@ 2>/dev/null",
			output)) {
		fBackend = kPwCtl;
	} else if (run_command("pactl get-sink-volume @DEFAULT_SINK@ 2>/dev/null",
			output)) {
		fBackend = kPactl;
	} else if (run_command("amixer get Master 2>/dev/null", output)) {
		fBackend = kAmixer;
	} else {
		fBackend = kNoBackend;
	}
#elif defined(__APPLE__)
	if (run_command(
			"osascript -e 'output volume of (get volume settings)' 2>/dev/null",
			output)) {
		fBackend = kMacOS;
	} else {
		fBackend = kNoBackend;
	}
#elif defined(__FreeBSD__)
	if (run_command("mixer vol 2>/dev/null", output)) {
		fBackend = kFreeBSDMixer;
	} else {
		fBackend = kNoBackend;
	}
#else
	fBackend = kNoBackend;
#endif

	if (fBackend == kNoBackend) {
		if (_error != NULL)
			*_error = "No volume control available";
		return false;
	}

	if (!_ReadState(fVolume, fMuted)) {
		fBackend = kNoBackend;
		if (_error != NULL)
			*_error = "No volume control available";
		return false;
	}

	fConnected = true;
	if (_value != NULL)
		*_value = fVolume;

	return true;
}


bool
MixerControl::_ReadState(float& volume, bool& muted)
{
	BString output;
	switch (fBackend) {
		case kPwCtl:
		{
			if (!run_command("wpctl get-volume @DEFAULT_AUDIO_SINK@ 2>/dev/null",
					output))
				return false;

			float value = 0.0f;
			if (sscanf(output.String(), "Volume: %f", &value) != 1)
				return false;

			volume = value * 100.0f;
			muted = output.FindFirst("[MUTED]") >= 0;
			return true;
		}

		case kPactl:
		{
			if (!run_command("pactl get-sink-volume @DEFAULT_SINK@ 2>/dev/null",
					output))
				return false;
			if (!parse_percent(output.String(), volume))
				return false;

			muted = false;
			BString muteOutput;
			if (run_command("pactl get-sink-mute @DEFAULT_SINK@ 2>/dev/null",
					muteOutput))
				muted = muteOutput.FindFirst("yes") >= 0;
			return true;
		}

		case kAmixer:
		{
			if (!run_command("amixer get Master 2>/dev/null", output))
				return false;
			if (!parse_percent(output.String(), volume))
				return false;

			muted = output.FindFirst("[off]") >= 0;
			return true;
		}

		case kMacOS:
		{
			if (!run_command(
					"osascript -e 'output volume of (get volume settings)'"
					" 2>/dev/null", output))
				return false;
			volume = (float)atof(output.String());

			muted = false;
			BString muteOutput;
			if (run_command(
					"osascript -e 'output muted of (get volume settings)'"
					" 2>/dev/null", muteOutput)) {
				muted = muteOutput.FindFirst("true") >= 0;
			}
			return true;
		}

		case kFreeBSDMixer:
		{
			if (!run_command("mixer vol 2>/dev/null", output))
				return false;

			const char* volumeEntry = strstr(output.String(), "volume=");
			if (volumeEntry == NULL)
				return false;
			volume = (float)atof(volumeEntry + 7) * 100.0f;
			muted = strstr(output.String(), "mute=on") != NULL
				|| strstr(output.String(), "mute=1") != NULL;
			return true;
		}

		default:
			return false;
	}
}


bool
MixerControl::_SetVolume(float volume)
{
	char command[256];
	switch (fBackend) {
		case kPwCtl:
			snprintf(command, sizeof(command),
				"wpctl set-volume @DEFAULT_AUDIO_SINK@ %.3f 2>/dev/null",
				volume / 100.0f);
			break;

		case kPactl:
			snprintf(command, sizeof(command),
				"pactl set-sink-volume @DEFAULT_SINK@ %d%% 2>/dev/null",
				(int)lroundf(volume));
			break;

		case kAmixer:
			snprintf(command, sizeof(command),
				"amixer -q set Master %d%% 2>/dev/null",
				(int)lroundf(volume));
			break;

		case kMacOS:
			snprintf(command, sizeof(command),
				"osascript -e 'set volume output volume %d' 2>/dev/null",
				(int)lroundf(volume));
			break;

		case kFreeBSDMixer:
			snprintf(command, sizeof(command), "mixer vol %d 2>/dev/null",
				(int)lroundf(volume));
			break;

		default:
			return false;
	}

	return run_command_ok(command);
}


bool
MixerControl::_SetMuted(bool muted)
{
	char command[256];
	switch (fBackend) {
		case kPwCtl:
			snprintf(command, sizeof(command),
				"wpctl set-mute @DEFAULT_AUDIO_SINK@ %d 2>/dev/null",
				muted ? 1 : 0);
			break;

		case kPactl:
			snprintf(command, sizeof(command),
				"pactl set-sink-mute @DEFAULT_SINK@ %s 2>/dev/null",
				muted ? "1" : "0");
			break;

		case kAmixer:
			snprintf(command, sizeof(command), "amixer -q set Master %s 2>/dev/null",
				muted ? "mute" : "unmute");
			break;

		case kMacOS:
			snprintf(command, sizeof(command),
				"osascript -e 'set volume output muted %s' 2>/dev/null",
				muted ? "true" : "false");
			break;

		case kFreeBSDMixer:
			snprintf(command, sizeof(command), "mixer vol.mute=%d 2>/dev/null",
				muted ? 1 : 0);
			break;

		default:
			return false;
	}

	return run_command_ok(command);
}


void
MixerControl::SetMuted(bool mute)
{
	if (!fConnected)
		return;

	if (_SetMuted(mute))
		fMuted = mute;
}


void
MixerControl::SetVolume(float volume)
{
	if (!fConnected)
		return;

	if (volume < 0.0f)
		volume = 0.0f;
	else if (volume > 100.0f)
		volume = 100.0f;

	if (_SetVolume(volume))
		fVolume = volume;
}


void
MixerControl::ChangeVolumeBy(float value)
{
	SetVolume(fVolume + value);
}
