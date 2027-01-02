/*
 * Copyright 2006, Haiku, Inc. All Rights Reserved.
 * Distributed under the terms of the MIT License.
 */
#ifndef POWER_STATUS_H
#define POWER_STATUS_H


#include <image.h>


extern const char* kSignature;
extern const char* kDeskbarItemName;

status_t our_image(image_info& image);


#endif	// POWER_STATUS_H
