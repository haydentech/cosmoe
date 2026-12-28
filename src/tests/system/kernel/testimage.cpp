//------------------------------------------------------------------------------
//	Copyright (c) 2004-2026, Bill Hayden
//
//	Permission is hereby granted, free of charge, to any person obtaining a
//	copy of this software and associated documentation files (the "Software"),
//	to deal in the Software without restriction, including without limitation
//	the rights to use, copy, modify, merge, publish, distribute, sublicense,
//	and/or sell copies of the Software, and to permit persons to whom the
//	Software is furnished to do so, subject to the following conditions:
//
//	The above copyright notice and this permission notice shall be included in
//	all copies or substantial portions of the Software.
//
//	THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
//	IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
//	FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
//	AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
//	LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
//	FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
//	DEALINGS IN THE SOFTWARE.
//
//	File Name:		testimage.cpp
//	Authors:		Bill Hayden (hayden@haydentech.com)
//------------------------------------------------------------------------------

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <dlfcn.h>
#include <unistd.h>
#else
#include <windows.h>
// Windows equivalents for dlfcn.h
#define RTLD_LAZY 0
#define dlopen(name, flags) (void*)LoadLibraryA(name)
#define dlsym(handle, name) (void*)GetProcAddress((HMODULE)handle, name)
#define dlclose(handle) FreeLibrary((HMODULE)handle)
static inline const char* dlerror(void) { 
    static char buf[256];
    FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM, NULL, GetLastError(), 0, buf, sizeof(buf), NULL);
    return buf;
}
#endif

#include <OS.h>
#include <image.h>

static int sFailures = 0;

#define TEST_FAIL(...) \
	do { \
		++sFailures; \
		printf(__VA_ARGS__); \
	} while (0)

const char* get_image_type_name(int type) {
	switch (type) {
		case B_APP_IMAGE: return "APP";
		case B_LIBRARY_IMAGE: return "LIBRARY";
		default: return "UNKNOWN";
	}
}

const char* get_basename(const char* path) {
	const char* last_slash = strrchr(path, '/');
#ifdef _WIN32
	const char* last_backslash = strrchr(path, '\\');
	if (last_backslash && (!last_slash || last_backslash > last_slash))
		last_slash = last_backslash;
#endif
	return last_slash ? last_slash + 1 : path;
}

void test_get_image_info()
{
	printf("\n=== Testing _get_image_info ===\n");
	
	// Load a test library (platform-specific)
#ifdef _WIN32
	const char* lib_name = "libbe.dll";
	const char* sym_name = "create_sem";
#elif defined(__APPLE__)
	const char* lib_name = "libm.dylib";
	const char* sym_name = "cos";
#elif defined(HAIKU_HOST_PLATFORM_BSD)
	const char* lib_name = "libm.so";
	const char* sym_name = "cos";
#else
	const char* lib_name = "libm.so.6";
	const char* sym_name = "cos";
#endif
	
	image_id image = load_add_on(lib_name);
	if (image < 0) {
		TEST_FAIL("FAIL: Could not load %s\n", lib_name);
		return;
	}
	
	// Test 1: Get info using the opaque image ID.
	printf("\nTest 1: _get_image_info with image ID\n");
	void* symbol = NULL;
	if (get_image_symbol(image, sym_name, B_SYMBOL_TYPE_TEXT, &symbol) == B_OK) {
		image_info info;
		status_t result = _get_image_info(image, &info, sizeof(info));
		
		if (result == B_OK) {
			printf("  PASS: Got image info for %s\n", lib_name);
			printf("    Name: %s\n", get_basename(info.name));
			printf("    Text: %p, size: %d KB\n", info.text, info.text_size / 1024);
			printf("    Data: %p, size: %d KB\n", info.data, info.data_size / 1024);
			
			// Verify the data looks reasonable
			if (info.text_size > 0 && info.text_size < 10 * 1024 * 1024) {
				printf("  PASS: Text size is reasonable\n");
			} else {
				TEST_FAIL("  FAIL: Text size looks wrong: %d\n", info.text_size);
			}
		} else {
			TEST_FAIL("  FAIL: _get_image_info returned %d\n", result);
		}
	} else {
		TEST_FAIL("  FAIL: Could not resolve %s in %s\n", sym_name, lib_name);
	}
	
	// Test 2: Error handling - NULL info pointer
	printf("\nTest 2: Error handling - NULL info pointer\n");
	status_t result = _get_image_info(image, NULL, sizeof(image_info));
	if (result == B_BAD_VALUE) {
		printf("  PASS: NULL info returns B_BAD_VALUE\n");
	} else {
		TEST_FAIL("  FAIL: Expected B_BAD_VALUE, got %d\n", result);
	}
	
	// Test 3: Error handling - invalid image_id
	printf("\nTest 3: Error handling - invalid image_id\n");
	image_info info;
	result = _get_image_info(B_BAD_IMAGE_ID, &info, sizeof(info));
	if (result == B_BAD_IMAGE_ID) {
		printf("  PASS: Invalid image_id returns B_BAD_IMAGE_ID\n");
	} else {
		TEST_FAIL("  FAIL: Expected B_BAD_IMAGE_ID, got %d\n", result);
	}
	
	// Test 4: Error handling - wrong size
	printf("\nTest 4: Error handling - wrong size\n");
	result = _get_image_info(image, &info, sizeof(info) - 1);
	if (result == B_BAD_VALUE) {
		printf("  PASS: Wrong size returns B_BAD_VALUE\n");
	} else {
		TEST_FAIL("  FAIL: Expected B_BAD_VALUE, got %d\n", result);
	}
	
	unload_add_on(image);
}

