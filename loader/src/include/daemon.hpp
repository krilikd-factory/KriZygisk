// C++ view of the zygiskd client. The protocol lives in C (zkd_daemon.h, common/daemon.c);
// these inline wrappers keep the C++ callers' types (std::string, std::vector, UniqueFd).
#pragma once

#include <limits.h>
#include <unistd.h>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "zkd_daemon.h"

#if defined(__LP64__)
#define LP_SELECT(lp32, lp64) lp64
#else
#define LP_SELECT(lp32, lp64) lp32
#endif

class UniqueFd {
    using Fd = int;

public:
    UniqueFd() = default;

    UniqueFd(Fd fd) : fd_(fd) {}

    ~UniqueFd() {
        if (fd_ >= 0) close(fd_);
    }

    // Disallow copy
    UniqueFd(const UniqueFd&) = delete;

    UniqueFd& operator=(const UniqueFd&) = delete;

    // Allow move
    UniqueFd(UniqueFd&& other) { std::swap(fd_, other.fd_); }

    UniqueFd& operator=(UniqueFd&& other) {
        std::swap(fd_, other.fd_);
        return *this;
    }

    // Implict cast to Fd
    operator const Fd&() const { return fd_; }

    int get() const { return fd_; }

private:
    Fd fd_ = -1;
};

namespace zygiskd {

// Zero a buffer in a way the optimizer may not drop (unlike plain memset on a dying local).
inline void secure_wipe(void* p, size_t n) {
    volatile unsigned char* v = static_cast<volatile unsigned char*>(p);
    while (n--) *v++ = 0;
}

struct Module {
    std::string name;
    UniqueFd memfd;

    Module() = default;
    inline explicit Module(std::string name, int memfd) : name(std::move(name)), memfd(memfd) {}
};

struct ZnPlanEntry {
    std::string lib_path;
    bool companion = false;
    UniqueFd lib_fd;

    ZnPlanEntry() = default;
    inline ZnPlanEntry(std::string path, bool comp, int fd)
        : lib_path(std::move(path)), companion(comp), lib_fd(fd) {}
};

enum class MountNamespace { Clean = ZKD_NS_CLEAN, Root = ZKD_NS_ROOT };

inline void Init(const char* path) { zkd_init(path); }

inline std::string GetTmpPath() {
    char buf[PATH_MAX];
    size_t n = zkd_tmp_path_copy(buf, sizeof(buf));
    std::string s(buf, n);
    secure_wipe(buf, n);
    return s;
}

// Work directory decoded onto the stack and wiped on destruction. For callers that run
// inside an app process (the injected libzygisk.so), where even a transient plaintext copy
// on the heap — as GetTmpPath()'s std::string briefly is — is worth avoiding.
class TmpPathBuf {
public:
    TmpPathBuf() : len_(zkd_tmp_path_copy(buf_, sizeof(buf_))) {}
    ~TmpPathBuf() { secure_wipe(buf_, sizeof(buf_)); }
    TmpPathBuf(const TmpPathBuf&) = delete;
    TmpPathBuf& operator=(const TmpPathBuf&) = delete;

