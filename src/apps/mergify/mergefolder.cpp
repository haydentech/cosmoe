#include "mergefolder.h"
#include "mergewindow.h"

#include "FindHelpers.h"
#include "IconOutlineListView.h"
#include "IconTab.h"
#include "IconTabView.h"
#include "OverviewMapView.h"
#include "mergefile.h"
#include "VectorImageButton.h"

#include <algorithm>
#include <ctype.h>
#include <errno.h>
#include <cstring>
#include <new>
#include <optional>
#include <stdio.h>
#include <string>
#include <vector>

#include <Application.h>
#include <AppFileInfo.h>
#include <Bitmap.h>
#include <Catalog.h>
#include <Clipboard.h>
#include <ControlLook.h>
#include <Directory.h>
#include <Entry.h>
#include <File.h>
#include <FilePanel.h>
#include <GroupLayout.h>
#include <GroupView.h>
#include <IconUtils.h>
#include <LayoutBuilder.h>
#include <Message.h>
#include <MenuItem.h>
#include <MessageFilter.h>
#include <Messenger.h>
#include <Path.h>
#include <PopUpMenu.h>
#include <ScrollBar.h>
#include <ScrollView.h>
#include <SplitView.h>
#include <String.h>
#include <SymLink.h>
#include <TextControl.h>
#include <View.h>
#include <sys/stat.h>

#include <tracker_private.h>


#undef B_TRANSLATION_CONTEXT
#define B_TRANSLATION_CONTEXT "MergeFolderView"




#ifdef __HAIKU__
extern status_t
GetAppIcon(const char* iconName, icon_size which, BBitmap* icon);
#endif


namespace {

const uint32 BROWSE_LEFT_FOLDER = 'BrLf';
const uint32 BROWSE_RIGHT_FOLDER = 'BrRt';
const uint32 SELECT_LEFT_FOLDER = 'SlLf';
const uint32 SELECT_RIGHT_FOLDER = 'SlRt';
const uint32 LOAD_DIRECTORY = 'LdDr';
const uint32 OPEN_LEFT_FILE = 'OpLf';
const uint32 OPEN_RIGHT_FILE = 'OpRt';
const uint32 UPDATE_OVERVIEW_MAPS = 'UpOv';
const uint32 COPY_PATH_TO_CLIPBOARD = 'CpPt';
const uint32 OPEN_CONTAINING_FOLDER = 'OpCf';
const uint32 REEVALUATE_SELECTED = 'RvSl';


class MergeOutlineItem : public BIconStringItem {
public:
	enum Appearance {
		NORMAL,
		ADDED,
		MISSING,
		MODIFIED
	};

	MergeOutlineItem(const char* name, const BBitmap* icon,
		const BString& relativePath, bool isDirectory, Appearance appearance,
		int32 outlineLevel)
		:
		BIconStringItem(name, NULL, outlineLevel, true),
		fRelativePath(relativePath),
		fIsDirectory(isDirectory),
		fAppearance(appearance)
	{
		SetSharedIcon(icon);
	}

	void DrawItem(BView* owner, BRect frame, bool complete = false) override
	{
		if (owner == NULL)
			return;

		owner->PushState();
		BFont font;
		owner->GetFont(&font);

		if (fAppearance == ADDED || fAppearance == MODIFIED) {
			font.SetFace(B_BOLD_FACE | (font.Face() & ~B_REGULAR_FACE));
			if (fAppearance == ADDED)
				owner->SetHighColor(0, 128, 0);
			else
				owner->SetHighColor(0, 0, 255);
		} else if (fAppearance == MISSING) {
			owner->SetHighColor(128, 128, 128);
		}
		owner->SetFont(&font);

		BIconStringItem::DrawItem(owner, frame, complete);

		if (fAppearance == MISSING) {
			float textLeft = frame.left
				+ be_control_look->DefaultLabelSpacing();
			if (Icon() != NULL) {
				textLeft += 16.0f
					+ be_control_look->DefaultLabelSpacing() + 1.0f;
			}
			float baseline = frame.top + BaselineOffset();
			float strikeY = baseline - font.Size() * 0.35f;
			owner->StrokeLine(BPoint(textLeft, strikeY),
				BPoint(textLeft + font.StringWidth(Text()), strikeY));
		}

		owner->PopState();
	}

	const BString& RelativePath() const
	{
		return fRelativePath;
	}

	bool IsDirectoryEntry() const
	{
		return fIsDirectory;
	}

	bool IsDifferent() const
	{
		return fAppearance != NORMAL;
	}

	Appearance AppearanceKind() const
	{
		return fAppearance;
	}

	void SetAppearance(Appearance appearance)
	{
		fAppearance = appearance;
	}

private:
	BString fRelativePath;
	bool fIsDirectory;
	Appearance fAppearance;
};


class SynchronizedOutlineListView : public BIconOutlineListView {
public:
	SynchronizedOutlineListView(const char* name)
		:
		BIconOutlineListView(name, B_MULTIPLE_SELECTION_LIST),
		fOther(NULL),
		fOwner(NULL),
		fSide(0),
		fSyncing(false)
	{
	}

	void SetOther(SynchronizedOutlineListView* other)
	{
		fOther = other;
	}

	void SetOwner(MergeFolderView* owner, int32 side)
	{
		fOwner = owner;
		fSide = side;
	}

	void MouseDown(BPoint where) override
	{
		BMessage* message = Window() != NULL ? Window()->CurrentMessage() : NULL;
		int32 buttons = 0;
		if (message == NULL
			|| message->FindInt32("buttons", &buttons) != B_OK) {
			buttons = B_PRIMARY_MOUSE_BUTTON;
		}
		if ((buttons & B_SECONDARY_MOUSE_BUTTON) == 0) {
			BIconOutlineListView::MouseDown(where);
			return;
		}

		MakeFocus();
		int32 index = IndexOf(where);
		if (index < 0)
			return;

		if (!IsItemSelected(index)) {
			DeselectAll();
			Select(index);
		}
		BPoint screenWhere = ConvertToScreen(where);
		if (fOwner != NULL)
			fOwner->ShowContextMenu(fSide, screenWhere, index);
		MakeFocus();
	}

	void ExpandOrCollapse(BListItem* item, bool expand) override
	{
		BOutlineListView::ExpandOrCollapse(item, expand);
		if (fOwner != NULL)
			fOwner->RequestOverviewUpdate();
		if (fOther == NULL || fSyncing)
			return;

		MergeOutlineItem* mergeItem = dynamic_cast<MergeOutlineItem*>(item);
		if (mergeItem == NULL || !mergeItem->IsDirectoryEntry())
			return;

		BListItem* pairedItem = fOther->FindItem(mergeItem->RelativePath());
		if (pairedItem != NULL)
			fOther->SetExpandedFromPeer(pairedItem, expand);
	}

	void FrameResized(float width, float height) override
	{
		BIconOutlineListView::FrameResized(width, height);
		if (fOwner != NULL)
			fOwner->UpdateOverviewViewport();
	}

	void ScrollTo(BPoint where) override
	{
		BIconOutlineListView::ScrollTo(where);
		if (fOwner != NULL)
			fOwner->UpdateOverviewViewport();
		if (fOther == NULL || fSyncing || fOther->fSyncing)
			return;

		BScrollBar* bar = fOther->ScrollBar(B_VERTICAL);
		if (bar == NULL)
			return;

		float minimum;
		float maximum;
		bar->GetRange(&minimum, &maximum);
		fSyncing = true;
		bar->SetValue(std::max(minimum,
			std::min(Bounds().top, maximum)));
		fSyncing = false;
	}

	void SelectionChanged() override
	{
		BIconOutlineListView::SelectionChanged();
		if (fSyncing || (fOther != NULL && fOther->fSyncing))
			return;
		if (fOther != NULL) {
			fSyncing = true;
			fOther->DeselectAll();
			for (int32 i = 0; i < CountItems(); i++) {
				if (!IsItemSelected(i))
					continue;
				MergeOutlineItem* selected
					= dynamic_cast<MergeOutlineItem*>(ItemAt(i));
				if (selected == NULL)
					continue;
				BListItem* peer = fOther->FindItem(selected->RelativePath());
				int32 index = fOther->IndexOf(peer);
				if (index >= 0)
					fOther->Select(index, true);
			}
			fSyncing = false;
		}
		_NotifyNavigationState();
	}

	void MakeFocus(bool focus = true) override
	{
		BIconOutlineListView::MakeFocus(focus);
		if (focus && fOwner != NULL)
			fOwner->SetFocusedSide(fSide);
		_NotifyNavigationState();
	}

private:
	void _NotifyNavigationState()
	{
		MergeWindow* window = dynamic_cast<MergeWindow*>(Window());
		if (window != NULL)
			window->UpdateNavigationState();
	}

	BListItem* FindItem(const BString& relativePath) const
	{
		for (int32 i = 0; i < FullListCountItems(); i++) {
			MergeOutlineItem* item
				= dynamic_cast<MergeOutlineItem*>(FullListItemAt(i));
			if (item != NULL && item->RelativePath() == relativePath)
				return item;
		}

		return NULL;
	}

	void SetExpandedFromPeer(BListItem* item, bool expand)
	{
		if (item == NULL || item->IsExpanded() == expand)
			return;

		fSyncing = true;
		BOutlineListView::ExpandOrCollapse(item, expand);
		fSyncing = false;
	}

