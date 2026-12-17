//----------------------------------------------------------------------
//  This software is part of the Haiku distribution and is covered 
//  by the MIT license.
//---------------------------------------------------------------------
/*!
	\file FindDirectory.cpp
	find_directory() implementations.	
*/

#include <FindDirectory.h>

#include <config.h>

#include <errno.h>
#include <string.h>

#include <Directory.h>
#include <String.h>
#include <Entry.h>
#include <fs_info.h>
#include <Path.h>
#include <Volume.h>

#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE
#endif

#if defined(__unix__) || defined(__APPLE__)
#include <dlfcn.h>
#include <unistd.h>
#endif


enum {
	NOT_IMPLEMENTED	= B_ERROR,
};


static status_t get_system_lib_directory(BPath& path);


static bool
path_has_prefix(const char* path, const char* prefix)
{
	if (path == NULL || prefix == NULL)
		return false;

	size_t prefixLength = strlen(prefix);
	if (strncmp(path, prefix, prefixLength) != 0)
		return false;

	return path[prefixLength] == '\0' || path[prefixLength] == '/';
}


static bool
path_exists(const char* path)
{
	BEntry entry(path, true);
	return entry.InitCheck() == B_OK && entry.Exists();
}


static
status_t
get_runtime_system_prefix(BPath& path)
{
#if defined(__unix__) || defined(__APPLE__)
	BPath runtimeLibDir;
	status_t error = get_system_lib_directory(runtimeLibDir);
	if (error != B_OK)
		return error;

	if (path_has_prefix(LIBDIR, PREFIX)) {
		BString suffix = LIBDIR;
		suffix.Remove(0, strlen(PREFIX));
		BPath runtimePrefix(runtimeLibDir);

		while (suffix.StartsWith("/"))
			suffix.Remove(0, 1);

		while (!suffix.IsEmpty()) {
			int32 slash = suffix.FindFirst('/');
			BString component = slash >= 0 ? suffix : BString(suffix);
			if (slash >= 0)
				component.Truncate(slash);

			BPath parentPath;
			if (runtimePrefix.GetParent(&parentPath) != B_OK)
				break;

			runtimePrefix = parentPath;
			if (slash < 0)
				break;
			suffix.Remove(0, slash + 1);
		}

		// Only trust the detected prefix if it actually looks like a Cosmoe
		// installation. When libbe has been loaded from a build tree (or any
		// other place that isn't an installation), the prefix derived from its
		// location is meaningless and the compiled-in one has the real data.
		if (runtimePrefix.Path() != NULL && strcmp(runtimePrefix.Path(), PREFIX)
				!= 0 && path_has_prefix(COSMOE_DATADIR, PREFIX)) {
			BString dataPath(runtimePrefix.Path());
			dataPath << COSMOE_DATADIR + strlen(PREFIX);
			if (!path_exists(dataPath.String()))
				return path.SetTo(PREFIX);
		}

		return path.SetTo(runtimePrefix.Path());
	}
#endif

	return path.SetTo(PREFIX);
}


static
status_t
get_runtime_system_path(BPath& path, const char* configuredPath)
{
	if (configuredPath == NULL)
		return B_BAD_VALUE;

#if defined(__unix__) || defined(__APPLE__)
	if (path_has_prefix(configuredPath, PREFIX)) {
		BPath runtimePrefix;
		status_t error = get_runtime_system_prefix(runtimePrefix);
		if (error == B_OK) {
			BString runtimePath(runtimePrefix.Path());
			runtimePath << configuredPath + strlen(PREFIX);
			return path.SetTo(runtimePath.String());
		}
	}
#endif

	return path.SetTo(configuredPath);
}

// get_system_lib_directory
/*!	\brief Helper function to detect the system library directory at runtime.
	Uses dladdr() on Linux/Unix to find where libbe.so is actually installed,
	which handles multiarch paths like /usr/lib/x86_64-linux-gnu automatically.
	\param path a BPath object to be initialized to the library directory path
	\return \c B_OK if successful, an error code otherwise.
*/
static
status_t
get_system_lib_directory(BPath &path)
{
#if defined(__unix__) || defined(__APPLE__)
	// Use dladdr() to find the directory containing the loaded libbe image.
	// This handles /usr/local/lib, /usr/lib, /usr/lib/x86_64-linux-gnu, etc.
	Dl_info info;
	// Use the address of any function in libbe to find where it's loaded
	void* symbol = dlsym(RTLD_DEFAULT, "find_directory");
	if (symbol != NULL && dladdr(symbol, &info) != 0 && info.dli_fname != NULL) {
		// info.dli_fname contains the full path to libbe.so
		BPath libPath(info.dli_fname);
		if (libPath.InitCheck() == B_OK) {
			// Get the directory containing the library
			BPath parentPath;
			if (libPath.GetParent(&parentPath) == B_OK) {
				return path.SetTo(parentPath.Path());
			}
		}
	}
	// Fallback to configured location if dladdr fails
#endif
	return path.SetTo(LIBDIR);
}

