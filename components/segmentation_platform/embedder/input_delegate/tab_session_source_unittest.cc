// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/segmentation_platform/embedder/input_delegate/tab_session_source.h"

#include <math.h>

#include <memory>
#include <string>

#include "base/containers/flat_map.h"
#include "base/run_loop.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "components/segmentation_platform/internal/execution/processing/feature_processor_state.h"
#include "components/segmentation_platform/internal/metadata/metadata_writer.h"
#include "components/segmentation_platform/public/input_context.h"
#include "components/sessions/core/session_id.h"
#include "components/sessions/core/session_types.h"
#include "components/sync_sessions/fake_open_tabs_ui_delegate.h"
#include "components/sync_sessions/mock_session_sync_service.h"
#include "components/sync_sessions/open_tabs_ui_delegate.h"
#include "components/sync_sessions/synced_session.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"

namespace segmentation_platform::processing {
namespace {

using ::testing::_;
using ::testing::Return;
using MockSessionSyncService = sync_sessions::MockSessionSyncService;

constexpr char kLocalTabName[] = "local";
constexpr char kRemoteTabName1[] = "remote_1";
constexpr char kRemoteTabName2[] = "remote_2";
const base::TimeDelta kTime1 = base::Minutes(15);
const base::TimeDelta kTime2 = base::Minutes(10);
const base::TimeDelta kTime3 = base::Minutes(5);

void AddTabToSession(sync_sessions::SyncedSession* session,
                     const std::string& tab_guid,
                     const base::Time& session_time) {
  auto window = std::make_unique<sync_sessions::SyncedSessionWindow>();
  auto tab = std::make_unique<sessions::SessionTab>();
  tab->timestamp = session_time;
  tab->guid = tab_guid;
  tab->tab_id = SessionID::NewUnique();
  window->wrapped_window.tabs.push_back(std::move(tab));
  session->windows[SessionID::NewUnique()] = std::move(window);
}

}  // namespace

class TabSessionSourceTest : public testing::Test {
 public:
  TabSessionSourceTest() = default;
  ~TabSessionSourceTest() override = default;

  void SetUp() override {
    Test::SetUp();
    tab_fetcher_ = std::make_unique<TabFetcher>(&session_sync_service_);
    tab_source_ = std::make_unique<TabSessionSource>(&session_sync_service_,
                                                     tab_fetcher_.get());
    EXPECT_CALL(session_sync_service_, GetOpenTabsUIDelegate())
        .WillRepeatedly(Return(&open_tabs_delegate_));

    const base::Time now = base::Time::Now();
    open_tabs_delegate_.local_session()->SetSessionTag(kLocalTabName);
    open_tabs_delegate_.local_session()->SetModifiedTime(now - kTime2);
    AddTabToSession(open_tabs_delegate_.local_session(), kLocalTabName,
                    now - kTime2);

    AddTabToSession(
        open_tabs_delegate_.AddForeignSession(kRemoteTabName1, now - kTime1),
        kRemoteTabName1, now - kTime1);

    AddTabToSession(
        open_tabs_delegate_.AddForeignSession(kRemoteTabName2, now - kTime3),
        kRemoteTabName2, now - kTime3);
  }

  void TearDown() override {
    Test::TearDown();
    tab_source_.reset();
  }

  Tensor GetResult(const std::string& session_tag, const SessionID& tab_id) {
    scoped_refptr<InputContext> input_context =
        base::MakeRefCounted<InputContext>();
    input_context->metadata_args.emplace(
        "session_tag", processing::ProcessedValue(session_tag));
    input_context->metadata_args.emplace(
        "tab_id", processing::ProcessedValue(tab_id.id()));
    proto::SegmentationModelMetadata metadata;
    MetadataWriter writer(&metadata);
    proto::CustomInput* input =
        writer.AddCustomInput(MetadataWriter::CustomInput{
            .tensor_length = 7,
            .fill_policy = proto::CustomInput::FILL_TAB_METRICS,
            .name = "tab"});
    FeatureProcessorState state;
    state.set_input_context_for_testing(input_context);

    base::RunLoop wait;
    Tensor result;
    tab_source_->Process(*input, state,
                         base::BindOnce(
                             [](Tensor* result, base::OnceClosure quit_closure,
                                bool success, Tensor features) {
                               result->swap(features);
                               std::move(quit_closure).Run();
                             },
                             &result, wait.QuitClosure()));
    wait.Run();
    return result;
  }

