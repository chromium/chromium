// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/public/tracing/traced_dispatch.h"

#import <dispatch/dispatch.h>

#import <atomic>
#import <memory>
#import <string>
#import <string_view>
#import <vector>

#import "base/containers/span.h"
#import "base/location.h"
#import "base/memory/ref_counted.h"
#import "base/memory/scoped_refptr.h"
#import "base/run_loop.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/task_environment.h"
#import "base/test/tracing/test_trace_processor.h"
#import "base/test/tracing/trace_test_utils.h"
#import "ios/chrome/browser/shared/public/tracing/traced_dispatch_unittest_swift.h"
#import "services/tracing/perfetto/privacy_filtering_check.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/perfetto/include/perfetto/protozero/proto_decoder.h"
#import "third_party/perfetto/include/perfetto/protozero/scattered_heap_buffer.h"
#import "third_party/perfetto/include/perfetto/tracing/tracing.h"
#import "third_party/perfetto/protos/perfetto/config/trace_config.gen.h"
#import "third_party/perfetto/protos/perfetto/trace/trace.pbzero.h"
#import "third_party/perfetto/protos/perfetto/trace/trace_packet.pbzero.h"

namespace {

constexpr char kTestSerialQueueLabel[] = "org.chromium.tracing.test_serial";
NSString* const kSwiftQueueLabel = @"org.chromium.tracing.test_swift";
NSString* const kSwiftSyncQueueLabel = @"org.chromium.tracing.test_swift_sync";
NSString* const kSwiftMainBgQueueLabel = @"org.chromium.tracing.test_main_bg";
constexpr int64_t kWaitTimeoutNs = 5 * NSEC_PER_SEC;

// Thread-safe ref-counted atomic counter shared between the test thread and
// asynchronous GCD blocks without risking stack UAF if a wait times out.
struct SharedAtomicInt : public base::RefCountedThreadSafe<SharedAtomicInt> {
  std::atomic<int> value{0};

