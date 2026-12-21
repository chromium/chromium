// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/command_buffer/service/shared_image/compound_image_backing.h"

#include <atomic>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "build/build_config.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "components/viz/common/resources/shared_image_format_utils.h"
#include "gpu/GLES2/gl2extchromium.h"
#include "gpu/command_buffer/common/shared_image_info.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/command_buffer/service/memory_tracking.h"
#include "gpu/command_buffer/service/shared_context_state.h"
#include "gpu/command_buffer/service/shared_image/cpu_readback_upload_copy_strategy.h"
#include "gpu/command_buffer/service/shared_image/shared_image_backing.h"
#include "gpu/command_buffer/service/shared_image/shared_image_backing_factory.h"
#include "gpu/command_buffer/service/shared_image/shared_image_copy_manager.h"
#include "gpu/command_buffer/service/shared_image/shared_image_copy_strategy.h"
#include "gpu/command_buffer/service/shared_image/shared_image_factory.h"
#include "gpu/command_buffer/service/shared_image/shared_image_manager.h"
#include "gpu/command_buffer/service/shared_image/shared_image_representation.h"
#include "gpu/command_buffer/service/shared_image/shared_memory_image_backing.h"
#include "gpu/command_buffer/service/shared_image/test_image_backing.h"
#include "gpu/config/gpu_driver_bug_workarounds.h"
#include "gpu/config/gpu_feature_info.h"
#include "gpu/config/gpu_preferences.h"
#include "gpu/ipc/common/surface_handle.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkAlphaType.h"
#include "third_party/skia/include/gpu/ganesh/GrBackendSemaphore.h"
#include "third_party/skia/include/gpu/ganesh/GrTypes.h"
#include "ui/gfx/buffer_types.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/gpu_fence_handle.h"
#include "ui/gl/gl_context_stub.h"
#include "ui/gl/gl_implementation.h"
#include "ui/gl/gl_share_group.h"
#include "ui/gl/gl_surface_stub.h"

namespace gpu {
namespace {

constexpr uint32_t kTestBackingSize = 40000;

// Reports GL as disabled for the duration of the test. SharedImageFactory's
// constructor returns early in that case, which is what lets it be built here
// without a GL context or a SharedContextState.
class ScopedGLDisabled {
 public:
  ScopedGLDisabled() : previous_(gl::GetGLImplementationParts()) {
    gl::SetGLImplementationParts(
        gl::GLImplementationParts(gl::kGLImplementationDisabled));
  }
  ~ScopedGLDisabled() { gl::SetGLImplementationParts(previous_); }

 private:
  const gl::GLImplementationParts previous_;
};

// A TestImageBacking that optionally refuses one access stream. This is what
// drives GetOrAllocateBacking() past the existing element and into dynamically
// allocating an additional one, the same way a real backing that can't service
// a given stream would.
class TestImageBackingWithUnsupportedStream : public TestImageBacking {
 public:
  TestImageBackingWithUnsupportedStream(
      const Mailbox& mailbox,
      const SharedImageInfo& si_info,
      size_t estimated_size,
      std::optional<SharedImageAccessStream> unsupported = std::nullopt)
      : TestImageBacking(mailbox, si_info, estimated_size),
        unsupported_(unsupported) {}

  bool SupportsAccess(SharedImageAccessStream stream,
                      const AccessParams& params) const override {
    return stream != unsupported_;
  }

  // TestImageBacking::ProduceSkiaGanesh() calls
  // `context_state->GetGLFormatCaps()`, which dereferences a null
  // `feature_info()` unless `InitializeGL()` has been called. In tests that
  // use a stub SharedContextState without initializing GL (`IsGLInitialized()`
  // is false), forward nullptr so default GLFormatCaps are used.
  std::unique_ptr<SkiaGaneshImageRepresentation> ProduceSkiaGanesh(
      SharedImageManager* manager,
      MemoryTypeTracker* tracker,
      scoped_refptr<SharedContextState> context_state) override {
    return TestImageBacking::ProduceSkiaGanesh(
        manager, tracker,
        context_state && context_state->IsGLInitialized() ? context_state
                                                          : nullptr);
  }

  void SetVerifyMemoryTransfers(bool verify) {
    verify_memory_transfers_ = verify;
  }

  bool UploadFromMemory(const std::vector<SkPixmap>& pixmaps) override {
    if (verify_memory_transfers_) {
      EXPECT_EQ(in_flight_transfers_.fetch_add(1, std::memory_order_relaxed),
                0);
      const SkPixmap& pixmap = pixmaps[0];
      const uint32_t expected = *pixmap.addr32(0, 0);
      for (int y = 0; y < pixmap.height(); ++y) {
        for (int x = 0; x < pixmap.width(); ++x) {
          EXPECT_EQ(*pixmap.addr32(x, y), expected);
        }
      }
      in_flight_transfers_.fetch_sub(1, std::memory_order_relaxed);
    }
    return TestImageBacking::UploadFromMemory(pixmaps);
  }

  bool ReadbackToMemory(const std::vector<SkPixmap>& pixmaps) override {
    if (verify_memory_transfers_) {
      EXPECT_EQ(in_flight_transfers_.fetch_add(1, std::memory_order_relaxed),
                0);
      const uint32_t fill_color = ++next_fill_color_;
      const SkPixmap& pixmap = pixmaps[0];
      for (int y = 0; y < pixmap.height(); ++y) {
        for (int x = 0; x < pixmap.width(); ++x) {
          *pixmap.writable_addr32(x, y) = fill_color;
        }
      }
      in_flight_transfers_.fetch_sub(1, std::memory_order_relaxed);
    }
    return TestImageBacking::ReadbackToMemory(pixmaps);
  }

 private:
  const std::optional<SharedImageAccessStream> unsupported_;
  bool verify_memory_transfers_ = false;
  std::atomic<int> in_flight_transfers_{0};
  uint32_t next_fill_color_ = 0xFF000000u;
};

class TestSharedImageBackingFactory : public SharedImageBackingFactory {
 public:
  TestSharedImageBackingFactory() : SharedImageBackingFactory(kUsageAll) {}

  // SharedImageBackingFactory implementation.
  std::unique_ptr<SharedImageBacking> CreateSharedImage(
      const Mailbox& mailbox,
      const SharedImageInfo& si_info,
      SurfaceHandle surface_handle,
      bool is_thread_safe) override {
    if (allocations_should_fail_)
      return nullptr;

    created_thread_safe_.push_back(is_thread_safe);
    auto unsupported =
        std::exchange(unsupported_stream_for_next_backing_, std::nullopt);
    return std::make_unique<TestImageBackingWithUnsupportedStream>(
        mailbox, si_info, kTestBackingSize, unsupported);
  }
  std::unique_ptr<SharedImageBacking> CreateSharedImage(
      const Mailbox& mailbox,
      const SharedImageInfo& si_info,
      bool is_thread_safe,
      base::span<const uint8_t> pixel_data) override {
    return nullptr;
  }
  std::unique_ptr<SharedImageBacking> CreateSharedImage(
      const Mailbox& mailbox,
      const SharedImageInfo& si_info,
      bool is_thread_safe,
      gfx::GpuMemoryBufferHandle handle) override {
    return nullptr;
  }
  bool IsSupported(SharedImageUsageSet usage,
                   viz::SharedImageFormat format,
                   const gfx::Size& size,
                   bool thread_safe,
                   gfx::GpuMemoryBufferType gmb_type,
                   GrContextType gr_context_type,
                   base::span<const uint8_t> pixel_data) override {
    return true;
  }
  SharedImageBackingType GetBackingType() override {
    return SharedImageBackingType::kTest;
  }
  using SharedImageBackingFactory::InvalidateWeakPtrsForTesting;

  void SetAllocationsShouldFail(bool allocations_should_fail) {
    allocations_should_fail_ = allocations_should_fail;
  }

  // Makes only the next backing created by this factory refuse `stream`. Used
  // to force GetOrAllocateBacking() to dynamically allocate a second element,
  // while leaving that second element able to service the stream.
  void SetUnsupportedAccessStreamForNextBacking(
      SharedImageAccessStream stream) {
    unsupported_stream_for_next_backing_ = stream;
  }

  // `is_thread_safe` of every backing created, in order.
  const std::vector<bool>& created_thread_safe() const {
    return created_thread_safe_;
  }

 private:
  bool allocations_should_fail_ = false;
  std::optional<SharedImageAccessStream> unsupported_stream_for_next_backing_;
  std::vector<bool> created_thread_safe_;
};

// Copies between two test (GPU) backings. Pixel contents aren't modeled, so a
// successful copy only records that it happened.
class TestBackingCopyStrategy : public SharedImageCopyStrategy {
 public:
  bool CanCopy(SharedImageBacking* src_backing,
               SharedImageBacking* dst_backing) override {
    return src_backing->GetType() == SharedImageBackingType::kTest &&
           dst_backing->GetType() == SharedImageBackingType::kTest;
  }

  bool Copy(SharedImageBacking* src_backing,
            SharedImageBacking* dst_backing) override {
    ++copy_count_;
    return copies_succeed_;
  }

  void set_copies_succeed(bool succeed) { copies_succeed_ = succeed; }
  int copy_count() const { return copy_count_; }

 private:
  bool copies_succeed_ = true;
  int copy_count_ = 0;
};

// CPU readback/upload strategy whose async copies complete only when
// RunPendingCopy() is called, to model a readback still in flight.
class DeferredReadbackCopyStrategy : public CPUReadbackUploadCopyStrategy {
 public:
  void CopyAsync(SharedImageBacking* src_backing,
                 SharedImageBacking* dst_backing,
                 base::OnceCallback<void(bool)> callback) override {
    pending_src_ = src_backing;
    pending_dst_ = dst_backing;
    pending_callback_ = std::move(callback);
  }

  bool HasPendingCopy() const { return !pending_callback_.is_null(); }

  void RunPendingCopy() {
    CHECK(HasPendingCopy());
    const bool success = Copy(pending_src_, pending_dst_);
    pending_src_ = nullptr;
    pending_dst_ = nullptr;
    std::move(pending_callback_).Run(success);
  }

 private:
  raw_ptr<SharedImageBacking> pending_src_ = nullptr;
  raw_ptr<SharedImageBacking> pending_dst_ = nullptr;
  base::OnceCallback<void(bool)> pending_callback_;
};

class TestImageBackingTrackingUpdate
    : public TestImageBackingWithUnsupportedStream {
 public:
  using TestImageBackingWithUnsupportedStream::
      TestImageBackingWithUnsupportedStream;

  void Update(gfx::GpuFenceHandle in_fence) override { ++update_count_; }

  int update_count() const { return update_count_; }

 private:
  int update_count_ = 0;
};

}  // namespace

class CompoundImageBackingTest : public testing::Test {
 public:
  CompoundImageBackingTest()
      : memory_tracker_(base::MakeRefCounted<MemoryTracker>()),
        memory_type_tracker_(memory_tracker_),
        copy_manager_(base::MakeRefCounted<SharedImageCopyManager>()) {
    copy_manager_->AddStrategy(
        std::make_unique<CPUReadbackUploadCopyStrategy>());
  }

  bool HasGpuBacking(CompoundImageBacking* backing) NO_THREAD_SAFETY_ANALYSIS {
    for (const auto& element : backing->elements_) {
      if (element.backing &&
          element.backing->GetType() != SharedImageBackingType::kSharedMemory) {
        return true;
      }
    }
    return false;
  }

  bool HasGpuCreateBackingCallback(CompoundImageBacking* backing)
      NO_THREAD_SAFETY_ANALYSIS {
    for (const auto& element : backing->elements_) {
      if (!element.create_callback.is_null()) {
        return true;
      }
    }
    return false;
  }

  TestImageBacking* GetGpuBacking(CompoundImageBacking* backing)
      NO_THREAD_SAFETY_ANALYSIS {
    for (auto& element : backing->elements_) {
      if (element.backing &&
          element.backing->GetType() != SharedImageBackingType::kSharedMemory) {
        auto* gpu_backing = element.backing.get();
        DCHECK_EQ(gpu_backing->GetType(), SharedImageBackingType::kTest);
        return static_cast<TestImageBacking*>(gpu_backing);
      }
    }
    return nullptr;
  }

  // Returns every allocated GPU (non-memory) backing, in element order.
  std::vector<TestImageBacking*> GetGpuBackings(CompoundImageBacking* backing)
      NO_THREAD_SAFETY_ANALYSIS {
    std::vector<TestImageBacking*> gpu_backings;
    for (auto& element : backing->elements_) {
      if (!element.backing ||
          element.backing->GetType() == SharedImageBackingType::kSharedMemory) {
        continue;
      }
      CHECK_EQ(element.backing->GetType(), SharedImageBackingType::kTest);
      gpu_backings.push_back(
          static_cast<TestImageBacking*>(element.backing.get()));
    }
    return gpu_backings;
  }

  // Returns every allocated element backing, in element order, including a
  // wrapped external backing (whose access streams include kMemory).
  std::vector<SharedImageBacking*> GetAllElementBackings(
      CompoundImageBacking* backing) NO_THREAD_SAFETY_ANALYSIS {
    std::vector<SharedImageBacking*> backings;
    for (auto& element : backing->elements_) {
      if (element.backing) {
        backings.push_back(element.backing.get());
      }
    }
    return backings;
  }

  SharedMemoryImageBacking* GetShmImageBacking(CompoundImageBacking* backing)
      NO_THREAD_SAFETY_ANALYSIS {
    CHECK(!backing->elements_.empty());
    auto* shm_backing = backing->elements_[0].backing.get();
    CHECK_EQ(shm_backing->GetType(), SharedImageBackingType::kSharedMemory);
    return static_cast<SharedMemoryImageBacking*>(shm_backing);
  }

  bool GetShmHasLatestContent(CompoundImageBacking* backing)
      NO_THREAD_SAFETY_ANALYSIS {
    CHECK(!backing->elements_.empty());
    return backing->HasLatestContent(backing->elements_[0]);
  }

  bool GetGpuHasLatestContent(CompoundImageBacking* backing)
      NO_THREAD_SAFETY_ANALYSIS {
    for (auto& element : backing->elements_) {
      if (element.backing &&
          element.backing->GetType() != SharedImageBackingType::kSharedMemory &&
          backing->HasLatestContent(element)) {
        return true;
      }
    }
    return false;
  }

  // Advances the latest content id, keeping the shared memory element as the
  // one holding the latest content. Used to exercise content id values that
  // would otherwise require many Update() calls to reach.
  void AdvanceShmContentId(CompoundImageBacking* backing,
                           uint64_t content_id) NO_THREAD_SAFETY_ANALYSIS {
    CHECK(!backing->elements_.empty());
    backing->latest_content_id_ = content_id;
    backing->elements_[0].content_id_ = content_id;
  }

  bool ElementHasLatestContent(CompoundImageBacking* backing,
                               const SharedImageBacking* target)
      NO_THREAD_SAFETY_ANALYSIS {
    for (const auto& element : backing->elements_) {
      if (element.backing.get() == target) {
        return backing->HasLatestContent(element);
      }
    }
    return false;
  }

  bool ElementHasAccessStream(CompoundImageBacking* backing,
                              const SharedImageBacking* target,
                              SharedImageAccessStream stream)
      NO_THREAD_SAFETY_ANALYSIS {
    for (const auto& element : backing->elements_) {
      if (element.backing.get() == target) {
        return element.access_streams.Has(stream);
      }
    }
    return false;
  }

  size_t CountElementsWithAccessStream(CompoundImageBacking* backing,
                                       SharedImageAccessStream stream)
      NO_THREAD_SAFETY_ANALYSIS {
    size_t count = 0;
    for (const auto& element : backing->elements_) {
      if (element.access_streams.Has(stream)) {
        ++count;
      }
    }
    return count;
  }

  // Constructs a single-element CompoundImageBacking around `backing`.
  std::unique_ptr<CompoundImageBacking> WrapExternal(
      std::unique_ptr<SharedImageBacking> backing,
      scoped_refptr<SharedImageFactoryRef> shared_image_factory = nullptr,
      bool has_external_access = false) {
    return CompoundImageBacking::CreateSingleElement(
        std::move(backing), copy_manager_, std::move(shared_image_factory),
        has_external_access);
  }

  // Creates a compound backing wired to `shared_image_factory`, which is what
  // allows it to dynamically allocate additional elements. Lives here rather
  // than in a subclass because CreateSharedMemoryForTesting() is private and
  // only this fixture is a friend of CompoundImageBacking.
  std::unique_ptr<SharedImageBacking> CreateCompoundBackingWithFactory(
      SharedImageUsageSet usage,
      scoped_refptr<SharedImageFactoryRef> shared_image_factory) {
    constexpr gfx::Size size(100, 100);
    constexpr gfx::BufferUsage buffer_usage =
        gfx::BufferUsage::SCANOUT_CPU_READ_WRITE;

    return CompoundImageBacking::CreateSharedMemoryForTesting(
        &test_factory_, copy_manager_, Mailbox::Generate(),
        SharedImageInfo(viz::SinglePlaneFormat::kRGBA_8888, size,
                        gfx::ColorSpace(), kTopLeft_GrSurfaceOrigin,
                        kOpaque_SkAlphaType, usage, "TestLabel"),
        buffer_usage, std::move(shared_image_factory));
  }

