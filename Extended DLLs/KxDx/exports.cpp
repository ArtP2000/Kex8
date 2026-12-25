#include "d2ex.h"

//
// The d2d1.dll exports. Every one calls the real Windows 8.1 d2d1.dll and wraps
// the result with the Direct2D 1.3 proxy layer (hooks.cpp/proxy.cpp/thunks.cpp).
// KxDll.dll never rewrites the imports of KxDx.dll itself, so these d2d1.dll
// imports keep resolving to the real d2d1.dll instead of back to KxDx.dll.
//

extern "C" {

HRESULT WINAPI D2ex_CreateFactory(D2D1_FACTORY_TYPE FactoryType, REFIID riid, const D2D1_FACTORY_OPTIONS* FactoryOptions, void** Factory)
{
	// Windows 8.1 has no ID2D1Factory3: create its base and answer with the proxy
	const BOOL WantsFactory3 = IsEqualIID(riid, __uuidof(ID2D1Factory3));
	HRESULT Result = D2D1CreateFactory(FactoryType, WantsFactory3 ? __uuidof(ID2D1Factory2) : riid, FactoryOptions, Factory);

	if (SUCCEEDED(Result) && Factory && *Factory) {
		PrepareFactory((IUnknown*)*Factory);

		if (WantsFactory3) {
			IUnknown* Native = (IUnknown*)*Factory;

			Result = Native->QueryInterface(riid, Factory);
			Native->Release();
		}
	}

	return Result;
}

HRESULT WINAPI D2ex_CreateDevice(IDXGIDevice* DxgiDevice, const D2D1_CREATION_PROPERTIES* CreationProperties, ID2D1Device** Device)
{
	HRESULT Result = D2D1CreateDevice(DxgiDevice, CreationProperties, Device);
	ID2D1Factory* Factory = NULL;

	if (SUCCEEDED(Result) && Device && *Device) {
		PrepareDevice(*Device, DxgiDevice);

		// The factory created along with the device can make more devices and targets
		(*Device)->GetFactory(&Factory);
		if (Factory) {
			PrepareFactory(Factory);
			Factory->Release();
		}
	}

	return Result;
}

HRESULT WINAPI D2ex_CreateDeviceContext(IDXGISurface* Surface, const D2D1_CREATION_PROPERTIES* CreationProperties, ID2D1DeviceContext** DeviceContext)
{
	HRESULT Result = D2D1CreateDeviceContext(Surface, CreationProperties, DeviceContext);
	IDXGIDevice* DxgiDevice = NULL;
	ID2D1Factory* Factory = NULL;

	if (SUCCEEDED(Result) && DeviceContext && *DeviceContext) {
		if (Surface)
			Surface->GetDevice(IID_PPV_ARGS(&DxgiDevice));

		PrepareRenderTarget(*DeviceContext, DxgiDevice);

		(*DeviceContext)->GetFactory(&Factory);
		if (Factory) {
			PrepareFactory(Factory);
			Factory->Release();
		}

		if (DxgiDevice)
			DxgiDevice->Release();
	}

	return Result;
}

//
// Math helpers, unchanged
//

void WINAPI D2ex_MakeRotateMatrix(FLOAT Angle, D2D1_POINT_2F Center, D2D1_MATRIX_3X2_F* Matrix)
{
	D2D1MakeRotateMatrix(Angle, Center, Matrix);
}

void WINAPI D2ex_MakeSkewMatrix(FLOAT AngleX, FLOAT AngleY, D2D1_POINT_2F Center, D2D1_MATRIX_3X2_F* Matrix)
{
	D2D1MakeSkewMatrix(AngleX, AngleY, Center, Matrix);
}

BOOL WINAPI D2ex_IsMatrixInvertible(const D2D1_MATRIX_3X2_F* Matrix)
{
	return D2D1IsMatrixInvertible(Matrix);
}

BOOL WINAPI D2ex_InvertMatrix(D2D1_MATRIX_3X2_F* Matrix)
{
	return D2D1InvertMatrix(Matrix);
}

D2D1_COLOR_F WINAPI D2ex_ConvertColorSpace(D2D1_COLOR_SPACE SourceColorSpace, D2D1_COLOR_SPACE DestinationColorSpace, const D2D1_COLOR_F* Color)
{
	return D2D1ConvertColorSpace(SourceColorSpace, DestinationColorSpace, Color);
}

void WINAPI D2ex_SinCos(FLOAT Angle, FLOAT* Sin, FLOAT* Cos)
{
	D2D1SinCos(Angle, Sin, Cos);
}

FLOAT WINAPI D2ex_Tan(FLOAT Angle)
{
	return D2D1Tan(Angle);
}

FLOAT WINAPI D2ex_Vec3Length(FLOAT X, FLOAT Y, FLOAT Z)
{
	return D2D1Vec3Length(X, Y, Z);
}

FLOAT WINAPI D2ex_ComputeMaximumScaleFactor(const D2D1_MATRIX_3X2_F* Matrix)
{
	return D2D1ComputeMaximumScaleFactor(Matrix);
}

} // extern "C"
