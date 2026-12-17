// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/viz/service/display/pixel_test.h"

#include <memory>
#include <utility>

#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/read_only_shared_memory_region.h"
#include "base/memory/shared_memory_mapping.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/test/test_switches.h"
#include "build/build_config.h"
#include "cc/test/fake_output_surface_client.h"
#include "cc/test/pixel_test_output_surface.h"
#include "cc/test/pixel_test_utils.h"
#include "components/viz/client/client_resource_provider.h"
#include "components/viz/common/frame_sinks/copy_output_request.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "components/viz/service/display/display_resource_provider_skia.h"
#include "components/viz/service/display/display_resource_provider_software.h"
#include "components/viz/service/display/software_output_device.h"
#include "components/viz/service/display/software_renderer.h"
#include "components/viz/service/display_embedder/skia_output_surface_dependency_impl.h"
#include "components/viz/service/display_embedder/skia_output_surface_impl.h"
#include "components/viz/service/gl/gpu_service_impl.h"
#include "components/viz/test/paths.h"
#include "components/viz/test/test_in_process_context_provider.h"
#include "gpu/command_buffer/service/gpu_switches.h"
#include "gpu/config/gpu_finch_features.h"
#include "gpu/config/gpu_switches.h"
#include "skia/buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gl/gl_implementation.h"
#include "ui/gl/gl_switches.h"

#if BUILDFLAG(SKIA_USE_DAWN)
#include "third_party/dawn/include/dawn/dawn_proc.h"
#include "third_party/dawn/include/dawn/native/DawnNative.h"  // nogncheck
#endif

namespace viz {
namespace {
void DeleteSharedImage(scoped_refptr<gpu::ClientSharedImage> shared_image,
                       const gpu::SyncToken& sync_token,
                       bool is_lost) {
  shared_image->UpdateDestructionSyncToken(sync_token);
}
}  // namespace

// static
bool PixelTest::IsANGLEMetal() {
  return gl::GetGLImplementationParts() ==
         gl::GLImplementationParts(gl::ANGLEImplementation::kMetal);
}

PixelTest::PixelTest(RendererType type)
    : device_viewport_size_(gfx::Size(200, 200)),
      output_surface_client_(std::make_unique<cc::FakeOutputSurfaceClient>()),
      renderer_type_(type) {
  // Keep texture sizes exactly matching the bounds of the RenderPass to avoid
  // floating point badness in texcoords.
  renderer_settings_.dont_round_texture_sizes_for_pixel_tests = true;

  // Copy requests force full damage, but OutputSurface-based readback can test
  // incremental damage cases.
  renderer_settings_.partial_swap_enabled = true;

  // Check if the graphics backend needs to initialize Vulkan, Dawn.
  bool init_vulkan = false;
  bool init_dawn = false;
  if (renderer_type_ == RendererType::kSkiaVk) {
    scoped_feature_list_.InitAndEnableFeature(features::kVulkan);
    init_vulkan = true;
  } else if (renderer_type_ == RendererType::kSkiaGraphiteDawn) {
    scoped_feature_list_.InitAndEnableFeature(features::kSkiaGraphite);
    auto* command_line = base::CommandLine::ForCurrentProcess();
    bool use_gpu = command_line->HasSwitch(::switches::kUseGpuInTests);
    // Force the use of Graphite even if disallowed for other reasons e.g.
    // ANGLE Metal is not enabled on Mac. Use swiftshader backend if
    // kUseGpuInTests is not set.
    command_line->AppendSwitch(::switches::kEnableSkiaGraphite);
    if (!use_gpu) {
      command_line->AppendSwitchASCII(
          ::switches::kSkiaGraphiteDawnBackend,
          ::switches::kSkiaGraphiteDawnBackendSwiftshader);
    }
    init_dawn = true;
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
    init_vulkan = true;
#endif
  } else if (renderer_type_ == RendererType::kSkiaGraphiteVulkan) {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kSkiaGraphite, features::kVulkan},
        /*disabled_features=*/{});
    auto* command_line = base::CommandLine::ForCurrentProcess();
    command_line->AppendSwitch(::switches::kEnableSkiaGraphite);
    command_line->AppendSwitch(::switches::kSkiaGraphiteVulkanBackend);
    init_vulkan = true;
  } else {
    // Ensure that we don't accidentally have vulkan or graphite enabled.
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{},
        /*disabled_features=*/{features::kVulkan, features::kSkiaGraphite});
  }

  if (init_vulkan) {
    auto* command_line = base::CommandLine::ForCurrentProcess();
    bool use_gpu = command_line->HasSwitch(::switches::kUseGpuInTests);
    command_line->AppendSwitchASCII(
        ::switches::kUseVulkan,
        use_gpu ? ::switches::kVulkanImplementationNameNative
                : ::switches::kVulkanImplementationNameSwiftshader);
  }

  if (init_dawn) {
#if BUILDFLAG(SKIA_USE_DAWN)
    dawnProcSetProcs(&dawn::native::GetProcs());
#endif
  }
}

