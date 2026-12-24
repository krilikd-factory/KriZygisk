// Holds the other threads of this process away from a code range while it is patched.
//
// An inline hook rewrites the first instructions of a function. A thread executing those
// bytes at that moment can run a half-written instruction sequence. Before Dobby writes the
// patch (its only write to live code), Freeze signals every other thread, each one records
// its PC in the handler and waits there; if any PC is inside the patched range, the threads
// are let go and the attempt is retried. The patch is written only while no thread can be in
// it. Single-threaded processes (the usual case at module load) skip all of this.
//
// Fail-safe: when a thread does not answer in time (for example it blocks the signal) or a
// free signal cannot be found, Freeze holds nothing and the caller patches as before. The
// handler stays installed once used, so a signal still pending in some thread can never fall
// to the default action. Held threads release themselves after kMaxHoldMs whatever happens.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace quiesce {

constexpr int kAnswerTimeoutMs = 50;
constexpr int kMaxHoldMs = 1000;
constexpr int kAttempts = 5;

class Freeze {
public:
    Freeze(uintptr_t lo, uintptr_t hi);
    ~Freeze();
    Freeze(const Freeze &) = delete;
    Freeze &operator=(const Freeze &) = delete;

    // True when every other thread is held outside [lo, hi), or when there are none.
    bool held() const { return held_; }
    // Threads held (0 when the process has only this thread).
    int threads() const { return threads_; }
    // Attempts made (a thread was inside the range on each retry).
    int attempts() const { return attempts_; }

private:
    bool held_ = false;
    bool locked_ = false;
    int threads_ = 0;
    int attempts_ = 0;
};

// Patch target for the current thread (one at a time, under zn_hook's inline lock): DobbyCodePatch calls on [target, target + 64) are
// quiesced, and the target's page keeps its write permission (see prot_). Set around DobbyHook/DobbyDestroy only; other DobbyCodePatch calls (fresh
// trampoline memory nobody executes yet) stay plain.
class ScopedTarget {
public:
    explicit ScopedTarget(void *target);
    ~ScopedTarget();
    // A code patch of this scope was refused (see patch_code). Dobby does not look at what
    // its patch returns and reports success all the same, so the caller asks here.
#ifndef __riscv
    bool refused() const;

private:
    // DobbyHook makes the target's page r-x before it patches anything (Android). A page that
    // was writable (a 4 KiB-aligned ZN module's code and data on one 16 KiB page) gets its
    // r/w/x back when the scope ends.
    uintptr_t page_ = 0;
    int prot_ = 0;
#else
    // rv64hook writes its patches itself and reports their failure through its own result.
    bool refused() const { return false; }
#endif
};

// Whether `address` is the current thread's ScopedTarget.
bool is_target(void *address);

// The write Dobby's DobbyCodePatch does, with the page protection change checked: when the
// pages cannot be made writable (SELinux execmem/execmod, MDWE) nothing is written and the
// result is 1 (Dobby's kMemoryOperationError) instead of a fault on a read-only page; 0 when
// the bytes are in place. A patch of the ScopedTarget is written with the other threads held
// outside it. After a refusal every later patch of the same scope is refused too: Dobby writes
// its trampoline first and the hooked function last, so a hook whose trampoline could not be
// written never goes live.
// Not built for riscv64, where Dobby is not used.
int patch_code(void *address, const uint8_t *buffer, uint32_t size);

}  // namespace quiesce