  // Create a compound backing containing shared memory + GPU backing.
  std::unique_ptr<SharedImageBacking> CreateCompoundBacking(
      SharedImageUsageSet usage) {
    constexpr gfx::Size size(100, 100);
    constexpr gfx::BufferUsage buffer_usage =
        gfx::BufferUsage::SCANOUT_CPU_READ_WRITE;

    return CompoundImageBacking::CreateSharedMemoryForTesting(
        &test_factory_, copy_manager_, Mailbox::Generate(),
        SharedImageInfo(viz::SinglePlaneFormat::kRGBA_8888, size,
                        gfx::ColorSpace(), kTopLeft_GrSurfaceOrigin,
                        kOpaque_SkAlphaType, usage, "TestLabel"),
        buffer_usage);
  }

  std::unique_ptr<SharedImageBacking> CreateMultiplanarCompoundBacking() {
    constexpr gfx::Size size(100, 100);
    constexpr gfx::BufferUsage buffer_usage =
        gfx::BufferUsage::SCANOUT_CPU_READ_WRITE;

    return CompoundImageBacking::CreateSharedMemoryForTesting(
        &test_factory_, copy_manager_, Mailbox::Generate(),
        SharedImageInfo(
            viz::MultiPlaneFormat::kNV12, size, gfx::ColorSpace(),
            kTopLeft_GrSurfaceOrigin, kOpaque_SkAlphaType,
            {SHARED_IMAGE_USAGE_DISPLAY_READ, SHARED_IMAGE_USAGE_SCANOUT},
            "TestLabel"),
        buffer_usage);
  }

  // Exposes CompoundImageBacking::CreateSharedMemory() directly to tests so
  // they exercise GetGpuSharedImageUsage() and IsSharedBetweenThreads().
  std::unique_ptr<SharedImageBacking> CreateSharedMemory(
      SharedImageFactory* factory,
      SharedImageUsageSet usage) {
    return CompoundImageBacking::CreateSharedMemory(
        factory, Mailbox::Generate(),
        SharedImageInfo(viz::SinglePlaneFormat::kRGBA_8888, gfx::Size(100, 100),
                        gfx::ColorSpace(), kTopLeft_GrSurfaceOrigin,
                        kOpaque_SkAlphaType, usage, "TestLabel"),
        gfx::GpuMemoryBufferHandle(), gfx::BufferUsage::SCANOUT_CPU_READ_WRITE);
  }

 protected:
  scoped_refptr<MemoryTracker> memory_tracker_;
  MemoryTypeTracker memory_type_tracker_;
  SharedImageManager manager_;
  TestSharedImageBackingFactory test_factory_;
  scoped_refptr<SharedImageCopyManager> copy_manager_;
};

// Fixture for dynamic backing allocation and CopyToGpuMemoryBuffer() readback
// source selection tests.
//
// Dynamically allocating an extra element requires a real SharedImageFactory.
// SharedImageFactory can only be constructed without a SharedContextState
// while GL reports as disabled, so that process-global override is scoped to
// this fixture instead of applying to every CompoundImageBacking test.
class CompoundImageBackingCopyToGpuMemoryBufferTest
    : public CompoundImageBackingTest {
 public:
  SharedImageFactory* GetSharedImageFactory() {
    CHECK_EQ(gl::GetGLImplementation(), gl::kGLImplementationDisabled);
    if (!shared_image_factory_) {
      shared_image_factory_ = std::make_unique<SharedImageFactory>(
          GpuPreferences(), GpuDriverBugWorkarounds(), GpuFeatureInfo(),
          /*context_state=*/nullptr, &manager_, memory_tracker_,
          /*is_for_display_compositor=*/false);
      shared_image_factory_->RegisterSharedImageBackingFactoryForTesting(
          &test_factory_);
    }
    return shared_image_factory_.get();
  }

  // Returns a factory ref that lets a compound backing dynamically allocate
  // additional elements from `test_factory_`.
  scoped_refptr<SharedImageFactoryRef> GetDynamicAllocationFactoryRef() {
    return GetSharedImageFactory()->GetFactoryRef();
  }

  // Creates a compound backing that can dynamically allocate additional
  // elements. With `test_factory_` registered as the testing factory,
  // GetFactoryByUsage() hands back TestImageBackings for those allocations.
  std::unique_ptr<SharedImageBacking>
  CreateCompoundBackingWithDynamicAllocation(SharedImageUsageSet usage) {
    return CreateCompoundBackingWithFactory(usage,
                                            GetDynamicAllocationFactoryRef());
  }

  // Creates a minimal SharedContextState configured with `gr_context_type`
  // while GL remains disabled. Marked context-lost so ~SharedContextState()
  // does not require a current GL context during teardown.
  scoped_refptr<SharedContextState> CreateTestContextState(
      GrContextType gr_context_type) {
    auto share_group = base::MakeRefCounted<gl::GLShareGroup>();
    auto surface = base::MakeRefCounted<gl::GLSurfaceStub>();
    auto context = base::MakeRefCounted<gl::GLContextStub>(share_group.get());
    CHECK(context->Initialize(surface.get(), {}));
    auto context_state = base::MakeRefCounted<SharedContextState>(
        std::move(context),
        /*use_virtualized_gl_contexts=*/false, base::DoNothing(),
        gr_context_type);
    context_state->MarkContextLost();
    return context_state;
  }

 protected:
  // Declared before `shared_image_factory_` so that GL is still reported as
  // disabled while the factory is destroyed.
  ScopedGLDisabled gl_disabled_;
  std::unique_ptr<SharedImageFactory> shared_image_factory_;
};

TEST_F(CompoundImageBackingTest, References) {
  auto backing = CreateCompoundBacking(
      {SHARED_IMAGE_USAGE_DISPLAY_READ, SHARED_IMAGE_USAGE_SCANOUT});

  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());
  EXPECT_NE(compound_backing, nullptr);

  // The compound backing hasn't been added to the manager yet so it should
  // have zero references.
  EXPECT_FALSE(compound_backing->HasAnyRefs());
  EXPECT_FALSE(HasGpuBacking(compound_backing));

  auto factory_rep =
      manager_.Register(std::move(backing), &memory_type_tracker_);

  // When the compound backing is first registered it will get a reference
  // and add shared memory backing size to the memory tracker.
  EXPECT_EQ(memory_tracker_->GetSize(), kTestBackingSize);

  // After register compound backing it should have a reference. The GPU
  // backing should never have any reference as it's owned by the compound
  // backing and isn't reference counted.
  EXPECT_TRUE(compound_backing->HasAnyRefs());
  EXPECT_FALSE(HasGpuBacking(compound_backing));

  auto overlay_rep = manager_.ProduceOverlay(compound_backing->mailbox(),
                                             &memory_type_tracker_);

#if !BUILDFLAG(IS_WIN)
  // On overlay access a GPU backing will be allocated and the recorded size
  // will increase.
  EXPECT_EQ(memory_tracker_->GetSize(), kTestBackingSize * 2);

  ASSERT_TRUE(HasGpuBacking(compound_backing));
  auto* gpu_backing = GetGpuBacking(compound_backing);
  // GPU backing still shouldn't have any references after a wrapped
  // representation is created.
  EXPECT_TRUE(compound_backing->HasAnyRefs());
  EXPECT_FALSE(gpu_backing->HasAnyRefs());
#else
  // On Windows, no GPU backing is needed for overlays.
  EXPECT_EQ(memory_tracker_->GetSize(), kTestBackingSize);
  EXPECT_FALSE(HasGpuBacking(compound_backing));
  {
    auto access = overlay_rep->BeginScopedReadAccess();
    std::optional<gl::DCLayerOverlayImage> overlay_image =
        access->GetDCLayerOverlayImage();
    ASSERT_TRUE(overlay_image);
    EXPECT_EQ(overlay_image->type(), gl::DCLayerOverlayType::kShMemPixmap);
  }
#endif

  overlay_rep.reset();
  EXPECT_TRUE(compound_backing->HasAnyRefs());

  // All the backings will be destroyed after this point.
  factory_rep.reset();

  // When all references are dropped the total size of shared memory and gpu
  // backings will be subtracted from memory tracker.
  EXPECT_EQ(memory_tracker_->GetSize(), 0u);
}

TEST_F(CompoundImageBackingTest, UploadOnAccess) {
  auto backing = CreateCompoundBacking(
      {SHARED_IMAGE_USAGE_SCANOUT, SHARED_IMAGE_USAGE_GLES2_READ,
       SHARED_IMAGE_USAGE_DISPLAY_READ, SHARED_IMAGE_USAGE_DISPLAY_WRITE});
  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());

  auto factory_rep =
      manager_.Register(std::move(backing), &memory_type_tracker_);

  auto overlay_rep = manager_.ProduceOverlay(compound_backing->mailbox(),
                                             &memory_type_tracker_);

  if constexpr (!BUILDFLAG(IS_WIN)) {
    ASSERT_TRUE(HasGpuBacking(compound_backing));
    auto* gpu_backing = GetGpuBacking(compound_backing);

    // The compound backing hasn't been accessed yet.
    EXPECT_FALSE(gpu_backing->GetUploadFromMemoryCalledAndReset());

    // Only shared memory should have latest content initially.
    EXPECT_TRUE(GetShmHasLatestContent(compound_backing));
    EXPECT_FALSE(GetGpuHasLatestContent(compound_backing));

    // First access should trigger upload from memory to GPU.
    overlay_rep->BeginScopedReadAccess();
    EXPECT_TRUE(gpu_backing->GetUploadFromMemoryCalledAndReset());

    // After GPU read access both should have latest content.
    EXPECT_TRUE(GetShmHasLatestContent(compound_backing));
    EXPECT_TRUE(GetGpuHasLatestContent(compound_backing));

    // Second access shouldn't trigger upload since no shared memory updates
    // happened.
    overlay_rep->BeginScopedReadAccess();
    EXPECT_FALSE(gpu_backing->GetUploadFromMemoryCalledAndReset());

    // Notify compound backing of shared memory update. Next access should
    // trigger a new upload.
    compound_backing->Update(gfx::GpuFenceHandle());
    overlay_rep->BeginScopedReadAccess();
    EXPECT_TRUE(gpu_backing->GetUploadFromMemoryCalledAndReset());
  } else {
    // On Windows, no GPU backing is needed for overlays.
    EXPECT_FALSE(HasGpuBacking(compound_backing));

    // Shared memory should have the latest content initially.
    EXPECT_TRUE(GetShmHasLatestContent(compound_backing));
    EXPECT_FALSE(GetGpuHasLatestContent(compound_backing));

    // Access does not change that.
    overlay_rep->BeginScopedReadAccess();
    EXPECT_TRUE(GetShmHasLatestContent(compound_backing));
    EXPECT_FALSE(GetGpuHasLatestContent(compound_backing));
  }

  // Test that GLTexturePassthrough access causes upload.
  auto gl_passthrough_rep = manager_.ProduceGLTexturePassthrough(
      compound_backing->mailbox(), &memory_type_tracker_);
  compound_backing->Update(gfx::GpuFenceHandle());
  gl_passthrough_rep->BeginScopedAccess(
      0, SharedImageRepresentation::AllowUnclearedAccess::kNo);
  ASSERT_TRUE(HasGpuBacking(compound_backing));
  auto* gpu_backing = GetGpuBacking(compound_backing);
  EXPECT_TRUE(gpu_backing->GetUploadFromMemoryCalledAndReset());

  // Test that GLTexture access causes upload.
  auto gl_rep = manager_.ProduceGLTexture(compound_backing->mailbox(),
                                          &memory_type_tracker_);
  compound_backing->Update(gfx::GpuFenceHandle());
  gl_rep->BeginScopedAccess(
      0, SharedImageRepresentation::AllowUnclearedAccess::kNo);
  EXPECT_TRUE(gpu_backing->GetUploadFromMemoryCalledAndReset());

  // Test that both read and write access by Skia triggers upload.
  std::vector<GrBackendSemaphore> begin_semaphores;
  std::vector<GrBackendSemaphore> end_semaphores;
  auto skia_rep =
      manager_.ProduceSkia(compound_backing->mailbox(), &memory_type_tracker_,
                           nullptr, /*required_usages=*/{});

  compound_backing->Update(gfx::GpuFenceHandle());

  // After Update() only shared memory should have latest content.
  EXPECT_TRUE(GetShmHasLatestContent(compound_backing));
  EXPECT_FALSE(GetGpuHasLatestContent(compound_backing));

  skia_rep->BeginScopedWriteAccess(
      &begin_semaphores, &end_semaphores,
      SharedImageRepresentation::AllowUnclearedAccess::kNo);
  EXPECT_TRUE(gpu_backing->GetUploadFromMemoryCalledAndReset());

  // On GPU write access only GPU should have latest content.
  EXPECT_FALSE(GetShmHasLatestContent(compound_backing));
  EXPECT_TRUE(GetGpuHasLatestContent(compound_backing));

  compound_backing->Update(gfx::GpuFenceHandle());
  skia_rep->BeginScopedReadAccess(&begin_semaphores, &end_semaphores);
  EXPECT_TRUE(gpu_backing->GetUploadFromMemoryCalledAndReset());
}

TEST_F(CompoundImageBackingTest, UploadOnFirstAccessAfterManyUpdates) {
  auto backing = CreateCompoundBacking(
      {SHARED_IMAGE_USAGE_GLES2_READ, SHARED_IMAGE_USAGE_DISPLAY_READ});
  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());

  auto factory_rep =
      manager_.Register(std::move(backing), &memory_type_tracker_);

  // Simulate the state reached after a very large number of shared memory
  // updates before any GPU access has occurred.
  AdvanceShmContentId(compound_backing,
                      std::numeric_limits<uint32_t>::max() - 1);

  EXPECT_TRUE(GetShmHasLatestContent(compound_backing));
  EXPECT_FALSE(GetGpuHasLatestContent(compound_backing));

  // A further update should keep the shared memory element as the sole holder
  // of the latest content and never mark the untouched GPU element as current.
  compound_backing->Update(gfx::GpuFenceHandle());
  EXPECT_TRUE(GetShmHasLatestContent(compound_backing));
  EXPECT_FALSE(GetGpuHasLatestContent(compound_backing));

  compound_backing->Update(gfx::GpuFenceHandle());
  EXPECT_TRUE(GetShmHasLatestContent(compound_backing));
  EXPECT_FALSE(GetGpuHasLatestContent(compound_backing));

  // The first GPU read access must still trigger an upload from shared memory.
  auto gl_rep = manager_.ProduceGLTexturePassthrough(
      compound_backing->mailbox(), &memory_type_tracker_);
  ASSERT_TRUE(gl_rep);
  {
    auto access = gl_rep->BeginScopedAccess(
        GLTextureImageRepresentationBase::kReadAccessMode,
        SharedImageRepresentation::AllowUnclearedAccess::kNo);
    EXPECT_TRUE(access);
  }

  ASSERT_TRUE(HasGpuBacking(compound_backing));
  auto* gpu_backing = GetGpuBacking(compound_backing);
  EXPECT_TRUE(gpu_backing->GetUploadFromMemoryCalledAndReset());
  EXPECT_TRUE(GetGpuHasLatestContent(compound_backing));
}

TEST_F(CompoundImageBackingTest, ReadbackToMemory) {
  auto backing = CreateCompoundBacking({SHARED_IMAGE_USAGE_GLES2_READ});
  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());

  auto factory_rep =
      manager_.Register(std::move(backing), &memory_type_tracker_);

  auto gl_passthrough_rep = manager_.ProduceGLTexturePassthrough(
      compound_backing->mailbox(), &memory_type_tracker_);
  compound_backing->Update(gfx::GpuFenceHandle());
  gl_passthrough_rep->BeginScopedAccess(
      0, SharedImageRepresentation::AllowUnclearedAccess::kNo);

  ASSERT_TRUE(HasGpuBacking(compound_backing));
  auto* gpu_backing = GetGpuBacking(compound_backing);

  // On write access UploadFromMemory() should be called and then only GPU
  // texture has latest.
  EXPECT_TRUE(gpu_backing->GetUploadFromMemoryCalledAndReset());
  EXPECT_FALSE(GetShmHasLatestContent(compound_backing));
  EXPECT_TRUE(GetGpuHasLatestContent(compound_backing));

  compound_backing->CopyToGpuMemoryBuffer();

  // On CopyToGpuMemoryBuffer() ReadbackToMemory() should have been called and
  // shared memory has latest content again.
  EXPECT_TRUE(gpu_backing->GetReadbackToMemoryCalledAndReset());
  EXPECT_TRUE(GetShmHasLatestContent(compound_backing));
  EXPECT_TRUE(GetGpuHasLatestContent(compound_backing));
}

