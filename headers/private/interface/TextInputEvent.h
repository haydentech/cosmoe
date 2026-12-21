/*
 * Copyright 2026, Cosmoe Project
 * Distributed under the terms of the MIT License.
 *
 * Private message between BWindow and a focused view that handles text input.
 */

#ifndef _TEXT_INPUT_EVENT_H_
#define _TEXT_INPUT_EVENT_H_

#include <SupportDefs.h>

const uint32 B_TEXT_INPUT_EVENT = 'TInp';

enum {
	B_TEXT_INPUT_PREEDIT = 1,
	B_TEXT_INPUT_COMMIT = 2,
	B_TEXT_INPUT_CANCEL = 3,
	B_TEXT_INPUT_LOCATION_REQUEST = 4
};

#endif /* _TEXT_INPUT_EVENT_H_ */
