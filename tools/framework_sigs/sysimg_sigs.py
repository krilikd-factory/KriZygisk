#!/usr/bin/env python3
"""K10: Zygote's three native JNI signatures, read from a public Android emulator system image.

The image comes from Google's public SDK repository (dl.google.com, the same packages sdkmanager
and the emulator e2e job use), nothing else. The ZIP is streamed and not stored: system.img is
inflated on the fly and only its system partition is written to a temporary file (found through
the GPT and the dynamic-partition metadata of "super" when the image has them, as emulator
images from Android 10 on do). The whole download must match the size and SHA-1 that the
repository XML gives before anything is read from that file; then debugfs (e2fsprogs) copies
framework.jar out of the ext4 filesystem and dexdump (Android SDK build-tools) reads the three
natives of com.android.internal.os.Zygote. They are printed the way
loader/test/jni_sigs_host/platforms.txt lists them.

    sysimg_sigs.py --list [--tag google_apis] [--abi x86_64]       packages on offer
    sysimg_sigs.py 37.0 [--tag google_apis] [--abi x86_64]         signatures of android-37.0
    sysimg_sigs.py --dex FILE                                      signatures from a dex or jar
    ... --known loader/test/jni_sigs_host/platforms.txt            exit 3 on a signature it lacks

Disk: the system partition (about 1.3 GB for Android 17) in $TMPDIR, deleted at the end. Needs
debugfs, and dexdump from $DEXDUMP or the newest build-tools under $ANDROID_HOME. Output lines:
    <label>|0|<method>|<JNI signature>|
(no parameter names: the dex does not keep them). Add a line to platforms.txt only from a run
that printed it, and say in the commit which image it came from.
"""
import argparse
import bz2
import glob
import hashlib
import lzma
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import urllib.request
import zlib

REPO = 'https://dl.google.com/android/repository/sys-img/%s/sys-img2-3.xml'
BASE = 'https://dl.google.com/android/repository/sys-img/%s/'
METHODS = ('nativeForkAndSpecialize', 'nativeSpecializeAppProcess', 'nativeForkSystemServer')


def repo_dir(tag):
    """16 KB page images (google_apis_ps16k, ...) are listed in, and served from, their base
    tag's directory: sys-img/google_apis_ps16k/ does not exist."""
    return tag[:-len('_ps16k')] if tag.endswith('_ps16k') else tag


def packages(tag, abi):
    xml = urllib.request.urlopen(REPO % repo_dir(tag), timeout=60).read().decode()
    out = []
    for m in re.finditer(r'<remotePackage path="system-images;android-([^;"]+);%s;%s">(.*?)</remotePackage>'
                         % (re.escape(tag), re.escape(abi)), xml, re.S):
        a = re.search(r'<archive>.*?<size>(\d+)</size>.*?<checksum type="sha1">([0-9a-f]{40})</checksum>'
                      r'.*?<url>([^<]+)</url>', m.group(2), re.S)
        if a and '/' not in a.group(3):
            out.append((m.group(1), int(a.group(1)), a.group(2), BASE % repo_dir(tag) + a.group(3)))
    return out