TEST_F(CompoundImageBackingTest, AccessFailsOnCopyFailure) {
  auto backing = CreateCompoundBacking(
      {SHARED_IMAGE_USAGE_GLES2_READ, SHARED_IMAGE_USAGE_DISPLAY_READ});
  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());

  auto factory_rep =
      manager_.Register(std::move(backing), &memory_type_tracker_);

  auto gl_rep = manager_.ProduceGLTexturePassthrough(
      compound_backing->mailbox(), &memory_type_tracker_);
  ASSERT_TRUE(gl_rep);
  ASSERT_TRUE(HasGpuBacking(compound_backing));

  auto* gpu_backing = GetGpuBacking(compound_backing);
  gpu_backing->set_upload_from_memory_succeeds(false);

  // Read access should fail since the GPU backing could not be updated with
  // the latest content from shared memory.
  {
    auto gl_access = gl_rep->BeginScopedAccess(
        GLTextureImageRepresentationBase::kReadAccessMode,
        SharedImageRepresentation::AllowUnclearedAccess::kNo);
    EXPECT_FALSE(gl_access);
  }
  EXPECT_TRUE(gpu_backing->GetUploadFromMemoryCalledAndReset());
  EXPECT_FALSE(GetGpuHasLatestContent(compound_backing));

  // The Skia read path should also fail.
  std::vector<GrBackendSemaphore> begin_semaphores;
  std::vector<GrBackendSemaphore> end_semaphores;
  auto skia_rep = manager_.ProduceSkia(compound_backing->mailbox(),
                                       &memory_type_tracker_, nullptr, {});
  {
    auto skia_read =
        skia_rep->BeginScopedReadAccess(&begin_semaphores, &end_semaphores);
    EXPECT_FALSE(skia_read);
  }

  // Write access should also fail since the GPU backing could not be
  // initialized from shared memory ahead of a partial write.
  {
    auto skia_write = skia_rep->BeginScopedWriteAccess(
        &begin_semaphores, &end_semaphores,
        SharedImageRepresentation::AllowUnclearedAccess::kNo);
    EXPECT_FALSE(skia_write);
  }
  EXPECT_FALSE(GetGpuHasLatestContent(compound_backing));
  EXPECT_TRUE(GetShmHasLatestContent(compound_backing));

  // Once the copy succeeds again, read access should succeed.
  gpu_backing->set_upload_from_memory_succeeds(true);
  {
    auto gl_access = gl_rep->BeginScopedAccess(
        GLTextureImageRepresentationBase::kReadAccessMode,
        SharedImageRepresentation::AllowUnclearedAccess::kNo);
    EXPECT_TRUE(gl_access);
  }
  EXPECT_TRUE(gpu_backing->GetUploadFromMemoryCalledAndReset());
  EXPECT_TRUE(GetGpuHasLatestContent(compound_backing));
}

TEST_F(CompoundImageBackingTest, AccessFailsWhenLatestContentUnavailable) {
  auto backing = CreateCompoundBacking(
      {SHARED_IMAGE_USAGE_GLES2_READ, SHARED_IMAGE_USAGE_DISPLAY_READ});
  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());

  auto factory_rep =
      manager_.Register(std::move(backing), &memory_type_tracker_);

  auto gl_rep = manager_.ProduceGLTexturePassthrough(
      compound_backing->mailbox(), &memory_type_tracker_);
  ASSERT_TRUE(gl_rep);
  ASSERT_TRUE(HasGpuBacking(compound_backing));
  auto* gpu_backing = GetGpuBacking(compound_backing);

  // Simulate a write to a transient backing that is not stored as a permanent
  // element. Begin access syncs it from shared memory and advances the content
  // version.
  auto transient = std::make_unique<TestImageBacking>(
      compound_backing->mailbox(),
      SharedImageInfo(compound_backing->format(), compound_backing->size(),
                      compound_backing->color_space(),
                      compound_backing->surface_origin(),
                      compound_backing->alpha_type(), compound_backing->usage(),
                      "Transient"),
      kTestBackingSize);
  EXPECT_TRUE(compound_backing->NotifyBeginAccess(
      transient.get(), RepresentationAccessMode::kWrite,
      SharedImageAccessStream::kSkia));
  EXPECT_TRUE(transient->GetUploadFromMemoryCalledAndReset());

  // End access without the transient content being synced back to any
  // permanent element (as happens when the proactive copy in end access
  // fails), so no element holds the latest content version.
  compound_backing->NotifyEndAccess(transient.get(),
                                    RepresentationAccessMode::kWrite);
  transient.reset();

  EXPECT_FALSE(GetShmHasLatestContent(compound_backing));
  EXPECT_FALSE(GetGpuHasLatestContent(compound_backing));

  // A subsequent read on the GPU backing must not proceed since there is no
  // element to sync content from and the GPU backing was never initialized.
  {
    auto gl_access = gl_rep->BeginScopedAccess(
        GLTextureImageRepresentationBase::kReadAccessMode,
        SharedImageRepresentation::AllowUnclearedAccess::kNo);
    EXPECT_FALSE(gl_access);
  }
  EXPECT_FALSE(gpu_backing->GetUploadFromMemoryCalledAndReset());
  EXPECT_FALSE(GetGpuHasLatestContent(compound_backing));

  // After the shared memory element is marked as the latest via Update(),
  // access should succeed again.
  compound_backing->Update(gfx::GpuFenceHandle());
  EXPECT_TRUE(GetShmHasLatestContent(compound_backing));
  {
    auto gl_access = gl_rep->BeginScopedAccess(
        GLTextureImageRepresentationBase::kReadAccessMode,
        SharedImageRepresentation::AllowUnclearedAccess::kNo);
    EXPECT_TRUE(gl_access);
  }
  EXPECT_TRUE(gpu_backing->GetUploadFromMemoryCalledAndReset());
  EXPECT_TRUE(GetGpuHasLatestContent(compound_backing));
}

TEST_F(CompoundImageBackingTest, LazyAllocationFailsCreate) {
  auto backing = CreateCompoundBacking({SHARED_IMAGE_USAGE_GLES2_READ});
  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());

  auto factory_rep =
      manager_.Register(std::move(backing), &memory_type_tracker_);

  // The compound backing shouldn't have GPU backing yet and should have
  // a valid factory to create one.
  EXPECT_FALSE(HasGpuBacking(compound_backing));
  EXPECT_TRUE(HasGpuCreateBackingCallback(compound_backing));

  test_factory_.SetAllocationsShouldFail(true);

  auto gl_passthrough_rep = manager_.ProduceGLTexturePassthrough(
      compound_backing->mailbox(), &memory_type_tracker_);

  // Creating the GPU backing should fail so representation should be null.
  EXPECT_FALSE(gl_passthrough_rep);
  EXPECT_FALSE(HasGpuBacking(compound_backing));

  // The backing factory to create GPU backing should be reset so creation is
  // not retried.
  EXPECT_FALSE(HasGpuCreateBackingCallback(compound_backing));
}

TEST_F(CompoundImageBackingTest, LazyAllocationFailsFactoryInvalidated) {
  auto backing = CreateCompoundBacking({SHARED_IMAGE_USAGE_GLES2_READ});
  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());

  auto factory_rep =
      manager_.Register(std::move(backing), &memory_type_tracker_);

  // The compound backing shouldn't have GPU backing yet and should have
  // a valid factory to create one.
  EXPECT_FALSE(HasGpuBacking(compound_backing));
  EXPECT_TRUE(HasGpuCreateBackingCallback(compound_backing));

  test_factory_.InvalidateWeakPtrsForTesting();

  auto gl_passthrough_rep = manager_.ProduceGLTexturePassthrough(
      compound_backing->mailbox(), &memory_type_tracker_);

  // Creating the GPU backing should fail so representation should be null.
  EXPECT_FALSE(gl_passthrough_rep);
  EXPECT_FALSE(HasGpuBacking(compound_backing));

  // The backing factory to create GPU backing should be reset to avoid logging
  // about destroyed image multiple times.
  EXPECT_FALSE(HasGpuCreateBackingCallback(compound_backing));
}

TEST_F(CompoundImageBackingTest, Multiplanar) {
  auto backing = CreateMultiplanarCompoundBacking();
  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());

  auto factory_rep =
      manager_.Register(std::move(backing), &memory_type_tracker_);

  // There should be two planes stored in shared memory backing.
  auto* shm_backing = GetShmImageBacking(compound_backing);
  EXPECT_EQ(shm_backing->pixmaps().size(), 2u);

  auto overlay_rep = manager_.ProduceOverlay(compound_backing->mailbox(),
                                             &memory_type_tracker_);
  if constexpr (!BUILDFLAG(IS_WIN)) {
    ASSERT_TRUE(HasGpuBacking(compound_backing));
    auto* gpu_backing = GetGpuBacking(compound_backing);

    // The compound backing hasn't been accessed yet.
    EXPECT_FALSE(gpu_backing->GetUploadFromMemoryCalledAndReset());

    // First access should trigger upload from memory to GPU.
    overlay_rep->BeginScopedReadAccess();
    EXPECT_TRUE(gpu_backing->GetUploadFromMemoryCalledAndReset());
  } else {
    // On Windows, no GPU backing is needed for overlays.
    auto access = overlay_rep->BeginScopedReadAccess();
    EXPECT_FALSE(HasGpuBacking(compound_backing));
  }
}

// The compound and its representations must report the layer count of the
// backing they wrap. The GLES2 passthrough decoder relies on it to clear every
// layer of a texture array.
TEST_F(CompoundImageBackingTest, PropagatesArrayLayers) {
  constexpr uint32_t kArrayLayers = 4;
  auto compound = WrapExternal(std::make_unique<TestImageBacking>(
      Mailbox::Generate(),
      SharedImageInfo(
          viz::SinglePlaneFormat::kRGBA_8888, gfx::Size(10, 10),
          gfx::ColorSpace(), kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
          {SHARED_IMAGE_USAGE_GLES2_READ, SHARED_IMAGE_USAGE_GLES2_WRITE},
          "TestLabel", kArrayLayers),
      kTestBackingSize));
  ASSERT_TRUE(compound);
  EXPECT_EQ(compound->array_layers(), kArrayLayers);

  const Mailbox mailbox = compound->mailbox();
  auto factory_rep =
      manager_.Register(std::move(compound), &memory_type_tracker_);
  auto gl_rep =
      manager_.ProduceGLTexturePassthrough(mailbox, &memory_type_tracker_);
  ASSERT_TRUE(gl_rep);
  EXPECT_EQ(gl_rep->array_layers(), kArrayLayers);
}

TEST_F(CompoundImageBackingCopyToGpuMemoryBufferTest,
       DynamicAllocationSkiaStreamUsageByContextType) {
  // When SharedContextState uses GL (Ganesh on GL), dynamic allocation for
  // SharedImageAccessStream::kSkia must request GLES2_READ | GLES2_WRITE so
  // GLTextureImageBackingFactory can be selected.
  {
    test_factory_.SetUnsupportedAccessStreamForNextBacking(
        SharedImageAccessStream::kSkia);

    auto backing = CreateCompoundBackingWithDynamicAllocation(
        {SHARED_IMAGE_USAGE_DISPLAY_READ});
    auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());
    auto factory_rep =
        manager_.Register(std::move(backing), &memory_type_tracker_);

    auto gl_context_state = CreateTestContextState(GrContextType::kGL);
    ASSERT_TRUE(gl_context_state->IsUsingGL());

    auto skia_rep = manager_.ProduceSkia(
        compound_backing->mailbox(), &memory_type_tracker_, gl_context_state,
        /*required_usages=*/{});
    ASSERT_TRUE(skia_rep);

    auto gpu_backings = GetGpuBackings(compound_backing);
    ASSERT_EQ(gpu_backings.size(), 2u);
    EXPECT_EQ(gpu_backings[1]->usage(),
              SHARED_IMAGE_USAGE_GLES2_READ | SHARED_IMAGE_USAGE_GLES2_WRITE);
  }

  // When SharedContextState does not use GL (e.g. Vulkan), dynamic allocation
  // for SharedImageAccessStream::kSkia must request RASTER | DISPLAY usages.
  {
    test_factory_.SetUnsupportedAccessStreamForNextBacking(
        SharedImageAccessStream::kSkia);

    auto backing = CreateCompoundBackingWithDynamicAllocation(
        {SHARED_IMAGE_USAGE_GLES2_READ});
    auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());
    auto factory_rep =
        manager_.Register(std::move(backing), &memory_type_tracker_);

    auto vk_context_state = CreateTestContextState(GrContextType::kVulkan);
    ASSERT_FALSE(vk_context_state->IsUsingGL());

    auto skia_rep = manager_.ProduceSkia(
        compound_backing->mailbox(), &memory_type_tracker_, vk_context_state,
        /*required_usages=*/{});
    ASSERT_TRUE(skia_rep);

    auto gpu_backings = GetGpuBackings(compound_backing);
    ASSERT_EQ(gpu_backings.size(), 2u);
    EXPECT_EQ(gpu_backings[1]->usage(), SHARED_IMAGE_USAGE_RASTER_READ |
                                            SHARED_IMAGE_USAGE_RASTER_WRITE |
                                            SHARED_IMAGE_USAGE_DISPLAY_READ |
                                            SHARED_IMAGE_USAGE_DISPLAY_WRITE);
  }
}

// A backing that the compound allocates itself must describe the same image as
// the compound, including its layer count.
TEST_F(CompoundImageBackingCopyToGpuMemoryBufferTest,
       DynamicAllocationPropagatesArrayLayers) {
  constexpr uint32_t kArrayLayers = 4;

  // The initial element can't serve Skia, so ProduceSkia() has to dynamically
  // allocate a second element.
  auto owned_initial_backing =
      std::make_unique<TestImageBackingWithUnsupportedStream>(
          Mailbox::Generate(),
          SharedImageInfo(
              viz::SinglePlaneFormat::kRGBA_8888, gfx::Size(10, 10),
              gfx::ColorSpace(), kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
              {SHARED_IMAGE_USAGE_GLES2_READ, SHARED_IMAGE_USAGE_GLES2_WRITE},
              "TestLabel", kArrayLayers),
          kTestBackingSize, SharedImageAccessStream::kSkia);
  auto compound = WrapExternal(std::move(owned_initial_backing),
                               GetDynamicAllocationFactoryRef());
  auto* compound_backing = compound.get();
  auto factory_rep =
      manager_.Register(std::move(compound), &memory_type_tracker_);

  auto skia_rep =
      manager_.ProduceSkia(compound_backing->mailbox(), &memory_type_tracker_,
                           nullptr, /*required_usages=*/{});
  ASSERT_TRUE(skia_rep);

  auto element_backings = GetAllElementBackings(compound_backing);
  ASSERT_EQ(element_backings.size(), 2u);
  EXPECT_EQ(element_backings[0]->array_layers(), kArrayLayers);
  EXPECT_EQ(element_backings[1]->array_layers(), kArrayLayers);
}

TEST_F(CompoundImageBackingCopyToGpuMemoryBufferTest,
       SelectsLatestContentGpuBacking) {
  // The first backing the factory produces is the compound backing's initial,
  // lazily created GPU element. Make that one refuse Skia access so
  // GetOrAllocateBacking() is forced to dynamically allocate a second GPU
  // element for the Skia stream.
  test_factory_.SetUnsupportedAccessStreamForNextBacking(
      SharedImageAccessStream::kSkia);

  auto backing = CreateCompoundBackingWithDynamicAllocation(
      {SHARED_IMAGE_USAGE_GLES2_READ});
  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());
  auto factory_rep =
      manager_.Register(std::move(backing), &memory_type_tracker_);

  // ProduceSkia() resolves the initial GPU element, rejects it via
  // SupportsAccess(), and then dynamically allocates a second one. The first
  // element is left behind allocated and uncleared since no content has been
  // copied to it yet.
  std::vector<GrBackendSemaphore> begin_semaphores;
  std::vector<GrBackendSemaphore> end_semaphores;
  auto skia_rep =
      manager_.ProduceSkia(compound_backing->mailbox(), &memory_type_tracker_,
                           nullptr, /*required_usages=*/{});
  ASSERT_TRUE(skia_rep);

  auto gpu_backings = GetGpuBackings(compound_backing);
  ASSERT_EQ(gpu_backings.size(), 2u);
  auto* stale_gpu_backing = gpu_backings[0];
  auto* active_gpu_backing = gpu_backings[1];
  EXPECT_EQ(active_gpu_backing->usage(), SHARED_IMAGE_USAGE_RASTER_READ |
                                             SHARED_IMAGE_USAGE_RASTER_WRITE |
                                             SHARED_IMAGE_USAGE_DISPLAY_READ |
                                             SHARED_IMAGE_USAGE_DISPLAY_WRITE);
  EXPECT_FALSE(stale_gpu_backing->IsCleared());
  EXPECT_FALSE(active_gpu_backing->IsCleared());
  EXPECT_FALSE(stale_gpu_backing->GetUploadFromMemoryCalledAndReset());
  EXPECT_FALSE(GetGpuHasLatestContent(compound_backing));
  EXPECT_TRUE(GetShmHasLatestContent(compound_backing));

  // A write access on the Skia representation goes to the dynamically
  // allocated element, which uploads from shared memory and takes ownership of
  // the latest content.
  {
    auto skia_write = skia_rep->BeginScopedWriteAccess(
        &begin_semaphores, &end_semaphores,
        SharedImageRepresentation::AllowUnclearedAccess::kNo);
    EXPECT_TRUE(skia_write);
  }
  EXPECT_TRUE(active_gpu_backing->GetUploadFromMemoryCalledAndReset());
  EXPECT_TRUE(active_gpu_backing->IsCleared());
  EXPECT_FALSE(stale_gpu_backing->GetUploadFromMemoryCalledAndReset());
  EXPECT_FALSE(stale_gpu_backing->IsCleared());
  EXPECT_TRUE(GetGpuHasLatestContent(compound_backing));
  EXPECT_FALSE(GetShmHasLatestContent(compound_backing));

  // CopyToGpuMemoryBuffer() must read back from active_gpu_backing (which has
  // latest_content_id_) and NOT from stale_gpu_backing.
  EXPECT_TRUE(compound_backing->CopyToGpuMemoryBuffer());
  EXPECT_FALSE(stale_gpu_backing->GetReadbackToMemoryCalledAndReset());
  EXPECT_TRUE(active_gpu_backing->GetReadbackToMemoryCalledAndReset());
  EXPECT_TRUE(GetGpuHasLatestContent(compound_backing));
  EXPECT_TRUE(GetShmHasLatestContent(compound_backing));
}

