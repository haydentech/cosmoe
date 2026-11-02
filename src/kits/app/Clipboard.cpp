/*
 * Copyright 2001-2009, Haiku Inc.
 * Copyright 2025, Bill Hayden
 * Distributed under the terms of the MIT License.
 *
 * Authors:
 *		Gabe Yoder (gyoder@stny.rr.com)
 *		Bill Hayden (hayden@haydentech.com)
 */


#include <Clipboard.h>

#include <Application.h>
#include <CosmoeBackendAPI.h>
#include <Message.h>
#include <OS.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <map>
#include <string>

static BClipboard sClipboard(NULL);
BClipboard *be_clipboard = &sClipboard;

using namespace BPrivate;

static const bigtime_t kClipboardRefreshInterval = 2000000; // 2 seconds

// What each clipboard last committed, all of it: the system clipboard holds
// only its text, so while that text is still there the message is this
// process's own, as Haiku's registrar keeps it (outside the class, whose
// size apps were built with)
struct CommittedData {
	BMessage message;
	std::string text;
};
static std::map<const BClipboard*, CommittedData> sCommitted;


// Watchers registered through StartWatching(). The backends only implement the
// system clipboard (they ignore BClipboard's name), so this state is process
// wide instead of per clipboard object.
struct ClipboardWatchEntry {
	ClipboardWatchEntry(BMessenger messenger)
		:
		target(messenger),
		next(NULL)
	{
	}

	BMessenger			target;
	ClipboardWatchEntry*	next;
};

static BLocker sWatchLock("clipboard watchers");
static ClipboardWatchEntry* sWatchList = NULL;
static int32 sChangeCounter = 0;
static bool sListenerInstalled = false;

static void _NotifyClipboardWatchers();
static void _ClipboardChangedCallback(void* userData);
static void _InstallClipboardListener();
static void _RemoveClipboardListener();


BClipboard::BClipboard(const char *name, bool transient)
	:
	fLock("clipboard")
{
	if (name != NULL)
		fName = strdup(name);
	else
		fName = strdup("system");

	fData = NULL;  // Delay allocation until first use
	fCount = 0;
	fLastDownloadTime = 0;
	fHaveCachedData = false;
	fLastUploadedText = NULL;
	fLastUploadedLength = 0;
	fLastChangeCount = sChangeCounter;
}


BClipboard::~BClipboard()
{
	free(fLastUploadedText);
	free(fName);
	delete fData;
}


const char *
BClipboard::Name() const
{
	return (const char *)fName;
}


/*!	\brief Returns the (locally cached) number of commits to the clipboard.

	The returned value is the number of successful Commit() invocations for
	the clipboard represented by this object, either invoked on this object
	or another (even from another application).

	\return The number of commits to the clipboard.
*/
uint32
BClipboard::LocalCount() const
{
	return fCount;
}


/*!	\brief Returns the number of commits to the clipboard.

	The returned value is the number of successful Commit() invocations for
	the clipboard represented by this object, either invoked on this object
	or another (even from another application). This method retrieves the
	value directly from the system service managing the clipboards, so it is
	more expensive, but more up-to-date than LocalCount(), which returns a
	locally cached value.

	\return The number of commits to the clipboard.
*/
uint32
BClipboard::SystemCount() const
{
	// In our serverless implementation, SystemCount() is the same as LocalCount()
	return fCount;
}


status_t
BClipboard::StartWatching(BMessenger target)
{
	if (!target.IsValid())
		return B_BAD_VALUE;

	if (!sWatchLock.Lock())
		return B_ERROR;

	bool found = false;
	for (ClipboardWatchEntry* entry = sWatchList; entry != NULL;
			entry = entry->next) {
		if (entry->target == target) {
			found = true;
			break;
		}
	}

	if (!found) {
		ClipboardWatchEntry* entry = new ClipboardWatchEntry(target);
		entry->next = sWatchList;
		sWatchList = entry;
	}

	sWatchLock.Unlock();

	// Without a backend that can observe other applications, watchers are
	// still notified about commits made by this application.
	_InstallClipboardListener();

	return B_OK;
}


status_t
BClipboard::StopWatching(BMessenger target)
{
	if (!target.IsValid())
		return B_BAD_VALUE;

	if (!sWatchLock.Lock())
		return B_ERROR;

	ClipboardWatchEntry** link = &sWatchList;
	while (*link != NULL && !((*link)->target == target))
		link = &(*link)->next;

	ClipboardWatchEntry* entry = *link;
	if (entry == NULL) {
		sWatchLock.Unlock();
		return B_BAD_VALUE;
	}

	*link = entry->next;
	bool lastOne = sWatchList == NULL;
	sWatchLock.Unlock();

	delete entry;

	if (lastOne)
		_RemoveClipboardListener();

	return B_OK;
}


