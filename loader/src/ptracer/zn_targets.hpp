#pragma once

#include <dirent.h>
#include <elf.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

// ZN modules in native services (zn_services=1, off by default; NyaZygisk b0e1477): which
// programs the monitor halts and hands to the injector with --zn-other. The rules are the
// first token of each zn_modules.txt line, `name=<basename>` or `path=<program>`; Zygote,
// hyos_spawner and init are never service targets (the first two have their own path, init
// is never injected). The daemon decides again per program (GetZnFilePlan), so a rule here
// only costs a short halt of a program no module ends up loading into.
namespace zn_targets {

struct Targets {
    std::vector<std::string> names;  // basenames
    std::vector<std::string> paths;  // as written and, where different, resolved
    bool empty() const { return names.empty() && paths.empty(); }
};

inline bool is_reserved(std::string_view rule) {
    static constexpr std::string_view kReserved[] = {
        "name=zygote",          "name=zygote64",        "name=zygote32",
        "name=app_process",     "name=app_process32",   "name=app_process64",
        "name=hyos_spawner",    "name=init",            "path=/init",
        "path=/system/bin/init", "path=/system/bin/app_process",
        "path=/system/bin/app_process32", "path=/system/bin/app_process64",
        "path=/system_ext/bin/hyos_spawner", "path=/system/bin/hyos_spawner",
    };
    for (auto r : kReserved)
        if (rule == r) return true;
    return false;
}

inline void add_unique(std::vector<std::string> &v, std::string s) {
    for (const auto &e : v)
        if (e == s) return;
    v.push_back(std::move(s));
}

// One zn_modules.txt: the first token of every line with at least two tokens.
inline void parse_rules(std::string_view content, Targets &out) {
    while (!content.empty()) {
        size_t nl = content.find('\n');
        std::string_view line = content.substr(0, nl);
        content = nl == std::string_view::npos ? std::string_view{} : content.substr(nl + 1);
        auto skip_ws = [](std::string_view &s) {
            while (!s.empty() && (s[0] == ' ' || s[0] == '\t' || s[0] == '\r')) s.remove_prefix(1);
        };
        auto token = [&](std::string_view &s) {
            skip_ws(s);
            size_t i = 0;
            while (i < s.size() && s[i] != ' ' && s[i] != '\t' && s[i] != '\r') ++i;
            std::string_view t = s.substr(0, i);
            s.remove_prefix(i);
            return t;
        };
        std::string_view first = token(line);
        std::string_view second = token(line);
        if (first.empty() || second.empty() || is_reserved(first)) continue;
        if (first.starts_with("name=") && first.size() > 5) {
            std::string_view n = first.substr(5);
            if (n.find('/') == std::string_view::npos) add_unique(out.names, std::string(n));
        } else if (first.starts_with("path=") && first.size() > 6 && first[5] == '/') {
            std::string p(first.substr(5));
            char resolved[PATH_MAX];
            if (realpath(p.c_str(), resolved) != nullptr && p != resolved) {
                if (!is_reserved("path=" + std::string(resolved))) add_unique(out.paths, resolved);
            }
            add_unique(out.paths, std::move(p));
        }
    }
}

inline std::string read_small_file(const std::string &path, size_t max = 64 * 1024) {
    std::string out;
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return out;
    char buf[4096];
    ssize_t n;
    while (out.size() < max && (n = read(fd, buf, sizeof(buf))) > 0) out.append(buf, static_cast<size_t>(n));
    close(fd);
    return out;
}

// Every enabled module's rules under modules_root (/data/adb/modules).
inline Targets load(const std::string &modules_root) {
    Targets t;
    DIR *d = opendir(modules_root.c_str());
    if (d == nullptr) return t;
    while (auto *e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        const std::string dir = modules_root + "/" + e->d_name;
        if (access((dir + "/disable").c_str(), F_OK) == 0 || access((dir + "/remove").c_str(), F_OK) == 0)
            continue;
        const std::string content = read_small_file(dir + "/zn_modules.txt");
        if (!content.empty()) parse_rules(content, t);
    }
    closedir(d);
    return t;
}

inline bool matches(const Targets &t, std::string_view program) {
    for (const auto &p : t.paths)
        if (program == p) return true;
    size_t slash = program.rfind('/');
    std::string_view base = slash == std::string_view::npos ? program : program.substr(slash + 1);
    for (const auto &n : t.names)
        if (base == n) return true;
    return false;
}

// For the exec gate, which watches paths: the path rules, and the usual homes of a name rule.
inline std::vector<std::string> watch_paths(const Targets &t) {
    std::vector<std::string> out = t.paths;
    static constexpr const char *kDirs[] = {"/system/bin/", "/system_ext/bin/", "/product/bin/",
                                            "/vendor/bin/", "/vendor/bin/hw/", "/odm/bin/"};
    for (const auto &n : t.names) {
        for (const char *d : kDirs) {
            std::string p = std::string(d) + n;
            if (access(p.c_str(), X_OK) != 0) continue;
            add_unique(out, p);
            char resolved[PATH_MAX];
            if (realpath(p.c_str(), resolved) != nullptr) add_unique(out, resolved);
        }
    }
    return out;
}

// The tracer serves its own ABI only: a 32-bit service next to a 64-bit monitor is skipped.
inline bool elf_class_matches_self(int pid) {
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/exe", pid);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    unsigned char ident[EI_NIDENT] = {};
    ssize_t n = pread(fd, ident, sizeof(ident), 0);
    close(fd);
    if (n != static_cast<ssize_t>(sizeof(ident)) || memcmp(ident, ELFMAG, SELFMAG) != 0) return false;
#if defined(__LP64__)
    return ident[EI_CLASS] == ELFCLASS64;
#else
    return ident[EI_CLASS] == ELFCLASS32;
#endif
}

}  // namespace zn_targets
