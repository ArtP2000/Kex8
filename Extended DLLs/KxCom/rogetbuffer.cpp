///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     rogetbuffer.cpp
//
// Abstract:
//
//     RoGetBufferMarshaler (Windows 10 16299). This function does not exist in
//     the Windows 8.1 combase, so it is implemented here.
//
///////////////////////////////////////////////////////////////////////////////

#include <Windows.h>
#include <Unknwn.h>

extern "C" HRESULT WINAPI RoGetBufferMarshaler(
	_Out_ IUnknown** BufferMarshaler)
{
	if (BufferMarshaler)
		*BufferMarshaler = nullptr;

	return E_NOTIMPL;
}
