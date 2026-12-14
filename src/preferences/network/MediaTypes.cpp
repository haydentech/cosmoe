/*
 * Copyright 2005-2015 Haiku, Inc. All rights reserved.
 * Distributed under the terms of the MIT License.
 */


#include "MediaTypes.h"

#include <net/if_media.h>
#include <stdio.h>


struct media_type_name {
	int			subtype;
	const char*	name;
};

static const media_type_name kEthernetMediaTypes[] = {
	{ IFM_AUTO, "auto" },
	{ IFM_10_T, "10BASE-T" },
	{ IFM_100_TX, "100BASE-TX" },
	{ IFM_1000_SX, "1000BASE-SX" },
	{ IFM_1000_T, "1000BASE-T" },
	{ IFM_10G_LR, "10GBASE-LR" },
	{ IFM_10G_SR, "10GBASE-SR" },
	{ IFM_10G_TWINAX, "10GBASE-CR" },
	{ IFM_10G_LRM, "10GBASE-LRM" },
	{ IFM_10G_T, "10GBASE-T" },
	{ IFM_UNKNOWN, "unknown" },
	{ -1, NULL }
};


static const char*
media_subtype_name(int media)
{
	switch (IFM_TYPE(media)) {
		case IFM_ETHER:
		{
			int subtype = IFM_SUBTYPE(media);
			for (int32 index = 0; kEthernetMediaTypes[index].subtype >= 0;
					index++) {
				if (kEthernetMediaTypes[index].subtype == subtype)
					return kEthernetMediaTypes[index].name;
			}
			break;
		}

		case IFM_IEEE80211:
			return "IEEE 802.11";

		case IFM_FDDI:
			return "FDDI";

		case IFM_TOKEN:
			return "token ring";

		default:
			break;
	}

	return NULL;
}


const char*
media_type_to_string(int media)
{
	static char buffer[64];

	if (media < 0)
		return "-";

	const char* name = media_subtype_name(media);
	if (name == NULL)
		return "-";

	const char* duplex = "";
	if ((media & IFM_FULL_DUPLEX) != 0)
		duplex = " full duplex";
	else if ((media & IFM_HALF_DUPLEX) != 0)
		duplex = " half duplex";

	snprintf(buffer, sizeof(buffer), "%s%s", name, duplex);
	return buffer;
}


const char*
media_type_to_icon_name(int media)
{
	switch (IFM_TYPE(media)) {
		case IFM_ETHER:
			return "ether";

		case IFM_IEEE80211:
			return "wifi";

		default:
			return NULL;
	}
}