    const char* c_str() const { return buf_; }
    size_t size() const { return len_; }
    bool empty() const { return len_ == 0; }

private:
    char buf_[PATH_MAX];
    size_t len_;
};

inline int Connect(uint8_t retry) { return zkd_connect(retry); }

inline bool PingHeartbeat() { return zkd_ping_heartbeat(); }

inline std::vector<Module> ReadModules(uid_t uid) {
    zkd_module* raw = nullptr;
    size_t n = zkd_read_modules(uid, &raw);
    // Sized up front and filled in place: one allocation as with reserve(), and no libc++
    // split-buffer relocation code instantiated for these move-only types.
    std::vector<Module> modules(n);
    for (size_t i = 0; i < n; i++) {
        modules[i].name = raw[i].name;
        modules[i].memfd = UniqueFd(raw[i].memfd);
    }
    zkd_free_modules(raw, n, false);  // the descriptors now belong to `modules`
    return modules;
}

inline uint32_t GetProcessFlags(uid_t uid) { return zkd_get_process_flags(uid); }

inline bool CacheMountNamespace(pid_t pid) { return zkd_cache_mount_namespace(pid); }

inline int UpdateMountNamespace(MountNamespace type) {
    return zkd_update_mount_namespace(static_cast<zkd_mount_namespace>(type));
}

inline int ConnectCompanion(size_t index) { return zkd_connect_companion(index); }

inline int ConnectZnCompanion(const std::string& lib_path) {
    return zkd_connect_zn_companion(lib_path.data(), lib_path.size());
}

inline bool RegisterZnCompanionBroker(const std::string& lib_path, int broker_fd) {
    return zkd_register_zn_companion_broker(lib_path.data(), lib_path.size(), broker_fd);
}

inline int ConnectZnCompanionViaBroker(int broker_fd) {
    return zkd_connect_zn_companion_via_broker(broker_fd);
}

inline std::vector<ZnPlanEntry> GetZnPlan(const std::string& process_name,
                                          const std::string& process_path, uint8_t retry = 1) {
    zkd_zn_plan_entry* raw = nullptr;
    size_t n = zkd_get_zn_plan(process_name.data(), process_name.size(), process_path.data(),
                               process_path.size(), retry, &raw);
    std::vector<ZnPlanEntry> entries(n);  // as in ReadModules
    for (size_t i = 0; i < n; i++) {
        entries[i].lib_path = raw[i].lib_path;
        entries[i].companion = raw[i].companion;
        entries[i].lib_fd = UniqueFd(raw[i].lib_fd);
    }
    zkd_free_zn_plan(raw, n, false);  // the descriptors now belong to `entries`
    return entries;
}

// The plan for a native service (ZN_OTHER): libraries as read-only system_file copies.
inline std::vector<ZnPlanEntry> GetZnFilePlan(const std::string& process_name,
                                              const std::string& process_path, uint8_t retry = 1) {
    zkd_zn_plan_entry* raw = nullptr;
    size_t n = zkd_get_zn_file_plan(process_name.data(), process_name.size(), process_path.data(),
                                    process_path.size(), retry, &raw);
    std::vector<ZnPlanEntry> entries(n);
    for (size_t i = 0; i < n; i++) {
        entries[i].lib_path = raw[i].lib_path;
        entries[i].companion = raw[i].companion;
        entries[i].lib_fd = UniqueFd(raw[i].lib_fd);
    }
    zkd_free_zn_plan(raw, n, false);
    return entries;
}

// Tells the daemon whether a ZN module's onModuleLoaded ran in this process.
inline void ReportZnModule(const std::string& lib_path, bool injected) {
    zkd_report_zn_module(lib_path.data(), lib_path.size(), injected);
}

inline int GetModuleDir(size_t index) { return zkd_get_module_dir(index); }

inline void ZygoteRestart() { zkd_zygote_restart(); }

inline void ReportLaunchTime(uint32_t us) { zkd_report_launch_time(us); }

inline void SystemServerStarted() { zkd_system_server_started(); }

inline int GetSharedMemoryFd() { return zkd_get_shared_memory_fd(); }

inline void UnmapSharedMemory() { zkd_unmap_shared_memory(); }

inline void ShmRevalidate() { zkd_shm_revalidate(); }

inline bool NoModuleFor(uid_t uid) { return zkd_no_module_for(uid); }

inline bool ReportModuleLoads(const char* reporter, const std::vector<const char*>& names,
                              const std::vector<uint8_t>& codes, const std::vector<uint32_t>& costs) {
    size_t n = names.size() < codes.size() ? names.size() : codes.size();
    return zkd_report_module_loads(reporter, names.data(), codes.data(), costs.size() >= n ? costs.data() : nullptr, n);
}

/// Asks the daemon to rebuild its module snapshot from disk, and waits for the result.
/// Synchronous on purpose: the rearm path must not inject against a stale snapshot.
inline bool RefreshModules() { return zkd_refresh_modules(); }
}  // namespace zygiskd
