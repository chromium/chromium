// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromecast/cast_core/runtime/browser/cast_runtime_metrics_recorder.h"

#include <memory>
#include <string>
#include <vector>

#include "base/json/json_writer.h"
#include "base/test/task_environment.h"
#include "base/values.h"
#include "chromecast/cast_core/runtime/browser/cast_runtime_metrics_test_helpers.h"
#include "chromecast/metrics/cast_event_builder_impl.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace chromecast {

namespace {

class TestEventBuilderFactory
    : public CastRuntimeMetricsRecorder::EventBuilderFactory {
 public:
  std::unique_ptr<CastEventBuilder> CreateEventBuilder() override {
    return std::make_unique<CastEventBuilderImpl>();
  }
};

}  // namespace

class CastRuntimeMetricsRecorderTest : public ::testing::Test {
 protected:
  void RecordAction(const std::string& action) {
    recorder_.CastMetricsHelperRecordActionCallback(action);
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
  TestEventBuilderFactory factory_;
  CastRuntimeMetricsRecorder recorder_{&factory_};
};

TEST_F(CastRuntimeMetricsRecorderTest, JsonEventWithDelimitersParsedAsJson) {
  for (const std::string& app_id : {"a#b", "a#b#c", "a#b#c#d"}) {
    SCOPED_TRACE(app_id);
    base::DictValue dict;
    dict.Set("name", "Cast.Platform.RendererFeatureUse.ActiveInsecureContent");
    dict.Set("app_id", app_id);
    dict.Set("session_id", "01234567-89ab-cdef-0123-456789abcdef");
    dict.Set("sdk_version", "1.2.3");
    std::string json = base::WriteJson(dict).value();

    RecordAction(json);

    std::vector<cast::metrics::Event> events = recorder_.TakeEvents();
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0].impl_defined_event().name(),
              "Cast.Platform.RendererFeatureUse.ActiveInsecureContent");
    auto proto = ParseCastEventProto(events[0].impl_defined_event().data());
    ASSERT_TRUE(proto);
    EXPECT_EQ(proto->application_session_id(), 0x0123456789abcdefU);
  }
}

TEST_F(CastRuntimeMetricsRecorderTest,
       JsonEventWithNonHexSessionIdDoesNotCrash) {
  base::DictValue dict;
  dict.Set("name", "TestEvent");
  dict.Set("app_id", "12345678");
  dict.Set("session_id", "not-a-valid-hex-session-id");
  dict.Set("sdk_version", "");
  std::string json = base::WriteJson(dict).value();

  RecordAction(json);

  std::vector<cast::metrics::Event> events = recorder_.TakeEvents();
  ASSERT_EQ(events.size(), 1u);
  EXPECT_EQ(events[0].impl_defined_event().name(), "TestEvent");
  auto proto = ParseCastEventProto(events[0].impl_defined_event().data());
  ASSERT_TRUE(proto);
  EXPECT_EQ(proto->application_session_id(), 0U);
}

TEST_F(CastRuntimeMetricsRecorderTest, EncodedActionDecodedNormally) {
  RecordAction("MediaPlay#12345678#01234567-89ab-cdef-0123-456789abcdef#1.0.0");

  std::vector<cast::metrics::Event> events = recorder_.TakeEvents();
  ASSERT_EQ(events.size(), 1u);
  EXPECT_EQ(events[0].impl_defined_event().name(), "MediaPlay");
  auto proto = ParseCastEventProto(events[0].impl_defined_event().data());
  ASSERT_TRUE(proto);
  EXPECT_EQ(proto->app_id(), 0x12345678U);
  EXPECT_EQ(proto->application_session_id(), 0x0123456789abcdefU);
}

TEST_F(CastRuntimeMetricsRecorderTest, MalformedDelimitedActionDoesNotCrash) {
  RecordAction("Action#OnlyTwoTokens");
  RecordAction("Action#Only#ThreeTokens");

  std::vector<cast::metrics::Event> events = recorder_.TakeEvents();
  ASSERT_EQ(events.size(), 2u);
  EXPECT_EQ(events[0].impl_defined_event().name(), "Action#OnlyTwoTokens");
  EXPECT_EQ(events[1].impl_defined_event().name(), "Action#Only#ThreeTokens");
}

TEST_F(CastRuntimeMetricsRecorderTest, EncodedActionWithEmptySessionId) {
  RecordAction("MediaPlay#12345678##1.0.0");

  std::vector<cast::metrics::Event> events = recorder_.TakeEvents();
  ASSERT_EQ(events.size(), 1u);
  EXPECT_EQ(events[0].impl_defined_event().name(), "MediaPlay");
  auto proto = ParseCastEventProto(events[0].impl_defined_event().data());
  ASSERT_TRUE(proto);
  EXPECT_EQ(proto->app_id(), 0x12345678U);
  EXPECT_EQ(proto->application_session_id(), 0U);
}

TEST_F(CastRuntimeMetricsRecorderTest, JsonEventWithInvalidValueDoesNotCrash) {
  RecordAction(R"({"name":"NonIntValue","value":1.5})");
  RecordAction(R"({"name":"OutOfRangeValue","value":1e30})");
  RecordAction(R"({"name":"Multi","events":{"bad":1.5,"oob":1e30,"ok":42}})");

  std::vector<cast::metrics::Event> events = recorder_.TakeEvents();
  // Single-event invalid JSON values fall back to normal non-JSON actions;
  // multi-event skips invalid entries and records only "Multi.ok".
  ASSERT_EQ(events.size(), 3u);
  EXPECT_EQ(events[2].impl_defined_event().name(), "Multi.ok");
  auto proto = ParseCastEventProto(events[2].impl_defined_event().data());
  ASSERT_TRUE(proto);
  EXPECT_EQ(proto->value(), 42);
}

}  // namespace chromecast
