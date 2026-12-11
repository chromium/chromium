// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/ipc/service/gpu_channel_manager.h"

#include <limits.h>
#include <stddef.h>
#include <stdint.h>

#include "base/memory_coordinator/memory_coordinator_features.h"
#include "base/memory_coordinator/utils.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/tracing/test_trace_processor.h"
#include "base/test/tracing/trace_event_analyzer.h"
#include "base/test/tracing/trace_test_utils.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "gpu/command_buffer/common/capabilities.h"
#include "gpu/command_buffer/common/context_result.h"
#include "gpu/command_buffer/service/memory_tracking.h"
#include "gpu/config/gpu_driver_bug_workaround_type.h"
#include "gpu/ipc/common/command_buffer_id.h"
#include "gpu/ipc/common/gpu_channel.mojom.h"
#include "gpu/ipc/service/gpu_channel.h"
#include "gpu/ipc/service/gpu_channel_test_common.h"
#include "ipc/constants.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/perfetto/include/perfetto/tracing/tracing.h"

namespace gpu {

class GpuChannelManagerTest : public GpuChannelTestCommon {
 public:
  static constexpr uint64_t kUInt64_T_Max =
      std::numeric_limits<uint64_t>::max();

  GpuChannelManagerTest()
      : GpuChannelTestCommon(true /* use_stub_bindings */) {}
  ~GpuChannelManagerTest() override = default;

  // Returns the peak memory usage from the channel_manager(). This will stop
  // tracking for |sequence_number|.
  uint64_t GetManagersPeakMemoryUsage(uint32_t sequence_num) {
    // Set default as max so that invalid cases can properly test 0u returns.
    uint64_t peak_memory = kUInt64_T_Max;
    auto allocation =
        channel_manager()->GetPeakMemoryUsage(sequence_num, &peak_memory);
    return peak_memory;
  }

  // Returns the peak memory usage currently stores in the GpuPeakMemoryMonitor.
  // Does not shut down tracking for |sequence_num|.
  uint64_t GetMonitorsPeakMemoryUsage(uint32_t sequence_num) {
    // Set default as max so that invalid cases can properly test 0u returns.
    uint64_t peak_memory = kUInt64_T_Max;
    auto allocation =
        channel_manager()->peak_memory_monitor_->GetPeakMemoryUsage(
            sequence_num, &peak_memory);
    return peak_memory;
  }

  // Helpers to call MemoryTracker::Observer methods of
  // GpuChannelManager::GpuPeakMemoryMonitor.
  void OnMemoryAllocatedChange(CommandBufferId id,
                               uint64_t old_size,
                               uint64_t new_size) {
    channel_manager()->peak_memory_monitor()->OnMemoryAllocatedChange(
        id, old_size, new_size, GpuPeakMemoryAllocationSource::UNKNOWN);
  }

  void CreateGLESCommandBuffer(GpuChannel& channel,
                               ContextType type,
                               int32_t route_id) {
    auto attribs = mojom::GLESCreationAttribs::New();
    attribs->context_type = type;
    auto init_params = mojom::CreateCommandBufferParams::New();
    init_params->stream_id = 0;
    init_params->stream_priority = SchedulingPriority::kNormal;
    init_params->attribs =
        mojom::ContextCreationAttribs::NewGles(std::move(attribs));
    init_params->active_url = GURL();

    ContextResult result = ContextResult::kFatalFailure;
    Capabilities capabilities;
    GLCapabilities gl_capabilities;
    CreateCommandBuffer(channel, std::move(init_params), route_id,
                        GetSharedMemoryRegion(), &result, &capabilities,
                        &gl_capabilities);
    ASSERT_EQ(result, ContextResult::kSuccess);
  }

#if BUILDFLAG(IS_ANDROID)
  void TestApplicationBackgrounded(ContextType type,
                                   bool should_destroy_channel) {
    ASSERT_TRUE(channel_manager());

    int32_t kClientId = 1;
    GpuChannel* channel = CreateChannel(kClientId, true);
    ASSERT_TRUE(channel);

    int32_t kRouteId =
        static_cast<int32_t>(GpuChannelReservedRoutes::kMaxValue) + 1;
    ASSERT_NO_FATAL_FAILURE(CreateGLESCommandBuffer(*channel, type, kRouteId));

    ContextResult result = ContextResult::kFatalFailure;
    auto raster_decoder_state =
        channel_manager()->GetSharedContextState(&result);
    EXPECT_EQ(result, ContextResult::kSuccess);
    ASSERT_TRUE(raster_decoder_state);

    CommandBufferStub* stub = channel->LookupCommandBuffer(kRouteId);
    EXPECT_TRUE(stub);

    channel_manager()->OnBackgroundCleanup();

    channel = channel_manager()->LookupChannel(kClientId);
    if (should_destroy_channel) {
      EXPECT_FALSE(channel);
    } else {
      EXPECT_TRUE(channel);
    }

    // We should always clear the shared raster state on background cleanup.
    ASSERT_NE(channel_manager()->GetSharedContextState(&result).get(),
              raster_decoder_state.get());
  }
#endif

