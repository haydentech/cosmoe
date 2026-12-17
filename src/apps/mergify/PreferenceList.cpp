#include "PreferenceList.h"


PreferenceListItem::PreferenceListItem()
	:
	active(false),
	name(),
	value()
{
}


PreferenceListItem::PreferenceListItem(bool active, const char* name,
	const char* value)
	:
	active(active),
	name(name != NULL ? name : ""),
	value(value != NULL ? value : "")
{
}


status_t
AddPreferenceListToMessage(BMessage* message,
	const PreferenceListMessageKeys& keys, const PreferenceListItemList& items)
{
	if (message == NULL)
		return B_BAD_VALUE;

	status_t status = message->AddInt32(keys.countKey.String(),
		static_cast<int32>(items.size()));
	for (size_t i = 0; status == B_OK && i < items.size(); i++) {
		BMessage entry;
		status = entry.AddBool(keys.activeKey.String(), items[i].active);
		if (status == B_OK)
			status = entry.AddString(keys.nameKey.String(),
				items[i].name.String());
		if (status == B_OK)
			status = entry.AddString(keys.valueKey.String(),
				items[i].value.String());
		if (status == B_OK)
			status = message->AddMessage(keys.entryKey.String(), &entry);
	}
	return status;
}


status_t
ReadPreferenceListFromMessage(const BMessage* message,
	const PreferenceListMessageKeys& keys, PreferenceListItemList& items)
{
	if (message == NULL)
		return B_BAD_VALUE;

	int32 count;
	if (message->FindInt32(keys.countKey.String(), &count) != B_OK)
		return B_ENTRY_NOT_FOUND;
	if (count < 0)
		count = 0;

	items.clear();
	for (int32 i = 0; i < count; i++) {
		BMessage entry;
		if (message->FindMessage(keys.entryKey.String(), i, &entry) != B_OK)
			break;
		const char* name = NULL;
		const char* value = NULL;
		bool active = false;
		if (entry.FindString(keys.nameKey.String(), &name) != B_OK
			|| entry.FindString(keys.valueKey.String(), &value) != B_OK) {
			continue;
		}
		entry.FindBool(keys.activeKey.String(), &active);
		items.push_back(PreferenceListItem(active, name, value));
	}
	return B_OK;
}
