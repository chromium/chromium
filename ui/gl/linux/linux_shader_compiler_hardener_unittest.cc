// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gl/linux/linux_shader_compiler_hardener.h"

#include <malloc.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <unistd.h>

#include <atomic>
#include <string>
#include <vector>

#include "base/compiler_specific.h"
#include "base/memory/page_size.h"
#include "base/synchronization/waitable_event.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/threading/simple_thread.h"
#include "partition_alloc/buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gl/shader_compiler_hardening.h"

namespace gl {
namespace {

#if PA_BUILDFLAG(USE_ALLOCATOR_SHIM) && PA_BUILDFLAG(USE_PARTITION_ALLOC) && \
    !PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)
#define LINUX_SHADER_HARDENER_TESTS_ENABLED 1
#else
#define LINUX_SHADER_HARDENER_TESTS_ENABLED 0
#endif

TEST(LinuxShaderCompilerHardenerTest, ThreadNameClassification) {
  // Dedicated Mesa shader worker threads are always hardened.
  EXPECT_EQ(ClassifyThreadNameForTesting("radeonsi:sh0", false), 2);
  EXPECT_EQ(ClassifyThreadNameForTesting("radeonsi:shlo0", false), 2);
  EXPECT_EQ(ClassifyThreadNameForTesting("iris:sh0", false), 2);
  EXPECT_EQ(ClassifyThreadNameForTesting("zink_comp0", false), 2);
  EXPECT_EQ(ClassifyThreadNameForTesting("shader_worker", false), 2);

  // CrGpuMain is Chrome infra only on the real GPU main thread; child threads
  // still inheriting "CrGpuMain" before pthread_setname_np() return 0.
  EXPECT_EQ(ClassifyThreadNameForTesting("CrGpuMain", true), -1);
  EXPECT_EQ(ClassifyThreadNameForTesting("CrGpuMain", false), 0);

  // Chromium infrastructure threads are excluded outside explicit guards.
  EXPECT_EQ(ClassifyThreadNameForTesting("Chrome_ChildIOThread", false), -1);
  EXPECT_EQ(ClassifyThreadNameForTesting("ThreadPoolForeground", false), -1);
  EXPECT_EQ(ClassifyThreadNameForTesting("GpuWatchdog", false), -1);
  EXPECT_EQ(ClassifyThreadNameForTesting("VizCompositor", false), -1);

  // Generic driver worker threads are hardened during active compile scopes.
  EXPECT_EQ(ClassifyThreadNameForTesting("gallium_drv", false), 1);
  EXPECT_EQ(ClassifyThreadNameForTesting("glthread", false), 1);
  EXPECT_EQ(ClassifyThreadNameForTesting("chrome:gl0", false), 1);
  EXPECT_EQ(ClassifyThreadNameForTesting("nvidia_worker", false), 1);
}

#if LINUX_SHADER_HARDENER_TESTS_ENABLED

GuardedPageAllocator::ScopedPtr CreateDefaultAllocator() {
  return GuardedPageAllocator::Create(
      GuardedPageAllocator::ConfigForMaxMapCount(65530u));
}

TEST(LinuxShaderCompilerHardenerTest, GuardedPagesBasicLifecycle) {
  GuardedPageAllocator::ScopedPtr alloc = CreateDefaultAllocator();
  ASSERT_NE(alloc, nullptr);

  const std::string bounds = alloc->FormatPoolBounds();
  EXPECT_NE(bounds.find("S:0x"), std::string::npos);
  EXPECT_NE(bounds.find("M:0x"), std::string::npos);
  EXPECT_NE(bounds.find("L:0x"), std::string::npos);

  void* p = alloc->Alloc(96u);
  ASSERT_NE(p, nullptr);
  EXPECT_TRUE(alloc->PointerIsMine(p));
  EXPECT_EQ(alloc->GetSizeEstimate(p), 96u);

  // Payload must be zero-initialized.
  auto* bytes = static_cast<uint8_t*>(p);
  for (size_t i = 0u; i < 96u; ++i) {
    EXPECT_EQ(UNSAFE_BUFFERS(bytes[i]), 0u);
  }
  UNSAFE_BUFFERS(memset(p, 0x42, 96u));

  // Realloc preserves requested alignment, existing bytes, and zero-fills tail.
  void* grown = alloc->Realloc(p, 256u, /*alignment=*/64u);
  ASSERT_NE(grown, nullptr);
  EXPECT_NE(grown, p);
  EXPECT_EQ(reinterpret_cast<uintptr_t>(grown) % 64u, 0u);
  EXPECT_TRUE(alloc->PointerIsMine(grown));
  EXPECT_EQ(alloc->GetSizeEstimate(grown), 256u);
  auto* grown_bytes = static_cast<uint8_t*>(grown);
  for (size_t i = 0u; i < 96u; ++i) {
    EXPECT_EQ(UNSAFE_BUFFERS(grown_bytes[i]), 0x42u);
  }
  for (size_t i = 96u; i < 256u; ++i) {
    EXPECT_EQ(UNSAFE_BUFFERS(grown_bytes[i]), 0u);
  }

  alloc->OnCompileScopeExit();
  alloc->Free(grown);

  // Zero-size and aligned allocations.
  void* z = alloc->Alloc(0u);
  ASSERT_NE(z, nullptr);
  EXPECT_TRUE(alloc->PointerIsMine(z));
  alloc->Free(z);

  void* aligned = alloc->Alloc(128u, /*alignment=*/64u);
  ASSERT_NE(aligned, nullptr);
  EXPECT_EQ(reinterpret_cast<uintptr_t>(aligned) % 64u, 0u);
  alloc->Free(aligned);
}

TEST(LinuxShaderCompilerHardenerTest, PartitionOverflowPoolLifecycle) {
  GuardedPageAllocator::ScopedPtr alloc = CreateDefaultAllocator();
  ASSERT_NE(alloc, nullptr);

  // Alignment > page_size (within PartitionAlloc's max supported alignment on
  // both 4 KiB and 64 KiB page systems) routes directly to the overflow pool.
  const size_t overflow_align = base::GetPageSize() * 2u;
  void* p = alloc->Alloc(128u, overflow_align);
  ASSERT_NE(p, nullptr);
  EXPECT_TRUE(alloc->PointerIsMine(p));
  EXPECT_EQ(reinterpret_cast<uintptr_t>(p) % overflow_align, 0u);
  EXPECT_GE(alloc->GetSizeEstimate(p), 128u);

  auto* bytes = static_cast<uint8_t*>(p);
  for (size_t i = 0u; i < 128u; ++i) {
    EXPECT_EQ(UNSAFE_BUFFERS(bytes[i]), 0u);
  }
  UNSAFE_BUFFERS(memset(p, 0x5A, 128u));

  void* grown = alloc->Realloc(p, 256u, overflow_align);
  ASSERT_NE(grown, nullptr);
  EXPECT_TRUE(alloc->PointerIsMine(grown));
  EXPECT_EQ(reinterpret_cast<uintptr_t>(grown) % overflow_align, 0u);
  auto* grown_bytes = static_cast<uint8_t*>(grown);
  for (size_t i = 0u; i < 128u; ++i) {
    EXPECT_EQ(UNSAFE_BUFFERS(grown_bytes[i]), 0x5Au);
  }
  for (size_t i = 128u; i < 256u; ++i) {
    EXPECT_EQ(UNSAFE_BUFFERS(grown_bytes[i]), 0u);
  }

  const LinuxShaderCompilerHardenerStats stats = alloc->GetStats();
  EXPECT_GE(stats.overflow_allocs, 2u);
  alloc->Free(grown);
}

TEST(LinuxShaderCompilerHardenerTest,
     AdaptiveSamplingPreservesGuardSlotsUnderPinning) {
  GuardedPageAllocator::Config cfg;
  cfg.small_slots = 64u;
  cfg.medium_slots = 8u;
  cfg.large_slots = 4u;
  GuardedPageAllocator::ScopedPtr alloc = GuardedPageAllocator::Create(cfg);
  ASSERT_NE(alloc, nullptr);

  // Pin 8x the small-tier capacity (simulating many live linked programs).
  std::vector<void*> pinned;
  pinned.reserve(512u);
  for (size_t i = 0u; i < 512u; ++i) {
    void* p = alloc->Alloc(64u);
    ASSERT_NE(p, nullptr);
    pinned.push_back(p);
  }
  const LinuxShaderCompilerHardenerStats after_pin = alloc->GetStats();
  const uint64_t guarded_pinned =
      after_pin.total_allocs - after_pin.overflow_allocs;
  // Adaptive sampling must have kicked in once >50% of slots were pinned so
  // the tier was not completely exhausted.
  EXPECT_LT(guarded_pinned, cfg.small_slots);
  EXPECT_GT(after_pin.overflow_allocs, 0u);

  // Subsequent compiles must still receive guard-page slots rather than 0%.
  // Iterate 2048 times (> maximum adaptive sampling interval 2*1024 - 1 = 2047)
  // so at least one guarded allocation is guaranteed whenever fifo_count > 0.
  uint64_t later_guarded = 0u;
  for (size_t i = 0u; i < 2048u; ++i) {
    const uint64_t overflow_before = alloc->GetStats().overflow_allocs;
    void* p = alloc->Alloc(64u);
    ASSERT_NE(p, nullptr);
    if (alloc->GetStats().overflow_allocs == overflow_before) {
      ++later_guarded;
    }
    alloc->Free(p);
  }
  EXPECT_GT(later_guarded, 0u);

  // Releasing pinned allocations restores full 100% guard-page coverage.
  for (void* p : pinned) {
    alloc->Free(p);
  }
  const uint64_t overflow_before_recovery = alloc->GetStats().overflow_allocs;
  for (size_t i = 0u; i < 16u; ++i) {
    void* p = alloc->Alloc(64u);
    ASSERT_NE(p, nullptr);
    alloc->Free(p);
  }
  EXPECT_EQ(alloc->GetStats().overflow_allocs, overflow_before_recovery);
}

TEST(LinuxShaderCompilerHardenerTest,
     ScopedAsyncCompileHardensDriverWorkerThread) {
  ASSERT_TRUE(InstallLinuxShaderHardenerForTesting());
  struct ScopedUninstall {
    ~ScopedUninstall() { UninstallLinuxShaderHardenerForTesting(); }
  } uninstall_guard;

  // Emulate a Mesa glthread (`chrome:gl0`) executing queued work after the main
  // thread's synchronous compile/link guard has closed while a
  // ScopedAsyncLinuxShaderCompile token remains active.
  class WorkerDelegate : public base::DelegateSimpleThread::Delegate {
   public:
    void Run() override {
      prctl(PR_SET_NAME, "chrome:gl0", 0, 0, 0);
      worker_ready.Signal();
      start_active_alloc.Wait();
      {
        const uint64_t before =
            GetLinuxShaderCompilerHardenerStats().total_allocs;
        void* p = malloc(128u);
        if (p) {
          *static_cast<volatile uint8_t*>(p) = 0x77;
          free(p);
        }
        worker_alloc_active_ok.store(
            GetLinuxShaderCompilerHardenerStats().total_allocs > before,
            std::memory_order_release);
      }
      active_alloc_done.Signal();
      start_idle_alloc.Wait();
      {
        const uint64_t before =
            GetLinuxShaderCompilerHardenerStats().total_allocs;
        void* p = malloc(128u);
        if (p) {
          *static_cast<volatile uint8_t*>(p) = 0x88;
          free(p);
        }
        worker_alloc_idle_ok.store(
            GetLinuxShaderCompilerHardenerStats().total_allocs == before,
            std::memory_order_release);
      }
    }

    base::WaitableEvent worker_ready;
    base::WaitableEvent start_active_alloc;
    base::WaitableEvent active_alloc_done;
    base::WaitableEvent start_idle_alloc;
    std::atomic<bool> worker_alloc_active_ok = false;
    std::atomic<bool> worker_alloc_idle_ok = false;
  };

  // First verify the calling thread itself is NOT hardened while only
  // ScopedAsyncLinuxShaderCompile is active (before spawning the worker thread
  // so no concurrent thread allocations can race on global stats).
  {
    ScopedAsyncLinuxShaderCompile async_token(/*activate=*/true);
    ASSERT_TRUE(async_token.is_active());

    const uint64_t main_before =
        GetLinuxShaderCompilerHardenerStats().total_allocs;
    void* main_p = malloc(128u);
    ASSERT_NE(main_p, nullptr);
    *static_cast<volatile uint8_t*>(main_p) = 0x99;
    free(main_p);
    EXPECT_EQ(GetLinuxShaderCompilerHardenerStats().total_allocs, main_before);
  }

  WorkerDelegate delegate;
  base::DelegateSimpleThread glthread(&delegate, "chrome:gl0");
  glthread.Start();
  delegate.worker_ready.Wait();

  // Driver worker thread IS hardened while `async_token` is held.
  {
    ScopedAsyncLinuxShaderCompile async_token(/*activate=*/true);
    ASSERT_TRUE(async_token.is_active());
    delegate.start_active_alloc.Signal();
    delegate.active_alloc_done.Wait();
  }

  // After `async_token` releases, `chrome:gl0` returns to unhardened malloc.
  delegate.start_idle_alloc.Signal();
  glthread.Join();

  EXPECT_TRUE(delegate.worker_alloc_active_ok.load(std::memory_order_acquire));
  EXPECT_TRUE(delegate.worker_alloc_idle_ok.load(std::memory_order_acquire));
}

TEST(LinuxShaderCompilerHardenerTest, AllocatorShimScopeInterceptionAndUma) {
  base::HistogramTester histograms;
  ASSERT_TRUE(InstallLinuxShaderHardenerForTesting());
  struct ScopedUninstall {
    ~ScopedUninstall() { UninstallLinuxShaderHardenerForTesting(); }
  } uninstall_guard;

  const LinuxShaderCompilerHardenerStats stats_before =
      GetLinuxShaderCompilerHardenerStats();

  // Outside ScopedLinuxShaderCompileGuard on CrGpuMain: bypasses hardener.
  void* plain = malloc(128u);
  ASSERT_NE(plain, nullptr);
  *static_cast<volatile uint8_t*>(plain) = 0x55;
  EXPECT_GE(malloc_usable_size(plain), 128u);
  free(plain);
  EXPECT_EQ(GetLinuxShaderCompilerHardenerStats().total_allocs,
            stats_before.total_allocs);

  // Inactive guard (activate=false) must also bypass hardener.
  {
    ScopedLinuxShaderCompileGuard inactive_guard(/*activate=*/false);
    void* bypassed = malloc(128u);
    ASSERT_NE(bypassed, nullptr);
    *static_cast<volatile uint8_t*>(bypassed) = 0x66;
    free(bypassed);
  }
  EXPECT_EQ(GetLinuxShaderCompilerHardenerStats().total_allocs,
            stats_before.total_allocs);

  // Inside active ScopedLinuxShaderCompileGuard: malloc/calloc/realloc/
  // posix_memalign route through the hardened allocator.
  bool p_non_null = false;
  size_t p_usable = 0u;
  bool grown_non_null = false;
  size_t grown_usable = 0u;
  bool c_non_null = false;
  uint8_t c_first_byte = 0xFF;
  size_t c_usable = 0u;
  int memalign_rc = -1;
  bool a_non_null = false;
  uintptr_t a_addr = 0u;
  size_t a_usable = 0u;
  {
    ScopedLinuxShaderCompileGuard guard;
    void* p = malloc(128u);
    p_non_null = (p != nullptr);
    if (p) {
      *static_cast<volatile uint8_t*>(p) = 0x11;
      p_usable = malloc_usable_size(p);
      void* grown = realloc(p, 512u);
      grown_non_null = (grown != nullptr);
      if (grown) {
        p = grown;
        *static_cast<volatile uint8_t*>(p) = 0x22;
        grown_usable = malloc_usable_size(p);
      }
      free(p);
    }

    void* c = calloc(16u, 8u);
    c_non_null = (c != nullptr);
    if (c) {
      c_first_byte = *static_cast<volatile uint8_t*>(c);
      c_usable = malloc_usable_size(c);
      free(c);
    }

    void* a = nullptr;
    memalign_rc = posix_memalign(&a, 64u, 192u);
    a_non_null = (a != nullptr);
    if (a) {
      *static_cast<volatile uint8_t*>(a) = 0x33;
      a_addr = reinterpret_cast<uintptr_t>(a);
      a_usable = malloc_usable_size(a);
      free(a);
    }
  }

  ASSERT_TRUE(p_non_null);
  EXPECT_EQ(p_usable, 128u);
  ASSERT_TRUE(grown_non_null);
  EXPECT_EQ(grown_usable, 512u);
  ASSERT_TRUE(c_non_null);
  EXPECT_EQ(c_first_byte, 0u);
  EXPECT_EQ(c_usable, 128u);
  ASSERT_EQ(memalign_rc, 0);
  ASSERT_TRUE(a_non_null);
  EXPECT_EQ(a_addr % 64u, 0u);
  EXPECT_EQ(a_usable, 192u);

  const LinuxShaderCompilerHardenerStats stats_after =
      GetLinuxShaderCompilerHardenerStats();
  EXPECT_GE(stats_after.total_allocs, stats_before.total_allocs + 4u);
  EXPECT_GE(stats_after.canary_sweeps, stats_before.canary_sweeps + 1u);
  histograms.ExpectUniqueSample(
      "GPU.Linux.ShaderCompilerHardener.CompilePoolUsage", 0, 1);
}

TEST(LinuxShaderCompilerHardenerDeathTest, GuardedPagesTrailingOobWrite) {
  EXPECT_DEATH(
      {
        GuardedPageAllocator::ScopedPtr alloc = CreateDefaultAllocator();
        auto* p = static_cast<volatile uint8_t*>(alloc->Alloc(128u));
        UNSAFE_BUFFERS(p[128u]) = 0xFF;
      },
      "");
}

TEST(LinuxShaderCompilerHardenerDeathTest, GuardedPagesTrailingOobRead) {
  EXPECT_DEATH(
      {
        GuardedPageAllocator::ScopedPtr alloc = CreateDefaultAllocator();
        auto* p = static_cast<volatile uint8_t*>(alloc->Alloc(128u));
        volatile uint8_t v = UNSAFE_BUFFERS(p[128u]);
        (void)v;
      },
      "");
}

TEST(LinuxShaderCompilerHardenerDeathTest, GuardedPagesLeadingUnderflow) {
  EXPECT_DEATH(
      {
        GuardedPageAllocator::ScopedPtr alloc = CreateDefaultAllocator();
        auto* p = static_cast<uint8_t*>(alloc->Alloc(128u));
        UNSAFE_BUFFERS(p[-1]) = 0x11;
        alloc->Free(p);
      },
      "");
}

TEST(LinuxShaderCompilerHardenerDeathTest, GuardedPagesUseAfterFreeRead) {
  // Large-tier (>64 KiB) allocations become PROT_NONE immediately on Free().
  EXPECT_DEATH(
      {
        GuardedPageAllocator::ScopedPtr alloc = CreateDefaultAllocator();
        auto* p = static_cast<volatile uint8_t*>(alloc->Alloc(128u * 1024u));
        alloc->Free(const_cast<uint8_t*>(p));
        volatile uint8_t v = p[0];
        (void)v;
      },
      "");

  // Small-tier allocations are poisoned with 0xFE on Free(), so dereferencing
  // a pointer loaded from freed memory faults immediately.
  EXPECT_DEATH(
      {
        GuardedPageAllocator::ScopedPtr alloc = CreateDefaultAllocator();
        auto** p = static_cast<volatile uint8_t**>(alloc->Alloc(64u));
        alloc->Free(p);
        volatile uint8_t v = *p[0];
        (void)v;
      },
      "");
}

TEST(LinuxShaderCompilerHardenerDeathTest, GuardedPagesUseAfterFreeWrite) {
  EXPECT_DEATH(
      {
        GuardedPageAllocator::ScopedPtr alloc = CreateDefaultAllocator();
        auto* p = static_cast<uint8_t*>(alloc->Alloc(128u));
        alloc->Free(p);
        UNSAFE_BUFFERS(p[16]) = 0x42;
        alloc->OnCompileScopeExit();
      },
      "");
}

TEST(LinuxShaderCompilerHardenerDeathTest, GuardedPagesDoubleFree) {
  EXPECT_DEATH(
      {
        GuardedPageAllocator::ScopedPtr alloc = CreateDefaultAllocator();
        void* p = alloc->Alloc(128u);
        alloc->Free(p);
        alloc->Free(p);
      },
      "");
}

TEST(LinuxShaderCompilerHardenerDeathTest, PartitionOverflowUseAfterFreeRead) {
  // PartitionAlloc SchedulerLoopQuarantine zaps freed overflow allocations with
  // 0xEF, so dereferencing a pointer loaded from freed overflow memory faults.
  EXPECT_DEATH(
      {
        GuardedPageAllocator::ScopedPtr alloc = CreateDefaultAllocator();
        const size_t overflow_align = base::GetPageSize() * 2u;
        auto** p =
            static_cast<volatile uint8_t**>(alloc->Alloc(64u, overflow_align));
        ASSERT_NE(p, nullptr);
        alloc->Free(p);
        volatile uint8_t v = *p[0];
        (void)v;
      },
      "");
}

#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
TEST(LinuxShaderCompilerHardenerDeathTest, PartitionOverflowDoubleFree) {
  // Regression test: fill the small guard tier, allocate A and B from the
  // PartitionAlloc overflow pool, then Free(A), Free(B), Free(A). BackupRefPtr
  // must trap the duplicate free immediately instead of double-quarantining A.
  EXPECT_DEATH(
      {
        GuardedPageAllocator::Config cfg;
        cfg.small_slots = 4u;
        cfg.medium_slots = 2u;
        cfg.large_slots = 2u;
        GuardedPageAllocator::ScopedPtr alloc =
            GuardedPageAllocator::Create(cfg);
        ASSERT_NE(alloc, nullptr);
        std::vector<void*> pinned;
        void* a = nullptr;
        void* b = nullptr;
        void* c = nullptr;
        for (size_t i = 0; i < 64u && (!a || !b || !c); ++i) {
          const uint64_t ov_before = alloc->GetStats().overflow_allocs;
          void* p = alloc->Alloc(64u);
          ASSERT_NE(p, nullptr);
          if (alloc->GetStats().overflow_allocs > ov_before) {
            if (!a) {
              a = p;
            } else if (!b) {
              b = p;
            } else {
              c = p;
            }
          } else {
            pinned.push_back(p);
          }
        }
        ASSERT_NE(a, nullptr);
        ASSERT_NE(b, nullptr);
        ASSERT_NE(c, nullptr);
        // Keep `c` live so `overflow_pool_.live_allocs_ > 0` when `a` is freed
        // a second time (matching real GPU-process workloads).
        alloc->Free(a);
        alloc->Free(b);
        alloc->Free(a);
        // If the double-free above was NOT trapped immediately, exit cleanly so
        // EXPECT_DEATH fails instead of masking the bug during allocator
        // teardown / quarantine purge.
        _exit(0);
      },
      "");
}
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)

#endif  // LINUX_SHADER_HARDENER_TESTS_ENABLED

}  // namespace
}  // namespace gl
