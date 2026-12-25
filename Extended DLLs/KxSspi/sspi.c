///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     sspi.c
//
// Abstract:
//
//     TLS 1.3 for programs which use Schannel. Schannel of Windows 8.1 stops at
//     TLS 1.2; schannex.dll (Extended DLLs\Schannex) is a replacement built on
//     Mbed TLS.
//
//     KxSspi sits in front of SSPI and sends each new credential to one of the
//     two implementations. All the other calls follow the handle:
//
//       schannex   client TLS 1.2 and 1.3
//       the system everything else: NTLM, Kerberos and the other packages, TLS
//                  servers, client certificates, and credentials which only
//                  allow older protocols (schannex needs at least TLS 1.2)
//
//     Handles of schannex carry a tag in dwUpper, which is otherwise a pointer
//     to a package in sspicli, so it is always even. schannex itself only uses
//     dwLower. A function schannex does not have fails on such a handle, since
//     giving the handle to sspicli would crash it.
//
//     VxKex NEXT registers its own provider in sspicli instead. That requires
//     faking the SecurityProviders registry value and patching the function
//     tables inside sspicli, which refuses EncryptMessage to unsigned packages.
//
//     schannex.dll is loaded by the first TLS credential, so programs which
//     never use TLS do not pay for it. If it cannot be loaded, the system
//     Schannel is used. IFEO KEX_DisableTls13=1 does the
//     same for one program.
//
///////////////////////////////////////////////////////////////////////////////

#include <windows.h>
#include <wincrypt.h>
#define SECURITY_WIN32
#include <sspi.h>
#include <schannel.h>
#include <KexApi.h>

#define STATIC static

//
// What sspicli.dll has and secur32.dll, from which forwards.c is made, does not.
// sspicli goes to this DLL for LoadLibrary as well.
//
#pragma comment(linker, "/export:LogonUserExExW=sspicli.LogonUserExExW")
#pragma comment(linker, "/export:SecCacheSspiPackages=sspicli.SecCacheSspiPackages")
#pragma comment(linker, "/export:SecDeleteUserModeContext=sspicli.SecDeleteUserModeContext")
#pragma comment(linker, "/export:SecInitUserModeContext=sspicli.SecInitUserModeContext")
#pragma comment(linker, "/export:SeciIsProtectedUser=sspicli.SeciIsProtectedUser")
#pragma comment(linker, "/export:SspiDecryptAuthIdentityEx=sspicli.SspiDecryptAuthIdentityEx")
#pragma comment(linker, "/export:SspiEncryptAuthIdentityEx=sspicli.SspiEncryptAuthIdentityEx")
#pragma comment(linker, "/export:SspiGetComputerNameForSPN=sspicli.SspiGetComputerNameForSPN")
#pragma comment(linker, "/export:SspiUnmarshalAuthIdentityInternal=sspicli.SspiUnmarshalAuthIdentityInternal")

#define KEX_SCHANNEX_TAG			((ULONG_PTR) 0x4B583851)
#define KEX_SP_PROT_TLS1_2_CLIENT	0x00000800
#define KEX_SP_PROT_TLS1_3_CLIENT	0x00002000
#define KEX_SP_PROT_OLD_CLIENT		(0x00000008 | 0x00000020 | 0x00000080 | 0x00000200)	// SSL 2 and 3, TLS 1.0 and 1.1
#define KEX_SCH_CREDENTIALS_VERSION	5

//
// The handles of a credential which allowed TLS 1.2 at most, to which Kex8 added
// TLS 1.3 (AllowTls13), and of its contexts. The program was not written for
// TLS 1.3 and is told TLS 1.2 when it asks which protocol the connection has
// (ReportAsTls12): aria2 stops on a version it does not know.
//
#define KEX_SCHANNEX_TAG_TLS12		((ULONG_PTR) 0x4B583853)

#define KEX_IS_SCHANNEX(Handle)		((Handle) != NULL && \
									 ((Handle)->dwUpper == KEX_SCHANNEX_TAG || (Handle)->dwUpper == KEX_SCHANNEX_TAG_TLS12))

#define KEX_SECPKG_ATTR_CIPHER_INFO	0x64
#define KEX_SP_PROT_TLS1_3			(KEX_SP_PROT_TLS1_3_CLIENT | 0x00001000)

EXTERN_C IMAGE_DOS_HEADER __ImageBase;

STATIC INIT_ONCE SchannexOnce = INIT_ONCE_STATIC_INIT;
STATIC PSecurityFunctionTableW SchannexW = NULL;
STATIC PSecurityFunctionTableA SchannexA = NULL;

