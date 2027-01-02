/*
 * Copyright 2003-2009, Haiku. All rights reserved.
 * Distributed under the terms of the MIT License.
 *
 * Authors:
 *		Jérôme Duval
 *		François Revol
 *		Marcus Overhagen
 *		Jonas Sundström
 *
 * Cosmoe port: command line tool to add, list and remove the volume
 * replicant in Deskbar.
 */

#include "desklink.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <Application.h>
#include <Deskbar.h>
#include <Entry.h>


#ifndef DESKLINK_ADDON_PATH
#define DESKLINK_ADDON_PATH "desklink.so"
#endif


static void
usage()
{
	puts("usage: desklink [--add-volume [path]] [--list] [--remove]");
	puts("--add-volume [path]: install the volume replicant into Deskbar.");
	puts("--list: list all Deskbar items.");
	puts("--remove: remove the volume replicant from Deskbar.");
}


int
main(int argc, char** argv)
{
	if (argc < 2) {
		usage();
		return 1;
	}

	BApplication app(kAppSignature);
	BDeskbar deskbar;
	status_t err = B_OK;

	if (strcmp(argv[1], "--add-volume") == 0) {
		const char* addonPath = argc > 2 ? argv[2] : DESKLINK_ADDON_PATH;
		BEntry entry(addonPath);
		entry_ref ref;
		err = entry.InitCheck();
		if (err == B_OK)
			err = entry.GetRef(&ref);
		if (err == B_OK)
			err = deskbar.AddItem(&ref);

		if (err != B_OK) {
			fprintf(stderr, "desklink: cannot add '%s': %s\n", addonPath,
				strerror(err));
			return 1;
		}
		return 0;
	}

	if (strcmp(argv[1], "--list") == 0) {
		int32 count = deskbar.CountItems();
		int32 found = 0;
		int32 j = 0;
		printf("Deskbar items:\n");
		while (found < count) {
			const char* name = NULL;
			if (deskbar.GetItemInfo(j, &name) == B_OK) {
				printf("Item %d: '%s'\n", (int)j, name);
				free((void*)name);
				found++;
			}
			j++;
		}
		return 0;
	}

	if (strcmp(argv[1], "--remove") == 0) {
		int32 found = 0;
		int32 id;
		while (deskbar.GetItemInfo("MediaReplicant", &id) == B_OK) {
			err = deskbar.RemoveItem(id);
			if (err != B_OK) {
				fprintf(stderr, "desklink: error removing replicant: %s\n",
					strerror(err));
				break;
			}
			found++;
		}
		printf("Removed %d items.\n", (int)found);
		return 0;
	}

	usage();
	return 1;
}
