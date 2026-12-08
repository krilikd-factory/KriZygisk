"""stream_image over a ZIP written as a stream (every member with a data descriptor), like the
emulator images: a small member that inflates past the 4 MiB output limit, then system.img.
Regression: on Python 3.14 the bytes after such a member were fed back twice. No network."""
import hashlib, importlib.util, io, os, sys, urllib.request, zipfile

here = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location('sysimg_sigs', os.path.join(here, '..', 'sysimg_sigs.py'))
s = importlib.util.module_from_spec(spec)
spec.loader.exec_module(s)


class Unseekable(io.RawIOBase):
    def __init__(self):
        self.buf = bytearray()

    def writable(self):
        return True

    def write(self, b):
        self.buf += b
        return len(b)


class Sink:
    def __init__(self):
        self.data = bytearray()

    def feed(self, d):
        self.data += d

    def close(self):
        pass


image = bytes(range(256)) * 40000 + os.urandom(3 << 20)  # spans several 1 MiB reads
out = Unseekable()
with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
    z.writestr('x86_64/NOTICE.txt', b'notice\n' * 1000)
    with z.open('x86_64/encryptionkey.img', 'w') as f:  # 18 MiB of zeros: a few KiB deflated
        f.write(bytes(18 << 20))
    with z.open('x86_64/system.img', 'w') as f:
        f.write(image)
zipped = bytes(out.buf)
assert zipped[6] & 8, 'the writer did not use data descriptors'

fails = 0
for chunk in (1 << 20, 4096, 7):
    class Resp(io.BytesIO):
        def read(self, n=-1, _c=chunk):  # short reads, like a socket
            return super().read(min(n, _c) if n and n > 0 else _c)
    urllib.request.urlopen = lambda *a, **k: Resp(zipped)
    sink = Sink()
    try:
        s.stream_image('x', hashlib.sha1(zipped).hexdigest(), len(zipped), sink)
        ok = bytes(sink.data) == image
    except BaseException as e:
        print('FAIL stream_image (reads of %d): %s' % (chunk, e))
        ok = False
    else:
        if not ok:
            print('FAIL stream_image (reads of %d): system.img bytes differ' % chunk)
    fails += not ok

for tag, want in (('google_apis', 'google_apis'), ('google_apis_ps16k', 'google_apis'),
                  ('google_apis_playstore_ps16k', 'google_apis_playstore')):
    if s.repo_dir(tag) != want:
        print('FAIL repo_dir(%s) = %s, expected %s' % (tag, s.repo_dir(tag), want))
        fails += 1
sys.exit(1 if fails else print('sysimg_sigs stream self-test: ok (Python %s)' % sys.version.split()[0]))