TEST_F(CompoundImageBackingTest, LazyGpuBackingNotClearedUntilAccess) {
  auto backing = CreateCompoundBacking(
      {SHARED_IMAGE_USAGE_GLES2_READ, SHARED_IMAGE_USAGE_DISPLAY_READ});
  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());

  auto factory_rep =
      manager_.Register(std::move(backing), &memory_type_tracker_);
  EXPECT_TRUE(compound_backing->IsCleared());

  auto gl_passthrough_rep = manager_.ProduceGLTexturePassthrough(
      compound_backing->mailbox(), &memory_type_tracker_);
  ASSERT_TRUE(gl_passthrough_rep);
  ASSERT_TRUE(HasGpuBacking(compound_backing));

  auto* gpu_backing = GetGpuBacking(compound_backing);
  // Before first access, the container is logically cleared via shared memory,
  // but the newly created GPU backing itself is not yet cleared.
  EXPECT_TRUE(gl_passthrough_rep->IsCleared());
  EXPECT_FALSE(gl_passthrough_rep->IsBackingCleared());
  EXPECT_FALSE(gpu_backing->IsCleared());

  // Setting a non-empty cleared rect on the compound backing must not mark an
  // unsynchronized GPU backing as cleared.
  compound_backing->SetClearedRect(gfx::Rect(compound_backing->size()));
  EXPECT_FALSE(gpu_backing->IsCleared());
  EXPECT_FALSE(gl_passthrough_rep->IsBackingCleared());

  // First read access copies from shared memory and marks the GPU backing as
  // cleared.
  {
    auto access = gl_passthrough_rep->BeginScopedAccess(
        GLTextureImageRepresentationBase::kReadAccessMode,
        SharedImageRepresentation::AllowUnclearedAccess::kNo);
    ASSERT_TRUE(access);
  }
  EXPECT_TRUE(gpu_backing->GetUploadFromMemoryCalledAndReset());
  EXPECT_TRUE(gpu_backing->IsCleared());
  EXPECT_TRUE(gl_passthrough_rep->IsBackingCleared());
}

// b/577359426: when a write lands on a dynamically allocated Skia element,
// marking the image cleared must not also mark the original, never-written GL
// element cleared. A GL import of that stale element must see it as uncleared
// and either sync it from the latest content or fail.
TEST_F(CompoundImageBackingCopyToGpuMemoryBufferTest,
       SetClearedOnDynamicElementDoesNotClearStaleElement) {
  copy_manager_ = base::MakeRefCounted<SharedImageCopyManager>();
  auto owned_copy_strategy = std::make_unique<TestBackingCopyStrategy>();
  auto* copy_strategy = owned_copy_strategy.get();
  copy_manager_->AddStrategy(std::move(owned_copy_strategy));

  // The initial element is an uncleared GL texture that can't serve Skia, like
  // a GLTextureImageBacking under a non-GL Skia backend.
  auto owned_gl_backing =
      std::make_unique<TestImageBackingWithUnsupportedStream>(
          Mailbox::Generate(),
          SharedImageInfo(
              viz::SinglePlaneFormat::kRGBA_8888, gfx::Size(10, 10),
              gfx::ColorSpace(), kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
              {SHARED_IMAGE_USAGE_GLES2_READ, SHARED_IMAGE_USAGE_GLES2_WRITE},
              "TestLabel"),
          kTestBackingSize, SharedImageAccessStream::kSkia);
  auto* stale_gl_backing = owned_gl_backing.get();
  ASSERT_FALSE(stale_gl_backing->IsCleared());

  auto compound = WrapExternal(std::move(owned_gl_backing),
                               GetDynamicAllocationFactoryRef());
  auto* compound_backing = compound.get();
  auto factory_rep =
      manager_.Register(std::move(compound), &memory_type_tracker_);

  // The dynamically allocated Skia element can't serve GL, so a later GL
  // import is served by the stale element.
  test_factory_.SetUnsupportedAccessStreamForNextBacking(
      SharedImageAccessStream::kGL);
  auto skia_rep =
      manager_.ProduceSkia(compound_backing->mailbox(), &memory_type_tracker_,
                           nullptr, /*required_usages=*/{});
  ASSERT_TRUE(skia_rep);
  auto element_backings = GetAllElementBackings(compound_backing);
  ASSERT_EQ(element_backings.size(), 2u);
  ASSERT_EQ(element_backings[0], stale_gl_backing);
  auto* skia_backing = element_backings[1];

  // Write to the Skia element and mark the image cleared, as the raster decoder
  // does.
  {
    std::vector<GrBackendSemaphore> begin_semaphores;
    std::vector<GrBackendSemaphore> end_semaphores;
    auto skia_write = skia_rep->BeginScopedWriteAccess(
        &begin_semaphores, &end_semaphores,
        SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(skia_write);
    skia_rep->SetCleared();
  }
  EXPECT_TRUE(compound_backing->IsCleared());
  EXPECT_TRUE(skia_backing->IsCleared());
  EXPECT_FALSE(stale_gl_backing->IsCleared());

  auto gl_rep = manager_.ProduceGLTexturePassthrough(
      compound_backing->mailbox(), &memory_type_tracker_);
  ASSERT_TRUE(gl_rep);
  // The image is cleared, but the GL element serving this representation is
  // not, so the GLES2 passthrough decoder's EnsureClear() won't skip it.
  EXPECT_TRUE(gl_rep->IsCleared());
  EXPECT_FALSE(gl_rep->IsBackingCleared());

  // If syncing the latest content into the stale element fails, access fails
  // and the element stays uncleared.
  copy_strategy->set_copies_succeed(false);
  const int copies_before_failure = copy_strategy->copy_count();
  EXPECT_FALSE(gl_rep->BeginScopedAccess(
      GLTextureImageRepresentationBase::kReadAccessMode,
      SharedImageRepresentation::AllowUnclearedAccess::kNo));
  EXPECT_EQ(copy_strategy->copy_count(), copies_before_failure + 1);
  EXPECT_FALSE(stale_gl_backing->IsCleared());
  EXPECT_FALSE(gl_rep->IsBackingCleared());

  // Otherwise access syncs the stale element from the Skia element, which then
  // becomes cleared.
  copy_strategy->set_copies_succeed(true);
  {
    auto gl_access = gl_rep->BeginScopedAccess(
        GLTextureImageRepresentationBase::kReadAccessMode,
        SharedImageRepresentation::AllowUnclearedAccess::kNo);
    EXPECT_TRUE(gl_access);
  }
  EXPECT_EQ(copy_strategy->copy_count(), copies_before_failure + 2);
  EXPECT_TRUE(stale_gl_backing->IsCleared());
  EXPECT_TRUE(gl_rep->IsBackingCleared());
}

TEST_F(CompoundImageBackingCopyToGpuMemoryBufferTest,
       FailsWhenNoGpuBackingHasLatestContent) {
  // No SharedImageFactory here, so this backing never dynamically allocates.
  auto backing = CreateCompoundBacking({SHARED_IMAGE_USAGE_GLES2_READ});
  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());
  auto factory_rep =
      manager_.Register(std::move(backing), &memory_type_tracker_);

  // Resolve the initial GPU element via the public API without accessing it,
  // so it exists but holds no content.
  auto skia_rep =
      manager_.ProduceSkia(compound_backing->mailbox(), &memory_type_tracker_,
                           nullptr, /*required_usages=*/{});
  ASSERT_TRUE(skia_rep);
  auto* stale_gpu_backing = GetGpuBacking(compound_backing);
  ASSERT_TRUE(stale_gpu_backing);

  // Simulate a write to a transient backing that does not sync back to any
  // permanent element on end access, leaving no element with
  // latest_content_id_.
  auto transient = std::make_unique<TestImageBacking>(
      compound_backing->mailbox(),
      SharedImageInfo(compound_backing->format(), compound_backing->size(),
                      compound_backing->color_space(),
                      compound_backing->surface_origin(),
                      compound_backing->alpha_type(), compound_backing->usage(),
                      "Transient"),
      kTestBackingSize);
  EXPECT_TRUE(compound_backing->NotifyBeginAccess(
      transient.get(), RepresentationAccessMode::kWrite,
      SharedImageAccessStream::kSkia));
  compound_backing->NotifyEndAccess(transient.get(),
                                    RepresentationAccessMode::kWrite);
  transient.reset();

  EXPECT_FALSE(GetShmHasLatestContent(compound_backing));

  // Both synchronous and asynchronous CopyToGpuMemoryBuffer must fail safely
  // rather than reading back from stale_gpu_backing or dereferencing nullptr.
  EXPECT_FALSE(compound_backing->CopyToGpuMemoryBuffer());
  EXPECT_FALSE(stale_gpu_backing->GetReadbackToMemoryCalledAndReset());
  EXPECT_FALSE(GetShmHasLatestContent(compound_backing));

  bool async_callback_called = false;
  bool async_success = true;
  compound_backing->CopyToGpuMemoryBufferAsync(base::BindOnce(
      [](bool* called, bool* out_success, bool success) {
        *called = true;
        *out_success = success;
      },
      &async_callback_called, &async_success));
  EXPECT_TRUE(async_callback_called);
  EXPECT_FALSE(async_success);
  EXPECT_FALSE(stale_gpu_backing->GetReadbackToMemoryCalledAndReset());
}

TEST_F(CompoundImageBackingCopyToGpuMemoryBufferTest,
       DynamicAllocationAndContentSyncHistograms) {
  base::HistogramTester histograms;

  // 1. Static/lazy GPU backing syncs from shared memory -> records under
  //    ContentSync.Static.*.
  {
    auto backing = CreateCompoundBacking({SHARED_IMAGE_USAGE_GLES2_READ});
    auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());
    auto factory_rep =
        manager_.Register(std::move(backing), &memory_type_tracker_);

    auto gl_rep = manager_.ProduceGLTexturePassthrough(
        compound_backing->mailbox(), &memory_type_tracker_);
    ASSERT_TRUE(gl_rep);
    auto read_access = gl_rep->BeginScopedAccess(
        GLTextureImageRepresentationBase::kReadAccessMode,
        SharedImageRepresentation::AllowUnclearedAccess::kNo);
    EXPECT_TRUE(read_access);
  }
  // kSharedMemory (10) * 10000 + kTest (0) * 100 + kGL (2) = 100002.
  histograms.ExpectUniqueSample(
      "GPU.CompoundImageBacking.ContentSync.Static.CopyInfo", 100002, 1);
  histograms.ExpectUniqueSample(
      "GPU.CompoundImageBacking.ContentSync.Static.InitialSharedImageUsage",
      static_cast<int32_t>(SHARED_IMAGE_USAGE_GLES2_READ), 1);
  histograms.ExpectTotalCount(
      "GPU.CompoundImageBacking.ContentSync.Dynamic.CopyInfo", 0);

  // 2. Dynamic GPU backing allocation when initial GPU backing rejects Skia
  //    access -> records DynamicAllocation.* and ContentSync.Dynamic.*.
  {
    test_factory_.SetUnsupportedAccessStreamForNextBacking(
        SharedImageAccessStream::kSkia);

    auto backing = CreateCompoundBackingWithDynamicAllocation(
        {SHARED_IMAGE_USAGE_GLES2_READ});
    auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());
    auto factory_rep =
        manager_.Register(std::move(backing), &memory_type_tracker_);

    auto skia_rep =
        manager_.ProduceSkia(compound_backing->mailbox(), &memory_type_tracker_,
                             nullptr, /*required_usages=*/{});
    ASSERT_TRUE(skia_rep);

    histograms.ExpectUniqueSample(
        "GPU.CompoundImageBacking.DynamicAllocation.Success", true, 1);
    histograms.ExpectUniqueSample(
        "GPU.CompoundImageBacking.DynamicAllocation."
        "IncompatibleExistingBackingType",
        SharedImageBackingType::kTest, 1);
    histograms.ExpectUniqueSample(
        "GPU.CompoundImageBacking.DynamicAllocation.HasSharedMemoryBacking",
        true, 1);
    histograms.ExpectUniqueSample(
        "GPU.CompoundImageBacking.DynamicAllocation.IsTransientBacking", false,
        1);

    std::vector<GrBackendSemaphore> begin_semaphores;
    std::vector<GrBackendSemaphore> end_semaphores;
    auto skia_read =
        skia_rep->BeginScopedReadAccess(&begin_semaphores, &end_semaphores);
    EXPECT_TRUE(skia_read);
  }
  // kSharedMemory (10) * 10000 + kTest (0) * 100 + kSkia (0) = 100000.
  histograms.ExpectUniqueSample(
      "GPU.CompoundImageBacking.ContentSync.Dynamic.CopyInfo", 100000, 1);
  histograms.ExpectUniqueSample(
      "GPU.CompoundImageBacking.ContentSync.Dynamic.InitialSharedImageUsage",
      static_cast<int32_t>(SHARED_IMAGE_USAGE_GLES2_READ), 1);
}