STATIC BOOL CALLBACK LoadSchannex(
	IN OUT	PINIT_ONCE	InitOnce,
	IN OUT	PVOID		Parameter,
	OUT		PVOID		*Context)
{
	WCHAR Path[MAX_PATH + 32];
	PWSTR Separator;
	PWSTR Current;
	HMODULE Module;
	PSecurityFunctionTableW (SEC_ENTRY *InitW) (VOID);
	PSecurityFunctionTableA (SEC_ENTRY *InitA) (VOID);

	UNREFERENCED_PARAMETER(InitOnce);
	UNREFERENCED_PARAMETER(Parameter);
	UNREFERENCED_PARAMETER(Context);

	if (KexIsTls13Disabled()) {
		return TRUE;
	}

	if (!GetModuleFileNameW((HMODULE) &__ImageBase, Path, MAX_PATH)) {
		return TRUE;
	}

	Separator = Path;

	for (Current = Path; *Current != '\0'; ++Current) {
		if (*Current == '\\') {
			Separator = Current + 1;
		}
	}

	lstrcpyW(Separator, L"schannex.dll");

	Module = LoadLibraryExW(Path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);

	if (Module == NULL) {
		KexLogEvent(L"KxSspi", L"Could not load %ws (%lu). TLS 1.3 is not available.", Path, GetLastError());
		return TRUE;
	}

	*(FARPROC *) &InitW = GetProcAddress(Module, "InitSecurityInterfaceW");
	*(FARPROC *) &InitA = GetProcAddress(Module, "InitSecurityInterfaceA");

	if (InitW == NULL || InitA == NULL) {
		KexLogEvent(L"KxSspi", L"schannex.dll does not have the expected exports.");
		return TRUE;
	}

	SchannexA = InitA();
	SchannexW = InitW();

	return TRUE;
}

STATIC BOOLEAN SchannexIsAvailable(
	VOID)
{
	InitOnceExecuteOnce(&SchannexOnce, LoadSchannex, NULL, NULL);
	return (SchannexW != NULL && SchannexA != NULL);
}

STATIC BOOLEAN NameIsSchannelW(
	IN	PCWSTR	Package)
{
	return (Package != NULL &&
			(lstrcmpiW(Package, UNISP_NAME_W) == 0 || lstrcmpiW(Package, SCHANNEL_NAME_W) == 0));
}

STATIC BOOLEAN NameIsSchannelA(
	IN	PCSTR	Package)
{
	return (Package != NULL &&
			(lstrcmpiA(Package, UNISP_NAME_A) == 0 || lstrcmpiA(Package, SCHANNEL_NAME_A) == 0));
}

//
// AuthData is SCHANNEL_CRED, or SCH_CREDENTIALS on Windows 10 and later.
//
STATIC BOOLEAN CredentialSuitsSchannex(
	IN	ULONG		CredentialUse,
	IN	PVOID		AuthData OPTIONAL)
{
	if ((CredentialUse & SECPKG_CRED_INBOUND) || !(CredentialUse & SECPKG_CRED_OUTBOUND)) {
		return FALSE;
	}

	if (AuthData != NULL) {
		ULONG Version;

		Version = *(PULONG) AuthData;

		if (Version == SCHANNEL_CRED_VERSION) {
			SCHANNEL_CRED *Credential = (SCHANNEL_CRED *) AuthData;

			if (Credential->cCreds != 0) {
				return FALSE;
			}

			// Anything else, such as DTLS, is for the system.
			if (Credential->grbitEnabledProtocols != 0 &&
				!(Credential->grbitEnabledProtocols &
				  (KEX_SP_PROT_TLS1_2_CLIENT | KEX_SP_PROT_TLS1_3_CLIENT | KEX_SP_PROT_OLD_CLIENT))) {

				return FALSE;
			}
		} else if (Version == KEX_SCH_CREDENTIALS_VERSION) {
			// DWORD dwVersion, DWORD dwCredFormat, DWORD cCreds
			if (((PULONG) AuthData)[2] != 0) {
				return FALSE;
			}
		} else {
			return FALSE;
		}
	}

	return SchannexIsAvailable();
}

//
// Programs on Windows 8.1 ask for TLS 1.2 at most, since that is all it had.
// schannex only offers TLS 1.3 if the credential allows it.
//
// .NET Framework asks for SSL 3 and TLS 1.0 unless a program says otherwise, and
// today's servers refuse those: such a credential gets TLS 1.2 and 1.3 instead.
//
STATIC PVOID AllowTls13(
	IN	PVOID			AuthData OPTIONAL,
	OUT	SCHANNEL_CRED	*Copy,
	OUT	PBOOLEAN		Added)
{
	*Added = FALSE;

	if (AuthData == NULL || *(PULONG) AuthData != SCHANNEL_CRED_VERSION) {
		return AuthData;
	}

	*Copy = *(SCHANNEL_CRED *) AuthData;

	if (Copy->grbitEnabledProtocols & KEX_SP_PROT_TLS1_3_CLIENT) {
		return Copy;
	}

	if (Copy->grbitEnabledProtocols & KEX_SP_PROT_TLS1_2_CLIENT) {
		Copy->grbitEnabledProtocols |= KEX_SP_PROT_TLS1_3_CLIENT;
		*Added = TRUE;
	} else if (Copy->grbitEnabledProtocols & KEX_SP_PROT_OLD_CLIENT) {
		Copy->grbitEnabledProtocols = KEX_SP_PROT_TLS1_2_CLIENT | KEX_SP_PROT_TLS1_3_CLIENT;
		*Added = TRUE;
	}

	return Copy;
}