 private:
  friend class base::RefCountedThreadSafe<SharedAtomicInt>;
  ~SharedAtomicInt() = default;
};

dispatch_time_t WaitTimeout() {
  return dispatch_time(DISPATCH_TIME_NOW, kWaitTimeoutNs);
}

void WaitAndDrainQueue(dispatch_semaphore_t done, dispatch_queue_t queue) {
  ASSERT_EQ(dispatch_semaphore_wait(done, WaitTimeout()), 0);
  // Drain `queue` so `RunTracedBlock` exits its `TRACE_EVENT` scope before
  // stopping the trace.
  dispatch_sync(queue, ^{
                });
}

NSString* RunTracedMainPrimitives() {
  base::RunLoop run_loop;
  __block NSString* error = nil;
  base::RepeatingClosure quit = run_loop.QuitClosure();
  [TracedDispatchUnittestHelper
      runTracedMainPrimitivesWithQueueLabel:kSwiftMainBgQueueLabel
                                 completion:^(NSString* result) {
                                   error = result;
                                   quit.Run();
                                 }];
  run_loop.Run();
  return error;
}

std::unique_ptr<perfetto::TracingSession> StartTracingSession(
    std::string_view categories = "-*,toplevel,toplevel.flow",
    bool privacy_filtering = false) {
  perfetto::TraceConfig config =
      base::test::DefaultTraceConfig(categories, privacy_filtering);
  if (privacy_filtering) {
    auto* builtin = config.mutable_builtin_data_sources();
    builtin->set_disable_trace_config(true);
    builtin->set_disable_system_info(true);
    builtin->set_disable_service_events(true);
  }
  auto session = perfetto::Tracing::NewTrace(perfetto::kInProcessBackend);
  session->Setup(config);
  session->StartBlocking();
  return session;
}

void StopAndReadTrace(std::unique_ptr<perfetto::TracingSession> session,
                      std::vector<char>& trace_data) {
  ASSERT_TRUE(session->FlushBlocking());
  session->StopBlocking();
  trace_data = session->ReadTraceBlocking();
  ASSERT_FALSE(trace_data.empty());
}

void StopAndParseTrace(std::unique_ptr<perfetto::TracingSession> session,
                       base::test::TestTraceProcessorImpl& ttp) {
  std::vector<char> trace_data;
  ASSERT_NO_FATAL_FAILURE(StopAndReadTrace(std::move(session), trace_data));
  ASSERT_TRUE(ttp.ParseTrace(trace_data).ok());
}

// Extracts the raw `track_event` and `interned_data` submessages from each
// `TracePacket` without modifying their contents, excluding Perfetto service
// envelope fields (`trusted_uid`, `trusted_pid`) and `TrackDescriptor`
// (`thread_name`) that are stripped by `ConsumerHost` in production.
std::string ExtractTrackEventAndInternedPackets(
    base::span<const char> trace_data) {
  perfetto::protos::pbzero::Trace::Decoder trace(
      reinterpret_cast<const uint8_t*>(trace_data.data()), trace_data.size());
  protozero::HeapBuffered<perfetto::protos::pbzero::Trace> extracted;
  for (auto it = trace.packet(); !!it; ++it) {
    perfetto::protos::pbzero::TracePacket::Decoder packet(*it);
    if (!packet.has_track_event() && !packet.has_interned_data()) {
      continue;
    }
    auto* out_packet = extracted->add_packet();
    if (packet.has_track_event()) {
      auto bytes = packet.track_event();
      out_packet->AppendBytes(
          perfetto::protos::pbzero::TracePacket::kTrackEventFieldNumber,
          bytes.data, bytes.size);
    }
    if (packet.has_interned_data()) {
      auto bytes = packet.interned_data();
      out_packet->AppendBytes(
          perfetto::protos::pbzero::TracePacket::kInternedDataFieldNumber,
          bytes.data, bytes.size);
    }
  }
  return extracted.SerializeAsString();
}

// Counts top-level fields inside `track_event` and `interned_data` submessages
// across `trace_proto`, insensitive to protozero's 4-byte length varint padding
// that `RemoveBlockedFields` normalizes to minimal varints.
size_t CountEventAndInternedFields(const std::string& trace_proto) {
  size_t count = 0;
  perfetto::protos::pbzero::Trace::Decoder trace(
      reinterpret_cast<const uint8_t*>(trace_proto.data()), trace_proto.size());
  for (auto it = trace.packet(); !!it; ++it) {
    perfetto::protos::pbzero::TracePacket::Decoder packet(*it);
    if (packet.has_track_event()) {
      auto bytes = packet.track_event();
      protozero::ProtoDecoder decoder(bytes.data, bytes.size);
      for (auto f = decoder.ReadField(); f.valid(); f = decoder.ReadField()) {
        ++count;
      }
    }
    if (packet.has_interned_data()) {
      auto bytes = packet.interned_data();
      protozero::ProtoDecoder decoder(bytes.data, bytes.size);
      for (auto f = decoder.ReadField(); f.valid(); f = decoder.ReadField()) {
        ++count;
      }
    }
  }
  return count;
}

int QueryInt(base::test::TestTraceProcessorImpl& ttp,
             const std::string& query) {
  auto result = ttp.ExecuteQuery(query);
  EXPECT_TRUE(result.ok()) << result.error();
  if (!result.ok() || result.result().size() < 2u ||
      result.result()[1].empty()) {
    return -1;
  }
  int value = -1;
  EXPECT_TRUE(base::StringToInt(result.result()[1][0], &value));
  return value;
}

}  // namespace

class TracedDispatchTest : public PlatformTest {
 protected:
  base::test::TaskEnvironment task_environment_;
  base::test::TracingEnvironment tracing_environment_;
};

using TracedDispatchPreInitTest = PlatformTest;

// Tests that ObjC++ and Swift wrappers execute cleanly before Perfetto is
// initialized (for example, pre-message-loop startup).
TEST_F(TracedDispatchPreInitTest, WrappersExecuteBeforePerfettoInitialization) {
  ASSERT_FALSE(perfetto::Tracing::IsInitialized());

  dispatch_queue_t queue =
      dispatch_queue_create(kTestSerialQueueLabel, DISPATCH_QUEUE_SERIAL);
  dispatch_semaphore_t after_done = dispatch_semaphore_create(0);
  auto ran_count = base::MakeRefCounted<SharedAtomicInt>();

  TracedDispatchSync(FROM_HERE, queue, ^{
    ran_count->value.fetch_add(1, std::memory_order_relaxed);
  });
  TracedDispatchAsync(FROM_HERE, queue, ^{
    ran_count->value.fetch_add(1, std::memory_order_relaxed);
  });
  TracedDispatchAfter(FROM_HERE, DISPATCH_TIME_NOW, queue, ^{
    ran_count->value.fetch_add(1, std::memory_order_relaxed);
    dispatch_semaphore_signal(after_done);
  });

  ASSERT_NO_FATAL_FAILURE(WaitAndDrainQueue(after_done, queue));
  EXPECT_EQ(ran_count->value.load(std::memory_order_relaxed), 3);

  NSString* sync_error = [TracedDispatchUnittestHelper
      runTracedSyncVariantsWithQueueLabel:kSwiftQueueLabel
                            expectedValue:42];
  ASSERT_EQ(sync_error, nil) << base::SysNSStringToUTF8(sync_error);

  NSString* primitives_error = [TracedDispatchUnittestHelper
      runAllTracedPrimitivesWithQueueLabel:kSwiftQueueLabel];
  ASSERT_EQ(primitives_error, nil) << base::SysNSStringToUTF8(primitives_error);
}