	SynchronizedOutlineListView* fOther;
	MergeFolderView* fOwner;
	int32 fSide;
	bool fSyncing;
};


struct DirectoryEntry {
	DirectoryEntry(const entry_ref& reference, const char* entryPath,
		const char* entryName,
		bool directory, bool symlink, bool regularFile, off_t fileSize,
		dev_t device, ino_t node)
		:
		ref(reference),
		path(entryPath),
		name(entryName),
		isDirectory(directory),
		isSymlink(symlink),
		isRegularFile(regularFile),
		size(fileSize),
		device(device),
		node(node)
	{
	}

	entry_ref ref;
	std::string path;
	std::string name;
	bool isDirectory;
	bool isSymlink;
	bool isRegularFile;
	off_t size;
	dev_t device;
	ino_t node;
};


status_t
LoadAppIcon(const char* resourceName, icon_size size, BBitmap* bitmap)
{
#if !defined(__HAIKU__)
	return BIconUtils::GetAppIcon(resourceName, size, bitmap);
#else
	return GetAppIcon(resourceName, size, bitmap);
#endif
}


status_t
ReadDirectoryEntries(BDirectory* directory,
	std::vector<DirectoryEntry>& entries)
{
	if (directory == NULL)
		return B_OK;

	while (true) {
		entry_ref ref;
		status_t status = directory->GetNextRef(&ref);
		if (status == B_ENTRY_NOT_FOUND)
			break;
		if (status != B_OK)
			return status;

		BPath entryPath(&ref);
		status = entryPath.InitCheck();
		if (status != B_OK) {
			fprintf(stderr, "Unable to initialize directory entry '%s': %d\n",
				ref.name, status);
			continue;
		}

		const char* name = entryPath.Leaf();
		if (name == NULL) {
			fprintf(stderr, "Unable to get directory entry name: %s\n",
				ref.name);
			continue;
		}

		struct stat entryStat;
		if (lstat(entryPath.Path(), &entryStat) != 0) {
			int error = errno;
			fprintf(stderr, "Unable to stat directory entry '%s': %d\n",
				name, error);
			continue;
		}

		const bool isSymlink = S_ISLNK(entryStat.st_mode);
		bool isDirectory = S_ISDIR(entryStat.st_mode);
		if (isSymlink) {
			struct stat targetStat;
			if (stat(entryPath.Path(), &targetStat) == 0) {
				isDirectory = S_ISDIR(targetStat.st_mode);
			}
		}
		entries.emplace_back(ref, entryPath.Path(), name, isDirectory, isSymlink,
			S_ISREG(entryStat.st_mode), entryStat.st_size, entryStat.st_dev,
			entryStat.st_ino);
	}

	std::sort(entries.begin(), entries.end(),
		[](const DirectoryEntry& left, const DirectoryEntry& right) {
			return left.name < right.name;
		});

	return B_OK;
}


status_t
RemoveEntryRecursive(const char* path)
{
	struct stat entryStat;
	if (lstat(path, &entryStat) != 0) {
		if (errno == ENOENT)
			return B_OK;
		fprintf(stderr, "Unable to inspect '%s': %d\n", path, errno);
		return B_ERROR;
	}

	if (S_ISDIR(entryStat.st_mode)) {
		BDirectory directory(path);
		status_t status = directory.InitCheck();
		if (status != B_OK)
			return status;
		std::vector<DirectoryEntry> entries;
		status = ReadDirectoryEntries(&directory, entries);
		if (status != B_OK)
			return status;
		for (const DirectoryEntry& entry : entries) {
			std::string childPath(path);
			childPath += "/";
			childPath += entry.name;
			status = RemoveEntryRecursive(childPath.c_str());
			if (status != B_OK)
				return status;
		}
	}

	BEntry entry(path, false);
	status_t status = entry.InitCheck();
	if (status != B_OK)
		return status;
	return entry.Remove();
}


status_t
EnsureDirectory(const char* path, mode_t mode)
{
	struct stat entryStat;
	if (lstat(path, &entryStat) == 0) {
		if (S_ISDIR(entryStat.st_mode))
			return B_OK;
		status_t status = RemoveEntryRecursive(path);
		if (status != B_OK)
			return status;
	} else if (errno != ENOENT) {
		fprintf(stderr, "Unable to inspect '%s': %d\n", path, errno);
		return B_ERROR;
	}

	status_t status = create_directory(path, mode & 0777);
	if (status != B_OK)
		fprintf(stderr, "Unable to create directory '%s': %d\n", path,
			status);
	return status;
}


status_t
CopySymlink(const char* source, const char* destination)
{
	BSymLink link(source);
	status_t status = link.InitCheck();
	if (status != B_OK)
		return status;
	char target[B_PATH_NAME_LENGTH];
	ssize_t length = link.ReadLink(target, sizeof(target) - 1);
	if (length < 0)
		return (status_t)length;
	target[length] = '\0';

	status = RemoveEntryRecursive(destination);
	if (status != B_OK)
		return status;
	return BDirectory().CreateSymLink(destination, target, NULL);
}


status_t
CopyFileContents(const char* source, const char* destination, mode_t mode)
{
	status_t status = RemoveEntryRecursive(destination);
	if (status != B_OK)
		return status;

	BFile sourceFile(source, B_READ_ONLY);
	status = sourceFile.InitCheck();
	if (status != B_OK) {
		fprintf(stderr, "Unable to open source file '%s': %d\n", source,
			status);
		return status;
	}
	BFile destinationFile(destination,
		B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
	status = destinationFile.InitCheck();
	if (status != B_OK) {
		fprintf(stderr, "Unable to create destination file '%s': %d\n",
			destination, status);
		return status;
	}

	char buffer[64 * 1024];
	while (true) {
		ssize_t bytesRead = sourceFile.Read(buffer, sizeof(buffer));
		if (bytesRead < 0)
			return (status_t)bytesRead;
		if (bytesRead == 0)
			break;
		ssize_t written = 0;
		while (written < bytesRead) {
			ssize_t result = destinationFile.Write(buffer + written,
				bytesRead - written);
			if (result <= 0)
				return result < 0 ? (status_t)result : B_IO_ERROR;
			written += result;
		}
	}
	status = destinationFile.Sync();
	if (status != B_OK)
		return status;

	BEntry entry(destination);
	if (entry.InitCheck() == B_OK)
		entry.SetPermissions(mode & 0777);
	return B_OK;
}


status_t
CopyEntry(const char* source, const char* destination)
{
	struct stat sourceStat;
	if (lstat(source, &sourceStat) != 0) {
		fprintf(stderr, "Unable to inspect '%s': %d\n", source, errno);
		return B_ERROR;
	}

	struct stat destinationStat;
	if (lstat(destination, &destinationStat) == 0
		&& destinationStat.st_dev == sourceStat.st_dev
		&& destinationStat.st_ino == sourceStat.st_ino) {
		return B_OK;
	}

	if (S_ISLNK(sourceStat.st_mode))
		return CopySymlink(source, destination);

	if (S_ISDIR(sourceStat.st_mode)) {
		size_t sourceLength = strlen(source);
		if (sourceLength > 0 && strncmp(source, destination, sourceLength) == 0
			&& destination[sourceLength] == '/') {
			fprintf(stderr, "Cannot copy directory '%s' into itself\n", source);
			return B_BAD_VALUE;
		}
		status_t status = EnsureDirectory(destination, sourceStat.st_mode);
		if (status != B_OK)
			return status;

		BDirectory directory(source);
		status = directory.InitCheck();
		if (status != B_OK)
			return status;
		std::vector<DirectoryEntry> entries;
		status = ReadDirectoryEntries(&directory, entries);
		if (status != B_OK)
			return status;
		for (const DirectoryEntry& entry : entries) {
			std::string sourceChild(source);
			sourceChild += "/";
			sourceChild += entry.name;
			std::string destinationChild(destination);
			destinationChild += "/";
			destinationChild += entry.name;
			status = CopyEntry(sourceChild.c_str(), destinationChild.c_str());
			if (status != B_OK)
				return status;
		}
		BEntry directoryEntry(destination);
		if (directoryEntry.InitCheck() == B_OK)
			directoryEntry.SetPermissions(sourceStat.st_mode & 0777);
		return B_OK;
	}

	if (S_ISREG(sourceStat.st_mode))
		return CopyFileContents(source, destination, sourceStat.st_mode);

	fprintf(stderr, "Skipping unsupported entry '%s'\n", source);
	return B_OK;
}


void
SetCopiedAppearance(BIconOutlineListView* list, const BString& relativePath)
{
	if (list == NULL)
		return;
	const char* base = relativePath.String();
	size_t baseLength = relativePath.Length();
	for (int32 i = 0; i < list->FullListCountItems(); i++) {
		MergeOutlineItem* item = dynamic_cast<MergeOutlineItem*>(
			list->FullListItemAt(i));
		if (item == NULL)
			continue;
		const char* itemPath = item->RelativePath().String();
		bool matches = strcmp(itemPath, base) == 0
			|| (strncmp(itemPath, base, baseLength) == 0
				&& itemPath[baseLength] == '/');
		if (!matches || !item->IsDifferent())
			continue;
		item->SetAppearance(MergeOutlineItem::NORMAL);
		int32 index = list->IndexOf(item);
		if (index >= 0)
			list->InvalidateItem(index);
	}
}


status_t
FilesDiffer(const DirectoryEntry& left, const DirectoryEntry& right,
	bool& differs)
{
	differs = false;
	if (left.size != right.size) {
		differs = true;
		return B_OK;
	}

	if (left.device == right.device && left.node == right.node)
		return B_OK;

	BFile leftFile(left.path.c_str(), B_READ_ONLY);
	status_t status = leftFile.InitCheck();
	if (status != B_OK)
		return status;

	BFile rightFile(right.path.c_str(), B_READ_ONLY);
	status = rightFile.InitCheck();
	if (status != B_OK)
		return status;

	char leftBuffer[64 * 1024];
	char rightBuffer[64 * 1024];
	for (off_t offset = 0; offset < left.size;) {
		size_t bytesToRead = static_cast<size_t>(
			std::min<off_t>(left.size - offset, sizeof(leftBuffer)));
		ssize_t leftBytes = leftFile.ReadAt(offset, leftBuffer, bytesToRead);
		if (leftBytes < 0)
			return static_cast<status_t>(leftBytes);
		ssize_t rightBytes = rightFile.ReadAt(offset, rightBuffer, bytesToRead);
		if (rightBytes < 0)
			return static_cast<status_t>(rightBytes);
		if (leftBytes != static_cast<ssize_t>(bytesToRead)
			|| rightBytes != static_cast<ssize_t>(bytesToRead)) {
			return B_IO_ERROR;
		}

		if (std::memcmp(leftBuffer, rightBuffer, bytesToRead) != 0) {
			differs = true;
			return B_OK;
		}
		offset += bytesToRead;
	}

	return B_OK;
}


bool
ReadEntryFromPath(const BString& path, DirectoryEntry& entry, bool& exists)
{
	exists = false;
	struct stat entryStat;
	if (lstat(path.String(), &entryStat) != 0)
		return errno == ENOENT;

	const char* fullPath = path.String();
	const char* leaf = strrchr(fullPath, '/');
	leaf = leaf != NULL ? leaf + 1 : fullPath;
	const bool isSymlink = S_ISLNK(entryStat.st_mode);
	bool isDirectory = S_ISDIR(entryStat.st_mode);
	if (isSymlink) {
		struct stat targetStat;
		if (stat(fullPath, &targetStat) == 0)
			isDirectory = S_ISDIR(targetStat.st_mode);
	}
	entry = DirectoryEntry(entry_ref(), fullPath, leaf, isDirectory, isSymlink,
		S_ISREG(entryStat.st_mode), entryStat.st_size, entryStat.st_dev,
		entryStat.st_ino);
	exists = true;
	return true;
}


void
EvaluateAppearances(const DirectoryEntry* left, const DirectoryEntry* right,
	MergeOutlineItem::Appearance& leftAppearance,
	MergeOutlineItem::Appearance& rightAppearance)
{
	leftAppearance = MergeOutlineItem::NORMAL;
	rightAppearance = MergeOutlineItem::NORMAL;
	if (left == NULL && right == NULL)
		return;
	if (left == NULL) {
		rightAppearance = MergeOutlineItem::ADDED;
		leftAppearance = MergeOutlineItem::MISSING;
	} else if (right == NULL) {
		leftAppearance = MergeOutlineItem::ADDED;
		rightAppearance = MergeOutlineItem::MISSING;
	} else if (left->isDirectory != right->isDirectory
		|| left->isSymlink != right->isSymlink) {
		leftAppearance = MergeOutlineItem::ADDED;
		rightAppearance = MergeOutlineItem::ADDED;
	} else if (!left->isDirectory && !left->isSymlink
		&& left->isRegularFile && right->isRegularFile) {
		bool filesDiffer = false;
		status_t status = FilesDiffer(*left, *right, filesDiffer);
		if (status != B_OK) {
			fprintf(stderr, "Unable to compare file '%s': %d\n",
				left->name.c_str(), status);
		}
		if (filesDiffer) {
			leftAppearance = MergeOutlineItem::MODIFIED;
			rightAppearance = MergeOutlineItem::MODIFIED;
		}
	}
}


MergeOutlineItem*
FindFolderItemForPath(BIconOutlineListView* list, const BString& relativePath)
{
	if (list == NULL)
		return NULL;
	for (int32 i = 0; i < list->FullListCountItems(); i++) {
		MergeOutlineItem* item
			= dynamic_cast<MergeOutlineItem*>(list->FullListItemAt(i));
		if (item != NULL && item->RelativePath() == relativePath)
			return item;
	}
	return NULL;
}


status_t
AddComparisonItem(BIconOutlineListView* list, const std::string& name,
	const BString& relativePath, bool isDirectory,
	MergeOutlineItem::Appearance appearance,
	const BBitmap* folderIcon, const BBitmap* fileIcon, int32 outlineLevel)
{
	const BBitmap* icon = isDirectory ? folderIcon : fileIcon;
	MergeOutlineItem* item = new(std::nothrow) MergeOutlineItem(name.c_str(),
		icon, relativePath, isDirectory, appearance, outlineLevel);
	if (item == NULL)
		return B_NO_MEMORY;

	if (!list->AddItem(item)) {
		delete item;
		return B_NO_MEMORY;
	}

	return B_OK;
}


status_t
AddComparedDirectoryContents(BIconOutlineListView* leftList,
	BIconOutlineListView* rightList, BDirectory* leftDirectory,
	BDirectory* rightDirectory, const BString& parentPath, int32 outlineLevel,
	const BBitmap* folderIcon, const BBitmap* fileIcon,
	const FilenameFilterList& filenameFilters)
{
	std::vector<DirectoryEntry> leftEntries;
	std::vector<DirectoryEntry> rightEntries;
	status_t status = ReadDirectoryEntries(leftDirectory, leftEntries);
	if (status != B_OK)
		return status;
	status = ReadDirectoryEntries(rightDirectory, rightEntries);
	if (status != B_OK)
		return status;

	size_t leftIndex = 0;
	size_t rightIndex = 0;
	while (leftIndex < leftEntries.size()
		|| rightIndex < rightEntries.size()) {
		const DirectoryEntry* leftEntry = leftIndex < leftEntries.size()
			? &leftEntries[leftIndex] : NULL;
		const DirectoryEntry* rightEntry = rightIndex < rightEntries.size()
			? &rightEntries[rightIndex] : NULL;
		bool leftOnly = rightEntry == NULL
			|| (leftEntry != NULL && leftEntry->name < rightEntry->name);
		bool rightOnly = leftEntry == NULL
			|| (rightEntry != NULL && rightEntry->name < leftEntry->name);

		if (leftOnly)
			rightEntry = NULL;
		else if (rightOnly)
			leftEntry = NULL;

		const std::string& name = leftEntry != NULL
			? leftEntry->name : rightEntry->name;
		if (FilenameFiltersExclude(filenameFilters, name.c_str())) {
			if (leftEntry != NULL)
				leftIndex++;
			if (rightEntry != NULL)
				rightIndex++;
			continue;
		}
		BString relativePath(parentPath);
		if (relativePath.Length() > 0)
			relativePath << "/";
		relativePath << name.c_str();

		MergeOutlineItem::Appearance leftAppearance
			= MergeOutlineItem::NORMAL;
		MergeOutlineItem::Appearance rightAppearance
			= MergeOutlineItem::NORMAL;
		if (leftEntry == NULL) {
			rightAppearance = MergeOutlineItem::ADDED;
			leftAppearance = MergeOutlineItem::MISSING;
		} else if (rightEntry == NULL) {
			leftAppearance = MergeOutlineItem::ADDED;
			rightAppearance = MergeOutlineItem::MISSING;
		} else if (leftEntry->isDirectory != rightEntry->isDirectory
			|| leftEntry->isSymlink != rightEntry->isSymlink) {
			leftAppearance = MergeOutlineItem::ADDED;
			rightAppearance = MergeOutlineItem::ADDED;
		} else if (!leftEntry->isDirectory && !leftEntry->isSymlink
			&& leftEntry->isRegularFile && rightEntry->isRegularFile) {
			bool filesDiffer = false;
			status = FilesDiffer(*leftEntry, *rightEntry, filesDiffer);
			if (status != B_OK) {
				fprintf(stderr, "Unable to compare file '%s': %d\n",
					relativePath.String(), status);
				status = B_OK;
			}
			if (filesDiffer) {
				leftAppearance = MergeOutlineItem::MODIFIED;
				rightAppearance = MergeOutlineItem::MODIFIED;
			}
		}

		bool isDirectory = leftEntry != NULL
			? leftEntry->isDirectory : rightEntry->isDirectory;
		status = AddComparisonItem(leftList, name, relativePath,
			leftEntry != NULL ? leftEntry->isDirectory : isDirectory,
			leftAppearance, folderIcon, fileIcon, outlineLevel);
		if (status != B_OK)
			return status;
		status = AddComparisonItem(rightList, name, relativePath,
			rightEntry != NULL ? rightEntry->isDirectory : isDirectory,
			rightAppearance, folderIcon, fileIcon, outlineLevel);
		if (status != B_OK)
			return status;

		if (leftEntry != NULL)
			leftIndex++;
		if (rightEntry != NULL)
			rightIndex++;

		bool matchingDirectories = leftEntry != NULL && rightEntry != NULL
			&& leftEntry->isDirectory && rightEntry->isDirectory
			&& !leftEntry->isSymlink && !rightEntry->isSymlink;
		bool leftOnlyDirectory = leftEntry != NULL && rightEntry == NULL
			&& leftEntry->isDirectory && !leftEntry->isSymlink;
		bool rightOnlyDirectory = rightEntry != NULL && leftEntry == NULL
			&& rightEntry->isDirectory && !rightEntry->isSymlink;
		if (!matchingDirectories && !leftOnlyDirectory
			&& !rightOnlyDirectory) {
			continue;
		}

		BDirectory leftChildDirectory;
		BDirectory rightChildDirectory;
		BDirectory* leftChild = NULL;
		BDirectory* rightChild = NULL;
		if (leftEntry != NULL && leftEntry->isDirectory) {
			status = leftChildDirectory.SetTo(&leftEntry->ref);
			if (status != B_OK) {
				fprintf(stderr, "Unable to open directory '%s' on left: %d\n",
					name.c_str(), status);
				continue;
			}
			leftChild = &leftChildDirectory;
		}
		if (rightEntry != NULL && rightEntry->isDirectory) {
			status = rightChildDirectory.SetTo(&rightEntry->ref);
			if (status != B_OK) {
				fprintf(stderr, "Unable to open directory '%s' on right: %d\n",
					name.c_str(), status);
				continue;
			}
			rightChild = &rightChildDirectory;
		}

		status = AddComparedDirectoryContents(leftList, rightList,
			leftChild, rightChild, relativePath, outlineLevel + 1,
			folderIcon, fileIcon, filenameFilters);
		if (status != B_OK)
			return status;
	}

	return B_OK;
}


struct FolderItemSnapshot {
	BString text;
	BString relativePath;
	bool isDirectory;
	MergeOutlineItem::Appearance appearance;
	int32 outlineLevel;
	bool expanded;
	bool selected;
};


void
SnapshotFolderItems(BIconOutlineListView* list,
	std::vector<FolderItemSnapshot>& items)
{
	if (list == NULL)
		return;

	int32 selection = list->FullListCurrentSelection();
	for (int32 i = 0; i < list->FullListCountItems(); i++) {
		MergeOutlineItem* item = dynamic_cast<MergeOutlineItem*>(
			list->FullListItemAt(i));
		if (item == NULL)
			continue;

		FolderItemSnapshot snapshot;
		snapshot.text = item->Text();
		snapshot.relativePath = item->RelativePath();
		snapshot.isDirectory = item->IsDirectoryEntry();
		snapshot.appearance = item->AppearanceKind();
		snapshot.outlineLevel = item->OutlineLevel();
		snapshot.expanded = item->IsExpanded();
		snapshot.selected = i == selection;
		items.push_back(snapshot);
	}
}


void
RestoreFolderItems(BIconOutlineListView* list,
	const std::vector<FolderItemSnapshot>& items, const BBitmap* folderIcon,
	const BBitmap* fileIcon)
{
	if (list == NULL)
		return;

	list->MakeEmpty();
	std::vector<MergeOutlineItem*> added;
	std::vector<const FolderItemSnapshot*> addedSnapshots;
	for (const FolderItemSnapshot& snapshot : items) {
		const BBitmap* icon = snapshot.isDirectory ? folderIcon : fileIcon;
		MergeOutlineItem* item = new(std::nothrow) MergeOutlineItem(
			snapshot.text.String(), icon, snapshot.relativePath,
			snapshot.isDirectory, snapshot.appearance, snapshot.outlineLevel);
		if (item == NULL) {
			fprintf(stderr, "Unable to allocate folder comparison item\n");
			break;
		}
		if (!list->AddItem(item)) {
			fprintf(stderr, "Unable to add folder comparison item\n");
			delete item;
			break;
		}
		added.push_back(item);
		addedSnapshots.push_back(&snapshot);
	}

	for (size_t i = 0; i < added.size(); i++) {
		if (addedSnapshots[i]->expanded)
			list->Expand(added[i]);
		else
			list->Collapse(added[i]);
	}
	for (size_t i = 0; i < added.size(); i++) {
		if (!addedSnapshots[i]->selected)
			continue;
		int32 index = list->IndexOf(added[i]);
		if (index >= 0)
			list->Select(index);
	}
}


} // namespace


MergeFolderView::MergeFolderView(const char* name)
	:
	BView(name, B_WILL_DRAW | B_SUPPORTS_LAYOUT),
	fFindFields{NULL, NULL},
	fFindRows{NULL, NULL},
	fFindNextButtons{NULL, NULL},
	fFindPrevButtons{NULL, NULL},
	fLastFocusedSide(0),
	fFolderFields{NULL, NULL},
	fLists{NULL, NULL},
	fFolderButtons{NULL, NULL},
	fFolderIcon(NULL),
	fFileIcon(NULL),
	fOverviewMaps{NULL, NULL},
	fShowOverviewMaps(true),
	fFilenameFilters(DefaultFilenameFilters()),
	fOverviewUpdatePending(false)
{
	SetResizingMode(B_FOLLOW_ALL);
	SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
	SetLayout(new BGroupLayout(B_VERTICAL, B_USE_DEFAULT_SPACING));

	fFolderIcon = new(std::nothrow) BBitmap(BRect(0, 0, 15, 15), 0,
		B_RGBA32);
	status_t iconStatus = fFolderIcon != NULL ? fFolderIcon->InitCheck()
		: B_NO_MEMORY;
	if (iconStatus == B_OK)
		iconStatus = LoadAppIcon("folder_icon", B_MINI_ICON, fFolderIcon);
	if (iconStatus != B_OK) {
		fprintf(stderr, "Unable to load folder_icon resource: %d\n", iconStatus);
		delete fFolderIcon;
		fFolderIcon = NULL;
	}

	fFileIcon = new(std::nothrow) BBitmap(BRect(0, 0, 15, 15), 0,
		B_RGBA32);
	iconStatus = fFileIcon != NULL ? fFileIcon->InitCheck() : B_NO_MEMORY;
	if (iconStatus == B_OK)
		iconStatus = LoadAppIcon("file_icon", B_MINI_ICON, fFileIcon);
	if (iconStatus != B_OK) {
		fprintf(stderr, "Unable to load file_icon resource: %d\n", iconStatus);
		delete fFileIcon;
		fFileIcon = NULL;
	}

	auto createFolderPane = [this](const char* paneName,
		const char* fieldName, const char* buttonName,
		const char* contentName,
		uint32 browseMessage,
		uint32 loadMessage, int32 side) -> BView* {
		BGroupView* pane = new BGroupView(paneName, B_VERTICAL,
			B_USE_DEFAULT_SPACING);
		pane->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);

		FindRowViews findViews = CreateFindRow(
			side == 0 ? "left_find_field" : "right_find_field",
			side == 0 ? "left_find_row" : "right_find_row", side, this);
		BTextControl* findField = findViews.field;
		BGroupView* findRow = findViews.row;
		fFindFields[side] = findField;
		fFindRows[side] = findRow;
		fFindNextButtons[side] = findViews.nextButton;
		fFindPrevButtons[side] = findViews.prevButton;

		BTextControl* folderField = new BTextControl(fieldName, B_TRANSLATE("Folder:"), "",
			NULL);
		fFolderFields[side] = folderField;
		folderField->TextView()->AddFilter(
			CreateEnterKeyMessageFilter(loadMessage, this));

		BVectorImageButton* folderButton = new BVectorImageButton("folder_icon",
			BSize(16, 16), new BMessage(browseMessage));
		folderButton->SetName(buttonName);
		fFolderButtons[side] = folderButton;
		status_t status = folderButton->InitCheck();
		if (status != B_OK) {
			fprintf(stderr, "Failed to load folder icon for %s: %d\n",
				buttonName, status);
		}

		BGroupView* folderRow = new BGroupView(B_HORIZONTAL,
			B_USE_DEFAULT_SPACING);
		BLayoutBuilder::Group<>(folderRow, B_HORIZONTAL, B_USE_DEFAULT_SPACING)
			.Add(folderField, 1.0f)
			.Add(folderButton, 0.0f);

		SynchronizedOutlineListView* contentList
			= new SynchronizedOutlineListView(contentName);
		fLists[side] = contentList;
		BMessage* invocationMessage = new(std::nothrow) BMessage(
			side == 0 ? OPEN_LEFT_FILE : OPEN_RIGHT_FILE);
		if (invocationMessage == NULL) {
			fprintf(stderr, "Unable to allocate file activation message\n");
		} else {
			contentList->SetInvocationMessage(invocationMessage);
		}

		BString scrollName(paneName);
		scrollName << "_content_scroll";
		BScrollView* contentArea = new BScrollView(scrollName.String(),
			contentList, 0, false, true, B_NO_BORDER);
		contentArea->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
		BLayoutBuilder::Group<>(pane, B_VERTICAL, B_USE_DEFAULT_SPACING)
			.Add(folderRow, 0.0f)
			.Add(findRow, 0.0f)
			.Add(contentArea, 1.0f);
		return pane;
	};

