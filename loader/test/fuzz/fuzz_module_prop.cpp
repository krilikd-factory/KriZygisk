// K17: libFuzzer target for the ptrace monitor's module.prop reader (AppMonitor::
// prepare_environment in loader/src/ptracer/monitor_impl.cpp): it splits the installed
// module.prop around the description, strips status blocks an earlier run wrote, repairs
// joined lines and keeps versionCode, then update_status() writes the file back.
//
// The monitor sources are built as ptracer_host builds them (same shims, open()/write() routed
// through host_support.cpp, so /dev/krilikd_exec_gate is the fake and never a device node).
// run.sh places this binary at <dir>/mod/bin/, so get_module_dir() is <dir>/mod, and the work
// directory is <dir>/work: the input becomes <dir>/mod/module.prop for each run.
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <unistd.h>

#include <string>

#include "daemon.hpp"
#include "monitor.hpp"
#include "utils.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    static AppMonitor *monitor = [] {
        const char *work = getenv("KZ_FUZZ_TMP");
        zygiskd::Init(work ? work : "/tmp");
        return new AppMonitor();
    }();
    static const std::string prop = get_module_dir() + "/module.prop";
    int fd = open(prop.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return 0;
    if (size) (void) !write(fd, data, size);
    close(fd);
    (void) monitor->prepare_environment();
    return 0;
}
