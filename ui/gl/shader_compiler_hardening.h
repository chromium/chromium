// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Public cross-platform entry points for in-process GPU driver shader compiler
// allocator hardening. On Linux, these manage the allocator_shim hardener
// lifecycle and RAII compile scopes; on all other platforms, they compile to
// zero-overhead inline no-ops so callers do not need platform #ifdef guards.

#ifndef UI_GL_SHADER_COMPILER_HARDENING_H_
#define UI_GL_SHADER_COMPILER_HARDENING_H_

#include <stdint.h>

#include "build/build_config.h"
#include "ui/gl/gl_export.h"

namespace gl {

// Snapshot of Linux shader compiler hardener allocation activity.
struct LinuxShaderCompilerHardenerStats {
  uint64_t total_allocs = 0;
  uint64_t total_frees = 0;
  uint64_t live_allocs = 0;
  uint64_t peak_live_allocs = 0;
  uint64_t overflow_allocs = 0;
  uint64_t canary_sweeps = 0;
};

#if BUILDFLAG(IS_LINUX)

// Captures kernel VMA limit (/proc/sys/vm/max_map_count) and the GPU main
// thread ID before the Linux GPU seccomp-bpf sandbox engages. Safe to call at
// most once in GpuMain().
GL_EXPORT void PrepareLinuxShaderCompilerHardeningPreSandbox();

// Initializes the in-process hardened allocator, startup Crashpad crash keys,
// and allocator_shim dispatch if kLinuxShaderCompilerHardening is enabled.
// Skips installation (and records the corresponding UMA InitResult) when
// `is_software_renderer` is true.
GL_EXPORT void InitializeLinuxShaderCompilerHardening(
    bool is_software_renderer);

// Returns true iff the Linux shader compiler allocator shim has been installed
// and is active in this process.
GL_EXPORT bool IsLinuxShaderCompilerHardeningActive();

// Returns aggregate statistics for the installed hardener, or zeroes if
// inactive.
GL_EXPORT LinuxShaderCompilerHardenerStats
GetLinuxShaderCompilerHardenerStats();

// RAII scope that activates hardened heap allocations for the calling thread
// (and concurrent GPU driver worker threads) across shader compilation, program
// linking, and pipeline creation, and runs a bounded canary/quarantine sweep on
// exit. Non-copyable.
class GL_EXPORT ScopedLinuxShaderCompileGuard {
 public:
  explicit ScopedLinuxShaderCompileGuard(bool activate = true);
  ScopedLinuxShaderCompileGuard(const ScopedLinuxShaderCompileGuard&) = delete;
  ScopedLinuxShaderCompileGuard& operator=(
      const ScopedLinuxShaderCompileGuard&) = delete;
  ~ScopedLinuxShaderCompileGuard();

 private:
  bool active_ = false;
};

// Move-only RAII token keeping driver worker threads (such as Mesa's glthread)
// hardened across asynchronous compile/link calls that return before the driver
// thread executes them, without hardening the owning thread itself.
class GL_EXPORT ScopedAsyncLinuxShaderCompile {
 public:
  ScopedAsyncLinuxShaderCompile() = default;
  explicit ScopedAsyncLinuxShaderCompile(bool activate);
  ScopedAsyncLinuxShaderCompile(ScopedAsyncLinuxShaderCompile&& other) noexcept;
  ScopedAsyncLinuxShaderCompile& operator=(
      ScopedAsyncLinuxShaderCompile&& other) noexcept;
  ScopedAsyncLinuxShaderCompile(const ScopedAsyncLinuxShaderCompile&) = delete;
  ScopedAsyncLinuxShaderCompile& operator=(
      const ScopedAsyncLinuxShaderCompile&) = delete;
  ~ScopedAsyncLinuxShaderCompile();

  void Reset();
  bool is_active() const { return active_; }

 private:
  bool active_ = false;
};

#else  // !BUILDFLAG(IS_LINUX)

inline void PrepareLinuxShaderCompilerHardeningPreSandbox() {}
inline void InitializeLinuxShaderCompilerHardening(bool is_software_renderer) {}
inline constexpr bool IsLinuxShaderCompilerHardeningActive() {
  return false;
}
inline LinuxShaderCompilerHardenerStats GetLinuxShaderCompilerHardenerStats() {
  return {};
}

// No-op RAII scope on non-Linux platforms. Marked [[maybe_unused]] so callers
// can instantiate guards unconditionally without triggering -Wunused-variable.
class [[maybe_unused]] ScopedLinuxShaderCompileGuard {
 public:
  explicit ScopedLinuxShaderCompileGuard(bool activate = true) {}
  ScopedLinuxShaderCompileGuard(const ScopedLinuxShaderCompileGuard&) = delete;
  ScopedLinuxShaderCompileGuard& operator=(
      const ScopedLinuxShaderCompileGuard&) = delete;
  ~ScopedLinuxShaderCompileGuard() = default;
};

class [[maybe_unused]] ScopedAsyncLinuxShaderCompile {
 public:
  ScopedAsyncLinuxShaderCompile() = default;
  explicit ScopedAsyncLinuxShaderCompile(bool activate) {}
  ScopedAsyncLinuxShaderCompile(ScopedAsyncLinuxShaderCompile&&) noexcept =
      default;
  ScopedAsyncLinuxShaderCompile& operator=(
      ScopedAsyncLinuxShaderCompile&&) noexcept = default;
  ScopedAsyncLinuxShaderCompile(const ScopedAsyncLinuxShaderCompile&) = delete;
  ScopedAsyncLinuxShaderCompile& operator=(
      const ScopedAsyncLinuxShaderCompile&) = delete;
  ~ScopedAsyncLinuxShaderCompile() = default;

  void Reset() {}
  bool is_active() const { return false; }
};

#endif  // BUILDFLAG(IS_LINUX)

}  // namespace gl

#endif  // UI_GL_SHADER_COMPILER_HARDENING_H_