	BView* leftPane = createFolderPane("left_pane", "left_folder_field",
		"left_folder_button", "left_content", BROWSE_LEFT_FOLDER,
		LOAD_DIRECTORY, 0);
	BView* rightPane = createFolderPane("right_pane", "right_folder_field",
		"right_folder_button", "right_content", BROWSE_RIGHT_FOLDER,
		LOAD_DIRECTORY, 1);
	SynchronizedOutlineListView* leftList
		= dynamic_cast<SynchronizedOutlineListView*>(fLists[0]);
	SynchronizedOutlineListView* rightList
		= dynamic_cast<SynchronizedOutlineListView*>(fLists[1]);
	leftList->SetOther(rightList);
	rightList->SetOther(leftList);

	BSplitView* horizontalSplit = new BSplitView(B_HORIZONTAL,
		B_USE_DEFAULT_SPACING);
	BLayoutBuilder::Split<>(horizontalSplit)
		.Add(leftPane)
		.Add(rightPane);

	// The maps sit on the window edges, outside of their own pane.
	fOverviewMaps[0] = new OverviewMapView("left_overview_map");
	fOverviewMaps[1] = new OverviewMapView("right_overview_map");
	fOverviewMaps[0]->SetMapShown(fShowOverviewMaps);
	fOverviewMaps[1]->SetMapShown(fShowOverviewMaps);