//
// A connection of TLS 1.3 which the program did not ask for is TLS 1.2 to it,
// in the two places it can ask: the SP_PROT_ flag of the connection info, and
// the version on the wire in the cipher info.
//
STATIC VOID ReportAsTls12(
	IN		PCtxtHandle	Context,
	IN		ULONG		Attribute,
	IN OUT	PVOID		Buffer)
{
	if (Context->dwUpper != KEX_SCHANNEX_TAG_TLS12 || Buffer == NULL) {
		return;
	}

	if (Attribute == SECPKG_ATTR_CONNECTION_INFO) {
		SecPkgContext_ConnectionInfo *Info = (SecPkgContext_ConnectionInfo *) Buffer;

		if (Info->dwProtocol & KEX_SP_PROT_TLS1_3) {
			Info->dwProtocol = KEX_SP_PROT_TLS1_2_CLIENT;
		}
	} else if (Attribute == KEX_SECPKG_ATTR_CIPHER_INFO) {
		// SecPkgContext_CipherInfo: dwVersion, then dwProtocol.
		PULONG Protocol = (PULONG) Buffer + 1;

		if (*Protocol == 0x304) {
			*Protocol = 0x303;
		}
	}
}

//
// SECPKG_ATTR_ENDPOINT_BINDINGS, which WinHTTP requires, and schannex
// does not have: "tls-server-end-point" channel binding (RFC 5929), the hash of
// the certificate of the server. The RFC uses the hash of the signature of the
// certificate if that is stronger than SHA-256, which is not handled here; it
// only matters for Windows authentication with Extended Protection over TLS.
//
// The caller frees the result with FreeContextBuffer, which is LocalFree.
//
STATIC SECURITY_STATUS QueryEndpointBindings(
	IN	PCtxtHandle	Context,
	OUT	PVOID		Buffer)
{
	STATIC CONST CHAR Prefix[] = "tls-server-end-point:";
	CONST ULONG PrefixLength = sizeof(Prefix) - 1;
	SecPkgContext_Bindings *Result;
	SEC_CHANNEL_BINDINGS *Bindings;
	PCCERT_CONTEXT Certificate;
	SECURITY_STATUS Status;
	HMODULE Crypt32;
	BYTE Hash[32];
	DWORD HashSize;
	ULONG Size;
	PBYTE Data;
	BOOL (WINAPI *GetProperty) (PCCERT_CONTEXT, DWORD, PVOID, PDWORD);
	BOOL (WINAPI *FreeCertificate) (PCCERT_CONTEXT);

	// schannex imports crypt32, so it is loaded for as long as schannex is.
	Crypt32 = GetModuleHandleW(L"crypt32.dll");

	if (Crypt32 == NULL) {
		return SEC_E_INTERNAL_ERROR;
	}

	*(FARPROC *) &GetProperty = GetProcAddress(Crypt32, "CertGetCertificateContextProperty");
	*(FARPROC *) &FreeCertificate = GetProcAddress(Crypt32, "CertFreeCertificateContext");

	if (GetProperty == NULL || FreeCertificate == NULL) {
		return SEC_E_INTERNAL_ERROR;
	}

	Certificate = NULL;
	Status = SchannexW->QueryContextAttributesW(Context, SECPKG_ATTR_REMOTE_CERT_CONTEXT, (PVOID) &Certificate);

	if (Status != SEC_E_OK) {
		return Status;
	}

	HashSize = sizeof(Hash);

	if (!GetProperty(Certificate, CERT_SHA256_HASH_PROP_ID, Hash, &HashSize)) {
		FreeCertificate(Certificate);
		return SEC_E_INTERNAL_ERROR;
	}

	FreeCertificate(Certificate);

	Size = sizeof(SEC_CHANNEL_BINDINGS) + PrefixLength + HashSize;
	Bindings = (SEC_CHANNEL_BINDINGS *) LocalAlloc(LPTR, Size);

	if (Bindings == NULL) {
		return SEC_E_INSUFFICIENT_MEMORY;
	}

	Bindings->cbApplicationDataLength = PrefixLength + HashSize;
	Bindings->dwApplicationDataOffset = sizeof(SEC_CHANNEL_BINDINGS);

	Data = (PBYTE) (Bindings + 1);
	memcpy(Data, Prefix, PrefixLength);
	memcpy(Data + PrefixLength, Hash, HashSize);

	Result = (SecPkgContext_Bindings *) Buffer;
	Result->BindingsLength = Size;
	Result->Bindings = Bindings;

	return SEC_E_OK;
}