static
status_t
get_user_home_directory(BPath& path)
{
#ifdef _WIN32
	const char* userProfile = getenv("USERPROFILE");
	if (userProfile != NULL && userProfile[0] != '\0') {
		BString homePath(userProfile);
		homePath.ReplaceAll("\\", "/");
		return path.SetTo(homePath);
	}

	const char* homeDrive = getenv("HOMEDRIVE");
	const char* homePathPart = getenv("HOMEPATH");
	if (homeDrive != NULL && homeDrive[0] != '\0'
		&& homePathPart != NULL && homePathPart[0] != '\0') {
		BString homePath;
		homePath << homeDrive << homePathPart;
		homePath.ReplaceAll("\\", "/");
		return path.SetTo(homePath);
	}
#endif

	const char* home = getenv("HOME");
	if (home != NULL && home[0] != '\0')
		return path.SetTo(home);

	return B_ENTRY_NOT_FOUND;
}

static
status_t
get_trash_directory(BPath& path, dev_t device)
{
#if defined(__unix__)
	BPath homePath;
	status_t error = get_user_home_directory(homePath);
	if (error != B_OK)
		return error;

	dev_t homeDevice = dev_for_path(homePath.Path());
	if (device == (dev_t)-1 || homeDevice < 0 || device == homeDevice) {
		const char* xdgDataHome = getenv("XDG_DATA_HOME");
		BString sandboxXdgPrefix(homePath.Path());
		sandboxXdgPrefix << "/snap/";

		if (xdgDataHome != NULL && xdgDataHome[0] != '\0'
			&& strncmp(xdgDataHome, sandboxXdgPrefix.String(),
				sandboxXdgPrefix.Length()) != 0) {
			error = path.SetTo(xdgDataHome);
		} else {
			error = path.SetTo(homePath.Path());
			if (error == B_OK)
				error = path.Append(".local/share");
		}

		if (error == B_OK)
			error = path.Append("Trash/files");
		return error;
	}

	BVolume volume(device);
	error = volume.InitCheck();
	if (error != B_OK)
		return error;

	BDirectory rootDirectory;
	error = volume.GetRootDirectory(&rootDirectory);
	if (error != B_OK)
		return error;

	BEntry rootEntry;
	error = rootDirectory.GetEntry(&rootEntry);
	if (error != B_OK)
		return error;

	error = path.SetTo(&rootEntry);
	if (error != B_OK)
		return error;

	BString trashDirName;
	trashDirName << ".Trash-" << (int32)getuid();
	error = path.Append(trashDirName.String());
	if (error == B_OK)
		error = path.Append("files");

	return error;
#elif defined(_WIN32)
	const char* localAppData = getenv("LOCALAPPDATA");
	if (localAppData != NULL && localAppData[0] != '\0') {
		BString appDataPath(localAppData);
		appDataPath.ReplaceAll("\\", "/");
		status_t error = path.SetTo(appDataPath.String());
		if (error != B_OK)
			return error;
	} else {
		status_t error = get_user_home_directory(path);
		if (error != B_OK)
			return error;
		error = path.Append("AppData/Local");
		if (error != B_OK)
			return error;
	}

	return path.Append("Cosmoe/Trash/files");
#else
	status_t error = get_user_home_directory(path);
	if (error != B_OK)
		return error;

	return path.Append(".Trash");
#endif
}


