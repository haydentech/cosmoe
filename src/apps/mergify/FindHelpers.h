#ifndef FIND_HELPERS_H
#define FIND_HELPERS_H

#include <SupportDefs.h>

const uint32 FIND_NEXT = 'FiNx';
const uint32 FIND_PREV = 'FiPv';
const uint32 FIND_CHANGED = 'FndC';

class BButton;
class BGroupView;
class BHandler;
class BMessageFilter;
class BTextControl;

struct FindRowViews {
	BTextControl* field;
	BGroupView* row;
	BButton* nextButton;
	BButton* prevButton;
};

bool ContainsCaseInsensitive(const char* text, int32 length,
	const char* needle, int32 needleLength);
bool ContainsCaseInsensitive(const char* text, const char* needle);

BMessageFilter* CreateEnterKeyMessageFilter(uint32 messageWhat,
	BHandler* target, int32 side = -1);
BMessageFilter* CreateWheelFindMessageFilter(BTextControl* field,
	BHandler* target, int32 side);

FindRowViews CreateFindRow(const char* fieldName, const char* rowName,
	int32 side, BHandler* target);

void ShowFindRows(BGroupView* const rows[2], BTextControl* const fields[2],
	int32 side);
void HideFindRows(BGroupView* const rows[2]);

#endif
