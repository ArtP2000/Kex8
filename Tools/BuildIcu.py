# Builds ic2.dll and icudt72l.dat, the ICU of Kex8, from the ICU of Microsoft
# (the source of the ICU in Windows 10 and 11). Python 3 and Visual Studio 2019.
#
#   python BuildIcu.py <work directory> [<zip of the source>]
#
# ic2.dll takes the place of icu.dll, icuuc.dll and icuin.dll: one DLL with the
# unversioned C API, like icu.dll in Windows. Its data is one file in the Kex8
# directory instead of Windows\Globalization\ICU\icudtl.dat.
#
# The results go to "Prebuilt DLLs". The first run takes a long time, since the
# tools of ICU and its data are built; a later run reuses the data.

import glob
import os
import re
import shutil
import subprocess
import sys
import urllib.request
import zipfile

VERSION = '72.1.0.3'
URL = 'https://api.github.com/repos/microsoft/icu/zipball/v' + VERSION
DATA_NAME = 'icudt72l.dat'
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
PREBUILT = os.path.join(ROOT, 'Prebuilt DLLs')
VS = r'C:\Program Files (x86)\Microsoft Visual Studio\2019\Community'
MSBUILD = VS + r'\MSBuild\Current\Bin\MSBuild.exe'
VCVARS = VS + r'\VC\Auxiliary\Build\vcvarsall.bat'


def read(path):
    with open(path, 'rb') as file:
        return file.read().decode('utf-8', 'surrogateescape')


def write(path, text):
    with open(path, 'wb') as file:
        file.write(text.encode('utf-8', 'surrogateescape'))


def replace(path, old, new):
    text = read(path)
    crlf = '\r\n' in text
    text = text.replace('\r\n', '\n')
    assert text.count(old) == 1, (path, text.count(old), old)
    text = text.replace(old, new)
    write(path, text.replace('\n', '\r\n') if crlf else text)


def extract(work, archive):
    tree = os.path.join(work, 'src')

    if not os.path.isdir(tree):
        if archive is None:
            archive = os.path.join(work, 'icu.zip')
            request = urllib.request.Request(URL, headers={'User-Agent': 'Kex8 build'})
            with urllib.request.urlopen(request, timeout=600) as response, open(archive, 'wb') as file:
                shutil.copyfileobj(response, file)

        with zipfile.ZipFile(archive) as file:
            file.extractall(tree)

        patch(os.path.join(tree, os.listdir(tree)[0], 'icu', 'icu4c', 'source'))

    return os.path.join(tree, os.listdir(tree)[0])


def patch(source):
    # With ICU_DATA_DIR_WINDOWS the data is looked for in one place only. That place
    # is the directory above the DLL, which is the directory of Kex8.
    putil = os.path.join(source, 'common', 'putil.cpp')
    replace(putil, '''    UINT length = GetSystemWindowsDirectoryW(windowsPath, UPRV_LENGTHOF(windowsPath));
    if ((length > 0) && (length < (UPRV_LENGTHOF(windowsPath) - 1))) {
''', '''    // Kex8: the data is in the directory above Kex64 or Kex32, not under Windows.
    HMODULE self = nullptr;
    UINT length = 0;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&getIcuDataDirectoryUnderWindowsDirectory), &self)) {
        length = GetModuleFileNameW(self, windowsPath, UPRV_LENGTHOF(windowsPath));
        if (length >= UPRV_LENGTHOF(windowsPath) - 1) {
            length = 0;
        }
        for (int separators = 0; length > 0; --length) {
            if (windowsPath[length - 1] == L'\\\\' && ++separators == 2) {
                windowsPath[length] = L'\\0';
                break;
            }
        }
    }
    if ((length > 0) && (length < (UPRV_LENGTHOF(windowsPath) - 1))) {
''')
    replace(putil, 'static BOOL U_CALLCONV getIcuDataDirectoryUnderWindowsDirectory(',
            'static BOOL getIcuDataDirectoryUnderWindowsDirectory(')

    # The name of the file keeps its version: another version of ICU could not read it.
    replace(os.path.join(source, 'common', 'ucmndata.h'),
            '#  define COMMON_DATA_NAME "icudtl"', '#  define COMMON_DATA_NAME U_ICUDATA_NAME')

    # The path is UTF-8, so that the directory of Kex8 may have any name.
    replace(os.path.join(source, 'common', 'umapfile.cpp'), '''        /* open the input file */
#if U_PLATFORM_HAS_WINUWP_API == 0
''', '''        /* open the input file */
#if U_PLATFORM_HAS_WINUWP_API == 0 && !defined(ICU_DATA_DIR_WINDOWS)
''')


