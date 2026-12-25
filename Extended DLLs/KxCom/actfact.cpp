#include "Header.h"

typedef IInspectable* (*PRUNTIME_OBJECT_GETTER)();

template <auto Getter>
static IInspectable* AsInspectable()
{
	return Getter();
}

//
// Фабрика активации одного класса. Каждая запись таблицы g_RuntimeClasses
// одновременно является описанием класса и его фабрикой.
//
class CRuntimeClassFactory : public IActivationFactory
{
public:
	PCWSTR Name;

private:
	// Объект со статическими интерфейсами класса (ILauncherStatics, IUriRuntimeClassFactory, ...)
	PRUNTIME_OBJECT_GETTER GetStatics;
	// Объект, который возвращает ActivateInstance
	PRUNTIME_OBJECT_GETTER GetInstance;
	// Что вернуть из ActivateInstance, если у класса нет конструктора по умолчанию
	HRESULT NoInstanceError;

public:
	// Класс доступен только на настоящей Windows 8.1 и новее
	BOOL RequiresWindows81;

	// constexpr: the table must be initialized at compile time, there is no CRT to run constructors
	constexpr CRuntimeClassFactory(PCWSTR name, PRUNTIME_OBJECT_GETTER statics, PRUNTIME_OBJECT_GETTER instance,
		HRESULT noInstanceError = E_NOTIMPL, BOOL requiresWindows81 = FALSE)
		: Name(name), GetStatics(statics), GetInstance(instance), NoInstanceError(noInstanceError), RequiresWindows81(requiresWindows81) {}

	STDMETHODIMP QueryInterface(_In_ REFIID riid, _Out_ void** ppv) override {
		if (!ppv)
			return E_POINTER;

		*ppv = nullptr;

		if (IsEqualGUID(riid, IID_IUnknown) ||
			IsEqualGUID(riid, IID_IAgileObject) ||
			IsEqualGUID(riid, IID_IInspectable) ||
			IsEqualGUID(riid, IID_IActivationFactory))
		{
			*ppv = static_cast<IActivationFactory*>(this);
			AddRef();
			return S_OK;
		}

		if (GetStatics)
			return GetStatics()->QueryInterface(riid, ppv);

		// Раньше библиотека отдавала объект по одному лишь IID, без фабрики.
		// Для классов без статических интерфейсов сохраняем это поведение.
		if (GetInstance)
			return GetInstance()->QueryInterface(riid, ppv);

		return E_NOINTERFACE;
	}

	STDMETHODIMP_(ULONG) AddRef() override {
		return 1;
	}

	STDMETHODIMP_(ULONG) Release() override {
		return 1;
	}

	STDMETHODIMP GetIids(_Out_ ULONG* iidCount, _Out_ IID** iids) override {
		static const IID Iids[] = { __uuidof(IActivationFactory) };
		return CopyIids(Iids, iidCount, iids);
	}

	STDMETHODIMP GetRuntimeClassName(_Out_ HSTRING* className) override {
		if (!className)
			return E_POINTER;

		return CreateHString(Name, className);
	}

	STDMETHODIMP GetTrustLevel(_Out_ TrustLevel* trustLevel) override {
		return GetBaseTrust(trustLevel);
	}

	STDMETHODIMP ActivateInstance(_Out_ IInspectable** instance) override {
		if (!instance)
			return E_POINTER;

		*instance = nullptr;

		if (!GetInstance)
			return NoInstanceError;

		return GetInstance()->QueryInterface(IID_IInspectable, (void**)instance);
	}
};

static CRuntimeClassFactory g_RuntimeClasses[] = {
	// Классы, отсутствующие в Windows 8.1, либо с интерфейсами Windows 10
	// (IUISettings2+ у UISettings, IInputPane2 у InputPane). Классы, которые
	// Windows 8.1 уже умеет активировать, здесь не дублируются.
	{ L"Windows.UI.ViewManagement.UISettings", nullptr, AsInspectable<GetUISettings> },
	{ L"Windows.UI.ViewManagement.UIViewSettings", AsInspectable<GetUiViewSettingsInterop>, AsInspectable<GetUiViewSettings> },
	{ L"Windows.UI.ViewManagement.InputPane", AsInspectable<GetInputPaneInterop>, AsInspectable<GetInputPane> },
	{ L"Windows.Foundation.Metadata.ApiInformation", AsInspectable<GetApiInformationStatics>, nullptr },
	{ L"Windows.System.Profile.AnalyticsInfo", AsInspectable<GetAnalyticsInfoStatics>, nullptr, E_NOTIMPL, TRUE },
	{ L"Windows.UI.Shell.TaskbarManager", AsInspectable<GetTaskbarManagerStatics>, nullptr, E_NOTIMPL, TRUE },
	{ L"Windows.System.DispatcherQueue", GetDispatcherQueueStatics, nullptr },
	{ L"Windows.System.DispatcherQueueController", GetDispatcherQueueControllerStatics, nullptr },
};

static CRuntimeClassFactory* FindRuntimeClass(PCWSTR ClassName)
{
	if (!ClassName)
		return nullptr;

	for (CRuntimeClassFactory& Class : g_RuntimeClasses) {
		if (CompareStringOrdinal(Class.Name, -1, ClassName, -1, FALSE) == CSTR_EQUAL)
			return (Class.RequiresWindows81 && !IsRealWindows81OrGreater()) ? nullptr : &Class;
	}

	return nullptr;
}

BOOL IsRuntimeClassImplemented(PCWSTR ClassName)
{
	return FindRuntimeClass(ClassName) != nullptr;
}

HRESULT GetRuntimeClassFactory(HSTRING ClassId, REFIID riid, void** Factory)
{
	CRuntimeClassFactory* Class;

	if (!Factory)
		return E_POINTER;

	*Factory = nullptr;

	if (!ClassId)
		return E_INVALIDARG;

	Class = FindRuntimeClass(WindowsGetStringRawBuffer(ClassId, nullptr));
	if (!Class) {
		// Qt6 и другие фреймворки поймут это как "WinRT API не поддерживается"
		// и переключатся на классический Win32 API.
		return REGDB_E_CLASSNOTREG;
	}

	return Class->QueryInterface(riid, Factory);
}
