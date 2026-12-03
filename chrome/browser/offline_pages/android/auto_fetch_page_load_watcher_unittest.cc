// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/offline_pages/android/auto_fetch_page_load_watcher.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/offline_pages/android/offline_page_auto_fetcher_service.h"
#include "chrome/browser/offline_pages/android/offline_page_auto_fetcher_service_factory.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#include "chrome/browser/ui/android/tab_model/tab_model_observer.h"
#include "chrome/browser/ui/android/tab_model/tab_model_test_helper.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/offline_pages/core/auto_fetch.h"
#include "components/offline_pages/core/background/request_coordinator_stub_taco.h"
#include "components/offline_pages/core/client_namespace_constants.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/render_frame_host_test_support.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_web_contents_factory.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace offline_pages {
namespace {
using ::offline_pages::auto_fetch_internal::AndroidTabFinder;
using ::offline_pages::auto_fetch_internal::InternalImpl;
using ::offline_pages::auto_fetch_internal::RequestInfo;
using ::offline_pages::auto_fetch_internal::TabInfo;
using ::testing::_;

constexpr int kDefaultTabId = 123;

GURL TestURL() {
  return GURL("http://www.url.com");
}
GURL OtherURL() {
  return GURL("http://other.com");
}

RequestInfo TestInfo(
    int64_t id,
    const GURL& url = TestURL(),
    SavePageRequest::AutoFetchNotificationState notification_state =
        SavePageRequest::AutoFetchNotificationState::kUnknown) {
  RequestInfo info;
  info.request_id = id;
  info.url = url;
  info.notification_state = notification_state;
  info.metadata.android_tab_id = kDefaultTabId;
  return info;
}

class MockAutoFetchNotifier : public AutoFetchNotifier {
 public:
  MOCK_METHOD1(NotifyInProgress, void(int in_flight_count));
  MOCK_METHOD1(InProgressCountChanged, void(int in_flight_count));
};

class FakeInternalImplDelegate : public InternalImpl::Delegate {
 public:
  ~FakeInternalImplDelegate() override = default;
  void SetNotificationStateToShown(int64_t request_id) override {
    set_notification_state_requests.push_back(request_id);
  }
  void RemoveRequests(const std::vector<int64_t>& request_ids) override {
    removed_requests.insert(removed_requests.end(), request_ids.begin(),
                            request_ids.end());
  }

  std::vector<int64_t> removed_requests;
  std::vector<int64_t> set_notification_state_requests;
};

// Note that TabAndroid doesn't work in unit tests, so this stubs out access to
// tab information.
class StubTabFinder : public AndroidTabFinder {
 public:
  ~StubTabFinder() override = default;

  // AndroidTabFinder.
  std::map<int, TabInfo> FindAndroidTabs(
      std::vector<int> android_tab_ids) override {
    std::map<int, TabInfo> result;
    for (const int tab_id : android_tab_ids) {
      if (tabs_.count(tab_id)) {
        result[tab_id] = TabInfo{tab_id, tabs_[tab_id]};
      }
    }
    return result;
  }

  std::optional<TabInfo> FindNavigationTab(
      content::WebContents* web_contents) override {
    if (!tabs_.count(current_tab_id_))
      return std::nullopt;
    return TabInfo{current_tab_id_, tabs_[current_tab_id_]};
  }

  // Methods to alter stub behavior.
  void SetTabs(std::map<int, GURL> tab_urls) { tabs_ = std::move(tab_urls); }
  void SetCurrentTabId(int tab_id) { current_tab_id_ = tab_id; }

