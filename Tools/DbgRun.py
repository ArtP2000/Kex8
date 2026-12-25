"""Run a program under a minimal debugger and print its debug output.

KxDll logs through DbgPrintEx. When a user-mode debugger is attached, that
output arrives as OUTPUT_DEBUG_STRING events, so this script shows the Kex8 log
without DebugView. Works for x64 and WOW64 (x86) programs when run with a
64-bit Python.

usage: python DbgRun.py [--modules] <program.exe> [arguments...]

--modules  also print every module (DLL) that gets loaded, with its full path.
           For a WOW64 program this includes the 64-bit modules (wow64*.dll).

The program's own console output goes to the same console. The exit code of the
program is printed at the end.
"""
import ctypes
import ctypes.wintypes as wt
import struct
import sys

kernel32 = ctypes.WinDLL('kernel32', use_last_error=True)

DEBUG_ONLY_THIS_PROCESS = 0x00000002
INFINITE = 0xFFFFFFFF
DBG_CONTINUE = 0x00010002
DBG_EXCEPTION_NOT_HANDLED = 0x80010001

EXCEPTION_DEBUG_EVENT = 1
CREATE_PROCESS_DEBUG_EVENT = 3
EXIT_PROCESS_DEBUG_EVENT = 5
LOAD_DLL_DEBUG_EVENT = 6
OUTPUT_DEBUG_STRING_EVENT = 8

EXCEPTION_BREAKPOINT = 0x80000003
STATUS_WX86_BREAKPOINT = 0x4000001F


class STARTUPINFO(ctypes.Structure):
    _fields_ = [('cb', wt.DWORD), ('lpReserved', wt.LPWSTR), ('lpDesktop', wt.LPWSTR),
                ('lpTitle', wt.LPWSTR), ('dwX', wt.DWORD), ('dwY', wt.DWORD),
                ('dwXSize', wt.DWORD), ('dwYSize', wt.DWORD), ('dwXCountChars', wt.DWORD),
                ('dwYCountChars', wt.DWORD), ('dwFillAttribute', wt.DWORD), ('dwFlags', wt.DWORD),
                ('wShowWindow', wt.WORD), ('cbReserved2', wt.WORD), ('lpReserved2', ctypes.c_void_p),
                ('hStdInput', wt.HANDLE), ('hStdOutput', wt.HANDLE), ('hStdError', wt.HANDLE)]


class PROCESS_INFORMATION(ctypes.Structure):
    _fields_ = [('hProcess', wt.HANDLE), ('hThread', wt.HANDLE),
                ('dwProcessId', wt.DWORD), ('dwThreadId', wt.DWORD)]


def main():
    args = sys.argv[1:]
    show_modules = False

    if args and args[0] == '--modules':
        show_modules = True
        args = args[1:]

    if not args:
        sys.exit(__doc__)

    command_line = ' '.join('"%s"' % a if ' ' in a else a for a in args)
    si = STARTUPINFO()
    si.cb = ctypes.sizeof(si)
    pi = PROCESS_INFORMATION()

    if not kernel32.CreateProcessW(None, ctypes.create_unicode_buffer(command_line), None, None,
                                   False, DEBUG_ONLY_THIS_PROCESS, None, None,
                                   ctypes.byref(si), ctypes.byref(pi)):
        sys.exit('CreateProcess failed: %d' % ctypes.get_last_error())

    event = ctypes.create_string_buffer(512)
    union = 16 if ctypes.sizeof(ctypes.c_void_p) == 8 else 12
    process = pi.hProcess
    exit_code = None

    while True:
        if not kernel32.WaitForDebugEvent(event, INFINITE):
            sys.exit('WaitForDebugEvent failed: %d' % ctypes.get_last_error())

        code, pid, tid = struct.unpack_from('<III', event.raw, 0)
        status = DBG_CONTINUE

        if code == OUTPUT_DEBUG_STRING_EVENT:
            address = struct.unpack_from('<Q', event.raw, union)[0]
            unicode, length = struct.unpack_from('<HH', event.raw, union + 8)
            size = length * (2 if unicode else 1)
            buf = ctypes.create_string_buffer(size)
            read = ctypes.c_size_t()
            if kernel32.ReadProcessMemory(process, ctypes.c_void_p(address), buf, size, ctypes.byref(read)):
                text = buf.raw[:read.value].decode('utf-16le' if unicode else 'mbcs', 'replace')
                sys.stdout.write('[dbg] ' + text.rstrip('\0'))
                if not text.endswith('\n'):
                    sys.stdout.write('\n')
                sys.stdout.flush()
        elif code == EXCEPTION_DEBUG_EVENT:
            exception_code = struct.unpack_from('<I', event.raw, union)[0]
            if exception_code not in (EXCEPTION_BREAKPOINT, STATUS_WX86_BREAKPOINT):
                status = DBG_EXCEPTION_NOT_HANDLED
        elif code in (CREATE_PROCESS_DEBUG_EVENT, LOAD_DLL_DEBUG_EVENT):
            file_handle = struct.unpack_from('<Q', event.raw, union)[0]
            if file_handle:
                if show_modules and code == LOAD_DLL_DEBUG_EVENT:
                    name = ctypes.create_unicode_buffer(1024)
                    if kernel32.GetFinalPathNameByHandleW(wt.HANDLE(file_handle), name, 1024, 0):
                        print('[dbg] load %s' % name.value.replace('\\\\?\\', ''))
                kernel32.CloseHandle(wt.HANDLE(file_handle))
        elif code == EXIT_PROCESS_DEBUG_EVENT:
            exit_code = struct.unpack_from('<I', event.raw, union)[0]

        kernel32.ContinueDebugEvent(pid, tid, status)

        if exit_code is not None:
            break

    kernel32.CloseHandle(pi.hThread)
    kernel32.CloseHandle(pi.hProcess)
    print('[dbg] exit code 0x%08X' % exit_code)
    sys.exit(0 if exit_code == 0 else 1)


if __name__ == '__main__':
    main()
