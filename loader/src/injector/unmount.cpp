#include <sys/sysmacros.h>  // For makedev
#include <sys/types.h>

#include <cerrno>     // For errno
#include <cstring>    // For strerror
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include "logging.hpp"
#include "module.hpp"
#include "zygisk.hpp"

// Extremely fast inline string-to-int parser (avoids sscanf overhead)
static inline int fast_atoi(const char* str) {
    int val = 0;
    while (*str >= '0' && *str <= '9') {
        val = val * 10 + (*str++ - '0');
    }
    return val;
}

// Fast parser for major:minor device format
static inline bool parse_device(const char* str, unsigned int& maj, unsigned int& min) {
    maj = 0;
    min = 0;
    
    // Parse major
    while (*str >= '0' && *str <= '9') {
        maj = maj * 10 + (*str++ - '0');
    }
    if (*str != ':') return false;
    str++;
    
    // Parse minor
    while (*str >= '0' && *str <= '9') {
        min = min * 10 + (*str++ - '0');
    }
    return true;
}

// Use string_view for more efficient prefix checking
static bool starts_with(std::string_view str, std::string_view prefix) {
    return str.length() >= prefix.length() && str.compare(0, prefix.length(), prefix) == 0;
}

// Helper to extract the next token separated by a space
static std::string_view get_next_token(std::string_view& str) {
    size_t pos = str.find(' ');
    std::string_view token = str.substr(0, pos);
    if (pos != std::string_view::npos) {
        // Skip consecutive spaces
        size_t next_start = str.find_first_not_of(' ', pos);
        str = (next_start != std::string_view::npos) ? str.substr(next_start) : "";
    } else {
        str = "";
    }
    return token;
}

// mountinfo writes space, tab, newline and backslash in paths as \ooo (NyaZygisk 8a8e7bc).
static std::string unescape_mountinfo(std::string_view raw) {
    std::string out(raw);
    size_t w = 0;
    for (size_t i = 0; i < out.size(); ++w) {
        if (out[i] == '\\' && i + 3 < out.size() &&
            out[i + 1] >= '0' && out[i + 1] <= '3' && out[i + 2] >= '0' && out[i + 2] <= '7' &&
            out[i + 3] >= '0' && out[i + 3] <= '7') {
            out[w] = static_cast<char>(((out[i + 1] - '0') << 6) | ((out[i + 2] - '0') << 3) |
                                       (out[i + 3] - '0'));
            i += 4;
        } else {
            out[w] = out[i++];
        }
    }
    out.resize(w);
    return out;
}

static bool is_adb_path(std::string_view p) {
    return p == "/data/adb" || starts_with(p, "/data/adb/");
}

// A bind of the /adb or /data/adb tree (the root is relative to the filesystem's own root).
static bool is_adb_root(std::string_view r) {
    return r == "/adb" || starts_with(r, "/adb/") || is_adb_path(r);
}

// An overlayfs whose lower, upper, work or data layer lives under /data/adb (a module overlay).
// Overlay options escape ',' ':' and '\\' with a backslash; such paths are left as written,
// which only means a module path with a comma or colon in it is not recognized.
static bool is_adb_overlay(std::string_view type, std::string_view opts) {
    if (type != "overlay" && type != "overlayfs") return false;
    while (!opts.empty()) {
        size_t c = opts.find(',');
        std::string_view opt = opts.substr(0, c);
        opts = c == std::string_view::npos ? std::string_view() : opts.substr(c + 1);
        size_t eq = opt.find('=');
        if (eq == std::string_view::npos) continue;
        std::string_view key = opt.substr(0, eq), val = opt.substr(eq + 1);
        if (key == "lowerdir") {
            while (!val.empty()) {
                size_t k = val.find(':');
                if (is_adb_path(unescape_mountinfo(val.substr(0, k)))) return true;
                val = k == std::string_view::npos ? std::string_view() : val.substr(k + 1);
            }
        } else if ((key == "lowerdir+" || key == "datadir+" || key == "upperdir" ||
                    key == "workdir") && is_adb_path(unescape_mountinfo(val))) {
            return true;
        }
    }
    return false;
}

