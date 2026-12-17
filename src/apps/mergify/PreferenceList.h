#ifndef PREFERENCE_LIST_H
#define PREFERENCE_LIST_H

#include <Message.h>
#include <String.h>

#include <vector>


struct PreferenceListItem {
						PreferenceListItem();
						PreferenceListItem(bool active, const char* name,
							const char* value);

	bool				active;
	BString				name;
	BString				value;
};

typedef std::vector<PreferenceListItem> PreferenceListItemList;


struct PreferenceListMessageKeys {
	BString				countKey;
	BString				entryKey;
	BString				activeKey;
	BString				nameKey;
	BString				valueKey;
};


status_t	AddPreferenceListToMessage(BMessage* message,
				const PreferenceListMessageKeys& keys,
				const PreferenceListItemList& items);
status_t	ReadPreferenceListFromMessage(const BMessage* message,
				const PreferenceListMessageKeys& keys,
				PreferenceListItemList& items);

#endif	// PREFERENCE_LIST_H
