#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "linker.hpp"

extern "C" int __android_log_print(int, const char *, const char *, ...) { return 0; }

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

// Bionic's rule (linker.cpp, increment_dso_handle_reference_counter): a null handle is not
// counted, one that belongs to no library of the system linker ends the process.
struct Reg { void (*fn)(void *); void *obj; };
static pthread_key_t key; // not a thread_local: its own destructor would register here too
extern "C" __attribute__((visibility("default")))
int __cxa_thread_atexit_impl(void (*fn)(void *), void *obj, void *dso) {
    Dl_info i;
    if (dso != nullptr && dladdr(dso, &i) == 0) {
        fprintf(stderr, "Couldn't find soinfo by dso_handle=%p\n", dso);
        abort();
    }
    pthread_setspecific(key, new Reg{fn, obj});
    return 0;
}

static linker::Image *load(const char *path) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    linker::LoadError err{};
    auto *h = static_cast<linker::Image *>(linker::Dlopen(fd, "module", true, &err));
    close(fd);
    return h;
}

// syscr of this thread, as /proc/self/io of an app adds it up.
static long thread_syscr() {
    char b[512];
    int fd = open("/proc/thread-self/io", O_RDONLY | O_CLOEXEC);
    ssize_t n = fd >= 0 ? read(fd, b, sizeof(b) - 1) : -1;
    if (fd >= 0) close(fd);
    if (n <= 0) return -1;
    b[n] = 0;
    const char *p = strstr(b, "syscr: ");
    return p ? atol(p + 7) : -1;
}

// Image::Load reads the ELF and program headers in one pread when the table lies in the first
// 4 KiB; a file too short for either header is refused without touching memory past EOF.
static void header_reads(const char *path) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    linker::LoadError err{};
    long a = thread_syscr(), b = thread_syscr();
    auto *h = static_cast<linker::Image *>(linker::Dlopen(fd, "module", false, &err));
    long reads = (thread_syscr() - b) - (b - a);
    CHECK(h != nullptr);
    if (reads != 1) printf("header reads: %ld\n", reads);
    CHECK(reads == 1);
    if (h) CHECK(linker::Dlclose(h));

    std::vector<char> elf(64);
    CHECK(pread(fd, elf.data(), elf.size(), 0) == 64);
    close(fd);
    char tmpl[] = "/tmp/kz_linker_hdr.XXXXXX";
    int t = mkstemp(tmpl);
    unlink(tmpl);
    CHECK(write(t, elf.data(), 40) == 40);  // shorter than an ELF header
    CHECK(linker::Dlopen(t, "short", false, &err) == nullptr && err == linker::LoadError::kError);
    CHECK(ftruncate(t, 0) == 0 && pwrite(t, elf.data(), 64, 0) == 64);  // table past EOF
    CHECK(linker::Dlopen(t, "no-phdrs", false, &err) == nullptr && err == linker::LoadError::kError);
    close(t);
}

struct Job { int (*use)(int *); int count, result; };

int main(int, char **argv) {
    pthread_key_create(&key, [](void *p) {
        auto *r = static_cast<Reg *>(p);
        r->fn(r->obj);
        delete r;
    });
    header_reads(argv[1]);
    auto *plain = load(argv[1]);
    CHECK(plain != nullptr);
    if (!plain) return 1;
    CHECK(linker::Dlclose(plain)); // nothing registered: closes as before

    auto *h = load(argv[1]);
    CHECK(h != nullptr);
    Job j{reinterpret_cast<int (*)(int *)>(linker::Dlsym(h, "use_thread_local")), 0, -2};
    auto answer = reinterpret_cast<int (*)()>(linker::Dlsym(h, "answer"));
    CHECK(j.use != nullptr && answer != nullptr);
    pthread_t t;
    pthread_create(&t, nullptr, [](void *p) -> void * {
        auto *job = static_cast<Job *>(p);
        job->result = job->use(&job->count);
        return nullptr;
    }, &j);
    pthread_join(t, nullptr);
    CHECK(j.result == 0 && j.count == 1); // registered, and run at thread exit
    CHECK(!linker::Dlclose(h));           // a destructor may still be pending on some thread
    CHECK(linker::IsOurHandle(h) && answer() == 42);
    if (fails) return 1;
    printf("linker_tls_host: ok\n");
}
