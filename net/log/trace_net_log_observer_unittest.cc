// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/log/trace_net_log_observer.h"

#include <memory>
#include <string>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/memory/ptr_util.h"
#include "base/memory/ref_counted.h"
#include "base/memory/ref_counted_memory.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/tracing/test_trace_processor.h"
#include "base/test/tracing/trace_test_utils.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "base/trace_event/trace_buffer.h"
#include "base/trace_event/trace_event.h"
#include "base/trace_event/trace_event_impl.h"
#include "base/trace_event/trace_log.h"
#include "base/values.h"
#include "net/base/net_errors.h"
#include "net/log/net_log.h"
#include "net/log/net_log_event_type.h"
#include "net/log/net_log_source.h"
#include "net/log/net_log_source_type.h"
#include "net/log/net_log_with_source.h"
#include "net/log/test_net_log.h"
#include "net/test/test_with_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using base::trace_event::TraceLog;

namespace net {

namespace {

// TraceLog category for NetLog events.
const char kNetLogTracingCategory[] = "netlog";

struct TraceEntryInfo {
  std::string category;
  std::string track_id;  // Should map 1:1 to a netlog source
  std::string phase;
  std::string name;
  std::string source_type;
};

TraceEntryInfo GetTraceEntryInfoFromValue(const base::DictValue& value) {
  TraceEntryInfo info;
  // See perfetto::trace_processor::json::JsonExporter::ExportSlices() for where
  // these values come from.
  if (const std::string* cat = value.FindString("cat")) {
    info.category = *cat;
  } else {
    ADD_FAILURE() << "Missing 'cat'";
  }
  if (const std::string* track_id = value.FindStringByDottedPath("id2.local")) {
    info.track_id = *track_id;
  } else {
    ADD_FAILURE() << "Missing 'id2.local'";
  }
  if (const std::string* ph = value.FindString("ph")) {
    info.phase = *ph;
  } else {
    ADD_FAILURE() << "Missing 'ph'";
  }
  if (const std::string* name = value.FindString("name")) {
    info.name = *name;
  } else {
    ADD_FAILURE() << "Missing 'name'";
  }
  if (const std::string* type =
          value.FindStringByDottedPath("args.source_type")) {
    info.source_type = *type;
  } else {
    EXPECT_EQ(std::string(1, TRACE_EVENT_PHASE_NESTABLE_ASYNC_END), info.phase);
  }

  return info;
}

void EnableTraceLog(std::string_view category) {
  TraceLog::GetInstance()->SetEnabled(
      base::trace_event::TraceConfig(category, ""));
  // TraceNetLogObserver will receive enabled notification one message loop
  // iteration later.
  base::RunLoop().RunUntilIdle();
}

void DisableTraceLog() {
  TraceLog::GetInstance()->SetDisabled();
  // TraceNetLogObserver will receive disabled notification one message loop
  // iteration later.
  base::RunLoop().RunUntilIdle();
}

void EnableTraceLogWithNetLog() {
  EnableTraceLog(kNetLogTracingCategory);
}

void EnableTraceLogWithoutNetLog() {
  std::string disabled_netlog_category =
      std::string("-") + kNetLogTracingCategory;
  EnableTraceLog(disabled_netlog_category);
}

class TraceNetLogObserverTest : public TestWithTaskEnvironment {
 public:
  TraceNetLogObserverTest() {
    TraceLog* tracelog = TraceLog::GetInstance();
    DCHECK(tracelog);
    DCHECK(!base::TrackEvent::IsEnabled());
    trace_buffer_.SetOutputCallback(json_output_.GetCallback());
    trace_net_log_observer_ = std::make_unique<TraceNetLogObserver>();
  }

  ~TraceNetLogObserverTest() override {
    DCHECK(!base::TrackEvent::IsEnabled());
  }

  void OnTraceDataCollected(
      base::RunLoop* run_loop,
      const scoped_refptr<base::RefCountedString>& events_str,
      bool has_more_events) {
    DCHECK(trace_events_.empty());
    trace_buffer_.Start();
    trace_buffer_.AddFragment(events_str->as_string());
    trace_buffer_.Finish();

    std::optional<base::Value> trace_value;
    trace_value =
        base::JSONReader::Read(json_output_.json_output, base::JSON_PARSE_RFC);

    ASSERT_TRUE(trace_value) << json_output_.json_output;
    ASSERT_TRUE(trace_value->is_list());

    trace_events_ = FilterNetLogTraceEvents(trace_value->GetList());

    if (!has_more_events)
      run_loop->Quit();
  }

  void EndTraceAndFlush() {
    DisableTraceLog();
    base::RunLoop run_loop;
    TraceLog::GetInstance()->Flush(base::BindRepeating(
        &TraceNetLogObserverTest::OnTraceDataCollected, base::Unretained(this),
        base::Unretained(&run_loop)));
    run_loop.Run();
  }

  void set_trace_net_log_observer(
      std::unique_ptr<TraceNetLogObserver> trace_net_log_observer) {
    trace_net_log_observer_ = std::move(trace_net_log_observer);
  }

  static base::ListValue FilterNetLogTraceEvents(
      const base::ListValue& trace_events) {
    base::ListValue filtered_trace_events;

    for (const auto& event : trace_events) {
      if (!event.is_dict()) {
        ADD_FAILURE() << "Unexpected non-dictionary event in trace_events";
        continue;
      }
      const auto& dict = event.GetDict();

      if (const std::string* s = dict.FindString("s");
          s != nullptr && *s == "t") {
        continue;  // Ignore events on thread tracks
      }

      const std::string* category = dict.FindStringByDottedPath("cat");
      if (!category) {
        ADD_FAILURE()
            << "Unexpected item without a category field in trace_events";
        continue;
      }
      if (*category != kNetLogTracingCategory)
        continue;
      filtered_trace_events.Append(event.Clone());
    }
    return filtered_trace_events;
  }

  const base::ListValue& trace_events() const { return trace_events_; }

  void clear_trace_events() {
    trace_events_.clear();
    json_output_.json_output.clear();
  }

  size_t trace_events_size() const { return trace_events_.size(); }

  RecordingNetLogObserver* net_log_observer() { return &net_log_observer_; }

  TraceNetLogObserver* trace_net_log_observer() const {
    return trace_net_log_observer_.get();
  }

