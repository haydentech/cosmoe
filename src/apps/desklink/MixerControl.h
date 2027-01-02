/*
 * Copyright 2003-2026, Haiku. All rights reserved.
 * Distributed under the terms of the MIT license.
 *
 * Authors:
 *		Jérôme Duval
 *		François Revol
 *		Axel Dörfler, axeld@pinc-software.de.
 *		Puck Meerburg, puck@puckipedia.nl
 *		Dario Casalinuovo, b.vitruvio@gmail.com
 *		John Scipione, jscipione@gmail.com
 *
 * Cosmoe port: controls the host's system mixer instead of the Haiku
 * media server.
 */
#ifndef MIXER_CONTROL_H
#define MIXER_CONTROL_H


#include <SupportDefs.h>


class MixerControl {
public:
							MixerControl();
							~MixerControl();

			bool			Connect(float* _value = NULL,
								const char** _error = NULL);
			bool			IsConnected() const { return fConnected; }

			void			SetBeep(bool beep) { fBeep = beep; }
			bool			Beep() const { return fBeep; }

			void			SetMuted(bool mute);
			bool			IsMuted() const { return fMuted; }

			void			SetVolume(float volume);
			void			ChangeVolumeBy(float value);
			float			Volume() const { return fVolume; }

			float			Minimum() const { return 0.0f; }
			float			Maximum() const { return 100.0f; }

private:
			bool			_ReadState(float& volume, bool& muted);
			bool			_SetVolume(float volume);
			bool			_SetMuted(bool muted);

			int				fBackend;
			bool			fConnected;
			bool			fBeep;
			bool			fMuted;
			float			fVolume;
};


#endif	// MIXER_CONTROL_H
