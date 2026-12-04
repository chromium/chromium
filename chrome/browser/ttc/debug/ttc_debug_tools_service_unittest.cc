// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/debug/ttc_debug_tools_service.h"

#include <memory>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/debug/ttc_debug_session.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ttc {
namespace {

using testing::ElementsAre;
using Updates = std::vector<TtcDebugSession::Update>;

// Records the updates that the service forwards in `updates`.
TtcDebugToolsService::UpdateCallback RecordIn(Updates* updates) {
  return base::BindRepeating(
      [](Updates* updates, const TtcDebugSession::Update& update) {
        updates->push_back(update);
      },
      updates);
}

// What was passed to TtcDebugSession::OnError(), according to `updates`.
std::vector<std::string> Errors(const Updates& updates) {
  std::vector<std::string> errors;
  for (const TtcDebugSession::Update& update : updates) {
    for (const TtcDebugSession::TimelineEvent& event : update.new_events) {
      if (event.kind == TtcDebugSession::EventKind::kError) {
        errors.push_back(event.label);
      }
    }
  }
  return errors;
}

class TtcDebugToolsServiceTest : public testing::Test {
 protected:
  TtcDebugToolsServiceTest() {
    service_.SetTickClockForTesting(task_environment_.GetMockTickClock());
  }

