// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/ipc/service/gpu_channel.h"

#include <stdint.h>

#include <memory>
#include <string>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/message_loop/message_pump_type.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/test_simple_task_runner.h"
#include "base/threading/thread.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "gpu/command_buffer/common/mailbox.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/command_buffer/service/scheduler.h"
#include "gpu/command_buffer/service/shared_context_state.h"
#include "gpu/config/gpu_feature_info.h"
#include "gpu/config/gpu_finch_features.h"
#include "gpu/config/gpu_info.h"
#include "gpu/ipc/common/command_buffer_id.h"
#include "gpu/ipc/common/gpu_channel.mojom.h"
#include "gpu/ipc/service/gpu_channel_manager.h"
#include "gpu/ipc/service/gpu_channel_test_common.h"
#include "gpu/ipc/service/shared_image_stub.h"
#include "ipc/constants.mojom.h"
#include "ipc/ipc_channel.h"
#include "ipc/ipc_channel_proxy.h"
#include "ipc/ipc_listener.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/system/functions.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "services/viz/privileged/mojom/gl/gpu_client_type.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/gfx/gpu_memory_buffer_handle.h"
#include "ui/gl/gl_context.h"
#include "ui/gl/gl_share_group.h"
#include "ui/gl/gl_surface.h"
#include "ui/gl/init/gl_factory.h"

