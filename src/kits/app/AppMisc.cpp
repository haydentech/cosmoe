/*
 * Copyright 2001-2019, Haiku, Inc.
 * Distributed under the terms of the MIT License.
 *
 * Authors:
 *		Axel Dörfler, axeld@pinc-software.de
 *		Ingo Weinhold, bonefish@@users.sf.net
 *		Jacob Secunda
 */


#include <AppMisc.h>

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#ifndef _WIN32
#include <sys/utsname.h>
#endif

// Platform-specific system headers
#ifdef _WIN32
	#include <process.h>  // For getpid() on Windows
	#include <windows.h>
#else
	#include <unistd.h>   // For getpid() on POSIX
#endif
#ifdef __FreeBSD__
	#include <sys/param.h>
	#include <sys/sysctl.h>
#endif

#include <Entry.h>
#include <image.h>
#include <Messenger.h>
#include <OS.h>
#include <Window.h>

#include <AutoDeleter.h>
//#include <ServerProtocol.h>
#include <WindowInfo.h>

#include <libgen.h>

namespace BPrivate {


static team_id sCurrentTeam = -1;


static void
strip_deleted_suffix(char* path)
{
	if (path == NULL)
		return;

	const char* deletedSuffix = " (deleted)";
	size_t suffixLen = strlen(deletedSuffix);
	size_t pathLen = strlen(path);
	if (pathLen > suffixLen
		&& strcmp(path + pathLen - suffixLen, deletedSuffix) == 0) {
		path[pathLen - suffixLen] = '\0';
	}
}


/*!	\brief Returns the path to an application's executable.
	\param team The application's team ID.
	\param buffer A pointer to a pre-allocated character array of at least
		   size B_PATH_NAME_LENGTH to be filled in by this function.
	\return
	- \c B_OK: Everything went fine.
	- \c B_BAD_VALUE: \c NULL \a buffer.
	- another error code
*/
status_t
get_app_path(team_id team, char *buffer)
{
	// The only way to get the path to the application's executable seems to
	// be to get an image_info of its image, which also contains a path.
	// Several images may belong to the team (libraries, add-ons), but only
	// the one in question should be typed B_APP_IMAGE.
	if (!buffer)
		return B_BAD_VALUE;

	image_info info;
	int32 cookie = 0;

	while (get_next_image_info(team, &cookie, &info) == B_OK) {
		if (info.type == B_APP_IMAGE) {
			strlcpy(buffer, info.name, B_PATH_NAME_LENGTH - 1);
			strip_deleted_suffix(buffer);
			return B_OK;
		}
	}

#ifdef __linux__
	/*
	 * External teams discovered via X11 are represented as Linux PIDs.
	 * Those PIDs are not in the local image table, so fall back to
	 * /proc/<pid>/exe to resolve the executable path.
	 */
	char procExePath[64];
	snprintf(procExePath, sizeof(procExePath), "/proc/%d/exe", (int)team);

	ssize_t size = readlink(procExePath, buffer, B_PATH_NAME_LENGTH - 1);
	if (size > 0) {
		buffer[size] = '\0';
		strip_deleted_suffix(buffer);
		return B_OK;
	}
#elif defined(__FreeBSD__)
	int pid = team == B_CURRENT_TEAM ? getpid() : (int)team;
	int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, pid };
	size_t size = B_PATH_NAME_LENGTH - 1;
	if (sysctl(mib, 4, buffer, &size, NULL, 0) == 0 && size > 0) {
		buffer[B_PATH_NAME_LENGTH - 1] = '\0';
		strip_deleted_suffix(buffer);
		return B_OK;
	}
#endif

#ifdef _WIN32
	/*
	 * External teams discovered via the Windows backend are represented as
	 * Win32 process IDs. Resolve those via QueryFullProcessImageNameW when
	 * they are not part of the local image table.
	 */
	HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
		(DWORD)team);
	if (process == NULL)
		process = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, (DWORD)team);
	if (process != NULL) {
		wchar_t widePath[B_PATH_NAME_LENGTH];
		DWORD wideLength = B_PATH_NAME_LENGTH;
		if (QueryFullProcessImageNameW(process, 0, widePath, &wideLength)) {
			if (WideCharToMultiByte(CP_UTF8, 0, widePath, -1, buffer,
					B_PATH_NAME_LENGTH, NULL, NULL) > 0) {
				CloseHandle(process);
				strip_deleted_suffix(buffer);
				return B_OK;
			}
		}

		CloseHandle(process);
	}
