///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     dllmain.c
//
// Abstract:
//
//     Entry point of KxDll.dll, the core of Kex8.
//
//     KxDll.dll is enabled for a program through its IFEO key:
//
//       VerifierDlls   REG_SZ     kxdll.dll
//       GlobalFlag     REG_DWORD  0x100 (FLG_APPLICATION_VERIFIER)
//       VerifierFlags  REG_DWORD  0x80000000
//
//     ntdll then loads it as an Application Verifier provider, very early
//     during process initialization (before the static imports of the EXE are
//     resolved), and calls DllMain with DLL_PROCESS_VERIFIER.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxdllp.h"

STATIC RTL_VERIFIER_DLL_DESCRIPTOR AVrfDllDescriptor[] = {
	{ NULL, 0, NULL, NULL }
};

STATIC RTL_VERIFIER_PROVIDER_DESCRIPTOR AVrfProviderDescriptor = {
	sizeof(RTL_VERIFIER_PROVIDER_DESCRIPTOR),	// Length
	AVrfDllDescriptor,							// ProviderDlls (none)
	NULL,										// ProviderDllLoadCallback
	NULL,										// ProviderDllUnloadCallback
	NULL,										// VerifierImage
	0,											// VerifierFlags
	0,											// VerifierDebug
	NULL,										// RtlpGetStackTraceAddress
	NULL,										// RtlpDebugPageHeapCreate
	NULL,										// RtlpDebugPageHeapDestroy
	NULL										// ProviderNtdllHeapFreeCallback
};

//
// For the programs of Windows which get only this much from Kex8. Nothing of the
// program itself changes. Nothing reaches its child processes either, unless a
// program with Kex8 started this shell: then it passes Kex8 on. The log stays
// empty: these programs start all the time.
//
STATIC VOID KexInitializeLimited(
	VOID)
{
	if (KexData.LimitedMode == KEX8_LIMITED_TLS) {
		// Only for this process: %PATH% would be inherited by its children.
		KexAddKex3264DirToSearchPath(TRUE);
		KexInstallMapViewHook();
	}

	KexInstallDynamicImportSupport();

	if (KexData.Relay) {
		NTSTATUS Status = KexInstallPropagation();

		if (!NT_SUCCESS(Status)) {
			KexLog("Could not pass Kex8 on from %wZ (0x%08lx)\n", &NtCurrentPeb()->ProcessParameters->ImagePathName, Status);
		}
	} else if (KexFindLoadedModule(L"kernel32.dll") != NULL) {
		KexPatchSubsystemVersionCheck();
	}
}

