/*
 * Copyright 2026, Cosmoe Project
 * Distributed under the terms of the MIT License.
 *
 * Backend-neutral text input (IME) types shared by the backend interface
 * and the C API wrapper.
 */

#ifndef _COSMOE_TEXT_INPUT_H_
#define _COSMOE_TEXT_INPUT_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum cosmoe_text_input_event_type {
	COSMOE_TEXT_INPUT_PREEDIT = 1,
	COSMOE_TEXT_INPUT_COMMIT = 2,
	COSMOE_TEXT_INPUT_DELETE_SURROUNDING = 3 /* reserved, not sent in v1 */
};

typedef struct cosmoe_text_input_event {
	int32_t type;          /* one of cosmoe_text_input_event_type */
	const char* text;      /* UTF-8, valid only during the callback */
	int32_t cursor_begin;  /* PREEDIT: byte offset in text, -1 means hidden */
	int32_t cursor_end;    /* PREEDIT: byte offset in text, -1 means hidden */
	int32_t delete_before; /* DELETE_SURROUNDING: bytes before the caret */
	int32_t delete_after;  /* DELETE_SURROUNDING: bytes after the caret */
} cosmoe_text_input_event;

typedef void (*cosmoe_text_input_handler_t)(void* window,
	const cosmoe_text_input_event* event, void* data);

#ifdef __cplusplus
}
#endif

#endif /* _COSMOE_TEXT_INPUT_H_ */