 private:
  std::map<int, GURL> tabs_;
  // ID of the current tab to return from FindNavigationTab.
  int current_tab_id_ = kDefaultTabId;
};

// Note: This unittest doesn't attempt to directly test
// |AutoFetchPageLoadWatcher| because the set-up is difficult, especially for
// testing various call orderings. Additionally, TabAndroid can't be tested
// in a unit test. Instead, see OfflinePageAutoFetchTest.java for coverage.
class AutoFetchInternalImplTest : public testing::Test {
 public:
 protected:
  // A WebContents* is needed for some |InternalImpl| methods, but nullptr is
  // sufficient because |StubTabFinder| doesn't inspect the value.
  const raw_ptr<content::WebContents> web_contents_ = nullptr;
  MockAutoFetchNotifier notifier_;
  FakeInternalImplDelegate delegate_;
  raw_ptr<StubTabFinder> tab_finder_ = new StubTabFinder;
  InternalImpl impl_{&notifier_, &delegate_,
                     base::WrapUnique(tab_finder_.get())};
};

TEST_F(AutoFetchInternalImplTest, NoInitialization) {
  // Just verify there is no crash.
  impl_.SuccessfulPageNavigation(TestURL());
  impl_.NavigationFrom(TestURL(), web_contents_);
}

TEST_F(AutoFetchInternalImplTest, RemoveRequestOnSuccessfulNavigation) {
  impl_.TabModelReady();
  tab_finder_->SetTabs(std::map<int, GURL>{{kDefaultTabId, TestURL()}});
  impl_.RequestListInitialized(
      std::vector<RequestInfo>{TestInfo(1, TestURL())});
  impl_.SuccessfulPageNavigation(TestURL());

  EXPECT_EQ(std::vector<int64_t>({1}), delegate_.removed_requests);
}

TEST_F(AutoFetchInternalImplTest,
       RemoveRequestOnSuccessfulNavigationBeforeInitialization) {
  impl_.TabModelReady();
  tab_finder_->SetTabs(std::map<int, GURL>{{kDefaultTabId, TestURL()}});
  impl_.SuccessfulPageNavigation(TestURL());
  impl_.RequestListInitialized(
      std::vector<RequestInfo>{TestInfo(1, TestURL())});

  EXPECT_EQ(std::vector<int64_t>({1}), delegate_.removed_requests);
}

TEST_F(AutoFetchInternalImplTest,
       RemoveRequestOnSuccessfulNavigationBeforeTabModelReady) {
  impl_.SuccessfulPageNavigation(TestURL());
  impl_.RequestListInitialized(
      std::vector<RequestInfo>{TestInfo(1, TestURL())});
  tab_finder_->SetTabs(std::map<int, GURL>{{kDefaultTabId, TestURL()}});
  impl_.TabModelReady();
  EXPECT_EQ(std::vector<int64_t>({1}), delegate_.removed_requests);
}

// Successful navigation to a URL that we are not auto fetching should not
// remove any requests from the list of in progress auto fetches.
TEST_F(AutoFetchInternalImplTest, SuccessfulNavigationToOtherURL) {
  impl_.TabModelReady();
  tab_finder_->SetTabs(std::map<int, GURL>{{kDefaultTabId, TestURL()}});
  impl_.RequestListInitialized(
      std::vector<RequestInfo>{TestInfo(1, TestURL())});
  impl_.SuccessfulPageNavigation(OtherURL());

  EXPECT_EQ(std::vector<int64_t>(), delegate_.removed_requests);
}

TEST_F(AutoFetchInternalImplTest,
       SuccessfulNavigationToOtherURLBeforeInitialization) {
  impl_.TabModelReady();
  tab_finder_->SetTabs(std::map<int, GURL>{{kDefaultTabId, TestURL()}});
  impl_.SuccessfulPageNavigation(OtherURL());
  impl_.RequestListInitialized(
      std::vector<RequestInfo>{TestInfo(1, TestURL())});

  EXPECT_EQ(std::vector<int64_t>(), delegate_.removed_requests);
}

TEST_F(AutoFetchInternalImplTest, NavigatingFromNotifies) {
  impl_.TabModelReady();
  tab_finder_->SetTabs(std::map<int, GURL>{{kDefaultTabId, TestURL()}});
  impl_.RequestListInitialized(
      std::vector<RequestInfo>{TestInfo(1, TestURL())});

  tab_finder_->SetTabs(std::map<int, GURL>{{kDefaultTabId, OtherURL()}});
  impl_.NavigationFrom(TestURL(), web_contents_);
  EXPECT_EQ(std::vector<int64_t>({1}),
            delegate_.set_notification_state_requests);

  EXPECT_CALL(notifier_, NotifyInProgress(1));
  impl_.SetNotificationStateComplete(1, true);
}

TEST_F(AutoFetchInternalImplTest, CompletedRequestUpdatesInProgressCount) {
  impl_.TabModelReady();
  tab_finder_->SetTabs(std::map<int, GURL>{{kDefaultTabId, TestURL()}});
  impl_.RequestListInitialized(
      std::vector<RequestInfo>{TestInfo(1, TestURL())});
  tab_finder_->SetTabs(std::map<int, GURL>{{kDefaultTabId, OtherURL()}});
  impl_.NavigationFrom(TestURL(), web_contents_);

  EXPECT_CALL(notifier_, InProgressCountChanged(0));
  impl_.RequestRemoved(TestInfo(1, TestURL()));
}

TEST_F(AutoFetchInternalImplTest, NavigatingFromNotifiesTwoRequests) {
  impl_.TabModelReady();
  tab_finder_->SetTabs(std::map<int, GURL>{{kDefaultTabId, TestURL()}});
  impl_.RequestListInitialized(
      {TestInfo(1, TestURL()), TestInfo(2, TestURL())});

  tab_finder_->SetTabs(std::map<int, GURL>{{kDefaultTabId, OtherURL()}});
  impl_.NavigationFrom(TestURL(), web_contents_);
  EXPECT_EQ(std::vector<int64_t>({1, 2}),
            delegate_.set_notification_state_requests);

  EXPECT_CALL(notifier_, NotifyInProgress(2)).Times(2);
  impl_.SetNotificationStateComplete(1, true);
  impl_.SetNotificationStateComplete(2, true);
}

TEST_F(AutoFetchInternalImplTest, NavigatingFromBeforeInitialization) {
  impl_.TabModelReady();
  tab_finder_->SetTabs(std::map<int, GURL>{{kDefaultTabId, OtherURL()}});
  impl_.RequestListInitialized(
      {TestInfo(1, TestURL()), TestInfo(2, TestURL())});

  EXPECT_EQ(std::vector<int64_t>({1, 2}),
            delegate_.set_notification_state_requests);

  EXPECT_CALL(notifier_, NotifyInProgress(2)).Times(2);
  impl_.SetNotificationStateComplete(1, true);
  impl_.SetNotificationStateComplete(2, true);
}

TEST_F(AutoFetchInternalImplTest, TabCloseNotifies) {
  impl_.TabModelReady();
  tab_finder_->SetTabs(std::map<int, GURL>{{kDefaultTabId, TestURL()}});
  impl_.RequestListInitialized(
      std::vector<RequestInfo>{TestInfo(1, TestURL())});

  impl_.TabClosed(kDefaultTabId);

  EXPECT_EQ(std::vector<int64_t>({1}),
            delegate_.set_notification_state_requests);

  EXPECT_CALL(notifier_, NotifyInProgress(1)).Times(1);
  impl_.SetNotificationStateComplete(1, true);
}

TEST_F(AutoFetchInternalImplTest, RequestRemovedWhileSettingNotificationState) {
  impl_.TabModelReady();
  tab_finder_->SetTabs(std::map<int, GURL>{{kDefaultTabId, OtherURL()}});
  impl_.RequestListInitialized(
      std::vector<RequestInfo>{TestInfo(1, TestURL())});

  EXPECT_EQ(std::vector<int64_t>({1}),
            delegate_.set_notification_state_requests);

  impl_.RequestRemoved({TestInfo(1, TestURL())});

  EXPECT_CALL(notifier_, NotifyInProgress(1)).Times(0);
  impl_.SetNotificationStateComplete(1, false);
}

TEST_F(AutoFetchInternalImplTest, OtherTabClosedDoesNotNotify) {
  impl_.TabModelReady();
  tab_finder_->SetTabs(std::map<int, GURL>{{kDefaultTabId, TestURL()}});
  impl_.RequestListInitialized(
      std::vector<RequestInfo>{TestInfo(1, TestURL())});

  impl_.TabClosed(kDefaultTabId + 1);

  EXPECT_EQ(std::vector<int64_t>(), delegate_.set_notification_state_requests);
}

class TestTabModelWithTabs : public TestTabModel {
 public:
  using TestTabModel::TestTabModel;
  ~TestTabModelWithTabs() override = default;

