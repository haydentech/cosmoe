/*
 * Copyright 2026, Bill Hayden.
 * Distributed under the terms of the MIT License.
 */


#include <LocaleEnvironment.h>

#include <FormattingConventions.h>
#include <File.h>
#include <FindDirectory.h>
#include <Locale.h>
#include <LocaleRoster.h>
#include <Message.h>
#include <Path.h>
#include <String.h>

#include <stdlib.h>


namespace BPrivate {


const char* const kLocaleEnvironmentUnsetVariables[] = {
	"LC_ALL",
	"LC_COLLATE",
	"LC_CTYPE",
	"LC_MESSAGES",
	"LC_MONETARY",
	"LC_NUMERIC",
	"LC_TIME",
	"LC_PAPER",
	"LC_NAME",
	"LC_ADDRESS",
	"LC_TELEPHONE",
	"LC_MEASUREMENT",
	"LC_IDENTIFICATION",
	NULL
};


static void
locale_from_conventions(const BFormattingConventions& conventions,
	BString& locale)
{
	BString language(conventions.LanguageCode());
	const char* country = conventions.CountryCode();
	if (language.IsEmpty()) {
		locale = conventions.ID();
		locale.ReplaceAll("-", "_");
		int32 dot = locale.FindFirst('.');
		if (dot >= 0)
			locale.Truncate(dot);
	} else {
		locale = language;
		if (country != NULL && country[0] != '\0')
			locale << "_" << country;
	}

	if (locale.IsEmpty() || locale == "C" || locale == "POSIX")
		locale = "en_US";

	locale << ".UTF-8";
}


status_t
GetLocaleEnvironmentVariables(BString& locale, BString& language)
{
	locale.Truncate(0);
	language.Truncate(0);

	// Read the saved settings directly so long-running apps always pass the
	// current preference to the processes they launch.
	BPath path;
	BFile file;
	BMessage settings;
	bool haveSettings = false;
	if (find_directory(B_USER_SETTINGS_DIRECTORY, &path) == B_OK) {
		path.Append("Locale settings");
		if (file.SetTo(path.Path(), B_READ_ONLY) == B_OK
			&& settings.Unflatten(&file) == B_OK) {
			haveSettings = true;
		}
	}

	if (haveSettings) {
		BString conventionsID;
		if (settings.FindString("conventions", &conventionsID) == B_OK) {
			BFormattingConventions conventions(&settings);
			locale_from_conventions(conventions, locale);
		}

		BString code;
		for (int32 i = 0; settings.FindString("language", i, &code) == B_OK;
			i++) {
			if (code.IsEmpty())
				continue;
			code.ReplaceAll("-", "_");
			if (language.Length() > 0)
				language << ':';
			language << code;
		}
	}

	BLocaleRoster* roster = BLocaleRoster::Default();
	if (roster != NULL && (locale.IsEmpty() || language.IsEmpty())) {
		if (locale.IsEmpty()) {
			const BLocale* defaultLocale = roster->GetDefaultLocale();
			BFormattingConventions conventions;
			if (defaultLocale != NULL)
				defaultLocale->GetFormattingConventions(&conventions);
			locale_from_conventions(conventions, locale);
		}

		if (language.IsEmpty()) {
			BMessage preferredLanguages;
			if (roster->GetPreferredLanguages(&preferredLanguages) == B_OK) {
				BString code;
				for (int32 i = 0;
					preferredLanguages.FindString("language", i, &code)
						== B_OK; i++) {
					if (code.IsEmpty())
						continue;
					code.ReplaceAll("-", "_");
					if (language.Length() > 0)
						language << ':';
					language << code;
				}
			}
		}
	}

	if (locale.IsEmpty())
		locale = "en_US.UTF-8";

	if (language.IsEmpty()) {
		BString fallback(locale);
		int32 end = fallback.FindFirst('_');
		if (end < 0)
			end = fallback.FindFirst('.');
		if (end > 0)
			fallback.Truncate(end);
		language = fallback;
	}

	return B_OK;
}


void
ApplyLocaleEnvironment(const BString& locale, const BString& language)
{
#ifndef _WIN32
	for (const char* const* variable = kLocaleEnvironmentUnsetVariables;
		*variable != NULL; variable++) {
		unsetenv(*variable);
	}

	if (locale.Length() > 0)
		setenv("LANG", locale.String(), 1);

	if (language.Length() > 0)
		setenv("LANGUAGE", language.String(), 1);
	else
		unsetenv("LANGUAGE");
#else
	(void)locale;
	(void)language;
#endif
}


}	// namespace BPrivate