STATIC VOID KexInitialize(
	IN	PVOID	DllBase)
{
	NTSTATUS Status;
	PPEB Peb;
	KEX8_INHERITED Inherited;
	BOOLEAN Propagated;

	Peb = NtCurrentPeb();

	//
	// If this process is a child of a Kex8 program, the hook which brought us
	// here has done its job, and has brought what the parent passed on.
	//

	Propagated = KexRemovePropagationHook(&Inherited);

	Status = KexDataInitialize(DllBase, Propagated ? &Inherited : NULL);

	//
	// 0. Get the standard Application Verifier provider (verifier.dll) out of
	//    the call path of the program. This is done even if Kex8 itself is
	//    not configured, since the overhead is caused by KxDll being loaded.
	//

	{
		NTSTATUS AvrfStatus;

		AvrfStatus = KexDisableVerifierInterception();

		if (!NT_SUCCESS(AvrfStatus)) {
			KexLog("Could not disable the Application Verifier interception (0x%08lx)\n", AvrfStatus);
		}
	}

	if (!NT_SUCCESS(Status)) {
		KexLog("Kex8 is not active in %wZ\n", &Peb->ProcessParameters->ImagePathName);
		return;
	}

	if (KexData.LimitedMode == KEX8_LIMITED_MSI) {
		KexMsiInitialize();
	}

	// A shell which only passes Kex8 on, also where it has no entry of its own.
	if (KexData.Relay && KexData.LimitedMode == 0) {
		KexData.LimitedMode = KEX8_LIMITED_STARTER;
	}

	if (KexData.LimitedMode != 0) {
		KexInitializeLimited();
		return;
	}

	KexLog("Kex8 %hs (%lu-bit) active in %wZ\n",
		   KEX8_VERSION_STR,
		   (ULONG) (sizeof(PVOID) * 8),
		   &Peb->ProcessParameters->ImagePathName);

	KexLogVerbose("KexDir: %wZ\n", &KexData.KexDir);
	KexLogVerbose("Extended DLL directory: %wZ\n", &KexData.Kex3264Dir);
	KexLogVerbose("Windows directory (NT path): %wZ\n", &KexData.WinDirNt);

	//
	// From here on, a failure to load the program ends up in the log.
	//

	Status = KexInstallHardErrorHandler();

	if (!NT_SUCCESS(Status)) {
		KexLog("Could not hook NtRaiseHardError (0x%08lx)\n", Status);
	}

	{
		ULONG Major;
		ULONG Minor;
		ULONG Build;

		if (KexQuerySpoofedVersion(&Major, &Minor, &Build, NULL)) {
			KexLog("Reporting Windows version %lu.%lu.%lu to the program\n", Major, Minor, Build);
		}
	}

	//
	// 1. Make the extended DLLs findable. A child process normally inherits
	//    the updated %PATH%, but it may also have been created with a custom
	//    environment block, so we always update it. The prefix check inside
	//    KexAddKex3264DirToSearchPath makes the update idempotent.
	//

	KexInitializeVkd3d();
	Status = KexAddKex3264DirToSearchPath(FALSE);

	if (!NT_SUCCESS(Status)) {
		KexLog("Could not add %wZ to the DLL search path (0x%08lx)\n", &KexData.Kex3264Dir, Status);
	}

	//
	// 2. Rewrite the imports of every DLL that will be mapped from now on.
	//

	Status = KexInstallMapViewHook();

	if (!NT_SUCCESS(Status)) {
		KexLog("Could not hook NtMapViewOfSection (0x%08lx). "
			   "Only the imports of the EXE itself will be redirected.\n", Status);
	}

	//
	// 3. Dynamic imports: GetProcAddress / LoadLibrary fall back to the
	//    extended DLLs when Windows 8.1 cannot find a function or a DLL.
	//

	Status = KexInstallDynamicImportSupport();

	if (!NT_SUCCESS(Status)) {
		KexLog("Could not install the dynamic import support (0x%08lx)\n", Status);
	}

	//
	// 4. Propagate Kex8 to child processes.
	//

	Status = KexInstallPropagation();

	if (!NT_SUCCESS(Status)) {
		KexLog("Could not install the process propagation hook (0x%08lx)\n", Status);
	}

	KexInstallCrashLog();

	//
	// 5. Rewrite the imports of the EXE, which is already mapped.
	//

	Status = KexRewriteImageImports(
		Peb->ImageBaseAddress,
		&Peb->ProcessParameters->ImagePathName,
		FALSE);

	if (!NT_SUCCESS(Status) && Status != STATUS_IMAGE_MACHINE_TYPE_MISMATCH) {
		KexLog("Could not rewrite the imports of the EXE (0x%08lx)\n", Status);
	}

	//
	// 6. A program started elevated by a Kex8 program: its entry has done its job.
	//

	KexElevationStarted();
}

//
// For a verifier provider, DllMain is called:
//
//   1. with DLL_PROCESS_VERIFIER and a pointer to a descriptor pointer, which
//      we must fill in;
//   2. with DLL_PROCESS_ATTACH (twice, once from the verifier machinery and
//      once as the normal attach notification).
//
STATIC BOOLEAN KxDllInitialized = FALSE;

BOOL WINAPI DllMain(
	IN		PVOID								DllBase,
	IN		ULONG								Reason,
	IN OUT	PRTL_VERIFIER_PROVIDER_DESCRIPTOR	*Descriptor)
{
	if (Reason == DLL_PROCESS_VERIFIER) {
		*Descriptor = &AVrfProviderDescriptor;

		if (!KxDllInitialized) {
			KexInitialize(DllBase);
			KxDllInitialized = TRUE;
		}
	} else if (Reason == DLL_PROCESS_ATTACH && !KxDllInitialized) {
		//
		// Not loaded as a verifier provider, e.g. as an import of an extended
		// DLL which something loaded by hand.
		//

		KexInitialize(DllBase);
		KxDllInitialized = TRUE;
	}

	return TRUE;
}
