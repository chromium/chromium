// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/tracing/trace_json_exporter_service.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/json/json_reader.h"
#include "base/strings/string_view_util.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "mojo/public/cpp/system/data_pipe_drainer.h"
#include "mojo/public/cpp/system/data_pipe_utils.h"
#include "services/tracing/public/mojom/constants.mojom.h"
#include "services/tracing/public/mojom/trace_json_exporter.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/perfetto/protos/perfetto/trace/trace.pb.h"
#include "third_party/perfetto/protos/perfetto/trace/trace_packet.pb.h"
#include "third_party/perfetto/protos/perfetto/trace/track_event/thread_descriptor.pb.h"
#include "third_party/perfetto/protos/perfetto/trace/track_event/track_descriptor.pb.h"
#include "third_party/perfetto/protos/perfetto/trace/track_event/track_event.pb.h"

namespace tracing {

namespace {

class StringDataPipeDrainer : public mojo::DataPipeDrainer::Client {
 public:
  StringDataPipeDrainer(mojo::ScopedDataPipeConsumerHandle consumer,
                        base::OnceClosure on_complete)
      : on_complete_(std::move(on_complete)),
        drainer_(std::make_unique<mojo::DataPipeDrainer>(this,
                                                         std::move(consumer))) {
  }

  const std::string& data() const { return data_; }

  void OnDataAvailable(base::span<const uint8_t> data) override {
    data_.append(base::as_string_view(data));
  }

  void OnDataComplete() override {
    if (on_complete_) {
      std::move(on_complete_).Run();
    }
  }

 private:
  std::string data_;
  base::OnceClosure on_complete_;
  std::unique_ptr<mojo::DataPipeDrainer> drainer_;
};

std::string MakeSerializedTrackEventTrace(const std::string& name,
                                          const std::string& category,
                                          int event_count = 1) {
  perfetto::protos::Trace trace;

  // Define a thread track descriptor.
  auto* desc_packet = trace.add_packet();
  desc_packet->set_trusted_packet_sequence_id(1);
  auto* track_desc = desc_packet->mutable_track_descriptor();
  track_desc->set_uuid(1234);
  auto* thread_desc = track_desc->mutable_thread();
  thread_desc->set_pid(42);
  thread_desc->set_tid(7);

  // Emit instant TrackEvents on that track.
  for (int i = 0; i < event_count; ++i) {
    auto* event_packet = trace.add_packet();
    event_packet->set_trusted_packet_sequence_id(1);
    event_packet->set_timestamp(1000000 + i);
    auto* track_event = event_packet->mutable_track_event();
    track_event->set_track_uuid(1234);
    track_event->set_type(perfetto::protos::TrackEvent::TYPE_INSTANT);
    track_event->set_name(name);
    track_event->add_categories(category);
  }

  return trace.SerializeAsString();
}

}  // namespace

class TraceJsonExporterServiceTest : public testing::Test {
 protected:
  struct ExportResult {
    bool success = false;
    std::string json;
  };

  ExportResult RunExport(const std::string& proto_bytes,
                         const std::string& agent_label_filter = "") {
    mojo::Remote<mojom::TraceJsonExporter> remote;
    TraceJsonExporterService service(remote.BindNewPipeAndPassReceiver());

    mojo::ScopedDataPipeProducerHandle proto_producer;
    mojo::ScopedDataPipeConsumerHandle proto_consumer;
    CHECK_EQ(mojo::CreateDataPipe(nullptr, proto_producer, proto_consumer),
             MOJO_RESULT_OK);

    mojo::ScopedDataPipeProducerHandle json_producer;
    mojo::ScopedDataPipeConsumerHandle json_consumer;
    CHECK_EQ(mojo::CreateDataPipe(nullptr, json_producer, json_consumer),
             MOJO_RESULT_OK);

    base::test::TestFuture<bool> export_done;
    base::test::TestFuture<void> drain_done;
    StringDataPipeDrainer drainer(std::move(json_consumer),
                                  drain_done.GetCallback());

    remote->ExportJson(agent_label_filter, std::move(proto_consumer),
                       std::move(json_producer), export_done.GetCallback());
    // Ensure the worker has started draining `proto_consumer` before writing a
    // payload that may exceed the Mojo data pipe capacity.
    remote.FlushForTesting();

    if (!proto_bytes.empty()) {
      CHECK(mojo::BlockingCopyFromString(proto_bytes, proto_producer));
    }
    proto_producer.reset();

    bool success = export_done.Get();
    CHECK(drain_done.Wait());
    return {success, drainer.data()};
  }

