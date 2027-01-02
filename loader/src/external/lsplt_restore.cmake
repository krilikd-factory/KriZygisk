# LSPlt's RestoreFunction() put back one GOT slot per mapping and dropped the request, so a symbol
# with a second slot (JUMP_SLOT plus an absolute one) kept calling into libzygisk after the restore.
# The submodule stays as it is; KriZygisk builds its lsplt.cc with this loop going over every slot.
# The idea is from HSSkyBoy/LSPlt@4086933 by NkBe. Also used by loader/test/zn_hook_host/run.sh:
#   cmake -DIN=<lsplt.cc> -DOUT=<file> -P lsplt_restore.cmake
function(kz_lsplt_restore in out)
    file(READ "${in}" src)
    string(REPLACE "for (const auto &[hooked_addr, original_addr] : info.hooks) {
                    // The `hooked_addr` is the Key"
        "for (auto kz_it = info.hooks.begin(); kz_it != info.hooks.end();) {
                    const auto [hooked_addr, original_addr] = *kz_it++;  // PatchPLTEntry erases it
                    // The `hooked_addr` is the Key" one "${src}")
    string(REPLACE "restored = PatchPLTEntry(hooked_addr, original_addr, nullptr);
                        res = restored && res;
                        break;"
        "const bool kz_ok = PatchPLTEntry(hooked_addr, original_addr, nullptr);
                        restored = restored || kz_ok;
                        res = kz_ok && res;" two "${one}")
    if(one STREQUAL src OR two STREQUAL one)
        message(FATAL_ERROR "LSPlt RestoreFunction changed; update loader/src/external/lsplt_restore.cmake")
    endif()
    file(CONFIGURE OUTPUT "${out}" CONTENT "${two}" @ONLY)
endfunction()
if(CMAKE_SCRIPT_MODE_FILE)
    kz_lsplt_restore("${IN}" "${OUT}")
endif()