//
// What goes wrong inside schannex is otherwise invisible: programs usually
// only say that the secure channel failed.
//
STATIC SECURITY_STATUS Report(
	IN	PCWSTR			Function,
	IN	ULONG			Detail,
	IN	SECURITY_STATUS	Status)
{
	if (Status < 0 && Status != SEC_E_INCOMPLETE_MESSAGE && Status != SEC_E_BUFFER_TOO_SMALL) {
		KexLogEvent(L"KxSspi", L"%ws (%lu) failed in schannex: 0x%08lX", Function, Detail, (ULONG) Status);
	}

	return Status;
}

//
// A new context has the tag of its credential, a context continued its own.
//
STATIC VOID TagNewContext(
	IN		PCredHandle	Credential OPTIONAL,
	IN		PCtxtHandle	Context OPTIONAL,
	IN OUT	PCtxtHandle	NewContext OPTIONAL)
{
	ULONG_PTR Tag = KEX_IS_SCHANNEX(Context) ? Context->dwUpper :
					KEX_IS_SCHANNEX(Credential) ? Credential->dwUpper : KEX_SCHANNEX_TAG;

	// schannex sets dwUpper to 1 in a new context.
	if (NewContext != NULL && NewContext->dwUpper == 1) {
		NewContext->dwUpper = Tag;
	}
}

SECURITY_STATUS SEC_ENTRY Ext_AcquireCredentialsHandleW(
	IN	SEC_WCHAR		*Principal OPTIONAL,
	IN	SEC_WCHAR		*Package,
	IN	ULONG			CredentialUse,
	IN	PVOID			LogonId OPTIONAL,
	IN	PVOID			AuthData OPTIONAL,
	IN	SEC_GET_KEY_FN	GetKey OPTIONAL,
	IN	PVOID			GetKeyArgument OPTIONAL,
	OUT	PCredHandle		Credential,
	OUT	PTimeStamp		Expiry OPTIONAL)
{
	if (NameIsSchannelW(Package) && CredentialSuitsSchannex(CredentialUse, AuthData)) {
		SECURITY_STATUS Status;
		SCHANNEL_CRED Copy;
		BOOLEAN Added;

		Status = SchannexW->AcquireCredentialsHandleW(
			Principal, Package, CredentialUse, LogonId, AllowTls13(AuthData, &Copy, &Added), GetKey, GetKeyArgument, Credential, Expiry);

		if (Status == SEC_E_OK) {
			Credential->dwUpper = Added ? KEX_SCHANNEX_TAG_TLS12 : KEX_SCHANNEX_TAG;
			return Status;
		}

		KexLogEvent(L"KxSspi", L"schannex refused the credential (0x%08lX), using the system Schannel", (ULONG) Status);
	}

	return AcquireCredentialsHandleW(
		Principal, Package, CredentialUse, LogonId, AuthData, GetKey, GetKeyArgument, Credential, Expiry);
}
KEX_REPLACEMENT(Ext_AcquireCredentialsHandleW, 36)

SECURITY_STATUS SEC_ENTRY Ext_AcquireCredentialsHandleA(
	IN	SEC_CHAR		*Principal OPTIONAL,
	IN	SEC_CHAR		*Package,
	IN	ULONG			CredentialUse,
	IN	PVOID			LogonId OPTIONAL,
	IN	PVOID			AuthData OPTIONAL,
	IN	SEC_GET_KEY_FN	GetKey OPTIONAL,
	IN	PVOID			GetKeyArgument OPTIONAL,
	OUT	PCredHandle		Credential,
	OUT	PTimeStamp		Expiry OPTIONAL)
{
	if (NameIsSchannelA(Package) && CredentialSuitsSchannex(CredentialUse, AuthData)) {
		SECURITY_STATUS Status;
		SCHANNEL_CRED Copy;
		BOOLEAN Added;

		Status = SchannexA->AcquireCredentialsHandleA(
			Principal, Package, CredentialUse, LogonId, AllowTls13(AuthData, &Copy, &Added), GetKey, GetKeyArgument, Credential, Expiry);

		if (Status == SEC_E_OK) {
			Credential->dwUpper = Added ? KEX_SCHANNEX_TAG_TLS12 : KEX_SCHANNEX_TAG;
			return Status;
		}

		KexLogEvent(L"KxSspi", L"schannex refused the credential (0x%08lX), using the system Schannel", (ULONG) Status);
	}

	return AcquireCredentialsHandleA(
		Principal, Package, CredentialUse, LogonId, AuthData, GetKey, GetKeyArgument, Credential, Expiry);
}
KEX_REPLACEMENT(Ext_AcquireCredentialsHandleA, 36)