	BGroupView* comparisonContent = new BGroupView(B_VERTICAL, 0.0f);
	BLayoutBuilder::Group<>(comparisonContent, B_VERTICAL, 0.0f)
		.SetInsets(B_USE_WINDOW_SPACING, 0, B_USE_WINDOW_SPACING, 0)
		.Add(horizontalSplit);

	BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
		.SetInsets(0, B_USE_WINDOW_SPACING, 0, B_USE_WINDOW_SPACING)
		.AddGroup(B_HORIZONTAL, 0.0f)
			.Add(fOverviewMaps[0], 0.0f)
			.Add(comparisonContent, 1.0f)
			.Add(fOverviewMaps[1], 0.0f)
		.End();
}


MergeFolderView::~MergeFolderView()
{
	for (int32 side = 0; side < 2; side++) {
		BIconOutlineListView* list = fLists[side];
		if (list != NULL)
			list->MakeEmpty();
	}

	delete fFolderIcon;
	delete fFileIcon;
}


void
MergeFolderView::AttachedToWindow()
{
	BView::AttachedToWindow();
	BMessenger target(this);
	for (int32 side = 0; side < 2; side++) {
		if (fFolderButtons[side] != NULL) {
			status_t status = fFolderButtons[side]->SetTarget(target);
			if (status != B_OK) {
				fprintf(stderr, "Unable to target folder browse button: %d\n",
					status);
			}
		}
		if (fFindNextButtons[side] != NULL)
			fFindNextButtons[side]->SetTarget(target);
		if (fFindPrevButtons[side] != NULL)
			fFindPrevButtons[side]->SetTarget(target);
		if (fFindFields[side] != NULL)
			fFindFields[side]->SetTarget(target);
		if (fLists[side] != NULL) {
			status_t status = fLists[side]->SetTarget(target);
			if (status != B_OK) {
				fprintf(stderr, "Unable to target folder comparison list: %d\n",
					status);
			}
		}
		SynchronizedOutlineListView* list
			= dynamic_cast<SynchronizedOutlineListView*>(fLists[side]);
		if (list != NULL)
			list->SetOwner(this, side);
	}
	UpdateOverviewMaps();
	RequestOverviewUpdate();
}


