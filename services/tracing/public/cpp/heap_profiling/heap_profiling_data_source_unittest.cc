// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/tracing/public/cpp/heap_profiling/heap_profiling_data_source.h"

#include "base/allocator/dispatcher/notification_data.h"
#include "base/allocator/dispatcher/subsystem.h"
#include "base/run_loop.h"
#include "base/sampling_heap_profiler/poisson_allocation_sampler.h"
#include "base/sampling_heap_profiler/sampling_heap_profiler.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/task_environment.h"
#include "base/test/tracing/trace_test_utils.h"
#include "base/trace_event/trace_event.h"
#include "base/trace_event/trace_event_impl.h"
#include "base/tracing/protos/chrome_enums.pbzero.h"
#include "base/tracing/trace_time.h"
#include "services/tracing/public/cpp/perfetto/perfetto_data_source_names.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/perfetto/include/perfetto/tracing.h"
#include "third_party/perfetto/include/perfetto/tracing/track.h"
#include "third_party/perfetto/protos/perfetto/config/chrome/sampling_heap_profiler.gen.h"
#include "third_party/perfetto/protos/perfetto/trace/trace.pb.h"
#include "third_party/perfetto/protos/perfetto/trace/trace_packet.pb.h"
#include "third_party/perfetto/protos/perfetto/trace/trace_packet_defaults.pb.h"
#include "third_party/perfetto/protos/perfetto/trace/track_event/chrome_process_descriptor.gen.h"
#include "third_party/perfetto/protos/perfetto/trace/track_event/chrome_process_descriptor.pb.h"
#include "third_party/perfetto/protos/perfetto/trace/track_event/process_descriptor.gen.h"
#include "third_party/perfetto/protos/perfetto/trace/track_event/process_descriptor.pb.h"
#include "third_party/perfetto/protos/perfetto/trace/track_event/track_descriptor.gen.h"
#include "third_party/perfetto/protos/perfetto/trace/track_event/track_descriptor.pb.h"

namespace tracing {
namespace {

class HeapProfilingDataSourceTest : public testing::Test {
 public:
  void SetUp() override { HeapProfilingDataSource::Register(); }