def build_data(source):
    found = glob.glob(os.path.join(source, 'data', 'out', '**', DATA_NAME), recursive=True)

    if not found:
        environment = dict(os.environ)
        environment.pop('NoDefaultCurrentDirectoryInExePath', None)
        subprocess.check_call([
            MSBUILD, os.path.join(source, 'allinone', 'allinone.sln'), '/t:makedata', '/m', '/v:m', '/nologo',
            '/p:Configuration=Release', '/p:Platform=x64', '/p:SkipUWP=true', '/p:PreferredToolArchitecture=x64',
        ], env=environment)
        found = glob.glob(os.path.join(source, 'data', 'out', '**', DATA_NAME), recursive=True)

    return found[0]


def exports(source):
    names = set()

    for header in glob.glob(os.path.join(source, 'common', 'unicode', '*.h')) + glob.glob(os.path.join(source, 'i18n', 'unicode', '*.h')):
        text = re.sub(r'/\*.*?\*/|//[^\n]*', ' ', read(header), flags=re.S)
        # Static methods of C++ classes have U_EXPORT2 too, but not U_CAPI.
        names.update(re.findall(r'\bU_(?:CAPI|STABLE|DRAFT|DEPRECATED|OBSOLETE|INTERNAL)\b[^;{}()]*?\bU_EXPORT2\s+([A-Za-z_]\w*)\s*\(', text))

    return names


RC = '''#include <winver.h>
VS_VERSION_INFO VERSIONINFO
 FILEVERSION 72,1,0,3
 PRODUCTVERSION 72,1,0,3
 FILEOS VOS_NT_WINDOWS32
 FILETYPE VFT_DLL
BEGIN
  BLOCK "StringFileInfo"
  BEGIN
    BLOCK "040904B0"
    BEGIN
      VALUE "FileDescription", "ICU for Kex8 (MS-ICU %s)"
      VALUE "FileVersion", "%s"
      VALUE "ProductName", "International Components for Unicode"
      VALUE "OriginalFilename", "ic2.dll"
      VALUE "LegalCopyright", "Copyright (C) 2016 and later: Unicode, Inc. and others. Copyright (c) Microsoft Corporation."
    END
  END
  BLOCK "VarFileInfo"
  BEGIN
    VALUE "Translation", 0x0409, 1200
  END
END
''' % (VERSION, VERSION)

DEFINES = [
    'WIN32', '_WINDOWS', 'NDEBUG', 'UNICODE', '_UNICODE', '_WIN32_WINNT=0x0603', 'WINVER=0x0603',
    '_CRT_SECURE_NO_DEPRECATE', 'U_STATIC_IMPLEMENTATION', 'U_COMMON_IMPLEMENTATION', 'U_I18N_IMPLEMENTATION',
    'U_DISABLE_RENAMING=1', 'U_PLATFORM_USES_ONLY_WIN32_API=1', 'U_ATTRIBUTE_DEPRECATED=',
]
FLAGS = '/nologo /c /MP /O2 /Gy /GF /GS /W0 /EHsc /MT /utf-8 /std:c++17 /Zc:inline /Zc:__cplusplus'


def run_in_vs(architecture, directory, commands):
    script = os.path.join(directory, 'run.bat')

    with open(script, 'w', encoding='ascii') as file:
        file.write('@echo off\r\ncall "%s" %s >nul || exit /b 1\r\ncd /d "%s"\r\n' % (VCVARS, architecture, directory))

        for command in commands:
            file.write(command + ' || exit /b 1\r\n')

    return subprocess.run(['cmd', '/c', script], capture_output=True, text=True, errors='replace')