  TabAndroid* AddTab(int tab_id, const GURL& url) {
    std::unique_ptr<content::WebContents> web_contents =
        content::WebContentsTester::CreateTestWebContents(GetProfile(),
                                                          /*instance=*/nullptr);
    content::WebContentsTester::For(web_contents.get())->NavigateAndCommit(url);
    tabs_.push_back(TabAndroid::CreateForTesting(GetProfile(), tab_id,
                                                 std::move(web_contents)));
    return tabs_.back().get();
  }

  int GetTabCount() const override {
    return tabs_.empty() ? TestTabModel::GetTabCount()
                         : static_cast<int>(tabs_.size());
  }

  TabAndroid* GetTabAt(int index) const override {
    if (index >= 0 && index < static_cast<int>(tabs_.size())) {
      return tabs_[index].get();
    }
    return nullptr;
  }

 private:
  std::vector<std::unique_ptr<TabAndroid>> tabs_;
};

// Tests |AutoFetchPageLoadWatcher|'s tab model observation and tab-closure
// notification behavior, with real TabModelList registration.
class AutoFetchPageLoadWatcherTabModelTest : public testing::Test {
 public:
  AutoFetchPageLoadWatcherTabModelTest() = default;

  void SetUp() override {
    request_coordinator_taco_.CreateRequestCoordinator();
  }

