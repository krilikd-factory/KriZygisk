#!/usr/bin/env python3
"""16 KB page readiness of the module's own ELF files (Android 15+ devices may run a 16 KB page
kernel; Android 17 keeps that option). On such a kernel bionic and the kernel's ELF loader can
only map a PT_LOAD segment whose alignment is a multiple of the page size and whose file offset
and address agree modulo it. NDK 27 links with 4 KB alignment unless told otherwise.

For arm64-v8a and x86_64 (the ABIs with 16 KB page kernels) every PT_LOAD must have
p_align >= 16384 and p_offset % 16384 == p_vaddr % 16384. 32-bit ABIs and riscv64 run 4 KB
pages; they are only checked for internal consistency (p_align a power of two >= 4096 and
offset/address congruent modulo p_align).

usage: check.py <module ZIP | directory with lib/<abi>/*.so and bin/<abi>/*>"""
import io, os, struct, sys, zipfile

PAGE16 = 16384
SIXTEEN_K_ABIS = ('arm64-v8a', 'x86_64')

def loads(data):
    if data[:4] != b'\x7fELF':
        return None
    cls, end = data[4], data[5]
    e = '<' if end == 1 else '>'
    if cls == 2:
        phoff, = struct.unpack_from(e + 'Q', data, 0x20); phentsize, phnum = struct.unpack_from(e + 'HH', data, 0x36)
    else:
        phoff, = struct.unpack_from(e + 'I', data, 0x1c); phentsize, phnum = struct.unpack_from(e + 'HH', data, 0x2a)
    out = []
    for i in range(phnum):
        o = phoff + i * phentsize
        if cls == 2:
            p_type, _flags, p_offset, p_vaddr, _pa, _fs, _ms, p_align = struct.unpack_from(e + 'IIQQQQQQ', data, o)
        else:
            p_type, p_offset, p_vaddr, _pa, _fs, _ms, _flags, p_align = struct.unpack_from(e + 'IIIIIIII', data, o)
        if p_type == 1:
            out.append((p_offset, p_vaddr, p_align))
    return out

def entries(src):
    if os.path.isdir(src):
        for root, _d, files in os.walk(src):
            for f in files:
                p = os.path.join(root, f)
                yield os.path.relpath(p, src), open(p, 'rb').read()
    else:
        z = zipfile.ZipFile(src)
        for n in z.namelist():
            if not n.endswith('/'):
                yield n, z.read(n)

bad, seen = [], {}
for name, data in entries(sys.argv[1]):
    parts = name.split('/')
    if len(parts) < 3 or parts[0] not in ('lib', 'bin') or name.endswith('.sha256'):
        continue
    abi = parts[1]
    segs = loads(data)
    if segs is None:
        continue
    seen[abi] = seen.get(abi, 0) + 1
    need = PAGE16 if abi in SIXTEEN_K_ABIS else 4096
    for off, vaddr, align in segs:
        if align < need or align & (align - 1):
            bad.append(f'{name}: PT_LOAD p_align {align:#x} < {need:#x}')
        elif (off - vaddr) % max(need, 1) or (off - vaddr) % align:
            bad.append(f'{name}: PT_LOAD offset {off:#x} / vaddr {vaddr:#x} not congruent modulo {align:#x}')
missing = [a for a in SIXTEEN_K_ABIS if not seen.get(a)]
for m in missing:
    bad.append(f'no ELF found for {m}')
for b in bad:
    print('FAIL ' + b)
print(('elf_pages: %d problem(s)' % len(bad)) if bad else 'elf_pages: all PT_LOAD segments ready (16 KB on arm64-v8a/x86_64): ' + ', '.join(f'{k} {v}' for k, v in sorted(seen.items())))
sys.exit(1 if bad else 0)