PixelTest::~PixelTest() = default;

void PixelTest::SetUp() {
  switch (renderer_type_) {
    case RendererType::kSoftware:
      SetUpSoftwareRenderer();
      break;
    case RendererType::kSkiaGL:
    case RendererType::kSkiaVk:
    case RendererType::kSkiaGraphiteDawn:
    case RendererType::kSkiaGraphiteVulkan:
      SetUpSkiaRenderer(GetSurfaceOrigin());
      break;
  }
}

gfx::SurfaceOrigin PixelTest::GetSurfaceOrigin() const {
  return gfx::SurfaceOrigin::kBottomLeft;
}

void PixelTest::RenderReadbackTargetAndAreaToResultBitmap(
    AggregatedRenderPassList* pass_list,
    AggregatedRenderPass* target,
    const gfx::Rect* copy_rect) {
  base::RunLoop run_loop;

  const bool use_copy_request = target != pass_list->back().get();
  if (use_copy_request) {
    std::unique_ptr<CopyOutputRequest> request =
        std::make_unique<CopyOutputRequest>(
            CopyOutputRequest::ResultFormat::RGBA,
            CopyOutputRequest::ResultDestination::kSystemMemory,
            base::BindOnce(&PixelTest::ReadbackResult, base::Unretained(this),
                           run_loop.QuitClosure()));
    if (copy_rect) {
      request->set_area(*copy_rect);
    }
    target->copy_requests.push_back(std::move(request));
  }

  float device_scale_factor = 1.f;
  renderer_->DrawFrame(pass_list, device_scale_factor, device_viewport_size_,
                       display_color_spaces_,
                       std::move(surface_damage_rect_list_),
                       initial_tracked_element_rects_);

  if (use_copy_request) {
    // Call SwapBuffersSkipped(), so the renderer can have a chance to release
    // resources.
    renderer_->SwapBuffersSkipped();
  } else {
    renderer_->SwapBuffers(DirectRenderer::SwapFrameData());
    output_surface_->ReadbackForTesting(
        base::BindOnce(&PixelTest::ReadbackResult, base::Unretained(this),
                       run_loop.QuitClosure()));
  }

  // Wait for the readback to complete.
  run_loop.Run();
}

bool PixelTest::RunPixelTest(AggregatedRenderPassList* pass_list,
                             const base::FilePath& ref_file,
                             const cc::PixelComparator& comparator) {
  return RunPixelTestWithCopyOutputRequest(pass_list, pass_list->back().get(),
                                           ref_file, comparator);
}

bool PixelTest::RunPixelTestWithCopyOutputRequest(
    AggregatedRenderPassList* pass_list,
    AggregatedRenderPass* target,
    const base::FilePath& ref_file,
    const cc::PixelComparator& comparator) {
  return RunPixelTestWithCopyOutputRequestAndArea(pass_list, target, ref_file,
                                                  comparator, nullptr);
}

