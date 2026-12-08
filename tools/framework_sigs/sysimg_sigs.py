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
import glob
import hashlib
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


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('api', nargs='?', help='android-<api> package, e.g. 37.0 or 36')
    ap.add_argument('--tag', default='google_apis')
    ap.add_argument('--abi', default='x86_64')
    ap.add_argument('--list', action='store_true')
    ap.add_argument('--dex', help='read a local dex or jar instead')
    ap.add_argument('--known', metavar='PLATFORMS_TXT',
                    help='also say for each line whether that table has its signature; exit 3 if not')
    a = ap.parse_args()
    if a.list:
        for api, size, sha1, url in packages(a.tag, a.abi):
            print('%-14s %5d MB  %s' % (api, size >> 20, url))
        return 0
    if a.dex:
        label, path = 'local', a.dex
        tmp = None
    else:
        if not a.api:
            ap.error('give an API (see --list) or --dex')
        hit = [p for p in packages(a.tag, a.abi) if p[0] == a.api]
        if not hit:
            raise SystemExit('no %s;%s package for android-%s' % (a.tag, a.abi, a.api))
        api, size, sha1, url = hit[0]
        print('# %s (%d MB, sha1 %s): streaming' % (url, size >> 20, sha1), file=sys.stderr)
        tmp = tempfile.mkdtemp(prefix='kz_sysimg_')
        image, path = os.path.join(tmp, 'system.ext4'), os.path.join(tmp, 'framework.jar')
        try:
            stream_image(url, sha1, size, PartitionSink(image))
            print('# size and sha1 of the download verified; system partition %d MB'
                  % (os.path.getsize(image) >> 20), file=sys.stderr)
            where = framework_jar(image, path)
            os.unlink(image)
            print('# %s: %d bytes' % (where, os.path.getsize(path)), file=sys.stderr)
        except BaseException:
            shutil.rmtree(tmp, ignore_errors=True)
            raise
        label = 'emu-%s-%s-%s' % (api, a.tag, a.abi)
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
    return 3 if new else 0


if __name__ == '__main__':
    sys.exit(main())
