// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/command_buffer/service/shared_image/shared_image_manager.h"

#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/trace_event/memory_allocator_dump.h"
#include "base/trace_event/process_memory_dump.h"
#include "gpu/command_buffer/common/mailbox.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/command_buffer/service/shared_image/shared_image_backing.h"
#include "gpu/command_buffer/service/shared_image/shared_image_representation.h"
#include "gpu/command_buffer/service/shared_image/test_image_backing.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/color_space.h"

namespace gpu {
namespace {

std::unique_ptr<TestImageBacking> CreateImageBacking(size_t size_in_bytes) {
  auto mailbox = Mailbox::Generate();
  SharedImageInfo si_info(viz::SinglePlaneFormat::kRGBA_8888,
                          gfx::Size(256, 256), gfx::ColorSpace::CreateSRGB(),
                          kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
                          SHARED_IMAGE_USAGE_GLES2_READ, "TestLabel");

  return std::make_unique<TestImageBacking>(mailbox, si_info, size_in_bytes);
}

TEST(SharedImageManagerTest, BasicRefCounting) {
  const size_t kSizeBytes = 1024;
  SharedImageManager manager;
  auto tracker = std::make_unique<MemoryTypeTracker>(nullptr);

  auto mailbox = Mailbox::Generate();
  SharedImageInfo si_info(viz::SinglePlaneFormat::kRGBA_8888,
                          gfx::Size(256, 256), gfx::ColorSpace::CreateSRGB(),
                          kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
                          SHARED_IMAGE_USAGE_GLES2_READ, "TestLabel");

  auto backing =
      std::make_unique<TestImageBacking>(mailbox, si_info, kSizeBytes);

  auto factory_ref = manager.Register(std::move(backing), tracker.get());
  EXPECT_EQ(kSizeBytes, tracker->GetMemRepresented());

  // Taking/releasing an additional ref/representation with the same tracker
  // should have no impact.
  {
    auto gl_representation = manager.ProduceGLTexture(mailbox, tracker.get());
    EXPECT_EQ(kSizeBytes, tracker->GetMemRepresented());
  }

  // Taking/releasing an additional ref/representation with a new tracker should
  // also have no impact.
  {
    auto tracker2 = std::make_unique<MemoryTypeTracker>(nullptr);
    auto gl_representation = manager.ProduceGLTexture(mailbox, tracker2.get());
    EXPECT_EQ(kSizeBytes, tracker->GetMemRepresented());
    EXPECT_EQ(0u, tracker2->GetMemRepresented());
  }

  factory_ref.reset();
  EXPECT_EQ(0u, tracker->GetMemRepresented());
}

TEST(SharedImageManagerTest, MemoryDumps) {
  constexpr size_t kSizeBytes1 = 1000;
  constexpr size_t kSizeBytes2 = 2000;

  SharedImageManager manager;
  auto tracker = std::make_unique<MemoryTypeTracker>(nullptr);

  auto factory_ref1 =
      manager.Register(CreateImageBacking(kSizeBytes1), tracker.get());
  auto factory_ref2 =
      manager.Register(CreateImageBacking(kSizeBytes2), tracker.get());

  base::trace_event::MemoryDumpArgs args = {
      base::trace_event::MemoryDumpLevelOfDetail::kBackground};
  base::trace_event::ProcessMemoryDump pmd(args);

  manager.OnMemoryDump(args, &pmd);

  auto* dump = pmd.GetAllocatorDump("gpu/shared_images");
  ASSERT_NE(nullptr, dump);
  ASSERT_EQ(dump->entries().size(), 3u);

  for (const auto& entry : dump->entries()) {
    if (entry.name == "size") {
      EXPECT_EQ(entry.name, base::trace_event::MemoryAllocatorDump::kNameSize);
      EXPECT_EQ(entry.units,
                base::trace_event::MemoryAllocatorDump::kUnitsBytes);
      EXPECT_EQ(entry.entry_type,
                base::trace_event::MemoryAllocatorDump::Entry::kUint64);
      EXPECT_EQ(entry.value_uint64, kSizeBytes1 + kSizeBytes2);
    } else if (entry.name == "purgeable_size") {
      EXPECT_EQ(entry.units,
                base::trace_event::MemoryAllocatorDump::kUnitsBytes);
      EXPECT_EQ(entry.entry_type,
                base::trace_event::MemoryAllocatorDump::Entry::kUint64);
      // Nothing is purgeable.
      EXPECT_EQ(entry.value_uint64, 0u);
    } else if (entry.name == "non_exo_size") {
      EXPECT_EQ(entry.units,
                base::trace_event::MemoryAllocatorDump::kUnitsBytes);
      EXPECT_EQ(entry.entry_type,
                base::trace_event::MemoryAllocatorDump::Entry::kUint64);
      // Nothing is purgeable.
      EXPECT_EQ(entry.value_uint64, kSizeBytes1 + kSizeBytes2);
    } else {
      FAIL() << "Unexpected memory dump entry name: " << entry.name;
    }
  }
}

TEST(SharedImageManagerTest, TransferRefSameTracker) {
  const size_t kSizeBytes = 1024;
  SharedImageManager manager;
  auto tracker = std::make_unique<MemoryTypeTracker>(nullptr);

  auto mailbox = Mailbox::Generate();
  SharedImageInfo si_info(viz::SinglePlaneFormat::kRGBA_8888,
                          gfx::Size(256, 256), gfx::ColorSpace::CreateSRGB(),
                          kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
                          SHARED_IMAGE_USAGE_GLES2_READ, "TestLabel");

  auto backing =
      std::make_unique<TestImageBacking>(mailbox, si_info, kSizeBytes);

  auto factory_ref = manager.Register(std::move(backing), tracker.get());
  EXPECT_EQ(kSizeBytes, tracker->GetMemRepresented());

  // Take an additional ref/representation.
  auto gl_representation = manager.ProduceGLTexture(mailbox, tracker.get());

  // Releasing the original ref should have no impact.
  factory_ref.reset();
  EXPECT_EQ(kSizeBytes, tracker->GetMemRepresented());

  gl_representation.reset();
  EXPECT_EQ(0u, tracker->GetMemRepresented());
}

TEST(SharedImageManagerTest, TransferRefNewTracker) {
  const size_t kSizeBytes = 1024;
  SharedImageManager manager;
  auto tracker = std::make_unique<MemoryTypeTracker>(nullptr);
  auto tracker2 = std::make_unique<MemoryTypeTracker>(nullptr);

  auto mailbox = Mailbox::Generate();
  SharedImageInfo si_info(viz::SinglePlaneFormat::kRGBA_8888,
                          gfx::Size(256, 256), gfx::ColorSpace::CreateSRGB(),
                          kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
                          SHARED_IMAGE_USAGE_GLES2_READ, "TestLabel");

  auto backing =
      std::make_unique<TestImageBacking>(mailbox, si_info, kSizeBytes);

  auto factory_ref = manager.Register(std::move(backing), tracker.get());
  EXPECT_EQ(kSizeBytes, tracker->GetMemRepresented());

  // Take an additional ref/representation with a new tracker. Memory should
  // stay accounted to the original tracker.
  auto gl_representation = manager.ProduceGLTexture(mailbox, tracker2.get());
  EXPECT_EQ(kSizeBytes, tracker->GetMemRepresented());
  EXPECT_EQ(0u, tracker2->GetMemRepresented());

  // Releasing the original should transfer memory to the new tracker.
  factory_ref.reset();
  EXPECT_EQ(0u, tracker->GetMemRepresented());
  EXPECT_EQ(kSizeBytes, tracker2->GetMemRepresented());

  // We can now safely destroy the original tracker.
  tracker.reset();

  gl_representation.reset();
  EXPECT_EQ(0u, tracker2->GetMemRepresented());
}

TEST(SharedImageManagerTest, TransferRefCrossThread) {
  const size_t kSizeBytes = 1024;
  SharedImageManager manager;

  scoped_refptr<MemoryTracker> memory_tracker1 =
      base::MakeRefCounted<MemoryTracker>();
  scoped_refptr<MemoryTracker> memory_tracker2 =
      base::MakeRefCounted<MemoryTracker>();

  std::unique_ptr<MemoryTypeTracker> memory_type_tracker1 =
      std::make_unique<MemoryTypeTracker>(memory_tracker1);
  std::unique_ptr<MemoryTypeTracker> memory_type_tracker2 =
      std::make_unique<MemoryTypeTracker>(memory_tracker2);

  auto mailbox = Mailbox::Generate();
  SharedImageInfo si_info(viz::SinglePlaneFormat::kRGBA_8888,
                          gfx::Size(256, 256), gfx::ColorSpace::CreateSRGB(),
                          kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
                          SHARED_IMAGE_USAGE_GLES2_READ, "TestLabel");

  auto backing =
      std::make_unique<TestImageBacking>(mailbox, si_info, kSizeBytes);

  auto factory_ref =
      manager.Register(std::move(backing), memory_type_tracker1.get());
  EXPECT_EQ(kSizeBytes, memory_type_tracker1->GetMemRepresented());
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_EQ(kSizeBytes, memory_tracker1->GetSize());

  // Take an additional ref/representation with a new tracker. Memory should
  // stay accounted to the original tracker.
  auto gl_representation =
      manager.ProduceGLTexture(mailbox, memory_type_tracker2.get());
  EXPECT_EQ(kSizeBytes, memory_type_tracker1->GetMemRepresented());
  EXPECT_EQ(0u, memory_type_tracker2->GetMemRepresented());
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_EQ(kSizeBytes, memory_tracker1->GetSize());
  EXPECT_EQ(0u, memory_tracker2->GetSize());

  // Releasing the original should transfer memory to the new tracker.
  factory_ref.reset();
  EXPECT_EQ(0u, memory_type_tracker1->GetMemRepresented());
  EXPECT_EQ(kSizeBytes, memory_type_tracker2->GetMemRepresented());
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_EQ(0u, memory_tracker1->GetSize());
  EXPECT_EQ(kSizeBytes, memory_tracker2->GetSize());

  // We can now safely destroy the original tracker.
  memory_type_tracker1.reset();

  gl_representation.reset();
  EXPECT_EQ(0u, memory_type_tracker2->GetMemRepresented());
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_EQ(0u, memory_tracker2->GetSize());
}

TEST(SharedImageManagerTest, GetUsageForMailbox) {
  const size_t kSizeBytes = 1024;

  auto backing = CreateImageBacking(kSizeBytes);
  const gpu::Mailbox mailbox = backing->mailbox();
  const gpu::SharedImageUsageSet usage = backing->usage();

  SharedImageManager manager;
  EXPECT_EQ(std::nullopt, manager.GetUsageForMailbox(mailbox));

  auto tracker = std::make_unique<MemoryTypeTracker>(nullptr);
  auto factory_ref = manager.Register(std::move(backing), tracker.get());
  EXPECT_EQ(std::make_optional(usage), manager.GetUsageForMailbox(mailbox));

  factory_ref.reset();
  EXPECT_EQ(std::nullopt, manager.GetUsageForMailbox(mailbox));
}

TEST(SharedImageManagerTest, HasStatefulSharedImages) {
  auto make_backing = [](SharedImageUsageSet usage, const std::string& label) {
    SharedImageInfo si_info(viz::SinglePlaneFormat::kRGBA_8888,
                            gfx::Size(256, 256), gfx::ColorSpace::CreateSRGB(),
                            kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
                            usage, label);
    return std::make_unique<TestImageBacking>(Mailbox::Generate(), si_info,
                                              1024);
  };

  SharedImageManager manager;
  auto tracker = std::make_unique<MemoryTypeTracker>(nullptr);

  // Empty manager has no stateful SharedImages.
  EXPECT_FALSE(manager.HasStatefulSharedImages());

  // Non-canvas raster tile and software-GMB canvas backings are ignored.
  auto tile_ref =
      manager.Register(make_backing(SHARED_IMAGE_USAGE_RASTER_READ |
                                        SHARED_IMAGE_USAGE_RASTER_WRITE |
                                        SHARED_IMAGE_USAGE_GLES2_READ,
                                    "Tile_Pid:1"),
                       tracker.get());
  auto sw_canvas_ref =
      manager.Register(make_backing(SHARED_IMAGE_USAGE_RASTER_READ |
                                        SHARED_IMAGE_USAGE_RASTER_WRITE |
                                        SHARED_IMAGE_USAGE_CPU_WRITE_ONLY,
                                    "CanvasResourceRasterGmb_Pid:1"),
                       tracker.get());
  EXPECT_FALSE(manager.HasStatefulSharedImages());

  // Accelerated canvas raster SharedImage is stateful until released.
  auto canvas_ref = manager.Register(
      make_backing(SHARED_IMAGE_USAGE_RASTER_READ |
                       SHARED_IMAGE_USAGE_RASTER_WRITE |
                       SHARED_IMAGE_USAGE_GLES2_READ,
                   std::string(kCanvasResourceRasterDebugLabel) + "_Pid:42"),
      tracker.get());
  EXPECT_TRUE(manager.HasStatefulSharedImages());
  canvas_ref.reset();
  EXPECT_FALSE(manager.HasStatefulSharedImages());

  // Android hardware video decode backings use SharedImageBackingType::kVideo
  // with read-only usages (without SHARED_IMAGE_USAGE_VIDEO_DECODE).
  SharedImageInfo android_video_info(
      viz::SinglePlaneFormat::kRGBA_8888, gfx::Size(256, 256),
      gfx::ColorSpace::CreateSRGB(), kTopLeft_GrSurfaceOrigin,
      kPremul_SkAlphaType,
      SHARED_IMAGE_USAGE_GLES2_READ | SHARED_IMAGE_USAGE_RASTER_READ |
          SHARED_IMAGE_USAGE_DISPLAY_READ | SHARED_IMAGE_USAGE_SCANOUT,
      "SIForAndroidVideo");
  auto android_video_ref = manager.Register(
      std::make_unique<TestImageBacking>(Mailbox::Generate(),
                                         android_video_info, 1024,
                                         SharedImageBackingType::kVideo),
      tracker.get());
  EXPECT_TRUE(manager.HasStatefulSharedImages());
  android_video_ref.reset();
  EXPECT_FALSE(manager.HasStatefulSharedImages());

  // Non-video backing with the same read-only usages is not stateful.
  auto readonly_ref = manager.Register(
      make_backing(SHARED_IMAGE_USAGE_GLES2_READ |
                       SHARED_IMAGE_USAGE_RASTER_READ |
                       SHARED_IMAGE_USAGE_DISPLAY_READ |
                       SHARED_IMAGE_USAGE_SCANOUT,
                   "ReadOnlyTexture"),
      tracker.get());
  EXPECT_FALSE(manager.HasStatefulSharedImages());
  readonly_ref.reset();

  // Video decode, protected video, and VEA SharedImages are stateful.
  auto video_ref = manager.Register(
      make_backing(SHARED_IMAGE_USAGE_VIDEO_DECODE, "MediaVideoFrame"),
      tracker.get());
  EXPECT_TRUE(manager.HasStatefulSharedImages());
  video_ref.reset();
  EXPECT_FALSE(manager.HasStatefulSharedImages());

  auto protected_video_ref = manager.Register(
      make_backing(SHARED_IMAGE_USAGE_PROTECTED_VIDEO, "ProtectedVideoFrame"),
      tracker.get());
  EXPECT_TRUE(manager.HasStatefulSharedImages());
  protected_video_ref.reset();
  EXPECT_FALSE(manager.HasStatefulSharedImages());

  auto vea_ref = manager.Register(
      make_backing(SHARED_IMAGE_USAGE_VIDEO_ENCODE_ACCELERATOR, "VEAFrame"),
      tracker.get());
  EXPECT_TRUE(manager.HasStatefulSharedImages());
  vea_ref.reset();
  EXPECT_FALSE(manager.HasStatefulSharedImages());
}

}  // anonymous namespace
}  // namespace gpu
