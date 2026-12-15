// K17: libFuzzer target for libzygisk's one config.prop reader (config_prop::scan, used for the
// feature toggles and the PLT engine choice). run.sh points WORK_DIRECTORY at a scratch dir.
#include <fcntl.h>
#include <stdint.h>
#include <unistd.h>

#include "config_prop.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    int fd = open(config_prop::kPath, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return 0;
    if (size) (void) !write(fd, data, size);
    close(fd);
    static const char *const needles[] = {"anonymous_memory=1", "custom_linker=1", "plt_engine=lsplt",
                                          "plt_engine=bytehook", "plt_engine=yukiplt"};
    (void) config_prop::scan(needles, 5, false);
    (void) config_prop::scan(needles + 2, 3, true);
    return 0;
}