static
status_t
get_xdg_user_directory(BPath& path, const char* envVar,
	const char* fallbackSuffix, const char* leaf)
{
#if defined(__unix__)
	BPath homePath;
	status_t error = get_user_home_directory(homePath);
	if (error != B_OK)
		return error;

	const char* xdgDirectory = getenv(envVar);
	BString sandboxXdgPrefix(homePath.Path());
	sandboxXdgPrefix << "/snap/";

	if (xdgDirectory != NULL && xdgDirectory[0] != '\0'
		&& strncmp(xdgDirectory, sandboxXdgPrefix.String(),
			sandboxXdgPrefix.Length()) != 0) {
		error = path.SetTo(xdgDirectory);
	} else {
		error = path.SetTo(homePath.Path());
		if (error == B_OK && fallbackSuffix != NULL)
			error = path.Append(fallbackSuffix);
	}

	if (error == B_OK && leaf != NULL && leaf[0] != '\0')
		error = path.Append(leaf);

	return error;
#else
	(void)envVar;
	(void)fallbackSuffix;
	(void)leaf;
	return B_BAD_VALUE;
#endif
}

// find_directory
/*!	\brief Internal find_directory() helper function, that does the real work.
	\param which the directory_which constant specifying the directory
	\param path a BPath object to be initialized to the directory's path
	\param createIt \c true, if the directory shall be created, if it doesn't
		   already exist, \c false otherwise.
	\param device the volume on which the directory is located
	\return \c B_OK if everything went fine, an error code otherwise.
*/
static
status_t
find_directory(directory_which which, BPath &path, bool createIt, dev_t device)
{
	status_t error = B_BAD_VALUE;
	BString userpath;

	switch (which) {
	/* Per volume directories */
		case B_DESKTOP_DIRECTORY:
		{
			error = get_user_home_directory(path);
			if (error == B_OK)
				error = path.Append("Desktop");
			break;
		}

		case B_TRASH_DIRECTORY:
			error = get_trash_directory(path, device);
			break;

	/* System directories */

		case B_BEOS_SYSTEM_DIRECTORY:
		case B_SYSTEM_DIRECTORY:
		case B_SYSTEM_NONPACKAGED_DIRECTORY:
			error = path.SetTo("/cosmoe");
			break;

		case B_SYSTEM_ADDONS_DIRECTORY:
		case B_SYSTEM_NONPACKAGED_ADDONS_DIRECTORY:
			error = get_system_lib_directory(path);
			if (error == B_OK)
				path.Append("addons");
			break;

		case B_SYSTEM_BOOT_DIRECTORY:
			error = path.SetTo("/cosmoe");
			break;

		case B_SYSTEM_FONTS_DIRECTORY:
		case B_SYSTEM_NONPACKAGED_FONTS_DIRECTORY:
#ifdef __APPLE__
			// macOS system fonts are in /Library/Fonts and /System/Library/Fonts
			// We'll use /Library/Fonts as the primary location
			error = path.SetTo("/Library/Fonts");
#elif defined(_WIN32)
			// Windows fonts directory - works both native and under Wine
			error = path.SetTo("C:/Windows/Fonts");
#else
#ifdef HAIKU_HOST_PLATFORM_BSD
			error = path.SetTo(DATADIR "/fonts/TTF/cosmoe");
#else
			error = path.SetTo(DATADIR "/fonts/ttf/cosmoe");
#endif
#endif
			break;

		case B_SYSTEM_LIB_DIRECTORY:
		case B_SYSTEM_NONPACKAGED_LIB_DIRECTORY:
			error = get_system_lib_directory(path);
			break;
		
		case B_SYSTEM_SERVERS_DIRECTORY:
			error = get_runtime_system_path(path, BINDIR);
			break;
		
		case B_SYSTEM_APPS_DIRECTORY:
			error = get_runtime_system_path(path, BINDIR);
			break;
		
		case B_SYSTEM_BIN_DIRECTORY:
		case B_SYSTEM_NONPACKAGED_BIN_DIRECTORY:
		case B_APPS_DIRECTORY:
		case B_UTILITIES_DIRECTORY:
			error = get_runtime_system_path(path, BINDIR);
			break;
		
		case B_SYSTEM_DOCUMENTATION_DIRECTORY:
		case B_SYSTEM_NONPACKAGED_DOCUMENTATION_DIRECTORY:
			error = get_runtime_system_path(path, DATADIR "/doc");
			break;
		
		case B_SYSTEM_PREFERENCES_DIRECTORY:
		case B_PREFERENCES_DIRECTORY:
		case B_SYSTEM_SETTINGS_DIRECTORY:
			error = path.SetTo("/etc");
			break;
		
		case B_SYSTEM_TRANSLATORS_DIRECTORY:
		case B_SYSTEM_NONPACKAGED_TRANSLATORS_DIRECTORY:
			error = get_system_lib_directory(path);
			if (error == B_OK)
				path.Append("addons/Translators");
			break;
		
		case B_SYSTEM_MEDIA_NODES_DIRECTORY:
		case B_SYSTEM_NONPACKAGED_MEDIA_NODES_DIRECTORY:
			error = get_runtime_system_path(path, LIBDIR);
			break;
		
		case B_SYSTEM_SOUNDS_DIRECTORY:
		case B_SYSTEM_NONPACKAGED_SOUNDS_DIRECTORY:
			error = get_runtime_system_path(path, COSMOE_DATADIR "/sounds");
			break;
		
		case B_SYSTEM_DATA_DIRECTORY:
		case B_SYSTEM_NONPACKAGED_DATA_DIRECTORY:
			error = get_runtime_system_path(path, COSMOE_DATADIR);
			break;
		
		case B_SYSTEM_DEVELOP_DIRECTORY:
		case B_SYSTEM_NONPACKAGED_DEVELOP_DIRECTORY:
			error = get_runtime_system_path(path, PREFIX);
			break;
		
		case B_SYSTEM_PACKAGES_DIRECTORY:
			error = path.SetTo("/usr/lib");
			break;
		
		case B_SYSTEM_HEADERS_DIRECTORY:
		case B_SYSTEM_NONPACKAGED_HEADERS_DIRECTORY:
			error = get_runtime_system_path(path, INCLUDEDIR);
			break;
		
		case B_SYSTEM_DESKBAR_DIRECTORY:
			error = path.SetTo("/cosmoe/deskbar");
			break;

		case B_SYSTEM_ETC_DIRECTORY:
		case B_BEOS_ETC_DIRECTORY:
			error = path.SetTo("/etc");
			break;

		case B_SYSTEM_SPOOL_DIRECTORY:
			error = path.SetTo("/var/spool");
			break;

		case B_SYSTEM_TEMP_DIRECTORY:
		case B_SYSTEM_CACHE_DIRECTORY:
			error = path.SetTo("/var/tmp");
			break;

		case B_SYSTEM_VAR_DIRECTORY:
			error = path.SetTo("/var");
			break;

		case B_SYSTEM_LOG_DIRECTORY:
			error = path.SetTo("/var/log");
			break;

		case B_PACKAGE_LINKS_DIRECTORY:
			error= path.SetTo("/cosmoe/package");
			break;

	/* User directories. These are interpreted in the context
	   of the user making the find_directory call. */
		case B_USER_DIRECTORY:
		case B_USER_NONPACKAGED_DIRECTORY:
			error = get_user_home_directory(path);
			break;

		case B_USER_CONFIG_DIRECTORY:
		#if defined(__unix__)
			error = get_xdg_user_directory(path, "XDG_CONFIG_HOME", ".config",
				"cosmoe");
		#else
			userpath << getenv("HOME") << "/cosmoe";
			error = path.SetTo(userpath);
		#endif
			break;

		case B_USER_ADDONS_DIRECTORY:
		case B_USER_NONPACKAGED_ADDONS_DIRECTORY:
			userpath << getenv("HOME") << "/cosmoe/addons";
			error = path.SetTo(userpath);
			break;

		case B_USER_BOOT_DIRECTORY:
			userpath << getenv("HOME") << "/cosmoe";
			error = path.SetTo(userpath);
			break;

		case B_USER_FONTS_DIRECTORY:
		case B_USER_NONPACKAGED_FONTS_DIRECTORY:
#ifdef __APPLE__
			// macOS user fonts are in ~/Library/Fonts
			userpath << getenv("HOME") << "/Library/Fonts/Cosmoe";
#else
			userpath << getenv("HOME") << "/cosmoe/fonts";
#endif
			error = path.SetTo(userpath);
			break;

		case B_USER_LIB_DIRECTORY:
		case B_USER_NONPACKAGED_LIB_DIRECTORY:
			userpath << getenv("HOME") << "/cosmoe/lib";
			error = path.SetTo(userpath);
			break;

		case B_USER_SETTINGS_DIRECTORY:
		#if defined(__unix__)
			error = get_xdg_user_directory(path, "XDG_CONFIG_HOME", ".config",
				"cosmoe");
		#else
			userpath << getenv("HOME")<< "/cosmoe";
			error = path.SetTo(userpath);
		#endif
			break;

		case B_USER_DESKBAR_DIRECTORY:
			userpath << getenv("HOME") << "/cosmoe/deskbar";
			error = path.SetTo(userpath);
			break;

		case B_USER_PRINTERS_DIRECTORY:
			userpath << getenv("HOME") << "/cosmoe/printers";
			error = path.SetTo(userpath);
			break;

		case B_USER_TRANSLATORS_DIRECTORY:
		case B_USER_NONPACKAGED_TRANSLATORS_DIRECTORY:
			userpath << getenv("HOME") << "/cosmoe/addons/Translators";
			error = path.SetTo(userpath);
			break;

		case B_USER_MEDIA_NODES_DIRECTORY:
		case B_USER_NONPACKAGED_MEDIA_NODES_DIRECTORY:
			userpath << getenv("HOME") << "/cosmoe/media";
			error = path.SetTo(userpath);
			break;

		case B_USER_SOUNDS_DIRECTORY:
		case B_USER_NONPACKAGED_SOUNDS_DIRECTORY:
			userpath << getenv("HOME") << "/cosmoe/sounds";
			error = path.SetTo(userpath);
			break;

		case B_USER_DATA_DIRECTORY:
		case B_USER_NONPACKAGED_DATA_DIRECTORY:
		#if defined(__unix__)
			error = get_xdg_user_directory(path, "XDG_DATA_HOME",
				".local/share", "cosmoe");
		#else
			userpath << getenv("HOME") << "/cosmoe/data";
			error = path.SetTo(userpath);
		#endif
			break;

		case B_USER_CACHE_DIRECTORY:
		#if defined(__unix__)
			error = get_xdg_user_directory(path, "XDG_CACHE_HOME", ".cache",
				"cosmoe");
		#else
			userpath << getenv("HOME") << "/cosmoe/cache";
			error = path.SetTo(userpath);
		#endif
			break;

		case B_USER_PACKAGES_DIRECTORY:
			userpath << getenv("HOME") << "/cosmoe/packages";
			error = path.SetTo(userpath);
			break;

		case B_USER_HEADERS_DIRECTORY:
		case B_USER_NONPACKAGED_HEADERS_DIRECTORY:
			userpath << getenv("HOME") << "/cosmoe/headers";
			error = path.SetTo(userpath);
			break;
	
		case B_USER_DEVELOP_DIRECTORY:
		case B_USER_NONPACKAGED_DEVELOP_DIRECTORY:
			userpath << getenv("HOME") << "/cosmoe/develop";
			error = path.SetTo(userpath);
			break;

		case B_USER_DOCUMENTATION_DIRECTORY:
		case B_USER_NONPACKAGED_DOCUMENTATION_DIRECTORY:
			userpath << getenv("HOME") << "/.local/share/cosmoe/doc";
			error = path.SetTo(userpath);
			break;

		case B_USER_SERVERS_DIRECTORY:
			userpath << getenv("HOME") << "/cosmoe/servers";
			error = path.SetTo(userpath);
			break;
		
		case B_USER_APPS_DIRECTORY:
			userpath << getenv("HOME") << "/cosmoe/apps";
			error = path.SetTo(userpath);
			break;

		case B_USER_BIN_DIRECTORY:
		case B_USER_NONPACKAGED_BIN_DIRECTORY:
			userpath << getenv("HOME") << "/cosmoe/bin";
			error = path.SetTo(userpath);
			break;

		case B_USER_PREFERENCES_DIRECTORY:
			userpath << getenv("HOME") << "/cosmoe/prefs";
			error = path.SetTo(userpath);
			break;

		case B_USER_ETC_DIRECTORY:
		#if defined(__unix__)
			error = get_xdg_user_directory(path, "XDG_CONFIG_HOME", ".config",
				"cosmoe");
		#else
			userpath << getenv("HOME") << "/cosmoe/etc";
			error = path.SetTo(userpath);
		#endif
			break;

		case B_USER_LOG_DIRECTORY:
		#if defined(__unix__)
			error = get_xdg_user_directory(path, "XDG_STATE_HOME",
				".local/state", "cosmoe/log");
		#else
			userpath << getenv("HOME") << "/cosmoe/log";
			error = path.SetTo(userpath);
		#endif
			break;

		case B_USER_SPOOL_DIRECTORY:
			userpath << getenv("HOME") << "/cosmoe/spool";
			error = path.SetTo(userpath);
			break;

		case B_USER_VAR_DIRECTORY:
		#if defined(__unix__)
			error = get_xdg_user_directory(path, "XDG_STATE_HOME",
				".local/state", "cosmoe");
		#else
			userpath << getenv("HOME") << "/cosmoe/var";
			error = path.SetTo(userpath);
		#endif
			break;
	}
#if 0
	switch (which) {
		// volume relative dirs
		case B_DESKTOP_DIRECTORY:
		{
			error = path.SetTo("~/Desktop");
			break;
		}
		case B_TRASH_DIRECTORY:
		{
			error = B_ENTRY_NOT_FOUND;
			break;
		}
		// BeOS directories.  These are mostly accessed read-only.
		case B_BEOS_DIRECTORY:
			error = path.SetTo("/cosmoe");
			break;
		case B_BEOS_SYSTEM_DIRECTORY:
			error = path.SetTo("/cosmoe");
			break;
		case B_BEOS_ADDONS_DIRECTORY:
			error = path.SetTo("/cosmoe/add-ons");
			break;
		case B_BEOS_BOOT_DIRECTORY:
			error = path.SetTo("/cosmoe/boot");
			break;
		case B_BEOS_FONTS_DIRECTORY:
			error = path.SetTo("/usr/share/fonts/ttf/cosmoe");
			break;
		case B_BEOS_LIB_DIRECTORY:
			error = path.SetTo("/usr/local/lib");
			break;
 		case B_BEOS_SERVERS_DIRECTORY:
			error = path.SetTo("/usr/local/bin");
			break;
		case B_BEOS_APPS_DIRECTORY:
			error = path.SetTo("/usr/local/bin");
			break;
		case B_BEOS_BIN_DIRECTORY:
			error = path.SetTo("/bin");
			break;
		case B_BEOS_ETC_DIRECTORY:
			error = path.SetTo("/etc");
			break;
		case B_BEOS_DOCUMENTATION_DIRECTORY:
			error = path.SetTo("/boot/beos/documentation");
			break;
		case B_BEOS_PREFERENCES_DIRECTORY:
			error = path.SetTo("/boot/beos/preferences");
			break;
		case B_BEOS_TRANSLATORS_DIRECTORY:
			error = path.SetTo("/cosmoe/add-ons/Translators");
			break;
		case B_BEOS_MEDIA_NODES_DIRECTORY:
			error = path.SetTo("/cosmoe/add-ons/media");
			break;
		case B_BEOS_SOUNDS_DIRECTORY:
			error = path.SetTo("/boot/beos/etc/sounds");
			break;
		// Common directories, shared among all users.
		case B_COMMON_DIRECTORY:
			error = path.SetTo("/boot/home");
			break;
		case B_COMMON_SYSTEM_DIRECTORY:
			error = path.SetTo("/boot/home/config");
			break;
		case B_COMMON_ADDONS_DIRECTORY:
			error = path.SetTo("/boot/home/config/add-ons");
			break;
		case B_COMMON_BOOT_DIRECTORY:
			error = path.SetTo("/boot/home/config/boot");
			break;
		case B_COMMON_FONTS_DIRECTORY:
			error = path.SetTo("/usr/share/fonts/cosmoe");
			break;
		case B_COMMON_LIB_DIRECTORY:
			error = path.SetTo("/usr/lib");
			break;
		case B_COMMON_SERVERS_DIRECTORY:
			error = path.SetTo("/usr/bin");
			break;
		case B_COMMON_BIN_DIRECTORY:
			error = path.SetTo("/usr/bin");
			break;
		case B_COMMON_ETC_DIRECTORY:
			error = path.SetTo("/etc");
			break;
		case B_COMMON_DOCUMENTATION_DIRECTORY:
			error = path.SetTo("/boot/home/config/documentation");
			break;
		case B_COMMON_SETTINGS_DIRECTORY:
			error = path.SetTo("/etc");
			break;
		case B_COMMON_DEVELOP_DIRECTORY:
			error = path.SetTo("/boot/develop");
			break;
		case B_COMMON_LOG_DIRECTORY:
			error = path.SetTo("/var/log");
			break;
		case B_COMMON_SPOOL_DIRECTORY:
			error = path.SetTo("/var/spool");
			break;
		case B_COMMON_TEMP_DIRECTORY:
			error = path.SetTo("/var/tmp");
			break;
		case B_COMMON_VAR_DIRECTORY:
			error = path.SetTo("/var");
			break;
		case B_COMMON_TRANSLATORS_DIRECTORY:
			error = path.SetTo("/usr/local/share/cosmoe/add-ons/Translators");
			break;
		case B_COMMON_MEDIA_NODES_DIRECTORY:
			error = path.SetTo("/boot/home/config/add-ons/media");
			break;
		case B_COMMON_SOUNDS_DIRECTORY:
			error = path.SetTo("/boot/home/config/sounds");
			break;
		// User directories.  These are interpreted in the context
		// of the user making the find_directory call.
		case B_USER_DIRECTORY:
			error = path.SetTo("~");
			break;
		case B_USER_CONFIG_DIRECTORY:
			error = path.SetTo("/boot/home/config");
			break;
		case B_USER_ADDONS_DIRECTORY:
			error = path.SetTo("/boot/home/config/add-ons");
			break;
		case B_USER_BOOT_DIRECTORY:
			error = path.SetTo("/boot/home/config/boot");
			break;
		case B_USER_FONTS_DIRECTORY:
			error = path.SetTo("/boot/home/config/fonts");
			break;
		case B_USER_LIB_DIRECTORY:
			error = path.SetTo("/boot/home/config/lib");
			break;
		case B_USER_SETTINGS_DIRECTORY:
			error = path.SetTo("/boot/home/config/settings");
			break;
		case B_USER_DESKBAR_DIRECTORY:
			error = path.SetTo("/boot/home/config/be");
			break;
		case B_USER_PRINTERS_DIRECTORY:
			error = path.SetTo("/boot/home/config/settings/printers");
			break;
		case B_USER_TRANSLATORS_DIRECTORY:
			error = path.SetTo("/boot/home/config/add-ons/Translators");
			break;
		case B_USER_MEDIA_NODES_DIRECTORY:
			error = path.SetTo("/boot/home/config/add-ons/media");
			break;
		case B_USER_SOUNDS_DIRECTORY:
			error = path.SetTo("/boot/home/config/sounds");
			break;
		// Global directories.
		case B_APPS_DIRECTORY:
			error = path.SetTo("/usr/bin");
			break;
		case B_PREFERENCES_DIRECTORY:
			error = path.SetTo("/etc");
			break;
		case B_UTILITIES_DIRECTORY:
			error = path.SetTo("/usr/bin");
			break;
	}
	#endif
	// create the directory, if desired
	if (error == B_OK && createIt)
		create_directory(path.Path(), S_IRWXU | S_IRWXG | S_IRWXO);
	return error;
}


