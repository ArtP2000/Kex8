///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     security.c
//
// Abstract:
//
//     DeriveCapabilitySidsFromName (Windows 10), which programs use to set up an
//     AppContainer with named capabilities. Windows 8.1 has AppContainers and
//     capability SIDs, only not this way to get them from a name.
//
//     The SIDs come from the SHA-256 hash of the name in upper case (UTF-16):
//
//         capability  S-1-15-3-1024-<h0>-<h1>-...-<h7>
//         group       S-1-5-32-<h0>-<h1>-...-<h7>
//
//     where h0..h7 are the eight 32-bit words of the hash, little endian. The
//     hash is computed here, so that KxBase, which every Kex8 program loads,
//     does not need bcrypt.dll.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxbase_ext.h"

#ifndef SECURITY_CAPABILITY_APP_RID
#  define SECURITY_CAPABILITY_APP_RID	0x00000400
#endif

//
// SHA-256 (FIPS 180-4), for one message in memory.
//

STATIC CONST ULONG Sha256K[64] = {
	0x428A2F98, 0x71374491, 0xB5C0FBCF, 0xE9B5DBA5, 0x3956C25B, 0x59F111F1, 0x923F82A4, 0xAB1C5ED5,
	0xD807AA98, 0x12835B01, 0x243185BE, 0x550C7DC3, 0x72BE5D74, 0x80DEB1FE, 0x9BDC06A7, 0xC19BF174,
	0xE49B69C1, 0xEFBE4786, 0x0FC19DC6, 0x240CA1CC, 0x2DE92C6F, 0x4A7484AA, 0x5CB0A9DC, 0x76F988DA,
	0x983E5152, 0xA831C66D, 0xB00327C8, 0xBF597FC7, 0xC6E00BF3, 0xD5A79147, 0x06CA6351, 0x14292967,
	0x27B70A85, 0x2E1B2138, 0x4D2C6DFC, 0x53380D13, 0x650A7354, 0x766A0ABB, 0x81C2C92E, 0x92722C85,
	0xA2BFE8A1, 0xA81A664B, 0xC24B8B70, 0xC76C51A3, 0xD192E819, 0xD6990624, 0xF40E3585, 0x106AA070,
	0x19A4C116, 0x1E376C08, 0x2748774C, 0x34B0BCB5, 0x391C0CB3, 0x4ED8AA4A, 0x5B9CCA4F, 0x682E6FF3,
	0x748F82EE, 0x78A5636F, 0x84C87814, 0x8CC70208, 0x90BEFFFA, 0xA4506CEB, 0xBEF9A3F7, 0xC67178F2
};

#define ROTR(Value, Bits)	(((Value) >> (Bits)) | ((Value) << (32 - (Bits))))

STATIC VOID Sha256Block(
	IN OUT	ULONG		State[8],
	IN		CONST BYTE	Block[64])
{
	ULONG W[64];
	ULONG A, B, C, D, E, F, G, H;
	ULONG Index;

	for (Index = 0; Index < 16; ++Index) {
		W[Index] = ((ULONG) Block[Index * 4] << 24) | ((ULONG) Block[Index * 4 + 1] << 16) |
				   ((ULONG) Block[Index * 4 + 2] << 8) | (ULONG) Block[Index * 4 + 3];
	}

	for (Index = 16; Index < 64; ++Index) {
		ULONG S0 = ROTR(W[Index - 15], 7) ^ ROTR(W[Index - 15], 18) ^ (W[Index - 15] >> 3);
		ULONG S1 = ROTR(W[Index - 2], 17) ^ ROTR(W[Index - 2], 19) ^ (W[Index - 2] >> 10);

		W[Index] = W[Index - 16] + S0 + W[Index - 7] + S1;
	}

	A = State[0]; B = State[1]; C = State[2]; D = State[3];
	E = State[4]; F = State[5]; G = State[6]; H = State[7];

	for (Index = 0; Index < 64; ++Index) {
		ULONG S1 = ROTR(E, 6) ^ ROTR(E, 11) ^ ROTR(E, 25);
		ULONG Choose = (E & F) ^ (~E & G);
		ULONG T1 = H + S1 + Choose + Sha256K[Index] + W[Index];
		ULONG S0 = ROTR(A, 2) ^ ROTR(A, 13) ^ ROTR(A, 22);
		ULONG Majority = (A & B) ^ (A & C) ^ (B & C);
		ULONG T2 = S0 + Majority;

		H = G; G = F; F = E; E = D + T1;
		D = C; C = B; B = A; A = T1 + T2;
	}

	State[0] += A; State[1] += B; State[2] += C; State[3] += D;
	State[4] += E; State[5] += F; State[6] += G; State[7] += H;
}