void
MergeFolderView::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case BROWSE_LEFT_FOLDER:
		case BROWSE_RIGHT_FOLDER:
		{
			int32 side = message->what == BROWSE_LEFT_FOLDER ? 0 : 1;
			MergeWindow* mergeWindow = dynamic_cast<MergeWindow*>(Window());
			BFilePanel* panel = mergeWindow != NULL
				? mergeWindow->OpenPanel() : NULL;
			if (panel == NULL) {
				fprintf(stderr, "Unable to allocate folder selection panel\n");
				break;
			}
			BMessage selection(side == 0 ? SELECT_LEFT_FOLDER
				: SELECT_RIGHT_FOLDER);
			panel->SetTarget(BMessenger(this));
			panel->SetMessage(&selection);
			panel->SetNodeFlavors(B_DIRECTORY_NODE);
			panel->Refresh();
			panel->Show();
			break;
		}

		case LOAD_DIRECTORY:
			_LoadComparison();
			break;

		case SELECT_LEFT_FOLDER:
			_HandleFolderSelection(message, true);
			break;

		case SELECT_RIGHT_FOLDER:
			_HandleFolderSelection(message, false);
			break;

		case OPEN_LEFT_FILE:
			_HandleFileActivation(message, true);
			break;

		case OPEN_RIGHT_FILE:
			_HandleFileActivation(message, false);
			break;

		case UPDATE_OVERVIEW_MAPS:
			fOverviewUpdatePending = false;
			UpdateOverviewMaps();
			break;

		case FIND_NEXT:
		case FIND_PREV:
		{
			int32 side = fLastFocusedSide;
			if (message->FindInt32("side", &side) != B_OK
				|| side < 0 || side > 1) {
				side = fLastFocusedSide;
			}
			_FindMatch(side, message->what == FIND_NEXT);
			break;
		}

		case FIND_CHANGED:
		{
			int32 side = fLastFocusedSide;
			if (message->FindInt32("side", &side) != B_OK
				|| side < 0 || side > 1) {
				side = fLastFocusedSide;
			}
			const char* text = fFindFields[side] != NULL
				? fFindFields[side]->Text() : NULL;
			if (text != NULL && strlen(text) >= 3)
				_FindMatch(side, true, true);
			break;
		}

		default:
			BView::MessageReceived(message);
			break;
	}
}


void
MergeFolderView::LoadFolders(const char* leftPath, const char* rightPath)
{
	fFolderFields[0]->SetText(leftPath != NULL ? leftPath : "");
	fFolderFields[1]->SetText(rightPath != NULL ? rightPath : "");

	BLooper* looper = Looper();
	if (looper == NULL) {
		fprintf(stderr, "Cannot load folders before comparison is attached\n");
		return;
	}

	status_t status = looper->PostMessage(LOAD_DIRECTORY, this);
	if (status != B_OK) {
		fprintf(stderr, "Unable to post folder comparison load: %d\n", status);
	}
}


void
MergeFolderView::SetFilenameFilters(const FilenameFilterList& filters)
{
	fFilenameFilters = filters;
	if (fFolderFields[0] == NULL || fFolderFields[1] == NULL)
		return;

	const char* leftPath = fFolderFields[0]->Text();
	const char* rightPath = fFolderFields[1]->Text();
	if (leftPath[0] == '\0' && rightPath[0] == '\0')
		return;

	BLooper* looper = Looper();
	if (looper != NULL) {
		status_t status = looper->PostMessage(LOAD_DIRECTORY, this);
		if (status != B_OK)
			fprintf(stderr, "Unable to post folder comparison reload: %d\n",
				status);
	}
}


void
MergeFolderView::SetShowOverviewMaps(bool showOverviewMaps)
{
	if (fShowOverviewMaps == showOverviewMaps)
		return;

	fShowOverviewMaps = showOverviewMaps;
	for (int32 side = 0; side < 2; side++) {
		if (fOverviewMaps[side] != NULL)
			fOverviewMaps[side]->SetMapShown(showOverviewMaps);
	}
	UpdateOverviewMaps();
	RequestOverviewUpdate();
}


// One unit of a folder map is one item of the list. An item that only exists
// on one side is green, a modified item is blue.
void
MergeFolderView::UpdateOverviewMaps()
{
	if (!fShowOverviewMaps || fOverviewMaps[0] == NULL
		|| fOverviewMaps[1] == NULL) {
		return;
	}

	for (int32 side = 0; side < 2; side++) {
		BIconOutlineListView* list = fLists[side];
		if (list == NULL)
			continue;

		std::vector<OverviewRange> changed;
		std::vector<OverviewRange> added;
		int32 itemCount = list->CountItems();
		for (int32 i = 0; i < itemCount; i++) {
			MergeOutlineItem* item
				= dynamic_cast<MergeOutlineItem*>(list->ItemAt(i));
			if (item == NULL)
				continue;

			switch (item->AppearanceKind()) {
				case MergeOutlineItem::ADDED:
					added.push_back({i, i + 1});
					break;
				case MergeOutlineItem::MODIFIED:
					changed.push_back({i, i + 1});
					break;
				default:
					break;
			}
		}

		fOverviewMaps[side]->SetData(std::max(1, itemCount), changed, added);
	}

	UpdateOverviewViewport();
}


// Scrolling and resizing only move the visible part of the map.
void
MergeFolderView::UpdateOverviewViewport()
{
	if (!fShowOverviewMaps || fOverviewMaps[0] == NULL
		|| fOverviewMaps[1] == NULL) {
		return;
	}

	for (int32 side = 0; side < 2; side++) {
		BIconOutlineListView* list = fLists[side];
		if (list == NULL)
			continue;

		float start;
		float end;
		OverviewMapView::ComputeViewport(list, start, end);
		fOverviewMaps[side]->SetViewport(start, end);
	}
}


