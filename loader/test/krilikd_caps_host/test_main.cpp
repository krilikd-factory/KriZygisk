// Prints what krilikd_caps.hpp reads from each file given: "<file> <valid> <contract>
// <EXECGATE yes|no> <stack_id or ->". run.sh compares the lines with the kernel's index.json.
#include <cstdio>

#include "krilikd_caps.hpp"

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        krilikd_caps::Caps c = krilikd_caps::load(argv[i]);
        std::printf("%s %d %d %s %s\n", argv[i], c.valid, c.contract, c.execgate ? "yes" : "no",
                    c.stack_id.empty() ? "-" : c.stack_id.c_str());
    }
    // A missing file is not an error: nothing is known.
    krilikd_caps::Caps none = krilikd_caps::load("/nonexistent/krilikd/caps");
    return none.valid || none.execgate ? 1 : 0;
}
