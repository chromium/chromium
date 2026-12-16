// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/tracing/public/cpp/trace_json_event_parser.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "services/tracing/public/mojom/constants.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/perfetto/include/perfetto/ext/trace_processor/export_json.h"
#include "third_party/perfetto/include/perfetto/trace_processor/basic_types.h"
#include "third_party/perfetto/include/perfetto/trace_processor/trace_blob.h"
#include "third_party/perfetto/include/perfetto/trace_processor/trace_blob_view.h"
#include "third_party/perfetto/include/perfetto/trace_processor/trace_processor_storage.h"
#include "third_party/perfetto/protos/perfetto/trace/trace.pb.h"
#include "third_party/perfetto/protos/perfetto/trace/trace_packet.pb.h"
#include "third_party/perfetto/protos/perfetto/trace/track_event/debug_annotation.pb.h"
#include "third_party/perfetto/protos/perfetto/trace/track_event/thread_descriptor.pb.h"
#include "third_party/perfetto/protos/perfetto/trace/track_event/track_descriptor.pb.h"
#include "third_party/perfetto/protos/perfetto/trace/track_event/track_event.pb.h"

namespace tracing {
namespace {

class StringJsonOutputWriter
    : public perfetto::trace_processor::json::OutputWriter {
 public:
  perfetto::trace_processor::util::Status AppendString(
      const std::string& string) override {
    output_ += string;
    return perfetto::trace_processor::util::OkStatus();
  }

  const std::string& output() const { return output_; }

 private:
  std::string output_;
};

TEST(TraceJsonEventParserTest, SplitAcrossChunksAndFlush) {
  TraceJsonEventParser parser;

  // Mid-object split, followed by a chunk boundary right between ',' and '\n'.
  EXPECT_TRUE(parser.Append(R"({"pid": 1, )").empty());

  auto batch1 = parser.Append(R"("args": {}},)"
                              "\n"
                              R"({"pid": 2},)");
  ASSERT_EQ(batch1.size(), 1u);
  EXPECT_EQ(batch1[0].FindInt("pid"), 1);

  auto batch2 = parser.Append(
      "\n"
      R"({"pid": 3})");
  ASSERT_EQ(batch2.size(), 1u);
  EXPECT_EQ(batch2[0].FindInt("pid"), 2);

  // The final event has no trailing newline and is emitted on Flush().
  auto final_batch = parser.Flush();
  ASSERT_EQ(final_batch.size(), 1u);
  EXPECT_EQ(final_batch[0].FindInt("pid"), 3);

  // Subsequent Flush() is a no-op.
  EXPECT_TRUE(parser.Flush().empty());
}

TEST(TraceJsonEventParserTest, SingleEventWithoutNewlineEmittedOnFlush) {
  TraceJsonEventParser parser;

  EXPECT_TRUE(parser.Flush().empty());

  EXPECT_TRUE(parser.Append(R"({"pid": 1})").empty());
  auto flushed = parser.Flush();
  ASSERT_EQ(flushed.size(), 1u);
  EXPECT_EQ(flushed[0].FindInt("pid"), 1);
}

TEST(TraceJsonEventParserTest, ReplacesLoneUnicodeSurrogate) {
  TraceJsonEventParser parser;

  // Perfetto's JsonSerializer can emit unpaired \uXXXX surrogate escapes from
  // JS/DOM strings. They should be replaced with U+FFFD rather than corrupting
  // the rest of the trace stream.
  auto batch = parser.Append(R"({"name":"\uD800"},)"
                             "\n"
                             R"({"name":"next"})");
  ASSERT_EQ(batch.size(), 1u);
  EXPECT_EQ(batch[0].FindStr("name"), "\xEF\xBF\xBD");

  auto flushed = parser.Flush();
  ASSERT_EQ(flushed.size(), 1u);
  EXPECT_EQ(flushed[0].FindStr("name"), "next");
}

TEST(TraceJsonEventParserTest, RejectsInjectionAndLatchesCorruptedUntilReset) {
  TraceJsonEventParser parser;

  auto valid = parser.Append(R"({"name":"ok","ph":"I","ts":1},)"
                             "\n");
  ASSERT_EQ(valid.size(), 1u);

  // Malformed JSON / CDP envelope injection attempt must be rejected cleanly.
  EXPECT_TRUE(parser
                  .Append(R"({}],"method":"Evil.event","params":{"x":[{}]}},)"
                          "\n")
                  .empty());

  // Subsequent valid chunks and Flush() are dropped while corrupted.
  EXPECT_TRUE(parser
                  .Append(R"({"name":"after_corrupt"},)"
                          "\n")
                  .empty());
  EXPECT_TRUE(parser.Flush().empty());

  // Reset restores normal operation for the next session.
  parser.Reset();
  auto recovered = parser.Append(R"({"name":"recovered"},)"
                                 "\n");
  ASSERT_EQ(recovered.size(), 1u);
  EXPECT_EQ(recovered[0].FindStr("name"), "recovered");
}

TEST(TraceJsonEventParserTest, RejectsNonObjectAndInvalidFraming) {
  // Non-object JSON entry latches corruption.
  {
    TraceJsonEventParser parser;
    EXPECT_TRUE(parser.Append("123,\n").empty());
    EXPECT_TRUE(parser
                    .Append(R"({"name":"ignored"},)"
                            "\n")
                    .empty());
  }

  // Embedded unescaped newline inside a string splits mid-event and latches
  // corruption.
  {
    TraceJsonEventParser parser;
    EXPECT_TRUE(parser.Append("{\"name\":\"bad\nline\"}").empty());
    EXPECT_TRUE(parser.Flush().empty());
    EXPECT_TRUE(parser
                    .Append(R"({"name":"ignored"},)"
                            "\n")
                    .empty());
  }

  // Dangling trailing comma at EOF is rejected on Flush() and latches
  // corruption.
  {
    TraceJsonEventParser parser;
    EXPECT_TRUE(parser.Append(R"({"name":"dangling"},)").empty());
    EXPECT_TRUE(parser.Flush().empty());
    EXPECT_TRUE(parser
                    .Append(R"({"name":"ignored"},)"
                            "\n")
                    .empty());
  }
}

TEST(TraceJsonEventParserTest, EnforcesMaxBufferSize) {
  TraceJsonEventParser parser(/*max_buffer_size=*/16);

  EXPECT_TRUE(parser.Append(R"({"a":"1234)").empty());

  // Pushing the buffered incomplete line past max_buffer_size marks the stream
  // corrupted and drops pending and subsequent data until Reset().
  EXPECT_TRUE(parser.Append(R"(567890123)").empty());
  EXPECT_TRUE(parser
                  .Append(R"({"a":2},)"
                          "\n")
                  .empty());
  EXPECT_TRUE(parser.Flush().empty());

  parser.Reset();
  auto valid = parser.Append(R"({"a":1},)"
                             "\n");
  ASSERT_EQ(valid.size(), 1u);
  EXPECT_EQ(valid[0].FindInt("a"), 1);
}

TEST(TraceJsonEventParserTest, ParsesRealPerfettoExportJsonOutput) {
  perfetto::protos::Trace trace;

  auto* desc_packet = trace.add_packet();
  desc_packet->set_trusted_packet_sequence_id(1);
  auto* track_desc = desc_packet->mutable_track_descriptor();
  track_desc->set_uuid(1234);
  auto* thread_desc = track_desc->mutable_thread();
  thread_desc->set_pid(42);
  thread_desc->set_tid(7);
  thread_desc->set_thread_name("Thread\nWithNewline");

  auto* event1 = trace.add_packet();
  event1->set_trusted_packet_sequence_id(1);
  event1->set_timestamp(1000000);
  auto* te1 = event1->mutable_track_event();
  te1->set_track_uuid(1234);
  te1->set_type(perfetto::protos::TrackEvent::TYPE_INSTANT);
  te1->set_name("Event\"One\"\nLine2");
  te1->add_categories("test_cat");
  auto* ann = te1->add_debug_annotations();
  ann->set_name("detail");
  ann->set_string_value("line1\nline2{\"braces\"}");

  auto* event2 = trace.add_packet();
  event2->set_trusted_packet_sequence_id(1);
  event2->set_timestamp(2000000);
  auto* te2 = event2->mutable_track_event();
  te2->set_track_uuid(1234);
  te2->set_type(perfetto::protos::TrackEvent::TYPE_INSTANT);
  te2->set_name("EventTwo");
  te2->add_categories("test_cat");

  const std::string proto_bytes = trace.SerializeAsString();

  perfetto::trace_processor::Config processor_config;
  auto trace_processor =
      perfetto::trace_processor::TraceProcessorStorage::CreateInstance(
          processor_config);
  ASSERT_TRUE(trace_processor
                  ->Parse(perfetto::trace_processor::TraceBlobView(
                      perfetto::trace_processor::TraceBlob::CopyFrom(
                          proto_bytes.data(), proto_bytes.size())))
                  .ok());
  ASSERT_TRUE(trace_processor->NotifyEndOfFile().ok());

  StringJsonOutputWriter writer;
  auto label_filter = [](const char* label) {
    return label != nullptr &&
           std::string_view(label) == mojom::kChromeTraceEventLabel;
  };
  ASSERT_TRUE(perfetto::trace_processor::json::ExportJson(trace_processor.get(),
                                                          &writer, nullptr,
                                                          nullptr, label_filter)
                  .ok());
  const std::string& exported = writer.output();
  ASSERT_FALSE(exported.empty());

  // Reference parse of the entire exported output as a JSON array.
  std::optional<base::ListValue> expected_events = base::JSONReader::ReadList(
      "[" + exported + "]",
      base::JSON_PARSE_RFC | base::JSON_REPLACE_INVALID_CHARACTERS);
  ASSERT_TRUE(expected_events);
  ASSERT_GE(expected_events->size(), 3u);

  // Confirm the trace fixture itself contains our newline/quote/brace strings.
  bool found_thread_name = false;
  bool found_event1 = false;
  bool found_event2 = false;
  for (const base::Value& value : *expected_events) {
    const base::DictValue* dict = value.GetIfDict();
    ASSERT_TRUE(dict);
    const std::optional<std::string_view> name = dict->FindStr("name");
    if (!name) {
      continue;
    }
    if (*name == "thread_name") {
      const base::DictValue* args = dict->FindDict("args");
      if (args && args->FindStr("name") == "Thread\nWithNewline") {
        found_thread_name = true;
      }
    } else if (*name == "Event\"One\"\nLine2") {
      found_event1 = true;
      const base::DictValue* args = dict->FindDict("args");
      ASSERT_TRUE(args);
      EXPECT_EQ(args->FindStr("detail"), "line1\nline2{\"braces\"}");
    } else if (*name == "EventTwo") {
      found_event2 = true;
    }
  }
  ASSERT_TRUE(found_thread_name);
  ASSERT_TRUE(found_event1);
  ASSERT_TRUE(found_event2);

  // Feed the exported bytes across 1-byte and full-buffer chunks and verify
  // both incremental streaming before Flush() and exact event parity.
  for (size_t chunk_size : {size_t{1}, exported.size()}) {
    TraceJsonEventParser parser;
    std::vector<base::DictValue> all_events;
    for (size_t pos = 0; pos < exported.size(); pos += chunk_size) {
      auto batch =
          parser.Append(std::string_view(exported).substr(pos, chunk_size));
      for (auto& event : batch) {
        all_events.push_back(std::move(event));
      }
    }
    // Events must stream incrementally during Append() rather than all
    // buffering until Flush().
    EXPECT_GT(all_events.size(), 0u) << "chunk_size=" << chunk_size;

    for (auto& event : parser.Flush()) {
      all_events.push_back(std::move(event));
    }

    ASSERT_EQ(all_events.size(), expected_events->size())
        << "chunk_size=" << chunk_size;
    for (size_t i = 0; i < all_events.size(); ++i) {
      EXPECT_EQ(all_events[i], (*expected_events)[i])
          << "chunk_size=" << chunk_size << " index=" << i;
    }
  }
}

}  // namespace
}  // namespace tracing
