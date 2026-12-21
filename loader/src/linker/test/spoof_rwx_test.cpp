// Regression test for the spoof_module_maps() write-permission overreach: the old code,
// after anonymizing the module's own memfd-backed mappings, rescanned the WHOLE
// /proc/self/maps for any "rwxp" line (no path filter) and stripped its write bit —
// which would also clobber an unrelated subsystem's legitimate RWX mapping (ART's JIT
// cache, a GPU shader compiler cache, ...) that happens to exist in the same process.
// The fix scopes the write-bit clear to exactly the ranges already matched by path
// substring. This links the real clean.cpp (plus its two small real dependencies) and
// exercises it directly, rather than re-implementing the logic for the test.
#include <dlfcn.h>
#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <elf.h>
#include <link.h>
#include <string>

#ifndef PR_SET_VMA
#define PR_SET_VMA 0x53564d41
#endif
#ifndef PR_SET_VMA_ANON_NAME
#define PR_SET_VMA_ANON_NAME 0
#endif

#include "dl.hpp"
#include "zygisk.hpp"

namespace {
int g_failures = 0;
void Check(const char* what, bool ok) {
    printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) g_failures++;
}

void Skip(const char* what, const char* why) { printf("  [SKIP] %s (%s)\n", what, why); }

// The mapping's name field from /proc/self/maps: "[anon:x]" for a named anonymous
// range, "" for an unnamed one, a path for a file-backed one.
std::string CurrentName(uintptr_t addr) {
    FILE* fp = fopen("/proc/self/maps", "re");
    if (!fp) return "<unreadable>";
    char line[512];
    std::string name;
    while (fgets(line, sizeof(line), fp)) {
        unsigned long lo = 0, hi = 0;
        int consumed = 0;
        if (sscanf(line, "%lx-%lx %*4s %*x %*x:%*x %*u %n", &lo, &hi, &consumed) != 2) continue;
        if (addr < lo || addr >= hi) continue;
        if (consumed > 0) {
            name = line + consumed;
            while (!name.empty() && (name.back() == '\n' || name.back() == ' ')) name.pop_back();
        }
        break;
    }
    fclose(fp);
    return name;
}

// Whether the mapping at `addr` is shared ("s" in the fourth permission column). A covered
// range is cut from a memfd and mapped MAP_SHARED, as ART's own code cache is; the anonymous
// fallback is private.
bool CurrentShared(uintptr_t addr) {
    FILE* fp = fopen("/proc/self/maps", "re");
    if (!fp) return false;
    char line[512];
    bool shared = false;
    while (fgets(line, sizeof(line), fp)) {
        unsigned long lo = 0, hi = 0;
        char perms[8] = {};
        if (sscanf(line, "%lx-%lx %7s", &lo, &hi, perms) != 3) continue;
        if (addr < lo || addr >= hi) continue;
        shared = perms[3] == 's';
        break;
    }
    fclose(fp);
    return shared;
}

int CurrentProt(uintptr_t addr) {
    FILE* fp = fopen("/proc/self/maps", "re");
    if (!fp) return -1;
    char line[512];
    int prot = -1;
    while (fgets(line, sizeof(line), fp)) {
        unsigned long lo = 0, hi = 0;
        char perms[5] = {};
        if (sscanf(line, "%lx-%lx %4s", &lo, &hi, perms) != 3) continue;
        if (addr < lo || addr >= hi) continue;
        prot = (perms[0] == 'r' ? PROT_READ : 0) | (perms[1] == 'w' ? PROT_WRITE : 0) |
               (perms[2] == 'x' ? PROT_EXEC : 0);
        break;
    }
    fclose(fp);
    return prot;
}
}  // namespace