bool PixelTest::RunPixelTestWithCopyOutputRequestAndArea(
    AggregatedRenderPassList* pass_list,
    AggregatedRenderPass* target,
    const base::FilePath& ref_file,
    const cc::PixelComparator& comparator,
    const gfx::Rect* copy_rect) {
  RenderReadbackTargetAndAreaToResultBitmap(pass_list, target, copy_rect);

  base::FilePath test_data_dir;
  if (!base::PathService::Get(Paths::DIR_TEST_DATA, &test_data_dir)) {
    return false;
  }

  // If this is false, we didn't set up a readback on a render pass.
  if (!result_bitmap_) {
    return false;
  }

  base::CommandLine* cmd = base::CommandLine::ForCurrentProcess();
  if (cmd->HasSwitch(switches::kRebaselinePixelTests)) {
    return cc::WritePNGFile(*result_bitmap_, test_data_dir.Append(ref_file),
                            true);
  }

  return cc::MatchesPNGFile(*result_bitmap_, test_data_dir.Append(ref_file),
                            comparator);
}

bool PixelTest::RunPixelTest(AggregatedRenderPassList* pass_list,
                             std::vector<SkColor>* ref_pixels,
                             const cc::PixelComparator& comparator) {
  RenderReadbackTargetAndAreaToResultBitmap(pass_list, pass_list->back().get(),
                                            nullptr);

  // Need to wrap |ref_pixels| in a SkBitmap.
  DCHECK_EQ(ref_pixels->size(), static_cast<size_t>(result_bitmap_->width() *
                                                    result_bitmap_->height()));
  SkBitmap ref_pixels_bitmap;
  ref_pixels_bitmap.installPixels(
      SkImageInfo::MakeN32Premul(result_bitmap_->width(),
                                 result_bitmap_->height()),
      ref_pixels->data(), result_bitmap_->width() * sizeof(SkColor));

  return cc::MatchesBitmap(*result_bitmap_, ref_pixels_bitmap, comparator);
}

bool PixelTest::RunPixelTest(AggregatedRenderPassList* pass_list,
                             SkBitmap ref_bitmap,
                             const cc::PixelComparator& comparator) {
  RenderReadbackTargetAndAreaToResultBitmap(pass_list, pass_list->back().get(),
                                            nullptr);

  return cc::MatchesBitmap(*result_bitmap_, ref_bitmap, comparator);
}

bool PixelTest::RunPixelTest(AggregatedRenderPassList* pass_list,
                             AggregatedRenderPassList* ref_pass_list,
                             const cc::PixelComparator& comparator) {
  RenderReadbackTargetAndAreaToResultBitmap(
      ref_pass_list, ref_pass_list->back().get(), nullptr);
  std::unique_ptr<SkBitmap> output = std::move(result_bitmap_);
  return RunPixelTest(pass_list, *output, comparator);
}

void PixelTest::ReadbackResult(base::OnceClosure quit_run_loop,
                               std::unique_ptr<CopyOutputResult> result) {
  ASSERT_FALSE(result->IsEmpty());
  EXPECT_EQ(result->format(), CopyOutputResult::Format::RGBA);
  EXPECT_EQ(result->destination(),
            CopyOutputResult::Destination::kSystemMemory);
  auto scoped_sk_bitmap_and_metadata =
      result->ScopedAccessSkBitmap().GetOutScopedBitmapAndMetadata();
  ASSERT_TRUE(scoped_sk_bitmap_and_metadata.has_value());
  result_bitmap_ =
      std::make_unique<SkBitmap>(scoped_sk_bitmap_and_metadata->bitmap);
  result_tracked_element_rects_ =
      std::move(scoped_sk_bitmap_and_metadata->tracked_element_rects);
  EXPECT_TRUE(result_bitmap_->readyToDraw());
  std::move(quit_run_loop).Run();
}

