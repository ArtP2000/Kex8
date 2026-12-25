///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     bcrypt.c
//
// Abstract:
//
//     BCryptHash, the single-call hash of Windows 10, and the pseudo-handles of
//     Windows 10 for the other functions of bcrypt.dll.
//
//     Windows 10 has constants which stand for an algorithm without having to
//     open it (BCRYPT_SHA256_ALG_HANDLE, BCRYPT_RNG_ALG_HANDLE and so on, small
//     odd numbers). Windows 8.1 takes one for a pointer and crashes; Steam does
//     this with BCryptGenRandom. Each is replaced by a real handle, opened once
//     and kept, in every function which takes the handle of an algorithm.
//
//     KxCryp stands in for bcrypt.dll in modules which import BCryptHash
//     (KxDll\rewrite.c), and gives these functions to programs which look them
//     up with GetProcAddress, delay-loading included (KxDll\dynimp.c). Browsers
//     delay-load bcrypt.dll, and a sandboxed process could not open a DLL from
//     the Kex8 directory that late: it simply keeps the functions of bcrypt.dll.
//
///////////////////////////////////////////////////////////////////////////////

#include <windows.h>
#include <bcrypt.h>

#ifndef STATUS_INVALID_PARAMETER
#  define STATUS_INVALID_PARAMETER	((LONG) 0xC000000DL)
#endif

#define KEX_STATUS_INVALID_HANDLE	((LONG) 0xC0000008L)

