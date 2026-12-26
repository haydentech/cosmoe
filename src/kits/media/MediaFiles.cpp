/*
 * Copyright 2002-2009, Haiku, Inc. All rights reserved.
 * Copyright 2026, the Cosmoe authors.
 * Distributed under the terms of the MIT License.
 *
 * Authors:
 *		Marcus Overhagen
 *		Jérôme Duval
 *
 * Cosmoe has no media_server, so this implements BMediaFiles in-process. The
 * sound events and their entry_refs are kept in the same flattened BMessage
 * that Haiku's MediaFilesManager writes to the settings directory.
 */


#include <MediaFiles.h>

#include <Directory.h>
#include <File.h>
#include <FindDirectory.h>
#include <Message.h>
#include <Path.h>
#include <String.h>

#include <MediaSounds.h>

#include <sys/stat.h>

#include <cstring>
#include <map>
#include <mutex>
#include <new>
#include <string>


const char BMediaFiles::B_SOUNDS[] = "Sounds";


namespace {

struct ItemInfo {
	ItemInfo()
		:
		gain(1.0f)
	{
	}

	entry_ref ref;
	float gain;
};

typedef std::map<std::string, ItemInfo> ItemMap;
typedef std::map<std::string, ItemMap> TypeMap;

static std::mutex sLock;
static bool sLoaded = false;
static bool sLoadedExists = false;
static time_t sLoadedMTime = 0;
static long sLoadedMTimeNsec = 0;
static off_t sLoadedSize = 0;
static TypeMap sMap;

static const char* kSettingsDirectory = "Media";
static const char* kSettingsFile = "MediaFiles";
static const uint32 kSettingsWhat = 'mfil';


static status_t
settings_path(BPath& path, bool create)
{
	status_t status = find_directory(B_USER_SETTINGS_DIRECTORY, &path, create);
	if (status != B_OK)
		return status;

	status = path.Append(kSettingsDirectory);
	if (status != B_OK)
		return status;

	if (create) {
		status = create_directory(path.Path(),
			S_IRWXU | S_IRGRP | S_IXGRP | S_IROTH | S_IXOTH);
		if (status == B_FILE_EXISTS)
			status = B_OK;
		if (status != B_OK)
			return status;
	}

	return path.Append(kSettingsFile);
}


static void
insert_defaults()
{
	static const struct {
		const char* type;
		const char* item;
	} kInitialItems[] = {
		{MEDIA_TYPE_SOUNDS, MEDIA_SOUNDS_BEEP},
		{MEDIA_TYPE_SOUNDS, MEDIA_SOUNDS_STARTUP},
		{MEDIA_TYPE_SOUNDS, MEDIA_SOUNDS_INFORMATION_ALERT},
		{MEDIA_TYPE_SOUNDS, MEDIA_SOUNDS_IMPORTANT_ALERT},
		{MEDIA_TYPE_SOUNDS, MEDIA_SOUNDS_ERROR_ALERT},
		{MEDIA_TYPE_SOUNDS, MEDIA_SOUNDS_KEY_DOWN},
		{MEDIA_TYPE_SOUNDS, MEDIA_SOUNDS_KEY_REPEAT},
		{MEDIA_TYPE_SOUNDS, MEDIA_SOUNDS_KEY_UP},
		{MEDIA_TYPE_SOUNDS, MEDIA_SOUNDS_MOUSE_DOWN},
		{MEDIA_TYPE_SOUNDS, MEDIA_SOUNDS_MOUSE_UP},
		{MEDIA_TYPE_SOUNDS, MEDIA_SOUNDS_WINDOW_ACTIVATED},
		{MEDIA_TYPE_SOUNDS, MEDIA_SOUNDS_WINDOW_CLOSE},
		{MEDIA_TYPE_SOUNDS, MEDIA_SOUNDS_WINDOW_MINIMIZED},
		{MEDIA_TYPE_SOUNDS, MEDIA_SOUNDS_WINDOW_OPEN},
		{MEDIA_TYPE_SOUNDS, MEDIA_SOUNDS_WINDOW_RESTORED},
		{MEDIA_TYPE_SOUNDS, MEDIA_SOUNDS_WINDOW_ZOOMED},
	};

	for (size_t i = 0; i < sizeof(kInitialItems) / sizeof(kInitialItems[0]);
			i++) {
		// Only add the default when the item is not already present.
		ItemMap& items = sMap[kInitialItems[i].type];
		if (items.find(kInitialItems[i].item) == items.end())
			items[kInitialItems[i].item] = ItemInfo();
	}
}


static void
load_state()
{
	BPath path;
	if (settings_path(path, false) != B_OK)
		return;

	BFile file(path.Path(), B_READ_ONLY);
	if (file.InitCheck() != B_OK)
		return;

	BMessage settings;
	if (settings.Unflatten(&file) != B_OK || settings.what != kSettingsWhat)
		return;

	BMessage items;
	for (int32 i = 0; settings.FindMessage("type items", i, &items) == B_OK;
			i++) {
		const char* type;
		if (items.FindString("type", &type) != B_OK)
			continue;

		const char* item;
		for (int32 j = 0; items.FindString("item", j, &item) == B_OK; j++) {
			const char* itemPath;
			if (items.FindString("path", j, &itemPath) != B_OK)
				continue;

			float gain;
			if (items.FindFloat("gain", j, &gain) != B_OK)
				gain = 1.0f;

			ItemInfo& info = sMap[type][item];
			if (itemPath != NULL && itemPath[0] != '\0')
				get_ref_for_path(itemPath, &info.ref);
			info.gain = gain;
		}
	}
}


static void
settings_signature(bool& exists, time_t& mtime, long& mtimeNsec,
	off_t& size)
{
	exists = false;
	mtime = 0;
	mtimeNsec = 0;
	size = 0;

	BPath path;
	if (settings_path(path, false) != B_OK)
		return;

	struct stat st;
	if (stat(path.Path(), &st) != 0)
		return;

	exists = true;
	mtime = st.st_mtime;
	size = st.st_size;
#if defined(__linux__)
	mtimeNsec = st.st_mtim.tv_nsec;
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) \
	|| defined(__OpenBSD__) || defined(__DragonFly__)
	mtimeNsec = st.st_mtimespec.tv_nsec;
#else
	mtimeNsec = 0;
#endif
}