void test_get_next_image_info()
{
	printf("\n=== Testing _get_next_image_info ===\n");
	
	// Load some libraries to make the test interesting
	printf("\nLoading test libraries...\n");
#ifdef _WIN32
	// On Windows, load some DLLs that should be available
	image_id libm = load_add_on("msvcrt.dll");
	image_id libpthread = load_add_on("libwinpthread-1.dll");
	image_id libdl = load_add_on("kernel32.dll");
#elif defined(__APPLE__)
	image_id libm = load_add_on("libm.dylib");
	image_id libpthread = load_add_on("libSystem.B.dylib");
	image_id libdl = load_add_on("libSystem.B.dylib");
#elif defined(HAIKU_HOST_PLATFORM_BSD)
	image_id libm = load_add_on("libm.so");
	image_id libpthread = load_add_on("libpthread.so");
	image_id libdl = load_add_on("libdl.so");
#else
	image_id libm = load_add_on("libm.so.6");
	image_id libpthread = load_add_on("libpthread.so.0");
	image_id libdl = load_add_on("libdl.so.2");
#endif
	
	printf("\nTest 1: Enumerate all loaded images\n");
	printf("%-4s %-10s %-40s %12s %12s\n", "Seq", "Type", "Name", "Text Size", "Data Size");
	printf("====================================================================================\n");
	
	int32 cookie = 0;
	image_info info;
	status_t result;
	int count = 0;
	bool found_app = false;
	bool found_library = false;
	
	while ((result = _get_next_image_info(B_CURRENT_TEAM, &cookie, &info, sizeof(info))) == B_OK) {
		printf("%-4d %-10s %-40s %10d KB %10d KB\n",
		       info.sequence,
		       get_image_type_name(info.type),
		       get_basename(info.name),
		       info.text_size / 1024,
		       info.data_size / 1024);
		
		if (info.type == B_APP_IMAGE) found_app = true;
		if (info.type == B_LIBRARY_IMAGE) found_library = true;
		
		count++;
		
		// Safety check - don't iterate forever
		if (count > 1000) {
			printf("WARNING: stopped after 1000 images\n");
			break;
		}
	}
	
	printf("================================================================================\n");
	printf("Total: %d images loaded\n", count);
	
	if (result == B_ENTRY_NOT_FOUND) {
		printf("  PASS: Iteration ended with B_ENTRY_NOT_FOUND\n");
	} else {
		TEST_FAIL("  FAIL: Iteration ended with unexpected status %d\n", result);
	}
	
	if (count > 0) {
		printf("  PASS: Found %d images\n", count);
	} else {
		TEST_FAIL("  FAIL: No images found\n");
	}
	
	if (found_app) {
		printf("  PASS: Found at least one B_APP_IMAGE\n");
	} else {
		TEST_FAIL("  FAIL: No B_APP_IMAGE found\n");
	}
	
	if (found_library) {
		printf("  PASS: Found at least one B_LIBRARY_IMAGE\n");
	} else {
		TEST_FAIL("  FAIL: No B_LIBRARY_IMAGE found\n");
	}
	
	// Test 2: Error handling - NULL cookie
	printf("\nTest 2: Error handling - NULL cookie\n");
	result = _get_next_image_info(B_CURRENT_TEAM, NULL, &info, sizeof(info));
	if (result == B_BAD_VALUE) {
		printf("  PASS: NULL cookie returns B_BAD_VALUE\n");
	} else {
		TEST_FAIL("  FAIL: Expected B_BAD_VALUE, got %d\n", result);
	}
	
	// Test 3: Error handling - NULL info
	printf("\nTest 3: Error handling - NULL info\n");
	cookie = 0;
	result = _get_next_image_info(B_CURRENT_TEAM, &cookie, NULL, sizeof(info));
	if (result == B_BAD_VALUE) {
		printf("  PASS: NULL info returns B_BAD_VALUE\n");
	} else {
		TEST_FAIL("  FAIL: Expected B_BAD_VALUE, got %d\n", result);
	}
	
	// Test 4: Error handling - invalid team
	printf("\nTest 4: Error handling - invalid team\n");
	cookie = 0;
	result = _get_next_image_info(99999, &cookie, &info, sizeof(info));
	if (result == B_BAD_TEAM_ID) {
		printf("  PASS: Invalid team returns B_BAD_TEAM_ID\n");
	} else {
		TEST_FAIL("  FAIL: Expected B_BAD_TEAM_ID, got %d\n", result);
	}
	
	// Test 5: Verify sequence numbers are sequential
	printf("\nTest 5: Verify sequence numbers are sequential\n");
	cookie = 0;
	int32 expected_seq = 0;
	bool sequences_valid = true;
	
	while ((result = _get_next_image_info(B_CURRENT_TEAM, &cookie, &info, sizeof(info))) == B_OK) {
		if (info.sequence != expected_seq) {
			TEST_FAIL("  FAIL: Expected sequence %d, got %d\n", expected_seq, info.sequence);
			sequences_valid = false;
			break;
		}
		expected_seq++;
		
		if (expected_seq > 100) break;  // Safety
	}
	
	if (sequences_valid) {
		printf("  PASS: All sequence numbers are sequential\n");
	}
	
	// Cleanup
	if (libm >= 0) unload_add_on(libm);
	if (libpthread >= 0) unload_add_on(libpthread);
	if (libdl >= 0) unload_add_on(libdl);
}

int main()
{
	printf("==============================================\n");
	printf("  Image API Tests\n");
	printf("==============================================\n");
	
	test_get_image_info();
	test_get_next_image_info();
	
	printf("\n==============================================\n");
	printf("  Image Test Summary\n");
	printf("  Failures: %d\n", sFailures);
	printf("==============================================\n");
	
	return sFailures == 0 ? 0 : 1;
}