//
// The replacements are exported under the names of bcrypt.dll by forwards.c as
// Ext_<name>. On x86 a __stdcall function is _Ext_<name>@<bytes of arguments>.
//
#ifdef _M_X64
#  define KEX_REPLACEMENT(Name, ArgumentBytes)
#else
#  define KEX_REPLACEMENT(Name, ArgumentBytes) \
	__pragma(comment(linker, "/alternatename:" #Name "=_" #Name "@" #ArgumentBytes))
#endif

typedef struct _KEX_PREDEFINED_ALGORITHM {
	ULONG_PTR	Value;
	PCWSTR		Name;
	ULONG		Flags;
	PCWSTR		ChainingMode;		// NULL: the default of the algorithm
} KEX_PREDEFINED_ALGORITHM;

//
// The values are those of bcrypt.h of the Windows 10 SDK. Those whose algorithm
// Windows 8.1 does not have (generic ECDH and ECDSA, XTS-AES, HKDF) fail to open.
//
static const KEX_PREDEFINED_ALGORITHM PredefinedAlgorithms[] = {
	{ 0x001,	L"MD2",					0,								NULL },
	{ 0x011,	L"MD4",					0,								NULL },
	{ 0x021,	L"MD5",					0,								NULL },
	{ 0x031,	L"SHA1",				0,								NULL },
	{ 0x041,	L"SHA256",				0,								NULL },
	{ 0x051,	L"SHA384",				0,								NULL },
	{ 0x061,	L"SHA512",				0,								NULL },
	{ 0x071,	L"RC4",					0,								NULL },
	{ 0x081,	L"RNG",					0,								NULL },
	{ 0x091,	L"MD5",					BCRYPT_ALG_HANDLE_HMAC_FLAG,	NULL },
	{ 0x0A1,	L"SHA1",				BCRYPT_ALG_HANDLE_HMAC_FLAG,	NULL },
	{ 0x0B1,	L"SHA256",				BCRYPT_ALG_HANDLE_HMAC_FLAG,	NULL },
	{ 0x0C1,	L"SHA384",				BCRYPT_ALG_HANDLE_HMAC_FLAG,	NULL },
	{ 0x0D1,	L"SHA512",				BCRYPT_ALG_HANDLE_HMAC_FLAG,	NULL },
	{ 0x0E1,	L"RSA",					0,								NULL },
	{ 0x0F1,	L"ECDSA",				0,								NULL },
	{ 0x101,	L"AES-CMAC",			0,								NULL },
	{ 0x111,	L"AES-GMAC",			0,								NULL },
	{ 0x121,	L"MD2",					BCRYPT_ALG_HANDLE_HMAC_FLAG,	NULL },
	{ 0x131,	L"MD4",					BCRYPT_ALG_HANDLE_HMAC_FLAG,	NULL },
	{ 0x141,	L"3DES",				0,								L"ChainingModeCBC" },
	{ 0x151,	L"3DES",				0,								L"ChainingModeECB" },
	{ 0x161,	L"3DES",				0,								L"ChainingModeCFB" },
	{ 0x171,	L"3DES_112",			0,								L"ChainingModeCBC" },
	{ 0x181,	L"3DES_112",			0,								L"ChainingModeECB" },
	{ 0x191,	L"3DES_112",			0,								L"ChainingModeCFB" },
	{ 0x1A1,	L"AES",					0,								L"ChainingModeCBC" },
	{ 0x1B1,	L"AES",					0,								L"ChainingModeECB" },
	{ 0x1C1,	L"AES",					0,								L"ChainingModeCFB" },
	{ 0x1D1,	L"AES",					0,								L"ChainingModeCCM" },
	{ 0x1E1,	L"AES",					0,								L"ChainingModeGCM" },
	{ 0x1F1,	L"DES",					0,								L"ChainingModeCBC" },
	{ 0x201,	L"DES",					0,								L"ChainingModeECB" },
	{ 0x211,	L"DES",					0,								L"ChainingModeCFB" },
	{ 0x221,	L"DESX",				0,								L"ChainingModeCBC" },
	{ 0x231,	L"DESX",				0,								L"ChainingModeECB" },
	{ 0x241,	L"DESX",				0,								L"ChainingModeCFB" },
	{ 0x251,	L"RC2",					0,								L"ChainingModeCBC" },
	{ 0x261,	L"RC2",					0,								L"ChainingModeECB" },
	{ 0x271,	L"RC2",					0,								L"ChainingModeCFB" },
	{ 0x281,	L"DH",					0,								NULL },
	{ 0x291,	L"ECDH",				0,								NULL },
	{ 0x2A1,	L"ECDH_P256",			0,								NULL },
	{ 0x2B1,	L"ECDH_P384",			0,								NULL },
	{ 0x2C1,	L"ECDH_P521",			0,								NULL },
	{ 0x2D1,	L"DSA",					0,								NULL },
	{ 0x2E1,	L"ECDSA_P256",			0,								NULL },
	{ 0x2F1,	L"ECDSA_P384",			0,								NULL },
	{ 0x301,	L"ECDSA_P521",			0,								NULL },
	{ 0x311,	L"RSA_SIGN",			0,								NULL },
	{ 0x321,	L"CAPI_KDF",			0,								NULL },
	{ 0x331,	L"PBKDF2",				0,								NULL },
	{ 0x341,	L"SP800_108_CTR_HMAC",	0,								NULL },
	{ 0x351,	L"SP800_56A_CONCAT",	0,								NULL },
	{ 0x361,	L"TLS1_1_KDF",			0,								NULL },
	{ 0x371,	L"TLS1_2_KDF",			0,								NULL },
	{ 0x381,	L"XTS-AES",				0,								NULL },
	{ 0x391,	L"HKDF",				0,								NULL },
};

#define KEX_PREDEFINED_ALGORITHM_LIMIT	0x1000

static PVOID volatile PredefinedHandles[ARRAYSIZE(PredefinedAlgorithms)];

static BOOLEAN IsPredefinedAlgorithm(
	IN	PVOID	Handle)
{
	ULONG_PTR Value = (ULONG_PTR) Handle;

	return (Value != 0 && Value < KEX_PREDEFINED_ALGORITHM_LIMIT && (Value & 0xF) == 1);
}

//
// A handle of an opened algorithm stays as it is; a pseudo-handle becomes the
// handle of that algorithm, opened the first time.
//
static LONG MapPredefinedAlgorithm(
	IN OUT	BCRYPT_ALG_HANDLE	*Algorithm)
{
	ULONG_PTR Value = (ULONG_PTR) *Algorithm;
	ULONG Index;

	if (Value == 0 || Value >= KEX_PREDEFINED_ALGORITHM_LIMIT) {
		return 0;
	}

	for (Index = 0; Index < ARRAYSIZE(PredefinedAlgorithms); ++Index) {
		BCRYPT_ALG_HANDLE Handle;

		if (PredefinedAlgorithms[Index].Value != Value) {
			continue;
		}

		Handle = PredefinedHandles[Index];

		if (Handle == NULL) {
			PCWSTR Mode = PredefinedAlgorithms[Index].ChainingMode;
			PVOID Previous;
			LONG Status;

			Status = BCryptOpenAlgorithmProvider(
				&Handle,
				PredefinedAlgorithms[Index].Name,
				NULL,
				PredefinedAlgorithms[Index].Flags);

			if (Status < 0) {
				return Status;
			}

			if (Mode != NULL) {
				ULONG Length = 0;

				while (Mode[Length] != L'\0') {
					++Length;
				}

				Status = BCryptSetProperty(Handle, BCRYPT_CHAINING_MODE, (PUCHAR) Mode, (Length + 1) * sizeof(WCHAR), 0);

				if (Status < 0) {
					BCryptCloseAlgorithmProvider(Handle, 0);
					return Status;
				}
			}

			Previous = InterlockedCompareExchangePointer(&PredefinedHandles[Index], Handle, NULL);

			if (Previous != NULL) {
				BCryptCloseAlgorithmProvider(Handle, 0);
				Handle = Previous;
			}
		}

		*Algorithm = Handle;
		return 0;
	}

	return KEX_STATUS_INVALID_HANDLE;
}

LONG WINAPI BCryptHash(
	IN	BCRYPT_ALG_HANDLE	Algorithm,
	IN	PUCHAR				Secret OPTIONAL,
	IN	ULONG				SecretCb,
	IN	PUCHAR				Input,
	IN	ULONG				InputCb,
	OUT	PUCHAR				Output,
	IN	ULONG				OutputCb)
{
	BCRYPT_HASH_HANDLE Hash;
	LONG Status;

	Hash = NULL;
	Status = MapPredefinedAlgorithm(&Algorithm);

	if (Status >= 0) {
		Status = BCryptCreateHash(Algorithm, &Hash, NULL, 0, Secret, SecretCb, 0);
	}

	if (Status >= 0) {
		Status = BCryptHashData(Hash, Input, InputCb, 0);
	}

	if (Status >= 0) {
		Status = BCryptFinishHash(Hash, Output, OutputCb, 0);
	}

	if (Hash != NULL) {
		BCryptDestroyHash(Hash);
	}

	return Status;
}

//
// The functions of bcrypt.dll which take the handle of an algorithm.
//

LONG WINAPI Ext_BCryptGenRandom(
	IN	BCRYPT_ALG_HANDLE	Algorithm OPTIONAL,
	OUT	PUCHAR				Buffer,
	IN	ULONG				BufferCb,
	IN	ULONG				Flags)
{
	LONG Status = MapPredefinedAlgorithm(&Algorithm);
	return (Status < 0) ? Status : BCryptGenRandom(Algorithm, Buffer, BufferCb, Flags);
}

LONG WINAPI Ext_BCryptCreateHash(
	IN	BCRYPT_ALG_HANDLE	Algorithm,
	OUT	BCRYPT_HASH_HANDLE	*Hash,
	OUT	PUCHAR				HashObject OPTIONAL,
	IN	ULONG				HashObjectCb,
	IN	PUCHAR				Secret OPTIONAL,
	IN	ULONG				SecretCb,
	IN	ULONG				Flags)
{
	LONG Status = MapPredefinedAlgorithm(&Algorithm);
	return (Status < 0) ? Status : BCryptCreateHash(Algorithm, Hash, HashObject, HashObjectCb, Secret, SecretCb, Flags);
}

LONG WINAPI Ext_BCryptGenerateSymmetricKey(
	IN	BCRYPT_ALG_HANDLE	Algorithm,
	OUT	BCRYPT_KEY_HANDLE	*Key,
	OUT	PUCHAR				KeyObject OPTIONAL,
	IN	ULONG				KeyObjectCb,
	IN	PUCHAR				Secret,
	IN	ULONG				SecretCb,
	IN	ULONG				Flags)
{
	LONG Status = MapPredefinedAlgorithm(&Algorithm);
	return (Status < 0) ? Status : BCryptGenerateSymmetricKey(Algorithm, Key, KeyObject, KeyObjectCb, Secret, SecretCb, Flags);
}

LONG WINAPI Ext_BCryptGenerateKeyPair(
	IN	BCRYPT_ALG_HANDLE	Algorithm,
	OUT	BCRYPT_KEY_HANDLE	*Key,
	IN	ULONG				Length,
	IN	ULONG				Flags)
{
	LONG Status = MapPredefinedAlgorithm(&Algorithm);
	return (Status < 0) ? Status : BCryptGenerateKeyPair(Algorithm, Key, Length, Flags);
}

LONG WINAPI Ext_BCryptImportKey(
	IN	BCRYPT_ALG_HANDLE	Algorithm,
	IN	BCRYPT_KEY_HANDLE	ImportKey OPTIONAL,
	IN	PCWSTR				BlobType,
	OUT	BCRYPT_KEY_HANDLE	*Key,
	OUT	PUCHAR				KeyObject OPTIONAL,
	IN	ULONG				KeyObjectCb,
	IN	PUCHAR				Input,
	IN	ULONG				InputCb,
	IN	ULONG				Flags)
{
	LONG Status = MapPredefinedAlgorithm(&Algorithm);
	return (Status < 0) ? Status : BCryptImportKey(Algorithm, ImportKey, BlobType, Key, KeyObject, KeyObjectCb, Input, InputCb, Flags);
}

LONG WINAPI Ext_BCryptImportKeyPair(
	IN	BCRYPT_ALG_HANDLE	Algorithm,
	IN	BCRYPT_KEY_HANDLE	ImportKey OPTIONAL,
	IN	PCWSTR				BlobType,
	OUT	BCRYPT_KEY_HANDLE	*Key,
	IN	PUCHAR				Input,
	IN	ULONG				InputCb,
	IN	ULONG				Flags)
{
	LONG Status = MapPredefinedAlgorithm(&Algorithm);
	return (Status < 0) ? Status : BCryptImportKeyPair(Algorithm, ImportKey, BlobType, Key, Input, InputCb, Flags);
}

LONG WINAPI Ext_BCryptDeriveKeyPBKDF2(
	IN	BCRYPT_ALG_HANDLE	Prf,
	IN	PUCHAR				Password OPTIONAL,
	IN	ULONG				PasswordCb,
	IN	PUCHAR				Salt OPTIONAL,
	IN	ULONG				SaltCb,
	IN	ULONGLONG			Iterations,
	OUT	PUCHAR				DerivedKey,
	IN	ULONG				DerivedKeyCb,
	IN	ULONG				Flags)
{
	LONG Status = MapPredefinedAlgorithm(&Prf);
	return (Status < 0) ? Status : BCryptDeriveKeyPBKDF2(Prf, Password, PasswordCb, Salt, SaltCb, Iterations, DerivedKey, DerivedKeyCb, Flags);
}

LONG WINAPI Ext_BCryptGetProperty(
	IN	BCRYPT_HANDLE	Object,
	IN	PCWSTR			Property,
	OUT	PUCHAR			Output OPTIONAL,
	IN	ULONG			OutputCb,
	OUT	PULONG			Result,
	IN	ULONG			Flags)
{
	if (IsPredefinedAlgorithm(Object)) {
		LONG Status = MapPredefinedAlgorithm(&Object);

		if (Status < 0) {
			return Status;
		}
	}

	return BCryptGetProperty(Object, Property, Output, OutputCb, Result, Flags);
}

//
// The algorithm behind a pseudo-handle is shared and cannot be changed.
//
LONG WINAPI Ext_BCryptSetProperty(
	IN OUT	BCRYPT_HANDLE	Object,
	IN		PCWSTR			Property,
	IN		PUCHAR			Input,
	IN		ULONG			InputCb,
	IN		ULONG			Flags)
{
	if (IsPredefinedAlgorithm(Object)) {
		return STATUS_INVALID_PARAMETER;
	}

	return BCryptSetProperty(Object, Property, Input, InputCb, Flags);
}

LONG WINAPI Ext_BCryptCloseAlgorithmProvider(
	IN OUT	BCRYPT_ALG_HANDLE	Algorithm,
	IN		ULONG				Flags)
{
	if (IsPredefinedAlgorithm(Algorithm)) {
		return 0;
	}

	return BCryptCloseAlgorithmProvider(Algorithm, Flags);
}

KEX_REPLACEMENT(Ext_BCryptGenRandom, 16)
KEX_REPLACEMENT(Ext_BCryptCreateHash, 28)
KEX_REPLACEMENT(Ext_BCryptGenerateSymmetricKey, 28)
KEX_REPLACEMENT(Ext_BCryptGenerateKeyPair, 16)
KEX_REPLACEMENT(Ext_BCryptImportKey, 36)
KEX_REPLACEMENT(Ext_BCryptImportKeyPair, 28)
KEX_REPLACEMENT(Ext_BCryptDeriveKeyPBKDF2, 40)
KEX_REPLACEMENT(Ext_BCryptGetProperty, 24)
KEX_REPLACEMENT(Ext_BCryptSetProperty, 20)
KEX_REPLACEMENT(Ext_BCryptCloseAlgorithmProvider, 8)