 private:
  base::test::TracingEnvironment tracing_environment_;
  base::ListValue trace_events_;
  base::trace_event::TraceResultBuffer trace_buffer_;
  base::trace_event::TraceResultBuffer::SimpleOutput json_output_;
  RecordingNetLogObserver net_log_observer_;
  std::unique_ptr<TraceNetLogObserver> trace_net_log_observer_;
};

TEST_F(TraceNetLogObserverTest, TracingNotEnabled) {
  trace_net_log_observer()->WatchForTraceStart(NetLog::Get());
  NetLog::Get()->AddGlobalEntry(NetLogEventType::REQUEST_ALIVE);

  EndTraceAndFlush();
  trace_net_log_observer()->StopWatchForTraceStart();

  EXPECT_EQ(0u, trace_events_size());
}

TEST_F(TraceNetLogObserverTest, TraceEventCaptured) {
  auto entries = net_log_observer()->GetEntries();
  EXPECT_TRUE(entries.empty());

  trace_net_log_observer()->WatchForTraceStart(NetLog::Get());
  EnableTraceLogWithNetLog();
  NetLogWithSource net_log_with_source =
      NetLogWithSource::Make(NetLog::Get(), net::NetLogSourceType::NONE);
  NetLog::Get()->AddGlobalEntry(NetLogEventType::CANCELLED);
  net_log_with_source.BeginEvent(NetLogEventType::URL_REQUEST_START_JOB);
  net_log_with_source.EndEvent(NetLogEventType::URL_REQUEST_START_JOB);

  entries = net_log_observer()->GetEntries();
  EXPECT_EQ(3u, entries.size());
  EndTraceAndFlush();
  trace_net_log_observer()->StopWatchForTraceStart();

  EXPECT_EQ(3u, trace_events_size());

  const base::Value* item1 = &trace_events()[0];
  ASSERT_TRUE(item1->is_dict());
  TraceEntryInfo actual_item1 = GetTraceEntryInfoFromValue(item1->GetDict());
  EXPECT_EQ(kNetLogTracingCategory, actual_item1.category);
  EXPECT_EQ(std::string(1, TRACE_EVENT_PHASE_NESTABLE_ASYNC_INSTANT),
            actual_item1.phase);
  EXPECT_EQ(NetLogEventTypeToString(NetLogEventType::CANCELLED),
            actual_item1.name);
  EXPECT_EQ(NetLog::SourceTypeToString(entries[0].source.type),
            actual_item1.source_type);

  const base::Value* item2 = &trace_events()[1];
  ASSERT_TRUE(item2->is_dict());
  TraceEntryInfo actual_item2 = GetTraceEntryInfoFromValue(item2->GetDict());
  EXPECT_EQ(kNetLogTracingCategory, actual_item2.category);
  EXPECT_EQ(std::string(1, TRACE_EVENT_PHASE_NESTABLE_ASYNC_BEGIN),
            actual_item2.phase);
  EXPECT_EQ(NetLogEventTypeToString(NetLogEventType::URL_REQUEST_START_JOB),
            actual_item2.name);
  EXPECT_EQ(NetLog::SourceTypeToString(entries[1].source.type),
            actual_item2.source_type);

  const base::Value* item3 = &trace_events()[2];
  ASSERT_TRUE(item3->is_dict());
  TraceEntryInfo actual_item3 = GetTraceEntryInfoFromValue(item3->GetDict());
  EXPECT_EQ(kNetLogTracingCategory, actual_item3.category);
  EXPECT_EQ(std::string(1, TRACE_EVENT_PHASE_NESTABLE_ASYNC_END),
            actual_item3.phase);
  EXPECT_EQ(NetLogEventTypeToString(NetLogEventType::URL_REQUEST_START_JOB),
            actual_item3.name);

  EXPECT_NE(actual_item1.track_id, actual_item2.track_id);
  EXPECT_EQ(actual_item2.track_id, actual_item3.track_id);
}

TEST_F(TraceNetLogObserverTest, EnableAndDisableTracing) {
  trace_net_log_observer()->WatchForTraceStart(NetLog::Get());
  EnableTraceLogWithNetLog();
  NetLog::Get()->AddGlobalEntry(NetLogEventType::CANCELLED);
  EndTraceAndFlush();

  auto entries = net_log_observer()->GetEntries();
  EXPECT_EQ(1u, entries.size());
  EXPECT_EQ(1u, trace_events_size());
  const base::Value* item1 = &trace_events()[0];
  ASSERT_TRUE(item1->is_dict());
  TraceEntryInfo actual_item1 = GetTraceEntryInfoFromValue(item1->GetDict());
  EXPECT_EQ(kNetLogTracingCategory, actual_item1.category);
  EXPECT_EQ(std::string(1, TRACE_EVENT_PHASE_NESTABLE_ASYNC_INSTANT),
            actual_item1.phase);
  EXPECT_EQ(NetLogEventTypeToString(NetLogEventType::CANCELLED),
            actual_item1.name);
  EXPECT_EQ(NetLog::SourceTypeToString(entries[0].source.type),
            actual_item1.source_type);

  clear_trace_events();

  // This entry is emitted while tracing is off.
  NetLog::Get()->AddGlobalEntry(NetLogEventType::REQUEST_ALIVE);

  EnableTraceLogWithNetLog();
  NetLog::Get()->AddGlobalEntry(NetLogEventType::URL_REQUEST_START_JOB);
  EndTraceAndFlush();
  trace_net_log_observer()->StopWatchForTraceStart();

  entries = net_log_observer()->GetEntries();
  EXPECT_EQ(3u, entries.size());
  EXPECT_EQ(1u, trace_events_size());
  const base::Value* item2 = &trace_events()[0];
  ASSERT_TRUE(item2->is_dict());
  TraceEntryInfo actual_item2 = GetTraceEntryInfoFromValue(item2->GetDict());
  EXPECT_EQ(kNetLogTracingCategory, actual_item2.category);
  EXPECT_EQ(std::string(1, TRACE_EVENT_PHASE_NESTABLE_ASYNC_INSTANT),
            actual_item2.phase);
  EXPECT_EQ(NetLogEventTypeToString(NetLogEventType::URL_REQUEST_START_JOB),
            actual_item2.name);
  EXPECT_EQ(NetLog::SourceTypeToString(entries[2].source.type),
            actual_item2.source_type);

  EXPECT_EQ(actual_item1.track_id, actual_item2.track_id);
}

TEST_F(TraceNetLogObserverTest, DestroyObserverWhileTracing) {
  trace_net_log_observer()->WatchForTraceStart(NetLog::Get());
  EnableTraceLogWithNetLog();
  NetLog::Get()->AddGlobalEntry(NetLogEventType::CANCELLED);
  trace_net_log_observer()->StopWatchForTraceStart();
  set_trace_net_log_observer(nullptr);
  NetLog::Get()->AddGlobalEntry(NetLogEventType::REQUEST_ALIVE);

  EndTraceAndFlush();

  auto entries = net_log_observer()->GetEntries();
  EXPECT_EQ(2u, entries.size());
  EXPECT_EQ(1u, trace_events_size());

  const base::Value* item1 = &trace_events()[0];
  ASSERT_TRUE(item1->is_dict());

  TraceEntryInfo actual_item1 = GetTraceEntryInfoFromValue(item1->GetDict());
  EXPECT_EQ(kNetLogTracingCategory, actual_item1.category);
  EXPECT_NE(actual_item1.track_id, "");
  EXPECT_EQ(std::string(1, TRACE_EVENT_PHASE_NESTABLE_ASYNC_INSTANT),
            actual_item1.phase);
  EXPECT_EQ(NetLogEventTypeToString(NetLogEventType::CANCELLED),
            actual_item1.name);
  EXPECT_EQ(NetLog::SourceTypeToString(entries[0].source.type),
            actual_item1.source_type);
}

TEST_F(TraceNetLogObserverTest, DestroyObserverWhileNotTracing) {
  trace_net_log_observer()->WatchForTraceStart(NetLog::Get());
  NetLog::Get()->AddGlobalEntry(NetLogEventType::CANCELLED);
  trace_net_log_observer()->StopWatchForTraceStart();
  set_trace_net_log_observer(nullptr);
  NetLog::Get()->AddGlobalEntry(NetLogEventType::REQUEST_ALIVE);
  NetLog::Get()->AddGlobalEntry(NetLogEventType::URL_REQUEST_START_JOB);

  EndTraceAndFlush();

  auto entries = net_log_observer()->GetEntries();
  EXPECT_EQ(3u, entries.size());
  EXPECT_EQ(0u, trace_events_size());
}

TEST_F(TraceNetLogObserverTest, CreateObserverAfterTracingStarts) {
  set_trace_net_log_observer(nullptr);
  EnableTraceLogWithNetLog();
  set_trace_net_log_observer(std::make_unique<TraceNetLogObserver>());
  trace_net_log_observer()->WatchForTraceStart(NetLog::Get());
  NetLog::Get()->AddGlobalEntry(NetLogEventType::CANCELLED);
  trace_net_log_observer()->StopWatchForTraceStart();
  NetLog::Get()->AddGlobalEntry(NetLogEventType::REQUEST_ALIVE);
  NetLog::Get()->AddGlobalEntry(NetLogEventType::URL_REQUEST_START_JOB);

  EndTraceAndFlush();

  auto entries = net_log_observer()->GetEntries();
  EXPECT_EQ(3u, entries.size());
  EXPECT_EQ(1u, trace_events_size());
}

TEST_F(TraceNetLogObserverTest,
       CreateObserverAfterTracingStartsDisabledCategory) {
  set_trace_net_log_observer(nullptr);

  EnableTraceLogWithoutNetLog();

  set_trace_net_log_observer(std::make_unique<TraceNetLogObserver>());
  trace_net_log_observer()->WatchForTraceStart(NetLog::Get());
  NetLog::Get()->AddGlobalEntry(NetLogEventType::CANCELLED);
  trace_net_log_observer()->StopWatchForTraceStart();
  NetLog::Get()->AddGlobalEntry(NetLogEventType::REQUEST_ALIVE);
  NetLog::Get()->AddGlobalEntry(NetLogEventType::URL_REQUEST_START_JOB);

  EndTraceAndFlush();

  auto entries = net_log_observer()->GetEntries();
  EXPECT_EQ(3u, entries.size());
  EXPECT_EQ(0u, trace_events_size());
}

TEST_F(TraceNetLogObserverTest, EventsWithAndWithoutParameters) {
  trace_net_log_observer()->WatchForTraceStart(NetLog::Get());
  EnableTraceLogWithNetLog();

  NetLog::Get()->AddGlobalEntryWithStringParams(NetLogEventType::CANCELLED,
                                                "foo", "bar");
  NetLog::Get()->AddGlobalEntry(NetLogEventType::REQUEST_ALIVE);

  EndTraceAndFlush();
  trace_net_log_observer()->StopWatchForTraceStart();

  auto entries = net_log_observer()->GetEntries();
  EXPECT_EQ(2u, entries.size());
  EXPECT_EQ(2u, trace_events_size());
  const base::Value* item1 = &trace_events()[0];
  ASSERT_TRUE(item1->is_dict());
  const base::Value* item2 = &trace_events()[1];
  ASSERT_TRUE(item2->is_dict());

  TraceEntryInfo actual_item1 = GetTraceEntryInfoFromValue(item1->GetDict());
  TraceEntryInfo actual_item2 = GetTraceEntryInfoFromValue(item2->GetDict());

  EXPECT_EQ(kNetLogTracingCategory, actual_item1.category);
  EXPECT_EQ(std::string(1, TRACE_EVENT_PHASE_NESTABLE_ASYNC_INSTANT),
            actual_item1.phase);
  EXPECT_EQ(NetLogEventTypeToString(NetLogEventType::CANCELLED),
            actual_item1.name);
  EXPECT_EQ(NetLog::SourceTypeToString(entries[0].source.type),
            actual_item1.source_type);

  EXPECT_EQ(kNetLogTracingCategory, actual_item2.category);
  EXPECT_EQ(std::string(1, TRACE_EVENT_PHASE_NESTABLE_ASYNC_INSTANT),
            actual_item2.phase);
  EXPECT_EQ(NetLogEventTypeToString(NetLogEventType::REQUEST_ALIVE),
            actual_item2.name);
  EXPECT_EQ(NetLog::SourceTypeToString(entries[1].source.type),
            actual_item2.source_type);

  const std::string* item1_params =
      item1->GetDict().FindStringByDottedPath("args.params.foo");
  ASSERT_TRUE(item1_params);
  EXPECT_EQ("bar", *item1_params);
  const std::string* item1_param_source_start_time =
      item1->GetDict().FindStringByDottedPath("args.params.source_start_time");
  EXPECT_NE(item1_param_source_start_time, nullptr);

  // Events emitted by TraceNetLogObserver always have params.
  const base::DictValue* item2_args =
      item2->GetDict().FindDictByDottedPath("args");
  EXPECT_TRUE(item2_args->contains("params"));
  const std::string* item2_param_source_start_time =
      item2->GetDict().FindStringByDottedPath("args.params.source_start_time");
  EXPECT_NE(item2_param_source_start_time, nullptr);

  EXPECT_NE(actual_item1.track_id, actual_item2.track_id);
}

TEST(TraceNetLogObserverCategoryTest, DisabledCategory) {
  base::test::TaskEnvironment task_environment;
  base::test::TracingEnvironment tracing_environment;
  TraceNetLogObserver observer;
  observer.WatchForTraceStart(NetLog::Get());

  EXPECT_FALSE(NetLog::Get()->IsCapturing());

  EnableTraceLogWithoutNetLog();

  EXPECT_FALSE(NetLog::Get()->IsCapturing());
  observer.StopWatchForTraceStart();
  EXPECT_FALSE(NetLog::Get()->IsCapturing());

  DisableTraceLog();
}

TEST(TraceNetLogObserverCategoryTest, EnabledCategory) {
  base::test::TaskEnvironment task_environment;
  base::test::TracingEnvironment tracing_environment;
  TraceNetLogObserver observer;
  observer.WatchForTraceStart(NetLog::Get());

  EXPECT_FALSE(NetLog::Get()->IsCapturing());

  EnableTraceLogWithNetLog();

  EXPECT_TRUE(NetLog::Get()->IsCapturing());
  observer.StopWatchForTraceStart();
  EXPECT_FALSE(NetLog::Get()->IsCapturing());

  DisableTraceLog();
}

#if defined(TEST_TRACE_PROCESSOR_ENABLED)

using QueryRow = std::vector<std::string>;

class ScopedTraceNetLogObserver final {
 public:
  explicit ScopedTraceNetLogObserver(
      TraceNetLogObserver::Options options =
          TraceNetLogObserver::Options::Default(),
      NetLog* net_log = NetLog::Get())
      : observer_(options) {
    observer_.WatchForTraceStart(net_log);
  }
  ~ScopedTraceNetLogObserver() { Stop(); }