// Tests that `TracedDispatchAsync` records a `"RunGCDTask"` slice linked via
// `perfetto::Flow` from `"PostGCDTask"`, attaching source location (file,
// function, line) and queue label metadata only on `"RunGCDTask"`.
TEST_F(TracedDispatchTest, DispatchAsyncEmitsSliceFlowAndMetadata) {
  auto session = StartTracingSession();

  dispatch_queue_t queue =
      dispatch_queue_create(kTestSerialQueueLabel, DISPATCH_QUEUE_SERIAL);
  dispatch_semaphore_t done = dispatch_semaphore_create(0);
  auto ran = base::MakeRefCounted<SharedAtomicInt>();

  TracedDispatchAsync(FROM_HERE, queue, ^{
    ran->value.store(1, std::memory_order_relaxed);
    dispatch_semaphore_signal(done);
  });

  ASSERT_NO_FATAL_FAILURE(WaitAndDrainQueue(done, queue));
  EXPECT_EQ(ran->value.load(std::memory_order_relaxed), 1);

  base::test::TestTraceProcessorImpl ttp;
  ASSERT_NO_FATAL_FAILURE(StopAndParseTrace(std::move(session), ttp));

  EXPECT_EQ(
      QueryInt(
          ttp,
          "SELECT count(*) FROM slice "
          "WHERE name = 'RunGCDTask' "
          "AND category = 'toplevel' "
          "AND EXTRACT_ARG(arg_set_id, 'debug.queue_label') = "
          "'org.chromium.tracing.test_serial' "
          "AND EXTRACT_ARG(arg_set_id, 'task.posted_from.file_name') LIKE "
          "'%traced_dispatch_unittest.mm' "
          "AND EXTRACT_ARG(arg_set_id, 'task.posted_from.function_name') LIKE "
          "'%TestBody%' "
          "AND EXTRACT_ARG(arg_set_id, 'task.posted_from.line_number') > 0"),
      1);

  EXPECT_EQ(
      QueryInt(ttp, "SELECT count(*) FROM flow "
                    "JOIN slice AS s_out ON flow.slice_out = s_out.id "
                    "JOIN slice AS s_in ON flow.slice_in = s_in.id "
                    "WHERE s_out.name = 'PostGCDTask' "
                    "AND s_in.name = 'RunGCDTask' "
                    "AND EXTRACT_ARG(s_in.arg_set_id, 'debug.queue_label') = "
                    "'org.chromium.tracing.test_serial'"),
      1);

  // `PostGCDTask` should not duplicate `task.posted_from` or `queue_label`.
  EXPECT_EQ(
      QueryInt(ttp,
               "SELECT count(*) FROM slice "
               "WHERE name = 'PostGCDTask' "
               "AND (EXTRACT_ARG(arg_set_id, 'task.posted_from.file_name') "
               "IS NOT NULL OR EXTRACT_ARG(arg_set_id, 'debug.queue_label') "
               "IS NOT NULL)"),
      0);
}