def system_extents(head):
    """[(offset, length)] of the system partition inside system.img, from its first bytes:
    GPT -> "super" -> LP metadata -> "system"/"system_a", or a GPT "system" partition, or the
    whole image when it is a bare filesystem. None when the head does not say yet."""
    if head[512:520] != b'EFI PART':
        return [(0, None)]
    lba, n, esz = struct.unpack_from('<QII', head, 512 + 72)
    parts = {}
    for i in range(n):
        e = head[lba * 512 + i * esz:lba * 512 + (i + 1) * esz]
        if len(e) < esz:
            return None
        if e[:16] != bytes(16):
            first, last = struct.unpack_from('<QQ', e, 32)
            parts[e[56:128].decode('utf-16le').rstrip('\0')] = (first * 512, (last - first + 1) * 512)
    for name in ('system', 'system_a'):
        if name in parts:
            return [parts[name]]
    if 'super' not in parts:
        raise SystemExit('GPT without system or super: %s' % sorted(parts))
    base = parts['super'][0]
    if len(head) < base + 12288 + 65536:
        return None
    if struct.unpack_from('<I', head, base + 4096)[0] != 0x616c4467:
        raise SystemExit('super: no dynamic-partition geometry')
    mh = head[base + 12288:]
    if struct.unpack_from('<I', mh, 0)[0] != 0x414c5030:
        raise SystemExit('super: no dynamic-partition metadata header')
    hsize = struct.unpack_from('<I', mh, 8)[0]
    pd = struct.unpack_from('<III', mh, 80)
    ed = struct.unpack_from('<III', mh, 92)
    tables = mh[hsize:]
    extents = [struct.unpack_from('<QIQI', tables, ed[0] + i * ed[2]) for i in range(ed[1])]
    for i in range(pd[1]):
        e = tables[pd[0] + i * pd[2]:pd[0] + (i + 1) * pd[2]]
        if e[:36].rstrip(b'\0').decode() in ('system', 'system_a'):
            first, count = struct.unpack_from('<II', e, 40)
            out = []
            for num, kind, target, _ in extents[first:first + count]:
                if kind != 0:  # LP_TARGET_TYPE_LINEAR
                    raise SystemExit('super: system has a non-linear extent')
                out.append((base + target * 512, num * 512))
            return out
    raise SystemExit('super: no system partition')


class PartitionSink:
    """Writes the system partition's bytes of the inflated system.img stream to a file."""

    def __init__(self, path):
        self.f = open(path, 'wb')
        self.pos = 0
        self.head = bytearray()
        self.extents = None
        self.size = 0

    def feed(self, data):
        if self.extents is None:
            self.head += data
            if len(self.head) < (16 << 20):
                return
            data, self.head = bytes(self.head), None
            self.extents = system_extents(data)
            if self.extents is None:
                raise SystemExit('system.img: partition tables not found in its first 16 MiB')
            self.pos = 0
        end = self.pos + len(data)
        at = 0  # partition-relative write position
        for off, length in self.extents:
            hi = end if length is None else min(end, off + length)
            lo = max(self.pos, off)
            if lo < hi:  # zero runs are left as holes: the file stays sparse
                piece = memoryview(data)[lo - self.pos:hi - self.pos]
                for i in range(0, len(piece), 1 << 16):
                    block = piece[i:i + (1 << 16)]
                    if block.tobytes().count(0) != len(block):
                        self.f.seek(at + lo - off + i)
                        self.f.write(block)
                self.size = max(self.size, at + hi - off)
            at += (length or 0)
        self.pos = end

    def close(self):
        if self.extents is None and self.head:
            data, self.head = bytes(self.head), None
            self.extents = system_extents(data) or [(0, None)]
            self.pos = 0
            self.feed(data)
        self.f.truncate(self.size)
        self.f.close()


