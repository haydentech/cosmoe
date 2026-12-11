/*
 * Copyright 2007-2026, Haiku, Inc. All rights reserved.
 * Distributed under the terms of the MIT License.
 */
#ifndef _BYTE_ORDER_H
#define _BYTE_ORDER_H


#include <BeBuild.h>

/* Try platform-specific endian headers in a safe way. Use __has_include
 * when available so we don't unconditionally include a header that
 * doesn't exist (which causes hard errors on Windows/MSYS).
 */
#if defined(__APPLE__)
# include <machine/endian.h>
#include <libkern/OSByteOrder.h>
#define htole16(x) OSSwapHostToLittleInt16(x)
#define le16toh(x) OSSwapLittleToHostInt16(x)
#define htobe16(x) OSSwapHostToBigInt16(x)
#define be16toh(x) OSSwapBigToHostInt16(x)
#define htole32(x) OSSwapHostToLittleInt32(x)
#define le32toh(x) OSSwapLittleToHostInt32(x)
#define htobe32(x) OSSwapHostToBigInt32(x)
#define be32toh(x) OSSwapBigToHostInt32(x)
#define htole64(x) OSSwapHostToLittleInt64(x)
#define le64toh(x) OSSwapLittleToHostInt64(x)
#define htobe64(x) OSSwapHostToBigInt64(x)
#define be64toh(x) OSSwapBigToHostInt64(x)
#elif defined(__has_include)
# if __has_include(<endian.h>)
#  include <endian.h>
# elif __has_include(<sys/endian.h>)
#  include <sys/endian.h>
# elif __has_include(<machine/endian.h>)
#  include <machine/endian.h>
# else
/* no endian headers available; we'll provide fallbacks below */
# endif
#else
/* Older compilers without __has_include: try common headers but don't
 * error out if they're missing — the preprocessor will handle failures
 * as regular includes. On Windows this will typically fail, so we still
 * provide fallbacks below.
 */
# include <endian.h>
#endif

#include <SupportDefs.h>
#include <TypeConstants.h>

#if defined(_WIN32) || defined(_WIN64)
#ifndef htole16
#define htole16(arg) ((uint16)(arg))
#define htole32(arg) ((uint32)(arg))
#define htole64(arg) ((uint64)(arg))
#endif
#ifndef le16toh
#define le16toh(arg) ((uint16)(arg))
#define le32toh(arg) ((uint32)(arg))
#define le64toh(arg) ((uint64)(arg))
#endif
#ifndef htobe16
#define htobe16(arg) __swap_int16(arg)
#define htobe32(arg) __swap_int32(arg)
#define htobe64(arg) __swap_int64(arg)
#endif
#ifndef be16toh
#define be16toh(arg) __swap_int16(arg)
#define be32toh(arg) __swap_int32(arg)
#define be64toh(arg) __swap_int64(arg)
#endif
#endif

/* Provide fallback endian macros when platform headers weren't available. */
#if !defined(BYTE_ORDER)
	#if defined(__APPLE__)
		/* macOS should have defined BYTE_ORDER above via machine/endian.h */
	#elif defined(_WIN32) || defined(_WIN64)
		/* Windows is little-endian */
		#ifndef __LITTLE_ENDIAN
			#define __LITTLE_ENDIAN 1234
		#endif
		#ifndef __BIG_ENDIAN
			#define __BIG_ENDIAN 4321
		#endif
		#define BYTE_ORDER __LITTLE_ENDIAN
	#else
		/* As a conservative default, assume little-endian */
		#ifndef __LITTLE_ENDIAN
			#define __LITTLE_ENDIAN 1234
		#endif
		#ifndef __BIG_ENDIAN
			#define __BIG_ENDIAN 4321
		#endif
		#define BYTE_ORDER __LITTLE_ENDIAN
	#endif
#endif


/* swap directions */
typedef enum {
	B_SWAP_HOST_TO_LENDIAN,
	B_SWAP_HOST_TO_BENDIAN,
	B_SWAP_LENDIAN_TO_HOST,
	B_SWAP_BENDIAN_TO_HOST,
	B_SWAP_ALWAYS
} swap_action;


/* always swap macros */
#define B_SWAP_DOUBLE(arg)   __swap_double(arg)
#define B_SWAP_FLOAT(arg)    __swap_float(arg)

