"""Generate forwards.c of a Kex8 extended DLL.

An extended DLL exports:
  - the functions it implements itself (listed in its .def file), and
  - a forwarder for every other export of the original Windows 8.1 DLL.

The forwarders are emitted as
    #pragma comment(linker, "/export:Name=target.Name,@Ordinal")
    #pragma comment(linker, "/export:__OrdinalFunctionN=target.#N,@N,NONAME")
because the Visual Studio 2019 linker rejects forwarders written in .def
files (LNK2001 unresolved external symbol).

KxDll rewrites only the DLL name of an import, so an import by ordinal is
resolved against the extended DLL with the ordinal of the original DLL. That is
why every forwarder keeps its original ordinal, and why exports without a name
are forwarded too.

The list of implemented functions is read from a text file (one name per
line, '#' starts a comment); those names are not forwarded. An implemented
function which also exists in the original DLL is a replacement: it has to be
called Ext_<name>, and is exported here with the ordinal of the original.

A second DLL can be given. Its named exports which the first DLL does not have
are forwarded to it as well, without a fixed ordinal. KxBase uses this for
kernelbase: API sets which Windows 8.1 does not have are redirected to KxBase,
and many functions of those API sets are not exported by kernel32.

usage:
  python GenForwarders.py <x64 dll> <x86 dll> <forward target>
                          <implemented.txt> <output .c>
                          [<x64 dll> <x86 dll> <second forward target>] [noordinals]

example (on Windows 8.1 x64):
  python GenForwarders.py C:\\Windows\\System32\\kernel32.dll ^
                          C:\\Windows\\SysWOW64\\kernel32.dll kernel32 ^
                          KxBase\\implemented.txt KxBase\\forwards.c
"""
import struct
import sys


def read_exports(path):
    """Return (machine, [(ordinal, name or None), ...])."""
    data = open(path, 'rb').read()
    pe = struct.unpack_from('<I', data, 0x3C)[0]
    if data[pe:pe + 4] != b'PE\0\0':
        raise ValueError('%s is not a PE file' % path)

    machine, nsections = struct.unpack_from('<HH', data, pe + 4)
    optsize = struct.unpack_from('<H', data, pe + 20)[0]
    opt = pe + 24
    magic = struct.unpack_from('<H', data, opt)[0]
    datadir = opt + (112 if magic == 0x20B else 96)
    export_rva = struct.unpack_from('<I', data, datadir)[0]

    sections = []
    for i in range(nsections):
        s = opt + optsize + i * 40
        vsize, va, rawsize, raw = struct.unpack_from('<IIII', data, s + 8)
        sections.append((va, max(vsize, rawsize), raw))

    def offset(rva):
        for va, size, raw in sections:
            if va <= rva < va + size:
                return rva - va + raw
        raise ValueError('RVA %#x is not in any section' % rva)

    e = offset(export_rva)
    base, nfunctions, nnames, functions_rva, names_rva, ordinals_rva = \
        struct.unpack_from('<IIIIII', data, e + 16)

    exports = []
    named = set()
    for i in range(nnames):
        name_rva = struct.unpack_from('<I', data, offset(names_rva) + 4 * i)[0]
        index = struct.unpack_from('<H', data, offset(ordinals_rva) + 2 * i)[0]
        o = offset(name_rva)
        exports.append((base + index, data[o:data.index(b'\0', o)].decode('ascii')))
        named.add(index)

    # Slots with a zero RVA are unused ordinals.
    for index in range(nfunctions):
        rva = struct.unpack_from('<I', data, offset(functions_rva) + 4 * index)[0]
        if rva != 0 and index not in named:
            exports.append((base + index, None))

    return machine, exports


def main():
    if len(sys.argv) not in (6, 7, 9, 10):
        sys.exit(__doc__)

    dll64, dll32, target, implemented_path, output = sys.argv[1:6]
    # "noordinals" as the 7th argument emits forwarders without ordinals. It is
    # used for d3d11 (imported by name) in KxDx, where the ordinals 1-43 of the
    # d3d11 forwarders would clash with the d2d1 ordinals 1-12 of kxdx.def.
    noordinals = sys.argv[-1] == 'noordinals' and len(sys.argv) in (7, 10)
    extra64, extra32, extra_target = sys.argv[6:9] if len(sys.argv) >= 9 else (None, None, None)

    implemented = set()
    for line in open(implemented_path, encoding='utf-8'):
        line = line.split('#', 1)[0].strip()
        if line:
            implemented.add(line)

    machine64, exports64 = read_exports(dll64)
    machine32, exports32 = read_exports(dll32)

    if machine64 != 0x8664 or machine32 != 0x14C:
        sys.exit('expected an x64 and an x86 DLL')

    def exported_name(name, x86):
        # The x86 linker treats the exported name as a C symbol and removes one
        # leading underscore from it.
        return '_' + name if x86 and name and name[0] == '_' else name

    def extra_block(exports, extra_dll, x86):
        if extra_dll is None:
            return []
        known = {name for _, name in exports}
        lines = []
        for _, name in read_exports(extra_dll)[1]:
            if name is not None and name not in known and name not in implemented:
                lines.append('#pragma comment(linker, "/export:%s=%s.%s")'
                             % (exported_name(name, x86), extra_target, name))
        return lines

    def block(exports, x86):
        lines = []
        used = set()
        for ordinal, name in exports:
            exported = exported_name(name, x86)

            if name in implemented:
                if noordinals:
                    lines.append('#pragma comment(linker, "/export:%s=Ext_%s")' % (exported, name))
                else:
                    # A replacement of a function of the original DLL. A .def file
                    # could not give it the ordinal of the original.
                    lines.append('#pragma comment(linker, "/export:%s=Ext_%s,@%d")' % (exported, name, ordinal))
            elif name is None:
                if noordinals:
                    continue
                lines.append('#pragma comment(linker, "/export:__OrdinalFunction%d=%s.#%d,@%d,NONAME")'
                             % (ordinal, target, ordinal, ordinal))
            elif noordinals or ordinal in used:
                # A second name of the same function: an ordinal can be given
                # to only one of them.
                lines.append('#pragma comment(linker, "/export:%s=%s.%s")' % (exported, target, name))
            else:
                lines.append('#pragma comment(linker, "/export:%s=%s.%s,@%d")' % (exported, target, name, ordinal))
            used.add(ordinal)
        return lines

    lines64 = block(exports64, False) + extra_block(exports64, extra64, False)
    lines32 = block(exports32, True) + extra_block(exports32, extra32, True)

    with open(output, 'w', encoding='ascii', newline='\r\n') as f:
        f.write('//\n')
        f.write('// Generated by Tools\\GenForwarders.py - do not edit by hand.\n')
        f.write('//\n')
        f.write('// Forwarders for every export of the Windows 8.1 %s.dll which is not\n' % target)
        f.write('// implemented by this DLL (see implemented.txt).\n')
        f.write('//\n')
        f.write('//   x64: %s (%d exports, %d forwarded)\n' % (dll64, len(exports64), len(lines64)))
        f.write('//   x86: %s (%d exports, %d forwarded)\n' % (dll32, len(exports32), len(lines32)))
        f.write('//\n\n')
        f.write('#ifdef _M_X64\n\n')
        f.write('\n'.join(lines64))
        f.write('\n\n#else\n\n')
        f.write('\n'.join(lines32))
        f.write('\n\n#endif\n')

    print('%s: x64 %d forwarded, x86 %d forwarded, %d implemented'
          % (output, len(lines64), len(lines32), len(implemented)))


if __name__ == '__main__':
    main()
