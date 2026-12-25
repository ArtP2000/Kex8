#include "Header.h"

using namespace ABI::Windows::UI::ViewManagement;

//
// These properties never fail in Windows. Older systems do not know some of the
// SPI_* values (Windows 7 has no SPI_GETCARETBROWSING), so fall back to the
// Windows default instead of returning an error C++/WinRT would throw.
//

static HRESULT InternalGetSystemMetricHeightAndWidth(
    IN	INT		WidthIndex,
    IN	INT		HeightIndex,
    OUT	Size*	pSize)
{
    if (!pSize)
        return E_POINTER;

    pSize->Width = (FLOAT)GetSystemMetrics(WidthIndex);
    pSize->Height = (FLOAT)GetSystemMetrics(HeightIndex);
    return S_OK;
}

static HRESULT InternalGetSystemParameterBool(
    IN	UINT		Action,
    IN	BOOL		Default,
    OUT	boolean*	Value)
{
    BOOL Enabled = Default;

    if (!Value)
        return E_POINTER;

    if (!SystemParametersInfoW(Action, 0, &Enabled, 0)) {
        Enabled = Default;
    }

    *Value = !!Enabled;
    return S_OK;
}

static HRESULT InternalGetSystemParameterUInt(
    IN	UINT	Action,
    IN	UINT32	Default,
    OUT	UINT32*	Value)
{
    if (!Value)
        return E_POINTER;

    if (!SystemParametersInfoW(Action, 0, Value, 0)) {
        *Value = Default;
    }

    return S_OK;
}

static HRESULT InternalSetToken(EventRegistrationToken* Token)
{
    if (!Token)
        return E_POINTER;

    Token->value = FAKE_EVENT_TOKEN;
    return S_OK;
}

static void ColorFromColorRef(COLORREF ColorRef, Color* Value)
{
    Value->A = 0xFF; // Opaque
    Value->R = GetRValue(ColorRef);
    Value->G = GetGValue(ColorRef);
    Value->B = GetBValue(ColorRef);
}

// Accent colour: the DWM window colour chosen in Personalization (Vista+).
// Without composition (e.g. Windows 7 Basic theme) fall back to the selection colour.
static COLORREF GetAccentColor()
{
    DWORD Colorization;
    BOOL OpaqueBlend;

    if (SUCCEEDED(DwmGetColorizationColor(&Colorization, &OpaqueBlend))) {
        // 0xAARRGGBB; the accent itself is always opaque
        return RGB((Colorization >> 16) & 0xFF, (Colorization >> 8) & 0xFF, Colorization & 0xFF);
    }

    return GetSysColor(COLOR_HIGHLIGHT);
}

// Mixes Percent % of Target into Color (lighter shades towards white, darker towards black)
static COLORREF BlendColor(COLORREF Color, COLORREF Target, UINT Percent)
{
    return RGB(
        (GetRValue(Color) * (100 - Percent) + GetRValue(Target) * Percent) / 100,
        (GetGValue(Color) * (100 - Percent) + GetGValue(Target) * Percent) / 100,
        (GetBValue(Color) * (100 - Percent) + GetBValue(Target) * Percent) / 100);
}