  void WaitForEvents() {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, run_loop.QuitClosure(), base::Milliseconds(150));
    run_loop.Run();
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  base::test::TracingEnvironment tracing_environment_;
};

TEST_F(HeapProfilingDataSourceTest, EmitSamples) {
  // 1. Start tracing.
  perfetto::TraceConfig trace_config;
  trace_config.add_buffers()->set_size_kb(1024);
  trace_config.mutable_incremental_state_config()->set_clear_period_ms(100);
  auto* ds_cfg = trace_config.add_data_sources()->mutable_config();
  ds_cfg->set_name(kNativeHeapProfilerSourceName);

  perfetto::protos::gen::ChromiumSamplingHeapProfilerConfig config;
  // Set sampling interval to 1 byte to ensure our allocation is sampled.
  config.set_sampling_interval_bytes(1);
  config.set_sampling_interval_ms(100);
  ds_cfg->set_chromium_sampling_heap_profiler_raw(config.SerializeAsString());

  const uint64_t before_ns =
      TRACE_TIME_TICKS_NOW().since_origin().InNanoseconds();

  auto tracing_session =
      perfetto::Tracing::NewTrace(perfetto::kInProcessBackend);
  tracing_session->Setup(trace_config);
  tracing_session->StartBlocking();

  // 2. Manually trigger an allocation sample via PoissonAllocationSampler.
  // We need to suppress randomness to make sure it samples.
  base::PoissonAllocationSampler::ScopedSuppressRandomnessForTesting
      suppress_randomness;

  base::allocator::dispatcher::AllocationNotificationData alloc_data(
      reinterpret_cast<void*>(0x1234), 1024, "test_type",
      base::allocator::dispatcher::AllocationSubsystem::kPartitionAllocator);
  base::PoissonAllocationSampler::Get()->OnAllocation(alloc_data);

  // 3. Wait for the dump interval.
  WaitForEvents();

  // Trigger another allocation after the first dump and clear.
  base::allocator::dispatcher::AllocationNotificationData alloc_data2(
      reinterpret_cast<void*>(0x5678), 2048, "test_type2",
      base::allocator::dispatcher::AllocationSubsystem::kPartitionAllocator);
  base::PoissonAllocationSampler::Get()->OnAllocation(alloc_data2);

  // Wait for the second dump interval.
  WaitForEvents();

  // 4. Stop tracing and read.
  base::TrackEvent::Flush();
  base::RunLoop wait_for_stop;
  tracing_session->SetOnStopCallback(
      [&wait_for_stop] { wait_for_stop.Quit(); });
  tracing_session->Stop();
  wait_for_stop.Run();

  const uint64_t after_ns =
      TRACE_TIME_TICKS_NOW().since_origin().InNanoseconds();

  std::vector<char> serialized_data = tracing_session->ReadTraceBlocking();
  perfetto::protos::Trace trace;
  EXPECT_TRUE(
      trace.ParseFromArray(serialized_data.data(), serialized_data.size()));

  const auto process_track = perfetto::ProcessTrack::Current();
  int heap_samples_count = 0;
  int cleared_packets_count = 0;
  int track_descriptor_count = 0;
  bool awaiting_cleared_packet = false;
  for (const auto& packet : trace.packet()) {
    if (packet.has_track_descriptor()) {
      EXPECT_FALSE(awaiting_cleared_packet);
      const auto& desc = packet.track_descriptor();
      EXPECT_EQ(desc.uuid(), process_track.uuid);
      ASSERT_TRUE(desc.has_process());
      EXPECT_EQ(desc.process().pid(), static_cast<int32_t>(process_track.pid));
      track_descriptor_count++;
      awaiting_cleared_packet = true;
    }
    if (packet.sequence_flags() &
        perfetto::protos::TracePacket::SEQ_INCREMENTAL_STATE_CLEARED) {
      EXPECT_TRUE(awaiting_cleared_packet);
      ASSERT_TRUE(packet.has_trace_packet_defaults());
      EXPECT_EQ(packet.trace_packet_defaults().timestamp_clock_id(),
                static_cast<uint32_t>(base::tracing::kTraceClockId));
      awaiting_cleared_packet = false;
      cleared_packets_count++;
    }
    if (packet.has_stack_sample()) {
      EXPECT_GT(track_descriptor_count, 0);
      EXPECT_GE(packet.timestamp(), before_ns);
      EXPECT_LE(packet.timestamp(), after_ns);
      heap_samples_count++;
      const auto& sample = packet.stack_sample();
      EXPECT_TRUE(sample.has_callstack_iid());
      // Object count and object size follower weights.
      ASSERT_EQ(sample.follower_weights_size(), 2);
      uint64_t object_size = sample.follower_weights(1);
      EXPECT_TRUE(object_size == 1024u || object_size == 2048u) << object_size;
    }
  }
  EXPECT_FALSE(awaiting_cleared_packet);
  EXPECT_GE(heap_samples_count, 2);
  EXPECT_GE(cleared_packets_count, 2);
  EXPECT_EQ(track_descriptor_count, cleared_packets_count);

  // Cleanup.
  base::allocator::dispatcher::FreeNotificationData free_data(
      reinterpret_cast<void*>(0x1234),
      base::allocator::dispatcher::AllocationSubsystem::kPartitionAllocator);
  base::PoissonAllocationSampler::Get()->OnFree(free_data);
  base::allocator::dispatcher::FreeNotificationData free_data2(
      reinterpret_cast<void*>(0x5678),
      base::allocator::dispatcher::AllocationSubsystem::kPartitionAllocator);
  base::PoissonAllocationSampler::Get()->OnFree(free_data2);
}

TEST_F(HeapProfilingDataSourceTest, MultipleInstances) {
  perfetto::TraceConfig trace_config;
  trace_config.add_buffers()->set_size_kb(1024);
  auto* ds_cfg = trace_config.add_data_sources()->mutable_config();
  ds_cfg->set_name(kNativeHeapProfilerSourceName);

  perfetto::protos::gen::ChromiumSamplingHeapProfilerConfig config;
  config.set_sampling_interval_bytes(1);
  config.set_sampling_interval_ms(100);
  ds_cfg->set_chromium_sampling_heap_profiler_raw(config.SerializeAsString());

  // 1. Start tracing session 1.
  auto tracing_session1 =
      perfetto::Tracing::NewTrace(perfetto::kInProcessBackend);
  tracing_session1->Setup(trace_config);
  tracing_session1->StartBlocking();

  // 2. Trigger first allocation.
  base::PoissonAllocationSampler::ScopedSuppressRandomnessForTesting
      suppress_randomness;

  base::allocator::dispatcher::AllocationNotificationData alloc_data1(
      reinterpret_cast<void*>(0x1234), 1024, "test_type",
      base::allocator::dispatcher::AllocationSubsystem::kPartitionAllocator);
  base::PoissonAllocationSampler::Get()->OnAllocation(alloc_data1);

  // 3. Start tracing session 2 after the first allocation.
  auto tracing_session2 =
      perfetto::Tracing::NewTrace(perfetto::kInProcessBackend);
  tracing_session2->Setup(trace_config);
  tracing_session2->StartBlocking();

  // 4. Trigger second allocation.
  base::allocator::dispatcher::AllocationNotificationData alloc_data2(
      reinterpret_cast<void*>(0x5678), 2048, "test_type2",
      base::allocator::dispatcher::AllocationSubsystem::kPartitionAllocator);
  base::PoissonAllocationSampler::Get()->OnAllocation(alloc_data2);

  // 5. Wait for dump interval.
  WaitForEvents();

  // 6. Stop both sessions.
  base::TrackEvent::Flush();
  base::RunLoop wait_for_stop1;
  tracing_session1->SetOnStopCallback(
      [&wait_for_stop1] { wait_for_stop1.Quit(); });
  tracing_session1->Stop();
  wait_for_stop1.Run();

  base::RunLoop wait_for_stop2;
  tracing_session2->SetOnStopCallback(
      [&wait_for_stop2] { wait_for_stop2.Quit(); });
  tracing_session2->Stop();
  wait_for_stop2.Run();

  // 7. Verify trace 1 contains samples for both allocations.
  std::vector<char> serialized_data1 = tracing_session1->ReadTraceBlocking();
  perfetto::protos::Trace trace1;
  EXPECT_TRUE(
      trace1.ParseFromArray(serialized_data1.data(), serialized_data1.size()));

  int heap_samples_count1 = 0;
  for (const auto& packet : trace1.packet()) {
    if (packet.has_stack_sample()) {
      heap_samples_count1++;
      EXPECT_TRUE(packet.stack_sample().has_callstack_iid());
    }
  }
  EXPECT_GE(heap_samples_count1, 2);

  // 8. Verify trace 2 contains samples only for the second allocation (started
  // after first).
  std::vector<char> serialized_data2 = tracing_session2->ReadTraceBlocking();
  perfetto::protos::Trace trace2;
  EXPECT_TRUE(
      trace2.ParseFromArray(serialized_data2.data(), serialized_data2.size()));

  int heap_samples_count2 = 0;
  for (const auto& packet : trace2.packet()) {
    if (packet.has_stack_sample()) {
      heap_samples_count2++;
      EXPECT_TRUE(packet.stack_sample().has_callstack_iid());
    }
  }
  EXPECT_GE(heap_samples_count2, 1);
  EXPECT_LT(heap_samples_count2, heap_samples_count1);

  // 9. Cleanup.
  base::allocator::dispatcher::FreeNotificationData free_data1(
      reinterpret_cast<void*>(0x1234),
      base::allocator::dispatcher::AllocationSubsystem::kPartitionAllocator);
  base::PoissonAllocationSampler::Get()->OnFree(free_data1);
  base::allocator::dispatcher::FreeNotificationData free_data2(
      reinterpret_cast<void*>(0x5678),
      base::allocator::dispatcher::AllocationSubsystem::kPartitionAllocator);
  base::PoissonAllocationSampler::Get()->OnFree(free_data2);
}

TEST_F(HeapProfilingDataSourceTest, StartOnSetup) {
  base::PoissonAllocationSampler::ScopedSuppressRandomnessForTesting
      suppress_randomness;

  perfetto::TraceConfig trace_config;
  trace_config.set_deferred_start(true);
  trace_config.add_buffers()->set_size_kb(1024);
  auto* ds_cfg = trace_config.add_data_sources()->mutable_config();
  ds_cfg->set_name(kNativeHeapProfilerSourceName);

  perfetto::protos::gen::ChromiumSamplingHeapProfilerConfig config;
  config.set_sampling_interval_bytes(1);
  config.set_sampling_interval_ms(100);
  ds_cfg->set_chromium_sampling_heap_profiler_raw(config.SerializeAsString());

  // 1. Setup tracing session without starting yet.
  auto tracing_session =
      perfetto::Tracing::NewTrace(perfetto::kInProcessBackend);
  tracing_session->Setup(trace_config);
  WaitForEvents();

  // 2. Trigger allocation after Setup but BEFORE StartBlocking.
  base::allocator::dispatcher::AllocationNotificationData alloc_data(
      reinterpret_cast<void*>(0x1234), 1024, "test_type",
      base::allocator::dispatcher::AllocationSubsystem::kPartitionAllocator);
  base::PoissonAllocationSampler::Get()->OnAllocation(alloc_data);

  // 3. Start tracing.
  tracing_session->StartBlocking();

  // 4. Wait for the dump interval.
  WaitForEvents();

  // 5. Stop tracing and read.
  base::TrackEvent::Flush();
  base::RunLoop wait_for_stop;
  tracing_session->SetOnStopCallback(
      [&wait_for_stop] { wait_for_stop.Quit(); });
  tracing_session->Stop();
  wait_for_stop.Run();

  std::vector<char> serialized_data = tracing_session->ReadTraceBlocking();
  perfetto::protos::Trace trace;
  EXPECT_TRUE(
      trace.ParseFromArray(serialized_data.data(), serialized_data.size()));

  int heap_samples_count = 0;
  for (const auto& packet : trace.packet()) {
    if (packet.has_stack_sample()) {
      heap_samples_count++;
      EXPECT_TRUE(packet.stack_sample().has_callstack_iid());
    }
  }
  EXPECT_GE(heap_samples_count, 1);

  // Cleanup.
  base::allocator::dispatcher::FreeNotificationData free_data(
      reinterpret_cast<void*>(0x1234),
      base::allocator::dispatcher::AllocationSubsystem::kPartitionAllocator);
  base::PoissonAllocationSampler::Get()->OnFree(free_data);
}

TEST_F(HeapProfilingDataSourceTest, CloneTraceDumpsReport) {
  perfetto::TraceConfig trace_config;
  trace_config.set_unique_session_name("test_clone_session");
  trace_config.add_buffers()->set_size_kb(1024);
  auto* ds_cfg = trace_config.add_data_sources()->mutable_config();
  ds_cfg->set_name(kNativeHeapProfilerSourceName);

  perfetto::protos::gen::ChromiumSamplingHeapProfilerConfig config;
  config.set_sampling_interval_bytes(1);
  // Set dump_interval_ms to 0 so no periodic dump occurs automatically.
  config.set_sampling_interval_ms(0);
  ds_cfg->set_chromium_sampling_heap_profiler_raw(config.SerializeAsString());

  // 1. Setup and start tracing session.
  auto tracing_session =
      perfetto::Tracing::NewTrace(perfetto::kInProcessBackend);
  tracing_session->Setup(trace_config);
  tracing_session->StartBlocking();

  // 2. Trigger an allocation.
  base::PoissonAllocationSampler::ScopedSuppressRandomnessForTesting
      suppress_randomness;

  base::allocator::dispatcher::AllocationNotificationData alloc_data(
      reinterpret_cast<void*>(0x1234), 1024, "test_type",
      base::allocator::dispatcher::AllocationSubsystem::kPartitionAllocator);
  base::PoissonAllocationSampler::Get()->OnAllocation(alloc_data);

  // 3. Clone the tracing session.
  auto cloned_session =
      perfetto::Tracing::NewTrace(perfetto::kInProcessBackend);
  base::RunLoop clone_run_loop;
  cloned_session->CloneTrace(
      {"test_clone_session"},
      [&clone_run_loop](perfetto::TracingSession::CloneTraceCallbackArgs args) {
        EXPECT_TRUE(args.success);
        clone_run_loop.Quit();
      });
  clone_run_loop.Run();

  // 4. Read the cloned trace and verify it contains heap dump samples.
  std::vector<char> cloned_data = cloned_session->ReadTraceBlocking();
  perfetto::protos::Trace cloned_trace;
  EXPECT_TRUE(
      cloned_trace.ParseFromArray(cloned_data.data(), cloned_data.size()));

  const auto process_track = perfetto::ProcessTrack::Current();
  int track_descriptor_count = 0;
  int heap_samples_count = 0;
  for (const auto& packet : cloned_trace.packet()) {
    if (packet.has_track_descriptor()) {
      EXPECT_EQ(heap_samples_count, 0);
      const auto& desc = packet.track_descriptor();
      EXPECT_EQ(desc.uuid(), process_track.uuid);
      ASSERT_TRUE(desc.has_process());
      EXPECT_EQ(desc.process().pid(), static_cast<int32_t>(process_track.pid));
      track_descriptor_count++;
    }
    if (packet.has_stack_sample()) {
      EXPECT_EQ(track_descriptor_count, 1);
      heap_samples_count++;
      EXPECT_TRUE(packet.stack_sample().has_callstack_iid());
    }
  }
  EXPECT_EQ(track_descriptor_count, 1);
  EXPECT_GE(heap_samples_count, 1);

  // 5. Stop the original session.
  base::RunLoop wait_for_stop;
  tracing_session->SetOnStopCallback(
      [&wait_for_stop] { wait_for_stop.Quit(); });
  tracing_session->Stop();
  wait_for_stop.Run();

  // Cleanup.
  base::allocator::dispatcher::FreeNotificationData free_data(
      reinterpret_cast<void*>(0x1234),
      base::allocator::dispatcher::AllocationSubsystem::kPartitionAllocator);
  base::PoissonAllocationSampler::Get()->OnFree(free_data);
}

TEST_F(HeapProfilingDataSourceTest, EmitsProcessTrackDescriptor) {
  const auto process_track = perfetto::ProcessTrack::Current();
  const int32_t expected_process_type = static_cast<int32_t>(
      perfetto::protos::chrome_enums::pbzero::PROCESS_BROWSER);
  auto process_desc = process_track.Serialize();
  process_desc.mutable_process()->set_process_name("TestBrowser");
  process_desc.mutable_chrome_process()->set_process_type(
      expected_process_type);
  base::TrackEvent::SetTrackDescriptor(process_track, std::move(process_desc));

  perfetto::TraceConfig trace_config;
  trace_config.add_buffers()->set_size_kb(1024);
  auto* ds_cfg = trace_config.add_data_sources()->mutable_config();
  ds_cfg->set_name(kNativeHeapProfilerSourceName);

  perfetto::protos::gen::ChromiumSamplingHeapProfilerConfig config;
  config.set_sampling_interval_bytes(1);
  config.set_sampling_interval_ms(0);
  ds_cfg->set_chromium_sampling_heap_profiler_raw(config.SerializeAsString());

  auto tracing_session =
      perfetto::Tracing::NewTrace(perfetto::kInProcessBackend);
  tracing_session->Setup(trace_config);
  tracing_session->StartBlocking();

  base::PoissonAllocationSampler::ScopedSuppressRandomnessForTesting
      suppress_randomness;

  base::allocator::dispatcher::AllocationNotificationData alloc_data1(
      reinterpret_cast<void*>(0x1234), 1024, "test_type",
      base::allocator::dispatcher::AllocationSubsystem::kPartitionAllocator);
  base::PoissonAllocationSampler::Get()->OnAllocation(alloc_data1);
  base::allocator::dispatcher::AllocationNotificationData alloc_data2(
      reinterpret_cast<void*>(0x5678), 2048, "test_type2",
      base::allocator::dispatcher::AllocationSubsystem::kPartitionAllocator);
  base::PoissonAllocationSampler::Get()->OnAllocation(alloc_data2);

  // Flush twice within the same incremental-state generation to verify the
  // process track descriptor is emitted only once.
  ASSERT_TRUE(tracing_session->FlushBlocking());
  ASSERT_TRUE(tracing_session->FlushBlocking());

  base::RunLoop wait_for_stop;
  tracing_session->SetOnStopCallback(
      [&wait_for_stop] { wait_for_stop.Quit(); });
  tracing_session->Stop();
  wait_for_stop.Run();

  std::vector<char> serialized_data = tracing_session->ReadTraceBlocking();
  perfetto::protos::Trace trace;
  ASSERT_TRUE(
      trace.ParseFromArray(serialized_data.data(), serialized_data.size()));

  int track_descriptor_count = 0;
  int cleared_packets_count = 0;
  int heap_samples_count = 0;
  uint32_t descriptor_seq_id = 0;
  for (const auto& packet : trace.packet()) {
    if (packet.has_track_descriptor()) {
      EXPECT_EQ(cleared_packets_count, 0);
      EXPECT_EQ(heap_samples_count, 0);
      const auto& desc = packet.track_descriptor();
      EXPECT_EQ(desc.uuid(), process_track.uuid);
      ASSERT_TRUE(desc.has_process());
      EXPECT_EQ(desc.process().pid(), static_cast<int32_t>(process_track.pid));
      EXPECT_EQ(desc.process().process_name(), "TestBrowser");
      ASSERT_TRUE(desc.has_chrome_process());
      EXPECT_EQ(desc.chrome_process().process_type(), expected_process_type);
      descriptor_seq_id = packet.trusted_packet_sequence_id();
      track_descriptor_count++;
    }
    if (packet.sequence_flags() &
        perfetto::protos::TracePacket::SEQ_INCREMENTAL_STATE_CLEARED) {
      EXPECT_EQ(track_descriptor_count, 1);
      EXPECT_EQ(packet.trusted_packet_sequence_id(), descriptor_seq_id);
      cleared_packets_count++;
    }
    if (packet.has_stack_sample()) {
      EXPECT_EQ(track_descriptor_count, 1);
      EXPECT_EQ(packet.trusted_packet_sequence_id(), descriptor_seq_id);
      heap_samples_count++;
    }
  }
  EXPECT_EQ(track_descriptor_count, 1);
  EXPECT_EQ(cleared_packets_count, 1);
  EXPECT_GE(heap_samples_count, 4);

  // Cleanup.
  base::allocator::dispatcher::FreeNotificationData free_data1(
      reinterpret_cast<void*>(0x1234),
      base::allocator::dispatcher::AllocationSubsystem::kPartitionAllocator);
  base::PoissonAllocationSampler::Get()->OnFree(free_data1);
  base::allocator::dispatcher::FreeNotificationData free_data2(
      reinterpret_cast<void*>(0x5678),
      base::allocator::dispatcher::AllocationSubsystem::kPartitionAllocator);
  base::PoissonAllocationSampler::Get()->OnFree(free_data2);
}

// An unusual size, to tell the test allocation's samples apart from samples of
// real allocations.
constexpr size_t kTestAllocationSize = 1048573;

perfetto::TraceConfig GetConfigWithoutPeriodicDumps() {
  perfetto::TraceConfig trace_config;
  trace_config.add_buffers()->set_size_kb(1024);
  auto* ds_cfg = trace_config.add_data_sources()->mutable_config();
  ds_cfg->set_name(kNativeHeapProfilerSourceName);
  perfetto::protos::gen::ChromiumSamplingHeapProfilerConfig config;
  config.set_sampling_interval_bytes(1);
  config.set_sampling_interval_ms(0);
  ds_cfg->set_chromium_sampling_heap_profiler_raw(config.SerializeAsString());
  return trace_config;
}

// Returns how many times the test allocation was emitted, i.e. the number of
// heap dumps that include it.
int CountTestAllocationSamples(perfetto::TracingSession& session) {
  std::vector<char> serialized_data = session.ReadTraceBlocking();
  perfetto::protos::Trace trace;
  EXPECT_TRUE(
      trace.ParseFromArray(serialized_data.data(), serialized_data.size()));
  int count = 0;
  for (const auto& packet : trace.packet()) {
    if (packet.has_stack_sample() &&
        packet.stack_sample().follower_weights_size() == 2 &&
        packet.stack_sample().follower_weights(1) == kTestAllocationSize) {
      count++;
    }
  }
  return count;
}

void AllocateTestAllocation() {
  base::allocator::dispatcher::AllocationNotificationData alloc_data(
      reinterpret_cast<void*>(0x1234), kTestAllocationSize, "test_type",
      base::allocator::dispatcher::AllocationSubsystem::kPartitionAllocator);
  base::PoissonAllocationSampler::Get()->OnAllocation(alloc_data);
}

void FreeTestAllocation() {
  base::allocator::dispatcher::FreeNotificationData free_data(
      reinterpret_cast<void*>(0x1234),
      base::allocator::dispatcher::AllocationSubsystem::kPartitionAllocator);
  base::PoissonAllocationSampler::Get()->OnFree(free_data);
}

TEST_F(HeapProfilingDataSourceTest, EmitsSamplesOnStop) {
  base::PoissonAllocationSampler::ScopedSuppressRandomnessForTesting
      suppress_randomness;

  auto tracing_session =
      perfetto::Tracing::NewTrace(perfetto::kInProcessBackend);
  tracing_session->Setup(GetConfigWithoutPeriodicDumps());
  tracing_session->StartBlocking();

  AllocateTestAllocation();

  // Stopping without flushing first emits the samples once.
  base::RunLoop wait_for_stop;
  tracing_session->SetOnStopCallback(
      [&wait_for_stop] { wait_for_stop.Quit(); });
  tracing_session->Stop();
  wait_for_stop.Run();

  EXPECT_EQ(CountTestAllocationSamples(*tracing_session), 1);

  FreeTestAllocation();
}

class HeapProfilingDataSourceMockTimeTest : public testing::Test {
 public:
  void SetUp() override { HeapProfilingDataSource::Register(); }

 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::test::TracingEnvironment tracing_environment_;
};

TEST_F(HeapProfilingDataSourceMockTimeTest, EmitsSamplesOnceOnDurationExpiry) {
  base::PoissonAllocationSampler::ScopedSuppressRandomnessForTesting
      suppress_randomness;

  // On duration expiry, the service flushes data sources before stopping them.
  perfetto::TraceConfig trace_config = GetConfigWithoutPeriodicDumps();
  trace_config.set_duration_ms(200);
  auto tracing_session =
      perfetto::Tracing::NewTrace(perfetto::kInProcessBackend);
  tracing_session->Setup(trace_config);
  base::RunLoop wait_for_stop;
  tracing_session->SetOnStopCallback(
      [&wait_for_stop] { wait_for_stop.Quit(); });
  tracing_session->StartBlocking();

  AllocateTestAllocation();
  task_environment_.FastForwardBy(base::Milliseconds(200));
  wait_for_stop.Run();

  // The samples are emitted on stop, but not for the flush before stopping.
  EXPECT_EQ(CountTestAllocationSamples(*tracing_session), 1);

  FreeTestAllocation();
}

}  // namespace
}  // namespace tracing
