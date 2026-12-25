///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     NoCrt.c
//
// Abstract:
//
//     Kex8 DLLs are built without the C runtime. The compiler may still emit
//     calls to memset/memcpy/memmove/memcmp (e.g. for structure initialization
//     or copies), so we provide minimal implementations here. The Windows 8.1
//     SDK ntdll.lib does not contain import stubs for these.
//
///////////////////////////////////////////////////////////////////////////////

#include <stddef.h>
#include <string.h>

#pragma function(memset, memcpy, memmove, memcmp)

//
// Destination pointers are volatile so that the optimizer cannot turn these
// loops back into calls to memset/memcpy (which would recurse infinitely).
//

void * __cdecl memset(void *Destination, int Value, size_t Count)
{
	volatile unsigned char *Pointer = (unsigned char *) Destination;

	while (Count--) {
		*Pointer++ = (unsigned char) Value;
	}

	return Destination;
}

void * __cdecl memcpy(void *Destination, const void *Source, size_t Count)
{
	volatile unsigned char *To = (unsigned char *) Destination;
	const unsigned char *From = (const unsigned char *) Source;

	while (Count--) {
		*To++ = *From++;
	}

	return Destination;
}

void * __cdecl memmove(void *Destination, const void *Source, size_t Count)
{
	volatile unsigned char *To = (unsigned char *) Destination;
	const unsigned char *From = (const unsigned char *) Source;

	if (To < From) {
		while (Count--) {
			*To++ = *From++;
		}
	} else if (To > From) {
		To += Count;
		From += Count;

		while (Count--) {
			*--To = *--From;
		}
	}

	return Destination;
}

int __cdecl memcmp(const void *Buffer1, const void *Buffer2, size_t Count)
{
	const unsigned char *Pointer1 = (const unsigned char *) Buffer1;
	const unsigned char *Pointer2 = (const unsigned char *) Buffer2;

	while (Count--) {
		if (*Pointer1 != *Pointer2) {
			return *Pointer1 - *Pointer2;
		}

		++Pointer1;
		++Pointer2;
	}

	return 0;
}