SECURITY_STATUS SEC_ENTRY Ext_InitializeSecurityContextW(
	IN		PCredHandle		Credential OPTIONAL,
	IN		PCtxtHandle		Context OPTIONAL,
	IN		SEC_WCHAR		*TargetName OPTIONAL,
	IN		ULONG			ContextRequest,
	IN		ULONG			Reserved1,
	IN		ULONG			TargetDataRep,
	IN		PSecBufferDesc	Input OPTIONAL,
	IN		ULONG			Reserved2,
	IN OUT	PCtxtHandle		NewContext OPTIONAL,
	IN OUT	PSecBufferDesc	Output OPTIONAL,
	OUT		PULONG			ContextAttributes,
	OUT		PTimeStamp		Expiry OPTIONAL)
{
	if (KEX_IS_SCHANNEX(Credential) || KEX_IS_SCHANNEX(Context)) {
		SECURITY_STATUS Status;

		Status = SchannexW->InitializeSecurityContextW(
			Credential, Context, TargetName, ContextRequest, Reserved1, TargetDataRep,
			Input, Reserved2, NewContext, Output, ContextAttributes, Expiry);

		TagNewContext(Credential, Context, NewContext);
		return Report(L"InitializeSecurityContext", ContextRequest, Status);
	}

	return InitializeSecurityContextW(
		Credential, Context, TargetName, ContextRequest, Reserved1, TargetDataRep,
		Input, Reserved2, NewContext, Output, ContextAttributes, Expiry);
}
KEX_REPLACEMENT(Ext_InitializeSecurityContextW, 48)

SECURITY_STATUS SEC_ENTRY Ext_InitializeSecurityContextA(
	IN		PCredHandle		Credential OPTIONAL,
	IN		PCtxtHandle		Context OPTIONAL,
	IN		SEC_CHAR		*TargetName OPTIONAL,
	IN		ULONG			ContextRequest,
	IN		ULONG			Reserved1,
	IN		ULONG			TargetDataRep,
	IN		PSecBufferDesc	Input OPTIONAL,
	IN		ULONG			Reserved2,
	IN OUT	PCtxtHandle		NewContext OPTIONAL,
	IN OUT	PSecBufferDesc	Output OPTIONAL,
	OUT		PULONG			ContextAttributes,
	OUT		PTimeStamp		Expiry OPTIONAL)
{
	if (KEX_IS_SCHANNEX(Credential) || KEX_IS_SCHANNEX(Context)) {
		SECURITY_STATUS Status;

		Status = SchannexA->InitializeSecurityContextA(
			Credential, Context, TargetName, ContextRequest, Reserved1, TargetDataRep,
			Input, Reserved2, NewContext, Output, ContextAttributes, Expiry);

		TagNewContext(Credential, Context, NewContext);
		return Report(L"InitializeSecurityContext", ContextRequest, Status);
	}

	return InitializeSecurityContextA(
		Credential, Context, TargetName, ContextRequest, Reserved1, TargetDataRep,
		Input, Reserved2, NewContext, Output, ContextAttributes, Expiry);
}
KEX_REPLACEMENT(Ext_InitializeSecurityContextA, 48)