  ~TtcDebugToolsServiceTest() override { service_.Shutdown(); }

  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TtcDebugToolsService service_;
};

TEST_F(TtcDebugToolsServiceTest, NoSessionInitially) {
  EXPECT_FALSE(service_.current_session());
}

TEST_F(TtcDebugToolsServiceTest, BeginSessionRecords) {
  TtcDebugSession* session = service_.BeginSession(/*journal=*/nullptr);
  ASSERT_TRUE(session);
  EXPECT_EQ(service_.current_session(), session);
  EXPECT_FALSE(session->ended());
}

TEST_F(TtcDebugToolsServiceTest, NewSessionReplacesPrevious) {
  int changes = 0;
  base::CallbackListSubscription subscription =
      service_.AddSessionChangedCallback(
          base::BindRepeating([](int* changes) { ++*changes; }, &changes));
  base::WeakPtr<TtcDebugSession> first =
      service_.BeginSession(nullptr)->GetWeakPtr();
  EXPECT_EQ(changes, 1);
  TtcDebugSession* second = service_.BeginSession(nullptr);
  EXPECT_EQ(changes, 2);
  EXPECT_FALSE(first);
  EXPECT_EQ(service_.current_session(), second);
}

TEST_F(TtcDebugToolsServiceTest, EndedSessionStaysAvailable) {
  int changes = 0;
  base::CallbackListSubscription subscription =
      service_.AddSessionChangedCallback(
          base::BindRepeating([](int* changes) { ++*changes; }, &changes));
  TtcDebugSession* session = service_.BeginSession(nullptr);
  service_.EndSession(session);
  EXPECT_EQ(changes, 2);
  ASSERT_EQ(service_.current_session(), session);
  EXPECT_TRUE(session->ended());

  // Ending a session that is no longer current does nothing.
  service_.EndSession(nullptr);
  EXPECT_EQ(changes, 2);
}

TEST_F(TtcDebugToolsServiceTest, ShutdownDropsTheRecord) {
  base::WeakPtr<TtcDebugSession> session =
      service_.BeginSession(nullptr)->GetWeakPtr();
  service_.Shutdown();
  EXPECT_FALSE(session);
  EXPECT_FALSE(service_.current_session());
}

TEST_F(TtcDebugToolsServiceTest, SessionsGetTheAudioCap) {
  EXPECT_EQ(service_.BeginSession(nullptr)->recorder().cap_bytes(),
            TtcDebugToolsService::kAudioCapBytes);
}

// A callback gets the updates of the current session, including one that
// starts after the callback was added.
TEST_F(TtcDebugToolsServiceTest, ForwardsUpdatesOfTheCurrentSession) {
  Updates updates;
  base::CallbackListSubscription subscription =
      service_.AddUpdateCallback(RecordIn(&updates));

  service_.BeginSession(nullptr)->OnError("first");
  task_environment_.FastForwardBy(TtcDebugSession::kFlushInterval);
  EXPECT_THAT(Errors(updates), ElementsAre("first"));

  TtcDebugSession* second = service_.BeginSession(nullptr);
  updates.clear();
  second->OnError("second");
  task_environment_.FastForwardBy(TtcDebugSession::kFlushInterval);
  EXPECT_THAT(Errors(updates), ElementsAre("second"));
  ASSERT_FALSE(updates.empty());
  EXPECT_EQ(updates.back().first_event_index + updates.back().new_events.size(),
            second->events().size());
}

// A session only batches updates while there are callbacks, so a callback
// isn't sent what happened before it was added, or while there were none.
TEST_F(TtcDebugToolsServiceTest, UpdatesStartWhenACallbackIsAdded) {
  TtcDebugSession* session = service_.BeginSession(nullptr);
  session->OnError("before");
  task_environment_.FastForwardBy(TtcDebugSession::kFlushInterval);

  Updates updates;
  base::CallbackListSubscription subscription =
      service_.AddUpdateCallback(RecordIn(&updates));
  session->OnError("during");
  task_environment_.FastForwardBy(TtcDebugSession::kFlushInterval);
  EXPECT_THAT(Errors(updates), ElementsAre("during"));

  subscription = {};
  updates.clear();
  session->OnError("between");
  task_environment_.FastForwardBy(TtcDebugSession::kFlushInterval);

  subscription = service_.AddUpdateCallback(RecordIn(&updates));
  session->OnError("after");
  task_environment_.FastForwardBy(TtcDebugSession::kFlushInterval);
  EXPECT_THAT(Errors(updates), ElementsAre("after"));
}

// Every callback gets the updates, and they keep coming until the last
// callback is gone.
TEST_F(TtcDebugToolsServiceTest, ForwardsUpdatesToEveryCallback) {
  TtcDebugSession* session = service_.BeginSession(nullptr);
  Updates first_updates;
  Updates second_updates;
  base::CallbackListSubscription first =
      service_.AddUpdateCallback(RecordIn(&first_updates));
  base::CallbackListSubscription second =
      service_.AddUpdateCallback(RecordIn(&second_updates));

  session->OnError("both");
  task_environment_.FastForwardBy(TtcDebugSession::kFlushInterval);
  EXPECT_THAT(Errors(first_updates), ElementsAre("both"));
  EXPECT_THAT(Errors(second_updates), ElementsAre("both"));

  first = {};
  session->OnError("second only");
  task_environment_.FastForwardBy(TtcDebugSession::kFlushInterval);
  EXPECT_THAT(Errors(first_updates), ElementsAre("both"));
  EXPECT_THAT(Errors(second_updates), ElementsAre("both", "second only"));
}

class TtcDebugToolsServiceFactoryTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
};

TEST_F(TtcDebugToolsServiceFactoryTest, OnlyCreatedWithBothFeatures) {
  {
    base::test::ScopedFeatureList features;
    features.InitWithFeatures({kTtc, kTtcDebugTools}, {});
    TestingProfile profile;
    EXPECT_TRUE(TtcDebugToolsService::Get(&profile));
    EXPECT_FALSE(TtcDebugToolsService::Get(
        profile.GetPrimaryOTRProfile(/*create_if_needed=*/true)));
  }
  {
    base::test::ScopedFeatureList features;
    features.InitWithFeatures({kTtc}, {kTtcDebugTools});
    TestingProfile profile;
    EXPECT_FALSE(TtcDebugToolsService::Get(&profile));
  }
  {
    base::test::ScopedFeatureList features;
    features.InitWithFeatures({kTtcDebugTools}, {kTtc});
    TestingProfile profile;
    EXPECT_FALSE(TtcDebugToolsService::Get(&profile));
  }
}

}  // namespace
}  // namespace ttc
