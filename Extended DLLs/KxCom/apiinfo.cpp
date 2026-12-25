#include "Header.h"

// ==========================================
// 1. Вспомогательная функция для проверки контрактов
// ==========================================
static const struct
{
    const WCHAR* name;
    unsigned int max_major;
}
present_contracts[] =
{
    { L"Windows.Foundation.UniversalApiContract", 10, },
};

static BOOLEAN is_api_contract_present(const HSTRING hname, unsigned int version)
{
    const WCHAR* name = WindowsGetStringRawBuffer(hname, NULL);

    for (unsigned int i = 0; i < ARRAYSIZE(present_contracts); ++i) {
        if (CompareStringOrdinal(name, -1, present_contracts[i].name, -1, TRUE) == CSTR_EQUAL) {
            return (version <= present_contracts[i].max_major) ? TRUE : FALSE;
        }
    }
    return FALSE;
}

// ==========================================
// 2. Главный класс: CApiInformationStatics
// ==========================================
class CApiInformationStatics : public IApiInformationStatics
{
public:
    STDMETHODIMP QueryInterface(_In_ REFIID riid, _Out_ void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (IsEqualGUID(riid, IID_IUnknown) ||
            IsEqualGUID(riid, IID_IAgileObject) ||
            IsEqualGUID(riid, IID_IInspectable) ||
            IsEqualGUID(riid, __uuidof(IApiInformationStatics)))
        {
            *ppv = static_cast<IApiInformationStatics*>(this);
        }
        else {
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }

    STDMETHODIMP_(ULONG) AddRef() override { return 1; }
    STDMETHODIMP_(ULONG) Release() override { return 1; }

    STDMETHODIMP GetIids(_Out_ ULONG* iidCount, _Out_ IID** iids) override {
        static const IID Iids[] = { __uuidof(IApiInformationStatics) };
        return CopyIids(Iids, iidCount, iids);
    }

    STDMETHODIMP GetRuntimeClassName(_Out_ HSTRING* className) override {
        if (!className) return E_POINTER;
        return CreateHString(L"Windows.Foundation.Metadata.ApiInformation", className);
    }

    STDMETHODIMP GetTrustLevel(_Out_ TrustLevel* trustLevel) override {
        return GetBaseTrust(trustLevel);
    }

    // ==========================================
    // Проверка типов (IsTypePresent)
    // ==========================================
    STDMETHODIMP IsTypePresent(HSTRING typeName, boolean* value) override {
        if (!value) return E_POINTER;

        // Возвращаем TRUE только для того, что мы РЕАЛЬНО поддерживаем
        *value = IsRuntimeClassImplemented(WindowsGetStringRawBuffer(typeName, nullptr)) ? TRUE : FALSE;
        return S_OK;
    }

    // ==========================================
    // Остальные методы "привратника"
    // ИСПРАВЛЕНО: Везде возвращаем S_OK и FALSE. 
    // Это заставляет приложения безопасно откатываться на Win32 API.
    // ==========================================
    STDMETHODIMP IsMethodPresent(HSTRING type_name, HSTRING method_name, BOOLEAN* value) override {
        if (!value) return E_POINTER;
        *value = FALSE;
        return S_OK;
    }

    STDMETHODIMP IsMethodPresentWithArity(HSTRING type_name, HSTRING method_name, UINT32 input_parameter_count, BOOLEAN* value) override {
        if (!value) return E_POINTER;
        *value = FALSE;
        return S_OK;
    }

    STDMETHODIMP IsEventPresent(HSTRING type_name, HSTRING event_name, BOOLEAN* value) override {
        if (!value) return E_POINTER;
        *value = FALSE;
        return S_OK;
    }

    STDMETHODIMP IsPropertyPresent(HSTRING type_name, HSTRING property_name, BOOLEAN* value) override {
        if (!value) return E_POINTER;
        *value = FALSE;
        return S_OK;
    }

    STDMETHODIMP IsReadOnlyPropertyPresent(HSTRING type_name, HSTRING property_name, BOOLEAN* value) override {
        if (!value) return E_POINTER;
        *value = FALSE;
        return S_OK;
    }

    STDMETHODIMP IsWriteablePropertyPresent(HSTRING type_name, HSTRING property_name, BOOLEAN* value) override {
        if (!value) return E_POINTER;
        *value = FALSE;
        return S_OK;
    }

    STDMETHODIMP IsEnumNamedValuePresent(HSTRING enum_type_name, HSTRING value_name, BOOLEAN* value) override {
        if (!value) return E_POINTER;
        *value = FALSE;
        return S_OK;
    }

    STDMETHODIMP IsApiContractPresentByMajor(HSTRING contract_name, UINT16 major_version, BOOLEAN* value) override {
        if (!value) return E_POINTER;
        *value = is_api_contract_present(contract_name, major_version);
        return S_OK;
    }

    STDMETHODIMP IsApiContractPresentByMajorAndMinor(HSTRING contract_name, UINT16 major_version, UINT16 minor_version, BOOLEAN* value) override {
        if (!value) return E_POINTER;
        // Для простоты игнорируем minor_version и используем ту же логику
        *value = is_api_contract_present(contract_name, major_version);
        return S_OK;
    }
};

// Глобальный синглтон
static CApiInformationStatics g_ApiInformationStatics;

IApiInformationStatics* GetApiInformationStatics()
{
    return &g_ApiInformationStatics;
}