#endif

	return B_ENTRY_NOT_FOUND;
}


/*!	\brief Returns the path to the application's executable.
	\param buffer A pointer to a pre-allocated character array of at least
		   size B_PATH_NAME_LENGTH to be filled in by this function.
	\return
	- \c B_OK: Everything went fine.
	- \c B_BAD_VALUE: \c NULL \a buffer.
	- another error code
*/
status_t
get_app_path(char *buffer)
{
	return get_app_path(B_CURRENT_TEAM, buffer);
}


/*!	\brief Returns an entry_ref referring to an application's executable.
	\param team The application's team ID.
	\param ref A pointer to a pre-allocated entry_ref to be initialized
		   to an entry_ref referring to the application's executable.
	\param traverse If \c true, the function traverses symbolic links.
	\return
	- \c B_OK: Everything went fine.
	- \c B_BAD_VALUE: \c NULL \a ref.
	- another error code
*/
status_t
get_app_ref(team_id team, entry_ref *ref, bool traverse)
{
	status_t error = (ref ? B_OK : B_BAD_VALUE);
	char appFilePath[B_PATH_NAME_LENGTH];

	if (error == B_OK)
		error = get_app_path(team, appFilePath);

	if (error == B_OK) {
		BEntry entry(appFilePath, traverse);
		error = entry.GetRef(ref);
	}

	return error;
}


/*!	\brief Returns an entry_ref referring to the application's executable.
	\param ref A pointer to a pre-allocated entry_ref to be initialized
		   to an entry_ref referring to the application's executable.
	\param traverse If \c true, the function traverses symbolic links.
	\return
	- \c B_OK: Everything went fine.
	- \c B_BAD_VALUE: \c NULL \a ref.
	- another error code
*/
status_t
get_app_ref(entry_ref *ref, bool traverse)
{
	return get_app_ref(B_CURRENT_TEAM, ref, traverse);
}


/*!	\brief Returns the ID of the current team.
	\return The ID of the current team.
*/
team_id
current_team()
{
	if (sCurrentTeam < 0) {
		sCurrentTeam = getpid();	// Cosmoe
	}
	return sCurrentTeam;
}


void
init_team_after_fork()
{
	sCurrentTeam = -1;
}


/*!	Returns the ID of the supplied team's main thread.
	\param team The team.
	\return
	- The thread ID of the supplied team's main thread
	- \c B_BAD_TEAM_ID: The supplied team ID does not identify a running team.
	- another error code
*/
thread_id
main_thread_for(team_id team)
{
	// Under Haiku the team ID is equal to it's main thread ID. We just get
	// a team info to verify the existence of the team.
	// Under Cosmoe this is not true, we must find the thread in our table.
	return _find_thread("main", team);
}


/*!	\brief Returns whether the application identified by the supplied
		   \c team_id is currently showing a modal window.
	\param team the ID of the application in question.
	\return \c true, if the application is showing a modal window, \c false
			otherwise.
*/
bool
is_app_showing_modal_window(team_id team)
{
	// int32 tokenCount;
	// int32* tokens = get_token_list(team, &tokenCount);

	// if (tokens != NULL) {
	// 	MemoryDeleter tokenDeleter(tokens);

	// 	for (int32 index = 0; index < tokenCount; index++) {
	// 		client_window_info* matchWindowInfo = get_window_info(tokens[index]);
	// 		if (matchWindowInfo == NULL) {
	// 			// That window probably closed. Just go to the next one.
	// 			continue;
	// 		}

	// 		window_feel theFeel = (window_feel)matchWindowInfo->feel;
	// 		free(matchWindowInfo);

	// 		if (theFeel == B_MODAL_SUBSET_WINDOW_FEEL
	// 			|| theFeel == B_MODAL_APP_WINDOW_FEEL
	// 			|| theFeel == B_MODAL_ALL_WINDOW_FEEL)
	// 			return true;
	// 	}
	// }

	return false;
}





} // namespace BPrivate