// The list only updates its scroll range during the next layout pass, so the
// maps are updated once more when that pass is done.
void
MergeFolderView::RequestOverviewUpdate()
{
	if (!fShowOverviewMaps || fOverviewUpdatePending)
		return;

	BLooper* looper = Looper();
	if (looper == NULL)
		return;

	if (looper->PostMessage(UPDATE_OVERVIEW_MAPS, this) == B_OK)
		fOverviewUpdatePending = true;
}


bool
MergeFolderView::_IsChangedFile(int32 index) const
{
	MergeOutlineItem* left = dynamic_cast<MergeOutlineItem*>(
		fLists[0]->FullListItemAt(index));
	MergeOutlineItem* right = dynamic_cast<MergeOutlineItem*>(
		fLists[1]->FullListItemAt(index));
	return left != NULL && right != NULL
		&& (!left->IsDirectoryEntry() || !right->IsDirectoryEntry())
		&& (left->IsDifferent() || right->IsDifferent());
}


bool
MergeFolderView::HasDifferences() const
{
	for (int32 i = 0; i < fLists[0]->FullListCountItems(); i++) {
		if (_IsChangedFile(i))
			return true;
	}
	return false;
}


bool
MergeFolderView::_HasSelectedItems(int32 side) const
{
	if (side < 0 || side > 1 || fLists[side] == NULL)
		return false;
	BIconOutlineListView* list = fLists[side];
	for (int32 i = 0; i < list->CountItems(); i++) {
		if (!list->IsItemSelected(i))
			continue;
		if (dynamic_cast<MergeOutlineItem*>(list->ItemAt(i)) != NULL)
			return true;
	}
	return false;
}


bool
MergeFolderView::CanCopyFromSide(int32 side) const
{
	if (side < 0 || side > 1 || fLists[side] == NULL
		|| fFolderFields[0] == NULL || fFolderFields[1] == NULL) {
		return false;
	}
	const char* sourceRoot = fFolderFields[side]->Text();
	const char* destinationRoot = fFolderFields[1 - side]->Text();
	if (sourceRoot == NULL || sourceRoot[0] == '\0' || destinationRoot == NULL
		|| destinationRoot[0] == '\0') {
		return false;
	}
	if (Window() == NULL || Window()->CurrentFocus() != fLists[side])
		return false;
	return _HasSelectedItems(side);
}


bool
MergeFolderView::CopyFromSide(int32 side)
{
	if (!CanCopyFromSide(side)) {
		fprintf(stderr, "No focused folder selection to copy\n");
		return false;
	}
	return _CopySelection(side);
}


bool
MergeFolderView::_CopySelection(int32 side)
{
	if (side < 0 || side > 1 || fLists[side] == NULL
		|| fFolderFields[0] == NULL || fFolderFields[1] == NULL) {
		return false;
	}
	const char* sourceRoot = fFolderFields[side]->Text();
	const char* destinationRoot = fFolderFields[1 - side]->Text();
	if (sourceRoot == NULL || sourceRoot[0] == '\0' || destinationRoot == NULL
		|| destinationRoot[0] == '\0' || !_HasSelectedItems(side)) {
		return false;
	}

	BIconOutlineListView* list = fLists[side];
	bool success = true;
	std::vector<BString> copied;
	for (int32 i = 0; i < list->CountItems(); i++) {
		if (!list->IsItemSelected(i))
			continue;
		MergeOutlineItem* selected
			= dynamic_cast<MergeOutlineItem*>(list->ItemAt(i));
		if (selected == NULL)
			continue;

		BPath sourcePath(sourceRoot);
		status_t status = sourcePath.InitCheck();
		if (status == B_OK)
			status = sourcePath.Append(selected->RelativePath().String());
		BPath destinationPath(destinationRoot);
		if (status == B_OK)
			status = destinationPath.InitCheck();
		if (status == B_OK)
			status = destinationPath.Append(selected->RelativePath().String());
		if (status != B_OK) {
			fprintf(stderr, "Unable to resolve folder copy paths: %d\n",
				status);
			success = false;
			continue;
		}

		status = CopyEntry(sourcePath.Path(), destinationPath.Path());
		if (status != B_OK) {
			fprintf(stderr, "Unable to copy '%s' to '%s': %d\n",
				sourcePath.Path(), destinationPath.Path(), status);
			success = false;
			continue;
		}
		copied.push_back(selected->RelativePath());
	}

	for (size_t i = 0; i < copied.size(); i++) {
		SetCopiedAppearance(fLists[0], copied[i]);
		SetCopiedAppearance(fLists[1], copied[i]);
	}
	UpdateOverviewMaps();
	RequestOverviewUpdate();
	_UpdateNavigationState();
	return success;
}


void
MergeFolderView::ShowContextMenu(int32 side, BPoint screenWhere, int32 index)
{
	if (side < 0 || side > 1 || fLists[side] == NULL
		|| fFolderFields[0] == NULL || fFolderFields[1] == NULL) {
		return;
	}
	const char* sourceRoot = fFolderFields[side]->Text();
	const char* destinationRoot = fFolderFields[1 - side]->Text();
	bool hasSourceRoot = sourceRoot != NULL && sourceRoot[0] != '\0';
	bool hasDestinationRoot = destinationRoot != NULL
		&& destinationRoot[0] != '\0';
	bool hasSelection = _HasSelectedItems(side);

	BIconOutlineListView* list = fLists[side];
	int32 compareIndex = index;
	if (compareIndex < 0 || compareIndex >= list->CountItems()) {
		compareIndex = -1;
		for (int32 i = 0; i < list->CountItems(); i++) {
			if (list->IsItemSelected(i)) {
				compareIndex = i;
				break;
			}
		}
	}
	MergeOutlineItem* compareItem = compareIndex >= 0
		? dynamic_cast<MergeOutlineItem*>(list->ItemAt(compareIndex)) : NULL;
	bool canCompare = compareItem != NULL && !compareItem->IsDirectoryEntry()
		&& (hasSourceRoot || hasDestinationRoot);

	BPopUpMenu* menu = new BPopUpMenu("folder_item_context_menu", false,
		false);
	BMessage* compareMessage = new BMessage(
		side == 0 ? OPEN_LEFT_FILE : OPEN_RIGHT_FILE);
	if (compareMessage->AddInt32("index", compareIndex) != B_OK) {
		compareMessage->what = 0;
	}
	BMenuItem* compareMenuItem = new BMenuItem("Compare", compareMessage);
	compareMenuItem->SetEnabled(canCompare);
	menu->AddItem(compareMenuItem);
	BMenuItem* reevaluateItem = new BMenuItem("Reevaluate",
		new BMessage(REEVALUATE_SELECTED));
	reevaluateItem->SetEnabled(hasSelection
		&& (hasSourceRoot || hasDestinationRoot));
	menu->AddItem(reevaluateItem);
	BMenuItem* copyItem = new BMenuItem(
		side == 0 ? "Copy to Right" : "Copy to Left",
		new BMessage(side == 0 ? MOVE_RIGHT : MOVE_LEFT));
	copyItem->SetEnabled(hasSelection && hasSourceRoot
		&& hasDestinationRoot);
	menu->AddItem(copyItem);
	menu->AddSeparatorItem();
	BMenuItem* copyPathItem = new BMenuItem("Copy path to clipboard",
		new BMessage(COPY_PATH_TO_CLIPBOARD));
	copyPathItem->SetEnabled(hasSelection && hasSourceRoot);
	menu->AddItem(copyPathItem);
	BMenuItem* openItem = new BMenuItem("Open containing folder",
		new BMessage(OPEN_CONTAINING_FOLDER));
	openItem->SetEnabled(hasSelection && hasSourceRoot);
	menu->AddItem(openItem);

	BMenuItem* chosen = menu->Go(screenWhere, false, true, false);
	if (chosen != NULL && chosen->Message() != NULL) {
		switch (chosen->Message()->what) {
			case MOVE_LEFT:
			case MOVE_RIGHT:
			{
				int32 sourceSide = chosen->Message()->what == MOVE_RIGHT
					? 0 : 1;
				_CopySelection(sourceSide);
				break;
			}
			case OPEN_LEFT_FILE:
			case OPEN_RIGHT_FILE:
				_HandleFileActivation(chosen->Message(),
					chosen->Message()->what == OPEN_LEFT_FILE);
				break;
			case REEVALUATE_SELECTED:
				_ReevaluateSelection();
				break;
			case COPY_PATH_TO_CLIPBOARD:
				_CopyPathsToClipboard(side);
				break;
			case OPEN_CONTAINING_FOLDER:
				_OpenContainingFolder(side);
				break;
			default:
				break;
		}
	}
	delete menu;
}