 private:
  ::base::test::TracingEnvironment tracing_environment_;
};

TEST_F(GpuChannelManagerTest, EstablishChannel) {
  int32_t kClientId = 1;
  uint64_t kClientTracingId = 1;

  ASSERT_TRUE(channel_manager());
  GpuChannel* channel = channel_manager()->EstablishChannel(
      base::UnguessableToken::Create(), kClientId, kClientTracingId,
      viz::mojom::GpuClientType::kRenderer, gpu::GPUInfo(),
      gpu::GpuFeatureInfo());
  EXPECT_TRUE(channel);
  EXPECT_EQ(channel_manager()->LookupChannel(kClientId), channel);
}

TEST_F(GpuChannelManagerTest,
       GetSharedContextStateAfterContextLostUpdatesThreadLocal) {
  ContextResult result = ContextResult::kFatalFailure;
  auto context_state1 = channel_manager()->GetSharedContextState(&result);
  ASSERT_EQ(result, ContextResult::kSuccess);
  ASSERT_TRUE(context_state1);
  EXPECT_EQ(SharedContextState::GetForCurrentThread(), context_state1.get());

  // Mark the context lost directly without triggering LoseAllContexts() so
  // `channel_manager()` still holds the lost context in TLS. Drop the local
  // reference so `channel_manager()` holds the last reference.
  context_state1->MarkContextLost(error::kUnknown);
  context_state1.reset();

  // Recreating SharedContextState must clear TLS before resetting the old
  // lost context so ~SharedContextState() does not hit CHECK_NE.
  auto context_state2 = channel_manager()->GetSharedContextState(&result);
  ASSERT_EQ(result, ContextResult::kSuccess);
  ASSERT_TRUE(context_state2);
  EXPECT_EQ(SharedContextState::GetForCurrentThread(), context_state2.get());
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(GpuChannelManagerTest, OnBackgroundedWithoutWebGL) {
  TestApplicationBackgrounded(CONTEXT_TYPE_OPENGLES2, true);
}

TEST_F(GpuChannelManagerTest, OnBackgroundedWithWebGL) {
  TestApplicationBackgrounded(CONTEXT_TYPE_WEBGL2, false);
}

#endif

TEST_F(GpuChannelManagerTest, HasActiveStatefulContext) {
  ASSERT_TRUE(channel_manager());
  EXPECT_FALSE(channel_manager()->HasActiveStatefulContext());

  constexpr int32_t kClientId = 1;
  GpuChannel* channel = CreateChannel(kClientId, true);
  ASSERT_TRUE(channel);

  const int32_t kBaseRouteId =
      static_cast<int32_t>(GpuChannelReservedRoutes::kMaxValue) + 1;

  // Non-WebGL GLES2 context is not counted as stateful.
  ASSERT_NO_FATAL_FAILURE(
      CreateGLESCommandBuffer(*channel, CONTEXT_TYPE_OPENGLES2, kBaseRouteId));
  EXPECT_FALSE(channel_manager()->HasActiveStatefulContext());

  // WebGL2 context is counted as stateful.
  ASSERT_NO_FATAL_FAILURE(
      CreateGLESCommandBuffer(*channel, CONTEXT_TYPE_WEBGL2, kBaseRouteId + 1));
  EXPECT_TRUE(channel_manager()->HasActiveStatefulContext());

  // Removing the channel clears the stateful state.
  channel_manager()->RemoveChannel(kClientId);
  EXPECT_FALSE(channel_manager()->HasActiveStatefulContext());
}

// Tests that peak memory usage is only reported for valid sequence numbers,
// and that polling shuts down the monitoring.
TEST_F(GpuChannelManagerTest, GpuPeakMemoryOnlyReportedForValidSequence) {
  base::test::TestTraceProcessor ttp;
  ttp.StartTrace("gpu");

  GpuChannelManager* manager = channel_manager();
  const CommandBufferId buffer_id =
      CommandBufferIdFromChannelAndRoute(42, 1337);
  const uint64_t current_memory = 42;
  OnMemoryAllocatedChange(buffer_id, 0u, current_memory);

  const uint32_t sequence_num = 1;
  manager->StartPeakMemoryMonitor(sequence_num);
  EXPECT_EQ(current_memory, GetMonitorsPeakMemoryUsage(sequence_num));

  // With no request to listen to memory it should report 0.
  const uint32_t invalid_sequence_num = 1337;
  EXPECT_EQ(0u, GetMonitorsPeakMemoryUsage(invalid_sequence_num));
  EXPECT_EQ(0u, GetManagersPeakMemoryUsage(invalid_sequence_num));

  // The valid sequence should receive a report.
  EXPECT_EQ(current_memory, GetManagersPeakMemoryUsage(sequence_num));
  // However it should be shut-down and no longer report anything.
  EXPECT_EQ(0u, GetMonitorsPeakMemoryUsage(sequence_num));
  EXPECT_EQ(0u, GetManagersPeakMemoryUsage(sequence_num));

  absl::Status status = ttp.StopAndParseTrace();
  ASSERT_TRUE(status.ok()) << status.message();
  std::string query =
      R"(
      SELECT
        EXTRACT_ARG(arg_set_id, 'debug.start') AS start,
        (
          SELECT COUNT(*)
          FROM args
          WHERE args.arg_set_id = slice.arg_set_id
                AND args.key GLOB 'debug.start_sources*'
        ) > 0 AS has_start_sources,
        EXTRACT_ARG(arg_set_id, 'debug.peak') AS peak,
        (
          SELECT COUNT(*)
          FROM args
          WHERE args.arg_set_id = slice.arg_set_id
                AND args.key GLOB 'debug.end_sources*'
        ) > 0 AS has_end_sources
      FROM slice
      where name = 'PeakMemoryTracking'
      ORDER BY ts ASC
      )";
  auto result = ttp.RunQuery(query);
  ASSERT_TRUE(result.has_value()) << result.error();
  EXPECT_THAT(result.value(),
              ::testing::ElementsAre(
                  std::vector<std::string>{"start", "has_start_sources", "peak",
                                           "has_end_sources"},
                  std::vector<std::string>{
                      base::StringPrintf("%" PRIu64, current_memory), "1",
                      base::StringPrintf("%" PRIu64, current_memory), "1"}));
}

// Tests that while a channel may exist for longer than a request to monitor,
// that only peaks seen are reported.
TEST_F(GpuChannelManagerTest,
       GpuPeakMemoryOnlyReportsPeaksFromObservationTime) {
  GpuChannelManager* manager = channel_manager();

  const CommandBufferId buffer_id =
      CommandBufferIdFromChannelAndRoute(42, 1337);
  const uint64_t initial_memory = 42;
  OnMemoryAllocatedChange(buffer_id, 0u, initial_memory);
  const uint64_t reduced_memory = 2;
  OnMemoryAllocatedChange(buffer_id, initial_memory, reduced_memory);

  const uint32_t sequence_num = 1;
  manager->StartPeakMemoryMonitor(sequence_num);
  EXPECT_EQ(reduced_memory, GetMonitorsPeakMemoryUsage(sequence_num));

  // While not the peak memory for the lifetime of |buffer_id| this should be
  // the peak seen during the observation of |sequence_num|.
  const uint64_t localized_peak_memory = 24;
  OnMemoryAllocatedChange(buffer_id, reduced_memory, localized_peak_memory);
  EXPECT_EQ(localized_peak_memory, GetManagersPeakMemoryUsage(sequence_num));
}

// Checks that when there are more than one sequence, that each has a separately
// calulcated peak.
TEST_F(GpuChannelManagerTest, GetPeakMemoryUsageCalculatedPerSequence) {
  GpuChannelManager* manager = channel_manager();

  const CommandBufferId buffer_id =
      CommandBufferIdFromChannelAndRoute(42, 1337);
  const uint64_t initial_memory = 42;
  OnMemoryAllocatedChange(buffer_id, 0u, initial_memory);

  // Start the first sequence so it is the only one to see the peak of
  // |initial_memory|.
  const uint32_t sequence_num_1 = 1;
  manager->StartPeakMemoryMonitor(sequence_num_1);

  // Reduce the memory before the second sequence starts.
  const uint64_t reduced_memory = 2;
  OnMemoryAllocatedChange(buffer_id, initial_memory, reduced_memory);

  const uint32_t sequence_num_2 = 2;
  manager->StartPeakMemoryMonitor(sequence_num_2);
  const uint64_t localized_peak_memory = 24;
  OnMemoryAllocatedChange(buffer_id, reduced_memory, localized_peak_memory);

  EXPECT_EQ(initial_memory, GetManagersPeakMemoryUsage(sequence_num_1));
  EXPECT_EQ(localized_peak_memory, GetManagersPeakMemoryUsage(sequence_num_2));
}

#if !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_WIN)
namespace {

// Helper class to enable `base::kStatefulMemoryPressure` before
// `GpuChannelTestCommon` initializes `TaskEnvironment` and starts background
// threads, ensuring `ScopedFeatureList` is created before and destroyed after
// all worker threads to avoid race conditions during teardown.
class StatefulMemoryPressureFeature {
 public:
  StatefulMemoryPressureFeature() {
    scoped_feature_list_.InitAndEnableFeature(base::kStatefulMemoryPressure);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

}  // namespace

// Test fixture that enables `base::kStatefulMemoryPressure` with safe
// initialization/destruction order relative to `TaskEnvironment`.
class GpuChannelManagerStatefulTest : public StatefulMemoryPressureFeature,
                                      public GpuChannelManagerTest {};

TEST_F(GpuChannelManagerStatefulTest, OnUpdateMemoryLimitStateful) {
  // Send async notification for memory limit update and ensure it completes.
  test_memory_consumer_registry().NotifyUpdateMemoryLimitAsync(
      base::MemoryLimit::FromPercent(50), task_environment().QuitClosure());
  task_environment().RunUntilQuit();

  EXPECT_EQ(channel_manager()->memory_limit(),
            base::MemoryLimit::FromPercent(50));
}
#endif  // !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_WIN)

class GpuChannelManagerProgramCacheDisabledTest : public GpuChannelTestCommon {
 public:
  GpuChannelManagerProgramCacheDisabledTest()
      : GpuChannelTestCommon({DISABLE_PROGRAM_CACHE},
                             /*use_stub_bindings=*/true) {}
};

TEST_F(GpuChannelManagerProgramCacheDisabledTest,
       ProgramCacheDisabledByWorkaround) {
  EXPECT_EQ(nullptr, channel_manager()->program_cache());
}

TEST_F(GpuChannelManagerProgramCacheDisabledTest,
       CreateCommandBufferWithProgramCacheDisabled) {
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
  ASSERT_TRUE(stub);

  auto flush_params = mojom::AsyncFlushParams::New();
  flush_params->put_offset = 0;
  flush_params->flush_id = 1;
  flush_params->sync_token_fences = std::vector<SyncToken>();
  auto deferred_request =
      mojom::DeferredCommandBufferRequestParams::NewAsyncFlush(
          std::move(flush_params));

  stub->ExecuteDeferredRequest(*deferred_request, nullptr);

  channel_manager()->PopulateCache(gpu::GpuDiskCacheGlShaderHandle(),
                                   "sample_key", "sample_data");
  EXPECT_EQ(nullptr, channel_manager()->program_cache());
}

}  // namespace gpu