ResourceId PixelTest::AllocateAndFillSoftwareResource(
    scoped_refptr<RasterContextProvider> context_provider,
    const gfx::Size& size,
    const SkBitmap& source) {
  auto* shared_image_interface = context_provider->SharedImageInterface();
  DCHECK(shared_image_interface);

  scoped_refptr<gpu::ClientSharedImage> shared_image =
      shared_image_interface->CreateSharedImageForSoftwareCompositor(
          {SinglePlaneFormat::kBGRA_8888, size, gfx::ColorSpace(),
           gpu::SHARED_IMAGE_USAGE_CPU_WRITE_ONLY, "PixelTestSharedBitmap"});
  auto mapping = shared_image->Map();
  gpu::SyncToken sync_token = shared_image_interface->GenUnverifiedSyncToken();

  SkImageInfo info = SkImageInfo::MakeN32Premul(size.width(), size.height());
  const size_t row_bytes = info.minRowBytes();
  base::span<uint8_t> mem = mapping->GetMemoryForPlane(0);
  CHECK_GE(mem.size(), info.computeByteSize(row_bytes));
  source.readPixels(info, mem.data(), row_bytes, 0, 0);

  auto transferable_resource = TransferableResource::Make(
      shared_image, TransferableResource::ResourceSource::kTileRasterTask,
      sync_token);
  auto release_callback =
      base::BindOnce(&DeleteSharedImage, std::move(shared_image));

  return child_resource_provider_->ImportResource(
      std::move(transferable_resource), std::move(release_callback));
}

void PixelTest::SetUpSkiaRenderer(gfx::SurfaceOrigin output_surface_origin) {
  enable_pixel_output_ = std::make_unique<gl::DisableNullDrawGLBindings>();
  // Set up the GPU service.
  gpu_service_holder_ = TestGpuServiceHolder::GetInstance();

  auto skia_deps = std::make_unique<SkiaOutputSurfaceDependencyImpl>(
      gpu_service(), gpu::kNullSurfaceHandle);
  display_controller_ =
      std::make_unique<DisplayCompositorMemoryAndTaskController>(
          std::move(skia_deps));
  output_surface_ = SkiaOutputSurfaceImpl::Create(
      display_controller_.get(), renderer_settings_, &debug_settings_);
  output_surface_->BindToClient(output_surface_client_.get());
  static_cast<SkiaOutputSurfaceImpl*>(output_surface_.get())
      ->SetCapabilitiesForTesting(output_surface_origin);
  auto resource_provider = std::make_unique<DisplayResourceProviderSkia>();
  renderer_ = std::make_unique<SkiaRenderer>(
      &renderer_settings_, &debug_settings_, output_surface_.get(),
      resource_provider.get(), nullptr,
      static_cast<SkiaOutputSurface*>(output_surface_.get()));
  resource_provider_ = std::move(resource_provider);

  FinishSetup();
}

void PixelTest::TearDown() {
  // Tear down the client side resource provider.
  child_resource_provider_->ShutdownAndReleaseAllResources();
  child_resource_provider_.reset();

  // Tear down the skia renderer.
  software_renderer_ = nullptr;
  renderer_.reset();
  resource_provider_.reset();
  output_surface_.reset();

  // Tear down the client side context provider.
  child_context_provider_.reset();
}

void PixelTest::SetUpSoftwareRenderer() {
  // Set up the GPU service. It's only used for shared bitmaps but it's still
  // needed.
  gpu_service_holder_ = TestGpuServiceHolder::GetInstance();

  output_surface_ = std::make_unique<cc::PixelTestOutputSurface>(
      std::make_unique<SoftwareOutputDevice>());
  output_surface_->BindToClient(output_surface_client_.get());

  auto* gpu_service = gpu_service_holder_->gpu_service();
  auto resource_provider = std::make_unique<DisplayResourceProviderSoftware>(
      gpu_service->shared_image_manager(), gpu_service->gpu_scheduler());

  auto renderer = std::make_unique<SoftwareRenderer>(
      &renderer_settings_, &debug_settings_, output_surface_.get(),
      resource_provider.get(), nullptr);
  resource_provider_ = std::move(resource_provider);
  software_renderer_ = renderer.get();
  renderer_ = std::move(renderer);

  FinishSetup();
}

void PixelTest::FinishSetup() {
  CHECK(renderer_);
  renderer_->Initialize();
  renderer_->SetHasBackBuffers(true);

  child_context_provider_ = base::MakeRefCounted<TestInProcessContextProvider>(
      TestContextType::kRaster, /*support_locking=*/false);
  gpu::ContextResult result = child_context_provider_->BindToCurrentSequence();
  CHECK_EQ(result, gpu::ContextResult::kSuccess);
  child_resource_provider_ = std::make_unique<ClientResourceProvider>();
}

PixelTestWithParam::PixelTestWithParam() : PixelTest(GetParam()) {}

}  // namespace viz