// Tests that when `"toplevel"` is enabled without `"toplevel.flow"`,
// `"RunGCDTask"` is still emitted and no `"PostGCDTask"` or flow is recorded.
TEST_F(TracedDispatchTest, ToplevelWithoutFlowCategoryOmitsFlows) {
  auto session = StartTracingSession("-*,toplevel");

  dispatch_queue_t queue =
      dispatch_queue_create(kTestSerialQueueLabel, DISPATCH_QUEUE_SERIAL);
  dispatch_semaphore_t done = dispatch_semaphore_create(0);

  TracedDispatchAsync(FROM_HERE, queue, ^{
    dispatch_semaphore_signal(done);
  });

  ASSERT_NO_FATAL_FAILURE(WaitAndDrainQueue(done, queue));

  base::test::TestTraceProcessorImpl ttp;
  ASSERT_NO_FATAL_FAILURE(StopAndParseTrace(std::move(session), ttp));

  EXPECT_EQ(QueryInt(ttp, "SELECT count(*) FROM slice "
                          "WHERE name = 'RunGCDTask' "
                          "AND EXTRACT_ARG(arg_set_id, 'debug.queue_label') = "
                          "'org.chromium.tracing.test_serial'"),
            1);
  EXPECT_EQ(
      QueryInt(ttp, "SELECT count(*) FROM slice WHERE name = 'PostGCDTask'"),
      0);
  EXPECT_EQ(QueryInt(ttp, "SELECT count(*) FROM flow"), 0);
}

// Tests that `TracedDispatchSync` and `TracedDispatchAfter` execute and record
// `"RunGCDTask"` slices with flow arrows.
TEST_F(TracedDispatchTest, DispatchSyncAndAfterEmitSlicesAndFlows) {
  auto session = StartTracingSession();

  dispatch_queue_t queue =
      dispatch_queue_create(kTestSerialQueueLabel, DISPATCH_QUEUE_SERIAL);
  dispatch_semaphore_t after_done = dispatch_semaphore_create(0);
  auto counter = base::MakeRefCounted<SharedAtomicInt>();

  TracedDispatchSync(FROM_HERE, queue, ^{
    counter->value.fetch_add(1, std::memory_order_relaxed);
  });
  EXPECT_EQ(counter->value.load(std::memory_order_relaxed), 1);

  TracedDispatchAfter(FROM_HERE, DISPATCH_TIME_NOW, queue, ^{
    counter->value.fetch_add(10, std::memory_order_relaxed);
    dispatch_semaphore_signal(after_done);
  });

  ASSERT_NO_FATAL_FAILURE(WaitAndDrainQueue(after_done, queue));
  EXPECT_EQ(counter->value.load(std::memory_order_relaxed), 11);

  base::test::TestTraceProcessorImpl ttp;
  ASSERT_NO_FATAL_FAILURE(StopAndParseTrace(std::move(session), ttp));

  EXPECT_EQ(
      QueryInt(ttp, "SELECT count(*) FROM flow "
                    "JOIN slice AS s_out ON flow.slice_out = s_out.id "
                    "JOIN slice AS s_in ON flow.slice_in = s_in.id "
                    "WHERE s_out.name = 'PostGCDTask' "
                    "AND s_in.name = 'RunGCDTask' "
                    "AND EXTRACT_ARG(s_in.arg_set_id, 'debug.queue_label') = "
                    "'org.chromium.tracing.test_serial'"),
      2);
}

// Tests that an anonymous queue (NULL label) records `"RunGCDTask"` without a
// `queue_label` debug annotation.
TEST_F(TracedDispatchTest, AnonymousQueueOmitsQueueLabel) {
  auto session = StartTracingSession();

  dispatch_queue_t queue =
      dispatch_queue_create(/*label=*/nullptr, DISPATCH_QUEUE_SERIAL);
  dispatch_semaphore_t done = dispatch_semaphore_create(0);

  TracedDispatchAsync(FROM_HERE, queue, ^{
    dispatch_semaphore_signal(done);
  });

  ASSERT_NO_FATAL_FAILURE(WaitAndDrainQueue(done, queue));

  base::test::TestTraceProcessorImpl ttp;
  ASSERT_NO_FATAL_FAILURE(StopAndParseTrace(std::move(session), ttp));

  EXPECT_EQ(
      QueryInt(ttp,
               "SELECT count(*) FROM slice "
               "WHERE name = 'RunGCDTask' "
               "AND EXTRACT_ARG(arg_set_id, 'debug.queue_label') IS NULL "
               "AND EXTRACT_ARG(arg_set_id, 'task.posted_from.file_name') LIKE "
               "'%traced_dispatch_unittest.mm'"),
      1);
}

