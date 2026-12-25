#include "kxuserp.h"

STATIC VOID ScaleLogFont(
	IN OUT	PLOGFONTW	LogFont,
	IN		UINT		Dpi,
	IN		UINT		SystemDpi)
{
	LogFont->lfWidth = MulDiv(LogFont->lfWidth, Dpi, SystemDpi);
	LogFont->lfHeight = MulDiv(LogFont->lfHeight, Dpi, SystemDpi);
}

INT WINAPI GetSystemMetricsForDpi(
	IN	INT		Index,
	IN	UINT	Dpi)
{
	INT Value;

	Value = GetSystemMetrics(Index);

	switch (Index) {
	case SM_CXVSCROLL:
	case SM_CYHSCROLL:
	case SM_CYCAPTION:
	case SM_CYVTHUMB:
	case SM_CXHTHUMB:
	case SM_CXICON:
	case SM_CYICON:
	case SM_CXCURSOR:
	case SM_CYCURSOR:
	case SM_CYMENU:
	case SM_CYVSCROLL:
	case SM_CXHSCROLL:
	case SM_CXSIZE:
	case SM_CYSIZE:
	case SM_CXFRAME:
	case SM_CYFRAME:
	case SM_CXICONSPACING:
	case SM_CYICONSPACING:
	case SM_CXSMICON:
	case SM_CYSMICON:
	case SM_CYSMCAPTION:
	case SM_CXSMSIZE:
	case SM_CYSMSIZE:
	case SM_CXMENUSIZE:
	case SM_CYMENUSIZE:
	case SM_CXMENUCHECK:
	case SM_CYMENUCHECK:
	case SM_CXPADDEDBORDER:
		// These are pixel values that have to be scaled according to DPI.
		// The exact SM_* values that are scaled by this function are obtained
		// by decompiling Win10 user32.dll.
		Value = MulDiv(Value, Dpi, GetDpiForSystem());
		break;
	}

	return Value;
}

BOOL WINAPI SystemParametersInfoForDpi(
	IN		UINT	Action,
	IN		UINT	Parameter,
	IN OUT	PVOID	Data,
	IN		UINT	WinIni,
	IN		UINT	Dpi)
{
	UINT SystemDpi;

	switch (Action) {
	case SPI_GETICONTITLELOGFONT:
	case SPI_GETICONMETRICS:
	case SPI_GETNONCLIENTMETRICS:
		break;
	default:
		SetLastError(ERROR_INVALID_PARAMETER);
		return FALSE;
	}

	if (!SystemParametersInfoW(Action, Parameter, Data, 0)) {
		return FALSE;
	}

	SystemDpi = GetDpiForSystem();

	switch (Action) {
	case SPI_GETICONTITLELOGFONT:
		ScaleLogFont((PLOGFONTW) Data, Dpi, SystemDpi);
		break;
	case SPI_GETICONMETRICS:
	{
		PICONMETRICSW IconMetrics = (PICONMETRICSW) Data;

		IconMetrics->iHorzSpacing = MulDiv(IconMetrics->iHorzSpacing, Dpi, SystemDpi);
		IconMetrics->iVertSpacing = MulDiv(IconMetrics->iVertSpacing, Dpi, SystemDpi);
		ScaleLogFont(&IconMetrics->lfFont, Dpi, SystemDpi);
		break;
	}
	case SPI_GETNONCLIENTMETRICS:
	{
		PNONCLIENTMETRICSW Metrics = (PNONCLIENTMETRICSW) Data;

		Metrics->iBorderWidth = MulDiv(Metrics->iBorderWidth, Dpi, SystemDpi);
		Metrics->iScrollWidth = MulDiv(Metrics->iScrollWidth, Dpi, SystemDpi);
		Metrics->iScrollHeight = MulDiv(Metrics->iScrollHeight, Dpi, SystemDpi);
		Metrics->iCaptionWidth = MulDiv(Metrics->iCaptionWidth, Dpi, SystemDpi);
		Metrics->iCaptionHeight = MulDiv(Metrics->iCaptionHeight, Dpi, SystemDpi);
		Metrics->iSmCaptionWidth = MulDiv(Metrics->iSmCaptionWidth, Dpi, SystemDpi);
		Metrics->iSmCaptionHeight = MulDiv(Metrics->iSmCaptionHeight, Dpi, SystemDpi);
		Metrics->iMenuWidth = MulDiv(Metrics->iMenuWidth, Dpi, SystemDpi);
		Metrics->iMenuHeight = MulDiv(Metrics->iMenuHeight, Dpi, SystemDpi);

		ScaleLogFont(&Metrics->lfCaptionFont, Dpi, SystemDpi);
		ScaleLogFont(&Metrics->lfSmCaptionFont, Dpi, SystemDpi);
		ScaleLogFont(&Metrics->lfMenuFont, Dpi, SystemDpi);
		ScaleLogFont(&Metrics->lfStatusFont, Dpi, SystemDpi);
		ScaleLogFont(&Metrics->lfMessageFont, Dpi, SystemDpi);

		// Pre-Vista callers pass a structure without iPaddedBorderWidth.
		if (Metrics->cbSize >= RTL_SIZEOF_THROUGH_FIELD(NONCLIENTMETRICSW, iPaddedBorderWidth)) {
			Metrics->iPaddedBorderWidth = MulDiv(Metrics->iPaddedBorderWidth, Dpi, SystemDpi);
		}

		break;
	}
	}

	return TRUE;
}