class CUISettings : public IUISettings,
    public IUISettings2,
    public IUISettings3,
    public IUISettings4,
    public IUISettings5,
    public IUISettings6,
    public IWeakReferenceSource
{
public:
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override
    {
        if (!ppv)
            return E_POINTER;
        *ppv = nullptr;

        if (IsEqualGUID(riid, IID_IUnknown) ||
            IsEqualGUID(riid, IID_IAgileObject) ||
            IsEqualGUID(riid, IID_IInspectable) ||
            IsEqualGUID(riid, __uuidof(IUISettings)))
        {
            *ppv = static_cast<IUISettings*>(this);
        }
        else if (IsEqualGUID(riid, __uuidof(IUISettings2)))
            *ppv = static_cast<IUISettings2*>(this);
        else if (IsEqualGUID(riid, __uuidof(IUISettings3)))
            *ppv = static_cast<IUISettings3*>(this);
        else if (IsEqualGUID(riid, __uuidof(IUISettings4)))
            *ppv = static_cast<IUISettings4*>(this);
        else if (IsEqualGUID(riid, __uuidof(IUISettings5)))
            *ppv = static_cast<IUISettings5*>(this);
        else if (IsEqualGUID(riid, __uuidof(IUISettings6)))
            *ppv = static_cast<IUISettings6*>(this);
        else if (IsEqualGUID(riid, __uuidof(IWeakReferenceSource)) && IsRealWindows81OrGreater())
            *ppv = static_cast<IWeakReferenceSource*>(this);
        else
            return E_NOINTERFACE;

        AddRef();
        return S_OK;
    }

    STDMETHODIMP_(ULONG) AddRef() override
    {
        return 1;
    }

    STDMETHODIMP_(ULONG) Release() override
    {
        return 1;
    }

    // IInspectable методы
    STDMETHODIMP GetIids(ULONG* iidCount, IID** iids) override {
        static const IID Iids[] = {
            __uuidof(IUISettings),
            __uuidof(IUISettings2),
            __uuidof(IUISettings3),
            __uuidof(IUISettings4),
            __uuidof(IUISettings5),
            __uuidof(IUISettings6)
        };

        return CopyIids(Iids, iidCount, iids);
    }
    STDMETHODIMP GetRuntimeClassName(HSTRING* className) override {
        if (!className)
            return E_POINTER;
        return CreateHString(L"Windows.UI.ViewManagement.UISettings", className);
    }
    STDMETHODIMP GetTrustLevel(TrustLevel* trustLevel) override {
        return GetBaseTrust(trustLevel);
    }

    // ==========================================
    // IUISettings
    // ==========================================
    STDMETHODIMP get_HandPreference(HandPreference* value) override {
        BOOL RightHanded = TRUE;

        if (!value)
            return E_POINTER;

        // Меню, выровненные по правому краю, раскрываются влево от руки: так настроено для правшей
        if (!SystemParametersInfoW(SPI_GETMENUDROPALIGNMENT, 0, &RightHanded, 0)) {
            RightHanded = TRUE;
        }

        *value = RightHanded ? HandPreference_RightHanded : HandPreference_LeftHanded;
        return S_OK;
    }
    STDMETHODIMP get_CursorSize(Size* value) override {
        return InternalGetSystemMetricHeightAndWidth(SM_CXCURSOR, SM_CYCURSOR, value);
    }
    STDMETHODIMP get_ScrollBarSize(Size* value) override {
        return InternalGetSystemMetricHeightAndWidth(SM_CXVSCROLL, SM_CYHSCROLL, value);
    }
    STDMETHODIMP get_ScrollBarArrowSize(Size* value) override {
        return InternalGetSystemMetricHeightAndWidth(SM_CXHSCROLL, SM_CYVSCROLL, value);
    }
    STDMETHODIMP get_ScrollBarThumbBoxSize(Size* value) override {
        return InternalGetSystemMetricHeightAndWidth(SM_CXHTHUMB, SM_CYVTHUMB, value);
    }
    STDMETHODIMP get_MessageDuration(UINT32* value) override {
        return InternalGetSystemParameterUInt(SPI_GETMESSAGEDURATION, 5, value);
    }
    STDMETHODIMP get_AnimationsEnabled(boolean* value) override {
        return InternalGetSystemParameterBool(SPI_GETCLIENTAREAANIMATION, TRUE, value);
    }
    STDMETHODIMP get_CaretBrowsingEnabled(boolean* value) override {
        return InternalGetSystemParameterBool(SPI_GETCARETBROWSING, FALSE, value);
    }
    STDMETHODIMP get_CaretBlinkRate(UINT32* value) override {
        if (!value)
            return E_POINTER;
        *value = GetCaretBlinkTime();
        return S_OK;
    }
    STDMETHODIMP get_CaretWidth(UINT32* value) override {
        return InternalGetSystemParameterUInt(SPI_GETCARETWIDTH, 1, value);
    }
    STDMETHODIMP get_DoubleClickTime(UINT32* value) override {
        if (!value)
            return E_POINTER;
        *value = GetDoubleClickTime();
        return S_OK;
    }
    STDMETHODIMP get_MouseHoverTime(UINT32* value) override {
        return InternalGetSystemParameterUInt(SPI_GETMOUSEHOVERTIME, 400, value);
    }

    STDMETHODIMP UIElementColor(UIElementType element, Color* value) override
    {
        INT ColorIndex;

        if (!value)
            return E_POINTER;

        switch (element) {
        case UIElementType_AccentColor:				ColorFromColorRef(GetAccentColor(), value);	return S_OK;
        case UIElementType_ActiveCaption:			ColorIndex = COLOR_ACTIVECAPTION;		break;
        case UIElementType_Background:				ColorIndex = COLOR_BACKGROUND;			break;
        case UIElementType_ButtonFace:				ColorIndex = COLOR_BTNFACE;				break;
        case UIElementType_ButtonText:				ColorIndex = COLOR_BTNTEXT;				break;
        case UIElementType_CaptionText:				ColorIndex = COLOR_CAPTIONTEXT;			break;
        case UIElementType_GrayText:				ColorIndex = COLOR_GRAYTEXT;			break;
        case UIElementType_Highlight:				ColorIndex = COLOR_HIGHLIGHT;			break;
        case UIElementType_HighlightText:			ColorIndex = COLOR_HIGHLIGHTTEXT;		break;
        case UIElementType_Hotlight:				ColorIndex = COLOR_HOTLIGHT;			break;
        case UIElementType_InactiveCaption:			ColorIndex = COLOR_INACTIVECAPTION;		break;
        case UIElementType_InactiveCaptionText:		ColorIndex = COLOR_INACTIVECAPTIONTEXT;	break;
        case UIElementType_Window:					ColorIndex = COLOR_WINDOW;				break;
        case UIElementType_WindowText:				ColorIndex = COLOR_WINDOWTEXT;			break;
        default:
            RtlZeroMemory(value, sizeof(*value));
            return S_OK;
        }

        ColorFromColorRef(GetSysColor(ColorIndex), value);
        return S_OK;
    }

    // ==========================================
    // IUISettings2
    // ==========================================
    STDMETHODIMP get_TextScaleFactor(DOUBLE* value) override {
        if (!value)
            return E_POINTER;
        *value = 1.0;
        return S_OK;
    }
    STDMETHODIMP add_TextScaleFactorChanged(__FITypedEventHandler_2_Windows__CUI__CViewManagement__CUISettings_IInspectable* h, EventRegistrationToken* c) override {
        return InternalSetToken(c);
    }
    STDMETHODIMP remove_TextScaleFactorChanged(EventRegistrationToken c) override {
        return (c.value == FAKE_EVENT_TOKEN) ? S_OK : E_INVALIDARG;
    }

    // ==========================================
    // IUISettings3
    // ==========================================
    STDMETHODIMP GetColorValue(UIColorType type, Color* value) override
    {
        COLORREF Result;

        if (!value)
            return E_POINTER;

        // Оттенки акцента строятся из цвета окон DWM: светлые смешиваются с белым, тёмные с чёрным
        switch (type) {
        case UIColorType_Background:	Result = GetSysColor(COLOR_WINDOW);							break;
        case UIColorType_Foreground:	Result = GetSysColor(COLOR_WINDOWTEXT);						break;
        case UIColorType_AccentDark3:	Result = BlendColor(GetAccentColor(), RGB(0, 0, 0), 60);		break;
        case UIColorType_AccentDark2:	Result = BlendColor(GetAccentColor(), RGB(0, 0, 0), 40);		break;
        case UIColorType_AccentDark1:	Result = BlendColor(GetAccentColor(), RGB(0, 0, 0), 20);		break;
        case UIColorType_Accent:		Result = GetAccentColor();									break;
        case UIColorType_AccentLight1:	Result = BlendColor(GetAccentColor(), RGB(255, 255, 255), 20);	break;
        case UIColorType_AccentLight2:	Result = BlendColor(GetAccentColor(), RGB(255, 255, 255), 40);	break;
        case UIColorType_AccentLight3:	Result = BlendColor(GetAccentColor(), RGB(255, 255, 255), 60);	break;
        default:
            return E_INVALIDARG;
        }

        ColorFromColorRef(Result, value);
        return S_OK;
    }

    STDMETHODIMP add_ColorValuesChanged(__FITypedEventHandler_2_Windows__CUI__CViewManagement__CUISettings_IInspectable* h, EventRegistrationToken* c) override {
        return InternalSetToken(c);
    }
    STDMETHODIMP remove_ColorValuesChanged(EventRegistrationToken c) override {
        return (c.value == FAKE_EVENT_TOKEN) ? S_OK : E_INVALIDARG;
    }

    // ==========================================
    // IUISettings4
    // ==========================================
    // Прозрачность и прочие эффекты есть, только когда работает композиция DWM и выключена высокая контрастность
    STDMETHODIMP get_AdvancedEffectsEnabled(boolean* value) override {
        HIGHCONTRASTW HighContrast = { sizeof(HighContrast) };
        BOOL Composition = FALSE;

        if (!value)
            return E_POINTER;

        if (FAILED(DwmIsCompositionEnabled(&Composition)))
            Composition = FALSE;
        if (!SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(HighContrast), &HighContrast, 0))
            HighContrast.dwFlags = 0;

        *value = (Composition && !(HighContrast.dwFlags & HCF_HIGHCONTRASTON)) ? TRUE : FALSE;
        return S_OK;
    }
    STDMETHODIMP add_AdvancedEffectsEnabledChanged(__FITypedEventHandler_2_Windows__CUI__CViewManagement__CUISettings_IInspectable* h, EventRegistrationToken* c) override {
        return InternalSetToken(c);
    }
    STDMETHODIMP remove_AdvancedEffectsEnabledChanged(EventRegistrationToken c) override {
        return (c.value == FAKE_EVENT_TOKEN) ? S_OK : E_INVALIDARG;
    }

    // ==========================================
    // IUISettings5
    // ==========================================
    STDMETHODIMP get_AutoHideScrollBars(boolean* value) override {
        if (!value)
            return E_POINTER;
        *value = FALSE;
        return S_OK;
    }
    STDMETHODIMP add_AutoHideScrollBarsChanged(__FITypedEventHandler_2_Windows__CUI__CViewManagement__CUISettings_Windows__CUI__CViewManagement__CUISettingsAutoHideScrollBarsChangedEventArgs* h, EventRegistrationToken* c) override {
        return InternalSetToken(c);
    }
    STDMETHODIMP remove_AutoHideScrollBarsChanged(EventRegistrationToken c) override {
        return (c.value == FAKE_EVENT_TOKEN) ? S_OK : E_INVALIDARG;
    }

    // ==========================================
    // IUISettings6
    // ==========================================
    STDMETHODIMP add_AnimationsEnabledChanged(__FITypedEventHandler_2_Windows__CUI__CViewManagement__CUISettings_Windows__CUI__CViewManagement__CUISettingsAnimationsEnabledChangedEventArgs* h, EventRegistrationToken* c) override {
        return InternalSetToken(c);
    }
    STDMETHODIMP remove_AnimationsEnabledChanged(EventRegistrationToken c) override {
        return (c.value == FAKE_EVENT_TOKEN) ? S_OK : E_INVALIDARG;
    }
    STDMETHODIMP add_MessageDurationChanged(__FITypedEventHandler_2_Windows__CUI__CViewManagement__CUISettings_Windows__CUI__CViewManagement__CUISettingsMessageDurationChangedEventArgs* h, EventRegistrationToken* c) override {
        return InternalSetToken(c);
    }
    STDMETHODIMP remove_MessageDurationChanged(EventRegistrationToken c) override {
        return (c.value == FAKE_EVENT_TOKEN) ? S_OK : E_INVALIDARG;
    }

    // ==========================================
    // IWeakReferenceSource (только Windows 8.1+, см. QueryInterface)
    // ==========================================
    STDMETHODIMP GetWeakReference(IWeakReference** weakReference) override;
};

// Глобальный синглтон
static CUISettings g_UISettings;
static CSingletonWeakReference g_UISettingsWeakReference(static_cast<IUISettings*>(&g_UISettings));

STDMETHODIMP CUISettings::GetWeakReference(IWeakReference** weakReference)
{
    if (!weakReference)
        return E_POINTER;

    *weakReference = &g_UISettingsWeakReference;
    return S_OK;
}

IUISettings* GetUISettings() {
    return static_cast<IUISettings*>(&g_UISettings);
}