// Tests that a block wrapped while tracing is active still runs cleanly if the
// tracing session stops before the block executes.
TEST_F(TracedDispatchTest, TracingStoppedMidFlightStillRunsBlock) {
  auto session = StartTracingSession();

  dispatch_queue_t queue =
      dispatch_queue_create(kTestSerialQueueLabel, DISPATCH_QUEUE_SERIAL);
  dispatch_semaphore_t blocked = dispatch_semaphore_create(0);
  dispatch_semaphore_t release = dispatch_semaphore_create(0);
  dispatch_semaphore_t done = dispatch_semaphore_create(0);
  auto ran = base::MakeRefCounted<SharedAtomicInt>();

  // Hold `queue` until tracing has stopped.
  dispatch_async(queue, ^{
    dispatch_semaphore_signal(blocked);
    dispatch_semaphore_wait(release, WaitTimeout());
  });
  ASSERT_EQ(dispatch_semaphore_wait(blocked, WaitTimeout()), 0);

  TracedDispatchAsync(FROM_HERE, queue, ^{
    ran->value.store(1, std::memory_order_relaxed);
    dispatch_semaphore_signal(done);
  });

  ASSERT_TRUE(session->FlushBlocking());
  session->StopBlocking();
  session.reset();

  dispatch_semaphore_signal(release);
  ASSERT_NO_FATAL_FAILURE(WaitAndDrainQueue(done, queue));
  EXPECT_EQ(ran->value.load(std::memory_order_relaxed), 1);
}

// Tests that under privacy filtering, emitted `TrackEvent` / `InternedData`
// packets contain no blocked fields (passing `PrivacyFilteringCheck` unfiltered
// and remaining unchanged by `RemoveBlockedFields`), while `task.posted_from`
// and flow arrows survive and `debug.queue_label` is omitted.
TEST_F(TracedDispatchTest, PrivacyFilteredTracePreservesLocationAndDropsLabel) {
  auto session = StartTracingSession("-*,toplevel,toplevel.flow",
                                     /*privacy_filtering=*/true);

  dispatch_queue_t queue =
      dispatch_queue_create(kTestSerialQueueLabel, DISPATCH_QUEUE_SERIAL);
  dispatch_semaphore_t done = dispatch_semaphore_create(0);
  TracedDispatchAsync(FROM_HERE, queue, ^{
    dispatch_semaphore_signal(done);
  });
  ASSERT_NO_FATAL_FAILURE(WaitAndDrainQueue(done, queue));

  NSString* swift_error = [TracedDispatchUnittestHelper
      runAllTracedPrimitivesWithQueueLabel:kSwiftQueueLabel];
  ASSERT_EQ(swift_error, nil) << base::SysNSStringToUTF8(swift_error);

  std::vector<char> trace_data;
  ASSERT_NO_FATAL_FAILURE(StopAndReadTrace(std::move(session), trace_data));

  // Verify the unfiltered `TrackEvent` and `InternedData` packets emitted by
  // `traced_dispatch` contain no blocked fields (checked both via
  // `CheckProtoForUnexpectedFields` and by verifying `RemoveBlockedFields`
  // drops zero fields, which also enforces this in non-`DCHECK` builds).
  std::string raw_event_packets =
      ExtractTrackEventAndInternedPackets(trace_data);
  ASSERT_FALSE(raw_event_packets.empty());
  tracing::PrivacyFilteringCheck check;
  check.CheckProtoForUnexpectedFields(raw_event_packets);
  EXPECT_GT(check.stats().track_event, 0u);
  EXPECT_TRUE(check.stats().has_interned_source_locations);

  std::string filtered_event_packets = raw_event_packets;
  tracing::PrivacyFilteringCheck::RemoveBlockedFields(filtered_event_packets);
  EXPECT_EQ(CountEventAndInternedFields(filtered_event_packets),
            CountEventAndInternedFields(raw_event_packets));

  // Run Chromium's full field-trace privacy filter on the complete trace and
  // confirm `RunGCDTask` slices, `task.posted_from` source locations, and flow
  // arrows survive while `debug.queue_label` is absent.
  std::string filtered_trace(trace_data.begin(), trace_data.end());
  tracing::PrivacyFilteringCheck::RemoveBlockedFields(filtered_trace);

  base::test::TestTraceProcessorImpl filtered_ttp;
  ASSERT_TRUE(filtered_ttp
                  .ParseTrace(std::vector<char>(filtered_trace.begin(),
                                                filtered_trace.end()))
                  .ok());

  EXPECT_EQ(
      QueryInt(filtered_ttp,
               "SELECT count(*) FROM slice "
               "WHERE name = 'RunGCDTask' "
               "AND EXTRACT_ARG(arg_set_id, 'task.posted_from.file_name') LIKE "
               "'%traced_dispatch_unittest.mm'"),
      1);
  EXPECT_EQ(
      QueryInt(filtered_ttp,
               "SELECT count(*) FROM slice "
               "WHERE name = 'RunGCDTask' "
               "AND EXTRACT_ARG(arg_set_id, 'task.posted_from.file_name') LIKE "
               "'%traced_dispatch_unittest_helper.swift'"),
      7);
  EXPECT_EQ(
      QueryInt(filtered_ttp, "SELECT count(*) FROM flow "
                             "JOIN slice AS s_out ON flow.slice_out = s_out.id "
                             "JOIN slice AS s_in ON flow.slice_in = s_in.id "
                             "WHERE s_out.name = 'PostGCDTask' "
                             "AND s_in.name = 'RunGCDTask'"),
      8);
  EXPECT_EQ(
      QueryInt(filtered_ttp, "SELECT count(*) FROM slice "
                             "WHERE name = 'RunGCDTask' "
                             "AND EXTRACT_ARG(arg_set_id, 'debug.queue_label') "
                             "IS NOT NULL"),
      0);
}