TEST_F(CompoundImageBackingCopyToGpuMemoryBufferTest,
       PropagatesClearedRectOnTransientProactiveCopyInNotifyEndAccess) {
  SharedImageManager thread_safe_manager(
      /*thread_safe=*/true, /*display_context_on_another_thread=*/true);
  SharedImageFactory factory(
      GpuPreferences(), GpuDriverBugWorkarounds(), GpuFeatureInfo(),
      /*context_state=*/nullptr, &thread_safe_manager, memory_tracker_,
      /*is_for_display_compositor=*/false);
  factory.RegisterSharedImageBackingFactoryForTesting(&test_factory_);

  constexpr gfx::Size kSize(100, 100);
  SharedImageInfo info(
      viz::SinglePlaneFormat::kRGBA_8888, kSize, gfx::ColorSpace(),
      kTopLeft_GrSurfaceOrigin, kOpaque_SkAlphaType,
      {SHARED_IMAGE_USAGE_GLES2_READ, SHARED_IMAGE_USAGE_GLES2_WRITE,
       SHARED_IMAGE_USAGE_DISPLAY_READ},
      "TestLabel");

  // 1. Negative path: when proactive CopyImage fails in NotifyEndAccess,
  // the permanent backing is not marked cleared.
  {
    auto backing = CompoundImageBacking::Create(&factory, Mailbox::Generate(),
                                                info, kNullSurfaceHandle);
    ASSERT_TRUE(backing);
    auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());
    ASSERT_TRUE(compound_backing->is_thread_safe());
    auto factory_rep =
        thread_safe_manager.Register(std::move(backing), &memory_type_tracker_);

    TestImageBacking* permanent_backing = GetGpuBackings(compound_backing)[0];
    permanent_backing->set_upload_from_memory_succeeds(false);

    auto transient = std::make_unique<TestImageBacking>(
        compound_backing->mailbox(), info, kTestBackingSize);
    ASSERT_TRUE(compound_backing->NotifyBeginAccess(
        transient.get(), RepresentationAccessMode::kWrite,
        SharedImageAccessStream::kDawn));
    transient->SetClearedRect(gfx::Rect(kSize));
    compound_backing->NotifyEndAccess(transient.get(),
                                      RepresentationAccessMode::kWrite);

    EXPECT_FALSE(permanent_backing->IsCleared());
  }

  // 2. Inner-backing clear (e.g. Dawn EndAccess calling SetClearedRect() on the
  // inner transient backing without calling CompoundImageBacking::SetCleared)
  // propagates partial and full ClearedRects to both the permanent backing and
  // CompoundImageBacking.
  {
    auto backing = CompoundImageBacking::Create(&factory, Mailbox::Generate(),
                                                info, kNullSurfaceHandle);
    ASSERT_TRUE(backing);
    auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());
    auto factory_rep =
        thread_safe_manager.Register(std::move(backing), &memory_type_tracker_);

    TestImageBacking* permanent_backing = GetGpuBackings(compound_backing)[0];
    auto transient = std::make_unique<TestImageBacking>(
        compound_backing->mailbox(), info, kTestBackingSize);
    ASSERT_TRUE(compound_backing->NotifyBeginAccess(
        transient.get(), RepresentationAccessMode::kWrite,
        SharedImageAccessStream::kDawn));
    transient->SetClearedRect(gfx::Rect(10, 10, 50, 50));
    compound_backing->NotifyEndAccess(transient.get(),
                                      RepresentationAccessMode::kWrite);

    EXPECT_EQ(permanent_backing->ClearedRect(), gfx::Rect(10, 10, 50, 50));
    EXPECT_EQ(compound_backing->ClearedRect(), gfx::Rect(10, 10, 50, 50));

    ASSERT_TRUE(compound_backing->NotifyBeginAccess(
        transient.get(), RepresentationAccessMode::kWrite,
        SharedImageAccessStream::kDawn));
    transient->SetClearedRect(gfx::Rect(kSize));
    compound_backing->NotifyEndAccess(transient.get(),
                                      RepresentationAccessMode::kWrite);

    EXPECT_TRUE(permanent_backing->IsCleared());
    EXPECT_TRUE(compound_backing->IsCleared());
  }

  // 3. Writing to an already-cleared CompoundImageBacking through a newly
  // produced transient representation (where SetClearedRect() is not called
  // again because gl_rep->IsCleared() is already true) preserves ClearedRect()
  // on both the permanent backing and CompoundImageBacking.
  {
    test_factory_.SetUnsupportedAccessStreamForNextBacking(
        SharedImageAccessStream::kGL);
    auto backing = CompoundImageBacking::Create(&factory, Mailbox::Generate(),
                                                info, kNullSurfaceHandle);
    ASSERT_TRUE(backing);
    auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());
    compound_backing->SetClearedRect(gfx::Rect(kSize));
    auto factory_rep =
        thread_safe_manager.Register(std::move(backing), &memory_type_tracker_);

    TestImageBacking* permanent_backing = GetGpuBackings(compound_backing)[0];
    ASSERT_TRUE(permanent_backing->IsCleared());

    auto gl_rep = thread_safe_manager.ProduceGLTexturePassthrough(
        compound_backing->mailbox(), &memory_type_tracker_);
    ASSERT_TRUE(gl_rep);
    EXPECT_EQ(GetGpuBackings(compound_backing).size(), 1u);
    {
      auto gl_access = gl_rep->BeginScopedAccess(
          GL_SHARED_IMAGE_ACCESS_MODE_READWRITE_CHROMIUM,
          SharedImageRepresentation::AllowUnclearedAccess::kNo);
      ASSERT_TRUE(gl_access);
    }

    EXPECT_TRUE(permanent_backing->GetUploadFromMemoryCalledAndReset());
    EXPECT_TRUE(permanent_backing->IsCleared());
    EXPECT_TRUE(compound_backing->IsCleared());
  }

  // 4. SetClearedRect() and NotifyBeginAccess() only mark the active/synced
  // backing as cleared (leaving stale backings uncleared), whereas resetting to
  // an empty rect clears the state on all backings including stale ones.
  {
    test_factory_.SetUnsupportedAccessStreamForNextBacking(
        SharedImageAccessStream::kGL);
    auto backing = CompoundImageBacking::Create(
        GetSharedImageFactory(), Mailbox::Generate(), info, kNullSurfaceHandle);
    ASSERT_TRUE(backing);
    auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());
    auto factory_rep =
        manager_.Register(std::move(backing), &memory_type_tracker_);

    auto gl_rep = manager_.ProduceGLTexturePassthrough(
        compound_backing->mailbox(), &memory_type_tracker_);
    ASSERT_TRUE(gl_rep);

    auto gpu_backings = GetGpuBackings(compound_backing);
    ASSERT_EQ(gpu_backings.size(), 2u);
    TestImageBacking* stale_backing = gpu_backings[0];
    TestImageBacking* latest_backing = gpu_backings[1];
    EXPECT_FALSE(stale_backing->IsCleared());
    EXPECT_FALSE(latest_backing->IsCleared());

    // Clearing via `gl_rep->SetClearedRect()` during write access updates
    // `latest_backing` and `compound_backing`, while leaving `stale_backing`
    // uncleared.
    {
      auto gl_access = gl_rep->BeginScopedAccess(
          GL_SHARED_IMAGE_ACCESS_MODE_READWRITE_CHROMIUM,
          SharedImageRepresentation::AllowUnclearedAccess::kYes);
      ASSERT_TRUE(gl_access);
      gl_rep->SetClearedRect(gfx::Rect(kSize));
    }

    EXPECT_TRUE(latest_backing->IsCleared());
    EXPECT_TRUE(compound_backing->IsCleared());
    EXPECT_FALSE(stale_backing->IsCleared());

    // Syncing `latest_backing` into a transient backing marks the transient
    // backing cleared while leaving `stale_backing` uncleared.
    auto transient = std::make_unique<TestImageBacking>(
        compound_backing->mailbox(), info, kTestBackingSize);
    ASSERT_TRUE(compound_backing->NotifyBeginAccess(
        transient.get(), RepresentationAccessMode::kRead,
        SharedImageAccessStream::kDawn));
    compound_backing->NotifyEndAccess(transient.get(),
                                      RepresentationAccessMode::kRead);

    EXPECT_TRUE(transient->IsCleared());
    EXPECT_FALSE(stale_backing->IsCleared());

    // Syncing `latest_backing` into `stale_backing` now marks `stale_backing`
    // cleared as well.
    ASSERT_TRUE(compound_backing->NotifyBeginAccess(
        stale_backing, RepresentationAccessMode::kRead,
        SharedImageAccessStream::kSkia));
    compound_backing->NotifyEndAccess(stale_backing,
                                      RepresentationAccessMode::kRead);

    EXPECT_TRUE(stale_backing->IsCleared());

    // Make `stale_backing` stale again, then reset to an empty rect (e.g.
    // WEBGPU_MAILBOX_DISCARD before BeginAccess). Both `latest_backing` and
    // `stale_backing` must be marked uncleared.
    {
      auto gl_access = gl_rep->BeginScopedAccess(
          GL_SHARED_IMAGE_ACCESS_MODE_READWRITE_CHROMIUM,
          SharedImageRepresentation::AllowUnclearedAccess::kNo);
      ASSERT_TRUE(gl_access);
    }
    gl_rep->SetClearedRect(gfx::Rect());

    EXPECT_FALSE(compound_backing->IsCleared());
    EXPECT_FALSE(latest_backing->IsCleared());
    EXPECT_FALSE(stale_backing->IsCleared());
  }
}

TEST_F(CompoundImageBackingCopyToGpuMemoryBufferTest,
       SkipsCopyFromUninitializedInitialBackingOnDynamicAllocation) {
  base::HistogramTester histograms;

  // Make the initial GPU backing refuse GL access so that
  // ProduceGLTexturePassthrough() dynamically allocates a second GPU backing.
  test_factory_.SetUnsupportedAccessStreamForNextBacking(
      SharedImageAccessStream::kGL);

  constexpr gfx::Size kSize(100, 100);
  SharedImageInfo info(
      viz::SinglePlaneFormat::kRGBA_8888, kSize, gfx::ColorSpace(),
      kTopLeft_GrSurfaceOrigin, kOpaque_SkAlphaType,
      {SHARED_IMAGE_USAGE_GLES2_READ, SHARED_IMAGE_USAGE_GLES2_WRITE,
       SHARED_IMAGE_USAGE_DISPLAY_READ},
      "TestLabel");
  auto backing = CompoundImageBacking::Create(
      GetSharedImageFactory(), Mailbox::Generate(), info, kNullSurfaceHandle);
  ASSERT_TRUE(backing);
  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());
  EXPECT_FALSE(compound_backing->IsCleared());

  auto factory_rep =
      manager_.Register(std::move(backing), &memory_type_tracker_);

  auto gl_rep = manager_.ProduceGLTexturePassthrough(
      compound_backing->mailbox(), &memory_type_tracker_);
  ASSERT_TRUE(gl_rep);

  auto gpu_backings = GetGpuBackings(compound_backing);
  ASSERT_EQ(gpu_backings.size(), 2u);
  EXPECT_FALSE(gpu_backings[0]->IsCleared());
  EXPECT_FALSE(gpu_backings[1]->IsCleared());

  // Beginning write access on the dynamically allocated GL backing when the
  // initial GPU backing has never been cleared must not attempt to copy
  // uninitialized pixels from `gpu_backings[0]` to `gpu_backings[1]`.
  {
    auto gl_access = gl_rep->BeginScopedAccess(
        GL_SHARED_IMAGE_ACCESS_MODE_READWRITE_CHROMIUM,
        SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(gl_access);
    gl_rep->SetClearedRect(gfx::Rect(kSize));
  }

  histograms.ExpectTotalCount("GPU.CompoundImageBacking.ContentSync.Success",
                              0);
  EXPECT_FALSE(gpu_backings[0]->GetReadbackToMemoryCalledAndReset());
  EXPECT_FALSE(gpu_backings[1]->GetUploadFromMemoryCalledAndReset());
  EXPECT_TRUE(compound_backing->IsCleared());
  EXPECT_TRUE(GetGpuHasLatestContent(compound_backing));

  // Once `gpu_backings[1]` has been cleared, reading via `gpu_backings[0]`
  // (Skia stream) must synchronize the initialized content.
  std::vector<GrBackendSemaphore> begin_semaphores;
  std::vector<GrBackendSemaphore> end_semaphores;
  auto skia_rep =
      manager_.ProduceSkia(compound_backing->mailbox(), &memory_type_tracker_,
                           nullptr, /*required_usages=*/{});
  ASSERT_TRUE(skia_rep);
  {
    auto skia_read =
        skia_rep->BeginScopedReadAccess(&begin_semaphores, &end_semaphores);
    ASSERT_TRUE(skia_read);
  }
  histograms.ExpectUniqueSample("GPU.CompoundImageBacking.ContentSync.Success",
                                true, 1);
  EXPECT_TRUE(gpu_backings[1]->GetReadbackToMemoryCalledAndReset());
  EXPECT_TRUE(gpu_backings[0]->GetUploadFromMemoryCalledAndReset());
}

TEST_F(CompoundImageBackingCopyToGpuMemoryBufferTest,
       TransientBackingWritePropagatesClearedRectOnEndAccess) {
  shared_image_factory_ = std::make_unique<SharedImageFactory>(
      GpuPreferences(), GpuDriverBugWorkarounds(), GpuFeatureInfo(),
      /*context_state=*/nullptr, &manager_, memory_tracker_,
      /*is_for_display_compositor=*/false);

  // SHARED_IMAGE_USAGE_WEBNN_SHARED_TENSOR makes IsSharedBetweenThreads()
  // return true so that CompoundImageBacking::is_thread_safe() is true.
  const SharedImageUsageSet usage = {SHARED_IMAGE_USAGE_GLES2_WRITE,
                                     SHARED_IMAGE_USAGE_DISPLAY_READ,
                                     SHARED_IMAGE_USAGE_WEBNN_SHARED_TENSOR};
  auto initial_gpu_backing = std::make_unique<TestImageBacking>(
      Mailbox::Generate(),
      SharedImageInfo(viz::SinglePlaneFormat::kRGBA_8888, gfx::Size(100, 100),
                      gfx::ColorSpace(), kTopLeft_GrSurfaceOrigin,
                      kOpaque_SkAlphaType, usage, "InitialGpu"),
      kTestBackingSize);
  auto* permanent_gpu_backing = initial_gpu_backing.get();

  auto backing = WrapExternal(std::move(initial_gpu_backing),
                              shared_image_factory_->GetFactoryRef());
  auto* compound_backing = backing.get();
  ASSERT_TRUE(compound_backing->is_thread_safe());
  auto factory_rep =
      manager_.Register(std::move(backing), &memory_type_tracker_);

  EXPECT_FALSE(compound_backing->IsCleared());
  EXPECT_FALSE(permanent_gpu_backing->IsCleared());

  auto transient = std::make_unique<TestImageBacking>(
      compound_backing->mailbox(),
      SharedImageInfo(compound_backing->format(), compound_backing->size(),
                      compound_backing->color_space(),
                      compound_backing->surface_origin(),
                      compound_backing->alpha_type(), compound_backing->usage(),
                      "Transient"),
      kTestBackingSize);

  // Begin write access on the transient backing (e.g. during EnsureClear).
  ASSERT_TRUE(compound_backing->NotifyBeginAccess(
      transient.get(), RepresentationAccessMode::kWrite,
      SharedImageAccessStream::kGL));

  // Clear the transient backing and the compound backing while the write access
  // is active. Because the transient backing is not a permanent element,
  // permanent_gpu_backing does not hold the latest content during the write.
  compound_backing->SetCleared();
  transient->SetCleared();
  EXPECT_FALSE(permanent_gpu_backing->IsCleared());

  // Ending write access proactively copies from the transient backing to the
  // permanent element and must also propagate the cleared rect.
  compound_backing->NotifyEndAccess(transient.get(),
                                    RepresentationAccessMode::kWrite);
  EXPECT_TRUE(transient->GetReadbackToMemoryCalledAndReset());
  EXPECT_TRUE(permanent_gpu_backing->GetUploadFromMemoryCalledAndReset());
  EXPECT_TRUE(permanent_gpu_backing->IsCleared());
  EXPECT_TRUE(compound_backing->IsCleared());

  // A subsequent access on the transient backing syncs back from the permanent
  // element and must preserve the cleared state.
  ASSERT_TRUE(compound_backing->NotifyBeginAccess(
      transient.get(), RepresentationAccessMode::kWrite,
      SharedImageAccessStream::kGL));
  EXPECT_TRUE(transient->IsCleared());
  EXPECT_TRUE(compound_backing->IsCleared());
  compound_backing->NotifyEndAccess(transient.get(),
                                    RepresentationAccessMode::kWrite);
}

TEST_F(CompoundImageBackingCopyToGpuMemoryBufferTest,
       CopyToGpuMemoryBufferAsync) {
  SharedImageManager thread_safe_manager(
      /*thread_safe=*/true, /*display_context_on_another_thread=*/true);
  SharedImageFactory factory(
      GpuPreferences(), GpuDriverBugWorkarounds(), GpuFeatureInfo(),
      /*context_state=*/nullptr, &thread_safe_manager, memory_tracker_,
      /*is_for_display_compositor=*/false);
  factory.RegisterSharedImageBackingFactoryForTesting(&test_factory_);

  auto backing = CreateCompoundBackingWithFactory(
      {SHARED_IMAGE_USAGE_GLES2_READ, SHARED_IMAGE_USAGE_GLES2_WRITE},
      factory.GetFactoryRef());
  ASSERT_TRUE(backing);
  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());
  ASSERT_TRUE(compound_backing->is_thread_safe());
  auto factory_rep =
      thread_safe_manager.Register(std::move(backing), &memory_type_tracker_);

  auto gl_rep = thread_safe_manager.ProduceGLTexturePassthrough(
      compound_backing->mailbox(), &memory_type_tracker_);
  ASSERT_TRUE(gl_rep);
  {
    auto gl_access = gl_rep->BeginScopedAccess(
        GL_SHARED_IMAGE_ACCESS_MODE_READWRITE_CHROMIUM,
        SharedImageRepresentation::AllowUnclearedAccess::kNo);
    ASSERT_TRUE(gl_access);
  }
  TestImageBacking* gpu_backing = GetGpuBacking(compound_backing);
  ASSERT_TRUE(gpu_backing);
  EXPECT_FALSE(GetShmHasLatestContent(compound_backing));

  // TestImageBacking::ReadbackToMemoryAsync runs completion synchronously; on a
  // thread-safe CompoundImageBacking, both CopyImageAsync and the caller's
  // callback must execute outside AutoLock so lock-acquiring methods succeed.
  bool callback_ran = false;
  compound_backing->CopyToGpuMemoryBufferAsync(
      base::BindLambdaForTesting([&](bool success) {
        callback_ran = true;
        EXPECT_TRUE(success);
        EXPECT_EQ(compound_backing->ClearedRect(), gfx::Rect(100, 100));
        EXPECT_FALSE(compound_backing->GetGpuMemoryBufferHandle().is_null());
      }));
  EXPECT_TRUE(callback_ran);
  EXPECT_TRUE(gpu_backing->GetReadbackToMemoryCalledAndReset());
  EXPECT_TRUE(GetShmHasLatestContent(compound_backing));

  // Subsequent call when shm_element already holds the latest content skips
  // readback and still runs the callback outside AutoLock.
  callback_ran = false;
  compound_backing->CopyToGpuMemoryBufferAsync(
      base::BindLambdaForTesting([&](bool success) {
        callback_ran = true;
        EXPECT_TRUE(success);
        EXPECT_EQ(compound_backing->ClearedRect(), gfx::Rect(100, 100));
      }));
  EXPECT_TRUE(callback_ran);
  EXPECT_FALSE(gpu_backing->GetReadbackToMemoryCalledAndReset());

  // Non-shared-memory wrapped CompoundImageBacking safely rejects both sync and
  // async CopyToGpuMemoryBuffer() calls.
  auto gpu_only_backing = CompoundImageBacking::Create(
      &factory, Mailbox::Generate(),
      SharedImageInfo(
          viz::SinglePlaneFormat::kRGBA_8888, gfx::Size(100, 100),
          gfx::ColorSpace(), kTopLeft_GrSurfaceOrigin, kOpaque_SkAlphaType,
          {SHARED_IMAGE_USAGE_GLES2_READ, SHARED_IMAGE_USAGE_GLES2_WRITE},
          "GpuOnly"),
      kNullSurfaceHandle);
  ASSERT_TRUE(gpu_only_backing);
  auto gpu_only_rep = thread_safe_manager.Register(std::move(gpu_only_backing),
                                                   &memory_type_tracker_);
  EXPECT_FALSE(gpu_only_rep->CopyToGpuMemoryBuffer());
  callback_ran = false;
  gpu_only_rep->CopyToGpuMemoryBufferAsync(
      base::BindLambdaForTesting([&](bool success) {
        callback_ran = true;
        EXPECT_FALSE(success);
      }));
  EXPECT_TRUE(callback_ran);
}

