//
// Minimal replacements for what the compiler expects from the CRT.
// The DLL is linked with /NODEFAULTLIB and /ENTRY:DllMain.
//

#include <Windows.h>
#include <intrin.h>
#include <new>

extern "C" {

// The compiler emits calls to these for struct copies, zeroing and IsEqualGUID
#pragma function(memset, memcpy, memcmp)

void* __cdecl memset(void* Destination, int Value, size_t Size)
{
	__stosb((unsigned char*)Destination, (unsigned char)Value, Size);
	return Destination;
}

void* __cdecl memcpy(void* Destination, const void* Source, size_t Size)
{
	__movsb((unsigned char*)Destination, (const unsigned char*)Source, Size);
	return Destination;
}

int __cdecl memcmp(const void* Buffer1, const void* Buffer2, size_t Size)
{
	const unsigned char* a = (const unsigned char*)Buffer1;
	const unsigned char* b = (const unsigned char*)Buffer2;

	for (; Size; Size--, a++, b++) {
		if (*a != *b)
			return (*a < *b) ? -1 : 1;
	}

	return 0;
}

// Referenced whenever floating point is used (UISettings returns Size and DOUBLE)
int _fltused = 0;

// Called if a pure virtual method is ever invoked through a half-constructed object
int __cdecl _purecall(void)
{
	__fastfail(FAST_FAIL_FATAL_APP_EXIT);
	return 0;
}

} // extern "C"

//
// Heap allocation for C++ objects. Every allocation in the library uses
// new (std::nothrow), so nothing here ever throws.
//

const std::nothrow_t std::nothrow{};

void* __cdecl operator new(size_t Size, const std::nothrow_t&) noexcept
{
	return HeapAlloc(GetProcessHeap(), 0, Size);
}

void* __cdecl operator new(size_t Size)
{
	return HeapAlloc(GetProcessHeap(), 0, Size);
}

void __cdecl operator delete(void* Block) noexcept
{
	if (Block)
		HeapFree(GetProcessHeap(), 0, Block);
}

void __cdecl operator delete(void* Block, size_t) noexcept
{
	operator delete(Block);
}