namespace gpu {

namespace {

class GpuChannelTest : public GpuChannelTestCommon {
 public:
  GpuChannelTest() : GpuChannelTestCommon(true /* use_stub_bindings */) {}
  ~GpuChannelTest() override = default;
};

TEST_F(GpuChannelTest, CreateOffscreenCommandBuffer) {
  int32_t kClientId = 1;
  GpuChannel* channel = CreateChannel(kClientId, true);
  ASSERT_TRUE(channel);

  int32_t kRouteId =
      static_cast<int32_t>(GpuChannelReservedRoutes::kMaxValue) + 1;
  auto init_params = mojom::CreateCommandBufferParams::New();
  init_params->stream_id = 0;
  init_params->stream_priority = SchedulingPriority::kNormal;
  init_params->attribs =
      mojom::ContextCreationAttribs::NewGles(mojom::GLESCreationAttribs::New());
  init_params->active_url = GURL();
  gpu::ContextResult result = gpu::ContextResult::kSuccess;
  gpu::Capabilities capabilities;
  gpu::GLCapabilities gl_capabilities;
  CreateCommandBuffer(*channel, std::move(init_params), kRouteId,
                      GetSharedMemoryRegion(), &result, &capabilities,
                      &gl_capabilities);
  EXPECT_EQ(result, gpu::ContextResult::kSuccess);

  CommandBufferStub* stub = channel->LookupCommandBuffer(kRouteId);
  EXPECT_TRUE(stub);
}

TEST_F(GpuChannelTest, CreateSharedImageWithServiceOnlyUsageRejected) {
  int32_t kClientId = 1;
  GpuChannel* channel = CreateChannel(kClientId, false);
  ASSERT_TRUE(channel);
  ASSERT_TRUE(channel->shared_image_stub());

  auto params = mojom::CreateSharedImageParams::New();
  params->mailbox = Mailbox::Generate();
  params->si_info = mojom::SharedImageInfo::New();
  params->si_info->meta.format = viz::SinglePlaneFormat::kRGBA_8888;
  params->si_info->meta.size = gfx::Size(64, 64);
  params->si_info->meta.color_space = gfx::ColorSpace::CreateSRGB();
  params->si_info->meta.surface_origin = kTopLeft_GrSurfaceOrigin;
  params->si_info->meta.alpha_type = kPremul_SkAlphaType;
  params->si_info->meta.usage = SHARED_IMAGE_USAGE_RASTER_READ |
                                SHARED_IMAGE_USAGE_RASTER_WRITE |
                                SHARED_IMAGE_USAGE_CPU_UPLOAD;

  channel->shared_image_stub()->ExecuteDeferredRequest(
      mojom::DeferredSharedImageRequest::NewCreateSharedImage(
          std::move(params)));

  // Rejecting SHARED_IMAGE_USAGE_CPU_UPLOAD (a service-only usage) from a
  // client triggers OnError(), which stops and removes the channel.
  EXPECT_FALSE(channel_manager()->LookupChannel(kClientId));
}

TEST_F(GpuChannelTest, CreateSharedImageWithNullBufferRejected) {
  int32_t kClientId = 1;
  GpuChannel* channel = CreateChannel(kClientId, false);
  ASSERT_TRUE(channel);
  ASSERT_TRUE(channel->shared_image_stub());

  auto params = mojom::CreateSharedImageWithBufferParams::New();
  params->mailbox = Mailbox::Generate();
  params->si_info = mojom::SharedImageInfo::New();
  params->si_info->meta.format = viz::SinglePlaneFormat::kRGBA_8888;
  params->si_info->meta.size = gfx::Size(64, 64);
  params->si_info->meta.color_space = gfx::ColorSpace::CreateSRGB();
  params->si_info->meta.surface_origin = kTopLeft_GrSurfaceOrigin;
  params->si_info->meta.alpha_type = kPremul_SkAlphaType;
  params->si_info->meta.usage =
      SHARED_IMAGE_USAGE_RASTER_READ | SHARED_IMAGE_USAGE_RASTER_WRITE;
  params->buffer_handle = gfx::GpuMemoryBufferHandle();

  channel->shared_image_stub()->ExecuteDeferredRequest(
      mojom::DeferredSharedImageRequest::NewCreateSharedImageWithBuffer(
          std::move(params)));

  // Rejecting an empty GpuMemoryBufferHandle triggers OnError(), which stops
  // and removes the channel instead of hitting NOTREACHED() in
  // SharedImageBackingFactory.
  EXPECT_FALSE(channel_manager()->LookupChannel(kClientId));
}

mojom::CreateSharedImageParamsPtr MakeCreateSharedImageParams(
    const Mailbox& mailbox) {
  auto params = mojom::CreateSharedImageParams::New();
  params->mailbox = mailbox;
  params->si_info = mojom::SharedImageInfo::New();
  params->si_info->meta.format = viz::SinglePlaneFormat::kRGBA_8888;
  params->si_info->meta.size = gfx::Size(64, 64);
  params->si_info->meta.color_space = gfx::ColorSpace::CreateSRGB();
  params->si_info->meta.surface_origin = kTopLeft_GrSurfaceOrigin;
  params->si_info->meta.alpha_type = kPremul_SkAlphaType;
  params->si_info->meta.usage =
      SHARED_IMAGE_USAGE_GLES2_READ | SHARED_IMAGE_USAGE_GLES2_WRITE;
  return params;
}

TEST_F(GpuChannelTest, AddReferenceMakesSharedContextCurrent) {
  constexpr int32_t kClientId1 = 1;
  constexpr int32_t kClientId2 = 2;
  GpuChannel* channel1 = CreateChannel(kClientId1, false);
  GpuChannel* channel2 = CreateChannel(kClientId2, false);
  ASSERT_TRUE(channel1);
  ASSERT_TRUE(channel2);
  SharedImageStub* stub1 = channel1->shared_image_stub();
  SharedImageStub* stub2 = channel2->shared_image_stub();
  ASSERT_TRUE(stub1);
  ASSERT_TRUE(stub2);
  ASSERT_TRUE(stub2->shared_context_state());

  const Mailbox mailbox = Mailbox::Generate();
  stub1->ExecuteDeferredRequest(
      mojom::DeferredSharedImageRequest::NewCreateSharedImage(
          MakeCreateSharedImageParams(mailbox)));
  ASSERT_TRUE(channel_manager()->LookupChannel(kClientId1));

  // Make a foreign GL context in a separate share group current (simulating
  // e.g. a WebGL passthrough context left current by a prior scheduler task).
  auto foreign_share_group = base::MakeRefCounted<gl::GLShareGroup>();
  auto foreign_surface = gl::init::CreateOffscreenGLSurface(
      stub2->shared_context_state()->display(), gfx::Size());
  ASSERT_TRUE(foreign_surface);
  auto foreign_context = gl::init::CreateGLContext(
      foreign_share_group.get(), foreign_surface.get(), gl::GLContextAttribs());
  ASSERT_TRUE(foreign_context);
  ASSERT_TRUE(foreign_context->MakeCurrent(foreign_surface.get()));
  ASSERT_EQ(gl::GLContext::GetCurrent(), foreign_context.get());
  ASSERT_FALSE(
      stub2->shared_context_state()->real_context()->IsCurrent(nullptr));

  auto add_ref = mojom::AddReferenceToSharedImageParams::New();
  add_ref->mailbox = mailbox;
  stub2->ExecuteDeferredRequest(
      mojom::DeferredSharedImageRequest::NewAddReferenceToSharedImage(
          std::move(add_ref)));

  ASSERT_TRUE(channel_manager()->LookupChannel(kClientId2));
  EXPECT_TRUE(
      stub2->shared_context_state()->real_context()->IsCurrent(nullptr));
  EXPECT_EQ(gl::GLContext::GetCurrent(),
            stub2->shared_context_state()->context());
  EXPECT_NE(gl::GLContext::GetCurrent(), foreign_context.get());
}

TEST_F(GpuChannelTest, AddReferenceFailsWhenSharedContextLost) {
  constexpr int32_t kClientId1 = 1;
  constexpr int32_t kClientId2 = 2;
  GpuChannel* channel1 = CreateChannel(kClientId1, false);
  GpuChannel* channel2 = CreateChannel(kClientId2, false);
  ASSERT_TRUE(channel1);
  ASSERT_TRUE(channel2);
  SharedImageStub* stub1 = channel1->shared_image_stub();
  SharedImageStub* stub2 = channel2->shared_image_stub();
  ASSERT_TRUE(stub1);
  ASSERT_TRUE(stub2);
  ASSERT_TRUE(stub2->shared_context_state());

  const Mailbox mailbox = Mailbox::Generate();
  stub1->ExecuteDeferredRequest(
      mojom::DeferredSharedImageRequest::NewCreateSharedImage(
          MakeCreateSharedImageParams(mailbox)));
  ASSERT_TRUE(channel_manager()->LookupChannel(kClientId1));

  stub2->shared_context_state()->MarkContextLost();

  auto add_ref = mojom::AddReferenceToSharedImageParams::New();
  add_ref->mailbox = mailbox;
  stub2->ExecuteDeferredRequest(
      mojom::DeferredSharedImageRequest::NewAddReferenceToSharedImage(
          std::move(add_ref)));

  EXPECT_FALSE(channel_manager()->LookupChannel(kClientId2));
}

TEST_F(GpuChannelTest, CreateLowPriorityCommandBuffer) {
  int32_t kClientId = 1;
  GpuChannel* channel = CreateChannel(kClientId, true);
  ASSERT_TRUE(channel);

  int32_t kRouteId =
      static_cast<int32_t>(GpuChannelReservedRoutes::kMaxValue) + 1;
  auto init_params = mojom::CreateCommandBufferParams::New();
  init_params->stream_id = 0;
  init_params->stream_priority = SchedulingPriority::kLow;
  init_params->attribs =
      mojom::ContextCreationAttribs::NewGles(mojom::GLESCreationAttribs::New());
  init_params->active_url = GURL();
  gpu::ContextResult result = gpu::ContextResult::kSuccess;
  gpu::Capabilities capabilities;
  gpu::GLCapabilities gl_capabilities;
  CreateCommandBuffer(*channel, std::move(init_params), kRouteId,
                      GetSharedMemoryRegion(), &result, &capabilities,
                      &gl_capabilities);
  EXPECT_EQ(result, gpu::ContextResult::kSuccess);

  CommandBufferStub* stub = channel->LookupCommandBuffer(kRouteId);
  ASSERT_TRUE(stub);
  EXPECT_EQ(
      channel->scheduler()->GetSequenceDefaultPriority(stub->sequence_id()),
      SchedulingPriority::kLow);
  EXPECT_EQ(channel->scheduler()->GetSequencePriority(stub->sequence_id()),
            SchedulingPriority::kLow);
}

class CapCommandBufferWaitPriorityFeature {
 protected:
  base::test::ScopedFeatureList feature_list_{
      features::kCapCommandBufferWaitPriority};
};

class GpuChannelWaitPriorityTest : public CapCommandBufferWaitPriorityFeature,
                                   public GpuChannelTestCommon {
 public:
  GpuChannelWaitPriorityTest()
      : GpuChannelTestCommon(
            /*use_stub_bindings=*/true,
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
};

TEST_F(GpuChannelWaitPriorityTest,
       WaitForGetOffsetDoesNotPreemptHighPrioritySequence) {
  int32_t kClientId = 1;
  GpuChannel* channel = CreateChannel(kClientId, true);
  ASSERT_TRUE(channel);

  int32_t kNormalRouteId =
      static_cast<int32_t>(GpuChannelReservedRoutes::kMaxValue) + 1;
  auto normal_params = mojom::CreateCommandBufferParams::New();
  normal_params->stream_id = 0;
  normal_params->stream_priority = SchedulingPriority::kNormal;
  normal_params->attribs =
      mojom::ContextCreationAttribs::NewGles(mojom::GLESCreationAttribs::New());
  normal_params->active_url = GURL();
  gpu::ContextResult result = gpu::ContextResult::kSuccess;
  gpu::Capabilities capabilities;
  gpu::GLCapabilities gl_capabilities;
  CreateCommandBuffer(*channel, std::move(normal_params), kNormalRouteId,
                      GetSharedMemoryRegion(), &result, &capabilities,
                      &gl_capabilities);
  EXPECT_EQ(result, gpu::ContextResult::kSuccess);

  CommandBufferStub* normal_stub = channel->LookupCommandBuffer(kNormalRouteId);
  ASSERT_TRUE(normal_stub);

  // Client-side wait on the normal command buffer should cap its priority at
  // kNormal instead of boosting to kHigh.
  normal_stub->WaitForGetOffsetInRange(0, 10, 20, base::DoNothing());
  EXPECT_EQ(
      channel->scheduler()->GetSequencePriority(normal_stub->sequence_id()),
      SchedulingPriority::kNormal);

  // Create an independent kHigh sequence (representing Viz
  // Display::DrawAndSwap).
  SequenceId high_sequence_id = scheduler()->CreateSequence(
      SchedulingPriority::kHigh, task_environment().GetMainThreadTaskRunner());

  int count = 0;
  int ran_normal = 0;
  int ran_high = 0;

  // Schedule task on the waiting command buffer first (older order_num).
  scheduler()->ScheduleTask(Scheduler::Task(
      normal_stub->sequence_id(),
      base::BindOnce(
          [](int* count_ptr, int* ran_ptr) { *ran_ptr = ++(*count_ptr); },
          &count, &ran_normal),
      std::vector<SyncToken>()));

  // Schedule task on the kHigh sequence second (newer order_num).
  scheduler()->ScheduleTask(Scheduler::Task(
      high_sequence_id,
      base::BindOnce(
          [](int* count_ptr, int* ran_ptr) { *ran_ptr = ++(*count_ptr); },
          &count, &ran_high),
      std::vector<SyncToken>()));

  base::RunLoop().RunUntilIdle();

  // The kHigh sequence task must run first, not preempted by the waiting stub.
  EXPECT_EQ(ran_high, 1);
  EXPECT_EQ(ran_normal, 2);

  scheduler()->DestroySequence(high_sequence_id);
}

TEST_F(GpuChannelWaitPriorityTest,
       LowPriorityWaitBoostsToNormalThenEscalatesToHigh) {
  int32_t kClientId = 1;
  GpuChannel* channel = CreateChannel(kClientId, true);
  ASSERT_TRUE(channel);

  int32_t kLowRouteId =
      static_cast<int32_t>(GpuChannelReservedRoutes::kMaxValue) + 1;
  auto low_params = mojom::CreateCommandBufferParams::New();
  low_params->stream_id = 1;
  low_params->stream_priority = SchedulingPriority::kLow;
  low_params->attribs =
      mojom::ContextCreationAttribs::NewGles(mojom::GLESCreationAttribs::New());
  low_params->active_url = GURL();
  gpu::ContextResult result = gpu::ContextResult::kSuccess;
  gpu::Capabilities capabilities;
  gpu::GLCapabilities gl_capabilities;
  CreateCommandBuffer(*channel, std::move(low_params), kLowRouteId,
                      GetSharedMemoryRegion(), &result, &capabilities,
                      &gl_capabilities);
  EXPECT_EQ(result, gpu::ContextResult::kSuccess);

  CommandBufferStub* low_stub = channel->LookupCommandBuffer(kLowRouteId);
  ASSERT_TRUE(low_stub);
  EXPECT_EQ(channel->scheduler()->GetSequencePriority(low_stub->sequence_id()),
            SchedulingPriority::kLow);

  // A wait that finishes immediately stops the escalation timer and restores
  // default kLow priority.
  low_stub->WaitForGetOffsetInRange(0, 0, 0, base::DoNothing());
  EXPECT_EQ(channel->scheduler()->GetSequencePriority(low_stub->sequence_id()),
            SchedulingPriority::kLow);
  task_environment().FastForwardBy(base::Milliseconds(100));
  EXPECT_EQ(channel->scheduler()->GetSequencePriority(low_stub->sequence_id()),
            SchedulingPriority::kLow);

  // A subsequent unresolved wait re-arms the retained timer, boosts kLow to
  // kNormal immediately, and escalates to kHigh after 100ms to prevent client
  // thread HangWatcher starvation.
  low_stub->WaitForGetOffsetInRange(0, 10, 20, base::DoNothing());
  EXPECT_EQ(channel->scheduler()->GetSequencePriority(low_stub->sequence_id()),
            SchedulingPriority::kNormal);

  task_environment().FastForwardBy(base::Milliseconds(100));
  EXPECT_EQ(channel->scheduler()->GetSequencePriority(low_stub->sequence_id()),
            SchedulingPriority::kHigh);
}

class GpuChannelExitForContextLostTest : public GpuChannelTestCommon {
 public:
  GpuChannelExitForContextLostTest()
      : GpuChannelTestCommon({EXIT_ON_CONTEXT_LOST} /* enabled_workarounds */,
                             true /* use_stub_bindings */) {}
};

TEST_F(GpuChannelExitForContextLostTest,
       CreateFailsDuringLostContextShutdown_1) {
  int32_t kClientId = 1;
  GpuChannel* channel = CreateChannel(kClientId, false);
  ASSERT_TRUE(channel);

  // Put channel manager into shutdown state.
  channel_manager()->OnContextLost(-1 /* context_lost_count */,
                                   false /* synthetic_loss */,
                                   error::ContextLostReason::kUnknown);

  // Calling OnContextLost() above may destroy the gpu channel via post task.
  // Ensure that post task has happened.
  base::RunLoop().RunUntilIdle();

  // If the channel is destroyed, then skip the test.
  if (!channel_manager()->LookupChannel(kClientId)) {
    return;
  }

  // Try to create a context.
  int32_t kRouteId =
      static_cast<int32_t>(GpuChannelReservedRoutes::kMaxValue) + 1;
  auto init_params = mojom::CreateCommandBufferParams::New();
  init_params->stream_id = 0;
  init_params->stream_priority = SchedulingPriority::kNormal;
  init_params->attribs =
      mojom::ContextCreationAttribs::NewGles(mojom::GLESCreationAttribs::New());
  init_params->active_url = GURL();
  gpu::ContextResult result = gpu::ContextResult::kSuccess;
  gpu::Capabilities capabilities;
  gpu::GLCapabilities gl_capabilities;
  CreateCommandBuffer(*channel, std::move(init_params), kRouteId,
                      GetSharedMemoryRegion(), &result, &capabilities,
                      &gl_capabilities);
  EXPECT_EQ(result, gpu::ContextResult::kTransientFailure);
  EXPECT_FALSE(channel->LookupCommandBuffer(kRouteId));
}

TEST_F(GpuChannelExitForContextLostTest,
       CreateFailsDuringLostContextShutdown_2) {
  // Put channel manager into shutdown state. Do this before creating a channel,
  // as doing this may destroy any active channels.
  channel_manager()->OnContextLost(-1 /* context_lost_count */,
                                   false /* synthetic_loss */,
                                   error::ContextLostReason::kUnknown);

  int32_t kClientId = 1;
  GpuChannel* channel = CreateChannel(kClientId, false);
  ASSERT_TRUE(channel);

  // Try to create a context.
  int32_t kRouteId =
      static_cast<int32_t>(GpuChannelReservedRoutes::kMaxValue) + 1;
  auto init_params = mojom::CreateCommandBufferParams::New();
  init_params->stream_id = 0;
  init_params->stream_priority = SchedulingPriority::kNormal;
  init_params->attribs =
      mojom::ContextCreationAttribs::NewGles(mojom::GLESCreationAttribs::New());
  init_params->active_url = GURL();
  gpu::ContextResult result = gpu::ContextResult::kSuccess;
  gpu::Capabilities capabilities;
  gpu::GLCapabilities gl_capabilities;
  CreateCommandBuffer(*channel, std::move(init_params), kRouteId,
                      GetSharedMemoryRegion(), &result, &capabilities,
                      &gl_capabilities);
  EXPECT_EQ(result, gpu::ContextResult::kTransientFailure);
  EXPECT_FALSE(channel->LookupCommandBuffer(kRouteId));
}

class DisableRemoveGpuLegacyIpcFeature {
 protected:
  DisableRemoveGpuLegacyIpcFeature() {
    feature_list_.InitAndDisableFeature(features::kRemoveGPULegacyIPC);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// The global feature list needs to be set up before `GpuChannelTestCommon`'s
// constructor runs, hence the separate `DisableRemoveGpuLegacyIpcFeature` as
// the first base class.
class GpuChannelLegacyIpcTest : public DisableRemoveGpuLegacyIpcFeature,
                                public GpuChannelTestCommon {
 public:
  GpuChannelLegacyIpcTest()
      : GpuChannelTestCommon(/*use_stub_bindings=*/true) {}
  ~GpuChannelLegacyIpcTest() override = default;
};

// Calling GetAssociatedInterface("gpu.mojom.GpuChannel") a second time when
// GpuChannel is already bound must report a bad message while keeping the
// original GpuChannel binding alive and functional.
TEST_F(GpuChannelLegacyIpcTest, DuplicateBindGpuChannelReportsBadMessage) {
  base::test::TestFuture<std::string> bad_messages(
      base::test::TestFutureMode::kQueue);
  mojo::ScopedDefaultProcessErrorHandlerForTesting error_handler(
      bad_messages.GetSequenceBoundRepeatingCallback<const std::string&>());

  base::Thread io_thread("GpuChannelLegacyIpcTestIO");
  ASSERT_TRUE(io_thread.StartWithOptions(
      base::Thread::Options(base::MessagePumpType::IO, 0)));

  auto main_task_runner = task_environment().GetMainThreadTaskRunner();
  constexpr int32_t kClientId = 1;
  constexpr uint64_t kClientTracingId = 1;
  std::unique_ptr<GpuChannel> channel = GpuChannel::Create(
      channel_manager(), base::UnguessableToken::Create(), scheduler(),
      channel_manager()->sync_point_manager(), channel_manager()->share_group(),
      main_task_runner, io_thread.task_runner(), kClientId, kClientTracingId,
      viz::mojom::GpuClientType::kRenderer, gpu::GPUInfo(),
      gpu::GpuFeatureInfo());
  ASSERT_TRUE(channel);

  mojo::MessagePipe pipe;
  channel->Init(pipe.handle0.release());

  class DummyListener : public IPC::Listener {};
  DummyListener client_listener;
  auto client_proxy = std::make_unique<IPC::ChannelProxy>(
      &client_listener, io_thread.task_runner(), main_task_runner);
  client_proxy->Init(std::move(pipe.handle1), IPC::Channel::MODE_CLIENT,
                     /*create_pipe_now=*/true);

  mojo::AssociatedRemote<mojom::GpuChannel> gpu_channel1;
  mojo::AssociatedRemote<mojom::GpuChannel> gpu_channel2;

  // Declared last so IO-thread teardown completes before `error_handler` and
  // `bad_messages` unwind, even on early assertion failure.
  base::ScopedClosureRunner cleanup(base::BindLambdaForTesting([&] {
    gpu_channel2.reset();
    gpu_channel1.reset();
    client_proxy->Close();
    client_proxy.reset();
    channel.reset();
    io_thread.Stop();
  }));

  // First bind succeeds cleanly.
  client_proxy->GetRemoteAssociatedInterface(&gpu_channel1);
  {
    base::test::TestFuture<void> flush;
    gpu_channel1->Flush(flush.GetCallback());
    ASSERT_TRUE(flush.Wait());
  }
  EXPECT_FALSE(bad_messages.IsReady());

  // Duplicate bind reports a bad message and disconnects the second remote
  // without disrupting the original binding.
  base::test::TestFuture<void> second_disconnected;
  client_proxy->GetRemoteAssociatedInterface(&gpu_channel2);
  gpu_channel2.set_disconnect_handler(second_disconnected.GetCallback());

  ASSERT_TRUE(bad_messages.Wait());
  EXPECT_THAT(bad_messages.Take(),
              testing::HasSubstr("GpuChannel is already bound"));
  ASSERT_TRUE(second_disconnected.Wait());

  // Original GpuChannel binding stays connected and functional.
  EXPECT_TRUE(gpu_channel1.is_connected());
  {
    base::test::TestFuture<void> flush;
    gpu_channel1->Flush(flush.GetCallback());
    ASSERT_TRUE(flush.Wait());
  }
  EXPECT_FALSE(bad_messages.IsReady());
}

}  // namespace

}  // namespace gpu
