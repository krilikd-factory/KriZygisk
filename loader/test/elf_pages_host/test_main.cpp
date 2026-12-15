// 16 KB page host test for the load-base lookup in loader/src/common/elf_util.cpp.
// sysconf(_SC_PAGESIZE) is wrapped (-Wl,--wrap=sysconf) so the real code sees the page size
// of the device under test; the maps fixtures are what a 16 KB page kernel shows.
#include <unistd.h>
#include <sys/mman.h>
#include <cstdio>
#include <vector>
#include "elf_util.h"
using namespace znn;

static long g_page = 16384;
extern "C" long __real_sysconf(int);
extern "C" long __wrap_sysconf(int name) { return name == _SC_PAGESIZE ? g_page : __real_sysconf(name); }

static int bad = 0;
static void chk(bool ok, const char* what, unsigned long got, unsigned long want) {
    if (!ok) { std::printf("FAIL %s: got %#lx want %#lx\n", what, got, want); bad++; }
}
static MapEntry m(uintptr_t s, uintptr_t e, uintptr_t off, const char* path, int prot) {
    MapEntry x; x.start = s; x.end = e; x.offset = off; x.path = path; x.perms = prot; x.is_private = true; return x;
}

int main() {
    const char* lib = "/system/lib64/libart.so";
    // A 20000-byte file mapped whole by an ElfImage-style mmap rounds up to 32768 on a 16 KB
    // page kernel (tail 12768 bytes), below the image the linker loaded at 0x7000100000.
    const size_t whole = 20000;
    for (long pg : {4096L, 16384L}) {
        g_page = pg;
        const uintptr_t raw_span = (whole + pg - 1) / pg * pg;
        std::vector<MapEntry> maps = {
            m(0x7000000000, 0x7000000000 + raw_span, 0, lib, PROT_READ),
            m(0x7000100000, 0x7000104000, 0, lib, PROT_READ),
            m(0x7000104000, 0x7000108000, 0x4000, lib, PROT_READ | PROT_EXEC),
        };
        uintptr_t base = findLibraryBaseInMaps(maps, "libart.so", whole);
        char what[96];
        std::snprintf(what, sizeof what, "page %ld: raw whole-file view taken as the load base", pg);
        chk(base == 0x7000100000, what, base, 0x7000100000);
        // Without whole_size nothing is skipped: the first mapping wins (unchanged contract).
        base = findLibraryBaseInMaps(maps, "libart.so", 0);
        std::snprintf(what, sizeof what, "page %ld: whole_size=0 changed", pg);
        chk(base == 0x7000000000, what, base, 0x7000000000);
        // A real image whose only mapping is larger than the file by more than a page is kept.
        std::vector<MapEntry> one = { m(0x7100000000, 0x7100000000 + raw_span + 2 * pg, 0, lib, PROT_READ) };
        base = findLibraryBaseInMaps(one, "libart.so", whole);
        std::snprintf(what, sizeof what, "page %ld: a larger real mapping was skipped", pg);
        chk(base == 0x7100000000, what, base, 0x7100000000);
    }
    if (bad) std::printf("elf_pages_host: %d failure(s)\n", bad);
    else std::printf("elf_pages_host: all passed (4 KB and 16 KB pages)\n");
    return bad ? 1 : 0;
}