std::vector<mount_info> parse_mount_info(const char* pid) {
    std::string path = "/proc/";
    path += pid;
    path += "/mountinfo";

    // fopen/getline instead of std::ifstream: iostreams pull libc++'s locale into the binary.
    FILE* file = fopen(path.c_str(), "re");
    if (file == nullptr) {
        PLOGE("open %s", path.c_str());
        return {};
    }

    std::vector<mount_info> result;
    std::string line;
    
    // Pre-allocate some memory to avoid frequent reallocations
    // 150 is a reasonable estimate for the number of mounts on an Android system
    result.reserve(150); 

    char* raw_line = nullptr;
    size_t raw_cap = 0;
    ssize_t raw_len;
    while ((raw_len = getline(&raw_line, &raw_cap, file)) != -1) {
        if (raw_len > 0 && raw_line[raw_len - 1] == '\n') raw_len--;
        line.assign(raw_line, raw_len);
        size_t separator_pos = line.find(" - ");
        if (separator_pos == std::string::npos) {
            LOGE("malformed line (no ' - ' separator): %s", line.c_str());
            continue;
        }

        mount_info info = {};
        info.raw_info = line;

        std::string_view part1(line.c_str(), separator_pos);
        std::string_view part2(line.c_str() + separator_pos + 3);

        // 1. Parse the first part
        std::string_view id_sv = get_next_token(part1);
        std::string_view parent_sv = get_next_token(part1);
        std::string_view device_sv = get_next_token(part1);
        info.root = unescape_mountinfo(get_next_token(part1));
        info.target = unescape_mountinfo(get_next_token(part1));
        info.vfs_options = part1; // Remaining string is vfs_options

        // Parse integers using fast_atoi (avoids sscanf overhead)
        info.id = fast_atoi(id_sv.data());
        info.parent = fast_atoi(parent_sv.data());

        // Parse the "major:minor" string using fast parser
        unsigned int maj = 0, min = 0;
        if (!parse_device(device_sv.data(), maj, min)) {
            LOGE("malformed line (invalid device format): %s", line.c_str());
            continue;
        }
        info.device = makedev(maj, min);

        // 4. Parse the second part of the line.
        info.type = get_next_token(part2);
        info.source = unescape_mountinfo(get_next_token(part2));
        info.fs_options = part2; // Remaining string is fs_options

        result.push_back(std::move(info));
    }
    free(raw_line);
    fclose(file);
    return result;
}

std::vector<mount_info> check_zygote_traces(uint32_t info_flags, size_t round,
                                            const char* proc_target) {
    std::vector<mount_info> traces;

    auto mount_infos = parse_mount_info(proc_target != nullptr ? proc_target : "self");
    if (mount_infos.empty()) {
        LOGV("mount info is empty or could not be parsed.");
        return traces;
    }

    std::string_view mount_source_name, alt_source_name;

    if (info_flags & PROCESS_ROOT_IS_APATCH) {
        mount_source_name = "APatch";
        alt_source_name = "kpatch";
    } else if (info_flags & PROCESS_ROOT_IS_KSU) {
        mount_source_name = "KSU";
    } else if (info_flags & PROCESS_ROOT_IS_MAGISK) {
        mount_source_name = "magisk";
    } else {
        LOGE("could not determine root implementation, aborting unmount.");
        return traces;
    }

    // Images on loop devices mounted under /data/adb (a module image, a metamodule's image):
    // their bind mounts elsewhere name the loop device, not /data/adb. Any root can have them.
    std::vector<std::string_view> adb_loop_sources;
    for (const auto& info : mount_infos) {
        if (is_adb_path(info.target) && starts_with(info.source, "/dev/block/loop")) {
            adb_loop_sources.push_back(info.source);
            LOGV("detected loop device source under /data/adb: %s", info.source.c_str());
        }
    }

    std::vector<const mount_info*> found;
    for (const auto& info : mount_infos) {
        if (info.target == "/") continue;
        bool should_unmount = is_adb_path(info.target) || is_adb_root(info.root) ||
                              info.source == mount_source_name ||
                              (!alt_source_name.empty() && info.source == alt_source_name) ||
                              is_adb_overlay(info.type, info.fs_options);
        for (size_t i = 0; !should_unmount && i < adb_loop_sources.size(); i++)
            should_unmount = info.source == adb_loop_sources[i];

        if (should_unmount) {
            found.push_back(&info);
        }
    }

    if (found.empty()) {
        LOGV("no relevant mount points found to unmount.");
        return traces;
    }

    // Sort the collected traces by mount ID in descending order for safe unmounting. Mount IDs
    // are unique, so the order is fully determined; libc's qsort on the pointers replaces a
    // std::sort instantiation over mount_info (about 2.8 KB of code and unwind tables).
    qsort(found.data(), found.size(), sizeof(found[0]), [](const void* a, const void* b) {
        const unsigned int ia = (*static_cast<const mount_info* const*>(a))->id;
        const unsigned int ib = (*static_cast<const mount_info* const*>(b))->id;
        return ia > ib ? -1 : (ia < ib ? 1 : 0);
    });
    traces.reserve(found.size());
    for (const mount_info* info : found) traces.push_back(*info);

    LOGV("found %zu mounting traces in zygote [round: %zu].", traces.size(), round);

    return traces;
}