// An async CopyToGpuMemoryBuffer() that completes after a newer GPU write must
// not mark shared memory as holding that newer content.
TEST_F(CompoundImageBackingCopyToGpuMemoryBufferTest,
       AsyncCopyCompletingAfterGpuWriteLeavesSharedMemoryStale) {
  copy_manager_ = base::MakeRefCounted<SharedImageCopyManager>();
  auto owned_strategy = std::make_unique<DeferredReadbackCopyStrategy>();
  auto* strategy = owned_strategy.get();
  copy_manager_->AddStrategy(std::move(owned_strategy));

  auto backing = CreateCompoundBacking(
      {SHARED_IMAGE_USAGE_GLES2_READ, SHARED_IMAGE_USAGE_GLES2_WRITE});
  ASSERT_TRUE(backing);
  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());
  ASSERT_FALSE(compound_backing->is_thread_safe());
  auto factory_rep =
      manager_.Register(std::move(backing), &memory_type_tracker_);
  auto gl_rep = manager_.ProduceGLTexturePassthrough(
      compound_backing->mailbox(), &memory_type_tracker_);
  ASSERT_TRUE(gl_rep);
  auto write_gpu = [&] {
    auto gl_access = gl_rep->BeginScopedAccess(
        GL_SHARED_IMAGE_ACCESS_MODE_READWRITE_CHROMIUM,
        SharedImageRepresentation::AllowUnclearedAccess::kNo);
    ASSERT_TRUE(gl_access);
  };
  write_gpu();
  ASSERT_FALSE(GetShmHasLatestContent(compound_backing));

  bool callback_ran = false;
  compound_backing->CopyToGpuMemoryBufferAsync(
      base::BindLambdaForTesting([&](bool success) {
        callback_ran = true;
        EXPECT_TRUE(success);
      }));
  ASSERT_TRUE(strategy->HasPendingCopy());
  EXPECT_FALSE(callback_ran);

  // A newer GPU write lands while the readback is still in flight.
  write_gpu();
  strategy->RunPendingCopy();
  EXPECT_TRUE(callback_ran);
  EXPECT_FALSE(GetShmHasLatestContent(compound_backing));
  EXPECT_TRUE(GetGpuHasLatestContent(compound_backing));

  // The next readback must copy the newer GPU content instead of returning
  // immediately.
  callback_ran = false;
  compound_backing->CopyToGpuMemoryBufferAsync(
      base::BindLambdaForTesting([&](bool success) {
        callback_ran = true;
        EXPECT_TRUE(success);
      }));
  ASSERT_TRUE(strategy->HasPendingCopy());
  EXPECT_FALSE(callback_ran);
  strategy->RunPendingCopy();
  EXPECT_TRUE(callback_ran);
  EXPECT_TRUE(GetShmHasLatestContent(compound_backing));
}

// An async CopyToGpuMemoryBuffer() that completes after Update() must not
// overwrite the newer content id that Update() gave shared memory.
TEST_F(CompoundImageBackingCopyToGpuMemoryBufferTest,
       AsyncCopyCompletingAfterUpdateKeepsSharedMemoryLatest) {
  copy_manager_ = base::MakeRefCounted<SharedImageCopyManager>();
  auto owned_strategy = std::make_unique<DeferredReadbackCopyStrategy>();
  auto* strategy = owned_strategy.get();
  copy_manager_->AddStrategy(std::move(owned_strategy));

  auto backing = CreateCompoundBacking(
      {SHARED_IMAGE_USAGE_GLES2_READ, SHARED_IMAGE_USAGE_GLES2_WRITE});
  ASSERT_TRUE(backing);
  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());
  ASSERT_FALSE(compound_backing->is_thread_safe());
  auto factory_rep =
      manager_.Register(std::move(backing), &memory_type_tracker_);
  auto gl_rep = manager_.ProduceGLTexturePassthrough(
      compound_backing->mailbox(), &memory_type_tracker_);
  ASSERT_TRUE(gl_rep);
  {
    auto gl_access = gl_rep->BeginScopedAccess(
        GL_SHARED_IMAGE_ACCESS_MODE_READWRITE_CHROMIUM,
        SharedImageRepresentation::AllowUnclearedAccess::kNo);
    ASSERT_TRUE(gl_access);
  }
  ASSERT_FALSE(GetShmHasLatestContent(compound_backing));

  bool callback_ran = false;
  compound_backing->CopyToGpuMemoryBufferAsync(
      base::BindLambdaForTesting([&](bool success) {
        callback_ran = true;
        EXPECT_TRUE(success);
      }));
  ASSERT_TRUE(strategy->HasPendingCopy());

  // The client writes shared memory while the readback is still in flight.
  compound_backing->Update(gfx::GpuFenceHandle());
  ASSERT_TRUE(GetShmHasLatestContent(compound_backing));

  strategy->RunPendingCopy();
  EXPECT_TRUE(callback_ran);
  EXPECT_TRUE(GetShmHasLatestContent(compound_backing));
  EXPECT_FALSE(GetGpuHasLatestContent(compound_backing));
}

// Regression test for crbug.com/575201181: calling Update() on a GPU-only
// CompoundImageBacking must not invoke Update() on elements_[0] or promote an
// unwritten initial element ahead of a dynamically allocated element that
// initialized the image.
TEST_F(CompoundImageBackingCopyToGpuMemoryBufferTest,
       UpdateIgnoredForGpuOnlyCompoundBacking) {
  copy_manager_ = base::MakeRefCounted<SharedImageCopyManager>();
  auto owned_copy_strategy = std::make_unique<TestBackingCopyStrategy>();
  auto* copy_strategy = owned_copy_strategy.get();
  copy_manager_->AddStrategy(std::move(owned_copy_strategy));

  auto owned_initial_backing = std::make_unique<TestImageBackingTrackingUpdate>(
      Mailbox::Generate(),
      SharedImageInfo(
          viz::SinglePlaneFormat::kRGBA_8888, gfx::Size(16, 16),
          gfx::ColorSpace(), kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
          {SHARED_IMAGE_USAGE_GLES2_READ, SHARED_IMAGE_USAGE_GLES2_WRITE,
           SHARED_IMAGE_USAGE_DISPLAY_READ},
          "GpuOnlyInitial"),
      kTestBackingSize, SharedImageAccessStream::kSkia);
  auto* initial_backing = owned_initial_backing.get();
  ASSERT_FALSE(initial_backing->IsCleared());

  auto compound = WrapExternal(std::move(owned_initial_backing),
                               GetDynamicAllocationFactoryRef(),
                               /*has_external_access=*/false);
  auto* compound_backing = compound.get();
  EXPECT_EQ(CountElementsWithAccessStream(compound_backing,
                                          SharedImageAccessStream::kExternal),
            0u);
  auto factory_rep =
      manager_.Register(std::move(compound), &memory_type_tracker_);

  // Force the dynamically allocated Skia element to refuse GL so subsequent GL
  // access still targets `initial_backing` (elements_[0]).
  test_factory_.SetUnsupportedAccessStreamForNextBacking(
      SharedImageAccessStream::kGL);
  auto skia_rep =
      manager_.ProduceSkia(compound_backing->mailbox(), &memory_type_tracker_,
                           nullptr, /*required_usages=*/{});
  ASSERT_TRUE(skia_rep);

  auto element_backings = GetAllElementBackings(compound_backing);
  ASSERT_EQ(element_backings.size(), 2u);
  auto* skia_backing = element_backings[1];
  EXPECT_EQ(CountElementsWithAccessStream(compound_backing,
                                          SharedImageAccessStream::kExternal),
            0u);

  // Write to the dynamically allocated Skia element and mark cleared.
  std::vector<GrBackendSemaphore> begin_semaphores;
  std::vector<GrBackendSemaphore> end_semaphores;
  {
    auto skia_write = skia_rep->BeginScopedWriteAccess(
        &begin_semaphores, &end_semaphores,
        SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(skia_write);
    skia_rep->SetCleared();
  }
  EXPECT_TRUE(compound_backing->IsCleared());
  EXPECT_TRUE(skia_backing->IsCleared());
  EXPECT_FALSE(initial_backing->IsCleared());
  EXPECT_TRUE(ElementHasLatestContent(compound_backing, skia_backing));
  EXPECT_FALSE(ElementHasLatestContent(compound_backing, initial_backing));

  // An Update() call on this GPU-only compound must be ignored without calling
  // initial_backing->Update() or promoting initial_backing to latest content.
  compound_backing->Update(gfx::GpuFenceHandle());
  EXPECT_EQ(initial_backing->update_count(), 0);
  EXPECT_TRUE(ElementHasLatestContent(compound_backing, skia_backing));
  EXPECT_FALSE(ElementHasLatestContent(compound_backing, initial_backing));
  EXPECT_FALSE(initial_backing->IsCleared());

  // Subsequent Skia read on `skia_backing` remains fast-path without copying
  // from `initial_backing`.
  {
    auto skia_read =
        skia_rep->BeginScopedReadAccess(&begin_semaphores, &end_semaphores);
    EXPECT_TRUE(skia_read);
  }
  EXPECT_EQ(copy_strategy->copy_count(), 0);

  // Subsequent GL read on `initial_backing` must still synchronize from
  // `skia_backing` (and fail if the copy fails rather than exposing
  // uninitialized memory).
  auto gl_rep = manager_.ProduceGLTexturePassthrough(
      compound_backing->mailbox(), &memory_type_tracker_);
  ASSERT_TRUE(gl_rep);
  copy_strategy->set_copies_succeed(false);
  EXPECT_FALSE(gl_rep->BeginScopedAccess(
      GLTextureImageRepresentationBase::kReadAccessMode,
      SharedImageRepresentation::AllowUnclearedAccess::kNo));
  EXPECT_EQ(copy_strategy->copy_count(), 1);
  EXPECT_FALSE(initial_backing->IsCleared());

  copy_strategy->set_copies_succeed(true);
  {
    auto gl_access = gl_rep->BeginScopedAccess(
        GLTextureImageRepresentationBase::kReadAccessMode,
        SharedImageRepresentation::AllowUnclearedAccess::kNo);
    EXPECT_TRUE(gl_access);
  }
  EXPECT_EQ(copy_strategy->copy_count(), 2);
  EXPECT_TRUE(initial_backing->IsCleared());

  // Also verify GPU-only CompoundImageBacking::Create(..., SurfaceHandle)
  // omits `kExternal` and ignores Update().
  SharedImageInfo create_info(
      viz::SinglePlaneFormat::kRGBA_8888, gfx::Size(16, 16), gfx::ColorSpace(),
      kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
      {SHARED_IMAGE_USAGE_GLES2_READ, SHARED_IMAGE_USAGE_GLES2_WRITE},
      "CreatedGpuOnly");
  auto created =
      CompoundImageBacking::Create(GetSharedImageFactory(), Mailbox::Generate(),
                                   create_info, kNullSurfaceHandle);
  ASSERT_TRUE(created);
  auto* created_compound = static_cast<CompoundImageBacking*>(created.get());
  EXPECT_EQ(CountElementsWithAccessStream(created_compound,
                                          SharedImageAccessStream::kExternal),
            0u);
  auto created_rep =
      manager_.Register(std::move(created), &memory_type_tracker_);
  created_compound->Update(gfx::GpuFenceHandle());
  EXPECT_FALSE(created_compound->IsCleared());
}

TEST_F(CompoundImageBackingCopyToGpuMemoryBufferTest,
       ExternalAccessStreamRoutesUpdateToSingleGmbElement) {
  auto owned_mappable_backing =
      std::make_unique<TestImageBackingTrackingUpdate>(
          Mailbox::Generate(),
          SharedImageInfo(
              viz::SinglePlaneFormat::kRGBA_8888, gfx::Size(16, 16),
              gfx::ColorSpace(), kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
              {SHARED_IMAGE_USAGE_GLES2_READ, SHARED_IMAGE_USAGE_GLES2_WRITE,
               SHARED_IMAGE_USAGE_DISPLAY_READ,
               SHARED_IMAGE_USAGE_CPU_WRITE_ONLY},
              "MappableExternal"),
          kTestBackingSize, SharedImageAccessStream::kGL);
  owned_mappable_backing->SetCleared();
  auto* mappable_backing = owned_mappable_backing.get();

  auto compound = WrapExternal(std::move(owned_mappable_backing),
                               GetDynamicAllocationFactoryRef(),
                               /*has_external_access=*/true);
  auto* compound_backing = compound.get();
  auto factory_rep =
      manager_.Register(std::move(compound), &memory_type_tracker_);
  EXPECT_TRUE(compound_backing->IsCleared());
  EXPECT_EQ(CountElementsWithAccessStream(compound_backing,
                                          SharedImageAccessStream::kExternal),
            1u);
  EXPECT_TRUE(ElementHasAccessStream(compound_backing, mappable_backing,
                                     SharedImageAccessStream::kExternal));

  auto gl_rep = manager_.ProduceGLTexturePassthrough(
      compound_backing->mailbox(), &memory_type_tracker_);
  ASSERT_TRUE(gl_rep);
  {
    auto gl_write = gl_rep->BeginScopedAccess(
        GL_SHARED_IMAGE_ACCESS_MODE_READWRITE_CHROMIUM,
        SharedImageRepresentation::AllowUnclearedAccess::kNo);
    ASSERT_TRUE(gl_write);
  }
  auto element_backings = GetAllElementBackings(compound_backing);
  ASSERT_EQ(element_backings.size(), 2u);
  auto* gl_backing = element_backings[1];
  EXPECT_EQ(CountElementsWithAccessStream(compound_backing,
                                          SharedImageAccessStream::kExternal),
            1u);
  EXPECT_FALSE(ElementHasAccessStream(compound_backing, gl_backing,
                                      SharedImageAccessStream::kExternal));
  EXPECT_TRUE(ElementHasLatestContent(compound_backing, gl_backing));
  EXPECT_FALSE(ElementHasLatestContent(compound_backing, mappable_backing));

  // External update forwards to the `kExternal` element and promotes it back to
  // holding the latest content.
  compound_backing->Update(gfx::GpuFenceHandle());
  EXPECT_EQ(mappable_backing->update_count(), 1);
  EXPECT_TRUE(ElementHasLatestContent(compound_backing, mappable_backing));

  // After an explicit discard (e.g. WEBGPU_MAILBOX_DISCARD), Update() must not
  // re-mark the backing or container cleared without an actual GPU clear.
  compound_backing->SetClearedRect(gfx::Rect());
  EXPECT_FALSE(mappable_backing->IsCleared());
  EXPECT_FALSE(compound_backing->IsCleared());

  compound_backing->Update(gfx::GpuFenceHandle());
  EXPECT_EQ(mappable_backing->update_count(), 2);
  EXPECT_FALSE(mappable_backing->IsCleared());
  EXPECT_FALSE(compound_backing->IsCleared());

  // Shared-memory + lazy GPU compound also assigns `kExternal` exclusively to
  // the shared-memory element.
  auto shm_compound = CreateCompoundBacking(
      {SHARED_IMAGE_USAGE_GLES2_READ, SHARED_IMAGE_USAGE_GLES2_WRITE});
  auto* shm_compound_ptr =
      static_cast<CompoundImageBacking*>(shm_compound.get());
  EXPECT_EQ(CountElementsWithAccessStream(shm_compound_ptr,
                                          SharedImageAccessStream::kExternal),
            1u);
  EXPECT_TRUE(ElementHasAccessStream(shm_compound_ptr,
                                     GetShmImageBacking(shm_compound_ptr),
                                     SharedImageAccessStream::kExternal));
}

// Fixture for shared memory compound backings whose GPU usage is shared
// between threads, e.g. DISPLAY_* usage under DrDC.
class CompoundImageBackingSharedBetweenThreadsTest
    : public CompoundImageBackingTest {
 protected:
  CompoundImageBackingSharedBetweenThreadsTest()
      : thread_safe_manager_(/*thread_safe=*/true,
                             /*display_context_on_another_thread=*/true),
        factory_(GpuPreferences(),
                 GpuDriverBugWorkarounds(),
                 GpuFeatureInfo(),
                 /*context_state=*/nullptr,
                 &thread_safe_manager_,
                 memory_tracker_,
                 /*is_for_display_compositor=*/false) {
    factory_.RegisterSharedImageBackingFactoryForTesting(&test_factory_);
  }

  std::unique_ptr<SharedImageBacking> CreateSharedBetweenThreadsBacking(
      SharedImageUsageSet usage) {
    return CreateSharedMemory(&factory_, usage);
  }

  base::test::TaskEnvironment task_environment_;
  ScopedGLDisabled gl_disabled_;
  SharedImageManager thread_safe_manager_;
  SharedImageFactory factory_;
};

TEST_F(CompoundImageBackingSharedBetweenThreadsTest,
       GpuBackingIsThreadSafeAndCreatedEagerly) {
  auto backing = CreateSharedBetweenThreadsBacking(
      {SHARED_IMAGE_USAGE_RASTER_WRITE, SHARED_IMAGE_USAGE_DISPLAY_READ});
  ASSERT_TRUE(backing);
  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());
  EXPECT_TRUE(compound_backing->is_thread_safe());

  // The GPU backing is created now, on the creating thread, rather than on
  // first access, which may happen on the display compositor thread.
  EXPECT_TRUE(HasGpuBacking(compound_backing));
  EXPECT_FALSE(HasGpuCreateBackingCallback(compound_backing));
  EXPECT_EQ(test_factory_.created_thread_safe(), std::vector<bool>({true}));
}