bool
BClipboard::Lock()
{
	// Will this work correctly if clipboard is deleted while still waiting on
	// fLock.Lock() ?
	bool locked = fLock.Lock();

	if (locked) {
		// A noticed change means the system clipboard may no longer hold what
		// we last saw, so bypass the refresh interval and look again. The
		// download itself keeps our local data when the system text is still
		// the text we uploaded (Tracker's file references, for example).
		if (sWatchLock.Lock()) {
			if (sChangeCounter != fLastChangeCount) {
				fLastChangeCount = sChangeCounter;
				fLastDownloadTime = 0;
			}
			sWatchLock.Unlock();
		}

		(void)_DownloadFromSystem(false);
	}

	return locked;
}


void
BClipboard::Unlock()
{
	fLock.Unlock();
}


bool
BClipboard::IsLocked() const
{
	return fLock.IsLocked();
}


status_t
BClipboard::Clear()
{
	if (!_AssertLocked())
		return B_NOT_ALLOWED;

	_EnsureDataAllocated();
	return fData->MakeEmpty();
}


status_t
BClipboard::Commit()
{
	return Commit(false);
}


status_t
BClipboard::Commit(bool failIfChanged)
{
	if (!_AssertLocked())
		return B_NOT_ALLOWED;

	// Note: failIfChanged is not supported in the direct X11 backend
	// implementation as we don't have a clipboard server tracking versions
	(void)failIfChanged;

	return _UploadToSystem();
}


status_t
BClipboard::Revert()
{
	if (!_AssertLocked())
		return B_NOT_ALLOWED;

	_EnsureDataAllocated();
	status_t status = fData->MakeEmpty();

	//TODO get the data here
	if (status == B_OK)
		status = _DownloadFromSystem(true);

	return status;
}


BMessenger
BClipboard::DataSource() const
{
	return fDataSource;
}


BMessage *
BClipboard::Data() const
{
	if (!_AssertLocked())
		return NULL;

	const_cast<BClipboard*>(this)->_EnsureDataAllocated();
	return fData;
}


//	#pragma mark - Private methods


BClipboard::BClipboard(const BClipboard &)
{
	// This is private, and I don't use it, so I'm not going to implement it
}


BClipboard & BClipboard::operator=(const BClipboard &)
{
	// This is private, and I don't use it, so I'm not going to implement it
	return *this;
}


void BClipboard::_ReservedClipboard1() {}
void BClipboard::_ReservedClipboard2() {}
void BClipboard::_ReservedClipboard3() {}


bool
BClipboard::_AssertLocked() const
{
	// This function is for jumping to the debugger if not locked
	if (!fLock.IsLocked()) {
		debugger("The clipboard must be locked before proceeding.");
		return false;
	}
	return true;
}


void
BClipboard::_EnsureDataAllocated()
{
	if (fData == NULL)
		fData = new BMessage();
}


status_t
BClipboard::_DownloadFromSystem(bool force)
{
	_EnsureDataAllocated();

	bigtime_t now = system_time();
	if (!force && fHaveCachedData
		&& now - fLastDownloadTime < kClipboardRefreshInterval)
		return B_OK;

	// Get clipboard text from backend
	if (!be_app)
		return B_ERROR;

	cosmoe_display_t display = be_app->Display();
	if (!display)
		return B_ERROR;

	size_t length = 0;
	char* text = cosmoe_display_get_clipboard_text(display, &length);
	std::map<const BClipboard*, CommittedData>::iterator committed
		= sCommitted.find(this);
	if (committed != sCommitted.end()) {
		if (committed->second.text == std::string(text != NULL ? text : "",
				text != NULL ? length : 0)) {
			free(text);
			*fData = committed->second.message;
			fLastDownloadTime = now;
			fHaveCachedData = true;
			return B_OK;
		}
		// someone else's now
		sCommitted.erase(committed);
	}
	if (!text) {
		fData->MakeEmpty();
		fLastDownloadTime = now;
		return B_OK;
	}

	// Clear current data
	fData->MakeEmpty();

	// Add text data to the BMessage
	status_t status = B_OK;
	if (text != NULL)
		status = fData->AddData("text/plain", B_MIME_TYPE, text, length);
	free(text);

	if (status == B_OK) {
		// Whatever is in the text clipboard now did not come from us
		_SetLastUploadedText(NULL, 0);
		fLastDownloadTime = now;
		fHaveCachedData = true;
	}

	return status;
}


