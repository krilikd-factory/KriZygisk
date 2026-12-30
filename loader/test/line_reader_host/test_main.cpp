#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>

#include "line_reader.hpp"

extern "C" {  // hygiene.cpp's logcat calls
int __android_log_vprint(int, const char *, const char *, va_list) { return 0; }
int __android_log_write(int, const char *, const char *) { return 0; }
}

static int bad = 0, checks = 0;
static void check(bool ok, const char *what) {
    ++checks;
    if (!ok) { std::printf("FAIL %s\n", what); ++bad; }
}

static void put(const char *path, const std::string &text) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0 || write(fd, text.data(), text.size()) != static_cast<ssize_t>(text.size())) abort();
    close(fd);
}

static std::vector<std::string> ours(const char *path) {
    std::vector<std::string> v;
    LineReader in(path);
    size_t len;
    while (const char *l = in.next(&len)) v.emplace_back(l, len);
    return v;
}

static std::vector<std::string> stdio(const char *path) {
    std::vector<std::string> v;
    FILE *f = fopen(path, "re");
    char *l = nullptr;
    size_t cap = 0;
    ssize_t n;
    while (f && (n = getline(&l, &cap, f)) >= 0) {
        if (n > 0 && l[n - 1] == '\n') --n;
        v.emplace_back(l, static_cast<size_t>(n));
    }
    free(l);
    if (f) fclose(f);
    return v;
}

#ifndef NO_HEAP_SCAN
// How often the marker, stored here inverted so that this program holds no copy, is in [heap].
static int in_heap() {
    static const unsigned char inv[] = {(unsigned char) ~'k', (unsigned char) ~'Z', (unsigned char) ~'m',
                                        (unsigned char) ~'A', (unsigned char) ~'r', (unsigned char) ~'K'};
    uintptr_t lo = 0, hi = 0;
    {
        char buf[8192];
        int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
        std::string all;
        ssize_t n;
        while ((n = read(fd, buf, sizeof(buf))) > 0) all.append(buf, static_cast<size_t>(n));
        close(fd);
        size_t h = all.find("[heap]"), s = all.rfind('\n', h) + 1;
        if (h == std::string::npos || sscanf(all.c_str() + s, "%lx-%lx", &lo, &hi) != 2) return -1;
    }
    int found = 0;
    for (auto p = reinterpret_cast<const unsigned char *>(lo); p + 6 <= reinterpret_cast<const unsigned char *>(hi); ++p) {
        int i = 0;
        while (i < 6 && p[i] == static_cast<unsigned char>(~inv[i])) ++i;
        found += i == 6;
    }
    return found;
}
#endif

int main(int, char **argv) {
    const char *path = argv[1];
    std::string big(5000, 'x'), edge(4095, 'e');
    const std::string files[] = {"", "\n", "a", "a\n", "a\nb", "\n\na\n\n", edge + "\n" + edge + "\nz\n",
                                 std::string(4096, 'f') + "\n", big + "\n" + big + big + "\nlast",
                                 std::string(511, 'c') + "\n" + std::string(512, 'd') + "\n"};
    for (const auto &f : files) {
        put(path, f);
        check(ours(path) == stdio(path), "lines differ from getline()");
    }
    check(ours("/nonexistent/x").empty() && !LineReader("/nonexistent/x"), "missing file");
    check(!ours("/proc/self/maps").empty(), "/proc/self/maps");
    // A directory opens, but read() fails: no line and no endless loop.
    check(ours("/").empty(), "read error");
    int a = open("/", O_RDONLY | O_CLOEXEC);
    close(a);
    { LineReader in(path); in.next(); }
    int b = open("/", O_RDONLY | O_CLOEXEC);
    close(b);
    check(a == b, "descriptor leak");
#ifndef NO_HEAP_SCAN
    {
        // Lines of growing length with the marker, built in a static buffer.
        static char text[64 * 1024];
        size_t n = 0;
        for (int i = 0; i < 40; ++i) {
            memset(text + n, '.', static_cast<size_t>(60 + i * 40));
            n += static_cast<size_t>(60 + i * 40);
            for (char c : {'k', 'Z', 'm', 'A', 'r', 'K'}) text[n++] = c;
            memcpy(text + n, "/libzygisk.so\n", 14);
            n += 14;
        }
        int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        if (fd < 0 || write(fd, text, n) != static_cast<ssize_t>(n)) abort();
        close(fd);
        memset(text, 0, sizeof(text));
    }
    check(in_heap() == 0, "the test itself left the marker in the heap");
    size_t lines = 0;
    { LineReader in(path); while (in.next()) ++lines; }
    check(lines == 40 && in_heap() == 0, "LineReader left file text in the heap");
    {
        FILE *f = fopen(path, "re");
        char *l = nullptr;
        size_t cap = 0;
        while (getline(&l, &cap, f) > 0) {}
        free(l);
        fclose(f);
    }
    // The control: without it the check above could pass because the scan sees nothing.
    int left = in_heap();
    std::printf("stdio leaves %d copies in the freed heap, LineReader 0\n", left);
    check(left > 0, "control: stdio left nothing, the scan proves nothing");
#endif
    std::printf("line_reader_host: %d checks, %d failed\n", checks, bad);
    return bad != 0;
}