  base::test::TaskEnvironment task_environment_;
};

TEST_F(TraceJsonExporterServiceTest, ExportValidTraceToJson) {
  std::string proto = MakeSerializedTrackEventTrace("MyTestEvent", "test_cat");
  ExportResult result = RunExport(proto);
  EXPECT_TRUE(result.success);

  std::optional<base::DictValue> parsed =
      base::JSONReader::ReadDict(result.json, base::JSON_PARSE_RFC);
  ASSERT_TRUE(parsed.has_value()) << "Invalid JSON: " << result.json;
  const base::ListValue* events = parsed->FindList("traceEvents");
  ASSERT_NE(events, nullptr);
  bool found_event = false;
  for (const auto& entry : *events) {
    const base::DictValue* dict = entry.GetIfDict();
    if (!dict) {
      continue;
    }
    std::optional<std::string_view> name = dict->FindStr("name");
    std::optional<std::string_view> cat = dict->FindStr("cat");
    if (name == "MyTestEvent" && cat == "test_cat") {
      found_event = true;
    }
  }
  EXPECT_TRUE(found_event) << "Event not found in JSON: " << result.json;
}

TEST_F(TraceJsonExporterServiceTest, ExportWithAgentLabelFilter) {
  std::string proto =
      MakeSerializedTrackEventTrace("FilteredEvent", "test_cat");
  ExportResult result = RunExport(proto, mojom::kChromeTraceEventLabel);
  EXPECT_TRUE(result.success);

  // When filtering for "traceEvents", Perfetto exports the comma-separated
  // elements inside the traceEvents array (matching DevTools / ui_devtools
  // expectations) rather than the top-level {"traceEvents":[...]} wrapper.
  EXPECT_EQ(result.json.find("\"traceEvents\""), std::string::npos);
  EXPECT_NE(result.json.find("\"FilteredEvent\""), std::string::npos);
}

TEST_F(TraceJsonExporterServiceTest, ExportMalformedTraceDoesNotCrash) {
  // Invalid protobuf wire bytes should fail gracefully without crashing.
  std::string garbage(128, '\xff');
  ExportResult result = RunExport(garbage);
  EXPECT_FALSE(result.success);
  EXPECT_TRUE(result.json.empty());
}

TEST_F(TraceJsonExporterServiceTest, ExportHandlesJsonConsumerDisconnect) {
  // Cover both a small trace (write fails in Flush()) and a >100 KiB JSON
  // output (write fails mid-ExportJson() inside AppendString(), whose error
  // Status Perfetto ignores).
  for (int event_count : {1, 2000}) {
    SCOPED_TRACE(event_count);
    mojo::Remote<mojom::TraceJsonExporter> remote;
    TraceJsonExporterService service(remote.BindNewPipeAndPassReceiver());

    mojo::ScopedDataPipeProducerHandle proto_producer;
    mojo::ScopedDataPipeConsumerHandle proto_consumer;
    ASSERT_EQ(mojo::CreateDataPipe(nullptr, proto_producer, proto_consumer),
              MOJO_RESULT_OK);

    mojo::ScopedDataPipeProducerHandle json_producer;
    mojo::ScopedDataPipeConsumerHandle json_consumer;
    ASSERT_EQ(mojo::CreateDataPipe(nullptr, json_producer, json_consumer),
              MOJO_RESULT_OK);

    // Close the consumer end immediately so writes fail.
    json_consumer.reset();

    base::test::TestFuture<bool> export_done;
    remote->ExportJson("", std::move(proto_consumer), std::move(json_producer),
                       export_done.GetCallback());
    // Ensure the worker has started draining `proto_consumer` before writing a
    // payload that may exceed the Mojo data pipe capacity.
    remote.FlushForTesting();

    std::string proto =
        MakeSerializedTrackEventTrace("DroppedEvent", "test_cat", event_count);
    ASSERT_TRUE(mojo::BlockingCopyFromString(proto, proto_producer));
    proto_producer.reset();

    EXPECT_FALSE(export_done.Get());
  }
}

}  // namespace tracing