TEST_F(CompoundImageBackingSharedBetweenThreadsTest,
       FailsIfGpuBackingCreationFails) {
  base::HistogramTester histograms;
  test_factory_.SetAllocationsShouldFail(true);
  EXPECT_FALSE(CreateSharedBetweenThreadsBacking(
      {SHARED_IMAGE_USAGE_RASTER_WRITE, SHARED_IMAGE_USAGE_DISPLAY_READ}));
  // Failed eager allocation must not inflate TotalElementsAllocated to 2.
  histograms.ExpectUniqueSample(
      "GPU.CompoundImageBacking.TotalElementsAllocated", 1, 1);
}

TEST_F(CompoundImageBackingSharedBetweenThreadsTest,
       UploadFromSharedMemoryOnAnotherThread) {
  auto backing = CreateSharedBetweenThreadsBacking(
      {SHARED_IMAGE_USAGE_RASTER_WRITE, SHARED_IMAGE_USAGE_DISPLAY_READ});
  ASSERT_TRUE(backing);
  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());
  ASSERT_TRUE(compound_backing->is_thread_safe());
  TestImageBacking* gpu_backing = GetGpuBacking(compound_backing);
  ASSERT_TRUE(gpu_backing);

  // The client writes shared memory on this thread; the display compositor
  // thread then reads the GPU backing, which uploads from shared memory there.
  compound_backing->Update(gfx::GpuFenceHandle());
  base::RunLoop run_loop;
  base::ThreadPool::PostTaskAndReply(
      FROM_HERE, base::BindLambdaForTesting([&] {
        ASSERT_TRUE(compound_backing->NotifyBeginAccess(
            gpu_backing, RepresentationAccessMode::kRead,
            SharedImageAccessStream::kSkia));
        compound_backing->NotifyEndAccess(gpu_backing,
                                          RepresentationAccessMode::kRead);
      }),
      run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_TRUE(gpu_backing->GetUploadFromMemoryCalledAndReset());
  EXPECT_TRUE(GetGpuHasLatestContent(compound_backing));
}

TEST_F(CompoundImageBackingSharedBetweenThreadsTest,
       ConcurrentSharedMemoryUpdateAndGpuAccess) {
  auto backing = CreateSharedBetweenThreadsBacking(
      {SHARED_IMAGE_USAGE_RASTER_WRITE, SHARED_IMAGE_USAGE_DISPLAY_READ});
  ASSERT_TRUE(backing);
  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());
  ASSERT_TRUE(compound_backing->is_thread_safe());
  auto* gpu_backing = static_cast<TestImageBackingWithUnsupportedStream*>(
      GetGpuBacking(compound_backing));
  ASSERT_TRUE(gpu_backing);
  gpu_backing->SetVerifyMemoryTransfers(true);

  constexpr int kIterations = 100;
  base::WaitableEvent worker_ready;
  base::WaitableEvent start;
  base::WaitableEvent worker_done;

  base::ThreadPool::PostTask(
      FROM_HERE, {base::WithBaseSyncPrimitives()},
      base::BindLambdaForTesting([&] {
        worker_ready.Signal();
        start.Wait();
        for (int i = 0; i < kIterations; ++i) {
          ASSERT_TRUE(compound_backing->NotifyBeginAccess(
              gpu_backing, RepresentationAccessMode::kRead,
              SharedImageAccessStream::kSkia));
          compound_backing->NotifyEndAccess(gpu_backing,
                                            RepresentationAccessMode::kRead);
          ASSERT_TRUE(compound_backing->NotifyBeginAccess(
              gpu_backing, RepresentationAccessMode::kWrite,
              SharedImageAccessStream::kSkia));
          compound_backing->NotifyEndAccess(gpu_backing,
                                            RepresentationAccessMode::kWrite);
        }
        worker_done.Signal();
      }));

  worker_ready.Wait();
  start.Signal();
  for (int i = 0; i < kIterations; ++i) {
    compound_backing->Update(gfx::GpuFenceHandle());
    if (i % 2 == 0) {
      EXPECT_TRUE(compound_backing->CopyToGpuMemoryBuffer());
    } else {
      bool callback_ran = false;
      compound_backing->CopyToGpuMemoryBufferAsync(
          base::BindLambdaForTesting([&](bool success) {
            callback_ran = true;
            EXPECT_TRUE(success);
          }));
      EXPECT_TRUE(callback_ran);
    }
  }
  worker_done.Wait();
}

TEST_F(CompoundImageBackingCopyToGpuMemoryBufferTest,
       SharedMemoryTracksClearedRectAndUpdateRestoresIt) {
  std::unique_ptr<SharedImageBacking> backing = CreateCompoundBacking(
      {SHARED_IMAGE_USAGE_GLES2_READ, SHARED_IMAGE_USAGE_GLES2_WRITE,
       SHARED_IMAGE_USAGE_RASTER_READ, SHARED_IMAGE_USAGE_RASTER_WRITE});
  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());
  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_rep =
      manager_.Register(std::move(backing), &memory_type_tracker_);

  SharedMemoryImageBacking* shm_backing = GetShmImageBacking(compound_backing);
  ASSERT_TRUE(shm_backing);
  EXPECT_TRUE(shm_backing->IsCleared());
  EXPECT_TRUE(compound_backing->IsCleared());

  std::unique_ptr<SkiaImageRepresentation> skia_rep =
      manager_.ProduceSkia(compound_backing->mailbox(), &memory_type_tracker_,
                           /*context_state=*/nullptr, /*required_usages=*/{});
  ASSERT_TRUE(skia_rep);
  TestImageBacking* gpu_backing = GetGpuBacking(compound_backing);
  ASSERT_TRUE(gpu_backing);

  // Discarding cleared state resets both the container and the shared memory
  // backing, so a subsequent uncleared GPU write skips uploading discarded
  // shared memory pixels.
  compound_backing->SetClearedRect(gfx::Rect());
  EXPECT_FALSE(shm_backing->IsCleared());
  EXPECT_FALSE(compound_backing->IsCleared());

  std::vector<GrBackendSemaphore> begin_semaphores;
  std::vector<GrBackendSemaphore> end_semaphores;
  {
    std::unique_ptr<SkiaImageRepresentation::ScopedWriteAccess> skia_write =
        skia_rep->BeginScopedWriteAccess(
            &begin_semaphores, &end_semaphores,
            SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(skia_write);
    EXPECT_FALSE(gpu_backing->GetUploadFromMemoryCalledAndReset());
    EXPECT_FALSE(gpu_backing->IsCleared());
  }
  EXPECT_FALSE(compound_backing->IsCleared());

  // Updating shared memory externally restores cleared state on both the
  // shared memory backing and container, and uploads on the next GPU read.
  compound_backing->Update(gfx::GpuFenceHandle());
  EXPECT_TRUE(shm_backing->IsCleared());
  EXPECT_TRUE(compound_backing->IsCleared());
  EXPECT_TRUE(GetShmHasLatestContent(compound_backing));

  {
    std::unique_ptr<SkiaImageRepresentation::ScopedReadAccess> skia_read =
        skia_rep->BeginScopedReadAccess(&begin_semaphores, &end_semaphores);
    ASSERT_TRUE(skia_read);
  }
  EXPECT_TRUE(gpu_backing->GetUploadFromMemoryCalledAndReset());
  EXPECT_TRUE(gpu_backing->IsCleared());
}