// Tests that all ObjC++ and Swift wrappers execute cleanly when tracing is not
// active.
TEST_F(TracedDispatchTest, WrappersExecuteWhenTracingDisabled) {
  dispatch_queue_t queue =
      dispatch_queue_create(kTestSerialQueueLabel, DISPATCH_QUEUE_SERIAL);
  dispatch_semaphore_t after_done = dispatch_semaphore_create(0);
  auto ran_count = base::MakeRefCounted<SharedAtomicInt>();

  TracedDispatchSync(FROM_HERE, queue, ^{
    ran_count->value.fetch_add(1, std::memory_order_relaxed);
  });
  TracedDispatchAsync(FROM_HERE, queue, ^{
    ran_count->value.fetch_add(1, std::memory_order_relaxed);
  });
  TracedDispatchAfter(FROM_HERE, DISPATCH_TIME_NOW, queue, ^{
    ran_count->value.fetch_add(1, std::memory_order_relaxed);
    dispatch_semaphore_signal(after_done);
  });

  ASSERT_NO_FATAL_FAILURE(WaitAndDrainQueue(after_done, queue));
  EXPECT_EQ(ran_count->value.load(std::memory_order_relaxed), 3);

  NSString* sync_error = [TracedDispatchUnittestHelper
      runTracedSyncVariantsWithQueueLabel:kSwiftQueueLabel
                            expectedValue:42];
  ASSERT_EQ(sync_error, nil) << base::SysNSStringToUTF8(sync_error);

  NSString* primitives_error = [TracedDispatchUnittestHelper
      runAllTracedPrimitivesWithQueueLabel:kSwiftQueueLabel];
  ASSERT_EQ(primitives_error, nil) << base::SysNSStringToUTF8(primitives_error);

  NSString* main_error = RunTracedMainPrimitives();
  ASSERT_EQ(main_error, nil) << base::SysNSStringToUTF8(main_error);
}