 protected:
  base::test::TaskEnvironment task_env_;
  MockSessionSyncService session_sync_service_;
  std::unique_ptr<TabFetcher> tab_fetcher_;
  sync_sessions::FakeOpenTabsUIDelegate open_tabs_delegate_;
  std::unique_ptr<TabSessionSource> tab_source_;
};

TEST_F(TabSessionSourceTest, Bucketize) {
  EXPECT_NEAR(TabSessionSource::BucketizeExp(0, /*max_buckets*/ 50), 0, 0.01);
  EXPECT_NEAR(TabSessionSource::BucketizeLinear(0, /*max_buckets*/ 10), 0,
              0.01);
  EXPECT_NEAR(TabSessionSource::BucketizeExp(1, /*max_buckets*/ 50), 1, 0.01);
  EXPECT_NEAR(TabSessionSource::BucketizeLinear(1, /*max_buckets*/ 10), 1,
              0.01);
  EXPECT_NEAR(TabSessionSource::BucketizeExp(5, /*max_buckets*/ 50), 4, 0.01);
  EXPECT_NEAR(TabSessionSource::BucketizeLinear(5, /*max_buckets*/ 10), 5,
              0.01);
  EXPECT_NEAR(TabSessionSource::BucketizeExp(10, /*max_buckets*/ 50), 8, 0.01);
  EXPECT_NEAR(TabSessionSource::BucketizeLinear(10, /*max_buckets*/ 10), 10,
              0.01);
  EXPECT_NEAR(TabSessionSource::BucketizeExp(pow(2, 60), /*max_buckets*/ 50),
              pow(2, 50), 0.01);
  EXPECT_NEAR(TabSessionSource::BucketizeLinear(16, /*max_buckets*/ 10), 10,
              0.01);
}

TEST_F(TabSessionSourceTest, ProcessLocal) {
  const sync_sessions::SyncedSession* local_session = nullptr;
  ASSERT_TRUE(session_sync_service_.GetOpenTabsUIDelegate()->GetLocalSession(
      &local_session));
  auto& picked_tab =
      local_session->windows.begin()->second->wrapped_window.tabs[0];
  const base::TimeDelta kNavTime1 = base::Seconds(40);
  const base::TimeDelta kNavTime2 = base::Seconds(25);
  picked_tab->navigations.emplace_back();
  picked_tab->navigations.back().set_timestamp(base::Time::Now() - kNavTime1);
  picked_tab->navigations.emplace_back();
  picked_tab->navigations.back().set_timestamp(base::Time::Now() - kNavTime2);
  picked_tab->navigations.back().set_transition_type(
      ui::PAGE_TRANSITION_AUTO_SUBFRAME);
  picked_tab->current_navigation_index = 1;
  SessionID id = picked_tab->tab_id;

  Tensor result = GetResult(local_session->GetSessionTag(), id);
  EXPECT_NEAR(result[TabSessionSource::kInputTimeSinceModifiedSec].float_val,
              TabSessionSource::BucketizeExp(kTime2.InSecondsF(), 50), 0.001);
  EXPECT_NEAR(result[TabSessionSource::kInputTimeSinceLastNavSec].float_val,
              TabSessionSource::BucketizeExp(kNavTime2.InSecondsF(), 50),
              0.001);
  EXPECT_NEAR(result[TabSessionSource::kInputTimeSinceFirstNavSec].float_val,
              TabSessionSource::BucketizeExp(kNavTime1.InSecondsF(), 50),
              0.001);
  EXPECT_NEAR(result[TabSessionSource::kInputLastTransitionType].float_val,
              static_cast<int>(ui::PAGE_TRANSITION_AUTO_SUBFRAME), 0.001);
  EXPECT_NEAR(result[TabSessionSource::kInputTabRankInSession].float_val, 0,
              0.001);
  EXPECT_NEAR(result[TabSessionSource::kInputSessionRank].float_val, 1, 0.001);
}

TEST_F(TabSessionSourceTest, ProcessForeign) {
  std::vector<const sync_sessions::SyncedSession*> foreign_sessions;
  ASSERT_TRUE(
      session_sync_service_.GetOpenTabsUIDelegate()->GetAllForeignSessions(
          &foreign_sessions, sync_sessions::OpenTabsUIDelegate::
                                 ForeignSessionFilter::kPresentable));
  const auto* picked_session = foreign_sessions[0];
  auto& picked_tab =
      picked_session->windows.begin()->second->wrapped_window.tabs[0];
  const base::TimeDelta kNavTime1 = base::Seconds(40);
  picked_tab->navigations.emplace_back();
  picked_tab->navigations.back().set_timestamp(base::Time::Now() - kNavTime1);
  picked_tab->current_navigation_index = 1;
  SessionID id = picked_tab->tab_id;

  Tensor result = GetResult(picked_session->GetSessionTag(), id);
  EXPECT_NEAR(result[TabSessionSource::kInputTimeSinceModifiedSec].float_val,
              TabSessionSource::BucketizeExp(kTime3.InSecondsF(), 50), 0.001);
  EXPECT_NEAR(result[TabSessionSource::kInputTimeSinceLastNavSec].float_val,
              TabSessionSource::BucketizeExp(kNavTime1.InSecondsF(), 50),
              0.001);
  EXPECT_NEAR(result[TabSessionSource::kInputTimeSinceFirstNavSec].float_val,
              TabSessionSource::BucketizeExp(kNavTime1.InSecondsF(), 50),
              0.001);
  EXPECT_NEAR(result[TabSessionSource::kInputLastTransitionType].float_val,
              static_cast<int>(ui::PAGE_TRANSITION_TYPED), 0.001);
  EXPECT_NEAR(result[TabSessionSource::kInputTabRankInSession].float_val, 0,
              0.001);
  EXPECT_NEAR(result[TabSessionSource::kInputSessionRank].float_val, 0, 0.001);
}

// Verifies that in-session ranking for a local tab counts newer tabs in the
// local session via `GetLocalSession()`.
TEST_F(TabSessionSourceTest, ProcessLocalTabRanksMultipleLocalTabs) {
  const sync_sessions::SyncedSession* local_session = nullptr;
  ASSERT_TRUE(session_sync_service_.GetOpenTabsUIDelegate()->GetLocalSession(
      &local_session));
  ASSERT_NE(local_session, nullptr);
  ASSERT_EQ(local_session->windows.size(), 1u);
  const SessionID older_tab_id =
      local_session->windows.begin()->second->wrapped_window.tabs[0]->tab_id;

  // Add a newer second tab to the local session so the original tab ranks
  // behind it (`tab_rank_in_session == 1`).
  AddTabToSession(open_tabs_delegate_.local_session(), "local_newer",
                  base::Time::Now() - kTime3);

  Tensor result = GetResult(local_session->GetSessionTag(), older_tab_id);
  EXPECT_NEAR(result[TabSessionSource::kInputTimeSinceModifiedSec].float_val,
              TabSessionSource::BucketizeExp(kTime2.InSecondsF(), 50), 0.001);
  EXPECT_NEAR(result[TabSessionSource::kInputTabRankInSession].float_val, 1,
              0.001);
  EXPECT_NEAR(result[TabSessionSource::kInputSessionRank].float_val, 1, 0.001);
}

// Verifies that missing or invalid local and foreign tab IDs return an empty
// `Tab` and produce default zeroed features without dereferencing null.
TEST_F(TabSessionSourceTest, FindTabAndProcessHandleMissingAndInvalidTabs) {
  const SessionID missing_tab_id = SessionID::NewUnique();
  TabFetcher::Tab missing_local = tab_fetcher_->FindTab(
      TabFetcher::TabEntry(missing_tab_id, kLocalTabName));
  EXPECT_EQ(missing_local.session_tab, nullptr);
  EXPECT_EQ(missing_local.time_since_modified, base::TimeDelta::Max());

  TabFetcher::Tab invalid_local = tab_fetcher_->FindTab(
      TabFetcher::TabEntry(SessionID::InvalidValue(), kLocalTabName));
  EXPECT_EQ(invalid_local.session_tab, nullptr);
  EXPECT_EQ(invalid_local.time_since_modified, base::TimeDelta::Max());

  TabFetcher::Tab missing_foreign = tab_fetcher_->FindTab(
      TabFetcher::TabEntry(missing_tab_id, kRemoteTabName1));
  EXPECT_EQ(missing_foreign.session_tab, nullptr);
  EXPECT_EQ(missing_foreign.time_since_modified, base::TimeDelta::Max());

  Tensor missing_local_result = GetResult(kLocalTabName, missing_tab_id);
  EXPECT_EQ(missing_local_result.size(),
            static_cast<size_t>(TabSessionSource::kNumInputs));
  EXPECT_NEAR(missing_local_result[TabSessionSource::kInputTimeSinceModifiedSec]
                  .float_val,
              0.0f, 0.001);

  Tensor missing_foreign_result = GetResult(kRemoteTabName1, missing_tab_id);
  EXPECT_EQ(missing_foreign_result.size(),
            static_cast<size_t>(TabSessionSource::kNumInputs));
  EXPECT_NEAR(
      missing_foreign_result[TabSessionSource::kInputTimeSinceModifiedSec]
          .float_val,
      0.0f, 0.001);
}

// Verifies that processing a tab handles a null `OpenTabsUIDelegate` without
// crashing.
TEST_F(TabSessionSourceTest, ProcessHandlesNullOpenTabsUIDelegate) {
  EXPECT_CALL(session_sync_service_, GetOpenTabsUIDelegate())
      .WillRepeatedly(Return(nullptr));

  Tensor result = GetResult(kLocalTabName, SessionID::NewUnique());
  EXPECT_EQ(result.size(), static_cast<size_t>(TabSessionSource::kNumInputs));
  EXPECT_NEAR(result[TabSessionSource::kInputTimeSinceModifiedSec].float_val,
              0.0f, 0.001);
}

}  // namespace segmentation_platform::processing