bool
MergeFolderView::_ReevaluateSelection()
{
	if (fLists[0] == NULL || fLists[1] == NULL
		|| fFolderFields[0] == NULL || fFolderFields[1] == NULL) {
		return false;
	}
	const char* roots[2] = {fFolderFields[0]->Text(),
		fFolderFields[1]->Text()};
	if ((roots[0] == NULL || roots[0][0] == '\0')
		&& (roots[1] == NULL || roots[1][0] == '\0')) {
		return false;
	}

	std::vector<BString> selectedPaths;
	for (int32 side = 0; side < 2; side++) {
		BIconOutlineListView* list = fLists[side];
		for (int32 i = 0; i < list->CountItems(); i++) {
			if (!list->IsItemSelected(i))
				continue;
			MergeOutlineItem* selected
				= dynamic_cast<MergeOutlineItem*>(list->ItemAt(i));
			if (selected == NULL)
				continue;
			if (std::find(selectedPaths.begin(), selectedPaths.end(),
					selected->RelativePath()) == selectedPaths.end()) {
				selectedPaths.push_back(selected->RelativePath());
			}
		}
	}
	if (selectedPaths.empty())
		return false;

	bool success = true;
	for (size_t i = 0; i < selectedPaths.size(); i++) {
		const BString& relativePath = selectedPaths[i];
		std::optional<DirectoryEntry> entries[2];
		bool exists[2] = {false, false};
		for (int32 side = 0; side < 2; side++) {
			if (roots[side] == NULL || roots[side][0] == '\0')
				continue;
			BPath path(roots[side]);
			status_t status = path.InitCheck();
			if (status == B_OK)
				status = path.Append(relativePath.String());
			if (status != B_OK) {
				fprintf(stderr, "Unable to resolve selected path: %d\n", status);
				success = false;
				continue;
			}
			DirectoryEntry entry(entry_ref(), "", "", false, false, false, 0,
				0, 0);
			if (!ReadEntryFromPath(path.Path(), entry, exists[side])) {
				fprintf(stderr, "Unable to inspect selected path '%s'\n",
					path.Path());
				success = false;
			}
			if (exists[side])
				entries[side] = entry;
		}

		MergeOutlineItem::Appearance appearances[2];
		EvaluateAppearances(exists[0] ? &*entries[0] : NULL,
			exists[1] ? &*entries[1] : NULL, appearances[0], appearances[1]);
		for (int32 side = 0; side < 2; side++) {
			MergeOutlineItem* item
				= FindFolderItemForPath(fLists[side], relativePath);
			if (item == NULL)
				continue;
			item->SetAppearance(appearances[side]);
			int32 index = fLists[side]->IndexOf(item);
			if (index >= 0)
				fLists[side]->InvalidateItem(index);
		}
	}

	UpdateOverviewMaps();
	RequestOverviewUpdate();
	_UpdateNavigationState();
	return success;
}


void
MergeFolderView::_CopyPathsToClipboard(int32 side)
{
	if (side < 0 || side > 1 || fLists[side] == NULL
		|| fFolderFields[side] == NULL) {
		return;
	}
	const char* root = fFolderFields[side]->Text();
	if (root == NULL || root[0] == '\0')
		return;

	BIconOutlineListView* list = fLists[side];
	BString paths;
	bool first = true;
	for (int32 i = 0; i < list->CountItems(); i++) {
		if (!list->IsItemSelected(i))
			continue;
		MergeOutlineItem* selected
			= dynamic_cast<MergeOutlineItem*>(list->ItemAt(i));
		if (selected == NULL)
			continue;

		BPath path(root);
		status_t status = path.InitCheck();
		if (status == B_OK)
			status = path.Append(selected->RelativePath().String());
		if (status != B_OK) {
			fprintf(stderr, "Unable to resolve selected path: %d\n", status);
			continue;
		}
		if (!first)
			paths << "\n";
		paths << path.Path();
		first = false;
	}
	if (first)
		return;

	if (!be_clipboard->Lock()) {
		fprintf(stderr, "Unable to lock the clipboard\n");
		return;
	}
	status_t status = be_clipboard->Clear();
	BMessage* data = status == B_OK ? be_clipboard->Data() : NULL;
	if (data != NULL) {
		status = data->AddData("text/plain", B_MIME_TYPE, paths.String(),
			paths.Length());
		if (status == B_OK)
			status = be_clipboard->Commit();
	}
	if (status != B_OK)
		fprintf(stderr, "Unable to copy paths to clipboard: %d\n", status);
	be_clipboard->Unlock();
}


void
MergeFolderView::_OpenContainingFolder(int32 side)
{
	if (side < 0 || side > 1 || fLists[side] == NULL
		|| fFolderFields[side] == NULL) {
		return;
	}
	const char* root = fFolderFields[side]->Text();
	if (root == NULL || root[0] == '\0')
		return;

	BIconOutlineListView* list = fLists[side];
	BString highestPath;
	int32 highestDepth = -1;
	bool found = false;
	for (int32 i = 0; i < list->CountItems(); i++) {
		if (!list->IsItemSelected(i))
			continue;
		MergeOutlineItem* selected
			= dynamic_cast<MergeOutlineItem*>(list->ItemAt(i));
		if (selected == NULL)
			continue;

		const BString& relative = selected->RelativePath();
		int32 depth = 0;
		for (int32 j = 0; j < relative.Length(); j++) {
			if (relative.ByteAt(j) == '/')
				depth++;
		}
		if (found && depth >= highestDepth)
			continue;
		highestDepth = depth;
		highestPath = relative;
		found = true;
	}
	if (!found)
		return;

	BPath path(root);
	status_t status = path.InitCheck();
	if (status == B_OK)
		status = path.Append(highestPath.String());
	BPath containing;
	if (status == B_OK)
		status = path.GetParent(&containing);
	if (status != B_OK) {
		fprintf(stderr, "Unable to determine containing folder: %d\n",
			status);
		return;
	}

	BEntry entry(containing.Path());
	status = entry.InitCheck();
	if (status != B_OK) {
		fprintf(stderr, "Containing folder '%s' is unavailable: %d\n",
			containing.Path(), status);
		return;
	}
	entry_ref ref;
	status = entry.GetRef(&ref);
	if (status != B_OK) {
		fprintf(stderr, "Unable to resolve containing folder: %d\n", status);
		return;
	}

	BMessenger tracker(kTrackerSignature);
	if (!tracker.IsValid()) {
		fprintf(stderr, "Tracker is not available\n");
		return;
	}
	BMessage message(B_REFS_RECEIVED);
	status = message.AddRef("refs", &ref);
	if (status == B_OK)
		status = tracker.SendMessage(&message);
	if (status != B_OK) {
		fprintf(stderr, "Unable to open containing folder in Tracker: %d\n",
			status);
	}
}


void
MergeFolderView::SetFocusedSide(int32 side)
{
	if (side >= 0 && side <= 1) {
		fLastFocusedSide = side;
		HideFindRows(fFindRows);
	}
}


void
MergeFolderView::ShowFind()
{
	int32 side = fLastFocusedSide;
	BView* focus = Window() != NULL ? Window()->CurrentFocus() : NULL;
	for (int32 i = 0; i < 2; i++) {
		if (focus != NULL && fFindFields[i] != NULL
			&& focus == fFindFields[i]->TextView()) {
			side = i;
		} else if (focus != NULL && fLists[i] != NULL
			&& focus == fLists[i]) {
			side = i;
		} else if (focus != NULL && fFolderFields[i] != NULL
			&& (focus == fFolderFields[i]
				|| focus == fFolderFields[i]->TextView())) {
			side = i;
		}
	}

	fLastFocusedSide = side;
	ShowFindRows(fFindRows, fFindFields, side);
}


void
MergeFolderView::_FindMatch(int32 side, bool forward, bool fromStart)
{
	if (side < 0 || side > 1 || fLists[side] == NULL
		|| fFindFields[side] == NULL) {
		return;
	}
	const char* searchText = fFindFields[side]->Text();
	if (searchText == NULL || searchText[0] == '\0')
		return;

	BIconOutlineListView* list = fLists[side];
	int32 count = list->FullListCountItems();
	if (count == 0)
		return;

	int32 selection = list->FullListCurrentSelection();
	int32 index;
	if (fromStart) {
		index = forward ? 0 : count - 1;
	} else {
		index = selection < 0 ? (forward ? 0 : count - 1)
			: (selection + (forward ? 1 : count - 1)) % count;
	}
	for (int32 visited = 0; visited < count; visited++) {
		MergeOutlineItem* item = dynamic_cast<MergeOutlineItem*>(
			list->FullListItemAt(index));
		if (item != NULL
			&& ContainsCaseInsensitive(item->Text(), searchText)) {
			std::vector<BListItem*> ancestors;
			for (BListItem* parent = list->Superitem(item); parent != NULL;
				parent = list->Superitem(parent)) {
				ancestors.push_back(parent);
			}
			for (auto it = ancestors.rbegin(); it != ancestors.rend(); ++it)
				list->Expand(*it);
			int32 visibleIndex = list->IndexOf(item);
			if (visibleIndex < 0) {
				fprintf(stderr, "Unable to reveal folder find match\n");
				return;
			}
			list->DeselectAll();
			list->Select(visibleIndex);
			list->ScrollToSelection();
			if (fLists[1 - side] != NULL)
				fLists[1 - side]->ScrollToSelection();
			return;
		}
		index = (index + (forward ? 1 : count - 1)) % count;
	}
}