def stream_image(url, sha1, size, sink):
    """Streams the ZIP at url, giving system.img's bytes to sink; checks size and SHA-1."""
    req = urllib.request.urlopen(url, timeout=120)
    digest = hashlib.sha1()
    pending = bytearray()
    state = {'eof': False, 'got': 0, 'seen': False}

    def fill(n):
        while len(pending) < n and not state['eof']:
            chunk = req.read(1 << 20)
            if not chunk:
                state['eof'] = True
                break
            digest.update(chunk)
            state['got'] += len(chunk)
            pending.extend(chunk)

    def read(n):
        fill(n)
        out = bytes(pending[:n])
        del pending[:n]
        return out

    def skip(n):
        while n > 0:
            got = len(read(min(n, 1 << 24)))
            if not got:
                raise SystemExit('the download ended early')
            n -= got

    while True:
        head = read(30)
        if len(head) < 30 or head[:4] != b'PK\x03\x04':
            break  # the central directory: no more members
        flags, method = struct.unpack_from('<HH', head, 6)
        csize, usize, nlen, xlen = struct.unpack_from('<IIHH', head, 18)
        name = read(nlen).decode('utf-8', 'replace')
        extra = read(xlen)
        i = 0
        while i + 4 <= len(extra):  # Zip64: the real sizes of a member over 4 GiB
            hid, hlen = struct.unpack_from('<HH', extra, i)
            if hid == 1:
                vals, j = [], i + 4
                while j + 8 <= i + 4 + hlen:
                    vals.append(struct.unpack_from('<Q', extra, j)[0])
                    j += 8
                if usize == 0xFFFFFFFF and vals:
                    usize = vals.pop(0)
                if csize == 0xFFFFFFFF and vals:
                    csize = vals.pop(0)
            i += 4 + hlen
        want = name.rsplit('/', 1)[-1] == 'system.img' and not state['seen']
        state['seen'] |= want
        if method == 8 and (want or flags & 8):
            inflate = zlib.decompressobj(-15)
            tail = b''
            while not inflate.eof:
                if not tail:
                    tail = read(1 << 20)
                    if not tail:
                        raise SystemExit('%s: the download ended inside it' % name)
                out = inflate.decompress(tail, 1 << 22)
                tail = inflate.unconsumed_tail
                if want:
                    sink.feed(out)
            # At the end of the stream the rest of the input is unused_data alone: Python 3.14 also
            # leaves it in unconsumed_tail, and adding both fed it back twice (the next member
            # then started inside this one's bytes: "invalid block type").
            pending[:0] = inflate.unused_data
            if flags & 8:  # data descriptor, with or without its signature
                d = read(16)
                if d[:4] != b'PK\x07\x08':
                    pending[:0] = d[12:]
        elif flags & 8:
            raise SystemExit('%s: stored with a data descriptor, cannot be streamed' % name)
        elif method == 0 and want:
            left = csize
            while left:
                data = read(min(left, 1 << 22))
                if not data:
                    raise SystemExit('%s: the download ended inside it' % name)
                sink.feed(data)
                left -= len(data)
        else:
            skip(csize)
    while not state['eof']:  # the central directory, for the checksum
        fill(len(pending) + (1 << 24))
        del pending[:]
    sink.close()
    if not state['seen']:
        raise SystemExit('no system.img in the ZIP')
    if state['got'] != size or digest.hexdigest() != sha1:
        raise SystemExit('download: %d bytes, sha1 %s; the repository says %d bytes, sha1 %s: nothing read'
                         % (state['got'], digest.hexdigest(), size, sha1))


def framework_jar(image, out):
    """Copies framework.jar out of an ext4 system partition with debugfs."""
    for path in ('/system/framework/framework.jar', '/framework/framework.jar'):
        subprocess.run(['debugfs', '-R', 'dump %s %s' % (path, out), image],
                       capture_output=True, text=True)
        if os.path.exists(out) and os.path.getsize(out) > 0:
            return path
    with open(image, 'rb') as f:
        f.seek(1024)
        sb = f.read(64)
    kind = 'ext4' if sb[56:58] == b'\x53\xef' else 'erofs' if sb[:4] == b'\xe2\xe1\xf5\xe0' else 'unknown'
    raise SystemExit('framework.jar not found in the system partition (%s filesystem)' % kind)


def dexdump():
    if os.environ.get('DEXDUMP'):
        return os.environ['DEXDUMP']
    home = os.environ.get('ANDROID_HOME') or os.environ.get('ANDROID_SDK_ROOT') or ''
    tools = sorted(glob.glob(os.path.join(home, 'build-tools', '*', 'dexdump')),
                   key=lambda p: [int(x) if x.isdigit() else 0 for x in re.split(r'[.-]', p.split('/')[-2])])
    if not tools:
        raise SystemExit('dexdump not found: set DEXDUMP or ANDROID_HOME')
    return tools[-1]