int main() {
    const size_t pg = 4096;

    // "Our module": a memfd-backed RWX mapping whose VMA name matches what
    // spoof_module_maps() looks for.
    int memfd = memfd_create(kZygiskModuleMemfdName, 0);
    if (memfd < 0 || ftruncate(memfd, pg) != 0) {
        printf("memfd setup failed\n");
        return 2;
    }
    // MAP_PRIVATE, matching how the real loader (android_dlopen_ext, and our own
    // file-backed path) maps a module's segments — spoof_virtual_maps only matches
    // private mappings (private_only=true), same as a MAP_SHARED memfd never would be.
    void* module_map = mmap(nullptr, pg, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE, memfd, 0);
    // Capture the memfd's dev:inode while the descriptor is open: this is what the loader does
    // in run_modules_pre, and what spoof_module_maps now matches on (not the "/memfd:<name>").
    struct stat module_st{};
    (void) fstat(memfd, &module_st);
    close(memfd);
    if (module_map == MAP_FAILED) {
        printf("module mmap failed\n");
        return 2;
    }

    // Fallback module mapping (kernels before 3.17, no memfd_create): an unlinked file named
    // like zygiskd's library_tmpfile, "<dir>/.app-code-cache.XXXXXX", which maps shows with
    // kZygiskModuleFallbackMapsPrefix in its path.
    char fb_path[128];
    snprintf(fb_path, sizeof(fb_path), "/data/local/tmp/.%s.XXXXXX", kZygiskModuleMemfdName);
    int fb_fd = mkostemp(fb_path, O_CLOEXEC);
    if (fb_fd < 0) {
        snprintf(fb_path, sizeof(fb_path), "/tmp/.%s.XXXXXX", kZygiskModuleMemfdName);
        fb_fd = mkostemp(fb_path, O_CLOEXEC);
    }
    if (fb_fd < 0 || unlink(fb_path) != 0 || ftruncate(fb_fd, pg) != 0) {
        if (fb_fd >= 0) close(fb_fd);
        printf("fallback file setup failed\n");
        return 2;
    }
    void* fallback_map = mmap(nullptr, pg, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE, fb_fd, 0);
    struct stat fallback_st{};
    (void) fstat(fb_fd, &fallback_st);
    close(fb_fd);
    if (fallback_map == MAP_FAILED) {
        printf("fallback mmap failed\n");
        return 2;
    }

    // "Someone else's subsystem": an unrelated anonymous RWX mapping and a real
    // ART-shaped "/memfd:jit-cache" RWX mapping that must both be left alone.
    void* other_map = mmap(nullptr, pg, PROT_READ | PROT_WRITE | PROT_EXEC,
                           MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (other_map == MAP_FAILED) {
        printf("other mmap failed\n");
        return 2;
    }
    prctl(PR_SET_VMA, PR_SET_VMA_ANON_NAME, other_map, pg, "art-jit-fake");

    int jit_fd = memfd_create("jit-cache", 0);
    if (jit_fd < 0 || ftruncate(jit_fd, pg) != 0) {
        printf("jit-cache memfd setup failed\n");
        return 2;
    }
    void* jit_map = mmap(nullptr, pg, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE, jit_fd, 0);
    close(jit_fd);
    if (jit_map == MAP_FAILED) {
        printf("jit-cache mmap failed\n");
        return 2;
    }

    // A real module mapping starts with an ELF image. Both the magic and the program
    // header table must be gone from the anonymized copy.
    ElfW(Ehdr) ehdr{};
    memcpy(ehdr.e_ident, ELFMAG, SELFMAG);
    ehdr.e_ident[EI_CLASS] = sizeof(void*) == 8 ? ELFCLASS64 : ELFCLASS32;
    ehdr.e_type = ET_DYN;
    ehdr.e_phoff = sizeof(ElfW(Ehdr));
    ehdr.e_phentsize = sizeof(ElfW(Phdr));
    ehdr.e_phnum = 2;
    memcpy(module_map, &ehdr, sizeof(ehdr));
    ElfW(Phdr) phdrs[2]{};
    phdrs[0].p_type = PT_LOAD;
    phdrs[0].p_flags = PF_R | PF_X;
    phdrs[1].p_type = PT_DYNAMIC;
    memcpy(static_cast<char*>(module_map) + sizeof(ehdr), phdrs, sizeof(phdrs));
    memcpy(fallback_map, &ehdr, sizeof(ehdr));

    printf("module_map=%p fallback_map=%p other_map=%p jit_map=%p "
           "(before: prot=0x%x / 0x%x / 0x%x / 0x%x)\n",
           module_map, fallback_map, other_map, jit_map,
           CurrentProt(reinterpret_cast<uintptr_t>(module_map)),
           CurrentProt(reinterpret_cast<uintptr_t>(fallback_map)),
           CurrentProt(reinterpret_cast<uintptr_t>(other_map)),
           CurrentProt(reinterpret_cast<uintptr_t>(jit_map)));

    // Match exactly our two module mappings by the identities captured above. other_map (anonymous,
    // no inode) and jit_map (a different inode) are deliberately not in the list, so the write-bit
    // clear cannot reach them — the scoping the former whole-maps RWX rescan got wrong.
    const MapIdentity ids[] = {
        {static_cast<dev_t>(module_st.st_dev), static_cast<ino_t>(module_st.st_ino)},
        {static_cast<dev_t>(fallback_st.st_dev), static_cast<ino_t>(fallback_st.st_ino)}};
    spoof_module_maps(ids, sizeof(ids) / sizeof(ids[0]), /*clear_write_permission=*/true);

    int module_prot = CurrentProt(reinterpret_cast<uintptr_t>(module_map));
    int fallback_prot = CurrentProt(reinterpret_cast<uintptr_t>(fallback_map));
    int other_prot = CurrentProt(reinterpret_cast<uintptr_t>(other_map));
    int jit_prot = CurrentProt(reinterpret_cast<uintptr_t>(jit_map));
    printf("after: module_prot=0x%x fallback_prot=0x%x other_prot=0x%x jit_prot=0x%x\n",
           module_prot, fallback_prot, other_prot, jit_prot);

    Check("our module's RWX mapping had its write bit cleared",
          module_prot == (PROT_READ | PROT_EXEC));
    Check("our module's unlinked fallback RWX mapping had its write bit cleared",
          fallback_prot == (PROT_READ | PROT_EXEC));
    Check("the unrelated subsystem's RWX mapping was left untouched",
          other_prot == (PROT_READ | PROT_WRITE | PROT_EXEC));
    Check("ART's /memfd:jit-cache RWX mapping was left untouched",
          jit_prot == (PROT_READ | PROT_WRITE | PROT_EXEC));

    // Identity scrub: an anonymous region that still opens with "\x7fELF" is the
    // cheapest possible finding for a detector walking /proc/self/maps.
    Check("the module mapping no longer starts with ELF magic",
          memcmp(module_map, ELFMAG, SELFMAG) != 0);
    Check("the fallback mapping no longer starts with ELF magic",
          memcmp(fallback_map, ELFMAG, SELFMAG) != 0);
    // A module's program headers stay readable: its soinfo can still be live.
    ElfW(Phdr) kept{};
    memcpy(&kept, static_cast<char*>(module_map) + sizeof(ElfW(Ehdr)), sizeof(kept));
    Check("a module's program headers are kept (soinfo may still reference them)",
          kept.p_type == PT_LOAD);

    // spoof_virtual_maps(scrub_phdrs=true) is the libzygisk.so path: the image is out of
    // the linker's solist, so its program headers go as well as its file header.
    char self_path[128];
    snprintf(self_path, sizeof(self_path), "/data/local/tmp/kz-phdr-probe.XXXXXX");
    int self_fd = mkostemp(self_path, O_CLOEXEC);
    if (self_fd < 0) {
        snprintf(self_path, sizeof(self_path), "/tmp/kz-phdr-probe.XXXXXX");
        self_fd = mkostemp(self_path, O_CLOEXEC);
    }
    if (self_fd >= 0 && ftruncate(self_fd, pg) == 0) {
        void* self_map =
            mmap(nullptr, pg, PROT_READ | PROT_WRITE, MAP_PRIVATE, self_fd, 0);
        unlink(self_path);
        close(self_fd);
        if (self_map != MAP_FAILED) {
            memcpy(self_map, &ehdr, sizeof(ehdr));
            memcpy(static_cast<char*>(self_map) + sizeof(ehdr), phdrs, sizeof(phdrs));
            spoof_virtual_maps("kz-phdr-probe", /*private_only=*/true,
                               /*clear_write_permission=*/false, /*scrub_phdrs=*/true);
            ElfW(Phdr) gone{};
            memcpy(&gone, static_cast<char*>(self_map) + sizeof(ElfW(Ehdr)), sizeof(gone));
            Check("libzygisk.so's own program headers are erased too",
                  gone.p_type == PT_NULL && gone.p_flags == 0);
            Check("libzygisk.so's own ELF magic is erased",
                  memcmp(self_map, ELFMAG, SELFMAG) != 0);
            munmap(self_map, pg);
        }
    } else if (self_fd >= 0) {
        close(self_fd);
    }

    // PR_SET_VMA_ANON_NAME needs CONFIG_ANON_VMA_NAME, which every Android kernel has and
    // a desktop kernel may not. Probe it on a scratch page instead of reporting a failure
    // that only says the host kernel is not Android.
    void* probe = mmap(nullptr, pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    bool names_supported = false;
    if (probe != MAP_FAILED) {
        prctl(PR_SET_VMA, PR_SET_VMA_ANON_NAME, probe, pg, "kz-name-probe");
        names_supported = CurrentName(reinterpret_cast<uintptr_t>(probe)) == "[anon:kz-name-probe]";
        munmap(probe, pg);
    }

    const std::string module_name = CurrentName(reinterpret_cast<uintptr_t>(module_map));
    const std::string other_name = CurrentName(reinterpret_cast<uintptr_t>(other_map));
    // Which backing the replacement got decides what the name field reads, and the shared bit
    // says which one ran: memfd_cover is on by default, but a policy that refuses an
    // executable memfd mapping sends every range to the anonymous path instead.
    //   covered:   "[anon_shmem:dalvik-jit-code-cache]", or "/memfd:jit-cache (deleted)" on a
    //              kernel that cannot name a shmem mapping - shared either way, as ART's is.
    //   anonymous: "[anon:dalvik-jit-code-cache]", private.
    const bool covered = CurrentShared(reinterpret_cast<uintptr_t>(module_map));
    printf("names: module='%s' (%s) other='%s'\n", module_name.c_str(),
           covered ? "shared/covered" : "private/anonymous", other_name.c_str());
    if (covered) {
        Check("the covered executable range is cut from the jit-cache memfd",
              module_name == "[anon_shmem:dalvik-jit-code-cache]" ||
                  module_name.rfind("/memfd:jit-cache", 0) == 0);
    } else if (names_supported) {
        Check("the anonymized executable range is named like ART's JIT code cache",
              module_name == "[anon:dalvik-jit-code-cache]");
    } else {
        Skip("anonymized range carries a cover name", "kernel built without CONFIG_ANON_VMA_NAME");
    }
    if (names_supported) {
        Check("the unrelated RWX mapping kept its own name",
              other_name == "[anon:art-jit-fake]");
    }

    printf("\n%s (%d failure(s))\n", g_failures == 0 ? "ALL PASS" : "FAILURES", g_failures);
    return g_failures == 0 ? 0 : 1;
}
