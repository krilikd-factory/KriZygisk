#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>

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

struct Job { int (*use)(int *); int count, result; };

int main(int, char **argv) {
    pthread_key_create(&key, [](void *p) {
        auto *r = static_cast<Reg *>(p);
        r->fn(r->obj);
        delete r;
    });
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
