#ifndef _LOCALE_ENVIRONMENT_H
#define _LOCALE_ENVIRONMENT_H


#include <SupportDefs.h>


class BString;


namespace BPrivate {

// Environment variables that override LANG; they are cleared so the saved
// locale applies to all categories.
extern const char* const kLocaleEnvironmentUnsetVariables[];

// Gets the POSIX locale name and gettext language list from the saved
// Locale settings.
status_t GetLocaleEnvironmentVariables(BString& locale, BString& language);

// Applies the given locale to this process. Call it in a child process
// before exec, or use it before fork and apply the values in the child.
void ApplyLocaleEnvironment(const BString& locale, const BString& language);

} // namespace BPrivate


#endif	// _LOCALE_ENVIRONMENT_H