def signatures(path):
    """{method: JNI signature} of Zygote's natives in a dex or jar, via dexdump."""
    out = subprocess.run([dexdump(), path], capture_output=True, text=True, errors='replace').stdout
    sigs, cls, name = {}, False, None
    for line in out.splitlines():
        if re.match(r"\s*Class descriptor\s*:", line):
            cls = "'Lcom/android/internal/os/Zygote;'" in line
        elif cls and re.match(r'\s*name\s*:', line):
            n = line.split("'")[1] if "'" in line else ''
            name = n if n in METHODS else None
        elif cls and name and re.match(r'\s*type\s*:', line):
            sigs[name] = line.split("'")[1]
            name = None
    return sigs


# ---- Pixel beta OTA (payload.bin of a full OTA ZIP, read through HTTP ranges) ----

OTA_PAGE = 'https://developer.android.com/about/versions/%s/download-ota.md.txt'
OTA_URL = r'https://dl\.google\.com/developers/android/[\w-]+/images/ota/%s_beta-ota-([\w.]+)-[0-9a-f]+\.zip'


def ota_latest(device, versions=range(17, 21)):
    """[(release, url)] of the Pixel beta OTAs Google lists now, newest release last: one per
    download-ota page that exists (17, 17/qpr1 .. 20/qpr5)."""
    out = []
    for v in versions:
        for q in ('', '/qpr1', '/qpr2', '/qpr3', '/qpr4', '/qpr5'):
            try:
                text = urllib.request.urlopen(OTA_PAGE % ('%d%s' % (v, q)), timeout=60).read().decode('utf-8', 'replace')
            except Exception:  # noqa: BLE001 - a page that is not there (404) is skipped
                continue
            m = re.search(OTA_URL % re.escape(device), text)
            if m:
                out.append(('%d%s' % (v, q.replace('/', '-')), m.group(0)))
    return out


def http_range(url, off, n):
    req = urllib.request.Request(url, headers={'Range': 'bytes=%d-%d' % (off, off + n - 1)})
    with urllib.request.urlopen(req, timeout=120) as r:
        data = r.read()
    if len(data) != n:
        raise SystemExit('%s: asked for %d bytes at %d, got %d' % (url, n, off, len(data)))
    return data


def pb_fields(b):
    """[(field, value)] of a protobuf message: varints as int, everything else as bytes."""
    def varint(i):
        v = s = 0
        while True:
            c = b[i]
            i += 1
            v |= (c & 0x7f) << s
            s += 7
            if c < 0x80:
                return v, i
    i, out = 0, []
    while i < len(b):
        k, i = varint(i)
        f, t = k >> 3, k & 7
        if t == 0:
            v, i = varint(i)
        elif t == 1:
            v, i = b[i:i + 8], i + 8
        elif t == 5:
            v, i = b[i:i + 4], i + 4
        elif t == 2:
            n, i = varint(i)
            v, i = b[i:i + n], i + n
        else:
            raise SystemExit('payload manifest: wire type %d' % t)
        out.append((f, v))
    return out