STATIC VOID Sha256(
	IN	CONST BYTE	*Data,
	IN	ULONG		Size,
	OUT	BYTE		Digest[32])
{
	ULONG State[8] = {
		0x6A09E667, 0xBB67AE85, 0x3C6EF372, 0xA54FF53A, 0x510E527F, 0x9B05688C, 0x1F83D9AB, 0x5BE0CD19
	};

	BYTE Tail[128];
	ULONG Done = 0;
	ULONG TailSize;
	ULONGLONG Bits = (ULONGLONG) Size * 8;
	ULONG Index;

	while (Size - Done >= 64) {
		Sha256Block(State, Data + Done);
		Done += 64;
	}

	// The rest, 0x80, zeros and the length in bits: one block or two.
	TailSize = Size - Done;
	RtlZeroMemory(Tail, sizeof(Tail));
	memcpy(Tail, Data + Done, TailSize);
	Tail[TailSize] = 0x80;
	TailSize = (TailSize < 56) ? 64 : 128;

	for (Index = 0; Index < 8; ++Index) {
		Tail[TailSize - 1 - Index] = (BYTE) (Bits >> (Index * 8));
	}

	Sha256Block(State, Tail);

	if (TailSize == 128) {
		Sha256Block(State, Tail + 64);
	}

	for (Index = 0; Index < 8; ++Index) {
		Digest[Index * 4] = (BYTE) (State[Index] >> 24);
		Digest[Index * 4 + 1] = (BYTE) (State[Index] >> 16);
		Digest[Index * 4 + 2] = (BYTE) (State[Index] >> 8);
		Digest[Index * 4 + 3] = (BYTE) State[Index];
	}
}

//
// One SID in an array of one, both from LocalAlloc as the caller frees them.
//
STATIC BOOL MakeSidArray(
	IN	PSID_IDENTIFIER_AUTHORITY	Authority,
	IN	CONST ULONG					*SubAuthorities,
	IN	UCHAR						Count,
	OUT	PSID						**Array)
{
	PSID *List;
	PSID Sid;
	UCHAR Index;

	List = (PSID *) LocalAlloc(LPTR, sizeof(PSID));
	Sid = LocalAlloc(LPTR, RtlLengthRequiredSid(Count));

	if (List == NULL || Sid == NULL) {
		if (List != NULL) LocalFree(List);
		if (Sid != NULL) LocalFree(Sid);
		SetLastError(ERROR_NOT_ENOUGH_MEMORY);
		return FALSE;
	}

	RtlInitializeSid(Sid, Authority, Count);

	for (Index = 0; Index < Count; ++Index) {
		*RtlSubAuthoritySid(Sid, Index) = SubAuthorities[Index];
	}

	List[0] = Sid;
	*Array = List;
	return TRUE;
}

BOOL WINAPI DeriveCapabilitySidsFromName(
	IN	PCWSTR	CapabilityName,
	OUT	PSID	**CapabilityGroupSids,
	OUT	PULONG	CapabilityGroupSidCount,
	OUT	PSID	**CapabilitySids,
	OUT	PULONG	CapabilitySidCount)
{
	SID_IDENTIFIER_AUTHORITY NtAuthority = SECURITY_NT_AUTHORITY;
	SID_IDENTIFIER_AUTHORITY AppPackageAuthority = SECURITY_APP_PACKAGE_AUTHORITY;
	UNICODE_STRING Name;
	UNICODE_STRING Upper;
	BYTE Digest[32];
	ULONG Group[9];
	ULONG Capability[10];
	ULONG Index;

	if (CapabilityName == NULL || CapabilityGroupSids == NULL || CapabilityGroupSidCount == NULL ||
		CapabilitySids == NULL || CapabilitySidCount == NULL) {

		SetLastError(ERROR_INVALID_PARAMETER);
		return FALSE;
	}

	*CapabilityGroupSids = NULL;
	*CapabilitySids = NULL;
	*CapabilityGroupSidCount = 0;
	*CapabilitySidCount = 0;

	RtlInitUnicodeString(&Name, CapabilityName);

	if (!NT_SUCCESS(RtlUpcaseUnicodeString(&Upper, &Name, TRUE))) {
		SetLastError(ERROR_NOT_ENOUGH_MEMORY);
		return FALSE;
	}

	Sha256((CONST BYTE *) Upper.Buffer, Upper.Length, Digest);
	RtlFreeUnicodeString(&Upper);

	Group[0] = SECURITY_BUILTIN_DOMAIN_RID;
	Capability[0] = SECURITY_CAPABILITY_BASE_RID;
	Capability[1] = SECURITY_CAPABILITY_APP_RID;

	for (Index = 0; Index < 8; ++Index) {
		ULONG Word = (ULONG) Digest[Index * 4] | ((ULONG) Digest[Index * 4 + 1] << 8) |
					 ((ULONG) Digest[Index * 4 + 2] << 16) | ((ULONG) Digest[Index * 4 + 3] << 24);

		Group[1 + Index] = Word;
		Capability[2 + Index] = Word;
	}

	if (!MakeSidArray(&NtAuthority, Group, 9, CapabilityGroupSids)) {
		return FALSE;
	}

	if (!MakeSidArray(&AppPackageAuthority, Capability, 10, CapabilitySids)) {
		LocalFree((*CapabilityGroupSids)[0]);
		LocalFree(*CapabilityGroupSids);
		*CapabilityGroupSids = NULL;
		return FALSE;
	}

	*CapabilityGroupSidCount = 1;
	*CapabilitySidCount = 1;
	return TRUE;
}