TEST_F(CompoundImageBackingCopyToGpuMemoryBufferTest,
       MemoryReadRejectsUnclearedAndPartiallyClearedGpuBacking) {
  std::unique_ptr<SharedImageBacking> backing = CreateCompoundBacking(
      {SHARED_IMAGE_USAGE_GLES2_READ, SHARED_IMAGE_USAGE_GLES2_WRITE,
       SHARED_IMAGE_USAGE_RASTER_READ, SHARED_IMAGE_USAGE_RASTER_WRITE});
  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());
  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_rep =
      manager_.Register(std::move(backing), &memory_type_tracker_);

  std::unique_ptr<MemoryImageRepresentation> mem_rep = manager_.ProduceMemory(
      compound_backing->mailbox(), &memory_type_tracker_);
  ASSERT_TRUE(mem_rep);

  // Discarding cleared state while shared memory holds the latest content ID
  // must reject memory reads.
  compound_backing->SetClearedRect(gfx::Rect());
  EXPECT_FALSE(compound_backing->IsCleared());
  EXPECT_FALSE(mem_rep->BeginScopedReadAccess());

  std::unique_ptr<SkiaImageRepresentation> skia_rep =
      manager_.ProduceSkia(compound_backing->mailbox(), &memory_type_tracker_,
                           /*context_state=*/nullptr, /*required_usages=*/{});
  ASSERT_TRUE(skia_rep);
  TestImageBacking* gpu_backing = GetGpuBacking(compound_backing);
  ASSERT_TRUE(gpu_backing);

  // An uncleared GPU write after discard must not upload discarded shared
  // memory or re-mark the backing fully cleared; setting a 1x1 partial clear
  // must keep memory reads blocked without reading back uninitialized GPU
  // pixels into shared memory.
  std::vector<GrBackendSemaphore> begin_semaphores;
  std::vector<GrBackendSemaphore> end_semaphores;
  {
    std::unique_ptr<SkiaImageRepresentation::ScopedWriteAccess> skia_write =
        skia_rep->BeginScopedWriteAccess(
            &begin_semaphores, &end_semaphores,
            SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(skia_write);
    EXPECT_FALSE(gpu_backing->GetUploadFromMemoryCalledAndReset());
    EXPECT_FALSE(gpu_backing->IsCleared());
    skia_rep->SetClearedRect(gfx::Rect(0, 0, 1, 1));
  }
  EXPECT_EQ(compound_backing->ClearedRect(), gfx::Rect(0, 0, 1, 1));
  EXPECT_FALSE(compound_backing->IsCleared());
  EXPECT_TRUE(GetGpuHasLatestContent(compound_backing));
  EXPECT_FALSE(GetShmHasLatestContent(compound_backing));

  EXPECT_FALSE(mem_rep->BeginScopedReadAccess());
  EXPECT_FALSE(gpu_backing->GetReadbackToMemoryCalledAndReset());
  EXPECT_FALSE(GetShmHasLatestContent(compound_backing));
  EXPECT_EQ(compound_backing->ClearedRect(), gfx::Rect(0, 0, 1, 1));

  // Directly invoking CompoundImageBacking::NotifyBeginAccess on the shared
  // memory element must also fail without reading back.
  EXPECT_FALSE(compound_backing->NotifyBeginAccess(
      GetShmImageBacking(compound_backing), RepresentationAccessMode::kRead,
      SharedImageAccessStream::kMemory));
  EXPECT_FALSE(gpu_backing->GetReadbackToMemoryCalledAndReset());

  // Once the GPU backing is fully cleared, reading via ProduceMemory syncs to
  // shared memory and succeeds.
  {
    std::unique_ptr<SkiaImageRepresentation::ScopedWriteAccess> skia_write =
        skia_rep->BeginScopedWriteAccess(
            &begin_semaphores, &end_semaphores,
            SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(skia_write);
    skia_rep->SetCleared();
  }
  EXPECT_TRUE(compound_backing->IsCleared());

  std::unique_ptr<MemoryImageRepresentation::ScopedReadAccess> mem_read =
      mem_rep->BeginScopedReadAccess();
  ASSERT_TRUE(mem_read);
  EXPECT_TRUE(gpu_backing->GetReadbackToMemoryCalledAndReset());
  EXPECT_TRUE(GetShmHasLatestContent(compound_backing));
}

TEST_F(CompoundImageBackingCopyToGpuMemoryBufferTest,
       CopyToGpuMemoryBufferRejectsUnclearedAndPartiallyClearedGpuBacking) {
  std::unique_ptr<SharedImageBacking> backing = CreateCompoundBacking(
      {SHARED_IMAGE_USAGE_GLES2_READ, SHARED_IMAGE_USAGE_GLES2_WRITE,
       SHARED_IMAGE_USAGE_RASTER_READ, SHARED_IMAGE_USAGE_RASTER_WRITE});
  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());
  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_rep =
      manager_.Register(std::move(backing), &memory_type_tracker_);

  auto run_async_copy = [&]() {
    bool called = false;
    bool result = true;
    compound_backing->CopyToGpuMemoryBufferAsync(base::BindOnce(
        [](bool* called_out, bool* result_out, bool success) {
          *called_out = true;
          *result_out = success;
        },
        &called, &result));
    EXPECT_TRUE(called);
    return result;
  };

  // Discarded while shared memory still has latest_content_id_.
  compound_backing->SetClearedRect(gfx::Rect());
  EXPECT_FALSE(compound_backing->CopyToGpuMemoryBuffer());
  EXPECT_FALSE(run_async_copy());

  std::unique_ptr<SkiaImageRepresentation> skia_rep =
      manager_.ProduceSkia(compound_backing->mailbox(), &memory_type_tracker_,
                           /*context_state=*/nullptr, /*required_usages=*/{});
  ASSERT_TRUE(skia_rep);
  TestImageBacking* gpu_backing = GetGpuBacking(compound_backing);
  ASSERT_TRUE(gpu_backing);

  // Uncleared (0x0) GPU write.
  std::vector<GrBackendSemaphore> begin_semaphores;
  std::vector<GrBackendSemaphore> end_semaphores;
  {
    std::unique_ptr<SkiaImageRepresentation::ScopedWriteAccess> skia_write =
        skia_rep->BeginScopedWriteAccess(
            &begin_semaphores, &end_semaphores,
            SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(skia_write);
  }
  EXPECT_FALSE(compound_backing->CopyToGpuMemoryBuffer());
  EXPECT_FALSE(run_async_copy());
  EXPECT_FALSE(gpu_backing->GetReadbackToMemoryCalledAndReset());
  EXPECT_FALSE(GetShmHasLatestContent(compound_backing));

  // Partially cleared (1x1) GPU write.
  {
    std::unique_ptr<SkiaImageRepresentation::ScopedWriteAccess> skia_write =
        skia_rep->BeginScopedWriteAccess(
            &begin_semaphores, &end_semaphores,
            SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(skia_write);
    skia_rep->SetClearedRect(gfx::Rect(0, 0, 1, 1));
  }
  EXPECT_FALSE(compound_backing->CopyToGpuMemoryBuffer());
  EXPECT_FALSE(run_async_copy());
  EXPECT_FALSE(gpu_backing->GetReadbackToMemoryCalledAndReset());
  EXPECT_FALSE(GetShmHasLatestContent(compound_backing));

  // Fully cleared GPU write allows CopyToGpuMemoryBuffer[Async] to succeed.
  {
    std::unique_ptr<SkiaImageRepresentation::ScopedWriteAccess> skia_write =
        skia_rep->BeginScopedWriteAccess(
            &begin_semaphores, &end_semaphores,
            SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(skia_write);
    skia_rep->SetCleared();
  }
  EXPECT_TRUE(compound_backing->CopyToGpuMemoryBuffer());
  EXPECT_TRUE(gpu_backing->GetReadbackToMemoryCalledAndReset());
  EXPECT_TRUE(GetShmHasLatestContent(compound_backing));
  EXPECT_TRUE(run_async_copy());
}

TEST_F(CompoundImageBackingCopyToGpuMemoryBufferTest,
       TransientPartialWriteDoesNotSyncToSharedMemory) {
  SharedImageManager thread_safe_manager(
      /*thread_safe=*/true, /*display_context_on_another_thread=*/true);
  SharedImageFactory factory(
      GpuPreferences(), GpuDriverBugWorkarounds(), GpuFeatureInfo(),
      /*context_state=*/nullptr, &thread_safe_manager, memory_tracker_,
      /*is_for_display_compositor=*/false);
  factory.RegisterSharedImageBackingFactoryForTesting(&test_factory_);

  SharedImageUsageSet usage = {SHARED_IMAGE_USAGE_GLES2_READ,
                               SHARED_IMAGE_USAGE_GLES2_WRITE};
  std::unique_ptr<SharedImageBacking> backing =
      CreateCompoundBackingWithFactory(usage, factory.GetFactoryRef());
  ASSERT_TRUE(backing);
  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());
  ASSERT_TRUE(compound_backing->is_thread_safe());
  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_rep =
      thread_safe_manager.Register(std::move(backing), &memory_type_tracker_);

  compound_backing->SetClearedRect(gfx::Rect());

  SharedImageInfo transient_info(viz::SinglePlaneFormat::kRGBA_8888,
                                 compound_backing->size(), gfx::ColorSpace(),
                                 kTopLeft_GrSurfaceOrigin, kOpaque_SkAlphaType,
                                 usage, "TransientTest");
  auto transient = std::make_unique<TestImageBacking>(
      compound_backing->mailbox(), transient_info, kTestBackingSize);

  // A transient write that leaves ClearedRect empty must not read back or leave
  // the compound without a latest-content element.
  ASSERT_TRUE(compound_backing->NotifyBeginAccess(
      transient.get(), RepresentationAccessMode::kWrite,
      SharedImageAccessStream::kDawn));
  compound_backing->NotifyEndAccess(transient.get(),
                                    RepresentationAccessMode::kWrite);
  EXPECT_FALSE(transient->GetReadbackToMemoryCalledAndReset());

  // A subsequent transient write with a 1x1 partial clear syncs to the
  // permanent GPU backing, but NOT to shared memory.
  ASSERT_TRUE(compound_backing->NotifyBeginAccess(
      transient.get(), RepresentationAccessMode::kWrite,
      SharedImageAccessStream::kDawn));
  transient->SetClearedRect(gfx::Rect(0, 0, 1, 1));
  compound_backing->NotifyEndAccess(transient.get(),
                                    RepresentationAccessMode::kWrite);
  EXPECT_TRUE(transient->GetReadbackToMemoryCalledAndReset());
  EXPECT_FALSE(GetShmHasLatestContent(compound_backing));
  TestImageBacking* gpu_backing = GetGpuBacking(compound_backing);
  ASSERT_TRUE(gpu_backing);
  EXPECT_EQ(gpu_backing->ClearedRect(), gfx::Rect(0, 0, 1, 1));
  EXPECT_EQ(compound_backing->ClearedRect(), gfx::Rect(0, 0, 1, 1));

  // Once the transient write clears the full image, shared memory is synced.
  ASSERT_TRUE(compound_backing->NotifyBeginAccess(
      transient.get(), RepresentationAccessMode::kWrite,
      SharedImageAccessStream::kDawn));
  transient->SetClearedRect(gfx::Rect(compound_backing->size()));
  compound_backing->NotifyEndAccess(transient.get(),
                                    RepresentationAccessMode::kWrite);
  EXPECT_TRUE(GetShmHasLatestContent(compound_backing));
  EXPECT_TRUE(compound_backing->IsCleared());
}

TEST_F(CompoundImageBackingCopyToGpuMemoryBufferTest,
       SharedMemoryUpdateRestoresClearedStateAfterDiscard) {
  std::unique_ptr<SharedImageBacking> backing = CreateCompoundBacking(
      {SHARED_IMAGE_USAGE_GLES2_READ, SHARED_IMAGE_USAGE_GLES2_WRITE,
       SHARED_IMAGE_USAGE_RASTER_READ, SHARED_IMAGE_USAGE_RASTER_WRITE});
  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());
  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_rep =
      manager_.Register(std::move(backing), &memory_type_tracker_);

  std::unique_ptr<MemoryImageRepresentation> mem_rep = manager_.ProduceMemory(
      compound_backing->mailbox(), &memory_type_tracker_);
  ASSERT_TRUE(mem_rep);
  std::unique_ptr<SkiaImageRepresentation> skia_rep =
      manager_.ProduceSkia(compound_backing->mailbox(), &memory_type_tracker_,
                           /*context_state=*/nullptr, /*required_usages=*/{});
  ASSERT_TRUE(skia_rep);
  TestImageBacking* gpu_backing = GetGpuBacking(compound_backing);
  ASSERT_TRUE(gpu_backing);

  // Discard cleared state and write a 1x1 partial clear on GPU.
  compound_backing->SetClearedRect(gfx::Rect());
  std::vector<GrBackendSemaphore> begin_semaphores;
  std::vector<GrBackendSemaphore> end_semaphores;
  {
    std::unique_ptr<SkiaImageRepresentation::ScopedWriteAccess> skia_write =
        skia_rep->BeginScopedWriteAccess(
            &begin_semaphores, &end_semaphores,
            SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(skia_write);
    skia_rep->SetClearedRect(gfx::Rect(0, 0, 1, 1));
  }
  EXPECT_FALSE(compound_backing->IsCleared());
  EXPECT_FALSE(mem_rep->BeginScopedReadAccess());

  // An external CPU shared-memory Update() supersedes the partial GPU write
  // without reading back from GPU, restores cleared state, and uploads the new
  // CPU pixels on the next GPU access.
  compound_backing->Update(gfx::GpuFenceHandle());
  EXPECT_TRUE(compound_backing->IsCleared());
  EXPECT_TRUE(GetShmHasLatestContent(compound_backing));
  EXPECT_FALSE(GetGpuHasLatestContent(compound_backing));
  EXPECT_FALSE(gpu_backing->GetReadbackToMemoryCalledAndReset());

  EXPECT_TRUE(mem_rep->BeginScopedReadAccess());
  EXPECT_FALSE(gpu_backing->GetReadbackToMemoryCalledAndReset());

  {
    std::unique_ptr<SkiaImageRepresentation::ScopedReadAccess> skia_read =
        skia_rep->BeginScopedReadAccess(&begin_semaphores, &end_semaphores);
    ASSERT_TRUE(skia_read);
  }
  EXPECT_TRUE(gpu_backing->GetUploadFromMemoryCalledAndReset());
  EXPECT_TRUE(gpu_backing->IsCleared());
}

TEST_F(CompoundImageBackingCopyToGpuMemoryBufferTest,
       AsyncCopyCompletingAfterDiscardKeepsSharedImageUncleared) {
  copy_manager_ = base::MakeRefCounted<SharedImageCopyManager>();
  auto owned_strategy = std::make_unique<DeferredReadbackCopyStrategy>();
  DeferredReadbackCopyStrategy* strategy = owned_strategy.get();
  copy_manager_->AddStrategy(std::move(owned_strategy));

  std::unique_ptr<SharedImageBacking> backing = CreateCompoundBacking(
      {SHARED_IMAGE_USAGE_GLES2_READ, SHARED_IMAGE_USAGE_GLES2_WRITE});
  ASSERT_TRUE(backing);
  auto* compound_backing = static_cast<CompoundImageBacking*>(backing.get());
  ASSERT_FALSE(compound_backing->is_thread_safe());
  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_rep =
      manager_.Register(std::move(backing), &memory_type_tracker_);
  std::unique_ptr<MemoryImageRepresentation> mem_rep = manager_.ProduceMemory(
      compound_backing->mailbox(), &memory_type_tracker_);
  ASSERT_TRUE(mem_rep);
  std::unique_ptr<GLTexturePassthroughImageRepresentation> gl_rep =
      manager_.ProduceGLTexturePassthrough(compound_backing->mailbox(),
                                           &memory_type_tracker_);
  ASSERT_TRUE(gl_rep);
  {
    std::unique_ptr<GLTexturePassthroughImageRepresentation::ScopedAccess>
        gl_access = gl_rep->BeginScopedAccess(
            GL_SHARED_IMAGE_ACCESS_MODE_READWRITE_CHROMIUM,
            SharedImageRepresentation::AllowUnclearedAccess::kNo);
    ASSERT_TRUE(gl_access);
  }
  ASSERT_FALSE(GetShmHasLatestContent(compound_backing));

  TestImageBacking* gpu_backing = GetGpuBacking(compound_backing);
  ASSERT_TRUE(gpu_backing);

  bool callback_ran = false;
  compound_backing->CopyToGpuMemoryBufferAsync(
      base::BindLambdaForTesting([&](bool success) {
        callback_ran = true;
        EXPECT_FALSE(success);
      }));
  ASSERT_TRUE(strategy->HasPendingCopy());

  // Discarding cleared state while the async copy is pending causes
  // CPUReadbackUploadCopyStrategy to reject reading back the discarded GPU
  // backing and keeps the compound uncleared.
  compound_backing->SetClearedRect(gfx::Rect());
  strategy->RunPendingCopy();
  EXPECT_TRUE(callback_ran);
  EXPECT_FALSE(gpu_backing->GetReadbackToMemoryCalledAndReset());
  EXPECT_FALSE(compound_backing->IsCleared());
  EXPECT_FALSE(mem_rep->BeginScopedReadAccess());
  EXPECT_FALSE(compound_backing->CopyToGpuMemoryBuffer());

  // Updating shared memory externally restores cleared state.
  compound_backing->Update(gfx::GpuFenceHandle());
  EXPECT_TRUE(compound_backing->IsCleared());
  EXPECT_TRUE(mem_rep->BeginScopedReadAccess());
}

TEST_F(CompoundImageBackingCopyToGpuMemoryBufferTest,
       ExternalBackingRejectsPartiallyClearedSiblingSync) {
  copy_manager_ = base::MakeRefCounted<SharedImageCopyManager>();
  auto owned_copy_strategy = std::make_unique<TestBackingCopyStrategy>();
  TestBackingCopyStrategy* copy_strategy = owned_copy_strategy.get();
  copy_manager_->AddStrategy(std::move(owned_copy_strategy));

  constexpr SharedImageUsageSet usage = {
      SHARED_IMAGE_USAGE_GLES2_READ, SHARED_IMAGE_USAGE_GLES2_WRITE,
      SHARED_IMAGE_USAGE_RASTER_READ, SHARED_IMAGE_USAGE_RASTER_WRITE,
      SHARED_IMAGE_USAGE_CPU_WRITE_ONLY};
  auto owned_mappable_backing =
      std::make_unique<TestImageBackingWithUnsupportedStream>(
          Mailbox::Generate(),
          SharedImageInfo(viz::SinglePlaneFormat::kRGBA_8888, gfx::Size(16, 16),
                          gfx::ColorSpace(), kTopLeft_GrSurfaceOrigin,
                          kPremul_SkAlphaType, usage, "MappableExternal"),
          kTestBackingSize, SharedImageAccessStream::kGL);
  owned_mappable_backing->SetCleared();
  SharedImageBacking* mappable_backing = owned_mappable_backing.get();

  std::unique_ptr<CompoundImageBacking> compound = WrapExternal(
      std::move(owned_mappable_backing), GetDynamicAllocationFactoryRef(),
      /*has_external_access=*/true);
  ASSERT_TRUE(compound);
  CompoundImageBacking* compound_backing = compound.get();
  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_rep =
      manager_.Register(std::move(compound), &memory_type_tracker_);

  // Accessing kGL dynamically allocates a non-kExternal sibling backing.
  std::unique_ptr<GLTexturePassthroughImageRepresentation> gl_rep =
      manager_.ProduceGLTexturePassthrough(compound_backing->mailbox(),
                                           &memory_type_tracker_);
  ASSERT_TRUE(gl_rep);
  {
    std::unique_ptr<GLTexturePassthroughImageRepresentation::ScopedAccess>
        gl_write = gl_rep->BeginScopedAccess(
            GL_SHARED_IMAGE_ACCESS_MODE_READWRITE_CHROMIUM,
            SharedImageRepresentation::AllowUnclearedAccess::kNo);
    ASSERT_TRUE(gl_write);
  }
  std::vector<SharedImageBacking*> element_backings =
      GetAllElementBackings(compound_backing);
  ASSERT_EQ(element_backings.size(), 2u);
  SharedImageBacking* gl_backing = element_backings[1];
  ASSERT_TRUE(ElementHasLatestContent(compound_backing, gl_backing));
  ASSERT_FALSE(ElementHasAccessStream(compound_backing, gl_backing,
                                      SharedImageAccessStream::kExternal));

  // Discard and partially clear the sibling GPU backing (1x1).
  compound_backing->SetClearedRect(gfx::Rect());
  {
    std::unique_ptr<GLTexturePassthroughImageRepresentation::ScopedAccess>
        gl_write = gl_rep->BeginScopedAccess(
            GL_SHARED_IMAGE_ACCESS_MODE_READWRITE_CHROMIUM,
            SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(gl_write);
    gl_rep->SetClearedRect(gfx::Rect(0, 0, 1, 1));
  }
  EXPECT_EQ(compound_backing->ClearedRect(), gfx::Rect(0, 0, 1, 1));
  const int copies_before = copy_strategy->copy_count();

  // Syncing back into the kExternal native backing must be rejected while the
  // sibling is only partially cleared, even for an uncleared write.
  std::unique_ptr<SkiaImageRepresentation> skia_rep =
      manager_.ProduceSkia(compound_backing->mailbox(), &memory_type_tracker_,
                           /*context_state=*/nullptr, /*required_usages=*/{});
  ASSERT_TRUE(skia_rep);
  std::vector<GrBackendSemaphore> begin_semaphores;
  std::vector<GrBackendSemaphore> end_semaphores;
  EXPECT_FALSE(skia_rep->BeginScopedWriteAccess(
      &begin_semaphores, &end_semaphores,
      SharedImageRepresentation::AllowUnclearedAccess::kYes));
  EXPECT_EQ(copy_strategy->copy_count(), copies_before);
  EXPECT_FALSE(ElementHasLatestContent(compound_backing, mappable_backing));
  EXPECT_TRUE(ElementHasLatestContent(compound_backing, gl_backing));
  EXPECT_TRUE(mappable_backing->ClearedRect().IsEmpty());

  // Once the sibling is fully cleared, syncing back to kExternal succeeds.
  {
    std::unique_ptr<GLTexturePassthroughImageRepresentation::ScopedAccess>
        gl_write = gl_rep->BeginScopedAccess(
            GL_SHARED_IMAGE_ACCESS_MODE_READWRITE_CHROMIUM,
            SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(gl_write);
    gl_rep->SetCleared();
  }
  {
    std::unique_ptr<SkiaImageRepresentation::ScopedReadAccess> skia_read =
        skia_rep->BeginScopedReadAccess(&begin_semaphores, &end_semaphores);
    ASSERT_TRUE(skia_read);
  }
  EXPECT_EQ(copy_strategy->copy_count(), copies_before + 1);
  EXPECT_TRUE(ElementHasLatestContent(compound_backing, mappable_backing));
  EXPECT_TRUE(mappable_backing->IsCleared());
}

TEST_F(CompoundImageBackingCopyToGpuMemoryBufferTest,
       TransientPartialWriteSkipsExternalNonSharedMemoryBacking) {
  copy_manager_ = base::MakeRefCounted<SharedImageCopyManager>();
  auto owned_copy_strategy = std::make_unique<TestBackingCopyStrategy>();
  TestBackingCopyStrategy* copy_strategy = owned_copy_strategy.get();
  copy_manager_->AddStrategy(std::move(owned_copy_strategy));

  SharedImageManager thread_safe_manager(
      /*thread_safe=*/true, /*display_context_on_another_thread=*/true);
  SharedImageFactory factory(
      GpuPreferences(), GpuDriverBugWorkarounds(), GpuFeatureInfo(),
      /*context_state=*/nullptr, &thread_safe_manager, memory_tracker_,
      /*is_for_display_compositor=*/false);

  constexpr SharedImageUsageSet usage = {SHARED_IMAGE_USAGE_GLES2_READ,
                                         SHARED_IMAGE_USAGE_GLES2_WRITE,
                                         SHARED_IMAGE_USAGE_CPU_WRITE_ONLY};
  const SharedImageInfo info(viz::SinglePlaneFormat::kRGBA_8888,
                             gfx::Size(16, 16), gfx::ColorSpace(),
                             kTopLeft_GrSurfaceOrigin, kOpaque_SkAlphaType,
                             usage, "ExternalTransientTest");

  // 1. A partially cleared (1x1) transient write must not proactively copy into
  // a kExternal non-shared-memory backing.
  {
    auto owned_mappable = std::make_unique<TestImageBacking>(
        Mailbox::Generate(), info, kTestBackingSize);
    SharedImageBacking* mappable_backing = owned_mappable.get();
    std::unique_ptr<CompoundImageBacking> compound =
        WrapExternal(std::move(owned_mappable), factory.GetFactoryRef(),
                     /*has_external_access=*/true);
    ASSERT_TRUE(compound);
    ASSERT_TRUE(compound->is_thread_safe());
    CompoundImageBacking* compound_backing = compound.get();
    std::unique_ptr<SharedImageRepresentationFactoryRef> factory_rep =
        thread_safe_manager.Register(std::move(compound),
                                     &memory_type_tracker_);

    auto transient = std::make_unique<TestImageBacking>(
        compound_backing->mailbox(), info, kTestBackingSize);
    ASSERT_TRUE(compound_backing->NotifyBeginAccess(
        transient.get(), RepresentationAccessMode::kWrite,
        SharedImageAccessStream::kDawn));
    transient->SetClearedRect(gfx::Rect(0, 0, 1, 1));
    compound_backing->NotifyEndAccess(transient.get(),
                                      RepresentationAccessMode::kWrite);

    EXPECT_EQ(copy_strategy->copy_count(), 0);
    EXPECT_FALSE(ElementHasLatestContent(compound_backing, mappable_backing));
    EXPECT_TRUE(mappable_backing->ClearedRect().IsEmpty());
  }

  // 2. A fully cleared transient write proactively syncs into the kExternal
  // backing.
  {
    auto owned_mappable = std::make_unique<TestImageBacking>(
        Mailbox::Generate(), info, kTestBackingSize);
    SharedImageBacking* mappable_backing = owned_mappable.get();
    std::unique_ptr<CompoundImageBacking> compound =
        WrapExternal(std::move(owned_mappable), factory.GetFactoryRef(),
                     /*has_external_access=*/true);
    ASSERT_TRUE(compound);
    ASSERT_TRUE(compound->is_thread_safe());
    CompoundImageBacking* compound_backing = compound.get();
    std::unique_ptr<SharedImageRepresentationFactoryRef> factory_rep =
        thread_safe_manager.Register(std::move(compound),
                                     &memory_type_tracker_);

    auto transient = std::make_unique<TestImageBacking>(
        compound_backing->mailbox(), info, kTestBackingSize);
    ASSERT_TRUE(compound_backing->NotifyBeginAccess(
        transient.get(), RepresentationAccessMode::kWrite,
        SharedImageAccessStream::kDawn));
    transient->SetCleared();
    compound_backing->NotifyEndAccess(transient.get(),
                                      RepresentationAccessMode::kWrite);

    EXPECT_EQ(copy_strategy->copy_count(), 1);
    EXPECT_TRUE(ElementHasLatestContent(compound_backing, mappable_backing));
    EXPECT_TRUE(mappable_backing->IsCleared());
  }
}

}  // namespace gpu
