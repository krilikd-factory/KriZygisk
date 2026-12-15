"""ota_system over a fake full OTA (stored payload.bin: REPLACE_XZ, REPLACE_BZ, REPLACE, ZERO, a
gap between operations, Zip64-free ZIP), served from memory through HEAD and Range requests;
then a wrong manifest hash; then the native checks (linker/atexit symbol sets, PLT imports of a
small library built with cc when one is there). No network."""
import bz2, hashlib, importlib.util, io, lzma, os, shutil, subprocess, sys, tempfile, urllib.request, zipfile

here = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location('sysimg_sigs', os.path.join(here, '..', 'sysimg_sigs.py'))
s = importlib.util.module_from_spec(spec)
spec.loader.exec_module(s)


def varint(v):
    out = b''
    while True:
        b, v = v & 0x7f, v >> 7
        out += bytes([b | (0x80 if v else 0)])
        if not v:
            return out


def fld(n, v):
    if isinstance(v, int):
        return varint(n << 3) + varint(v)
    return varint(n << 3 | 2) + varint(len(v)) + v


BS = 4096
blocks = [os.urandom(BS), bytes(range(256)) * 16, os.urandom(BS) * 2, bytes(BS)]
image = blocks[0] + blocks[1] + blocks[2] + blocks[3]  # 5 blocks: 0 | 1 | 2-3 | 4 (zero)
datas = [lzma.compress(blocks[0]), bz2.compress(blocks[1]), blocks[2]]
blob, offs = b'', []
for d in datas:
    blob += b'GAP!' * 3  # bytes no operation points at
    offs.append(len(blob))
    blob += d


def op(t, off, n, start, count):
    return fld(1, t) + (fld(2, off) + fld(3, n) if n else b'') + fld(6, fld(1, start) + fld(2, count))


def manifest(digest):
    part = (fld(1, b'system') + fld(7, fld(1, len(image)) + fld(2, digest))
            + fld(8, op(1, offs[1], len(datas[1]), 1, 1))   # out of order on purpose
            + fld(8, op(8, offs[0], len(datas[0]), 0, 1))
            + fld(8, op(0, offs[2], len(datas[2]), 2, 2))
            + fld(8, op(6, 0, 0, 4, 1)))
    other = fld(1, b'vendor') + fld(8, op(0, 0, 4, 0, 1))
    return fld(3, BS) + fld(13, other) + fld(13, part)


def ota(digest):
    man = manifest(digest)
    payload = b'CrAU' + (2).to_bytes(8, 'big') + len(man).to_bytes(8, 'big') + (0).to_bytes(4, 'big') + man + blob
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, 'w') as z:
        z.writestr('META-INF/com/android/metadata', b'x' * 300, zipfile.ZIP_DEFLATED)
        z.writestr(zipfile.ZipInfo('payload.bin'), payload, zipfile.ZIP_STORED)
        z.writestr('care_map.pb', b'y' * 50, zipfile.ZIP_DEFLATED)
    return buf.getvalue()


class Resp(io.BytesIO):
    def __init__(self, data, length=None):
        super().__init__(data)
        self.headers = {'Content-Length': str(length if length is not None else len(data))}

    def read(self, n=-1):  # short reads with a size, like a socket; all without one
        return super().read(min(n, 3000)) if n and n > 0 else super().read()

    def __enter__(self):
        return self

    def __exit__(self, *a):
        return False


def serve(z):
    def urlopen(req, timeout=None):
        if req.get_method() == 'HEAD':
            return Resp(b'', len(z))
        lo, hi = map(int, req.headers['Range'].split('=')[1].split('-'))
        return Resp(z[lo:hi + 1])
    urllib.request.urlopen = urlopen


fails = 0
tmp = tempfile.mkdtemp()
try:
    out = os.path.join(tmp, 'system.img')
    serve(ota(hashlib.sha256(image).digest()))
    size, digest, got = s.ota_system('https://x/shiba_beta-ota-dp21.1-0.zip', out)
    data = open(out, 'rb').read()
    if data != image or size != len(image) or got != sum(map(len, datas)):
        print('FAIL ota_system: image differs (%d/%d bytes, %d downloaded)' % (len(data), len(image), got))
        fails += 1
    serve(ota(bytes(32)))
    try:
        s.ota_system('https://x/y.zip', out)
        print('FAIL ota_system: a wrong manifest hash was accepted')
        fails += 1
    except SystemExit as e:
        if 'nothing read' not in str(e):
            print('FAIL ota_system: wrong error %s' % e)
            fails += 1

    linker = {'__dl__ZN18ProtectedDataGuardC2Ev', '__dl__ZN18ProtectedDataGuardD2Ev',
              '__dl__ZL6somain.llvm.123', '__dl__ZL8solinker.llvm.123',
              '__dl__ZL11soinfo_freeP6soinfo.llvm.9', '__dl__ZL13soinfo_unloadP6soinfo'}
    checks = [
        (s.check_linker(linker), []),
        (s.check_linker(linker - {'__dl__ZL8solinker.llvm.123'} | {'__dl__ZL6solist.llvm.123'}), []),
        (s.check_linker(linker - {'__dl__ZL8solinker.llvm.123'} | {'__dl__ZL8solinker.llvm.999'}), ['solinker/solist.llvm.123']),
        (s.check_linker(linker - {'__dl__ZL6somain.llvm.123'}), ['somain']),
        # 17 QPR3 / 18: no destructor, rebuilt from ref_count_ + protect_data; neither: missing
        (s.check_linker(linker - {'__dl__ZN18ProtectedDataGuardD2Ev'} | {'__dl__ZN18ProtectedDataGuard10ref_count_E',
                                                                       '__dl__ZN18ProtectedDataGuard12protect_dataEi'}), []),
        (s.check_linker(linker - {'__dl__ZN18ProtectedDataGuardD2Ev'} | {'__dl__ZN18ProtectedDataGuard10ref_count_E'}),
         ['ProtectedDataGuard dtor (or ref_count_ + protect_data)']),
        (s.check_atexit({'_ZL7g_array.0', '_ZL13g_atexit_lock.llvm.5'}), []),
        (s.check_atexit({'_ZL7g_array'}), ['_ZL13g_atexit_lock']),
    ]
    for i, (got_, want) in enumerate(checks):
        if got_ != want:
            print('FAIL symbol check %d: %s, expected %s' % (i, got_, want))
            fails += 1

    cc = shutil.which('cc') or shutil.which('gcc') or shutil.which('clang')
    if cc and shutil.which('readelf'):
        src = os.path.join(tmp, 'l.c')
        open(src, 'w').write('#include <string.h>\n#include <unistd.h>\n'
                             'char *f(const char *s) { fork(); return strdup(s); }\n')
        lib = os.path.join(tmp, 'libandroid_runtime.so')
        subprocess.run([cc, '-shared', '-fPIC', '-O0', '-o', lib, src], check=True)
        imp = s.plt_imports(lib)
        if not {'fork', 'strdup'} <= imp or 'unshare' in imp:
            print('FAIL plt_imports: %s' % sorted(imp))
            fails += 1
        if 'f' not in s.elf_symbols(lib):
            print('FAIL elf_symbols: no f')
            fails += 1
    else:
        print('ota_test: no cc/readelf, PLT check skipped')
finally:
    shutil.rmtree(tmp, ignore_errors=True)

if fails:
    sys.exit(1)
print('ota_test: ok')