// sLock must be held.
static void
ensure_loaded()
{
	bool exists;
	time_t mtime;
	long mtimeNsec;
	off_t size;
	settings_signature(exists, mtime, mtimeNsec, size);

	if (sLoaded && exists == sLoadedExists
		&& (!exists || (mtime == sLoadedMTime
			&& mtimeNsec == sLoadedMTimeNsec && size == sLoadedSize)))
		return;

	sLoaded = true;
	sLoadedExists = exists;
	sLoadedMTime = mtime;
	sLoadedMTimeNsec = mtimeNsec;
	sLoadedSize = size;

	sMap.clear();
	insert_defaults();
	load_state();
}


// sLock must be held.
static void
save_state()
{
	BMessage settings(kSettingsWhat);

	TypeMap::iterator typeIterator = sMap.begin();
	for (; typeIterator != sMap.end(); typeIterator++) {
		BMessage items;
		if (items.AddString("type", typeIterator->first.c_str()) != B_OK)
			continue;

		ItemMap& itemMap = typeIterator->second;
		ItemMap::iterator itemIterator = itemMap.begin();
		for (; itemIterator != itemMap.end(); itemIterator++) {
			ItemInfo& info = itemIterator->second;
			items.AddString("item", itemIterator->first.c_str());

			BPath path(&info.ref);
			items.AddString("path", path.InitCheck() == B_OK
				&& path.Path() != NULL ? path.Path() : "");
			items.AddFloat("gain", info.gain);
		}

		settings.AddMessage("type items", &items);
	}

	BPath path;
	if (settings_path(path, true) != B_OK)
		return;

	BFile file(path.Path(),
		B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
	if (file.InitCheck() != B_OK)
		return;

	if (settings.Flatten(&file) == B_OK) {
		bool exists;
		settings_signature(exists, sLoadedMTime, sLoadedMTimeNsec,
			sLoadedSize);
		sLoadedExists = exists;
	}
}


static ItemInfo*
find_item(const char* type, const char* item)
{
	TypeMap::iterator typeIterator = sMap.find(type);
	if (typeIterator == sMap.end())
		return NULL;

	ItemMap::iterator itemIterator = typeIterator->second.find(item);
	if (itemIterator == typeIterator->second.end())
		return NULL;

	return &itemIterator->second;
}

}	// namespace


BMediaFiles::BMediaFiles()
	:
	fTypeIndex(-1),
	fItemIndex(-1)
{
	std::lock_guard<std::mutex> guard(sLock);
	ensure_loaded();
}


BMediaFiles::~BMediaFiles()
{
	_ClearTypes();
	_ClearItems();
}


status_t
BMediaFiles::RewindTypes()
{
	_ClearTypes();

	std::lock_guard<std::mutex> guard(sLock);
	ensure_loaded();

	TypeMap::iterator iterator = sMap.begin();
	for (; iterator != sMap.end(); iterator++)
		fTypes.AddItem(new BString(iterator->first.c_str()));

	fTypeIndex = 0;
	return B_OK;
}


status_t
BMediaFiles::GetNextType(BString* _type)
{
	if (_type == NULL)
		return B_BAD_VALUE;

	if (fTypeIndex < 0 || fTypeIndex >= fTypes.CountItems()) {
		_ClearTypes();
		fTypeIndex = -1;
		return B_BAD_INDEX;
	}

	*_type = *(BString*)fTypes.ItemAt(fTypeIndex++);
	return B_OK;
}


status_t
BMediaFiles::RewindRefs(const char* type)
{
	_ClearItems();
	if (type == NULL)
		return B_BAD_VALUE;

	std::lock_guard<std::mutex> guard(sLock);
	ensure_loaded();

	TypeMap::iterator found = sMap.find(type);
	if (found == sMap.end())
		return B_NAME_NOT_FOUND;

	ItemMap& itemMap = found->second;
	ItemMap::iterator iterator = itemMap.begin();
	for (; iterator != itemMap.end(); iterator++)
		fItems.AddItem(new BString(iterator->first.c_str()));

	fCurrentType = type;
	fItemIndex = 0;
	return B_OK;
}