def zip_member(url, read, name):
    """Offset of a stored member's data inside a remote ZIP (Zip64 aware). read(off, n)."""
    size = int(urllib.request.urlopen(urllib.request.Request(url, method='HEAD'), timeout=60).headers['Content-Length'])
    tail = read(max(0, size - 65536), min(size, 65536))
    e = tail.rfind(b'PK\x05\x06')
    if e < 0:
        raise SystemExit('%s: no ZIP end record' % url)
    cd_size, cd_off = struct.unpack_from('<II', tail, e + 12)
    if cd_off == 0xFFFFFFFF or cd_size == 0xFFFFFFFF:
        z = tail.rfind(b'PK\x06\x07')
        rec = read(struct.unpack_from('<Q', tail, z + 8)[0], 56)
        cd_size, cd_off = struct.unpack_from('<QQ', rec, 40)
    cd = read(cd_off, cd_size)
    i = 0
    while i + 46 <= len(cd):
        method = struct.unpack_from('<H', cd, i + 10)[0]
        nl, el, cl = struct.unpack_from('<HHH', cd, i + 28)
        lho = struct.unpack_from('<I', cd, i + 42)[0]
        if cd[i + 46:i + 46 + nl].decode('utf-8', 'replace') == name:
            extra, j = cd[i + 46 + nl:i + 46 + nl + el], 0
            while lho == 0xFFFFFFFF and j + 4 <= len(extra):
                hid, hl = struct.unpack_from('<HH', extra, j)
                if hid == 1:
                    lho = struct.unpack_from('<%dQ' % (hl // 8), extra, j + 4)[-1]
                j += 4 + hl
            if method != 0:
                raise SystemExit('%s: %s is compressed, not stored' % (url, name))
            h = read(lho, 30)
            return lho + 30 + struct.unpack_from('<H', h, 26)[0] + struct.unpack_from('<H', h, 28)[0]
        i += 46 + nl + el + cl
    raise SystemExit('%s: no %s' % (url, name))


def payload_partition(manifest, part):
    """(block size, size, sha256, ops) of one partition in a payload manifest; ops are
    (type, data offset, data length, [(start block, blocks)]) sorted by data offset."""
    bs, found = 4096, None
    for f, v in pb_fields(manifest):
        if f == 3:
            bs = v
        elif f == 13:
            pf = pb_fields(v)
            if any(a == 1 and b.decode() == part for a, b in pf):
                found = pf
    if found is None:
        raise SystemExit('payload: no %s partition' % part)
    size, digest, ops = 0, b'', []
    for a, b in found:
        if a == 7:
            info = dict(pb_fields(b))
            size, digest = info.get(1, 0), info.get(2, b'')
        elif a == 8:
            t = off = n = 0
            dst = []
            for c, d in pb_fields(b):
                if c == 1:
                    t = d
                elif c == 2:
                    off = d
                elif c == 3:
                    n = d
                elif c == 6:
                    ex = dict(pb_fields(d))
                    dst.append((ex.get(1, 0), ex.get(2, 0)))
            ops.append((t, off, n, dst))
    return bs, size, digest, sorted(ops, key=lambda o: o[1])


def ota_system(url, out, part='system'):
    """Writes one partition of a full OTA to out (sparse) and checks it against the SHA-256 the
    payload manifest gives. Only payload.bin's bytes for that partition are downloaded."""
    rd = lambda off, n: http_range(url, off, n)  # noqa: E731
    data = zip_member(url, rd, 'payload.bin')
    head = rd(data, 24)
    if head[:4] != b'CrAU':
        raise SystemExit('payload.bin: bad magic')
    _, msize, ssize = struct.unpack('>QQI', head[4:24])
    bs, size, digest, ops = payload_partition(rd(data + 24, msize), part)
    blob = data + 24 + msize + ssize
    with_data = [o for o in ops if o[0] not in (6, 7)]  # ZERO and DISCARD carry no data
    if any(o[0] not in (0, 1, 8) for o in with_data):
        raise SystemExit('payload: %s has delta operations (not a full OTA)' % part)
    lo = with_data[0][1] if with_data else 0
    hi = max((o[1] + o[2] for o in with_data), default=0)
    req = urllib.request.Request(url, headers={'Range': 'bytes=%d-%d' % (blob + lo, blob + hi - 1)})
    src = urllib.request.urlopen(req, timeout=120)
    pos = lo
    with open(out, 'wb') as f:
        f.truncate(size)
        for t, off, n, dst in with_data:
            while pos < off:  # a gap between operations: read past it
                skip = src.read(min(off - pos, 1 << 20))
                if not skip:
                    raise SystemExit('payload: the download ended in a gap')
                pos += len(skip)
            raw = bytearray()
            while len(raw) < n:
                chunk = src.read(n - len(raw))
                if not chunk:
                    raise SystemExit('payload: the download ended inside an operation')
                raw += chunk
            pos += n
            d = bytes(raw) if t == 0 else lzma.decompress(raw) if t == 8 else bz2.decompress(raw)
            at = 0
            for start, count in dst:
                f.seek(start * bs)
                f.write(d[at:at + count * bs])
                at += count * bs
    h = hashlib.sha256()
    with open(out, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    if digest and h.digest() != digest:
        raise SystemExit('%s: sha256 %s, the payload manifest says %s: nothing read'
                         % (part, h.hexdigest(), digest.hex()))
    return size, h.hexdigest(), sum(o[2] for o in with_data)


# ---- What libzygisk needs from the platform's native side ----
# core: without it no module loads (PLT hooks in hook.cpp); hide: without it the loader cannot
# drop itself from the linker's list (solist.cpp) and stays visible; opt: a fallback exists.
NEEDS = (
    ('core', 'libandroid_runtime.so', 'plt', ('fork', 'unshare', 'strdup', 'property_get')),
    ('core', 'libart.so', 'plt', ('pthread_attr_setstacksize',)),
    ('hide', 'linker64', 'linker', ()),
    ('opt', 'libc.so', 'atexit', ()),
)


def elf_symbols(path):
    """Names in .symtab, .dynsym and the MiniDebugInfo (.gnu_debugdata, xz) of an ELF file."""
    names = set()
    def scan(p):
        out = subprocess.run(['readelf', '-sW', p], capture_output=True, text=True, errors='replace').stdout
        for line in out.splitlines():
            f = line.split()
            if len(f) >= 8 and f[0].endswith(':'):
                names.add(f[7].split('@')[0])
    scan(path)
    xz = path + '.debugdata'
    subprocess.run(['objcopy', '--dump-section', '.gnu_debugdata=' + xz, path, path + '.null'],
                   capture_output=True)
    if os.path.exists(xz):
        with open(xz, 'rb') as f, open(xz + '.elf', 'wb') as g:
            g.write(lzma.decompress(f.read()))
        scan(xz + '.elf')
    for p in (xz, xz + '.elf', path + '.null'):
        if os.path.exists(p):
            os.unlink(p)
    return names


def plt_imports(path):
    out = subprocess.run(['readelf', '-rW', path], capture_output=True, text=True, errors='replace').stdout
    return {l.split()[4].split('@')[0] for l in out.splitlines()
            if 'JUMP_SLOT' in l and len(l.split()) >= 5}


def check_linker(names):
    """The symbols solist.cpp's Linker::initialize gives up without."""
    miss = []
    has = lambda *n: any(x in names for x in n)  # noqa: E731
    pre = lambda p: next((x for x in sorted(names) if x.startswith(p)), '')  # noqa: E731
    if not has('__dl__ZN18ProtectedDataGuardC2Ev', '__dl__ZN18ProtectedDataGuardC1Ev'):
        miss.append('ProtectedDataGuard ctor')
    # Android 17 QPR3 and later inline the destructor; solist.hpp rebuilds it from these two.
    if not has('__dl__ZN18ProtectedDataGuardD2Ev', '__dl__ZN18ProtectedDataGuardD1Ev') and not (
            has('__dl__ZN18ProtectedDataGuard10ref_count_E') and has('__dl__ZN18ProtectedDataGuard12protect_dataEi')):
        miss.append('ProtectedDataGuard dtor (or ref_count_ + protect_data)')
    somain = pre('__dl__ZL6somain')
    if not somain:
        miss.append('somain')
    else:
        sfx = somain[len('__dl__ZL6somain'):]
        if not has('__dl__ZL8solinker' + sfx, '__dl__ZL6solist' + sfx):
            miss.append('solinker/solist' + sfx)
    for p in ('__dl__ZL11soinfo_freeP6soinfo', '__dl__ZL13soinfo_unloadP6soinfo'):
        if not pre(p):
            miss.append(p)
    return miss


def check_atexit(names):
    miss = []
    if not ({'_ZL7g_array.0', '_ZL7g_array'} & names):
        miss.append('_ZL7g_array')
    if not any(x.startswith('_ZL13g_atexit_lock') for x in names):
        miss.append('_ZL13g_atexit_lock')
    return miss


def debugfs(image, cmd):
    return subprocess.run(['debugfs', '-R', cmd, image], capture_output=True, text=True, errors='replace').stdout


def fs_extract(image, inner, out):
    """Copies one file out of an ext4 or EROFS image; False when it is not there."""
    with open(image, 'rb') as f:
        f.seek(1024)
        sb = f.read(64)
    if sb[:4] == b'\xe2\xe1\xf5\xe0':
        d = out + '.d'
        subprocess.run(['fsck.erofs', '--extract=' + d, image], capture_output=True)
        src = os.path.join(d, inner.lstrip('/'))
        ok = os.path.isfile(src)
        if ok:
            shutil.copyfile(src, out)
        shutil.rmtree(d, ignore_errors=True)
        return ok
    debugfs(image, 'dump %s %s' % (inner, out))
    return os.path.exists(out) and os.path.getsize(out) > 0


def apex_payload(image, apex_dir, rx, tmp):
    """apex_payload.img of the first APEX (or compressed CAPEX) in apex_dir matching rx."""
    import zipfile
    names = [l.split('/')[5] for l in debugfs(image, 'ls -p ' + apex_dir).splitlines() if l.count('/') >= 6]
    for n in sorted(names):
        if not re.match(rx, n):
            continue
        a = os.path.join(tmp, n)
        if not fs_extract(image, apex_dir + '/' + n, a):
            continue
        with zipfile.ZipFile(a) as z:
            if 'original_apex' in z.namelist():  # .capex: the APEX inside
                z.extract('original_apex', tmp)
                os.replace(os.path.join(tmp, 'original_apex'), a)
        with zipfile.ZipFile(a) as z:
            z.extract('apex_payload.img', tmp)
        os.unlink(a)
        p = os.path.join(tmp, n + '.img')
        os.replace(os.path.join(tmp, 'apex_payload.img'), p)
        return n, p
    return None, None


def natives(image, tmp):
    """[(level, what, missing list or None when not found)] for NEEDS, read from a system image."""
    root = '/system' if 'framework' in debugfs(image, 'ls /system') else ''
    lib = '/lib64' if 'libandroid_runtime.so' in debugfs(image, 'ls %s/lib64' % root) else '/lib'
    out = []
    files = {}
    p = os.path.join(tmp, 'libandroid_runtime.so')
    files['libandroid_runtime.so'] = (root + lib + '/libandroid_runtime.so', p if fs_extract(image, root + lib + '/libandroid_runtime.so', p) else None)
    for key, rx, inner in (('runtime', r'^com\.(google\.)?android\.runtime(_compressed)?\.c?apex$', None),
                           ('art', r'^com\.(google\.)?android\.art(_compressed)?\.c?apex$', None)):
        n, img = apex_payload(image, root + '/apex', rx, tmp)
        wants = (('linker64', '/bin/linker64' if lib == '/lib64' else '/bin/linker'),
                 ('libc.so', lib + '/bionic/libc.so')) if key == 'runtime' else (('libart.so', lib + '/libart.so'),)
        for name, path in wants:
            dst = os.path.join(tmp, name)
            files[name] = ('%s:%s' % (n, path), dst if img and fs_extract(img, path, dst) else None)
        if img:
            os.unlink(img)
    for level, name, kind, syms in NEEDS:
        where, path = files[name]
        if not path:
            out.append((level, '%s (%s)' % (name, where), None))
            continue
        if kind == 'plt':
            got = plt_imports(path)
            miss = [s for s in syms if s not in got]
        else:
            miss = (check_linker if kind == 'linker' else check_atexit)(elf_symbols(path))
        out.append((level, '%s (%s)' % (name, where), miss))
    return out


def report_natives(rows):
    """Prints the native lines to stderr; True when a core or hide need is not met."""
    bad = False
    for level, what, miss in rows:
        state = 'not found' if miss is None else 'ok' if not miss else 'MISSING ' + ', '.join(miss)
        print('# native %-4s %s: %s' % (level, what, state), file=sys.stderr)
        bad |= level != 'opt' and miss != []
    return bad


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('api', nargs='?', help='android-<api> package, e.g. 37.0 or 36')
    ap.add_argument('--tag', default='google_apis')
    ap.add_argument('--abi', default='x86_64')
    ap.add_argument('--list', action='store_true')
    ap.add_argument('--dex', help='read a local dex or jar instead')
    ap.add_argument('--known', metavar='PLATFORMS_TXT',
                    help='also say for each line whether that table has its signature; exit 3 if not')
    ap.add_argument('--ota', metavar='URL', help='a Pixel full (beta) OTA ZIP instead of an emulator image')
    ap.add_argument('--ota-latest', metavar='DEVICE', help='list the beta OTAs Google offers for DEVICE (e.g. shiba)')
    ap.add_argument('--label', help='label of the output lines (default from the image)')
    ap.add_argument('--no-natives', action='store_true', help='skip the native checks (PLT imports, linker, libc)')
    a = ap.parse_args()
    if a.list:
        for api, size, sha1, url in packages(a.tag, a.abi):
            print('%-14s %5d MB  %s' % (api, size >> 20, url))
        return 0
    if a.ota_latest:
        for rel, url in ota_latest(a.ota_latest):
            print('%-10s %s' % (rel, url))
        return 0
    bad_native = False
    if a.dex:
        label, path = 'local', a.dex
        tmp = None
    else:
        if not a.api and not a.ota:
            ap.error('give an API (see --list), --ota or --dex')
        tmp = tempfile.mkdtemp(prefix='kz_sysimg_')
        image, path = os.path.join(tmp, 'system.ext4'), os.path.join(tmp, 'framework.jar')
        try:
            if a.ota:
                m = re.search(r'/([a-z0-9]+)_beta-ota-([\w.]+)-[0-9a-f]+\.zip$', a.ota)
                label = 'pixel-ota-%s-%s' % (m.group(1), m.group(2)) if m else 'pixel-ota'
                print('# %s: payload.bin, system partition only' % a.ota, file=sys.stderr)
                size, digest, got = ota_system(a.ota, image)
                print('# system partition %d MB, sha256 %s = payload manifest (%d MB downloaded)'
                      % (size >> 20, digest, got >> 20), file=sys.stderr)
            else:
                hit = [p for p in packages(a.tag, a.abi) if p[0] == a.api]
                if not hit:
                    raise SystemExit('no %s;%s package for android-%s' % (a.tag, a.abi, a.api))
                api, size, sha1, url = hit[0]
                label = 'emu-%s-%s-%s' % (api, a.tag, a.abi)
                print('# %s (%d MB, sha1 %s): streaming' % (url, size >> 20, sha1), file=sys.stderr)
                stream_image(url, sha1, size, PartitionSink(image))
                print('# size and sha1 of the download verified; system partition %d MB'
                      % (os.path.getsize(image) >> 20), file=sys.stderr)
            where = framework_jar(image, path)
            print('# %s: %d bytes' % (where, os.path.getsize(path)), file=sys.stderr)
            if not a.no_natives:
                bad_native = report_natives(natives(image, tmp))
            os.unlink(image)
        except BaseException:
            shutil.rmtree(tmp, ignore_errors=True)
            raise
    label = a.label or label
    try:
        sigs = signatures(path)
    finally:
        if tmp:
            shutil.rmtree(tmp, ignore_errors=True)
    if len(sigs) != len(METHODS):
        raise SystemExit('found %d of the three natives: %s' % (len(sigs), sorted(sigs)))
    known = set()
    if a.known:
        for line in open(a.known):
            f = line.rstrip('\n').split('|')
            if not line.startswith('#') and len(f) >= 4:
                known.add((f[2], f[3]))
    new = 0
    for m in METHODS:
        print('%s|0|%s|%s|' % (label, m, sigs[m]))
        if a.known and (m, sigs[m]) not in known:
            new += 1
            print('# NEW: %s %s is not in %s' % (m, sigs[m], a.known), file=sys.stderr)
    return 3 if new else 4 if bad_native else 0


if __name__ == '__main__':
    sys.exit(main())