def build_dll(source, work, machine, vs_architecture, names):
    directory = os.path.join(work, 'dll-' + machine)
    shutil.rmtree(directory, ignore_errors=True)

    defines = ' '.join('/D%s' % define for define in DEFINES)
    include = '/I"%s" /I"%s"' % (os.path.join(source, 'common'), os.path.join(source, 'i18n'))
    data_define = '/DICU_DATA_DIR_WINDOWS="\\"\\""'
    commands = []

    for library in ('common', 'i18n'):
        objects = os.path.join(directory, library)
        os.makedirs(objects)
        files = glob.glob(os.path.join(source, library, '*.cpp')) + glob.glob(os.path.join(source, library, '*.c'))

        with open(os.path.join(directory, library + '.rsp'), 'w', encoding='utf-8') as file:
            file.write('%s %s %s %s /Fo"%s\\\\"\n' % (FLAGS, defines, data_define, include, objects))
            file.write('\n'.join('"%s"' % name for name in files))

        commands.append('cl @%s.rsp' % library)

    write(os.path.join(directory, 'ic2.rc'), RC)
    commands.append('rc /nologo /fo ic2.res ic2.rc')
    result = run_in_vs(vs_architecture, directory, commands)

    if result.returncode != 0:
        sys.exit(result.stdout[-6000:] + result.stderr[-2000:])

    objects = glob.glob(os.path.join(directory, 'common', '*.obj')) + glob.glob(os.path.join(directory, 'i18n', '*.obj'))

    with open(os.path.join(directory, 'link.rsp'), 'w', encoding='utf-8') as file:
        file.write('\n'.join('"%s"' % name for name in objects))

    exported = set(names)
    options = '/NOLOGO /DLL /RELEASE /OPT:REF /OPT:ICF /SUBSYSTEM:WINDOWS,6.03 /DEF:ic2.def /OUT:ic2.dll /DEFAULTLIB:advapi32.lib'

    # Some declarations have no definition in this configuration.
    for attempt in range(6):
        write(os.path.join(directory, 'ic2.def'), 'LIBRARY ic2\nEXPORTS\n' + '\n'.join('\t' + name for name in sorted(exported)) + '\n')
        result = run_in_vs(vs_architecture, directory, ['link %s @link.rsp ic2.res' % options])
        output = result.stdout + result.stderr

        if result.returncode == 0:
            break

        missing = set(re.findall(r'LNK2001: unresolved external symbol _?([A-Za-z_]\w*)', output))

        if not missing & exported:
            sys.exit(output[-6000:])

        print('%s: %d declarations without a definition: %s' % (machine, len(missing & exported), sorted(missing & exported)[:12]))
        exported -= missing
    else:
        sys.exit('The DLL could not be linked.')

    print('%s: ic2.dll with %d exports, %d bytes' % (machine, len(exported), os.path.getsize(os.path.join(directory, 'ic2.dll'))))
    return os.path.join(directory, 'ic2.dll')


def main():
    work = os.path.abspath(sys.argv[1])
    os.makedirs(work, exist_ok=True)

    tree = extract(work, sys.argv[2] if len(sys.argv) > 2 else None)
    source = os.path.join(tree, 'icu', 'icu4c', 'source')
    data = build_data(source)
    print('data: %s, %d bytes' % (data, os.path.getsize(data)))

    if '--data-only' in sys.argv:
        return

    names = exports(source)
    print('names in the public headers:', len(names))
    built = [
        (build_dll(source, work, 'x64', 'x64', names), 'x64'),
        (build_dll(source, work, 'x86', 'x64_x86', names), 'x86'),
    ]

    for dll, architecture in built:
        shutil.copy2(dll, os.path.join(PREBUILT, architecture, 'ic2.dll'))

    shutil.copy2(data, os.path.join(PREBUILT, DATA_NAME))
    shutil.copy2(os.path.join(tree, 'LICENSE'), os.path.join(PREBUILT, 'ICU-LICENSE.txt'))


if __name__ == '__main__':
    main()