// find_directory
//!	Returns a path of a directory specified by a directory_which constant.
/*!	If the supplied volume ID is 
	\param which the directory_which constant specifying the directory
	\param volume the volume on which the directory is located
	\param createIt \c true, if the directory shall be created, if it doesn't
		   already exist, \c false otherwise.
	\param pathString a pointer to a buffer into which the directory path
		   shall be written.
	\param length the size of the buffer
	\return
	- \c B_OK: Everything went fine.
	- \c B_BAD_VALUE: \c NULL \a pathString.
	- \c E2BIG: Buffer is too small for path.
	- another error code
*/
status_t
find_directory(directory_which which, dev_t volume, bool createIt,
			   char *pathString, int32 length)
{
	status_t error = (pathString ? B_OK : B_BAD_VALUE);
	if (error == B_OK) {
		BPath path;
		error = find_directory(which, path, createIt, volume);
		if (error == B_OK && (int32)strlen(path.Path()) >= length)
			error = E2BIG;
		if (error == B_OK)
			strcpy(pathString, path.Path());
	}
	return error;
}

// find_directory
//!	Returns a path of a directory specified by a directory_which constant.
/*!	\param which the directory_which constant specifying the directory
	\param path a BPath object to be initialized to the directory's path
	\param createIt \c true, if the directory shall be created, if it doesn't
		   already exist, \c false otherwise.
	\param volume the volume on which the directory is located
	\return
	- \c B_OK: Everything went fine.
	- \c B_BAD_VALUE: \c NULL \a path.
	- another error code
*/
status_t
find_directory(directory_which which, BPath* path, bool createIt,
			   BVolume* volume)
{
	if (path == NULL)
		return B_BAD_VALUE;

	dev_t device = (dev_t)-1;
	if (volume && volume->InitCheck() == B_OK)
		device = volume->Device();

	status_t error = find_directory(which, *path, createIt, device);
	
	return error;
}