  void Stop() {
    if (watching_) {
      observer_.StopWatchForTraceStart();
      watching_ = false;
    }
  }

 private:
  TraceNetLogObserver observer_;
  bool watching_ = true;
};

void StartTraceAndWait(base::test::TestTraceProcessor& ttp,
                       std::string_view category,
                       bool privacy_filtering = false) {
  ttp.StartTrace(category, privacy_filtering);
  ASSERT_TRUE(
      base::test::RunUntil([] { return NetLog::Get()->IsCapturing(); }));
}

class TraceNetLogObserverVerboseTest : public TestWithTaskEnvironment {
 protected:
  base::test::TracingEnvironment tracing_environment_;
};

TEST_F(TraceNetLogObserverVerboseTest,
       SourceDependencyUsesReferencedSourceTrack) {
  ScopedTraceNetLogObserver observer({.verbose = true});
  base::test::TestTraceProcessor ttp;
  StartTraceAndWait(ttp, kNetLogTracingCategory);

  auto job_source =
      NetLogWithSource::Make(NetLog::Get(), NetLogSourceType::HTTP_STREAM_JOB);
  auto req_source =
      NetLogWithSource::Make(NetLog::Get(), NetLogSourceType::URL_REQUEST);
  req_source.AddEventReferencingSource(
      NetLogEventType::HTTP_STREAM_REQUEST_BOUND_TO_JOB, job_source.source());
  job_source.AddEvent(NetLogEventType::HTTP_STREAM_JOB_BOUND_TO_REQUEST);

  ASSERT_TRUE(ttp.StopAndParseTrace().ok());
  observer.Stop();

  auto tracks = ttp.RunQuery(R"(
    SELECT s.name, substr(t.name, 1, instr(t.name, ' ') - 1) AS source_type
    FROM slice s JOIN track t ON s.track_id = t.id
    WHERE s.category = 'netlog'
      AND s.track_id NOT IN (SELECT id FROM thread_track)
      AND s.name IN ('HTTP_STREAM_REQUEST_BOUND_TO_JOB',
                     'HTTP_STREAM_JOB_BOUND_TO_REQUEST')
    ORDER BY s.name, source_type
  )");
  ASSERT_TRUE(tracks.has_value()) << tracks.error();
  EXPECT_THAT(
      *tracks,
      testing::ElementsAre(
          QueryRow{"name", "source_type"},
          QueryRow{"HTTP_STREAM_JOB_BOUND_TO_REQUEST", "HTTP_STREAM_JOB"},
          QueryRow{"HTTP_STREAM_REQUEST_BOUND_TO_JOB", "HTTP_STREAM_JOB"},
          QueryRow{"HTTP_STREAM_REQUEST_BOUND_TO_JOB", "URL_REQUEST"}));

  auto flows = ttp.RunQuery(R"(
    SELECT s_out.track_id != s_in.track_id AS distinct_tracks,
           substr(t_out.name, 1, instr(t_out.name, ' ') - 1) AS out_type,
           substr(t_in.name, 1, instr(t_in.name, ' ') - 1) AS in_type
    FROM flow f
    JOIN slice s_out ON f.slice_out = s_out.id
    JOIN slice s_in ON f.slice_in = s_in.id
    JOIN track t_out ON s_out.track_id = t_out.id
    JOIN track t_in ON s_in.track_id = t_in.id
    WHERE s_out.name = 'HTTP_STREAM_REQUEST_BOUND_TO_JOB'
      AND s_in.name = 'HTTP_STREAM_REQUEST_BOUND_TO_JOB'
      AND s_out.track_id NOT IN (SELECT id FROM thread_track)
  )");
  ASSERT_TRUE(flows.has_value()) << flows.error();
  EXPECT_THAT(*flows, testing::ElementsAre(
                          QueryRow{"distinct_tracks", "out_type", "in_type"},
                          QueryRow{"1", "HTTP_STREAM_JOB", "URL_REQUEST"}));
}

TEST_F(TraceNetLogObserverVerboseTest,
       SourceDependencyHighBitIdAndInvalidType) {
  ScopedTraceNetLogObserver observer({.verbose = true});
  base::test::TestTraceProcessor ttp;
  StartTraceAndWait(ttp, kNetLogTracingCategory);

  const NetLogSource dep_source(NetLogSourceType::SOCKET, 0x80000101u);
  const NetLogSource req_source(NetLogSourceType::URL_REQUEST, 0x80000102u);
  NetLog::Get()->AddEntry(NetLogEventType::SOCKET_ALIVE, dep_source,
                          NetLogEventPhase::BEGIN);
  NetLog::Get()->AddEntry(NetLogEventType::HTTP_STREAM_REQUEST_BOUND_TO_JOB,
                          req_source, NetLogEventPhase::NONE,
                          [&] { return dep_source.ToEventParameters(); });
  NetLog::Get()->AddEntry(NetLogEventType::SOCKET_ALIVE, dep_source,
                          NetLogEventPhase::END);

  for (int invalid_type : {-1, static_cast<int>(NetLogSourceType::COUNT)}) {
    NetLog::Get()->AddEntry(
        NetLogEventType::HTTP_STREAM_REQUEST_BOUND_TO_JOB, req_source,
        NetLogEventPhase::NONE, [&] {
          return base::DictValue().Set(
              "source_dependency",
              base::DictValue().Set("id", 42).Set("type", invalid_type));
        });
  }

  ASSERT_TRUE(ttp.StopAndParseTrace().ok());
  observer.Stop();

  // High-bit dependency anchor lands on SOCKET_ALIVE's track and flows to
  // URL_REQUEST; invalid types emit no extra anchor events or tracks.
  auto flows = ttp.RunQuery(R"(
    SELECT s_out.track_id = s_sock.track_id AS matches_dep,
           s_out.track_id != s_in.track_id AS distinct_tracks
    FROM flow f
    JOIN slice s_out ON f.slice_out = s_out.id
    JOIN slice s_in ON f.slice_in = s_in.id
    JOIN slice s_sock
      ON s_sock.name = 'SOCKET_ALIVE'
     AND s_sock.track_id NOT IN (SELECT id FROM thread_track)
    WHERE s_out.name = 'HTTP_STREAM_REQUEST_BOUND_TO_JOB'
      AND s_in.name = 'HTTP_STREAM_REQUEST_BOUND_TO_JOB'
      AND s_out.track_id NOT IN (SELECT id FROM thread_track)
  )");
  ASSERT_TRUE(flows.has_value()) << flows.error();
  EXPECT_THAT(*flows,
              testing::ElementsAre(QueryRow{"matches_dep", "distinct_tracks"},
                                   QueryRow{"1", "1"}));

  auto slices = ttp.RunQuery(R"(
    SELECT COUNT(*) AS slice_count, COUNT(DISTINCT track_id) AS track_count
    FROM slice
    WHERE category = 'netlog'
      AND track_id NOT IN (SELECT id FROM thread_track)
      AND name = 'HTTP_STREAM_REQUEST_BOUND_TO_JOB'
  )");
  ASSERT_TRUE(slices.has_value()) << slices.error();
  EXPECT_THAT(*slices,
              testing::ElementsAre(QueryRow{"slice_count", "track_count"},
                                   QueryRow{"4", "2"}));
}

class TraceNetLogObserverModeTest : public TestWithTaskEnvironment,
                                    public testing::WithParamInterface<bool> {
 protected:
  bool verbose() const { return GetParam(); }
  TraceNetLogObserver::Options MakeOptions() const {
    return {.verbose = verbose()};
  }

  base::test::TracingEnvironment tracing_environment_;
};

TEST_P(TraceNetLogObserverModeTest, UnbalancedEventsMatchByName) {
  ScopedTraceNetLogObserver observer(MakeOptions());
  base::test::TestTraceProcessor ttp;
  StartTraceAndWait(ttp, kNetLogTracingCategory);

  // Source 1: unclosed inner span + orphaned END must not block closing outer.
  auto req1 =
      NetLogWithSource::Make(NetLog::Get(), NetLogSourceType::URL_REQUEST);
  req1.BeginEvent(NetLogEventType::REQUEST_ALIVE);
  req1.BeginEvent(NetLogEventType::HTTP_STREAM_REQUEST);  // Unclosed.
  req1.EndEventWithIntParams(NetLogEventType::DNS_TRANSACTION, "end_id", 99);
  req1.EndEventWithIntParams(NetLogEventType::REQUEST_ALIVE, "end_id", 1);

  // Source 2: nested same-name spans still close in LIFO order.
  auto req2 =
      NetLogWithSource::Make(NetLog::Get(), NetLogSourceType::URL_REQUEST);
  req2.BeginEventWithIntParams(NetLogEventType::URL_REQUEST_START_JOB,
                               "begin_id", 1);
  req2.BeginEventWithIntParams(NetLogEventType::URL_REQUEST_START_JOB,
                               "begin_id", 2);
  req2.EndEventWithIntParams(NetLogEventType::URL_REQUEST_START_JOB, "end_id",
                             1);
  req2.EndEventWithIntParams(NetLogEventType::URL_REQUEST_START_JOB, "end_id",
                             2);

  ASSERT_TRUE(ttp.StopAndParseTrace().ok());
  observer.Stop();

  auto result = ttp.RunQuery(R"(
    SELECT name, depth, dur >= 0 AS closed,
           COALESCE(EXTRACT_ARG(arg_set_id, 'debug.params.begin_id'), -1)
             AS begin_id,
           COALESCE(EXTRACT_ARG(arg_set_id, 'debug.params.end_id'), -1)
             AS end_id
    FROM slice
    WHERE category = 'netlog'
      AND track_id NOT IN (SELECT id FROM thread_track)
      AND name IN ('REQUEST_ALIVE', 'HTTP_STREAM_REQUEST',
                   'URL_REQUEST_START_JOB')
    ORDER BY name, depth
  )");
  ASSERT_TRUE(result.has_value()) << result.error();
  EXPECT_THAT(*result,
              testing::ElementsAre(
                  QueryRow{"name", "depth", "closed", "begin_id", "end_id"},
                  QueryRow{"HTTP_STREAM_REQUEST", "1", "0", "-1", "-1"},
                  QueryRow{"REQUEST_ALIVE", "0", "1", "-1", "1"},
                  QueryRow{"URL_REQUEST_START_JOB", "0", "1", "1", "2"},
                  QueryRow{"URL_REQUEST_START_JOB", "1", "1", "2", "1"}));
}

TEST_P(TraceNetLogObserverModeTest, SubsequentEventUnwindsUnclosedInnerSpan) {
  ScopedTraceNetLogObserver observer(MakeOptions());
  base::test::TestTraceProcessor ttp;
  StartTraceAndWait(ttp, kNetLogTracingCategory);

  auto req =
      NetLogWithSource::Make(NetLog::Get(), NetLogSourceType::URL_REQUEST);
  req.BeginEvent(NetLogEventType::REQUEST_ALIVE);
  req.BeginEvent(NetLogEventType::HTTP_STREAM_REQUEST);  // Unclosed.
  req.EndEvent(NetLogEventType::REQUEST_ALIVE);

  // Ensure the follow-up event has a strictly greater trace timestamp so
  // Perfetto's SliceTracker truncates and pops the unclosed inner span instead
  // of nesting the new event beneath it.
  const base::TimeTicks end_time = base::TimeTicks::Now();
  while (base::TimeTicks::Now() <= end_time + base::Milliseconds(1)) {
    base::PlatformThread::Sleep(base::Milliseconds(1));
  }
  req.AddEvent(NetLogEventType::CANCELLED);

  ASSERT_TRUE(ttp.StopAndParseTrace().ok());
  observer.Stop();

  auto result = ttp.RunQuery(R"(
    SELECT name, depth, dur >= 0 AS closed,
           ts + dur = (SELECT ts + dur FROM slice
                       WHERE category = 'netlog'
                         AND track_id NOT IN (SELECT id FROM thread_track)
                         AND name = 'REQUEST_ALIVE') AS ended_at_outer_end
    FROM slice
    WHERE category = 'netlog'
      AND track_id NOT IN (SELECT id FROM thread_track)
      AND name IN ('REQUEST_ALIVE', 'HTTP_STREAM_REQUEST', 'CANCELLED')
    ORDER BY name
  )");
  ASSERT_TRUE(result.has_value()) << result.error();
  EXPECT_THAT(*result,
              testing::ElementsAre(
                  QueryRow{"name", "depth", "closed", "ended_at_outer_end"},
                  QueryRow{"CANCELLED", "0", "1", "0"},
                  QueryRow{"HTTP_STREAM_REQUEST", "1", "1", "1"},
                  QueryRow{"REQUEST_ALIVE", "0", "1", "1"}));

  auto stats = ttp.RunQuery(R"(
    SELECT value FROM stats WHERE name = 'misplaced_end_event'
  )");
  ASSERT_TRUE(stats.has_value()) << stats.error();
  EXPECT_THAT(*stats, testing::ElementsAre(QueryRow{"value"}, QueryRow{"1"}));
}

TEST_P(TraceNetLogObserverModeTest, EndEventNamePreservedWithPrivacyFiltering) {
  ScopedTraceNetLogObserver observer(MakeOptions());
  base::test::TestTraceProcessor ttp;
  StartTraceAndWait(ttp, kNetLogTracingCategory, /*privacy_filtering=*/true);

  auto source =
      NetLogWithSource::Make(NetLog::Get(), NetLogSourceType::URL_REQUEST);
  source.BeginEvent(NetLogEventType::REQUEST_ALIVE);
  source.BeginEvent(NetLogEventType::HTTP_STREAM_REQUEST);
  source.EndEvent(NetLogEventType::REQUEST_ALIVE);

  ASSERT_TRUE(ttp.StopAndParseTrace().ok());
  observer.Stop();

  auto result = ttp.RunQuery(R"(
    SELECT name, dur >= 0 AS closed
    FROM slice
    WHERE category = 'netlog'
      AND track_id NOT IN (SELECT id FROM thread_track)
      AND name IN ('REQUEST_ALIVE', 'HTTP_STREAM_REQUEST')
    ORDER BY name
  )");
  ASSERT_TRUE(result.has_value()) << result.error();
  EXPECT_THAT(*result,
              testing::ElementsAre(QueryRow{"name", "closed"},
                                   QueryRow{"HTTP_STREAM_REQUEST", "0"},
                                   QueryRow{"REQUEST_ALIVE", "1"}));
}

base::test::TraceConfig MakeNetLogTraceConfig(std::string_view category,
                                              bool filter_debug_annotations,
                                              bool filter_dynamic_event_names) {
  base::test::TraceConfig config =
      base::test::DefaultTraceConfig(category, /*privacy_filtering=*/false);
  auto* source_config = config.mutable_data_sources()->at(0).mutable_config();
  perfetto::protos::gen::TrackEventConfig track_event_config;
  CHECK(track_event_config.ParseFromString(
      source_config->track_event_config_raw()));
  track_event_config.set_filter_debug_annotations(filter_debug_annotations);
  track_event_config.set_filter_dynamic_event_names(filter_dynamic_event_names);
  source_config->set_track_event_config_raw(
      track_event_config.SerializeAsString());
  return config;
}

void StartTraceAndWait(base::test::TestTraceProcessor& ttp,
                       const base::test::TraceConfig& config) {
  ttp.StartTrace(config);
  ASSERT_TRUE(
      base::test::RunUntil([] { return NetLog::Get()->IsCapturing(); }));
}

TEST_F(TraceNetLogObserverVerboseTest,
       ThreadAnchorsUseStaticNamesWhenFiltered) {
  ScopedTraceNetLogObserver observer({.verbose = true});
  base::test::TestTraceProcessor ttp;
  StartTraceAndWait(ttp,
                    MakeNetLogTraceConfig(kNetLogTracingCategory,
                                          /*filter_debug_annotations=*/true,
                                          /*filter_dynamic_event_names=*/true));

  auto source =
      NetLogWithSource::Make(NetLog::Get(), NetLogSourceType::URL_REQUEST);
  source.BeginEvent(NetLogEventType::REQUEST_ALIVE);
  source.AddEvent(NetLogEventType::CANCELLED);
  source.EndEvent(NetLogEventType::REQUEST_ALIVE);

  ASSERT_TRUE(ttp.StopAndParseTrace().ok());
  observer.Stop();

  auto anchors = ttp.RunQuery(R"(
    SELECT name FROM slice
    WHERE category = 'netlog'
      AND track_id IN (SELECT id FROM thread_track)
    ORDER BY name
  )");
  ASSERT_TRUE(anchors.has_value()) << anchors.error();
  EXPECT_THAT(*anchors,
              testing::ElementsAre(QueryRow{"name"}, QueryRow{"CANCELLED"},
                                   QueryRow{"REQUEST_ALIVE"},
                                   QueryRow{"REQUEST_ALIVE"}));

  auto flows = ttp.RunQuery(R"(
    SELECT s_out.name, s_in.name,
           s_out.track_id IN (SELECT id FROM thread_track) AS out_is_thread,
           s_in.track_id IN (SELECT id FROM thread_track) AS in_is_thread
    FROM flow f
    JOIN slice s_out ON f.slice_out = s_out.id
    JOIN slice s_in ON f.slice_in = s_in.id
    ORDER BY s_out.name, out_is_thread DESC
  )");
  ASSERT_TRUE(flows.has_value()) << flows.error();
  EXPECT_THAT(*flows,
              testing::ElementsAre(
                  QueryRow{"name", "name", "out_is_thread", "in_is_thread"},
                  QueryRow{"CANCELLED", "CANCELLED", "1", "0"},
                  QueryRow{"REQUEST_ALIVE", "REQUEST_ALIVE", "1", "0"},
                  QueryRow{"REQUEST_ALIVE", "REQUEST_ALIVE", "0", "1"}));
}

TEST_P(TraceNetLogObserverModeTest, EmitsTypedChromeNetLogEventErrors) {
  for (bool filter_annotations : {true, false}) {
    TraceNetLogObserver::Options options = MakeOptions();
    options.capture_mode = filter_annotations
                               ? NetLogCaptureMode::kHeavilyRedacted
                               : NetLogCaptureMode::kDefault;
    ScopedTraceNetLogObserver observer(options);
    base::test::TestTraceProcessor ttp;
    StartTraceAndWait(
        ttp, MakeNetLogTraceConfig(kNetLogTracingCategory, filter_annotations,
                                   /*filter_dynamic_event_names=*/true));

    auto req =
        NetLogWithSource::Make(NetLog::Get(), NetLogSourceType::URL_REQUEST);
    req.BeginEvent(NetLogEventType::REQUEST_ALIVE);
    req.EndEventWithNetErrorCode(NetLogEventType::REQUEST_ALIVE,
                                 ERR_NAME_NOT_RESOLVED);
    req.BeginEvent(NetLogEventType::HTTP_STREAM_REQUEST);
    req.EndEventWithNetErrorCode(NetLogEventType::HTTP_STREAM_REQUEST, OK);
    req.AddEvent(NetLogEventType::TCP_CONNECT,
                 [] { return base::DictValue().Set("net_error", OK); });
    req.AddEventWithNetErrorCode(NetLogEventType::FAILED, ERR_TIMED_OUT);
    req.AddEvent(NetLogEventType::CANCELLED,
                 [] { return base::DictValue().Set("k", "v"); });

    auto sock = NetLogWithSource::Make(NetLog::Get(), NetLogSourceType::SOCKET);
    sock.AddEvent(NetLogEventType::SOCKET_READ_ERROR, [] {
      return base::DictValue()
          .Set("net_error", ERR_CONNECTION_RESET)
          .Set("os_error", -104);
    });
    sock.BeginEvent(NetLogEventType::SOCKET_WRITE_ERROR, [] {
      return base::DictValue()
          .Set("net_error", ERR_CONNECTION_ABORTED)
          .Set("os_error", -32);
    });
    sock.EndEvent(NetLogEventType::SOCKET_WRITE_ERROR);

    auto quic =
        NetLogWithSource::Make(NetLog::Get(), NetLogSourceType::QUIC_SESSION);
    quic.AddEvent(NetLogEventType::QUIC_SESSION_CLOSED, [] {
      return base::DictValue()
          .Set("quic_error", 25)
          .Set("details", "secret")
          .Set("from_peer", true);
    });
    quic.AddEvent(NetLogEventType::QUIC_SESSION_CLOSED, [] {
      return base::DictValue().Set("quic_error", 26).Set("from_peer", false);
    });
    quic.AddEvent(NetLogEventType::QUIC_SESSION_RST_STREAM_FRAME_SENT, [] {
      return base::DictValue().Set("quic_rst_stream_error", 6);
    });
    quic.AddEvent(NetLogEventType::QUIC_SESSION_RST_STREAM_FRAME_RECEIVED, [] {
      return base::DictValue().Set("quic_rst_stream_error", 0);
    });
    sock.AddEvent(NetLogEventType::SSL_HANDSHAKE_ERROR,
                  [] { return base::DictValue().Set("ssl_error", 1); });
    sock.AddEvent(NetLogEventType::CERT_VERIFIER_JOB, [] {
      return base::DictValue().Set("cert_status", 0x10000002);
    });
    sock.AddEvent(NetLogEventType::CERT_VERIFIER_REQUEST, [] {
      return base::DictValue()
          .Set("ssl_error", 0)
          .Set("cert_status", 0)
          .Set("get_address_net_error", OK)
          .Set("resolve_error", OK);
    });
    sock.AddEvent(NetLogEventType::TCP_CONNECT_ATTEMPT, [] {
      return base::DictValue().Set("get_address_net_error", ERR_FAILED);
    });
    req.AddEvent(NetLogEventType::
                     HTTP_STREAM_POOL_ATTEMPT_MANAGER_DNS_RESOLUTION_FINISHED,
                 [] {
                   return base::DictValue().Set("resolve_error",
                                                ERR_DNS_TIMED_OUT);
                 });

    ASSERT_TRUE(ttp.StopAndParseTrace().ok());
    observer.Stop();

    auto errors = ttp.RunQuery(R"(
      SELECT name,
             COALESCE(EXTRACT_ARG(arg_set_id, 'chrome_net_log_event.net_error'),
                      0) AS net_error,
             COALESCE(
                 EXTRACT_ARG(arg_set_id, 'chrome_net_log_event.quic_error'), 0)
               AS quic_error,
             COALESCE(EXTRACT_ARG(arg_set_id, 'chrome_net_log_event.os_error'),
                      0) AS os_error,
             COALESCE(EXTRACT_ARG(arg_set_id,
                                  'chrome_net_log_event.quic_close_from_peer'),
                      -1) AS from_peer,
             EXTRACT_ARG(arg_set_id, 'debug.params.details') IS NOT NULL
               AS has_debug_details
      FROM slice
      WHERE category = 'netlog'
        AND track_id NOT IN (SELECT id FROM thread_track)
        AND name IN ('CANCELLED', 'FAILED', 'HTTP_STREAM_REQUEST',
                     'QUIC_SESSION_CLOSED', 'REQUEST_ALIVE',
                     'SOCKET_READ_ERROR', 'SOCKET_WRITE_ERROR', 'TCP_CONNECT')
      ORDER BY name, quic_error
    )");
    ASSERT_TRUE(errors.has_value()) << errors.error();
    const std::string expect_debug = filter_annotations ? "0" : "1";
    EXPECT_THAT(
        *errors,
        testing::ElementsAre(
            QueryRow{"name", "net_error", "quic_error", "os_error", "from_peer",
                     "has_debug_details"},
            QueryRow{"CANCELLED", "0", "0", "0", "-1", "0"},
            QueryRow{"FAILED", base::NumberToString(ERR_TIMED_OUT), "0", "0",
                     "-1", "0"},
            QueryRow{"HTTP_STREAM_REQUEST", "0", "0", "0", "-1", "0"},
            QueryRow{"QUIC_SESSION_CLOSED", "0", "25", "0", "1", expect_debug},
            QueryRow{"QUIC_SESSION_CLOSED", "0", "26", "0", "0", "0"},
            QueryRow{"REQUEST_ALIVE",
                     base::NumberToString(ERR_NAME_NOT_RESOLVED), "0", "0",
                     "-1", "0"},
            QueryRow{"SOCKET_READ_ERROR",
                     base::NumberToString(ERR_CONNECTION_RESET), "0", "-104",
                     "-1", "0"},
            QueryRow{"SOCKET_WRITE_ERROR",
                     base::NumberToString(ERR_CONNECTION_ABORTED), "0", "-32",
                     "-1", "0"},
            QueryRow{"TCP_CONNECT", "0", "0", "0", "-1", "0"}));

    auto extra_errors = ttp.RunQuery(R"(
      SELECT name,
             COALESCE(EXTRACT_ARG(arg_set_id,
                                  'chrome_net_log_event.quic_rst_stream_error'),
                      -1) AS quic_rst_stream_error,
             COALESCE(
                 EXTRACT_ARG(arg_set_id, 'chrome_net_log_event.ssl_error'), -1)
               AS ssl_error,
             COALESCE(
                 EXTRACT_ARG(arg_set_id, 'chrome_net_log_event.cert_status'),
                 -1) AS cert_status,
             COALESCE(
                 EXTRACT_ARG(arg_set_id,
                             'chrome_net_log_event.get_address_net_error'),
                 0) AS get_address_net_error,
             COALESCE(
                 EXTRACT_ARG(arg_set_id, 'chrome_net_log_event.resolve_error'),
                 0) AS resolve_error
      FROM slice
      WHERE category = 'netlog'
        AND track_id NOT IN (SELECT id FROM thread_track)
        AND name IN ('CERT_VERIFIER_JOB', 'CERT_VERIFIER_REQUEST',
                     'HTTP_STREAM_POOL_ATTEMPT_MANAGER_DNS_RESOLUTION_FINISHED',
                     'QUIC_SESSION_RST_STREAM_FRAME_RECEIVED',
                     'QUIC_SESSION_RST_STREAM_FRAME_SENT',
                     'SSL_HANDSHAKE_ERROR', 'TCP_CONNECT_ATTEMPT')
      ORDER BY name
    )");
    ASSERT_TRUE(extra_errors.has_value()) << extra_errors.error();
    EXPECT_THAT(
        *extra_errors,
        testing::ElementsAre(
            QueryRow{"name", "quic_rst_stream_error", "ssl_error",
                     "cert_status", "get_address_net_error", "resolve_error"},
            QueryRow{"CERT_VERIFIER_JOB", "-1", "-1", "268435458", "0", "0"},
            QueryRow{"CERT_VERIFIER_REQUEST", "-1", "-1", "-1", "0", "0"},
            QueryRow{"HTTP_STREAM_POOL_ATTEMPT_MANAGER_DNS_RESOLUTION_FINISHED",
                     "-1", "-1", "-1", "0",
                     base::NumberToString(ERR_DNS_TIMED_OUT)},
            QueryRow{"QUIC_SESSION_RST_STREAM_FRAME_RECEIVED", "0", "-1", "-1",
                     "0", "0"},
            QueryRow{"QUIC_SESSION_RST_STREAM_FRAME_SENT", "6", "-1", "-1", "0",
                     "0"},
            QueryRow{"SSL_HANDSHAKE_ERROR", "-1", "1", "-1", "0", "0"},
            QueryRow{"TCP_CONNECT_ATTEMPT", "-1", "-1", "-1",
                     base::NumberToString(ERR_FAILED), "0"}));

    auto arg_count = ttp.RunQuery(R"(
      SELECT COUNT(*) AS count FROM args WHERE key LIKE 'chrome_net_log_event.%'
    )");
    ASSERT_TRUE(arg_count.has_value()) << arg_count.error();
    EXPECT_THAT(*arg_count,
                testing::ElementsAre(QueryRow{"count"}, QueryRow{"16"}));

    auto parse_errors = ttp.RunQuery(R"(
      SELECT COUNT(*) AS count FROM stats
      WHERE severity = 'error' AND value > 0
    )");
    ASSERT_TRUE(parse_errors.has_value()) << parse_errors.error();
    EXPECT_THAT(*parse_errors,
                testing::ElementsAre(QueryRow{"count"}, QueryRow{"0"}));
  }
}

INSTANTIATE_TEST_SUITE_P(,
                         TraceNetLogObserverModeTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "Verbose" : "NonVerbose";
                         });

#endif  // defined(TEST_TRACE_PROCESSOR_ENABLED)

}  // namespace

}  // namespace net