  void TearDown() override {
    watcher_.reset();
    for (TabModel* model : registered_models_) {
      TabModelList::RemoveTabModel(model);
    }
    registered_models_.clear();
    models_.clear();
    task_environment_.RunUntilIdle();
  }

  TestTabModelWithTabs* AddTabModel(
      Profile* profile,
      TabModel::TabModelType type = TabModel::TabModelType::kStandard) {
    models_.push_back(std::make_unique<TestTabModelWithTabs>(
        profile, chrome::android::ActivityType::kTabbed, type));
    TabModelList::AddTabModel(models_.back().get());
    registered_models_.push_back(models_.back().get());
    return models_.back().get();
  }

  void RemoveTabModel(TestTabModel* model) {
    TabModelList::RemoveTabModel(model);
    std::erase(registered_models_, model);
  }

  void CreateWatcher() {
    watcher_ = std::make_unique<AutoFetchPageLoadWatcher>(
        &profile_, &notifier_, request_coordinator_taco_.request_coordinator());
  }

  AddRequestResult ScheduleAutoFetchRequest(int tab_id, const GURL& url) {
    RequestCoordinator::SavePageLaterParams params;
    params.url = url;
    params.client_id =
        auto_fetch::MakeClientId(auto_fetch::ClientIdMetadata(tab_id));
    params.user_requested = false;
    base::test::TestFuture<AddRequestResult> add_result;
    request_coordinator_taco_.request_coordinator()->SavePageLater(
        params, add_result.GetCallback());
    return add_result.Get();
  }

