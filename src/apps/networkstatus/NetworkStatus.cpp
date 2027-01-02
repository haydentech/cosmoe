/*
 * Copyright 2006-2008, Haiku, Inc. All Rights Reserved.
 * Distributed under the terms of the MIT License.
 *
 * Authors:
 *		Axel Dörfler, axeld@pinc-software.de
 *		Stephan Aßmus <superstippi@gmx.de>
 *
 * Cosmoe port: small command line tool to add or remove the NetworkStatus
 * replicant in Deskbar.
 */

#include "NetworkStatus.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <Application.h>
#include <Deskbar.h>
#include <Entry.h>


#ifndef NETWORKSTATUS_ADDON_PATH
#define NETWORKSTATUS_ADDON_PATH "networkstatus.so"
#endif


static void
usage()
{
	puts("usage: networkstatus [--deskbar [path]] [--remove]");
	puts("--deskbar [path]: install the network replicant into Deskbar.");
	puts("--remove: remove the network replicant from Deskbar.");
}


int
main(int argc, char** argv)
{
	if (argc < 2) {
		usage();
		return 1;
	}

	if (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0) {
		usage();
		return 0;
	}

	BApplication app(kSignature);
	BDeskbar deskbar;

	if (strcmp(argv[1], "--deskbar") == 0) {
		const char* addonPath = argc > 2 ? argv[2] : NETWORKSTATUS_ADDON_PATH;
		BEntry entry(addonPath);
		entry_ref ref;
		status_t err = entry.InitCheck();
		if (err == B_OK)
			err = entry.GetRef(&ref);
		if (err == B_OK)
			err = deskbar.AddItem(&ref);

		if (err != B_OK) {
			fprintf(stderr, "networkstatus: cannot add '%s': %s\n",
				addonPath, strerror(err));
			return 1;
		}
		return 0;
	}

	if (strcmp(argv[1], "--remove") == 0) {
		status_t err = deskbar.RemoveItem(kDeskbarItemName);
		if (err != B_OK) {
			fprintf(stderr, "networkstatus: cannot remove item: %s\n",
				strerror(err));
			return 1;
		}
		return 0;
	}

	usage();
	return 1;
}
