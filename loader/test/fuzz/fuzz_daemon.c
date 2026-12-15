// K17: libFuzzer target for the daemon's text and protocol parsers (loader/src/daemon, the
// portable part that zygiskd_host also builds). The first input byte picks the parser:
//   0 config.prop switches   1 /proc/<pid>/mountinfo   2 zn_modules.txt targets
//   3 modules.status text     4 a request on the control socket (strings, sizes, bytes)
//   5 launch.status from a ring of samples
// Built with ASan + UBSan by run.sh; a crash, a leak or undefined behaviour is a finding.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "zd.h"

const char *zd_log_tag = "zygiskd-fuzz";

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (size < 1) return 0;
    const char *t = (const char *) data + 1;
    size_t n = size - 1;
    switch (data[0] % 6) {
        case 0:
            (void) zd_parse_denylist_mode(t, n);
            (void) zd_parse_dmesg_log(t, n);
            (void) zd_parse_zygisk_only(t, n);
            (void) zd_cfg_pick(t, n, "a=1\0b=\0\0");
            break;
        case 1: {
            struct zd_mount *m = NULL;
            size_t c = 0;
            if (zd_mountinfo_parse(t, n, &m, &c)) zd_mountinfo_free(m, c);
            break;
        }
        case 2: {
            struct strv u = {0};
            free(zd_zn_describe(t, n, &u));
            strv_free(&u);
            break;
        }
        case 3: {
            // Up to 8 NUL-separated module names with a result code each, one suspended name.
            char *buf = malloc(n + 1);
            memcpy(buf, t, n);
            buf[n] = '\0';
            struct zd_load_entry r[8];
            size_t nr = 0;
            for (char *p = buf; p < buf + n && nr < 8; p += strlen(p) + 1) r[nr++] = (struct zd_load_entry){p, (uint8_t) (nr % 4 + 1)};  // the daemon stores only known codes
            struct strv s = {0};
            if (nr) strv_push(&s, r[0].name);
            free(zd_modules_status_text(nr ? r[nr - 1].name : "", r, nr, &s, &s));
            strv_free(&s);
            free(buf);
            break;
        }
        case 4: {
            int sv[2];
            if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) != 0) return 0;
            if (n > 65536) n = 65536;  // fits the socket buffer: one write, no reader needed
            if (n) (void) !write(sv[1], t, n);
            close(sv[1]);
            for (;;) {
                uint8_t op;
                if (!zd_read_u8(sv[0], &op)) break;
                if (op % 3 == 0) {
                    size_t l;
                    char *s = zd_read_string(sv[0], &l);
                    if (s == NULL) break;
                    free(s);
                } else if (op % 3 == 1) {
                    size_t v;
                    if (!zd_read_usize(sv[0], &v)) break;
                } else {
                    uint32_t v;
                    if (!zd_read_u32(sv[0], &v)) break;
                }
            }
            close(sv[0]);
            break;
        }
        case 5: {
            uint32_t ring[ZD_LAUNCH_WINDOW] = {0};
            uint32_t total = 0;
            if (n >= 4) memcpy(&total, t, 4), t += 4, n -= 4;
            memcpy(ring, t, n < sizeof(ring) ? n : sizeof(ring));
            free(zd_launch_status_text(ring, total));
            break;
        }
    }
    return 0;
}