 protected:
  explicit AutoFetchPageLoadWatcherTabModelTest(
      const std::vector<base::test::FeatureRef>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features = {})
      : feature_list_(enabled_features, disabled_features) {}

  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  TestingProfile other_profile_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  RequestCoordinatorStubTaco request_coordinator_taco_;
  MockAutoFetchNotifier notifier_;
  std::vector<std::unique_ptr<TestTabModelWithTabs>> models_;
  std::vector<raw_ptr<TabModel>> registered_models_;
  std::unique_ptr<AutoFetchPageLoadWatcher> watcher_;
};

// The watcher observes every regular tab model of its profile, e.g. one per
// window, including ones added later, until they are removed. It never
// observes those of another profile or of the profile's off-the-record profile.
TEST_F(AutoFetchPageLoadWatcherTabModelTest,
       ObservesEveryTabModelOfOwnProfile) {
  TestTabModel* other_profile_model = AddTabModel(&other_profile_);
  TestTabModel* otr_model =
      AddTabModel(profile_.GetPrimaryOTRProfile(/*create_if_needed=*/true));
  TestTabModel* empty_model =
      AddTabModel(&profile_, TabModel::TabModelType::kEmpty);
  TestTabModel* headless_model =
      AddTabModel(&profile_, TabModel::TabModelType::kHeadless);
  TestTabModel* first_window_model = AddTabModel(&profile_);
  TestTabModel* second_window_model = AddTabModel(&profile_);
  CreateWatcher();

  // Observers are registered in a posted task.
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return second_window_model->GetObserver() != nullptr; }));
  EXPECT_NE(nullptr, first_window_model->GetObserver());
  EXPECT_EQ(nullptr, other_profile_model->GetObserver());
  EXPECT_EQ(nullptr, otr_model->GetObserver());
  EXPECT_EQ(nullptr, empty_model->GetObserver());
  EXPECT_EQ(nullptr, headless_model->GetObserver());

  TestTabModel* third_window_model = AddTabModel(&profile_);
  TestTabModel* other_profile_second_model = AddTabModel(&other_profile_);
  EXPECT_NE(nullptr, third_window_model->GetObserver());
  EXPECT_EQ(nullptr, other_profile_second_model->GetObserver());

  RemoveTabModel(second_window_model);
  EXPECT_EQ(nullptr, second_window_model->GetObserver());
  EXPECT_NE(nullptr, first_window_model->GetObserver());
  EXPECT_NE(nullptr, third_window_model->GetObserver());

  watcher_.reset();
  EXPECT_EQ(nullptr, first_window_model->GetObserver());
  EXPECT_EQ(nullptr, third_window_model->GetObserver());
}

class AutoFetchPageLoadWatcherTabClosureTest
    : public AutoFetchPageLoadWatcherTabModelTest,
      public testing::WithParamInterface<bool> {
 protected:
  AutoFetchPageLoadWatcherTabClosureTest()
      : AutoFetchPageLoadWatcherTabModelTest(
            GetParam()
                ? std::vector<
                      base::test::FeatureRef>{chrome::android::
                                                  kUndoableTabClosureRework}
                : std::vector<base::test::FeatureRef>{},
            GetParam() ? std::vector<base::test::FeatureRef>{}
                       : std::vector<base::test::FeatureRef>{
                             chrome::android::kUndoableTabClosureRework}) {}
};

TEST_P(AutoFetchPageLoadWatcherTabClosureTest, OnFinishingTabClosure) {
  TestTabModelWithTabs* model = AddTabModel(&profile_);
  TabAndroid* tab = model->AddTab(kDefaultTabId, TestURL());
  ASSERT_EQ(AddRequestResult::SUCCESS,
            ScheduleAutoFetchRequest(kDefaultTabId, TestURL()));

  EXPECT_CALL(notifier_, NotifyInProgress(_)).Times(0);
  CreateWatcher();
  ASSERT_TRUE(
      base::test::RunUntil([&] { return model->GetObserver() != nullptr; }));
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&notifier_);

  if (GetParam()) {
    EXPECT_CALL(notifier_, NotifyInProgress(1)).Times(1);
  } else {
    EXPECT_CALL(notifier_, NotifyInProgress(_)).Times(0);
  }
  model->GetObserver()->OnFinishingTabClosure(
      tab, TabModel::TabClosingSource::UNKNOWN);
  task_environment_.RunUntilIdle();
}

INSTANTIATE_TEST_SUITE_P(All,
                         AutoFetchPageLoadWatcherTabClosureTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "ReworkEnabled"
                                             : "ReworkDisabled";
                         });

}  // namespace
}  // namespace offline_pages