// Tests that Swift `DispatchQueue` and `DispatchGroup` tracing extensions
// (including `group:`, `qos:`, `flags: .barrier`, typed/untyped throwing
// `tracedSync`, and `DispatchGroup` wait ordering) record `"RunGCDTask"` slices
// with Swift `#fileID`/`#function`/`#line` source locations and flow arrows.
TEST_F(TracedDispatchTest, SwiftTracedDispatchEmitsSlicesAndFlows) {
  auto session = StartTracingSession();

  NSString* primitives_error = [TracedDispatchUnittestHelper
      runAllTracedPrimitivesWithQueueLabel:kSwiftQueueLabel];
  ASSERT_EQ(primitives_error, nil) << base::SysNSStringToUTF8(primitives_error);

  NSString* sync_error = [TracedDispatchUnittestHelper
      runTracedSyncVariantsWithQueueLabel:kSwiftSyncQueueLabel
                            expectedValue:99];
  ASSERT_EQ(sync_error, nil) << base::SysNSStringToUTF8(sync_error);

  base::test::TestTraceProcessorImpl ttp;
  ASSERT_NO_FATAL_FAILURE(StopAndParseTrace(std::move(session), ttp));

  EXPECT_EQ(
      QueryInt(
          ttp,
          "SELECT count(*) FROM slice "
          "WHERE name = 'RunGCDTask' "
          "AND EXTRACT_ARG(arg_set_id, 'debug.queue_label') = "
          "'org.chromium.tracing.test_swift' "
          "AND EXTRACT_ARG(arg_set_id, 'task.posted_from.file_name') LIKE "
          "'%traced_dispatch_unittest_helper.swift' "
          "AND EXTRACT_ARG(arg_set_id, 'task.posted_from.function_name') LIKE "
          "'%runAllTracedPrimitives%' "
          "AND EXTRACT_ARG(arg_set_id, 'task.posted_from.line_number') > 0"),
      7);

  EXPECT_EQ(
      QueryInt(ttp, "SELECT count(*) FROM flow "
                    "JOIN slice AS s_out ON flow.slice_out = s_out.id "
                    "JOIN slice AS s_in ON flow.slice_in = s_in.id "
                    "WHERE s_out.name = 'PostGCDTask' "
                    "AND s_in.name = 'RunGCDTask' "
                    "AND EXTRACT_ARG(s_in.arg_set_id, 'debug.queue_label') = "
                    "'org.chromium.tracing.test_swift'"),
      7);

  EXPECT_EQ(
      QueryInt(
          ttp,
          "SELECT count(*) FROM slice "
          "WHERE name = 'RunGCDTask' "
          "AND EXTRACT_ARG(arg_set_id, 'debug.queue_label') = "
          "'org.chromium.tracing.test_swift_sync' "
          "AND EXTRACT_ARG(arg_set_id, 'task.posted_from.file_name') LIKE "
          "'%traced_dispatch_unittest_helper.swift' "
          "AND EXTRACT_ARG(arg_set_id, 'task.posted_from.function_name') LIKE "
          "'%runTracedSyncVariants%' "
          "AND EXTRACT_ARG(arg_set_id, 'task.posted_from.line_number') > 0"),
      5);

  EXPECT_EQ(
      QueryInt(ttp, "SELECT count(*) FROM flow "
                    "JOIN slice AS s_out ON flow.slice_out = s_out.id "
                    "JOIN slice AS s_in ON flow.slice_in = s_in.id "
                    "WHERE s_out.name = 'PostGCDTask' "
                    "AND s_in.name = 'RunGCDTask' "
                    "AND EXTRACT_ARG(s_in.arg_set_id, 'debug.queue_label') = "
                    "'org.chromium.tracing.test_swift_sync'"),
      5);
}

// Tests that Swift `@MainActor` helpers (`tracedMainAsync`,
// `tracedMainAsyncAfter`, and throwing/non-throwing `tracedMainSync`) run on
// the main queue and record `"RunGCDTask"` slices with flow arrows.
TEST_F(TracedDispatchTest, SwiftTracedMainHelpersEmitSlicesAndFlows) {
  auto session = StartTracingSession();

  NSString* main_error = RunTracedMainPrimitives();
  ASSERT_EQ(main_error, nil) << base::SysNSStringToUTF8(main_error);

  base::test::TestTraceProcessorImpl ttp;
  ASSERT_NO_FATAL_FAILURE(StopAndParseTrace(std::move(session), ttp));

  EXPECT_EQ(
      QueryInt(ttp,
               "SELECT count(*) FROM slice "
               "WHERE name = 'RunGCDTask' "
               "AND EXTRACT_ARG(arg_set_id, 'debug.queue_label') = "
               "'com.apple.main-thread' "
               "AND EXTRACT_ARG(arg_set_id, 'task.posted_from.file_name') LIKE "
               "'%traced_dispatch_unittest_helper.swift'"),
      4);

  EXPECT_EQ(
      QueryInt(ttp, "SELECT count(*) FROM flow "
                    "JOIN slice AS s_out ON flow.slice_out = s_out.id "
                    "JOIN slice AS s_in ON flow.slice_in = s_in.id "
                    "WHERE s_out.name = 'PostGCDTask' "
                    "AND s_in.name = 'RunGCDTask' "
                    "AND EXTRACT_ARG(s_in.arg_set_id, 'debug.queue_label') = "
                    "'com.apple.main-thread' "
                    "AND EXTRACT_ARG(s_in.arg_set_id, "
                    "'task.posted_from.file_name') LIKE "
                    "'%traced_dispatch_unittest_helper.swift'"),
      4);
}