status_t
BMediaFiles::GetNextRef(BString* _type, entry_ref* _ref)
{
	if (_type == NULL)
		return B_BAD_VALUE;

	if (fItemIndex < 0 || fItemIndex >= fItems.CountItems()) {
		_ClearItems();
		fItemIndex = -1;
		return B_BAD_INDEX;
	}

	*_type = *(BString*)fItems.ItemAt(fItemIndex++);
	if (_ref != NULL)
		return GetRefFor(fCurrentType.String(), _type->String(), _ref);

	return B_OK;
}


status_t
BMediaFiles::GetRefFor(const char* type, const char* item, entry_ref* _ref)
{
	if (type == NULL || item == NULL || _ref == NULL)
		return B_BAD_VALUE;

	std::lock_guard<std::mutex> guard(sLock);
	ensure_loaded();

	ItemInfo* info = find_item(type, item);
	if (info == NULL)
		return B_NAME_NOT_FOUND;

	*_ref = info->ref;
	return B_OK;
}


status_t
BMediaFiles::GetAudioGainFor(const char* type, const char* item, float* _gain)
{
	if (type == NULL || item == NULL || _gain == NULL)
		return B_BAD_VALUE;

	std::lock_guard<std::mutex> guard(sLock);
	ensure_loaded();

	ItemInfo* info = find_item(type, item);
	if (info == NULL)
		return B_NAME_NOT_FOUND;

	*_gain = info->gain;
	return B_OK;
}


status_t
BMediaFiles::SetRefFor(const char* type, const char* item,
	const entry_ref& ref)
{
	if (type == NULL || item == NULL)
		return B_BAD_VALUE;

	BString typeString(type);
	typeString.Truncate(B_MEDIA_NAME_LENGTH);
	BString itemString(item);
	itemString.Truncate(B_MEDIA_NAME_LENGTH);

	std::lock_guard<std::mutex> guard(sLock);
	ensure_loaded();

	sMap[typeString.String()][itemString.String()].ref = ref;
	save_state();
	return B_OK;
}


status_t
BMediaFiles::SetAudioGainFor(const char* type, const char* item, float gain)
{
	if (type == NULL || item == NULL)
		return B_BAD_VALUE;

	BString typeString(type);
	typeString.Truncate(B_MEDIA_NAME_LENGTH);
	BString itemString(item);
	itemString.Truncate(B_MEDIA_NAME_LENGTH);

	std::lock_guard<std::mutex> guard(sLock);
	ensure_loaded();

	sMap[typeString.String()][itemString.String()].gain = gain;
	save_state();
	return B_OK;
}


status_t
BMediaFiles::RemoveRefFor(const char* type, const char* item,
	const entry_ref& ref)
{
	(void)ref;
	if (type == NULL || item == NULL)
		return B_BAD_VALUE;

	std::lock_guard<std::mutex> guard(sLock);
	ensure_loaded();

	ItemInfo* info = find_item(type, item);
	if (info == NULL)
		return B_NAME_NOT_FOUND;

	*info = ItemInfo();
	save_state();
	return B_OK;
}


status_t
BMediaFiles::RemoveItem(const char* type, const char* item)
{
	if (type == NULL || item == NULL)
		return B_BAD_VALUE;

	std::lock_guard<std::mutex> guard(sLock);
	ensure_loaded();

	TypeMap::iterator found = sMap.find(type);
	if (found == sMap.end())
		return B_NAME_NOT_FOUND;

	found->second.erase(item);
	if (found->second.empty())
		sMap.erase(found);

	save_state();
	return B_OK;
}


// #pragma mark - private


void
BMediaFiles::_ClearTypes()
{
	for (int32 i = 0; i < fTypes.CountItems(); i++)
		delete (BString*)fTypes.ItemAt(i);

	fTypes.MakeEmpty();
}


void
BMediaFiles::_ClearItems()
{
	for (int32 i = 0; i < fItems.CountItems(); i++)
		delete (BString*)fItems.ItemAt(i);

	fItems.MakeEmpty();
}


// #pragma mark - FBC padding


status_t
BMediaFiles::_Reserved_MediaFiles_0(void*, ...)
{
	return B_ERROR;
}


status_t BMediaFiles::_Reserved_MediaFiles_1(void*,...) { return B_ERROR; }
status_t BMediaFiles::_Reserved_MediaFiles_2(void*,...) { return B_ERROR; }
status_t BMediaFiles::_Reserved_MediaFiles_3(void*,...) { return B_ERROR; }
status_t BMediaFiles::_Reserved_MediaFiles_4(void*,...) { return B_ERROR; }
status_t BMediaFiles::_Reserved_MediaFiles_5(void*,...) { return B_ERROR; }
status_t BMediaFiles::_Reserved_MediaFiles_6(void*,...) { return B_ERROR; }
status_t BMediaFiles::_Reserved_MediaFiles_7(void*,...) { return B_ERROR; }