status_t
BClipboard::_UploadToSystem()
{
	_EnsureDataAllocated();
	
	// Get text from the BMessage (none: the system clipboard emptied, as
	// it is this process's now)
	const char* text = "";
	ssize_t length = 0;
	
	if (fData->FindData("text/plain", B_MIME_TYPE, (const void**)&text, &length) != B_OK) {
		text = "";
		length = 0;
	}

	// Upload to backend
	if (!be_app)
		return B_ERROR;

	cosmoe_display_t display = be_app->Display();
	if (!display)
		return B_ERROR;

	if (length > 0) {
		int result = cosmoe_display_set_clipboard_text(display, text, length);
		if (result != 0)
		return B_ERROR;
	CommittedData& committed = sCommitted[this];
	committed.message = *fData;
	committed.text.assign(text, length);

		_SetLastUploadedText(text, length);
	} else {
		// The message has no text flavor (Tracker's file references, for
		// example). The backend can only hold text, so have it drop its
		// text to match this message. If the backend can't clear it, keep
		// track of what it currently holds so that a change made by
		// another application is still detected as such.
		if (cosmoe_display_set_clipboard_text(display, "", 0) == 0) {
			_SetLastUploadedText(NULL, 0);
		} else {
			size_t currentLength = 0;
			char* current = cosmoe_display_get_clipboard_text(display,
				&currentLength);
			_SetLastUploadedText(current, currentLength);
			free(current);
		}
	}

	// Increment commit count
	fCount++;
	fLastDownloadTime = system_time();
	fHaveCachedData = true;

	// Commit() is a clipboard change even when the backend will not report one
	// (a second copy by the same X11 selection owner, for example).
	_NotifyClipboardWatchers();

	return B_OK;
}


bool
BClipboard::_SystemTextMatches(const char* text, size_t length) const
{
	if (length != fLastUploadedLength)
		return false;

	if (length == 0)
		return true;

	return fLastUploadedText != NULL
		&& memcmp(fLastUploadedText, text, length) == 0;
}


void
BClipboard::_SetLastUploadedText(const char* text, size_t length)
{
	free(fLastUploadedText);
	fLastUploadedText = NULL;
	fLastUploadedLength = 0;

	if (text == NULL || length == 0)
		return;

	fLastUploadedText = (char*)malloc(length);
	if (fLastUploadedText == NULL)
		return;

	memcpy(fLastUploadedText, text, length);
	fLastUploadedLength = length;
}


/*!	Sends B_CLIPBOARD_CHANGED to every watcher registered with
	StartWatching().

	This runs on the backend's display thread as well as from Commit(), so it
	must not hold the clipboard lock. The targets are copied out under
	sWatchLock and the messages are sent after it is released.
*/
static void
_NotifyClipboardWatchers()
{
	if (!sWatchLock.Lock())
		return;

	sChangeCounter++;

	int32 count = 0;
	for (ClipboardWatchEntry* entry = sWatchList; entry != NULL;
			entry = entry->next)
		count++;

	BMessenger* targets = NULL;
	if (count > 0)
		targets = new BMessenger[count];

	int32 copied = 0;
	if (targets != NULL) {
		for (ClipboardWatchEntry* entry = sWatchList; entry != NULL
				&& copied < count; entry = entry->next)
			targets[copied++] = entry->target;
	}

	sWatchLock.Unlock();

	if (targets == NULL)
		return;

	BMessage message(B_CLIPBOARD_CHANGED);
	for (int32 index = 0; index < copied; index++)
		targets[index].SendMessage(&message);

	delete[] targets;
}


static void
_ClipboardChangedCallback(void* userData)
{
	(void)userData;

	_NotifyClipboardWatchers();
}


static void
_InstallClipboardListener()
{
	if (sWatchLock.Lock()) {
		if (sListenerInstalled) {
			sWatchLock.Unlock();
			return;
		}
		sListenerInstalled = true;
		sWatchLock.Unlock();
	}

	status_t status = B_NO_INIT;
	if (be_app != NULL) {
		cosmoe_display_t display = be_app->Display();
		if (display != NULL)
			status = cosmoe_display_set_clipboard_listener(display,
				_ClipboardChangedCallback, NULL);
	}

	// A backend that cannot observe other applications is simply tried again
	// by the next StartWatching().
	if (status != B_OK && sWatchLock.Lock()) {
		sListenerInstalled = false;
		sWatchLock.Unlock();
	}
}


static void
_RemoveClipboardListener()
{
	if (sWatchLock.Lock()) {
		if (!sListenerInstalled) {
			sWatchLock.Unlock();
			return;
		}
		sListenerInstalled = false;
		sWatchLock.Unlock();
	}

	if (be_app == NULL)
		return;

	cosmoe_display_t display = be_app->Display();
	if (display != NULL)
		cosmoe_display_clear_clipboard_listener(display);
}
