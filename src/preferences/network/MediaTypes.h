/*
 * Copyright 2005-2015 Haiku, Inc. All rights reserved.
 * Distributed under the terms of the MIT License.
 */
#ifndef MEDIA_TYPES_H
#define MEDIA_TYPES_H


#include <SupportDefs.h>


/*!	Returns a human readable name for an \a media value as returned by
	BNetworkInterface::Media() or BNetworkDevice::Media(), for example
	"1000BASE-T full duplex". Returns "-" when the media is unknown.
*/
const char* media_type_to_string(int media);

/*!	Returns the name of the icon that fits \a media, or NULL if there is no
	specific icon.
*/
const char* media_type_to_icon_name(int media);


#endif	// MEDIA_TYPES_H
