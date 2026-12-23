// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/browser_apis/tab_strip/events/tab_strip_event_recorder.h"

#include <utility>
#include <variant>
#include <vector>

#include "base/test/bind.h"
#include "components/browser_apis/tab_strip/events/event.h"
#include "components/browser_apis/tab_strip/tab_strip_api.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace tabs_api::events {
namespace {

class TestableRecorder : public TabStripEventRecorder {
 public:
  // init'ing with nullptr is not correct, but we need to redesign the event
  // transformation code to make this more easy to test.
  explicit TestableRecorder(EventNotificationCallback notification)
      : TabStripEventRecorder(std::move(notification)) {}
  void Handle(Event event) { TabStripEventRecorder::Handle(std::move(event)); }
  void Handle(std::vector<Event> events) {
    TabStripEventRecorder::Handle(std::move(events));
  }
};

TEST(TabStripServiceEventRecorderTest, Notification) {
  bool notified = false;
  TestableRecorder recorder(base::BindLambdaForTesting(
      [&](const std::vector<Event>& event) { notified = true; }));

  recorder.Handle(mojom::OnTabsCreatedEvent::New());

  ASSERT_TRUE(notified);
}

TEST(TabStripServiceEventRecorderTest, StoppingAndStartingNotification) {
  bool notified = false;
  TestableRecorder recorder(base::BindLambdaForTesting(
      [&](const std::vector<Event>& event) { notified = true; }));

  recorder.StopNotificationAndStartRecording();

  auto event = mojom::OnTabsCreatedEvent::New();
  auto container = tabs_api::mojom::TabCreatedContainer::New();
  event->tabs.emplace_back(std::move(container));

  recorder.Handle(std::move(event));

  // notification should have been suppressed.
  ASSERT_FALSE(notified);

  // re-enabling it should cause immediate playback.
  recorder.PlayRecordingsAndStartNotification();

  ASSERT_TRUE(notified);

  // handling another notification should cause another notify.
  notified = false;
  recorder.Handle(mojom::OnTabsCreatedEvent::New());
  ASSERT_TRUE(notified);
}

TEST(TabStripServiceEventRecorderTest,
     HandleBatchPreservesSingleNotificationInPassthroughMode) {
  std::vector<std::vector<Event>> received_batches;
  TestableRecorder recorder(
      base::BindLambdaForTesting([&](const std::vector<Event>& events) {
        std::vector<Event> copy;
        copy.reserve(events.size());
        for (const auto& event : events) {
          copy.push_back(std::visit(
              [](const auto& e) -> Event { return e.Clone(); }, event));
        }
        received_batches.push_back(std::move(copy));
      }));

  std::vector<Event> batch;
  batch.push_back(mojom::OnNodeMovedEvent::New());
  batch.push_back(mojom::OnNodesClosedEvent::New());
  batch.push_back(mojom::OnTabsCreatedEvent::New());

  recorder.Handle(std::move(batch));

  ASSERT_EQ(received_batches.size(), 1u);
  ASSERT_EQ(received_batches[0].size(), 3u);
  EXPECT_TRUE(std::holds_alternative<mojom::OnNodeMovedEventPtr>(
      received_batches[0][0]));
  EXPECT_TRUE(std::holds_alternative<mojom::OnNodesClosedEventPtr>(
      received_batches[0][1]));
  EXPECT_TRUE(std::holds_alternative<mojom::OnTabsCreatedEventPtr>(
      received_batches[0][2]));
}

TEST(TabStripServiceEventRecorderTest, HandleEmptyBatchDoesNotNotify) {
  int notify_count = 0;
  TestableRecorder recorder(base::BindLambdaForTesting(
      [&](const std::vector<Event>& events) { ++notify_count; }));

  recorder.Handle(std::vector<Event>());

  EXPECT_EQ(notify_count, 0);
}

TEST(TabStripServiceEventRecorderTest,
     HandleBatchInRecordingModeFlushesInOrder) {
  std::vector<std::vector<Event>> received_batches;
  TestableRecorder recorder(
      base::BindLambdaForTesting([&](const std::vector<Event>& events) {
        std::vector<Event> copy;
        copy.reserve(events.size());
        for (const auto& event : events) {
          copy.push_back(std::visit(
              [](const auto& e) -> Event { return e.Clone(); }, event));
        }
        received_batches.push_back(std::move(copy));
      }));

  recorder.StopNotificationAndStartRecording();
  std::vector<Event> batch;
  batch.push_back(mojom::OnNodeMovedEvent::New());
  batch.push_back(mojom::OnNodesClosedEvent::New());
  recorder.Handle(std::move(batch));
  recorder.Handle(mojom::OnTabsCreatedEvent::New());

  EXPECT_TRUE(received_batches.empty());

  recorder.PlayRecordingsAndStartNotification();

  ASSERT_EQ(received_batches.size(), 1u);
  ASSERT_EQ(received_batches[0].size(), 3u);
  EXPECT_TRUE(std::holds_alternative<mojom::OnNodeMovedEventPtr>(
      received_batches[0][0]));
  EXPECT_TRUE(std::holds_alternative<mojom::OnNodesClosedEventPtr>(
      received_batches[0][1]));
  EXPECT_TRUE(std::holds_alternative<mojom::OnTabsCreatedEventPtr>(
      received_batches[0][2]));
}

TEST(TabStripServiceEventRecorderTest,
     PlayRecordingsWithoutEventsDoesNotNotify) {
  bool notified = false;
  TestableRecorder recorder(base::BindLambdaForTesting(
      [&](const std::vector<Event>& event) { notified = true; }));

  recorder.StopNotificationAndStartRecording();
  recorder.PlayRecordingsAndStartNotification();

  EXPECT_FALSE(notified);

  // Passthrough mode should resume even when nothing was recorded.
  recorder.Handle(mojom::OnTabsCreatedEvent::New());
  EXPECT_TRUE(notified);
}

}  // namespace
}  // namespace tabs_api::events
