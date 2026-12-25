#include "Header.h"

//
// Windows.System.Profile.AnalyticsInfo (Windows 10). Programs read it to learn
// the device family and the OS version.
//

// DeviceFamilyVersion is the 64-bit value (major << 48 | minor << 32 | build << 16 | revision)
// written as a decimal number. Built from 16-bit parts so that no 64-bit division
// (a CRT helper on x86) is needed.
static void FormatDeviceFamilyVersion(const USHORT Parts[4], PWSTR Buffer, ULONG Cch)
{
	BYTE Digits[24] = { 0 };   // least significant first; 2^64 has 20 digits
	ULONG Count = 1, i, j;

	for (i = 0; i < 4; i++) {
		ULONG Carry = Parts[i];

		// Digits = Digits * 65536 + Parts[i]
		for (j = 0; j < Count; j++) {
			ULONG Value = Digits[j] * 65536UL + Carry;
			Digits[j] = (BYTE)(Value % 10);
			Carry = Value / 10;
		}

		while (Carry && Count < ARRAYSIZE(Digits)) {
			Digits[Count++] = (BYTE)(Carry % 10);
			Carry /= 10;
		}
	}

	while (Count > 1 && Digits[Count - 1] == 0)
		Count--;

	for (i = 0; i < Count && i + 1 < Cch; i++)
		Buffer[i] = L'0' + Digits[Count - 1 - i];
	Buffer[i] = L'\0';
}

class CAnalyticsVersionInfo : public IAnalyticsVersionInfo
{
public:
	STDMETHODIMP QueryInterface(_In_ REFIID riid, _Out_ void** ppv) override {
		if (!ppv)
			return E_POINTER;

		*ppv = nullptr;

		if (IsEqualGUID(riid, IID_IUnknown) ||
			IsEqualGUID(riid, IID_IAgileObject) ||
			IsEqualGUID(riid, IID_IInspectable) ||
			IsEqualGUID(riid, __uuidof(IAnalyticsVersionInfo)))
		{
			*ppv = static_cast<IAnalyticsVersionInfo*>(this);
		}
		else
		{
			return E_NOINTERFACE;
		}
		AddRef();
		return S_OK;
	}

	STDMETHODIMP_(ULONG) AddRef() override { return 1; }
	STDMETHODIMP_(ULONG) Release() override { return 1; }

	STDMETHODIMP GetIids(_Out_ ULONG* iidCount, _Out_ IID** iids) override {
		static const IID Iids[] = { __uuidof(IAnalyticsVersionInfo) };
		return CopyIids(Iids, iidCount, iids);
	}

	STDMETHODIMP GetRuntimeClassName(_Out_ HSTRING* className) override {
		if (!className)
			return E_POINTER;

		return CreateHString(L"Windows.System.Profile.AnalyticsVersionInfo", className);
	}

	STDMETHODIMP GetTrustLevel(_Out_ TrustLevel* trustLevel) override {
		return GetBaseTrust(trustLevel);
	}

	STDMETHODIMP get_DeviceFamily(HSTRING* value) override {
		if (!value)
			return E_POINTER;

		return CreateHString(L"Windows.Desktop", value);
	}

	// The version the program sees elsewhere. An extended DLL which looks up
	// RtlGetVersion gets the real one, so the spoofed version is asked for by name.
	STDMETHODIMP get_DeviceFamilyVersion(HSTRING* value) override {
		typedef LONG (NTAPI *PFN_RtlGetVersion)(PRTL_OSVERSIONINFOW);
		typedef BOOLEAN (NTAPI *PFN_KexQuerySpoofedVersion)(PULONG, PULONG, PULONG, PUSHORT);
		RTL_OSVERSIONINFOW Version = { sizeof(Version) };
		PFN_RtlGetVersion RtlGetVersion;
		PFN_KexQuerySpoofedVersion KexQuerySpoofedVersion = NULL;
		HMODULE KxDll = GetModuleHandleW(L"kxdll.dll");
		USHORT Parts[4];
		WCHAR Buffer[24];

		if (!value)
			return E_POINTER;

		if (KxDll)
			KexQuerySpoofedVersion = (PFN_KexQuerySpoofedVersion)GetProcAddress(KxDll, "KexQuerySpoofedVersion");

		if (!KexQuerySpoofedVersion ||
			!KexQuerySpoofedVersion(&Version.dwMajorVersion, &Version.dwMinorVersion, &Version.dwBuildNumber, NULL)) {

			RtlGetVersion = (PFN_RtlGetVersion)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
			if (!RtlGetVersion || RtlGetVersion(&Version) != 0)
				return E_FAIL;
		}

		Parts[0] = (USHORT)Version.dwMajorVersion;
		Parts[1] = (USHORT)Version.dwMinorVersion;
		Parts[2] = (USHORT)Version.dwBuildNumber;
		Parts[3] = 0;   // revision (UBR) does not exist before Windows 10

		FormatDeviceFamilyVersion(Parts, Buffer, ARRAYSIZE(Buffer));
		return CreateHString(Buffer, value);
	}
};

static CAnalyticsVersionInfo g_AnalyticsVersionInfo;

class CAnalyticsInfoStatics : public IAnalyticsInfoStatics
{
public:
	STDMETHODIMP QueryInterface(_In_ REFIID riid, _Out_ void** ppv) override {
		if (!ppv)
			return E_POINTER;

		*ppv = nullptr;

		if (IsEqualGUID(riid, IID_IUnknown) ||
			IsEqualGUID(riid, IID_IAgileObject) ||
			IsEqualGUID(riid, IID_IInspectable) ||
			IsEqualGUID(riid, __uuidof(IAnalyticsInfoStatics)))
		{
			*ppv = static_cast<IAnalyticsInfoStatics*>(this);
		}
		else
		{
			return E_NOINTERFACE;
		}
		AddRef();
		return S_OK;
	}

	STDMETHODIMP_(ULONG) AddRef() override { return 1; }
	STDMETHODIMP_(ULONG) Release() override { return 1; }

	STDMETHODIMP GetIids(_Out_ ULONG* iidCount, _Out_ IID** iids) override {
		static const IID Iids[] = { __uuidof(IAnalyticsInfoStatics) };
		return CopyIids(Iids, iidCount, iids);
	}

	STDMETHODIMP GetRuntimeClassName(_Out_ HSTRING* className) override {
		if (!className)
			return E_POINTER;

		return CreateHString(L"Windows.System.Profile.AnalyticsInfo", className);
	}

	STDMETHODIMP GetTrustLevel(_Out_ TrustLevel* trustLevel) override {
		return GetBaseTrust(trustLevel);
	}

	STDMETHODIMP get_VersionInfo(IAnalyticsVersionInfo** value) override {
		if (!value)
			return E_POINTER;

		*value = &g_AnalyticsVersionInfo;
		return S_OK;
	}

	STDMETHODIMP get_DeviceForm(HSTRING* value) override {
		if (!value)
			return E_POINTER;

		return CreateHString(L"Unknown", value);
	}
};

static CAnalyticsInfoStatics g_AnalyticsInfoStatics;

IAnalyticsInfoStatics* GetAnalyticsInfoStatics()
{
	return &g_AnalyticsInfoStatics;
}