/* macOS/BSD uses LITTLE_ENDIAN, Linux uses __LITTLE_ENDIAN */
#if !defined(__LITTLE_ENDIAN) && defined(LITTLE_ENDIAN)
#define __LITTLE_ENDIAN LITTLE_ENDIAN
#endif
#if !defined(__BIG_ENDIAN) && defined(BIG_ENDIAN)
#define __BIG_ENDIAN BIG_ENDIAN
#endif

#if BYTE_ORDER == __LITTLE_ENDIAN
/* Host is little endian */

#define B_HOST_IS_LENDIAN 1
#define B_HOST_IS_BENDIAN 0

#define B_SWAP_INT64(arg)		htobe64(arg)
#define B_SWAP_INT32(arg)		htobe32(arg)
#define B_SWAP_INT16(arg)		htobe16(arg)

#define B_HOST_TO_LENDIAN_DOUBLE(arg)	(double)(arg)
#define B_HOST_TO_LENDIAN_FLOAT(arg)	(float)(arg)
#define B_LENDIAN_TO_HOST_DOUBLE(arg)	(double)(arg)
#define B_LENDIAN_TO_HOST_FLOAT(arg)	(float)(arg)

#define B_HOST_TO_BENDIAN_DOUBLE(arg)	__swap_double(arg)
#define B_HOST_TO_BENDIAN_FLOAT(arg)	__swap_float(arg)
#define B_BENDIAN_TO_HOST_DOUBLE(arg)	__swap_double(arg)
#define B_BENDIAN_TO_HOST_FLOAT(arg)	__swap_float(arg)
#elif BYTE_ORDER == BIG_ENDIAN
#define B_HOST_IS_LENDIAN 0
#define B_HOST_IS_BENDIAN 1

#define B_SWAP_INT64(arg)		htole64(arg)
#define B_SWAP_INT32(arg)		htole32(arg)
#define B_SWAP_INT16(arg)		htole16(arg)

#define B_HOST_TO_LENDIAN_DOUBLE(arg)	__swap_double(arg)
#define B_HOST_TO_LENDIAN_FLOAT(arg)	__swap_float(arg)
#define B_LENDIAN_TO_HOST_DOUBLE(arg)	__swap_double(arg)
#define B_LENDIAN_TO_HOST_FLOAT(arg)	__swap_float(arg)

#define B_HOST_TO_BENDIAN_DOUBLE(arg)	(double)(arg)
#define B_HOST_TO_BENDIAN_FLOAT(arg)	(float)(arg)
#define B_BENDIAN_TO_HOST_DOUBLE(arg)	(double)(arg)
#define B_BENDIAN_TO_HOST_FLOAT(arg)	(float)(arg)
#endif

#define B_HOST_TO_LENDIAN_INT64(arg)	htole64(arg)
#define B_HOST_TO_LENDIAN_INT32(arg)	htole32(arg)
#define B_HOST_TO_LENDIAN_INT16(arg)	htole16(arg)

#define B_LENDIAN_TO_HOST_INT64(arg)	le64toh(arg)
#define B_LENDIAN_TO_HOST_INT32(arg)	le32toh(arg)
#define B_LENDIAN_TO_HOST_INT16(arg)	le16toh(arg)

#define B_HOST_TO_BENDIAN_INT64(arg)	htobe64(arg)
#define B_HOST_TO_BENDIAN_INT32(arg)	htobe32(arg)
#define B_HOST_TO_BENDIAN_INT16(arg)	htobe16(arg)

#define B_BENDIAN_TO_HOST_INT64(arg)	be64toh(arg)
#define B_BENDIAN_TO_HOST_INT32(arg)	be32toh(arg)
#define B_BENDIAN_TO_HOST_INT16(arg)	be16toh(arg)


#ifdef __cplusplus
extern "C" {
#endif	/* __cplusplus */


extern status_t swap_data(type_code type, void *data, size_t length,
	swap_action action);
extern bool is_type_swapped(type_code type);


/* Private implementations */
extern double __swap_double(double arg);
extern float  __swap_float(float arg);
#if __GNUC__ >= 4
#define __swap_int64(arg)	(uint64)__builtin_bswap64(arg)
#define __swap_int32(arg)	(uint32)__builtin_bswap32(arg)
#define __swap_int16(arg)	(uint16)__builtin_bswap16(arg)
#else
extern uint64 __swap_int64(uint64 arg);
extern uint32 __swap_int32(uint32 arg);
extern uint16 __swap_int16(uint16 arg);
#endif

#ifdef __cplusplus
}
#endif	/*  __cplusplus */

#endif	/* _BYTE_ORDER_H */