//
// The handle goes to schannex if it is one of its own; otherwise to the system.
// The entries of the function table are NULL for what schannex does not have.
//
#define DISPATCH(Table, Field, Handle, Arguments, System) \
	if (KEX_IS_SCHANNEX(Handle)) { \
		return Report(L ## #Field, 0, (Table != NULL && Table->Field != NULL) ? Table->Field Arguments : SEC_E_UNSUPPORTED_FUNCTION); \
	} \
	return System Arguments

SECURITY_STATUS SEC_ENTRY Ext_FreeCredentialsHandle(
	IN	PCredHandle	Credential)
{
	DISPATCH(SchannexW, FreeCredentialsHandle, Credential, (Credential), FreeCredentialsHandle);
}
KEX_REPLACEMENT(Ext_FreeCredentialsHandle, 4)

SECURITY_STATUS SEC_ENTRY Ext_QueryCredentialsAttributesW(
	IN	PCredHandle	Credential,
	IN	ULONG		Attribute,
	OUT	PVOID		Buffer)
{
	DISPATCH(SchannexW, QueryCredentialsAttributesW, Credential, (Credential, Attribute, Buffer), QueryCredentialsAttributesW);
}
KEX_REPLACEMENT(Ext_QueryCredentialsAttributesW, 12)

SECURITY_STATUS SEC_ENTRY Ext_QueryCredentialsAttributesA(
	IN	PCredHandle	Credential,
	IN	ULONG		Attribute,
	OUT	PVOID		Buffer)
{
	DISPATCH(SchannexA, QueryCredentialsAttributesA, Credential, (Credential, Attribute, Buffer), QueryCredentialsAttributesA);
}
KEX_REPLACEMENT(Ext_QueryCredentialsAttributesA, 12)

SECURITY_STATUS SEC_ENTRY Ext_AddCredentialsW(
	IN	PCredHandle		Credential,
	IN	SEC_WCHAR		*Principal OPTIONAL,
	IN	SEC_WCHAR		*Package,
	IN	ULONG			CredentialUse,
	IN	PVOID			AuthData OPTIONAL,
	IN	SEC_GET_KEY_FN	GetKey OPTIONAL,
	IN	PVOID			GetKeyArgument OPTIONAL,
	OUT	PTimeStamp		Expiry OPTIONAL)
{
	DISPATCH(SchannexW, AddCredentialsW, Credential,
			 (Credential, Principal, Package, CredentialUse, AuthData, GetKey, GetKeyArgument, Expiry), AddCredentialsW);
}
KEX_REPLACEMENT(Ext_AddCredentialsW, 32)

SECURITY_STATUS SEC_ENTRY Ext_AddCredentialsA(
	IN	PCredHandle		Credential,
	IN	SEC_CHAR		*Principal OPTIONAL,
	IN	SEC_CHAR		*Package,
	IN	ULONG			CredentialUse,
	IN	PVOID			AuthData OPTIONAL,
	IN	SEC_GET_KEY_FN	GetKey OPTIONAL,
	IN	PVOID			GetKeyArgument OPTIONAL,
	OUT	PTimeStamp		Expiry OPTIONAL)
{
	DISPATCH(SchannexA, AddCredentialsA, Credential,
			 (Credential, Principal, Package, CredentialUse, AuthData, GetKey, GetKeyArgument, Expiry), AddCredentialsA);
}
KEX_REPLACEMENT(Ext_AddCredentialsA, 32)

SECURITY_STATUS SEC_ENTRY Ext_DeleteSecurityContext(
	IN	PCtxtHandle	Context)
{
	DISPATCH(SchannexW, DeleteSecurityContext, Context, (Context), DeleteSecurityContext);
}
KEX_REPLACEMENT(Ext_DeleteSecurityContext, 4)

SECURITY_STATUS SEC_ENTRY Ext_ApplyControlToken(
	IN	PCtxtHandle		Context,
	IN	PSecBufferDesc	Input)
{
	DISPATCH(SchannexW, ApplyControlToken, Context, (Context, Input), ApplyControlToken);
}
KEX_REPLACEMENT(Ext_ApplyControlToken, 8)

SECURITY_STATUS SEC_ENTRY Ext_CompleteAuthToken(
	IN	PCtxtHandle		Context,
	IN	PSecBufferDesc	Token)
{
	DISPATCH(SchannexW, CompleteAuthToken, Context, (Context, Token), CompleteAuthToken);
}
KEX_REPLACEMENT(Ext_CompleteAuthToken, 8)

SECURITY_STATUS SEC_ENTRY Ext_QueryContextAttributesW(
	IN	PCtxtHandle	Context,
	IN	ULONG		Attribute,
	OUT	PVOID		Buffer)
{
	if (KEX_IS_SCHANNEX(Context) && Attribute == SECPKG_ATTR_ENDPOINT_BINDINGS) {
		return Report(L"QueryEndpointBindings", 0, QueryEndpointBindings(Context, Buffer));
	}

	if (KEX_IS_SCHANNEX(Context)) {
		SECURITY_STATUS Status = (SchannexW != NULL) ? SchannexW->QueryContextAttributesW(Context, Attribute, Buffer) : SEC_E_UNSUPPORTED_FUNCTION;

		if (Status == SEC_E_OK) {
			ReportAsTls12(Context, Attribute, Buffer);
		}

		return Report(L"QueryContextAttributes", Attribute, Status);
	}

	return QueryContextAttributesW(Context, Attribute, Buffer);
}
KEX_REPLACEMENT(Ext_QueryContextAttributesW, 12)

SECURITY_STATUS SEC_ENTRY Ext_QueryContextAttributesA(
	IN	PCtxtHandle	Context,
	IN	ULONG		Attribute,
	OUT	PVOID		Buffer)
{
	if (KEX_IS_SCHANNEX(Context) && Attribute == SECPKG_ATTR_ENDPOINT_BINDINGS) {
		return Report(L"QueryEndpointBindings", 0, QueryEndpointBindings(Context, Buffer));
	}

	if (KEX_IS_SCHANNEX(Context)) {
		SECURITY_STATUS Status = (SchannexA != NULL) ? SchannexA->QueryContextAttributesA(Context, Attribute, Buffer) : SEC_E_UNSUPPORTED_FUNCTION;

		if (Status == SEC_E_OK) {
			ReportAsTls12(Context, Attribute, Buffer);
		}

		return Report(L"QueryContextAttributes", Attribute, Status);
	}

	return QueryContextAttributesA(Context, Attribute, Buffer);
}
KEX_REPLACEMENT(Ext_QueryContextAttributesA, 12)

SECURITY_STATUS SEC_ENTRY Ext_SetContextAttributesW(
	IN	PCtxtHandle	Context,
	IN	ULONG		Attribute,
	IN	PVOID		Buffer,
	IN	ULONG		BufferSize)
{
	DISPATCH(SchannexW, SetContextAttributesW, Context, (Context, Attribute, Buffer, BufferSize), SetContextAttributesW);
}
KEX_REPLACEMENT(Ext_SetContextAttributesW, 16)

SECURITY_STATUS SEC_ENTRY Ext_SetContextAttributesA(
	IN	PCtxtHandle	Context,
	IN	ULONG		Attribute,
	IN	PVOID		Buffer,
	IN	ULONG		BufferSize)
{
	DISPATCH(SchannexA, SetContextAttributesA, Context, (Context, Attribute, Buffer, BufferSize), SetContextAttributesA);
}
KEX_REPLACEMENT(Ext_SetContextAttributesA, 16)

SECURITY_STATUS SEC_ENTRY Ext_EncryptMessage(
	IN		PCtxtHandle		Context,
	IN		ULONG			Quality,
	IN OUT	PSecBufferDesc	Message,
	IN		ULONG			Sequence)
{
	DISPATCH(SchannexW, EncryptMessage, Context, (Context, Quality, Message, Sequence), EncryptMessage);
}
KEX_REPLACEMENT(Ext_EncryptMessage, 16)

SECURITY_STATUS SEC_ENTRY Ext_DecryptMessage(
	IN		PCtxtHandle		Context,
	IN OUT	PSecBufferDesc	Message,
	IN		ULONG			Sequence,
	OUT		PULONG			Quality OPTIONAL)
{
	DISPATCH(SchannexW, DecryptMessage, Context, (Context, Message, Sequence, Quality), DecryptMessage);
}
KEX_REPLACEMENT(Ext_DecryptMessage, 16)

//
// The old names of EncryptMessage and DecryptMessage, which WinINet imports.
//
SECURITY_STATUS SEC_ENTRY Ext_SealMessage(
	IN		PCtxtHandle		Context,
	IN		ULONG			Quality,
	IN OUT	PSecBufferDesc	Message,
	IN		ULONG			Sequence)
{
	DISPATCH(SchannexW, EncryptMessage, Context, (Context, Quality, Message, Sequence), EncryptMessage);
}
KEX_REPLACEMENT(Ext_SealMessage, 16)

SECURITY_STATUS SEC_ENTRY Ext_UnsealMessage(
	IN		PCtxtHandle		Context,
	IN OUT	PSecBufferDesc	Message,
	IN		ULONG			Sequence,
	OUT		PULONG			Quality OPTIONAL)
{
	DISPATCH(SchannexW, DecryptMessage, Context, (Context, Message, Sequence, Quality), DecryptMessage);
}
KEX_REPLACEMENT(Ext_UnsealMessage, 16)

SECURITY_STATUS SEC_ENTRY Ext_MakeSignature(
	IN		PCtxtHandle		Context,
	IN		ULONG			Quality,
	IN OUT	PSecBufferDesc	Message,
	IN		ULONG			Sequence)
{
	DISPATCH(SchannexW, MakeSignature, Context, (Context, Quality, Message, Sequence), MakeSignature);
}
KEX_REPLACEMENT(Ext_MakeSignature, 16)

SECURITY_STATUS SEC_ENTRY Ext_VerifySignature(
	IN	PCtxtHandle		Context,
	IN	PSecBufferDesc	Message,
	IN	ULONG			Sequence,
	OUT	PULONG			Quality)
{
	DISPATCH(SchannexW, VerifySignature, Context, (Context, Message, Sequence, Quality), VerifySignature);
}
KEX_REPLACEMENT(Ext_VerifySignature, 16)

SECURITY_STATUS SEC_ENTRY Ext_ImpersonateSecurityContext(
	IN	PCtxtHandle	Context)
{
	DISPATCH(SchannexW, ImpersonateSecurityContext, Context, (Context), ImpersonateSecurityContext);
}
KEX_REPLACEMENT(Ext_ImpersonateSecurityContext, 4)

SECURITY_STATUS SEC_ENTRY Ext_RevertSecurityContext(
	IN	PCtxtHandle	Context)
{
	DISPATCH(SchannexW, RevertSecurityContext, Context, (Context), RevertSecurityContext);
}
KEX_REPLACEMENT(Ext_RevertSecurityContext, 4)

SECURITY_STATUS SEC_ENTRY Ext_QuerySecurityContextToken(
	IN	PCtxtHandle	Context,
	OUT	PVOID		*Token)
{
	DISPATCH(SchannexW, QuerySecurityContextToken, Context, (Context, Token), QuerySecurityContextToken);
}
KEX_REPLACEMENT(Ext_QuerySecurityContextToken, 8)

SECURITY_STATUS SEC_ENTRY Ext_ExportSecurityContext(
	IN	PCtxtHandle	Context,
	IN	ULONG		Flags,
	OUT	PSecBuffer	PackedContext,
	OUT	PVOID		*Token OPTIONAL)
{
	DISPATCH(SchannexW, ExportSecurityContext, Context, (Context, Flags, PackedContext, Token), ExportSecurityContext);
}
KEX_REPLACEMENT(Ext_ExportSecurityContext, 16)

//
// Programs and webio.dll may get the functions through this table instead.
//
PSecurityFunctionTableW SEC_ENTRY Ext_InitSecurityInterfaceW(
	VOID)
{
	STATIC SecurityFunctionTableW Table;
	PSecurityFunctionTableW System;

	System = InitSecurityInterfaceW();

	if (System == NULL) {
		return NULL;
	}

	Table = *System;
	Table.AcquireCredentialsHandleW = Ext_AcquireCredentialsHandleW;
	Table.FreeCredentialsHandle = Ext_FreeCredentialsHandle;
	Table.QueryCredentialsAttributesW = Ext_QueryCredentialsAttributesW;
	Table.AddCredentialsW = Ext_AddCredentialsW;
	Table.InitializeSecurityContextW = Ext_InitializeSecurityContextW;
	Table.DeleteSecurityContext = Ext_DeleteSecurityContext;
	Table.ApplyControlToken = Ext_ApplyControlToken;
	Table.CompleteAuthToken = Ext_CompleteAuthToken;
	Table.QueryContextAttributesW = Ext_QueryContextAttributesW;
	Table.SetContextAttributesW = Ext_SetContextAttributesW;
	Table.EncryptMessage = Ext_EncryptMessage;
	Table.DecryptMessage = Ext_DecryptMessage;
	Table.MakeSignature = Ext_MakeSignature;
	Table.VerifySignature = Ext_VerifySignature;
	Table.ImpersonateSecurityContext = Ext_ImpersonateSecurityContext;
	Table.RevertSecurityContext = Ext_RevertSecurityContext;
	Table.QuerySecurityContextToken = Ext_QuerySecurityContextToken;
	Table.ExportSecurityContext = Ext_ExportSecurityContext;

	return &Table;
}
KEX_REPLACEMENT(Ext_InitSecurityInterfaceW, 0)

PSecurityFunctionTableA SEC_ENTRY Ext_InitSecurityInterfaceA(
	VOID)
{
	STATIC SecurityFunctionTableA Table;
	PSecurityFunctionTableA System;

	System = InitSecurityInterfaceA();

	if (System == NULL) {
		return NULL;
	}

	Table = *System;
	Table.AcquireCredentialsHandleA = Ext_AcquireCredentialsHandleA;
	Table.FreeCredentialsHandle = Ext_FreeCredentialsHandle;
	Table.QueryCredentialsAttributesA = Ext_QueryCredentialsAttributesA;
	Table.AddCredentialsA = Ext_AddCredentialsA;
	Table.InitializeSecurityContextA = Ext_InitializeSecurityContextA;
	Table.DeleteSecurityContext = Ext_DeleteSecurityContext;
	Table.ApplyControlToken = Ext_ApplyControlToken;
	Table.CompleteAuthToken = Ext_CompleteAuthToken;
	Table.QueryContextAttributesA = Ext_QueryContextAttributesA;
	Table.SetContextAttributesA = Ext_SetContextAttributesA;
	Table.EncryptMessage = Ext_EncryptMessage;
	Table.DecryptMessage = Ext_DecryptMessage;
	Table.MakeSignature = Ext_MakeSignature;
	Table.VerifySignature = Ext_VerifySignature;
	Table.ImpersonateSecurityContext = Ext_ImpersonateSecurityContext;
	Table.RevertSecurityContext = Ext_RevertSecurityContext;
	Table.QuerySecurityContextToken = Ext_QuerySecurityContextToken;
	Table.ExportSecurityContext = Ext_ExportSecurityContext;

	return &Table;
}
KEX_REPLACEMENT(Ext_InitSecurityInterfaceA, 0)
