// Host test: the Zygote JNI table against real platform declarations.
// For every platform declaration in platforms.txt, the entry ART ends up with (the LAST enabled
// table entry with that name and signature: RegisterNatives binds in order) must exist and give
// every named argument the position the platform declares. And no (name, signature) group may
// have more than one enabled entry, on AOSP-based and on OneUI devices.
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#include "jni_sigs.hpp"
#include "jni_variants.hpp"

static std::vector<std::string> split(const std::string &s, char d) {
    std::vector<std::string> out; std::stringstream ss(s); std::string x;
    while (std::getline(ss, x, d)) out.push_back(x);
    return out;
}
// Java parameter name -> the table's argument name (only arguments the table names).
static const std::map<std::string, std::string> J2C = {
    {"uid", "uid"}, {"cgroupUid", "cgroup_uid"}, {"gid", "gid"}, {"gids", "gids"},
    {"runtimeFlags", "runtime_flags"}, {"rlimits", "rlimits"}, {"mountExternal", "mount_external"},
    {"seInfo", "se_info"}, {"niceName", "nice_name"}, {"fdsToClose", "fds_to_close"},
    {"fdsToIgnore", "fds_to_ignore"}, {"startChildZygote", "is_child_zygote"},
    {"instructionSet", "instruction_set"}, {"appDataDir", "app_data_dir"}, {"isTopApp", "is_top_app"},
    {"useFifoUi", "use_fifo_ui"}, {"pkgDataInfoList", "pkg_data_info_list"},
    {"allowlistedDataInfoList", "whitelisted_data_info_list"}, {"bindMountAppDataDirs", "mount_data_dirs"},
    {"bindMountAppStorageDirs", "mount_storage_dirs"}, {"bindMountSyspropOverrides", "mount_sysprop_overrides"},
    {"permittedCapabilities", "permitted_capabilities"}, {"effectiveCapabilities", "effective_capabilities"},
};

int main(int argc, char **argv) {
    int bad = 0, checked = 0;
    const size_t n = sizeof(zygote_sigs) / sizeof(zygote_sigs[0]);
    for (bool oneui : {false, true}) {
        for (size_t i = 0; i < n; i++) {
            int enabled = 0;
            for (size_t j = 0; j < n; j++)
                if (!strcmp(zygote_sigs[i].name, zygote_sigs[j].name) &&
                    !strcmp(zygote_sigs[i].signature, zygote_sigs[j].signature) &&
                    zygote_variant_enabled(zygote_sigs[j].variant, oneui)) enabled++;
            if (enabled > 1) {
                printf("FAIL %s: %s%s has %d enabled entries (last registered wins)\n",
                       oneui ? "oneui" : "aosp", zygote_sigs[i].name, zygote_sigs[i].variant, enabled);
                bad++;
            }
        }
    }
    std::ifstream in(argc > 1 ? argv[1] : "platforms.txt");
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        auto f = split(line, '|');
        if (f.size() == 4 && line.back() == '|') f.emplace_back();  // an empty last field
        if (f.size() != 5) { printf("FAIL bad fixture line: %s\n", line.c_str()); bad++; continue; }
        const bool oneui = f[1] == "1";
        int win = -1;
        for (size_t j = 0; j < n; j++)
            if (f[2] == zygote_sigs[j].name && f[3] == zygote_sigs[j].signature &&
                zygote_variant_enabled(zygote_sigs[j].variant, oneui)) win = (int) j;
        if (win < 0) { printf("FAIL %s: %s%s has no enabled table entry\n", f[0].c_str(), f[2].c_str(), f[3].c_str()); bad++; continue; }
        // Rows read from a compiled framework.jar (tools/framework_sigs) have no parameter
        // names: a dex keeps none for native methods. The signature alone is checked for them.
        if (f[4].empty()) { checked++; continue; }
        auto jp = split(f[4], ','), cp = split(zygote_sigs[win].params, ',');
        if (jp.size() != cp.size()) { printf("FAIL %s: %s arity %zu vs %zu\n", f[0].c_str(), f[2].c_str(), jp.size(), cp.size()); bad++; continue; }
        for (size_t k = 0; k < jp.size(); k++) {
            auto it = J2C.find(jp[k]);
            if (it == J2C.end()) continue;   // platform arguments the API has no field for
            if (cp[k][0] == '_') continue;   // the table deliberately leaves it unnamed (Anon)
            if (cp[k] != it->second) {
                printf("FAIL %s: %s -> entry %d (%s): argument %zu is %s in the platform, %s in the table\n",
                       f[0].c_str(), f[2].c_str(), win, zygote_sigs[win].variant, k, jp[k].c_str(), cp[k].c_str());
                bad++;
            }
        }
        checked++;
    }
    if (bad) printf("jni_sigs_host: %d failure(s), %d declarations checked\n", bad, checked);
    else printf("jni_sigs_host: all passed, %d platform declarations, %zu table entries\n", checked, n);
    return bad ? 1 : 0;
}