void
MergeFolderView::NavigateDifference(bool forward)
{
	BIconOutlineListView* list = fLists[0];
	int32 count = list->FullListCountItems();
	if (count == 0) {
		fprintf(stderr, "Cannot navigate without folder differences\n");
		return;
	}
	int32 selection = list->FullListCurrentSelection();
	int32 index = selection < 0 ? 0
		: (selection + (forward ? 1 : count - 1)) % count;
	for (int32 visited = 0; visited < count; visited++) {
		if (_IsChangedFile(index)) {
			BListItem* item = list->FullListItemAt(index);
			std::vector<BListItem*> ancestors;
			for (BListItem* parent = list->Superitem(item); parent != NULL;
				parent = list->Superitem(parent)) {
				ancestors.push_back(parent);
			}
			for (auto it = ancestors.rbegin(); it != ancestors.rend(); ++it)
				list->Expand(*it);
			int32 visibleIndex = list->IndexOf(item);
			if (visibleIndex < 0) {
				fprintf(stderr, "Unable to reveal folder difference\n");
				return;
			}
			list->Select(visibleIndex);
			list->ScrollToSelection();
			fLists[1]->ScrollToSelection();
			return;
		}
		index = (index + (forward ? 1 : count - 1)) % count;
	}
	fprintf(stderr, "Cannot navigate without folder differences\n");
}


void
MergeFolderView::SwapPanes()
{
	std::vector<FolderItemSnapshot> leftItems;
	std::vector<FolderItemSnapshot> rightItems;
	SnapshotFolderItems(fLists[0], leftItems);
	SnapshotFolderItems(fLists[1], rightItems);

	BString leftPath(fFolderFields[0]->Text());
	fFolderFields[0]->SetText(fFolderFields[1]->Text());
	fFolderFields[1]->SetText(leftPath.String());

	// Move the in-memory comparison results so the folders are not read again.
	fLists[0]->DeselectAll();
	fLists[1]->DeselectAll();
	RestoreFolderItems(fLists[0], rightItems, fFolderIcon, fFileIcon);
	RestoreFolderItems(fLists[1], leftItems, fFolderIcon, fFileIcon);

	UpdateOverviewMaps();
	RequestOverviewUpdate();
	_UpdateTabLabel();
	_UpdateNavigationState();
}


void
MergeFolderView::_UpdateNavigationState()
{
	MergeWindow* window = dynamic_cast<MergeWindow*>(Window());
	if (window != NULL)
		window->UpdateNavigationState();
}


void
MergeFolderView::_LoadComparison()
{
	BDirectory leftDirectory;
	BDirectory rightDirectory;
	BDirectory* leftRoot = NULL;
	BDirectory* rightRoot = NULL;
	const char* leftPath = fFolderFields[0]->Text();
	const char* rightPath = fFolderFields[1]->Text();
	status_t status = B_OK;
	if (leftPath[0] != '\0') {
		status = leftDirectory.SetTo(leftPath);
		if (status != B_OK) {
			fprintf(stderr, "Unable to open left folder '%s': %d\n",
				leftPath, status);
			return;
		}
		leftRoot = &leftDirectory;
	}
	if (rightPath[0] != '\0') {
		status = rightDirectory.SetTo(rightPath);
		if (status != B_OK) {
			fprintf(stderr, "Unable to open right folder '%s': %d\n",
				rightPath, status);
			return;
		}
		rightRoot = &rightDirectory;
	}
	if (leftRoot == NULL && rightRoot == NULL) {
		fprintf(stderr, "Enter at least one folder path to compare\n");
		return;
	}

	_UpdateTabLabel();
	fLists[0]->MakeEmpty();
	fLists[1]->MakeEmpty();
	status = AddComparedDirectoryContents(fLists[0], fLists[1], leftRoot,
		rightRoot, BString(), 0, fFolderIcon, fFileIcon, fFilenameFilters);
	UpdateOverviewMaps();
	RequestOverviewUpdate();
	_UpdateNavigationState();
	if (status != B_OK) {
		fprintf(stderr, "Unable to compare folders: %d\n", status);
		return;
	}

	BMessage recent(M_RECORD_RECENT_FOLDER_DIFF);
	status = recent.AddString("left_path", leftPath);
	if (status == B_OK)
		status = recent.AddString("right_path", rightPath);
	BMessenger target(Window());
	if (status == B_OK)
		status = target.SendMessage(&recent);
	if (status != B_OK) {
		fprintf(stderr, "Unable to record recent folder comparison: %d\n",
			status);
	}
}


void
MergeFolderView::_UpdateTabLabel()
{
	const char* paths[2] = {fFolderFields[0]->Text(), fFolderFields[1]->Text()};
	BPath pathObjects[2];
	const char* leaves[2] = {"", ""};
	for (int32 side = 0; side < 2; side++) {
		if (paths[side][0] == '\0')
			continue;

		status_t status = pathObjects[side].SetTo(paths[side]);
		if (status != B_OK) {
			fprintf(stderr, "Unable to resolve comparison path '%s': %d\n",
				paths[side], status);
			return;
		}
		leaves[side] = pathObjects[side].Leaf();
		if (leaves[side][0] == '\0')
			leaves[side] = pathObjects[side].Path();
	}

	BView* parent = Parent();
	BView* tabViewParent = parent != NULL ? parent->Parent() : NULL;
	BTabView* tabView = dynamic_cast<BTabView*>(tabViewParent);
	if (tabView == NULL) {
		fprintf(stderr, "Unable to find folder comparison tab view\n");
		return;
	}

	for (int32 i = 0; i < tabView->CountTabs(); i++) {
		if (tabView->ViewForTab(i) != this)
			continue;

		IconTab* tab = dynamic_cast<IconTab*>(tabView->TabAt(i));
		if (tab == NULL) {
			fprintf(stderr, "Folder comparison tab has an unexpected type\n");
			return;
		}
		BString label(leaves[0]);
		label << " : " << leaves[1];
		tab->SetLabel(label.String());
		return;
	}

	fprintf(stderr, "Unable to find tab for folder comparison view\n");
}


void
MergeFolderView::_HandleFolderSelection(BMessage* message, bool leftSide)
{
	if (message == NULL) {
		fprintf(stderr, "Folder panel selection has no message\n");
		return;
	}

	type_code refsType;
	int32 refsCount;
	status_t status = message->GetInfo("refs", &refsType, &refsCount);
	if (status != B_OK || refsType != B_REF_TYPE || refsCount != 1) {
		fprintf(stderr, "Folder selection must contain exactly one ref"
			" (status %d, count %d)\n", status,
			status == B_OK ? refsCount : 0);
		return;
	}

	entry_ref ref;
	status = message->FindRef("refs", 0, &ref);
	if (status != B_OK) {
		fprintf(stderr, "Unable to read selected folder ref: %d\n", status);
		return;
	}

	BEntry entry(&ref, true);
	status = entry.InitCheck();
	if (status != B_OK || !entry.IsDirectory()) {
		fprintf(stderr, "Selected entry is not a valid folder: %d\n", status);
		return;
	}

	BPath path(&entry);
	status = path.InitCheck();
	if (status != B_OK) {
		fprintf(stderr, "Unable to resolve selected folder path: %d\n", status);
		return;
	}

	int32 side = leftSide ? 0 : 1;
	fFolderFields[side]->SetText(path.Path());
	_LoadComparison();
}


void
MergeFolderView::_HandleFileActivation(BMessage* message, bool leftSide)
{
	int32 index;
	status_t status = message->FindInt32("index", &index);
	if (status != B_OK) {
		fprintf(stderr, "Folder list activation has no selected item: %d\n",
			status);
		return;
	}

	int32 selectedSide = leftSide ? 0 : 1;
	BIconOutlineListView* list = fLists[selectedSide];
	if (list == NULL || index < 0 || index >= list->CountItems()) {
		fprintf(stderr, "Folder list activation has an invalid item index\n");
		return;
	}

	MergeOutlineItem* item
		= dynamic_cast<MergeOutlineItem*>(list->ItemAt(index));
	if (item == NULL || item->IsDirectoryEntry())
		return;

	BString paths[2];
	for (int32 side = 0; side < 2; side++) {
		const char* root = fFolderFields[side]->Text();
		if (root[0] == '\0')
			continue;

		BPath path;
		status = path.SetTo(root);
		if (status == B_OK)
			status = path.Append(item->RelativePath().String());
		if (status != B_OK) {
			fprintf(stderr, "Unable to resolve compared file path: %d\n",
				status);
			return;
		}

		BEntry entry(path.Path(), true);
		status = entry.InitCheck();
		if (status != B_OK) {
			if (status != B_ENTRY_NOT_FOUND) {
				fprintf(stderr, "Unable to inspect compared file '%s': %d\n",
					path.Path(), status);
			}
			continue;
		}
		if (entry.IsFile())
			paths[side] = path.Path();
	}

	if (paths[0].IsEmpty() && paths[1].IsEmpty()) {
		fprintf(stderr, "Selected comparison item is not an available file\n");
		return;
	}

	BMessage openMessage(NEW_FILE_COMPARISON);
	if (!paths[0].IsEmpty())
		status = openMessage.AddString("left_path", paths[0]);
	else
		status = B_OK;
	if (status == B_OK && !paths[1].IsEmpty())
		status = openMessage.AddString("right_path", paths[1]);
	if (status != B_OK) {
		fprintf(stderr, "Unable to create file comparison request: %d\n",
			status);
		return;
	}

	BWindow* window = Window();
	if (window == NULL) {
		fprintf(stderr, "Cannot open file comparison without a window\n");
		return;
	}
	status = BMessenger(window).SendMessage(&openMessage);
	if (status != B_OK) {
		fprintf(stderr, "Unable to open file comparison tab: %d\n", status);
	}
}
