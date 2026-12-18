// Host test: the names the custom linker gives the memory it maps (loader/src/linker/vma_name.hpp).
//
// What the names are for is written in that header: in a real app's /proc/<pid>/maps the image the
// custom linker maps was the only executable region with neither a file nor a name. Here we check
// that the naming works on a live mapping, that executable and non-executable parts get the names
// ART uses for its own JIT, and that a refusal is a refusal and not a crash.
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "hide_ident.hpp"
#include "vma_name.hpp"

static int failures = 0;

static void check(bool ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", what);
        failures++;
    }
}

// The whole of /proc/self/maps as lines.
static std::vector<std::string> maps() {
    std::vector<std::string> out;
    FILE *f = fopen("/proc/self/maps", "re");
    if (f == nullptr) return out;
    char line[1024];
    while (fgets(line, sizeof(line), f) != nullptr) {
        std::string s(line);
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
        out.push_back(s);
    }
    fclose(f);
    return out;
}

// Every maps line that covers [addr, addr+len).
static std::vector<std::string> lines_for(void *addr, size_t len) {
    const auto start = reinterpret_cast<unsigned long>(addr);
    const unsigned long end = start + len;
    std::vector<std::string> out;
    for (const auto &line : maps()) {
        unsigned long lo = 0, hi = 0;
        if (sscanf(line.c_str(), "%lx-%lx", &lo, &hi) != 2) continue;
        if (lo < end && hi > start) out.push_back(line);
    }
    return out;
}

static bool has(const std::string &line, const char *needle) {
    return line.find(needle) != std::string::npos;
}

// A nameless executable mapping with no file behind it: what the image used to look like.
static bool nameless_exec(const std::string &line) {
    if (line.find("r-x") == std::string::npos) return false;
    if (has(line, "[") || has(line, "/")) return false;
    return true;
}

int main() {
    const size_t pg = static_cast<size_t>(sysconf(_SC_PAGESIZE));

    // 1. The two names are ART's own, and the choice follows PROT_EXEC alone.
    check(strcmp(linker_vma::kCodeName, "dalvik-jit-code-cache") == 0, "code name");
    check(strcmp(linker_vma::kDataName, "dalvik-jit-data-cache") == 0, "data name");
    check(strcmp(linker_vma::NameFor(PROT_READ | PROT_EXEC), linker_vma::kCodeName) == 0, "exec -> code");
    check(strcmp(linker_vma::NameFor(PROT_READ | PROT_WRITE), linker_vma::kDataName) == 0, "rw -> data");
    check(strcmp(linker_vma::NameFor(PROT_NONE), linker_vma::kDataName) == 0, "guard -> data");

    // 2. Nothing is named without a mapping, and nothing crashes trying.
    check(!linker_vma::SetName(nullptr, pg, linker_vma::kDataName), "null address refused");
    check(!linker_vma::SetName(reinterpret_cast<void *>(pg), 0, linker_vma::kDataName), "zero length refused");

    // 3. The ELF ident bytes are taken out of a mapped image, and only of an image (hide_ident.hpp).
    ElfW(Ehdr) eh{};
    memcpy(eh.e_ident, "\177ELF", 4);
    eh.e_ident[EI_CLASS] = ELFCLASS64;
    eh.e_type = ET_DYN;
    eh.e_phoff = 64;
    eh.e_phnum = 9;
    check(linker::HideElfIdent(&eh), "an ELF header is cleared");
    for (size_t i = 0; i < EI_NIDENT; i++) check(eh.e_ident[i] == 0, "every ident byte is zero");
    // What an unwinder walking into module code still needs (interpose.hpp) is untouched.
    check(eh.e_phoff == 64 && eh.e_phnum == 9 && eh.e_type == ET_DYN, "the rest of the header stands");
    check(!linker::HideElfIdent(&eh), "already cleared: nothing to do, and no second write");
    char junk[sizeof(ElfW(Ehdr))];
    memset(junk, 0x41, sizeof(junk));
    check(!linker::HideElfIdent(junk), "not an ELF header: left alone");
    check(junk[0] == 0x41 && junk[sizeof(junk) - 1] == 0x41, "and not written to");
    check(!linker::HideElfIdent(nullptr), "no image: refused");

    // 4. An image-shaped reservation: named whole, then the executable run renamed.
    const size_t span = 4 * pg;
    void *base = mmap(nullptr, span, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    check(base != MAP_FAILED, "reservation");
    if (base == MAP_FAILED) return 1;
    const bool named = linker_vma::SetName(base, span, linker_vma::kDataName);
    if (!named) {
        // CONFIG_ANON_VMA_NAME off: the mapping stays nameless and the load still works. Say so
        // rather than pass quietly, since the whole point of the header is lost on such a kernel.
        fprintf(stderr, "note: PR_SET_VMA_ANON_NAME unsupported on this kernel; naming not exercised\n");
        munmap(base, span);
        printf(failures ? "vma_name_host: %d failure(s)\n" : "vma_name_host: ok (naming unsupported)\n", failures);
        return failures ? 1 : 0;
    }
    auto *code = static_cast<char *>(base) + pg;
    check(mprotect(code, pg, PROT_READ | PROT_EXEC) == 0, "mprotect exec");
    check(linker_vma::SetName(code, pg, linker_vma::NameFor(PROT_READ | PROT_EXEC)), "rename exec run");

    const auto covering = lines_for(base, span);
    check(covering.size() >= 2, "the image is split by its protections");
    bool saw_code = false, saw_data = false;
    for (const auto &line : covering) {
        check(!nameless_exec(line), ("no nameless executable region: " + line).c_str());
        if (has(line, "[anon:dalvik-jit-code-cache]")) saw_code = true;
        if (has(line, "[anon:dalvik-jit-data-cache]")) saw_data = true;
        check(has(line, "[anon:dalvik-jit-"), ("every region of the image is named: " + line).c_str());
    }
    check(saw_code, "the executable run reads as a jit code cache");
    check(saw_data, "the rest reads as its data");

    // 5. A file-backed mapping cannot be renamed, and the refusal is quiet.
    int fd = open("/proc/self/exe", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        void *file = mmap(nullptr, pg, PROT_READ, MAP_PRIVATE, fd, 0);
        if (file != MAP_FAILED) {
            check(!linker_vma::SetName(file, pg, linker_vma::kDataName), "file-backed mapping refused");
            munmap(file, pg);
        }
        close(fd);
    }

    munmap(base, span);

    printf(failures ? "vma_name_host: %d failure(s)\n" : "vma_name_host: ok\n", failures);
    return failures ? 1 : 0;
}
