#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

#include "zkd_misc.h"

void zkd_file_readline(bool trim, FILE *fp, bool (*fn)(const char *line, size_t len, void *ctx),
                       void *ctx) {
    size_t cap = 1024;
    char *buf = malloc(cap);
    if (buf == NULL) return;
    ssize_t read;
    while ((read = getline(&buf, &cap, fp)) >= 0) {
        char *start = buf;
        if (trim) {
            while (read && strchr("\n\r ", buf[read - 1]) != NULL && buf[read - 1] != '\0') --read;
            buf[read] = '\0';
            while (*start == ' ') ++start;
        }
        // The old std::string_view(const char *) callback saw the line up to its first NUL.
        if (!fn(start, strlen(start), ctx)) break;
    }
    free(buf);
}
