/*
 * Copyright 2004-2009, Axel Dörfler, axeld@pinc-software.de.
 * Copyright 2007, Jérôme Duval. All rights reserved.
 * Distributed under the terms of the MIT License.
 */


#include <Beep.h>

#include <Entry.h>
#include <MediaFiles.h>
#include <MediaSounds.h>
#include <OS.h>
#include <Sound.h>
#include <SoundPlayer.h>

#include <new>


namespace {

struct BeepJob {
	entry_ref ref;
};


status_t
play_beep(void* cookie)
{
	BeepJob* job = static_cast<BeepJob*>(cookie);
	if (job == NULL)
		return B_BAD_VALUE;

	BSound* sound = new(std::nothrow) BSound(&job->ref, true);
	delete job;
	if (sound == NULL)
		return B_NO_MEMORY;

	status_t status = sound->InitCheck();
	if (status != B_OK) {
		sound->ReleaseRef();
		return status;
	}

	BSoundPlayer player("system beep");
	if (player.InitCheck() != B_OK) {
		sound->ReleaseRef();
		return player.InitCheck();
	}

	status = player.Start();
	if (status != B_OK) {
		sound->ReleaseRef();
		return status;
	}

	BSoundPlayer::play_id id = player.StartPlaying(sound);
	if (id < 0) {
		player.Stop(true, true);
		sound->ReleaseRef();
		return B_ERROR;
	}

	player.WaitForSound(id);
	player.Stop(true, true);
	sound->ReleaseRef();
	return B_OK;
}

}	// namespace


status_t
system_beep(const char* eventName)
{
	if (eventName == NULL || eventName[0] == '\0')
		eventName = MEDIA_SOUNDS_BEEP;

	entry_ref ref;
	status_t status = BMediaFiles().GetRefFor(BMediaFiles::B_SOUNDS,
		eventName, &ref);
	if (status != B_OK)
		return status;

	if (ref.name == NULL || ref.name[0] == '\0')
		return B_ENTRY_NOT_FOUND;

	BeepJob* job = new(std::nothrow) BeepJob;
	if (job == NULL)
		return B_NO_MEMORY;
	job->ref = ref;

	thread_id thread = spawn_thread(play_beep, "system beep",
		B_NORMAL_PRIORITY, job);
	if (thread < 0) {
		delete job;
		return thread;
	}

	status = resume_thread(thread);
	if (status != B_OK) {
		kill_thread(thread);
		delete job;
		return status;
	}

	return B_OK;
}


status_t
beep()
{
	return system_beep(NULL);
}


status_t
add_system_beep_event(const char* name, uint32 flags)
{
	(void)flags;
	if (name == NULL || name[0] == '\0')
		return B_BAD_VALUE;

	BMediaFiles files;
	entry_ref existing;
	if (files.GetRefFor(BMediaFiles::B_SOUNDS, name, &existing) == B_OK)
		return B_OK;

	entry_ref empty;
	return files.SetRefFor(BMediaFiles::B_SOUNDS, name, empty);
}
