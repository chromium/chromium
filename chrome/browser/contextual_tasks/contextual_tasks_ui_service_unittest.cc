// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"

#include <memory>
#include <utility>

#include "base/containers/flat_map.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/uuid.h"
#include "chrome/browser/companion/text_finder/text_finder_manager.h"
#include "chrome/browser/contextual_search/contextual_search_service_factory.h"
#include "chrome/browser/contextual_search/contextual_search_web_contents_helper.h"
#include "chrome/browser/contextual_tasks/active_task_context_provider.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_cookie_synchronizer.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_side_panel_coordinator.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_types.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_test_base.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_window_tracker.h"
#include "chrome/browser/contextual_tasks/mock_contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/mock_contextual_tasks_panel_host.h"
#include "chrome/browser/contextual_tasks/mock_contextual_tasks_ui_service_delegate.h"
#include "chrome/browser/contextual_tasks/site_exclusion_detail.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/tab_list/mock_tab_list_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/testing_profile.h"
#include "components/contextual_search/contextual_search_metrics_recorder.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_search/input_state_model.h"
#include "components/contextual_search/mock_contextual_search_session_handle.h"
#include "components/contextual_tasks/public/contextual_tasks_service.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/host_override.h"
#include "components/contextual_tasks/public/mock_contextual_tasks_service.h"
#include "components/contextual_tasks/public/prefs.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/prefs/testing_pref_service.h"
#include "components/search_engines/search_terms_data.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/access_token_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/visibility.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "net/base/url_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "third_party/omnibox_proto/chrome_aim_entry_point.pb.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "ui/android/view_android.h"
#include "ui/native_theme/mock_os_settings_provider.h"
#include "ui/native_theme/native_theme.h"
#else
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_thread_observer.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_web_contents_user_data.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#endif

using testing::_;
using testing::NiceMock;
using testing::Return;
using testing::ReturnRef;

class ContextualTasksUI;

namespace content {
class WebContents;
}  // namespace content

namespace contextual_tasks {

namespace {

#if BUILDFLAG(IS_ANDROID)
class ScopedDesktopAndroidForTesting {
 public:
  explicit ScopedDesktopAndroidForTesting(bool is_desktop) {
    base::android::device_info::set_is_desktop_for_testing(is_desktop);
  }
  ~ScopedDesktopAndroidForTesting() {
    base::android::device_info::reset_is_desktop_for_testing();
  }
};
#else
class ScopedDesktopAndroidForTesting {
 public:
  explicit ScopedDesktopAndroidForTesting(bool is_desktop) {}
};
#endif

class MockActiveTaskContextProvider : public ActiveTaskContextProvider {
 public:
  MOCK_METHOD(void, AddObserver, (Observer * observer), (override));
  MOCK_METHOD(void, RemoveObserver, (Observer * observer), (override));
  MOCK_METHOD(void, RefreshContext, (), (override));
  MOCK_METHOD(void,
              SetContextualTasksPanelController,
              (ContextualTasksPanelController*),
              (override));
  MOCK_METHOD(void,
              AddLocalTabUnderline,
              (tabs::TabHandle, content::WebContents*),
              (override));
  MOCK_METHOD(void,
              RemoveLocalTabUnderline,
              (tabs::TabHandle, content::WebContents*),
              (override));
  MOCK_METHOD(void, ClearAllLocalTabUnderlines, (), (override));
};

}  // namespace

class ContextualTasksUiServiceTest : public ContextualTasksUiServiceTestBase {
 public:
  explicit ContextualTasksUiServiceTest(
      base::test::TaskEnvironment::TimeSource time_source =
          base::test::TaskEnvironment::TimeSource::SYSTEM_TIME)
      : ContextualTasksUiServiceTestBase(time_source) {}
};

class ContextualTasksUiServiceTestWithMockTime
    : public ContextualTasksUiServiceTest {
 public:
  ContextualTasksUiServiceTestWithMockTime()
      : ContextualTasksUiServiceTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
};

class ContextualTasksUiServiceTestParameterized
    : public ContextualTasksUiServiceTest,
      public testing::WithParamInterface<
          base::test::TaskEnvironment::TimeSource> {
 public:
  ContextualTasksUiServiceTestParameterized()
      : ContextualTasksUiServiceTest(GetParam()) {}
};

TEST_P(ContextualTasksUiServiceTestParameterized, GetAccessToken_Success) {
  identity_test_env_->MakePrimaryAccountAvailable(
      "test@example.com", signin::ConsentLevel::kSignin);
  base::test::TestFuture<const std::string&> token_future;
  real_service_->GetAccessToken(token_future.GetCallback(), nullptr);

  identity_test_env_->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "access_token", base::Time::Now() + base::Hours(1));
  EXPECT_EQ(token_future.Get(), "access_token");
}

TEST_P(ContextualTasksUiServiceTestParameterized, GetAccessToken_NotSignedIn) {
  base::HistogramTester histogram_tester;
  base::test::TestFuture<const std::string&> token_future;
  real_service_->GetAccessToken(token_future.GetCallback(), nullptr);
  EXPECT_EQ(token_future.Get(), "");

  // The token fetch itself is skipped, but the attempt is still recorded as an
  // OAuth failure so the dashboards keep reporting signed-out demand.
  histogram_tester.ExpectUniqueSample("ContextualTasks.OAuth.Start.All", true,
                                      1);
  histogram_tester.ExpectTotalCount("ContextualTasks.OAuth.Start.AimNavigation",
                                    0);
  histogram_tester.ExpectUniqueSample("ContextualTasks.OAuth.Success.All",
                                      false, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.OAuth.Success.AimNavigation", 0);
  histogram_tester.ExpectUniqueSample("ContextualTasks.OAuth.TriesCount.All", 1,
                                      1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.OAuth.TriesCountBeforeFailure.All", 1, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.OAuth.TriesCountBeforeSuccess.All", 0);
}

TEST_P(ContextualTasksUiServiceTestParameterized,
       GetAccessToken_TransientError_Retries) {
  if (GetParam() == base::test::TaskEnvironment::TimeSource::SYSTEM_TIME) {
    GTEST_SKIP() << "Retries won't work on SYSTEM_TIME";
  }

  identity_test_env_->MakePrimaryAccountAvailable(
      "test@example.com", signin::ConsentLevel::kSignin);
  base::test::TestFuture<const std::string&> token_future;
  real_service_->GetAccessToken(token_future.GetCallback(), nullptr);

  // First request fails with a transient error.
  // Since we ignore the first 2 errors, this should retry immediately.
  identity_test_env_->WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      GoogleServiceAuthError::FromConnectionError(net::ERR_FAILED));

  // Second request also fails with a transient error.
  // This should also retry immediately.
  identity_test_env_->WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      GoogleServiceAuthError::FromConnectionError(net::ERR_FAILED));

  // Third request fails with a transient error.
  // Now we should apply backoff (150ms delay).
  identity_test_env_->WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      GoogleServiceAuthError::FromConnectionError(net::ERR_FAILED));

  // The service should retry after delay. Fast forward by less than 150ms
  // first.
  task_environment()->FastForwardBy(base::Milliseconds(100));
  EXPECT_FALSE(identity_test_env_->IsAccessTokenRequestPending());

  // Fast forward the rest of the way.
  task_environment()->FastForwardBy(base::Milliseconds(100));

  // Fourth request succeeds.
  identity_test_env_->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "access_token", base::Time::Now() + base::Hours(1));

  EXPECT_EQ(token_future.Get(), "access_token");
}

TEST_P(ContextualTasksUiServiceTestParameterized,
       GetAccessToken_PersistentError) {
  identity_test_env_->MakePrimaryAccountAvailable(
      "test@example.com", signin::ConsentLevel::kSignin);
  base::test::TestFuture<const std::string&> token_future;
  real_service_->GetAccessToken(token_future.GetCallback(), nullptr);

  // First request fails with a persistent error.
  identity_test_env_->WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::UNKNOWN));

  // The service should NOT retry.
  EXPECT_EQ(token_future.Get(), "");
}

#if !BUILDFLAG(IS_ANDROID)
TEST_P(ContextualTasksUiServiceTestParameterized,
       HandleNavigation_NewTabAllowed_TracksWindow_Timeout) {
  if (GetParam() == base::test::TaskEnvironment::TimeSource::SYSTEM_TIME) {
    GTEST_SKIP() << "Timeout won't work on SYSTEM_TIME";
  }

  GURL navigated_url(kTestUrl);
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_web_content_url);

  ContextualTaskId task_id(base::Uuid::GenerateRandomV4());
  GURL source_url =
      net::AppendQueryParameter(host_web_content_url, kTaskQueryParam,
                                task_id.value().AsLowercaseString());
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(source_url);

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));

  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(navigated_url, true), web_contents.get(),
      /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/true,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  const auto& trackers = service_for_nav_->window_trackers_for_testing();
  ASSERT_EQ(1U, trackers.size());
  EXPECT_EQ(task_id, trackers[0]->task_id());

  // Fast forward time by 10 seconds.
  task_environment()->FastForwardBy(base::Seconds(10));

  // The tracker should be destroyed.
  EXPECT_EQ(0U, service_for_nav_->window_trackers_for_testing().size());
}
#endif

INSTANTIATE_TEST_SUITE_P(
    All,
    ContextualTasksUiServiceTestParameterized,
    testing::Values(base::test::TaskEnvironment::TimeSource::SYSTEM_TIME,
                    base::test::TaskEnvironment::TimeSource::MOCK_TIME));

TEST_F(ContextualTasksUiServiceTest,
       OnNavigationToAiPageIntercepted_TriggersTokenFetch) {
  identity_test_env_->MakePrimaryAccountAvailable(
      "test@example.com", signin::ConsentLevel::kSignin);

  GURL intercepted_url("https://google.com/search?udm=50&q=test+query");

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      web_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));
  base::WeakPtrFactory weak_factory(&tab);

  ContextualTask task(base::Uuid::GenerateRandomV4());
  EXPECT_CALL(*contextual_tasks_service_, CreateTaskFromUrl(intercepted_url))
      .WillOnce(Return(task));
  EXPECT_CALL(*contextual_tasks_service_,
              AssociateTabWithTask(
                  task.GetTaskId(),
                  sessions::SessionTabHelper::IdForTab(web_contents.get())))
      .Times(1);

  real_service_->OnNavigationToAiPageIntercepted(
      intercepted_url, weak_factory.GetWeakPtr(),
      /*is_to_new_tab=*/false, ui::PAGE_TRANSITION_LINK);

  EXPECT_TRUE(identity_test_env_->IsAccessTokenRequestPending());
}

TEST_F(ContextualTasksUiServiceTest,
       OnNavigationToAiPageIntercepted_SkipsTokenFetchWhenSignedOut) {
  // Do not make primary account available (signed out).
  GURL intercepted_url("https://google.com/search?udm=50&q=test+query");

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      web_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));
  base::WeakPtrFactory weak_factory(&tab);

  ContextualTask task(base::Uuid::GenerateRandomV4());
  EXPECT_CALL(*contextual_tasks_service_, CreateTaskFromUrl(intercepted_url))
      .WillOnce(Return(task));
  EXPECT_CALL(*contextual_tasks_service_,
              AssociateTabWithTask(
                  task.GetTaskId(),
                  sessions::SessionTabHelper::IdForTab(web_contents.get())))
      .Times(1);

  base::HistogramTester histogram_tester;
  real_service_->OnNavigationToAiPageIntercepted(
      intercepted_url, weak_factory.GetWeakPtr(),
      /*is_to_new_tab=*/false, ui::PAGE_TRANSITION_LINK);

  // No token fetcher is created for a signed-out user, but the attempt is
  // still recorded as an OAuth failure so the dashboards keep reporting
  // signed-out demand.
  EXPECT_FALSE(identity_test_env_->IsAccessTokenRequestPending());
  histogram_tester.ExpectUniqueSample("ContextualTasks.OAuth.Start.All", true,
                                      1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.OAuth.Start.AimNavigation", true, 1);
  histogram_tester.ExpectUniqueSample("ContextualTasks.OAuth.Success.All",
                                      false, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.OAuth.Success.AimNavigation", false, 1);
}

TEST_F(ContextualTasksUiServiceTest, ShouldShowOauthErrorDialog) {
#if BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList scoped_feature_list(
      kAllowSignedOutUserInDesktopAndroid);
#endif
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  // Suppressed for a consistently signed-out side panel that admits signed-out
  // users, and for a null WebContents.
  EXPECT_FALSE(
      real_service_->ShouldShowOauthErrorDialogForTesting(web_contents.get()));
  EXPECT_FALSE(real_service_->ShouldShowOauthErrorDialogForTesting(nullptr));

  // Shown when signed in with valid credentials.
  identity_test_env_->MakePrimaryAccountAvailable(
      "test@example.com", signin::ConsentLevel::kSignin);
  EXPECT_TRUE(
      real_service_->ShouldShowOauthErrorDialogForTesting(web_contents.get()));

  // Shown if the WebContents was initialized while signed out and the user
  // subsequently signed in (or vice versa), prompting a reload.
  ON_CALL(*service_for_nav_, IsSignedInForWebContentsOnInit(web_contents.get()))
      .WillByDefault(Return(false));
  ON_CALL(*service_for_nav_, IsSignedInToBrowserWithValidCredentials())
      .WillByDefault(Return(true));
  EXPECT_TRUE(service_for_nav_->ShouldShowOauthErrorDialogForTesting(
      web_contents.get()));

  ON_CALL(*service_for_nav_, IsSignedInForWebContentsOnInit(web_contents.get()))
      .WillByDefault(Return(true));
  ON_CALL(*service_for_nav_, IsSignedInToBrowserWithValidCredentials())
      .WillByDefault(Return(false));
  EXPECT_TRUE(service_for_nav_->ShouldShowOauthErrorDialogForTesting(
      web_contents.get()));

  ON_CALL(*service_for_nav_, IsSignedInForWebContentsOnInit(web_contents.get()))
      .WillByDefault(Return(false));
  ON_CALL(*service_for_nav_, IsSignedInToBrowserWithValidCredentials())
      .WillByDefault(Return(false));
  EXPECT_FALSE(service_for_nav_->ShouldShowOauthErrorDialogForTesting(
      web_contents.get()));
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(ContextualTasksUiServiceTest,
       ShouldShowOauthErrorDialog_SignedOutDisabledOnDesktopAndroid) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      kAllowSignedOutUserInDesktopAndroid);
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  EXPECT_TRUE(
      real_service_->ShouldShowOauthErrorDialogForTesting(web_contents.get()));
}
#endif

TEST_F(ContextualTasksUiServiceTestWithMockTime, OAuthMetrics_AimNavigation) {
  base::HistogramTester histogram_tester;

  identity_test_env_->MakePrimaryAccountAvailable(
      "test@example.com", signin::ConsentLevel::kSignin);

  GURL intercepted_url("https://google.com/search?udm=50&q=test+query");
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      web_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));
  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));
  base::WeakPtrFactory weak_factory(&tab);

  ContextualTask task(base::Uuid::GenerateRandomV4());
  EXPECT_CALL(*contextual_tasks_service_, CreateTaskFromUrl(intercepted_url))
      .WillOnce(Return(task));
  EXPECT_CALL(*contextual_tasks_service_,
              AssociateTabWithTask(
                  task.GetTaskId(),
                  sessions::SessionTabHelper::IdForTab(web_contents.get())))
      .Times(1);

  // Trigger early fetch (AimNavigation).
  real_service_->OnNavigationToAiPageIntercepted(
      intercepted_url, weak_factory.GetWeakPtr(),
      /*is_to_new_tab=*/false, ui::PAGE_TRANSITION_LINK);

  // Respond with token to complete the fetch.
  identity_test_env_->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "fake_token", base::Time::Max());

  // Verify metrics recorded to BOTH All and AimNavigation.
  histogram_tester.ExpectUniqueSample("ContextualTasks.OAuth.Start.All", true,
                                      1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.OAuth.Start.AimNavigation", true, 1);

  histogram_tester.ExpectTotalCount("ContextualTasks.OAuth.Latency.All", 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.OAuth.Latency.AimNavigation", 1);

  histogram_tester.ExpectUniqueSample("ContextualTasks.OAuth.TriesCount.All", 1,
                                      1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.OAuth.TriesCount.AimNavigation", 1, 1);

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.OAuth.TriesCountBeforeSuccess.All", 1, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.OAuth.TriesCountBeforeSuccess.AimNavigation", 1, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.OAuth.TriesCountBeforeFailure.All", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.OAuth.TriesCountBeforeFailure.AimNavigation", 0);

  histogram_tester.ExpectUniqueSample("ContextualTasks.OAuth.Success.All", true,
                                      1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.OAuth.Success.AimNavigation", true, 1);

  // Since it was "instant" in mock time, it should be counted as cached.
  histogram_tester.ExpectUniqueSample("ContextualTasks.OAuth.WasCached.All",
                                      true, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.OAuth.WasCached.AimNavigation", true, 1);
}

TEST_F(ContextualTasksUiServiceTestWithMockTime, OAuthMetrics_OtherNavigation) {
  base::HistogramTester histogram_tester;

  identity_test_env_->MakePrimaryAccountAvailable(
      "test@example.com", signin::ConsentLevel::kSignin);

  // Trigger standard fetch (Other).
  base::test::TestFuture<const std::string&> token_future;
  real_service_->GetAccessToken(token_future.GetCallback(), nullptr);

  // Respond with token.
  identity_test_env_->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "fake_token", base::Time::Max());

  EXPECT_EQ(token_future.Get(), "fake_token");

  // Verify metrics recorded to All but NOT AimNavigation.
  histogram_tester.ExpectUniqueSample("ContextualTasks.OAuth.Start.All", true,
                                      1);
  histogram_tester.ExpectTotalCount("ContextualTasks.OAuth.Start.AimNavigation",
                                    0);

  histogram_tester.ExpectTotalCount("ContextualTasks.OAuth.Latency.All", 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.OAuth.Latency.AimNavigation", 0);

  histogram_tester.ExpectUniqueSample("ContextualTasks.OAuth.TriesCount.All", 1,
                                      1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.OAuth.TriesCount.AimNavigation", 0);

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.OAuth.TriesCountBeforeSuccess.All", 1, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.OAuth.TriesCountBeforeSuccess.AimNavigation", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.OAuth.TriesCountBeforeFailure.All", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.OAuth.TriesCountBeforeFailure.AimNavigation", 0);

  histogram_tester.ExpectUniqueSample("ContextualTasks.OAuth.Success.All", true,
                                      1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.OAuth.Success.AimNavigation", 0);

  histogram_tester.ExpectUniqueSample("ContextualTasks.OAuth.WasCached.All",
                                      true, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.OAuth.WasCached.AimNavigation", 0);
}

TEST_F(ContextualTasksUiServiceTest, OAuthMetrics_PersistentError) {
  base::HistogramTester histogram_tester;

  identity_test_env_->MakePrimaryAccountAvailable(
      "test@example.com", signin::ConsentLevel::kSignin);

  base::test::TestFuture<const std::string&> token_future;
  real_service_->GetAccessToken(token_future.GetCallback(), nullptr);

  // First request fails with a persistent error.
  identity_test_env_->WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::UNKNOWN));

  EXPECT_EQ(token_future.Get(), "");

  // Verify metrics recorded to All but NOT AimNavigation.
  histogram_tester.ExpectTotalCount("ContextualTasks.OAuth.Latency.All", 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.OAuth.Latency.AimNavigation", 0);

  histogram_tester.ExpectUniqueSample("ContextualTasks.OAuth.TriesCount.All", 1,
                                      1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.OAuth.TriesCount.AimNavigation", 0);

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.OAuth.TriesCountBeforeFailure.All", 1, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.OAuth.TriesCountBeforeFailure.AimNavigation", 0);

  histogram_tester.ExpectTotalCount(
      "ContextualTasks.OAuth.TriesCountBeforeSuccess.All", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.OAuth.TriesCountBeforeSuccess.AimNavigation", 0);

  histogram_tester.ExpectUniqueSample("ContextualTasks.OAuth.Success.All",
                                      false, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.OAuth.Success.AimNavigation", 0);

  // WasCached is only recorded on success.
  histogram_tester.ExpectTotalCount("ContextualTasks.OAuth.WasCached.All", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.OAuth.WasCached.AimNavigation", 0);
}

TEST_P(ContextualTasksUiServiceTestParameterized,
       OAuthMetrics_TransientErrorAndSuccess) {
  if (GetParam() == base::test::TaskEnvironment::TimeSource::SYSTEM_TIME) {
    GTEST_SKIP() << "Retries won't work on SYSTEM_TIME";
  }

  base::HistogramTester histogram_tester;

  identity_test_env_->MakePrimaryAccountAvailable(
      "test@example.com", signin::ConsentLevel::kSignin);

  base::test::TestFuture<const std::string&> token_future;
  real_service_->GetAccessToken(token_future.GetCallback(), nullptr);

  // First try fails with transient error.
  // Retries immediately.
  identity_test_env_->WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      GoogleServiceAuthError::FromConnectionError(net::ERR_FAILED));

  // Second try fails with transient error.
  // Retries immediately.
  identity_test_env_->WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      GoogleServiceAuthError::FromConnectionError(net::ERR_FAILED));

  // Third try fails with transient error.
  // Delays 150ms.
  identity_test_env_->WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      GoogleServiceAuthError::FromConnectionError(net::ERR_FAILED));

  // No metrics recorded yet (still retrying).
  histogram_tester.ExpectTotalCount("ContextualTasks.OAuth.Latency.All", 0);

  // Fast forward to trigger retry.
  task_environment()->FastForwardBy(base::Milliseconds(200));

  // Fourth try succeeds.
  identity_test_env_->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "fake_token", base::Time::Max());

  EXPECT_EQ(token_future.Get(), "fake_token");

  // Metrics recorded now.
  histogram_tester.ExpectTotalCount("ContextualTasks.OAuth.Latency.All", 1);

  // Tries count should be 4.
  histogram_tester.ExpectUniqueSample("ContextualTasks.OAuth.TriesCount.All", 4,
                                      1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.OAuth.TriesCountBeforeSuccess.All", 4, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.OAuth.TriesCountBeforeFailure.All", 0);

  histogram_tester.ExpectUniqueSample("ContextualTasks.OAuth.Success.All", true,
                                      1);

  // Since it took some time (>150ms backoff + network time), it might NOT be
  // counted as cached. In our test, we fast-forwarded by 200ms, which is >
  // 50ms, so WasCached should be FALSE.
  histogram_tester.ExpectUniqueSample("ContextualTasks.OAuth.WasCached.All",
                                      false, 1);
}

TEST_F(ContextualTasksUiServiceTest, IsGoogleCaptchaUrl) {
  ON_CALL(*aim_eligibility_service_, IsAimHost(_, _))
      .WillByDefault(
          [](const GURL& url,
             std::optional<contextual_tasks::HostOverride> host_override) {
            return url.host().find(".google.com") != std::string::npos;
          });

  EXPECT_TRUE(service_for_nav_->IsGoogleCaptchaUrl(
      GURL("https://www.google.com/sorry/index?continue=foo")));
  EXPECT_TRUE(service_for_nav_->IsGoogleCaptchaUrl(
      GURL("https://ipv4.google.com/sorry/index?continue=foo")));
  EXPECT_FALSE(service_for_nav_->IsGoogleCaptchaUrl(
      GURL("https://www.google.com/search?q=test")));
  EXPECT_FALSE(service_for_nav_->IsGoogleCaptchaUrl(
      GURL("https://example.com/sorry/index")));
}

TEST_F(ContextualTasksUiServiceTest, IsAiUrl) {
  // When IsAimUrl returns false, IsAiUrl should return false.
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));
  EXPECT_FALSE(service_for_nav_->IsAiUrl(GURL("https://example.com/")));
  EXPECT_FALSE(service_for_nav_->IsAiUrl(GURL("https://google.com/")));

  // When IsAimUrl returns true, IsAiUrl should return true.
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(true));
  EXPECT_TRUE(service_for_nav_->IsAiUrl(GURL("https://g.ai/")));
  EXPECT_TRUE(service_for_nav_->IsAiUrl(GURL("https://www.g.ai/")));
  EXPECT_TRUE(service_for_nav_->IsAiUrl(GURL("http://g.ai/path")));
  EXPECT_TRUE(service_for_nav_->IsAiUrl(GURL("https://example.com/")));
  EXPECT_TRUE(service_for_nav_->IsAiUrl(GURL("https://google.com/")));
}

TEST_F(ContextualTasksUiServiceTest, HandleNavigation_AiPage_ChecksCobrowse) {
  GURL ai_url(kAiPageUrl);
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(true));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_,
              OnNavigationToAiPageIntercepted(ai_url, _, _, _))
      .WillOnce(testing::InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(ai_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  run_loop.Run();
}

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_AiPage_CobrowseIneligible_NoAttachedTab_NotIntercepted) {
  base::test::ScopedFeatureList scoped_feature_list(kContextualTasksSidePanel);
  GURL ai_url(kAiPageUrl);
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(true));
  ON_CALL(*aim_eligibility_service_, IsCobrowseEligible())
      .WillByDefault(Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);

  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(ai_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
}

TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_AiPage_CobrowseIneligible_WithAttachedTab_Intercepted) {
  base::test::ScopedFeatureList scoped_feature_list(kContextualTasksSidePanel);
  GURL ai_url(kAiPageUrl);
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(true));
  ON_CALL(*aim_eligibility_service_, IsCobrowseEligible())
      .WillByDefault(Return(false));

  // Opening in the side panel requires a window with a panel controller.
  NiceMock<MockBrowserWindowInterface> browser;
  NiceMock<MockContextualTasksPanelController> panel_controller(&browser);

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  webui::SetBrowserWindowInterface(web_contents.get(), &browser);
  sessions::SessionTabHelper::CreateForWebContents(
      web_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  auto mock_session = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  contextual_search::FileInfo file_info;
  file_info.tab_session_id =
      sessions::SessionTabHelper::IdForTab(web_contents.get());
  std::vector<contextual_search::FileInfo> submitted_files = {file_info};
  ON_CALL(*mock_session, GetSubmittedContextFileInfos)
      .WillByDefault(Return(submitted_files));

  auto* helper = ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      web_contents.get());
  helper->SetTaskSession(std::nullopt, std::move(mock_session),
                         /*input_state_model=*/nullptr);

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_,
              OnNavigationToAiPageIntercepted(ai_url, _, _, _))
      .WillOnce(testing::InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(ai_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  run_loop.Run();
}

// Without a window, the side panel cannot be opened, so the navigation is not
// intercepted.
TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_AiPage_CobrowseIneligible_WithAttachedTab_NoBrowserWindow_NotIntercepted) {
  base::test::ScopedFeatureList scoped_feature_list(kContextualTasksSidePanel);
  GURL ai_url(kAiPageUrl);
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(true));
  ON_CALL(*aim_eligibility_service_, IsCobrowseEligible())
      .WillByDefault(Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      web_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  auto mock_session = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  contextual_search::FileInfo file_info;
  file_info.tab_session_id =
      sessions::SessionTabHelper::IdForTab(web_contents.get());
  std::vector<contextual_search::FileInfo> submitted_files = {file_info};
  ON_CALL(*mock_session, GetSubmittedContextFileInfos)
      .WillByDefault(Return(submitted_files));

  auto* helper = ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      web_contents.get());
  helper->SetTaskSession(std::nullopt, std::move(mock_session),
                         /*input_state_model=*/nullptr);

  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);

  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(ai_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
}

// Regression test for crbug.com/564580575: a window without a panel controller
// (e.g. an incognito window on Android without a ContextualTasksBridge) cannot
// open the side panel, so the navigation is not intercepted.
TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_AiPage_CobrowseIneligible_WithAttachedTab_NoPanelController_NotIntercepted) {
  base::test::ScopedFeatureList scoped_feature_list(kContextualTasksSidePanel);
  GURL ai_url(kAiPageUrl);
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(true));
  ON_CALL(*aim_eligibility_service_, IsCobrowseEligible())
      .WillByDefault(Return(false));

  NiceMock<MockBrowserWindowInterface> browser;

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  webui::SetBrowserWindowInterface(web_contents.get(), &browser);
  sessions::SessionTabHelper::CreateForWebContents(
      web_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  auto mock_session = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  contextual_search::FileInfo file_info;
  file_info.tab_session_id =
      sessions::SessionTabHelper::IdForTab(web_contents.get());
  std::vector<contextual_search::FileInfo> submitted_files = {file_info};
  ON_CALL(*mock_session, GetSubmittedContextFileInfos)
      .WillByDefault(Return(submitted_files));

  auto* helper = ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      web_contents.get());
  helper->SetTaskSession(std::nullopt, std::move(mock_session),
                         /*input_state_model=*/nullptr);

  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);

  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(ai_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
}

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_AiPage_CobrowseIneligible_WithDifferentTabInContext_NotIntercepted) {
  base::test::ScopedFeatureList scoped_feature_list(kContextualTasksSidePanel);
  GURL ai_url(kAiPageUrl);
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(true));
  ON_CALL(*aim_eligibility_service_, IsCobrowseEligible())
      .WillByDefault(Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      web_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  auto mock_session = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  contextual_search::FileInfo file_info;
  // Use a different tab ID than the active tab's ID.
  file_info.tab_session_id = SessionID::FromSerializedValue(9999);
  std::vector<contextual_search::FileInfo> submitted_files = {file_info};
  ON_CALL(*mock_session, GetSubmittedContextFileInfos)
      .WillByDefault(Return(submitted_files));

  auto* helper = ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      web_contents.get());
  helper->SetTaskSession(std::nullopt, std::move(mock_session),
                         /*input_state_model=*/nullptr);

  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);

  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(ai_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
}

// The signed-out bypass only exists on Android at the desktop form factor;
// elsewhere Lens side panel unification governs signed-out access.
#if BUILDFLAG(IS_ANDROID)
TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_AiPage_SignedOut_WithAttachedTab_DesktopAndroid_Intercepted) {
  ScopedDesktopAndroidForTesting desktop_android(true);
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasksSidePanel, kAllowSignedOutUserInDesktopAndroid}, {});
  GURL ai_url(kAiPageUrl);
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(true));
  ON_CALL(*service_for_nav_, IsSignedInToBrowserWithValidCredentials())
      .WillByDefault(Return(false));
  ON_CALL(*service_for_nav_, IsUrlForPrimaryAccount(_))
      .WillByDefault(Return(false));

  // Opening in the side panel requires a window with a panel controller.
  NiceMock<MockBrowserWindowInterface> browser;
  NiceMock<MockContextualTasksPanelController> panel_controller(&browser);

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  webui::SetBrowserWindowInterface(web_contents.get(), &browser);
  sessions::SessionTabHelper::CreateForWebContents(
      web_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  auto mock_session = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  contextual_search::FileInfo file_info;
  file_info.tab_session_id =
      sessions::SessionTabHelper::IdForTab(web_contents.get());
  std::vector<contextual_search::FileInfo> submitted_files = {file_info};
  ON_CALL(*mock_session, GetSubmittedContextFileInfos)
      .WillByDefault(Return(submitted_files));

  auto* helper = ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      web_contents.get());
  helper->SetTaskSession(std::nullopt, std::move(mock_session),
                         /*input_state_model=*/nullptr);

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_,
              OnNavigationToAiPageIntercepted(ai_url, _, _, _))
      .WillOnce(testing::InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(ai_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  run_loop.Run();
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_AiPage_SignedOut_WithAttachedTab_DesktopAndroid_FlagDisabled_NotIntercepted) {
  ScopedDesktopAndroidForTesting desktop_android(true);
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({kContextualTasksSidePanel},
                                       {kAllowSignedOutUserInDesktopAndroid});
  GURL ai_url(kAiPageUrl);
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(true));
  ON_CALL(*service_for_nav_, IsSignedInToBrowserWithValidCredentials())
      .WillByDefault(Return(false));
  ON_CALL(*service_for_nav_, IsUrlForPrimaryAccount(_))
      .WillByDefault(Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      web_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  auto mock_session = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  contextual_search::FileInfo file_info;
  file_info.tab_session_id =
      sessions::SessionTabHelper::IdForTab(web_contents.get());
  std::vector<contextual_search::FileInfo> submitted_files = {file_info};
  ON_CALL(*mock_session, GetSubmittedContextFileInfos)
      .WillByDefault(Return(submitted_files));

  auto* helper = ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      web_contents.get());
  helper->SetTaskSession(std::nullopt, std::move(mock_session),
                         /*input_state_model=*/nullptr);

  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);

  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(ai_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
}

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_AiPage_SignedOut_NoAttachedTab_DesktopAndroid_NotIntercepted) {
  ScopedDesktopAndroidForTesting desktop_android(true);
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasksSidePanel, kAllowSignedOutUserInDesktopAndroid}, {});
  GURL ai_url(kAiPageUrl);
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(true));
  ON_CALL(*service_for_nav_, IsSignedInToBrowserWithValidCredentials())
      .WillByDefault(Return(false));
  ON_CALL(*service_for_nav_, IsUrlForPrimaryAccount(_))
      .WillByDefault(Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);

  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(ai_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
}

// A navigation from within an existing Contextual Tasks session is no longer
// on its own enough to admit a signed-out user on Desktop Android: that bypass
// stays scoped to Desktop, where Lens side panel unification is launched.
// Signed-out access is granted solely via an attached tab (tab in context).
#if BUILDFLAG(IS_ANDROID)
TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_ExistingSession_SignedOut_DesktopAndroid_NotIntercepted) {
  ScopedDesktopAndroidForTesting desktop_android(true);
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasksSidePanel, kAllowSignedOutUserInDesktopAndroid}, {});
  GURL ai_url(kAiPageUrl);
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(true));
  ON_CALL(*service_for_nav_, IsSignedInToBrowserWithValidCredentials())
      .WillByDefault(Return(false));
  ON_CALL(*service_for_nav_, IsUrlForPrimaryAccount(_))
      .WillByDefault(Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  GURL host_url(chrome::kChromeUIContextualTasksURL);
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_url);

  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);

  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(ai_url, /*is_renderer_initiated=*/true),
      web_contents.get(),
      /*is_from_embedded_page=*/true, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
}
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_AiPage_SignedOut_WithAttachedTab_NotDesktopAndroid_NotIntercepted) {
  ScopedDesktopAndroidForTesting not_desktop_android(false);
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasksSidePanel, kAllowSignedOutUserInDesktopAndroid}, {});
  GURL ai_url(kAiPageUrl);
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(true));
  ON_CALL(*service_for_nav_, IsSignedInToBrowserWithValidCredentials())
      .WillByDefault(Return(false));
  ON_CALL(*service_for_nav_, IsUrlForPrimaryAccount(_))
      .WillByDefault(Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      web_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  auto mock_session = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  contextual_search::FileInfo file_info;
  file_info.tab_session_id =
      sessions::SessionTabHelper::IdForTab(web_contents.get());
  std::vector<contextual_search::FileInfo> submitted_files = {file_info};
  ON_CALL(*mock_session, GetSubmittedContextFileInfos)
      .WillByDefault(Return(submitted_files));

  auto* helper = ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      web_contents.get());
  helper->SetTaskSession(std::nullopt, std::move(mock_session),
                         /*input_state_model=*/nullptr);

  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);

  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(ai_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
}
#endif

TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_BypassedWhenRearchitectureEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      contextual_tasks::kContextualTasksRearchitecture);

  GURL ai_url(kAiPageUrl);
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);

  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(ai_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
}

TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_AiPage_NotSameSite_UntrustedParamAppended) {
  GURL ai_url(kAiPageUrl);
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .WillOnce([&](const GURL& intercepted_url,
                    base::WeakPtr<tabs::TabInterface> tab, bool is_to_new_tab,
                    ui::PageTransition) {
        std::string value;
        EXPECT_TRUE(net::GetValueForKeyInQuery(intercepted_url, "cru", &value));
        EXPECT_EQ("1", value);
        run_loop.Quit();
      });

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(ai_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/false, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  run_loop.Run();
}

TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_AiPage_SameSite_UntrustedParamRemoved) {
  GURL ai_url(kAiPageUrl);
  ai_url = net::AppendOrReplaceQueryParameter(ai_url, "cru", "1");
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .WillOnce([&](const GURL& intercepted_url,
                    base::WeakPtr<tabs::TabInterface> tab, bool is_to_new_tab,
                    ui::PageTransition) {
        std::string value;
        EXPECT_FALSE(
            net::GetValueForKeyInQuery(intercepted_url, "cru", &value));
        run_loop.Quit();
      });

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(ai_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  run_loop.Run();
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_ProceedsWhenMobileUserAgent) {
  GURL ai_url(kAiPageUrl);
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);

  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(ai_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true,
      /*is_mobile_ua=*/true, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
}

TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_RedirectsWhenMobileUserAgentAndContextualTasksUrl) {
  GURL webui_url(chrome::kChromeUIContextualTasksURL);
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  base::RunLoop run_loop;
  ON_CALL(*service_for_nav_, LoadUrlInWebContents(_, _))
      .WillByDefault([&](const GURL& url,
                         base::WeakPtr<content::WebContents> web_contents) {
        EXPECT_TRUE(
            url.spec().starts_with(kAiPageUrl) ||
            url.spec().starts_with("https://www.google.com/search?udm=50"));
        run_loop.Quit();
      });

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(webui_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true,
      /*is_mobile_ua=*/true, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  run_loop.Run();
}
#endif

TEST_F(ContextualTasksUiServiceTest, HandleNavigation_AiPage_DebugParam) {
  GURL ai_url(kAiPageUrl);
  ai_url = net::AppendQueryParameter(ai_url, "deb", "nocobrowse1");
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  ON_CALL(*aim_eligibility_service_, HasNoCobrowseParams(_))
      .WillByDefault(Return(true));

  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);

  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(ai_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_AiPage_DebugParam_VirtualUrl) {
  GURL virtual_url("chrome://google.com/search?udm=50&q=test&deb=nocobrowse1");
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  ON_CALL(*aim_eligibility_service_, HasNoCobrowseParams(_))
      .WillByDefault(Return(true));

  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  base::RunLoop run_loop;
  ON_CALL(*service_for_nav_, LoadUrlInWebContents(_, _))
      .WillByDefault([&](const GURL& url,
                         base::WeakPtr<content::WebContents> web_contents) {
        std::string value;
        EXPECT_TRUE(net::GetValueForKeyInQuery(url, "deb", &value));
        EXPECT_EQ("nocobrowse1", value);
        run_loop.Quit();
      });

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(virtual_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  run_loop.Run();
}

TEST_F(ContextualTasksUiServiceTest, LinkFromWebUiIntercepted) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kAimTriggeredThreadLinks);

  GURL navigated_url(kTestUrl);
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_web_content_url);

  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_,
              OnNonThreadNavigationInTab(OpenURLParamsHasUrl(navigated_url), _))
      .WillOnce(testing::InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  EXPECT_TRUE(service_for_nav_->HandleNavigationImpl(
      CreateOpenUrlParams(navigated_url, true), web_contents.get(), &tab,
      /*is_from_embedded_page=*/true, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
  run_loop.Run();
}

TEST_F(ContextualTasksUiServiceTest, BrowserUiNavigationFromWebUiIgnored) {
  GURL navigated_url(kTestUrl);
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_web_content_url);

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));

  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);

  // Specifically flag the navigation as not from in-page. This mimics actions
  // like back, forward, and omnibox navigation.
  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(navigated_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

// Ensure we're not intercepting a link when it doesn't meet any of our
// conditions.
TEST_F(ContextualTasksUiServiceTest, NormalLinkNotIntercepted) {
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(GURL("https://example.com/foo"));

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));

  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(GURL(kTestUrl), true), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_NewTabAllowed_TracksWindow) {
  GURL navigated_url(kTestUrl);
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_web_content_url);

  ContextualTaskId task_id(base::Uuid::GenerateRandomV4());
  GURL source_url =
      net::AppendQueryParameter(host_web_content_url, kTaskQueryParam,
                                task_id.value().AsLowercaseString());
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(source_url);

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));

  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);

  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(navigated_url, true), web_contents.get(),
      /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/true,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
  if (!base::FeatureList::IsEnabled(
          contextual_tasks::kContextualTasksWindowTracking)) {
    EXPECT_TRUE(service_for_nav_->window_trackers_for_testing().empty());
    return;
  }

  const auto& trackers = service_for_nav_->window_trackers_for_testing();
  ASSERT_EQ(1U, trackers.size());
  EXPECT_EQ(task_id, trackers[0]->task_id());
  EXPECT_EQ(navigated_url, trackers[0]->expected_url());

  auto* tracker = trackers[0].get();
  auto new_web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(new_web_contents.get())
      ->NavigateAndCommit(navigated_url);

  tabs::MockTabInterface mock_tab;
  tabs::TabLookupFromWebContents::CreateForWebContents(new_web_contents.get(),
                                                       &mock_tab);
  tabs::TabInterface::WillDetach detach_callback;
  EXPECT_CALL(mock_tab, RegisterWillDetach(_))
      .WillOnce([&](tabs::TabInterface::WillDetach callback) {
        detach_callback = std::move(callback);
        return base::CallbackListSubscription();
      });

  tracker->SetTabWebContents(new_web_contents.get());

  ASSERT_FALSE(detach_callback.is_null());
  detach_callback.Run(&mock_tab, tabs::TabInterface::DetachReason::kDelete);
  // Verify destruction of tracker via callback

  {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }
  EXPECT_EQ(0U, service_for_nav_->window_trackers_for_testing().size());
}

TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_RedirectsSubsequentGuestNavigations) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      contextual_tasks::kContextualTasksWindowTracking);

  GURL navigated_url(kTestUrl);
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  ContextualTaskId task_id(base::Uuid::GenerateRandomV4());
  GURL source_url =
      net::AppendQueryParameter(host_web_content_url, kTaskQueryParam,
                                task_id.value().AsLowercaseString());
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(source_url);

  content::FrameTreeNodeId guest_frame_tree_node_id =
      content::FrameTreeNodeId::FromUnsafeValue(42);
  content::OpenURLParams open_params = CreateOpenUrlParams(navigated_url, true);
  open_params.frame_tree_node_id = guest_frame_tree_node_id;

  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      open_params, web_contents.get(),
      /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/true,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  const auto& trackers = service_for_nav_->window_trackers_for_testing();
  ASSERT_EQ(1U, trackers.size());
  ContextualTasksWindowTracker* tracker = trackers[0].get();
  EXPECT_EQ(guest_frame_tree_node_id, tracker->GetWebViewFrameTreeNodeId());

  auto tab_web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  tracker->SetTabWebContents(tab_web_contents.get());

  GURL guest_nav_url("https://example.com/guest-nav");
  content::OpenURLParams guest_nav_params =
      CreateOpenUrlParams(guest_nav_url, true);
  guest_nav_params.frame_tree_node_id = guest_frame_tree_node_id;
  guest_nav_params.initiator_origin = url::Origin::Create(navigated_url);

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      guest_nav_params, web_contents.get(),
      /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  EXPECT_TRUE(base::test::RunUntil([&]() {
    content::NavigationEntry* entry =
        tab_web_contents->GetController().GetPendingEntry();
    return entry && entry->GetURL() == guest_nav_url;
  }));
}

TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_NewTabAllowed_TracksWindow_TabListDestroyed) {
  GURL navigated_url(kTestUrl);
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_web_content_url);

  ContextualTaskId task_id(base::Uuid::GenerateRandomV4());
  GURL source_url =
      net::AppendQueryParameter(host_web_content_url, kTaskQueryParam,
                                task_id.value().AsLowercaseString());
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(source_url);

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));

  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);

  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(navigated_url, true), web_contents.get(),
      /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/true,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
  if (!base::FeatureList::IsEnabled(
          contextual_tasks::kContextualTasksWindowTracking)) {
    EXPECT_TRUE(service_for_nav_->window_trackers_for_testing().empty());
    return;
  }

  const auto& trackers = service_for_nav_->window_trackers_for_testing();
  ASSERT_EQ(1U, trackers.size());

  auto* tracker = trackers[0].get();
  auto new_web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(new_web_contents.get())
      ->NavigateAndCommit(navigated_url);

  tabs::MockTabInterface mock_tab;
  tabs::TabLookupFromWebContents::CreateForWebContents(new_web_contents.get(),
                                                       &mock_tab);
  tabs::TabInterface::WillDetach detach_callback;
  EXPECT_CALL(mock_tab, RegisterWillDetach(_))
      .WillOnce([&](tabs::TabInterface::WillDetach callback) {
        detach_callback = std::move(callback);
        return base::CallbackListSubscription();
      });

  tracker->SetTabWebContents(new_web_contents.get());

  ASSERT_FALSE(detach_callback.is_null());
  detach_callback.Run(&mock_tab, tabs::TabInterface::DetachReason::kDelete);
  // Verify destruction of tracker via callback

  {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }
  EXPECT_EQ(0U, service_for_nav_->window_trackers_for_testing().size());
}
#endif

TEST_F(ContextualTasksUiServiceTest, AiPageNotIntercepted_NotEligible) {
  GURL ai_url(kAiPageUrl);
  GURL tab_url(kTestUrl);
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(tab_url);

  service_for_nav_->GetFakeEligibilityManager()->SetIsEligible(false);

  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(ai_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(ContextualTasksUiServiceTest,
       ShouldRedirectIneligibleRequest_SignedOutDesktopAndroid_NoRedirect) {
  ScopedDesktopAndroidForTesting desktop_android(true);
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kAllowSignedOutUserInDesktopAndroid);

  // A signed-out user: ineligible overall, but eligible apart from identity.
  auto* eligibility_manager = service_for_nav_->GetFakeEligibilityManager();
  eligibility_manager->SetIsEligible(false);
  eligibility_manager->SetIsEligibleWithoutIdentity(true);

  EXPECT_FALSE(service_for_nav_->ShouldRedirectIneligibleRequest(
      GURL(chrome::kChromeUIContextualTasksURL),
      /*source_contents=*/nullptr));
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST_F(ContextualTasksUiServiceTest,
       ShouldRedirectIneligibleRequest_SignedOutFeatureDisabled_Redirects) {
  ScopedDesktopAndroidForTesting desktop_android(true);
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      kAllowSignedOutUserInDesktopAndroid);

  auto* eligibility_manager = service_for_nav_->GetFakeEligibilityManager();
  eligibility_manager->SetIsEligible(false);
  eligibility_manager->SetIsEligibleWithoutIdentity(true);

  EXPECT_TRUE(service_for_nav_->ShouldRedirectIneligibleRequest(
      GURL(chrome::kChromeUIContextualTasksURL),
      /*source_contents=*/nullptr));
}

// The bypass must be scoped to the missing-identity case only. A user who is
// ineligible for another reason (e.g. policy or a non-Google DSE) must still be
// redirected even with the feature enabled.
TEST_F(ContextualTasksUiServiceTest,
       ShouldRedirectIneligibleRequest_IneligibleWithoutIdentity_Redirects) {
  ScopedDesktopAndroidForTesting desktop_android(true);
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kAllowSignedOutUserInDesktopAndroid);

  auto* eligibility_manager = service_for_nav_->GetFakeEligibilityManager();
  eligibility_manager->SetIsEligible(false);
  eligibility_manager->SetIsEligibleWithoutIdentity(false);

  EXPECT_TRUE(service_for_nav_->ShouldRedirectIneligibleRequest(
      GURL(chrome::kChromeUIContextualTasksURL),
      /*source_contents=*/nullptr));
}

// Verifies the happy path. The AI page is intercepted when the user is signed
// in to Chrome and the web identity matches.
TEST_F(ContextualTasksUiServiceTest, AiPageIntercepted_FromTab) {
  GURL ai_url(kAiPageUrl);
  GURL tab_url(kTestUrl);
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(tab_url);

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_,
              OnNavigationToAiPageIntercepted(ai_url, _, _, _))
      .WillOnce(testing::InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));
  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(ai_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
  run_loop.Run();
}

TEST_F(ContextualTasksUiServiceTest, AiPageIntercepted_FromOmnibox) {
  GURL ai_url(kAiPageUrl);
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(GURL());

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_,
              OnNavigationToAiPageIntercepted(ai_url, _, _, _))
      .WillOnce(testing::InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));
  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(ai_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
  run_loop.Run();
}

TEST_F(ContextualTasksUiServiceTest, AiPageIntercepted_AlreadyViewingUiInTab) {
  GURL ai_url(kAiPageUrl);
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(ai_url);

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_,
              OnNavigationToAiPageIntercepted(ai_url, _, _, _))
      .WillOnce(testing::InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));
  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(ai_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
  run_loop.Run();
}

// The AI page is allowed to load as long as it is part of the WebUI.
TEST_F(ContextualTasksUiServiceTest, AiPageNotIntercepted) {
  GURL webui_url(chrome::kChromeUIContextualTasksURL);
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(webui_url);

  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(GURL(kAiPageUrl), false), web_contents.get(),
      /*is_from_embedded_page=*/true, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

// If the AI page is for an account other than the primary one in chrome, don't
// intercept the navigation.
TEST_F(ContextualTasksUiServiceTest, AiPageNotIntercepted_AccountMismatch) {
  GURL ai_url(kAiPageUrl);
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(GURL());

  ON_CALL(*service_for_nav_, IsUrlForPrimaryAccount(_))
      .WillByDefault(Return(false));
  ON_CALL(*service_for_nav_, IsSignedInToBrowserWithValidCredentials())
      .WillByDefault(Return(true));

  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(ai_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

// Test for identity case: Browser Identity: Signed out.
// This covers cases where the user is signed out of Chrome, regardless of
// web identity.
TEST_F(ContextualTasksUiServiceTest, AiPageNotIntercepted_BrowserSignedOut) {
  GURL ai_url(kAiPageUrl);
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(GURL());

  ON_CALL(*service_for_nav_, IsSignedInToBrowserWithValidCredentials())
      .WillByDefault(Return(false));

  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(ai_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

// If the search results page is navigated to while viewing the UI in a tab,
// ensure the correct event is fired.
TEST_F(ContextualTasksUiServiceTest, SearchResultsNavigation_ViewedInTab) {
  GURL navigated_url(kSrpUrl);
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_web_content_url);
  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_,
              OnNonThreadNavigationInTab(OpenURLParamsHasUrl(navigated_url), _))
      .WillOnce(testing::InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  EXPECT_TRUE(service_for_nav_->HandleNavigationImpl(
      CreateOpenUrlParams(navigated_url, true), web_contents.get(), &tab,
      /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true, false,
      std::nullopt, std::nullopt, blink::mojom::WindowFeatures()));
  run_loop.Run();
}

// If the search results patch is navigated to by a link in the embedded page
// but doesn't have a query (e.g. search home), make sure it isn't treated as
// a thread link click.
TEST_F(ContextualTasksUiServiceTest,
       SearchResultsNavigation_ViewedInTab_NoQuery) {
  GURL navigated_url(kSrpHomepage);
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_web_content_url);
  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));

  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_,
              OnNonThreadNavigationInTab(OpenURLParamsHasUrl(navigated_url), _))
      .Times(1);
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  EXPECT_TRUE(service_for_nav_->HandleNavigationImpl(
      CreateOpenUrlParams(navigated_url, true), web_contents.get(), &tab,
      /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true, false,
      std::nullopt, std::nullopt, blink::mojom::WindowFeatures()));

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

// Any non-AI page navigation when viewed in a tab should navigate the tab.
TEST_F(ContextualTasksUiServiceTest, AllowedHostNavigation_ViewedInTab) {
  GURL navigated_url("https://google.com");
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_web_content_url);
  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));

  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_,
              OnNonThreadNavigationInTab(OpenURLParamsHasUrl(navigated_url), _))
      .Times(1);
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  EXPECT_TRUE(service_for_nav_->HandleNavigationImpl(
      CreateOpenUrlParams(navigated_url, true), web_contents.get(), &tab,
      /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true, false,
      std::nullopt, std::nullopt, blink::mojom::WindowFeatures()));

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextualTasksUiServiceTest, Navigation_ToNewTab_Allowed) {
  GURL navigated_url("https://example.com");
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  ON_CALL(*aim_eligibility_service_, HasAimUrlParams(_))
      .WillByDefault(Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_web_content_url);
  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));

  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(navigated_url, _, _, _, _))
      .Times(0);
  EXPECT_CALL(*service_for_nav_, OnNonThreadNavigationInTab(_, _)).Times(0);
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  content::Referrer referrer;
  content::OpenURLParams params =
      content::OpenURLParams::CreateRendererInitiated(
          navigated_url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui::PAGE_TRANSITION_AUTO_TOPLEVEL, referrer,
          web_contents->GetPrimaryMainFrame()
              ->GetCurrentInitiatorNavigationState());
  EXPECT_FALSE(service_for_nav_->HandleNavigationImpl(
      std::move(params), web_contents.get(), &tab,
      /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/true,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}
#endif

// Any other link that isn't AI or an allowed host should be treated as a thread
// link when viewed in a tab.
TEST_F(ContextualTasksUiServiceTest, Navigation_ViewedInTab) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kAimTriggeredThreadLinks);

  GURL navigated_url("https://example.com");
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));
  ON_CALL(*aim_eligibility_service_, IsAimHost(_, _))
      .WillByDefault(Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_web_content_url);
  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));

  EXPECT_CALL(*service_for_nav_,
              OnNonThreadNavigationInTab(OpenURLParamsHasUrl(navigated_url), _))
      .Times(1);
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  EXPECT_TRUE(service_for_nav_->HandleNavigationImpl(
      CreateOpenUrlParams(navigated_url, true), web_contents.get(), &tab,
      /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true, false,
      std::nullopt, std::nullopt, blink::mojom::WindowFeatures()));

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

// A link that is clicked from the side panel and doesn't specify opening in a
// new tab should open in a new tab anyway to avoid navigating the side panel.
// This case represents a likely bug in the embedded page.
TEST_F(ContextualTasksUiServiceTest, Navigation_ViewedInSidePanel) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kAimTriggeredThreadLinks);

  GURL navigated_url("https://example.com");
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_web_content_url);
  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));

  EXPECT_CALL(
      *service_for_nav_,
      OpenUrl(testing::Field(&content::OpenURLParams::url, navigated_url),
              testing::_, testing::_))
      .Times(1);
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  EXPECT_TRUE(service_for_nav_->HandleNavigationImpl(
      CreateOpenUrlParams(navigated_url, true), web_contents.get(), nullptr,
      /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true, false,
      std::nullopt, std::nullopt, blink::mojom::WindowFeatures()));

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

TEST_F(ContextualTasksUiServiceTest,
       Navigation_NonWebScheme_FromEmbeddedGuest_NotIntercepted) {
  base::test::ScopedFeatureList scoped_feature_list;
  // Test both with kAimTriggeredThreadLinks enabled and disabled.
  scoped_feature_list.InitAndEnableFeature(kAimTriggeredThreadLinks);

  GURL extension_url("chrome-extension://someextensionid/secret.html");
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));
  ON_CALL(*aim_eligibility_service_, IsAimHost(_, _))
      .WillByDefault(Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_web_content_url);
  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));

  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_, OnNonThreadNavigationInTab(_, _)).Times(0);
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);

  // When viewed in a tab with a non-web scheme, HandleNavigationImpl should
  // return false and avoid dispatching any thread link or OpenUrl helpers.
  EXPECT_FALSE(service_for_nav_->HandleNavigationImpl(
      CreateOpenUrlParams(extension_url, true), web_contents.get(), &tab,
      /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true, false,
      std::nullopt, std::nullopt, blink::mojom::WindowFeatures()));

  // Same check when viewed in side panel (null tab).
  EXPECT_FALSE(service_for_nav_->HandleNavigationImpl(
      CreateOpenUrlParams(extension_url, true), web_contents.get(), nullptr,
      /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true, false,
      std::nullopt, std::nullopt, blink::mojom::WindowFeatures()));
}

TEST_F(ContextualTasksUiServiceTest,
       Navigation_NonWebScheme_AimTriggeredThreadLinksDisabled_NotIntercepted) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kAimTriggeredThreadLinks);

  GURL extension_url("chrome-extension://someextensionid/secret.html");
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));
  ON_CALL(*aim_eligibility_service_, IsAimHost(_, _))
      .WillByDefault(Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_web_content_url);

  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_, OnNonThreadNavigationInTab(_, _)).Times(0);
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);

  EXPECT_FALSE(service_for_nav_->HandleNavigationImpl(
      CreateOpenUrlParams(extension_url, true), web_contents.get(), nullptr,
      /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true, false,
      std::nullopt, std::nullopt, blink::mojom::WindowFeatures()));
}

// If the search results page is navigated to while viewing the UI in the side
// panel (e.g. no tab tied to the WebContents), ensure the correct event is
// fired.
TEST_F(ContextualTasksUiServiceTest,
       SearchResultsNavigation_ViewedInSidePanel) {
  GURL navigated_url(kSrpUrl);
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_web_content_url);

  base::RunLoop run_loop;
  std::optional<content::OpenURLParams> intercepted_params;
  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_, OnSearchResultsNavigationInSidePanel(
                                     OpenURLParamsHasUrl(navigated_url), _))
      .WillOnce(
          [&](content::OpenURLParams url_params,
              base::WeakPtr<ContextualTasksUIInterface> web_ui_interface) {
            intercepted_params = std::move(url_params);
            run_loop.Quit();
          });
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  EXPECT_TRUE(service_for_nav_->HandleNavigationImpl(
      CreateOpenUrlParams(navigated_url, true), web_contents.get(), nullptr,
      /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true, false,
      std::nullopt, std::nullopt, blink::mojom::WindowFeatures()));
  run_loop.Run();

  // Regression check for b/564494672: once OnSearchResultsNavigationInSidePanel
  // resets `is_renderer_initiated` to false and transfers the navigation to the
  // embedded <webview>, the resulting navigation must not be re-intercepted by
  // HandleNavigationImpl.
  ASSERT_TRUE(intercepted_params.has_value());
  intercepted_params->is_renderer_initiated = false;
  EXPECT_FALSE(service_for_nav_->HandleNavigationImpl(
      *intercepted_params, web_contents.get(), nullptr,
      /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true, false,
      std::nullopt, std::nullopt, blink::mojom::WindowFeatures()));
}

TEST_F(ContextualTasksUiServiceTest, CaptchaNavigation_ViewedInSidePanel) {
  GURL navigated_url("https://www.google.com/sorry/index?continue=foo");
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_web_content_url);

  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_, OnSearchResultsNavigationInSidePanel(_, _))
      .Times(0);
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  EXPECT_FALSE(service_for_nav_->HandleNavigationImpl(
      CreateOpenUrlParams(navigated_url, true), web_contents.get(), nullptr,
      /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true, false,
      std::nullopt, std::nullopt, blink::mojom::WindowFeatures()));
}

TEST_F(ContextualTasksUiServiceTest, OnNavigationToAiPageIntercepted_SameTab) {
  base::UserActionTester user_action_tester;
  ContextualTasksUiService service(
      profile_.get(),
      std::make_unique<NiceMock<MockContextualTasksUiServiceDelegate>>(),
      contextual_tasks_service_.get(),
      /*identity_manager=*/nullptr, aim_eligibility_service_.get(),
      std::make_unique<ContextualTasksEligibilityManager>(
          profile_->GetPrefs(), /*identity_manager=*/nullptr,
          aim_eligibility_service_.get()),
      /*cookie_synchronizer=*/nullptr);
  GURL intercepted_url("https://google.com/search?udm=50&q=test+query");

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      web_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));

  ContextualTask task(base::Uuid::GenerateRandomV4());
  EXPECT_CALL(*contextual_tasks_service_, CreateTaskFromUrl(intercepted_url))
      .WillOnce(Return(task));
  EXPECT_CALL(*contextual_tasks_service_,
              AssociateTabWithTask(
                  task.GetTaskId(),
                  sessions::SessionTabHelper::IdForTab(web_contents.get())))
      .Times(1);
  base::WeakPtrFactory weak_factory(&tab);

  service.OnNavigationToAiPageIntercepted(intercepted_url,
                                          weak_factory.GetWeakPtr(), false,
                                          ui::PAGE_TRANSITION_GENERATED);

  EXPECT_EQ(
      user_action_tester.GetActionCount("ContextualTasks.AimFullTab.Shown"), 1);

  // The reload keeps the transition of the intercepted navigation.
  content::NavigationEntry* entry =
      web_contents->GetController().GetPendingEntry();
  ASSERT_TRUE(entry);
  EXPECT_EQ(entry->GetURL().host(), chrome::kChromeUIContextualTasksHost);
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(entry->GetTransitionType(),
                                           ui::PAGE_TRANSITION_GENERATED));

  GURL expected_initial_url(
      "https://google.com/search?udm=50&q=test+query&sourceid=chrome&ccb=1");
  EXPECT_EQ(service.GetInitialUrlForTask(task.GetTaskId()),
            expected_initial_url);
}

// A history navigation reloads with the default transition, so the new entry
// is not marked FORWARD_BACK.
TEST_F(ContextualTasksUiServiceTest,
       OnNavigationToAiPageIntercepted_SameTab_HistoryNavigationUsesLink) {
  GURL intercepted_url("https://google.com/search?udm=50&q=test+query");
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      web_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));
  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));
  EXPECT_CALL(*contextual_tasks_service_, CreateTaskFromUrl(intercepted_url))
      .WillOnce(Return(ContextualTask(base::Uuid::GenerateRandomV4())));
  base::WeakPtrFactory weak_factory(&tab);

  real_service_->OnNavigationToAiPageIntercepted(
      intercepted_url, weak_factory.GetWeakPtr(), /*is_to_new_tab=*/false,
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_GENERATED |
                                ui::PAGE_TRANSITION_FORWARD_BACK));

  content::NavigationEntry* entry =
      web_contents->GetController().GetPendingEntry();
  ASSERT_TRUE(entry);
  EXPECT_TRUE(ui::PageTransitionTypeIncludingQualifiersIs(
      entry->GetTransitionType(), ui::PAGE_TRANSITION_LINK));
}

TEST_F(ContextualTasksUiServiceTest,
       OnNavigationToAiPageIntercepted_TransfersSessionAndInputStateModel) {
  ContextualTasksUiService service(
      profile_.get(),
      std::make_unique<NiceMock<MockContextualTasksUiServiceDelegate>>(),
      contextual_tasks_service_.get(),
      /*identity_manager=*/nullptr, aim_eligibility_service_.get(),
      std::make_unique<ContextualTasksEligibilityManager>(
          profile_->GetPrefs(), /*identity_manager=*/nullptr,
          aim_eligibility_service_.get()),
      /*cookie_synchronizer=*/nullptr);
  GURL intercepted_url("https://google.com/search?udm=50&q=test+query");

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      web_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));

  auto* helper = ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      web_contents.get());
  auto mock_session = std::make_unique<
      testing::NiceMock<contextual_search::MockContextualSearchSessionHandle>>();
  contextual_search::ContextualSearchMetricsRecorder metrics_recorder(
      contextual_search::ContextualSearchSource::kOmnibox);
  ON_CALL(*mock_session, GetMetricsRecorder)
      .WillByDefault(Return(&metrics_recorder));
  mock_session->set_smart_tab_sharing_active(true);

  auto input_state_model = std::make_unique<contextual_search::InputStateModel>(
      *mock_session, omnibox::SearchboxConfig(), GURL(), false, false, false);
  input_state_model->SetSmartTabSharingActive(true);
  std::vector<int32_t> selected_tabs = {123, 456};
  helper->SetTaskSession(std::nullopt, std::move(mock_session),
                         std::move(input_state_model), selected_tabs);

  ContextualTask task(base::Uuid::GenerateRandomV4());
  EXPECT_CALL(*contextual_tasks_service_, CreateTaskFromUrl(intercepted_url))
      .WillOnce(Return(task));
  EXPECT_CALL(*contextual_tasks_service_,
              AssociateTabWithTask(
                  task.GetTaskId(),
                  sessions::SessionTabHelper::IdForTab(web_contents.get())))
      .Times(1);
  base::WeakPtrFactory weak_factory(&tab);

  service.OnNavigationToAiPageIntercepted(intercepted_url,
                                          weak_factory.GetWeakPtr(), false,
                                          ui::PAGE_TRANSITION_LINK);

  auto* task_session = helper->GetSessionForTask(task.GetTaskId());
  ASSERT_TRUE(task_session);
  EXPECT_TRUE(task_session->smart_tab_sharing_active().value_or(false));
  auto taken_input_state = helper->TakeInputStateModelForTask(task.GetTaskId());
  ASSERT_TRUE(taken_input_state);
  EXPECT_TRUE(taken_input_state->IsSmartTabSharingActive());
  EXPECT_EQ(helper->GetSelectedTabIds(), selected_tabs);
}

TEST_F(ContextualTasksUiServiceTest,
       OnNavigationToAiPageIntercepted_AssociatesAllContextTabsWithTask) {
  ContextualTasksUiService service(
      profile_.get(),
      std::make_unique<NiceMock<MockContextualTasksUiServiceDelegate>>(),
      contextual_tasks_service_.get(),
      /*identity_manager=*/nullptr, aim_eligibility_service_.get(),
      std::make_unique<ContextualTasksEligibilityManager>(
          profile_->GetPrefs(), /*identity_manager=*/nullptr,
          aim_eligibility_service_.get()),
      /*cookie_synchronizer=*/nullptr);
  GURL intercepted_url("https://google.com/search?udm=50&q=test+query");

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      web_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));
  SessionID source_tab_id =
      sessions::SessionTabHelper::IdForTab(web_contents.get());

  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));

  auto* helper = ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      web_contents.get());
  auto mock_session = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  contextual_search::ContextualSearchMetricsRecorder metrics_recorder(
      contextual_search::ContextualSearchSource::kOmnibox);
  ON_CALL(*mock_session, GetMetricsRecorder)
      .WillByDefault(Return(&metrics_recorder));

  SessionID submitted_tab_id = SessionID::FromSerializedValue(100);
  SessionID uploaded_tab_id = SessionID::FromSerializedValue(200);
  SessionID persisted_tab_id = SessionID::FromSerializedValue(300);

  contextual_search::FileInfo submitted_info;
  submitted_info.tab_session_id = submitted_tab_id;

  contextual_search::FileInfo uploaded_info;
  uploaded_info.tab_session_id = uploaded_tab_id;

  ON_CALL(*mock_session, GetSubmittedContextFileInfos)
      .WillByDefault(
          Return(std::vector<contextual_search::FileInfo>{submitted_info}));
  ON_CALL(*mock_session, GetUploadedContextFileInfos)
      .WillByDefault(
          Return(std::vector<contextual_search::FileInfo>{uploaded_info}));

  contextual_search::ContextualSearchSessionHandle::PersistedTabsMap
      persisted_map;
  lens::LensOverlayRequestId req_id;
  persisted_map[persisted_tab_id] =
      std::make_pair(base::UnguessableToken::Create(), req_id);
  mock_session->SetPersistedTabs(persisted_map);

  helper->SetTaskSession(std::nullopt, std::move(mock_session),
                         /*input_state_model=*/nullptr,
                         /*selected_tab_ids=*/{});

  ContextualTask task(base::Uuid::GenerateRandomV4());
  EXPECT_CALL(*contextual_tasks_service_, CreateTaskFromUrl(intercepted_url))
      .WillOnce(Return(task));

  // Only submitted and persisted tabs should be associated with the task.
  // Tabs that are only uploaded should not be associated.
  EXPECT_CALL(*contextual_tasks_service_,
              AssociateTabWithTask(task.GetTaskId(), submitted_tab_id))
      .Times(1);
  EXPECT_CALL(*contextual_tasks_service_,
              AssociateTabWithTask(task.GetTaskId(), uploaded_tab_id))
      .Times(0);
  EXPECT_CALL(*contextual_tasks_service_,
              AssociateTabWithTask(task.GetTaskId(), persisted_tab_id))
      .Times(1);
  EXPECT_CALL(*contextual_tasks_service_,
              AssociateTabWithTask(task.GetTaskId(), source_tab_id))
      .Times(testing::AtLeast(1));

  base::WeakPtrFactory weak_factory(&tab);
  service.OnNavigationToAiPageIntercepted(intercepted_url,
                                          weak_factory.GetWeakPtr(), false,
                                          ui::PAGE_TRANSITION_LINK);
}

TEST_F(ContextualTasksUiServiceTest,
       OnNavigationToAiPageIntercepted_PreservesCsParam) {
  ContextualTasksUiService service(
      profile_.get(),
      std::make_unique<NiceMock<MockContextualTasksUiServiceDelegate>>(),
      contextual_tasks_service_.get(),
      /*identity_manager=*/nullptr, aim_eligibility_service_.get(),
      std::make_unique<ContextualTasksEligibilityManager>(
          profile_->GetPrefs(), /*identity_manager=*/nullptr,
          aim_eligibility_service_.get()),
      /*cookie_synchronizer=*/nullptr);
  GURL intercepted_url("https://google.com/search?udm=50&q=test+query&cs=1");
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      web_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));
  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));
  ContextualTask task(base::Uuid::GenerateRandomV4());
  EXPECT_CALL(*contextual_tasks_service_, CreateTaskFromUrl(intercepted_url))
      .WillOnce(Return(task));
  EXPECT_CALL(*contextual_tasks_service_,
              AssociateTabWithTask(
                  task.GetTaskId(),
                  sessions::SessionTabHelper::IdForTab(web_contents.get())))
      .Times(1);
  base::WeakPtrFactory weak_factory(&tab);
  service.OnNavigationToAiPageIntercepted(intercepted_url,
                                          weak_factory.GetWeakPtr(), false,
                                          ui::PAGE_TRANSITION_LINK);
  GURL expected_initial_url(
      "https://google.com/"
      "search?udm=50&q=test+query&cs=1&sourceid=chrome&ccb=1");
  EXPECT_EQ(service.GetInitialUrlForTask(task.GetTaskId()),
            expected_initial_url);
}
TEST_F(ContextualTasksUiServiceTest,
       GetContextualTaskUrlForTask_WithEntryPoint) {
  ContextualTasksUiService service(
      profile_.get(),
      std::make_unique<NiceMock<MockContextualTasksUiServiceDelegate>>(),
      contextual_tasks_service_.get(),
      /*identity_manager=*/nullptr, aim_eligibility_service_.get(),
      std::make_unique<ContextualTasksEligibilityManager>(
          profile_->GetPrefs(), /*identity_manager=*/nullptr,
          aim_eligibility_service_.get()),
      /*cookie_synchronizer=*/nullptr);
  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  omnibox::ChromeAimEntryPoint entry_point = omnibox::ChromeAimEntryPoint::
      DESKTOP_CHROME_COBROWSE_PINNED_TOOLBAR_BUTTON;

  // Set the entry point for the task.
  service.SetInitialEntryPointForTask(task_id, entry_point);

  // Get the URL and verify it contains the `aep` and `source` parameter.
  GURL url = service.GetContextualTaskUrlForTask(task_id);
  std::string aep_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(url, "aep", &aep_value));
  EXPECT_EQ(aep_value, base::NumberToString(static_cast<int>(entry_point)));

  std::string source_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(url, "source", &source_value));
  EXPECT_EQ(source_value, "chrome.crn.ccpt");
}

TEST_F(ContextualTasksUiServiceTest,
       GetContextualTaskUrlForTask_WithHostOverride) {
  ContextualTasksUiService service(
      profile_.get(),
      std::make_unique<NiceMock<MockContextualTasksUiServiceDelegate>>(),
      contextual_tasks_service_.get(),
      /*identity_manager=*/nullptr, aim_eligibility_service_.get(),
      std::make_unique<ContextualTasksEligibilityManager>(
          profile_->GetPrefs(), /*identity_manager=*/nullptr,
          aim_eligibility_service_.get()),
      /*cookie_synchronizer=*/nullptr);
  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  GURL intercepted_url("https://gws-prod.corp.google.com/search?udm=50&q=test");

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));
  base::WeakPtrFactory weak_factory(&tab);

  ContextualTask task(task_id);
  EXPECT_CALL(*contextual_tasks_service_, CreateTaskFromUrl(intercepted_url))
      .WillOnce(Return(task));
  EXPECT_CALL(*contextual_tasks_service_, AssociateTabWithTask(_, _))
      .Times(testing::AnyNumber());

  // Simulate the interception to populate the map.
  service.OnNavigationToAiPageIntercepted(intercepted_url,
                                          weak_factory.GetWeakPtr(), false,
                                          ui::PAGE_TRANSITION_LINK);

  // Get the URL and verify it contains the host parameter.
  GURL url = service.GetContextualTaskUrlForTask(task_id);
  std::string host_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(url, kChromeHostParam, &host_value));
  EXPECT_EQ(host_value, "gws-prod.corp.google.com");
}

TEST_F(ContextualTasksUiServiceTest,
       GetContextualTaskUrlForTask_WithDefaultHost_NoForcedHost) {
  ContextualTasksUiService service(
      profile_.get(),
      std::make_unique<NiceMock<MockContextualTasksUiServiceDelegate>>(),
      contextual_tasks_service_.get(),
      /*identity_manager=*/nullptr, aim_eligibility_service_.get(),
      std::make_unique<ContextualTasksEligibilityManager>(
          profile_->GetPrefs(), /*identity_manager=*/nullptr,
          aim_eligibility_service_.get()),
      /*cookie_synchronizer=*/nullptr);
  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  GURL intercepted_url("https://google.com/search?udm=50&q=test");

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));
  base::WeakPtrFactory weak_factory(&tab);

  ContextualTask task(task_id);
  EXPECT_CALL(*contextual_tasks_service_, CreateTaskFromUrl(intercepted_url))
      .WillOnce(Return(task));
  EXPECT_CALL(*contextual_tasks_service_, AssociateTabWithTask(_, _))
      .Times(testing::AnyNumber());

  // Simulate the interception to populate the map.
  service.OnNavigationToAiPageIntercepted(intercepted_url,
                                          weak_factory.GetWeakPtr(), false,
                                          ui::PAGE_TRANSITION_LINK);

  // Get the URL and verify it does NOT contain the host parameter.
  GURL url = service.GetContextualTaskUrlForTask(task_id);
  std::string host_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(url, kChromeHostParam, &host_value));
}

TEST_F(ContextualTasksUiServiceTest,
       GetContextualTaskUrlForTask_WithUntrustedHost) {
  ContextualTasksUiService service(
      profile_.get(),
      std::make_unique<NiceMock<MockContextualTasksUiServiceDelegate>>(),
      contextual_tasks_service_.get(),
      /*identity_manager=*/nullptr, aim_eligibility_service_.get(),
      std::make_unique<ContextualTasksEligibilityManager>(
          profile_->GetPrefs(), /*identity_manager=*/nullptr,
          aim_eligibility_service_.get()),
      /*cookie_synchronizer=*/nullptr);
  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  GURL intercepted_url(
      "https://google.com/"
      "search?udm=50&q=test&chrome_host=malicious.example.com");

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));
  base::WeakPtrFactory weak_factory(&tab);

  ContextualTask task(task_id);
  EXPECT_CALL(*contextual_tasks_service_, CreateTaskFromUrl(intercepted_url))
      .WillOnce(Return(task));
  EXPECT_CALL(*contextual_tasks_service_, AssociateTabWithTask(_, _))
      .Times(testing::AnyNumber());

  // Simulate the interception to populate the map.
  service.OnNavigationToAiPageIntercepted(intercepted_url,
                                          weak_factory.GetWeakPtr(), false,
                                          ui::PAGE_TRANSITION_LINK);

  // Get the URL and verify it does NOT contain the untrusted host parameter.
  GURL url = service.GetContextualTaskUrlForTask(task_id);
  std::string host_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(url, kChromeHostParam, &host_value));
}

TEST_F(ContextualTasksUiServiceTest, SrpHomepage_Intercepted) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kAimTriggeredThreadLinks);

  GURL navigated_url(kSrpHomepage);
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));
  ON_CALL(*aim_eligibility_service_, IsAimHost(_, _))
      .WillByDefault(Return(true));
  ON_CALL(*aim_eligibility_service_, HasAimUrlParams(_))
      .WillByDefault(Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_web_content_url);

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(navigated_url, _, _, _, _))
      .WillOnce(testing::InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(navigated_url, true), web_contents.get(),
      /*is_from_embedded_page=*/true, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
  run_loop.Run();
}

TEST_F(ContextualTasksUiServiceTest, AimHomepage_InTab_NotIntercepted) {
  GURL nav_url(kAimHomepage);
  GURL webui_url(chrome::kChromeUIContextualTasksURL);
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));

  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(webui_url);

  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  EXPECT_FALSE(service_for_nav_->HandleNavigationImpl(
      CreateOpenUrlParams(nav_url, false), web_contents.get(), &tab,
      /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

TEST_F(ContextualTasksUiServiceTest, AimHomepage_InSidePanel_Intercepted) {
  GURL navigated_url(kAimHomepage);
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_web_content_url);

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  EXPECT_CALL(*service_for_nav_, OnSearchResultsNavigationInSidePanel(
                                     OpenURLParamsHasUrl(navigated_url), _))
      .WillOnce(testing::InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));
  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(navigated_url, true), web_contents.get(),
      /*is_from_embedded_page=*/true, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
  run_loop.Run();
}

TEST_F(ContextualTasksUiServiceTest, SrpShoppingMode_InSidePanel_Intercepted) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kAimTriggeredThreadLinks);

  GURL navigated_url(kSrpShopping);
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_web_content_url);

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _))
      .Times(1)
      .WillOnce(testing::InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(navigated_url, true), web_contents.get(),
      /*is_from_embedded_page=*/true, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
  run_loop.Run();
}

TEST_F(ContextualTasksUiServiceTest, AimHomepageThinking_InTab_NotIntercepted) {
  GURL nav_url(kAimHomepageThinking);
  GURL webui_url(chrome::kChromeUIContextualTasksURL);
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(webui_url);
  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));

  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  EXPECT_FALSE(service_for_nav_->HandleNavigationImpl(
      CreateOpenUrlParams(nav_url, false), web_contents.get(), &tab,
      /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

TEST_F(ContextualTasksUiServiceTest,
       AimHomepageThinking_InSidePanel_Intercepted) {
  GURL navigated_url(kAimHomepageThinking);
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_web_content_url);

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  EXPECT_CALL(*service_for_nav_, OnSearchResultsNavigationInSidePanel(
                                     OpenURLParamsHasUrl(navigated_url), _))
      .WillOnce(testing::InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));
  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(navigated_url, true), web_contents.get(),
      /*is_from_embedded_page=*/true, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
  run_loop.Run();
}

TEST_F(ContextualTasksUiServiceTest, LensQuery_Intercepted) {
  GURL navigated_url(kSrpUrlWithLensQuery);
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_web_content_url);

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_, OnSearchResultsNavigationInSidePanel(
                                     OpenURLParamsHasUrl(navigated_url), _))
      .WillOnce(testing::InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  EXPECT_TRUE(service_for_nav_->HandleNavigationImpl(
      CreateOpenUrlParams(navigated_url, true), web_contents.get(), nullptr,
      /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true, false,
      std::nullopt, std::nullopt, blink::mojom::WindowFeatures()));
  run_loop.Run();
}

TEST_F(ContextualTasksUiServiceTest, GetInitialUrlForTask_HasSourceId) {
  ContextualTasksUiService service(
      profile_.get(),
      std::make_unique<NiceMock<MockContextualTasksUiServiceDelegate>>(),
      contextual_tasks_service_.get(),
      /*identity_manager=*/nullptr, aim_eligibility_service_.get(),
      std::make_unique<ContextualTasksEligibilityManager>(
          profile_->GetPrefs(), /*identity_manager=*/nullptr,
          aim_eligibility_service_.get()),
      /*cookie_synchronizer=*/nullptr);
  GURL intercepted_url("https://google.com/search?udm=50&q=test+query");

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      web_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));

  ContextualTask task(base::Uuid::GenerateRandomV4());
  EXPECT_CALL(*contextual_tasks_service_, CreateTaskFromUrl(intercepted_url))
      .WillOnce(Return(task));
  EXPECT_CALL(*contextual_tasks_service_,
              AssociateTabWithTask(
                  task.GetTaskId(),
                  sessions::SessionTabHelper::IdForTab(web_contents.get())))
      .Times(1);
  base::WeakPtrFactory weak_factory(&tab);

  service.OnNavigationToAiPageIntercepted(intercepted_url,
                                          weak_factory.GetWeakPtr(), false,
                                          ui::PAGE_TRANSITION_LINK);

  std::optional<GURL> initial_url =
      service.GetInitialUrlForTask(task.GetTaskId());
  ASSERT_TRUE(initial_url.has_value());

  std::string sourceid;
  EXPECT_TRUE(net::GetValueForKeyInQuery(*initial_url, "sourceid", &sourceid));
  EXPECT_EQ(sourceid, "chrome");
  std::string ccb;
  EXPECT_TRUE(net::GetValueForKeyInQuery(*initial_url, "ccb", &ccb));
  EXPECT_EQ(ccb, "1");
}

TEST_F(ContextualTasksUiServiceTest, GetDefaultAiPageUrl_HasSourceIdAndCcb) {
  ContextualTasksUiService service(
      profile_.get(),
      std::make_unique<NiceMock<MockContextualTasksUiServiceDelegate>>(),
      contextual_tasks_service_.get(),
      /*identity_manager=*/nullptr, aim_eligibility_service_.get(),
      std::make_unique<ContextualTasksEligibilityManager>(
          profile_->GetPrefs(), /*identity_manager=*/nullptr,
          aim_eligibility_service_.get()),
      /*cookie_synchronizer=*/nullptr);
  GURL url = service.GetDefaultAiPageUrl();

  std::string sourceid;
  EXPECT_TRUE(net::GetValueForKeyInQuery(url, "sourceid", &sourceid));
  EXPECT_EQ(sourceid, "chrome");
  std::string ccb;
  EXPECT_TRUE(net::GetValueForKeyInQuery(url, "ccb", &ccb));
  EXPECT_EQ(ccb, "1");
}

TEST_F(ContextualTasksUiServiceTest, ShareUrl_FromEmbeddedPage_Intercepted) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kAimTriggeredThreadLinks);

  GURL navigated_url(
      "https://google.com/"
      "search?q=https%3A%2F%2Fshare.google%2Faimode&gsc=2");
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_web_content_url);

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_,
              OpenUrl(testing::Field(
                          &content::OpenURLParams::url,
                          GURL("https://google.com/"
                               "search?q=https%3A%2F%2Fshare.google%2Faimode")),
                      testing::_, testing::_))
      .WillOnce(testing::InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));
  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(navigated_url, true), web_contents.get(),
      /*is_from_embedded_page=*/true, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
  run_loop.Run();
}

TEST_F(ContextualTasksUiServiceTest, CopyParamsFromWebUIUrl) {
  GURL base_url("https://google.com/search");
  GURL webui_url("chrome://contextual-tasks?param1=1&param2=2");

  EXPECT_EQ(
      GURL("https://google.com/search?param1=1&param2=2"),
      ContextualTasksUiService::CopyParamsFromWebUIUrl(base_url, webui_url));
}

TEST_F(ContextualTasksUiServiceTest, CopyParamsFromWebUIUrl_DuplicateParams) {
  // The value from the webui url should be prioritized and replace existing
  // values on the base url.
  GURL base_url("https://google.com/search?param1=bad");
  GURL webui_url("chrome://contextual-tasks?param1=1&param2=2");

  EXPECT_EQ(
      GURL("https://google.com/search?param1=1&param2=2"),
      ContextualTasksUiService::CopyParamsFromWebUIUrl(base_url, webui_url));
}

TEST_F(ContextualTasksUiServiceTest,
       CopyParamsFromWebUIUrl_ParamEncodingCorrect) {
  // Transfer of params from the webui url should not have extra artifacts added
  // and should be decoded correctly prior to being moved to the base url.
  GURL base_url("https://google.com/search?param1=bad");
  GURL webui_url("chrome://contextual-tasks?param1=a+query+with+spaces");

  EXPECT_EQ(
      GURL("https://google.com/search?param1=a+query+with+spaces"),
      ContextualTasksUiService::CopyParamsFromWebUIUrl(base_url, webui_url));
}

TEST_F(ContextualTasksUiServiceTest, CopyParamsFromWebUIUrl_WithFragment) {
  GURL base_url("https://google.com/search");
  GURL webui_url("chrome://contextual-tasks?param1=1#fragment_value");

  EXPECT_EQ(
      GURL("https://google.com/search?param1=1#fragment_value"),
      ContextualTasksUiService::CopyParamsFromWebUIUrl(base_url, webui_url));
}

TEST_F(ContextualTasksUiServiceTest, CopyParamsFromWebUIUrl_ReplaceFragment) {
  GURL base_url("https://google.com/search#old_fragment");
  GURL webui_url("chrome://contextual-tasks?param1=1#new_fragment");

  EXPECT_EQ(
      GURL("https://google.com/search?param1=1#new_fragment"),
      ContextualTasksUiService::CopyParamsFromWebUIUrl(base_url, webui_url));
}

TEST_F(ContextualTasksUiServiceTest, CopyParamsFromWebUIUrl_RemoveFragment) {
  GURL base_url("https://google.com/search#old_fragment");
  GURL webui_url("chrome://contextual-tasks?param1=1");

  EXPECT_EQ(
      GURL("https://google.com/search?param1=1"),
      ContextualTasksUiService::CopyParamsFromWebUIUrl(base_url, webui_url));
}

TEST_F(ContextualTasksUiServiceTest, GetAiUrlFromWebUIUrl) {
  GURL base_url("https://google.com/search");
  GURL webui_url("chrome://contextual-tasks?param1=1&param2=2");

  EXPECT_EQ(
      GURL("https://google.com/search?param1=1&param2=2"),
      ContextualTasksUiService::GetAiUrlFromWebUIUrl(base_url, webui_url));
}

TEST_F(ContextualTasksUiServiceTest, GetAiUrlFromWebUIUrl_HostOverride) {
  GURL base_url("https://google.com/search");
  GURL webui_url(
      "chrome://"
      "contextual-tasks?param1=1&chrome_host=gws-prod.corp.google.com");

  EXPECT_EQ(
      GURL("https://gws-prod.corp.google.com/search?param1=1"),
      ContextualTasksUiService::GetAiUrlFromWebUIUrl(base_url, webui_url));
}

TEST_F(ContextualTasksUiServiceTest,
       GetAiUrlFromWebUIUrl_HostOverrideWithPort) {
  GURL base_url("https://google.com/search");
  GURL webui_url(
      "chrome://"
      "contextual-tasks?param1=1&chrome_host=localhost.corp.google.com:8888");

  EXPECT_EQ(
      GURL("https://localhost.corp.google.com:8888/search?param1=1"),
      ContextualTasksUiService::GetAiUrlFromWebUIUrl(base_url, webui_url));
}

TEST_F(ContextualTasksUiServiceTest,
       GetAiUrlFromWebUIUrl_UntrustedHostOverride) {
  GURL base_url("https://google.com/search");
  GURL webui_url(
      "chrome://"
      "contextual-tasks?param1=1&chrome_host=malicious.example.com");

  EXPECT_EQ(
      GURL("https://google.com/search?param1=1"),
      ContextualTasksUiService::GetAiUrlFromWebUIUrl(base_url, webui_url));
}

TEST_F(ContextualTasksUiServiceTest,
       GetAiUrlFromWebUIUrl_BypassAttemptWithSlash) {
  GURL base_url("https://google.com/search");
  GURL webui_url(
      "chrome://"
      "contextual-tasks?param1=1&chrome_host=attacker.com%2F.corp.google.com");

  EXPECT_EQ(
      GURL("https://google.com/search?param1=1"),
      ContextualTasksUiService::GetAiUrlFromWebUIUrl(base_url, webui_url));
}

TEST_F(ContextualTasksUiServiceTest, IsTrustedHost) {
  // Valid trusted hosts
  EXPECT_TRUE(
      ContextualTasksUiService::IsTrustedHost("gws-prod.corp.google.com"));
  EXPECT_TRUE(
      ContextualTasksUiService::IsTrustedHost("GWS-PROD.CORP.GOOGLE.COM"));
  EXPECT_TRUE(ContextualTasksUiService::IsTrustedHost("corp.google.com"));
  EXPECT_TRUE(ContextualTasksUiService::IsTrustedHost("test.c.googlers.com"));
  EXPECT_TRUE(ContextualTasksUiService::IsTrustedHost("c.googlers.com"));
  EXPECT_TRUE(
      ContextualTasksUiService::IsTrustedHost("myproxy.proxy.googlers.com"));
  EXPECT_TRUE(ContextualTasksUiService::IsTrustedHost("proxy.googlers.com"));
  EXPECT_TRUE(ContextualTasksUiService::IsTrustedHost("localhost"));
  EXPECT_TRUE(ContextualTasksUiService::IsTrustedHost("sub.localhost"));
  EXPECT_TRUE(ContextualTasksUiService::IsTrustedHost("127.0.0.1"));
  EXPECT_TRUE(ContextualTasksUiService::IsTrustedHost("127.0.0.2"));
  EXPECT_TRUE(ContextualTasksUiService::IsTrustedHost("[::1]"));
  EXPECT_TRUE(ContextualTasksUiService::IsTrustedHost("::1"));

  // Valid trusted hosts with port
  EXPECT_TRUE(
      ContextualTasksUiService::IsTrustedHost("gws-prod.corp.google.com:8080"));
  EXPECT_TRUE(ContextualTasksUiService::IsTrustedHost(
      "localhost.corp.google.com:8888"));
  EXPECT_TRUE(ContextualTasksUiService::IsTrustedHost("localhost:8080"));
  EXPECT_TRUE(ContextualTasksUiService::IsTrustedHost("sub.localhost:8080"));
  EXPECT_TRUE(ContextualTasksUiService::IsTrustedHost("127.0.0.1:8888"));
  EXPECT_TRUE(ContextualTasksUiService::IsTrustedHost("[::1]:8888"));

  // Delimiter and bypass attempts
  EXPECT_FALSE(
      ContextualTasksUiService::IsTrustedHost("attacker.com/.corp.google.com"));
  EXPECT_FALSE(ContextualTasksUiService::IsTrustedHost(
      "attacker.com\\.corp.google.com"));
  EXPECT_FALSE(ContextualTasksUiService::IsTrustedHost(
      "attacker.com@gws-prod.corp.google.com"));
  EXPECT_FALSE(
      ContextualTasksUiService::IsTrustedHost("attacker.com?.corp.google.com"));
  EXPECT_FALSE(
      ContextualTasksUiService::IsTrustedHost("attacker.com#.corp.google.com"));
  EXPECT_FALSE(
      ContextualTasksUiService::IsTrustedHost("attacker.com:.corp.google.com"));
  EXPECT_FALSE(
      ContextualTasksUiService::IsTrustedHost("attacker.com .corp.google.com"));
  EXPECT_FALSE(
      ContextualTasksUiService::IsTrustedHost("attacker.example/x.localhost"));
  EXPECT_FALSE(ContextualTasksUiService::IsTrustedHost(
      "attacker.example/x.localhost:8080"));
  EXPECT_FALSE(
      ContextualTasksUiService::IsTrustedHost("attacker.example\\x.localhost"));
  EXPECT_FALSE(
      ContextualTasksUiService::IsTrustedHost("attacker.example@x.localhost"));
  EXPECT_FALSE(
      ContextualTasksUiService::IsTrustedHost("attacker.example?x.localhost"));
  EXPECT_FALSE(
      ContextualTasksUiService::IsTrustedHost("attacker.example#x.localhost"));
  EXPECT_FALSE(
      ContextualTasksUiService::IsTrustedHost("attacker.example x.localhost"));
  EXPECT_FALSE(ContextualTasksUiService::IsTrustedHost(".localhost"));
  EXPECT_FALSE(ContextualTasksUiService::IsTrustedHost("http://localhost"));
  EXPECT_FALSE(ContextualTasksUiService::IsTrustedHost("localhost:0"));
  EXPECT_FALSE(ContextualTasksUiService::IsTrustedHost("localhost:99999"));
  EXPECT_FALSE(ContextualTasksUiService::IsTrustedHost("127.0.0.1/foo"));
  EXPECT_FALSE(ContextualTasksUiService::IsTrustedHost("::1:8080"));
  EXPECT_FALSE(ContextualTasksUiService::IsTrustedHost("[::1:8080]"));

  // Domain boundary and near-domain bypass attempts
  EXPECT_FALSE(ContextualTasksUiService::IsTrustedHost("evilcorp.google.com"));
  EXPECT_FALSE(
      ContextualTasksUiService::IsTrustedHost("evilcorp.google.com:8080"));
  EXPECT_FALSE(ContextualTasksUiService::IsTrustedHost("notcorp.google.com"));
  EXPECT_FALSE(ContextualTasksUiService::IsTrustedHost("corp0google.com"));
  EXPECT_FALSE(ContextualTasksUiService::IsTrustedHost("corp-google.com"));
  EXPECT_FALSE(ContextualTasksUiService::IsTrustedHost(
      "gws-prod.corp.google.com.evil.com"));
  EXPECT_FALSE(ContextualTasksUiService::IsTrustedHost(".corp.google.com"));
  EXPECT_FALSE(
      ContextualTasksUiService::IsTrustedHost("malicious.example.com"));
  EXPECT_FALSE(ContextualTasksUiService::IsTrustedHost(""));
  EXPECT_FALSE(ContextualTasksUiService::IsTrustedHost(
      "gws-prod.corp.google.com:99999"));
  EXPECT_FALSE(
      ContextualTasksUiService::IsTrustedHost("gws-prod.corp.google.com:0"));
}

TEST_F(ContextualTasksUiServiceTest, GetHostFromUrl) {
  EXPECT_EQ("gws-prod.corp.google.com",
            ContextualTasksUiService::GetHostFromUrl(GURL(
                "https://google.com?chrome_host=gws-prod.corp.google.com")));
  EXPECT_EQ("gws-prod.corp.google.com",
            ContextualTasksUiService::GetHostFromUrl(GURL(
                "https://google.com?chrome_host=GWS-PROD.CORP.GOOGLE.COM")));
  EXPECT_EQ("test.c.googlers.com",
            ContextualTasksUiService::GetHostFromUrl(
                GURL("https://google.com?chrome_host=test.c.googlers.com")));
  EXPECT_EQ("myproxy.proxy.googlers.com",
            ContextualTasksUiService::GetHostFromUrl(GURL(
                "https://google.com?chrome_host=myproxy.proxy.googlers.com")));
  EXPECT_EQ("localhost", ContextualTasksUiService::GetHostFromUrl(
                             GURL("https://google.com?chrome_host=localhost")));
  EXPECT_EQ("127.0.0.1", ContextualTasksUiService::GetHostFromUrl(
                             GURL("https://google.com?chrome_host=127.0.0.1")));
  EXPECT_EQ("[::1]", ContextualTasksUiService::GetHostFromUrl(
                         GURL("https://google.com?chrome_host=%5B%3A%3A1%5D")));
  EXPECT_EQ("localhost.corp.google.com:8888",
            ContextualTasksUiService::GetHostFromUrl(
                GURL("https://google.com?"
                     "chrome_host=localhost.corp.google.com:8888")));
  EXPECT_EQ("[::1]:8888",
            ContextualTasksUiService::GetHostFromUrl(
                GURL("https://google.com?chrome_host=%5B%3A%3A1%5D:8888")));

  // Bypasses using URL encoding / delimiters
  EXPECT_EQ(std::nullopt, ContextualTasksUiService::GetHostFromUrl(GURL(
                              "https://google.com?"
                              "chrome_host=attacker.com%2F.corp.google.com")));
  EXPECT_EQ(std::nullopt, ContextualTasksUiService::GetHostFromUrl(GURL(
                              "https://google.com?"
                              "chrome_host=attacker.example%2Fx.localhost")));
  EXPECT_EQ(std::nullopt,
            ContextualTasksUiService::GetHostFromUrl(
                GURL("https://google.com?chrome_host=%3A%3A1%3A8080")));
  EXPECT_EQ(std::nullopt, ContextualTasksUiService::GetHostFromUrl(GURL(
                              "https://google.com?"
                              "chrome_host=attacker.com%5C.corp.google.com")));
  EXPECT_EQ(std::nullopt,
            ContextualTasksUiService::GetHostFromUrl(
                GURL("https://google.com?"
                     "chrome_host=attacker.com@gws-prod.corp.google.com")));
  EXPECT_EQ(std::nullopt,
            ContextualTasksUiService::GetHostFromUrl(
                GURL("https://google.com?chrome_host=evilcorp.google.com")));
  EXPECT_EQ(std::nullopt,
            ContextualTasksUiService::GetHostFromUrl(GURL(
                "https://google.com?chrome_host=corp.google.com.evil.com")));
  EXPECT_EQ(std::nullopt,
            ContextualTasksUiService::GetHostFromUrl(
                GURL("https://google.com?chrome_host=malicious.example.com")));
  EXPECT_EQ(std::nullopt, ContextualTasksUiService::GetHostFromUrl(
                              GURL("https://google.com?other_param=test")));
}

// If the navigation is to sign the user out, ensure it opens outside the
// webview to ensure the user is signed out of the main storage partition.
TEST_F(ContextualTasksUiServiceTest, SignOutNavigation_OpenedInTab) {
  GURL navigated_url(kSignOutUrl);
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_web_content_url);
  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(*service_for_nav_,
              OnNonThreadNavigationInTab(OpenURLParamsHasUrl(navigated_url), _))
      .WillOnce(testing::InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  EXPECT_TRUE(service_for_nav_->HandleNavigationImpl(
      CreateOpenUrlParams(navigated_url, true), web_contents.get(), &tab,
      /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true, false,
      std::nullopt, std::nullopt, blink::mojom::WindowFeatures()));
  run_loop.Run();
}

TEST_F(ContextualTasksUiServiceTest, ForcedEmbeddedPageHostOverride) {
  // By default, there should be no override.
  EXPECT_FALSE(contextual_tasks::GetForcedEmbeddedPageHost().has_value());

  // Set an override and verify it's returned.
  contextual_tasks::SetForcedEmbeddedPageHostOverride(
      contextual_tasks::HostOverride{"test.google.com", std::nullopt});
  EXPECT_EQ((contextual_tasks::HostOverride{"test.google.com", std::nullopt}),
            contextual_tasks::GetForcedEmbeddedPageHost());

  // Set an override with port and verify it's returned.
  contextual_tasks::SetForcedEmbeddedPageHostOverride(
      contextual_tasks::HostOverride{"localhost.corp.google.com", 8888});
  EXPECT_EQ((contextual_tasks::HostOverride{"localhost.corp.google.com", 8888}),
            contextual_tasks::GetForcedEmbeddedPageHost());

  // Clearing the override should return to the default state.
  contextual_tasks::SetForcedEmbeddedPageHostOverride(std::nullopt);
  EXPECT_FALSE(contextual_tasks::GetForcedEmbeddedPageHost().has_value());
}

TEST_F(ContextualTasksUiServiceTest,
       AddRequiredSidePanelUrlChanges_WithHostOverride) {
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  contextual_tasks::SetForcedEmbeddedPageHostOverride(
      contextual_tasks::HostOverride{"test.google.com", std::nullopt});

  GURL url("https://www.google.com/search?q=test");
  GURL new_url = ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
      url, web_contents.get());

  EXPECT_EQ("test.google.com", new_url.host());
  std::string gsc_val;
  EXPECT_TRUE(net::GetValueForKeyInQuery(new_url, "gsc", &gsc_val));
  EXPECT_EQ("2", gsc_val);
  std::string q_val;
  EXPECT_TRUE(net::GetValueForKeyInQuery(new_url, "q", &q_val));
  EXPECT_EQ("test", q_val);

  contextual_tasks::SetForcedEmbeddedPageHostOverride(std::nullopt);
}

TEST_F(ContextualTasksUiServiceTest,
       AddRequiredSidePanelUrlChanges_WithHostOverrideAndPort) {
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  contextual_tasks::SetForcedEmbeddedPageHostOverride(
      contextual_tasks::HostOverride{"localhost.corp.google.com", 8888});

  GURL url("https://www.google.com/search?q=test");
  GURL new_url = ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
      url, web_contents.get());

  EXPECT_EQ("localhost.corp.google.com", new_url.host());
  EXPECT_EQ(8888, new_url.EffectiveIntPort());
  std::string gsc_val;
  EXPECT_TRUE(net::GetValueForKeyInQuery(new_url, "gsc", &gsc_val));
  EXPECT_EQ("2", gsc_val);
  std::string q_val;
  EXPECT_TRUE(net::GetValueForKeyInQuery(new_url, "q", &q_val));
  EXPECT_EQ("test", q_val);

  // Navigating to already-rewritten URL does not trigger further changes (no
  // loop).
  EXPECT_EQ(new_url, ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
                         new_url, web_contents.get()));

  contextual_tasks::SetForcedEmbeddedPageHostOverride(std::nullopt);
}

TEST_F(ContextualTasksUiServiceTest,
       AddRequiredSidePanelUrlChanges_SignInDomain_NotOverridden) {
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  contextual_tasks::SetForcedEmbeddedPageHostOverride(
      contextual_tasks::HostOverride{"test.google.com", std::nullopt});

  GURL signin_url("https://login.corp.google.com/signin");
  GURL new_url = ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
      signin_url, web_contents.get());

  EXPECT_EQ("login.corp.google.com", new_url.host());

  contextual_tasks::SetForcedEmbeddedPageHostOverride(std::nullopt);
}

TEST_F(ContextualTasksUiServiceTest,
       AddRequiredSidePanelUrlChanges_NonHttpOrHttps_NotOverridden) {
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  contextual_tasks::SetForcedEmbeddedPageHostOverride(
      contextual_tasks::HostOverride{"test.google.com", std::nullopt});

  GURL webui_url("chrome://contextual-tasks/?chrome_task_id=123");
  GURL new_url = ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
      webui_url, web_contents.get());

  EXPECT_EQ(webui_url, new_url);

  contextual_tasks::SetForcedEmbeddedPageHostOverride(std::nullopt);
}

TEST_F(ContextualTasksUiServiceTest,
       AddRequiredSidePanelUrlChanges_WithForcedParams) {
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(true));

  base::flat_map<std::string, std::string> forced_params = {
      {"deb", "0"},      {"flag", ""},      {"gsc", "1"},
      {"my param", "1"}, {"note", "a'b c"}, {"nbsp", "\xC2\xA0"}};
  ContextualTasksUiService::SetForcedEmbeddedPageParamsOverrideForProfile(
      profile_.get(), std::move(forced_params));

  GURL url("https://www.google.com/search?udm=50&q=test&deb=1");
  EXPECT_TRUE(service_for_nav_->ShouldAddRequiredSidePanelUrlChanges(
      CreateOpenUrlParams(url, /*is_renderer_initiated=*/true),
      web_contents.get()));

  GURL new_url = ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
      url, web_contents.get());

  std::string val;
  EXPECT_TRUE(net::GetValueForKeyInQuery(new_url, "deb", &val));
  EXPECT_EQ("0", val);
  EXPECT_TRUE(net::GetValueForKeyInQuery(new_url, "flag", &val));
  EXPECT_EQ("", val);
  EXPECT_TRUE(net::GetValueForKeyInQuery(new_url, "gsc", &val));
  EXPECT_EQ("1", val);
  EXPECT_TRUE(net::GetValueForKeyInQuery(new_url, "my+param", &val));
  EXPECT_EQ("1", val);
  EXPECT_TRUE(net::GetValueForKeyInQuery(new_url, "note", &val));
  EXPECT_EQ("a'b c", val);
  EXPECT_TRUE(net::GetValueForKeyInQuery(new_url, "nbsp", &val));
  EXPECT_EQ("%C2%A0", val);
  EXPECT_TRUE(net::GetValueForKeyInQuery(new_url, "q", &val));
  EXPECT_EQ("test", val);

  // Already-rewritten URL requires no further changes even when overriding a
  // common search param like `gsc` or an unescape-blocked Unicode value.
  EXPECT_FALSE(service_for_nav_->ShouldAddRequiredSidePanelUrlChanges(
      CreateOpenUrlParams(new_url, /*is_renderer_initiated=*/true),
      web_contents.get()));
  EXPECT_EQ(new_url, ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
                         new_url, web_contents.get()));

  // Sign-in, CAPTCHA, and non-HTTP/HTTPS URLs are left unmodified.
  const GURL signin_url("https://login.corp.google.com/signin");
  EXPECT_EQ(signin_url,
            ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
                signin_url, web_contents.get()));
  const GURL captcha_url("https://www.google.com/sorry/index");
  EXPECT_EQ(captcha_url,
            ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
                captcha_url, web_contents.get()));
  const GURL webui_url("chrome://contextual-tasks/?chrome_task_id=123");
  EXPECT_EQ(webui_url, ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
                           webui_url, web_contents.get()));
}

TEST_F(ContextualTasksUiServiceTest,
       ForcedEmbeddedPageParams_ScopedPerProfileAndExcludesOtrAndGuest) {
  ContextualTasksUiService::SetForcedEmbeddedPageParamsOverrideForProfile(
      profile_.get(), base::flat_map<std::string, std::string>{{"deb", "0"}});

  // A second regular profile does not inherit `profile_`'s runtime override.
  TestingProfile other_profile;
  EXPECT_TRUE(ContextualTasksUiService::GetForcedEmbeddedPageParamsForProfile(
                  &other_profile)
                  .empty());
  auto other_wc = content::WebContentsTester::CreateTestWebContents(
      &other_profile, content::SiteInstance::Create(&other_profile));
  GURL other_url = ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
      GURL("https://www.google.com/search?q=test"), other_wc.get());
  std::string val;
  EXPECT_FALSE(net::GetValueForKeyInQuery(other_url, "deb", &val));

  // Off-the-record profiles ignore writes and do not read regular profile
  // runtime overrides.
  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  EXPECT_TRUE(ContextualTasksUiService::GetForcedEmbeddedPageParamsForProfile(
                  otr_profile)
                  .empty());
  ContextualTasksUiService::SetForcedEmbeddedPageParamsOverrideForProfile(
      otr_profile, base::flat_map<std::string, std::string>{{"gl", "fr"}});
  EXPECT_TRUE(ContextualTasksUiService::GetForcedEmbeddedPageParamsForProfile(
                  otr_profile)
                  .empty());
  auto otr_wc = content::WebContentsTester::CreateTestWebContents(
      otr_profile, content::SiteInstance::Create(otr_profile));
  GURL otr_url = ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
      GURL("https://www.google.com/search?q=test"), otr_wc.get());
  EXPECT_FALSE(net::GetValueForKeyInQuery(otr_url, "deb", &val));
  EXPECT_FALSE(net::GetValueForKeyInQuery(otr_url, "gl", &val));

  // Guest profiles ignore writes and do not read regular profile runtime
  // overrides.
  std::unique_ptr<TestingProfile> guest_profile =
      TestingProfile::Builder().SetGuestSession().Build();
  EXPECT_TRUE(ContextualTasksUiService::GetForcedEmbeddedPageParamsForProfile(
                  guest_profile.get())
                  .empty());
  ContextualTasksUiService::SetForcedEmbeddedPageParamsOverrideForProfile(
      guest_profile.get(),
      base::flat_map<std::string, std::string>{{"gl", "de"}});
  EXPECT_TRUE(ContextualTasksUiService::GetForcedEmbeddedPageParamsForProfile(
                  guest_profile.get())
                  .empty());
}

TEST_F(ContextualTasksUiServiceTest,
       DebugUiBorders_DefaultsOffAndScopedPerProfileExcludesOtrAndGuest) {
  EXPECT_FALSE(
      ContextualTasksUiService::IsDebugUiBordersEnabledForProfile(nullptr));
  ContextualTasksUiService::SetDebugUiBordersEnabledForProfile(nullptr, true);
  EXPECT_FALSE(
      ContextualTasksUiService::IsDebugUiBordersEnabledForProfile(nullptr));

  EXPECT_FALSE(ContextualTasksUiService::IsDebugUiBordersEnabledForProfile(
      profile_.get()));
  ContextualTasksUiService::SetDebugUiBordersEnabledForProfile(profile_.get(),
                                                               true);
  EXPECT_TRUE(ContextualTasksUiService::IsDebugUiBordersEnabledForProfile(
      profile_.get()));

  // A second regular profile does not inherit `profile_`'s debug border state.
  TestingProfile other_profile;
  EXPECT_FALSE(ContextualTasksUiService::IsDebugUiBordersEnabledForProfile(
      &other_profile));
  ContextualTasksUiService::SetDebugUiBordersEnabledForProfile(&other_profile,
                                                               false);
  EXPECT_TRUE(ContextualTasksUiService::IsDebugUiBordersEnabledForProfile(
      profile_.get()));

  // Off-the-record profiles always return false and ignore writes.
  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  EXPECT_FALSE(
      ContextualTasksUiService::IsDebugUiBordersEnabledForProfile(otr_profile));
  ContextualTasksUiService::SetDebugUiBordersEnabledForProfile(otr_profile,
                                                               true);
  EXPECT_FALSE(
      ContextualTasksUiService::IsDebugUiBordersEnabledForProfile(otr_profile));

  // Guest profiles always return false and ignore writes.
  std::unique_ptr<TestingProfile> guest_profile =
      TestingProfile::Builder().SetGuestSession().Build();
  EXPECT_FALSE(ContextualTasksUiService::IsDebugUiBordersEnabledForProfile(
      guest_profile.get()));
  ContextualTasksUiService::SetDebugUiBordersEnabledForProfile(
      guest_profile.get(), true);
  EXPECT_FALSE(ContextualTasksUiService::IsDebugUiBordersEnabledForProfile(
      guest_profile.get()));

  ContextualTasksUiService::SetDebugUiBordersEnabledForProfile(profile_.get(),
                                                               false);
  EXPECT_FALSE(ContextualTasksUiService::IsDebugUiBordersEnabledForProfile(
      profile_.get()));
}

TEST_F(ContextualTasksUiServiceTest,
       ForcedEmbeddedPageParams_InvalidEntriesFilteredAndNoLoop) {
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(true));

  ContextualTasksUiService::SetForcedEmbeddedPageParamsOverrideForProfile(
      profile_.get(),
      base::flat_map<std::string, std::string>{{"", "ignored"},
                                               {"a'b", "1"},
                                               {"ctrl_key\t", "1"},
                                               {"ctrl_val", "v\t"},
                                               {"valid", "ok"}});

  const base::flat_map<std::string, std::string> expected = {{"valid", "ok"}};
  EXPECT_EQ(expected,
            ContextualTasksUiService::GetForcedEmbeddedPageParamsForProfile(
                profile_.get()));

  GURL url = ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
      GURL("https://www.google.com/search?q=test"), web_contents.get());
  EXPECT_FALSE(service_for_nav_->ShouldAddRequiredSidePanelUrlChanges(
      CreateOpenUrlParams(url, /*is_renderer_initiated=*/true),
      web_contents.get()));
  EXPECT_FALSE(service_for_nav_->AddRequiredSidePanelUrlChanges(
      CreateOpenUrlParams(url, /*is_renderer_initiated=*/true),
      web_contents.get()));
}

TEST_F(
    ContextualTasksUiServiceTest,
    ForcedEmbeddedPageParams_EmptyMapSuppressesFeatureParamAndNulloptResets) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeatureWithParameters(
      contextual_tasks::kContextualTasks,
      {{"contextual-tasks-forced-embedded-page-params", "hl=ja&cs=1"}});

  const base::flat_map<std::string, std::string> expected_from_flag = {
      {"cs", "1"}, {"hl", "ja"}};
  EXPECT_EQ(expected_from_flag,
            ContextualTasksUiService::GetForcedEmbeddedPageParamsForProfile(
                profile_.get()));

  // An explicit empty map suppresses feature param defaults.
  ContextualTasksUiService::SetForcedEmbeddedPageParamsOverrideForProfile(
      profile_.get(), base::flat_map<std::string, std::string>{});
  EXPECT_TRUE(ContextualTasksUiService::GetForcedEmbeddedPageParamsForProfile(
                  profile_.get())
                  .empty());

  // Passing `std::nullopt` restores the feature param fallback.
  ContextualTasksUiService::SetForcedEmbeddedPageParamsOverrideForProfile(
      profile_.get(), std::nullopt);
  EXPECT_EQ(expected_from_flag,
            ContextualTasksUiService::GetForcedEmbeddedPageParamsForProfile(
                profile_.get()));
}

TEST_F(ContextualTasksUiServiceTest,
       AddRequiredSidePanelUrlChanges_ForceCountryCodeUS) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {contextual_tasks::kContextualTasksForceCountryCodeUS,
       contextual_tasks::kContextualTasksSidePanelRearchitecture},
      {});

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  GURL url("https://www.google.com/search?q=test");
  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);
  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(url, /*is_renderer_initiated=*/false),
      web_contents.get(), /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true,
      /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  GURL new_url = ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
      url, web_contents.get());

  std::string hl_val;
  EXPECT_TRUE(net::GetValueForKeyInQuery(new_url, "hl", &hl_val));
  EXPECT_EQ("US", hl_val);

  std::string gl_val;
  EXPECT_TRUE(net::GetValueForKeyInQuery(new_url, "gl", &gl_val));
  EXPECT_EQ("us", gl_val);

  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(new_url, /*is_renderer_initiated=*/false),
      web_contents.get(), /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true,
      /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
}

TEST_F(ContextualTasksUiServiceTest, IsWebContentsInSidePanel) {
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  // Null web contents returns false.
  EXPECT_FALSE(service_for_nav_->IsWebContentsInSidePanel(nullptr));

  // Regular web contents not in side panel returns false.
  EXPECT_FALSE(service_for_nav_->IsWebContentsInSidePanel(web_contents.get()));
}

TEST_F(ContextualTasksUiServiceTest, IsAllowedSidePanelUrl) {
  EXPECT_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillRepeatedly(testing::Return(false));
  EXPECT_CALL(*aim_eligibility_service_, IsAimUrl(GURL("https://g.ai/"), _))
      .WillOnce(testing::Return(true));
  EXPECT_CALL(*aim_eligibility_service_,
              IsAimUrl(GURL("https://www.g.ai/chat"), _))
      .WillOnce(testing::Return(true));

  // AI URL is allowed.
  EXPECT_TRUE(service_for_nav_->IsAllowedSidePanelUrl(GURL("https://g.ai/")));
  EXPECT_TRUE(
      service_for_nav_->IsAllowedSidePanelUrl(GURL("https://www.g.ai/chat")));

  // Valid search results page is allowed.
  EXPECT_TRUE(service_for_nav_->IsAllowedSidePanelUrl(
      GURL("https://www.google.com/search?q=query")));
  EXPECT_TRUE(service_for_nav_->IsAllowedSidePanelUrl(
      GURL("https://www.google.com/search?lns_mode=un")));

  // Sign-in domain is allowed.
  EXPECT_TRUE(service_for_nav_->IsAllowedSidePanelUrl(
      GURL("https://login.corp.google.com/signin")));

  // Google CAPTCHA is allowed.
  EXPECT_TRUE(service_for_nav_->IsAllowedSidePanelUrl(GURL(
      "https://www.google.com/sorry/index?continue=https://www.google.com/")));

  // External web domains are not allowed.
  EXPECT_FALSE(
      service_for_nav_->IsAllowedSidePanelUrl(GURL("https://www.example.com")));
  EXPECT_FALSE(service_for_nav_->IsAllowedSidePanelUrl(
      GURL("https://en.wikipedia.org/")));

  // Invalid or non-HTTP(S) schemes are not allowed.
  EXPECT_FALSE(
      service_for_nav_->IsAllowedSidePanelUrl(GURL("chrome://settings")));
  EXPECT_FALSE(
      service_for_nav_->IsAllowedSidePanelUrl(GURL("javascript:alert(1)")));
  EXPECT_FALSE(service_for_nav_->IsAllowedSidePanelUrl(GURL("about:blank")));
  EXPECT_FALSE(service_for_nav_->IsAllowedSidePanelUrl(
      GURL("file:///path/to/test.pdf")));
}

TEST_F(ContextualTasksUiServiceTest, CanUrlCommitInSidePanel) {
  EXPECT_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillRepeatedly(testing::Return(false));
  EXPECT_CALL(*aim_eligibility_service_, IsAimUrl(GURL("https://g.ai/"), _))
      .WillOnce(testing::Return(true));
  EXPECT_CALL(*aim_eligibility_service_,
              IsAimUrl(GURL("https://g.ai/#:~:text=highlight"), _))
      .WillOnce(testing::Return(true));

  // Allowed side panel URLs without text fragments can commit in the panel.
  EXPECT_TRUE(service_for_nav_->CanUrlCommitInSidePanel(GURL("https://g.ai/")));
  EXPECT_TRUE(service_for_nav_->CanUrlCommitInSidePanel(
      GURL("https://www.google.com/search?q=query")));
  EXPECT_TRUE(service_for_nav_->CanUrlCommitInSidePanel(
      GURL("https://login.corp.google.com/signin")));
  EXPECT_TRUE(service_for_nav_->CanUrlCommitInSidePanel(GURL(
      "https://www.google.com/sorry/index?continue=https://www.google.com/")));

  // Text-fragment citations are routed to the tab strip and cannot commit in
  // the panel even on otherwise allowed hosts.
  EXPECT_FALSE(service_for_nav_->CanUrlCommitInSidePanel(
      GURL("https://www.google.com/search?q=query#:~:text=highlight")));
  EXPECT_FALSE(service_for_nav_->CanUrlCommitInSidePanel(
      GURL("https://g.ai/#:~:text=highlight")));

  // Shopping mode, external domains, and non-HTTP(S) schemes cannot commit in
  // the panel.
  EXPECT_FALSE(service_for_nav_->CanUrlCommitInSidePanel(
      GURL("https://www.google.com/search?udm=28&q=shoes")));
  EXPECT_FALSE(service_for_nav_->CanUrlCommitInSidePanel(
      GURL("https://www.example.com")));
  EXPECT_FALSE(service_for_nav_->CanUrlCommitInSidePanel(GURL("about:blank")));
}

TEST_F(ContextualTasksUiServiceTest, IsRestorableSidePanelUrl) {
  EXPECT_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillRepeatedly(testing::Return(false));
  EXPECT_CALL(*aim_eligibility_service_, IsAimUrl(GURL("https://g.ai/"), _))
      .WillOnce(testing::Return(true));

  // AI URLs and valid search results pages, like a Lens search, can be loaded
  // again.
  EXPECT_TRUE(
      service_for_nav_->IsRestorableSidePanelUrl(GURL("https://g.ai/")));
  EXPECT_TRUE(service_for_nav_->IsRestorableSidePanelUrl(
      GURL("https://www.google.com/search?q=query")));
  EXPECT_TRUE(service_for_nav_->IsRestorableSidePanelUrl(
      GURL("https://www.google.com/search?lns_mode=un")));

  // Pages that the side panel only shows temporarily can't.
  EXPECT_FALSE(service_for_nav_->IsRestorableSidePanelUrl(
      GURL("https://login.corp.google.com/signin")));
  EXPECT_FALSE(service_for_nav_->IsRestorableSidePanelUrl(GURL(
      "https://www.google.com/sorry/index?continue=https://www.google.com/")));

  // Pages that the side panel doesn't allow can't either.
  EXPECT_FALSE(service_for_nav_->IsRestorableSidePanelUrl(
      GURL("https://www.example.com")));
  EXPECT_FALSE(service_for_nav_->IsRestorableSidePanelUrl(GURL("about:blank")));
}

TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_PostRearchitecture_NotInSidePanel) {
  base::test::ScopedFeatureList scoped_feature_list(
      contextual_tasks::kContextualTasksSidePanelRearchitecture);

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  service_for_nav_->SetIsWebContentsInSidePanelForTesting(false);

  // External link clicked outside side panel should not be intercepted by
  // post-rearch handler.
  GURL external_url("https://example.com/page");
  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(external_url, /*is_renderer_initiated=*/true),
      web_contents.get(), /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/false,
      /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
}

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_PostRearchitecture_SidePanel_ExternalHttpUrl_RoutesToTab) {
  base::test::ScopedFeatureList scoped_feature_list(
      contextual_tasks::kContextualTasksSidePanelRearchitecture);

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(testing::Return(false));

  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  GURL external_url("https://example.com/article");

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _))
      .WillOnce([&](const content::OpenURLParams& params,
                    const blink::mojom::WindowFeatures& features,
                    base::WeakPtr<BrowserWindowInterface> browser) {
        EXPECT_EQ(external_url, params.url);
        // `kCurrentTab` should be converted to `kNewForegroundTab`.
        EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewForegroundTab,
                  params.disposition);
        run_loop.Quit();
      });

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(external_url, /*is_renderer_initiated=*/true),
      web_contents.get(), /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/false,
      /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  run_loop.Run();

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.AiResponse.UserAction.LinkClicked.Panel", true, 1);
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "ContextualTasks.AiResponse.UserAction.LinkClicked.Panel"));
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.AiResponse.UserAction.LinkClicked.Panel.OpenDisposition",
      ContextualTasksLinkOpenDisposition::kCurrentTab, 1);
}

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_PostRearchitecture_SidePanel_PreservesNewTabDisposition) {
  base::test::ScopedFeatureList scoped_feature_list(
      contextual_tasks::kContextualTasksSidePanelRearchitecture);

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(testing::Return(false));

  base::HistogramTester histogram_tester;

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  GURL external_url("https://example.com/article");

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _))
      .WillOnce([&](const content::OpenURLParams& params,
                    const blink::mojom::WindowFeatures& features,
                    base::WeakPtr<BrowserWindowInterface> browser) {
        EXPECT_EQ(external_url, params.url);
        EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
                  params.disposition);
        run_loop.Quit();
      });

  content::OpenURLParams open_params(
      external_url, content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui::PageTransition::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/true);
  open_params.user_gesture = true;

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      std::move(open_params), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/false, /*is_mobile_ua=*/false, std::nullopt,
      std::nullopt, blink::mojom::WindowFeatures()));

  run_loop.Run();

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.AiResponse.UserAction.LinkClicked.Panel", true, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.AiResponse.UserAction.LinkClicked.Panel.OpenDisposition",
      ContextualTasksLinkOpenDisposition::kNewBackgroundTab, 1);
}

TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_PostRearchitecture_SidePanel_NonHttpUrl_NotRouted) {
  base::test::ScopedFeatureList scoped_feature_list(
      contextual_tasks::kContextualTasksSidePanelRearchitecture);

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  // Non-HTTP(S) schemes must not be dispatched via OpenUrl.
  EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _)).Times(0);

  GURL js_url("javascript:alert(1)");
  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(js_url, /*is_renderer_initiated=*/true),
      web_contents.get(), /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/false,
      /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  GURL file_url("file:///path/to/test.pdf");
  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(file_url, /*is_renderer_initiated=*/true),
      web_contents.get(), /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/false,
      /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
}

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_PostRearchitecture_SidePanel_AllowedUrlWithParams_Proceeds) {
  base::test::ScopedFeatureList scoped_feature_list(
      contextual_tasks::kContextualTasksSidePanelRearchitecture);

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  // Generate an allowed search URL that already contains all required side
  // panel parameters.
  GURL raw_search_url("https://www.google.com/search?q=test");
  GURL allowed_url_with_params =
      ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
          raw_search_url, web_contents.get());

  // Should not call OpenUrl.
  EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _)).Times(0);

  // Since it is an allowed side panel URL and has all params, it proceeds in
  // side panel (returns false).
  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(allowed_url_with_params,
                          /*is_renderer_initiated=*/true),
      web_contents.get(), /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true,
      /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
}

TEST_F(ContextualTasksUiServiceTest,
       ShouldHandleCitationClick_TextFragmentUrl) {
  base::test::ScopedFeatureList scoped_feature_list(
      contextual_tasks::kContextualTasksSidePanelRearchitecture);

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(testing::Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  GURL fragment_url("https://example.com/article#:~:text=sample+text");
  EXPECT_TRUE(service_for_nav_->ShouldHandleCitationClick(
      CreateOpenUrlParams(fragment_url, /*is_renderer_initiated=*/true),
      web_contents.get()));

  // Renderer-initiated navigations without a user gesture must not be treated
  // as citation clicks.
  EXPECT_FALSE(service_for_nav_->ShouldHandleCitationClick(
      CreateOpenUrlParams(fragment_url, /*is_renderer_initiated=*/true,
                          ui::PageTransition::PAGE_TRANSITION_AUTO_TOPLEVEL,
                          /*user_gesture=*/false),
      web_contents.get()));
}

TEST_F(ContextualTasksUiServiceTest,
       ShouldHandleCitationClick_AllowedSearchUrl_NoFragment) {
  base::test::ScopedFeatureList scoped_feature_list(
      contextual_tasks::kContextualTasksSidePanelRearchitecture);

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  GURL srp_url("https://www.google.com/search?q=test");
  EXPECT_FALSE(service_for_nav_->ShouldHandleCitationClick(
      CreateOpenUrlParams(srp_url, /*is_renderer_initiated=*/true),
      web_contents.get()));
}

TEST_F(ContextualTasksUiServiceTest,
       ShouldHandleCitationClick_ExternalUrl_NoFragmentOrTab_ReturnsFalse) {
  base::test::ScopedFeatureList scoped_feature_list(
      contextual_tasks::kContextualTasksSidePanelRearchitecture);

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(testing::Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  GURL external_url("https://example.com/page");
  EXPECT_FALSE(service_for_nav_->ShouldHandleCitationClick(
      CreateOpenUrlParams(external_url, /*is_renderer_initiated=*/true),
      web_contents.get()));
}

TEST_F(ContextualTasksUiServiceTest, ShouldHandleCitationClick_NotInSidePanel) {
  base::test::ScopedFeatureList scoped_feature_list(
      contextual_tasks::kContextualTasksSidePanelRearchitecture);

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  service_for_nav_->SetIsWebContentsInSidePanelForTesting(false);

  GURL fragment_url("https://example.com/article#:~:text=sample+text");
  EXPECT_FALSE(service_for_nav_->ShouldHandleCitationClick(
      CreateOpenUrlParams(fragment_url, /*is_renderer_initiated=*/true),
      web_contents.get()));
}

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_PostRearchitecture_SidePanel_CitationLink_ExistingTab_HighlightsText) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {contextual_tasks::kContextualTasksSidePanelRearchitecture},
      {contextual_tasks::kContextualTasksClobberActiveTab});

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(testing::Return(false));

  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  auto panel_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  auto tab_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      tab_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);
  contextual_tasks_service_->AssociateTabWithTask(
      task_id, sessions::SessionTabHelper::IdForTab(tab_contents.get()));

  GURL panel_url = net::AppendOrReplaceQueryParameter(
      GURL("https://www.google.com/search?udm=50"), "chrome_task_id",
      task_id.AsLowercaseString());
  content::WebContentsTester::For(panel_contents.get())
      ->SetLastCommittedURL(panel_url);

  GURL article_url("https://example.com/article");
  content::WebContentsTester::For(tab_contents.get())
      ->SetLastCommittedURL(article_url);

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetContents).WillByDefault(Return(tab_contents.get()));

  NiceMock<MockBrowserWindowInterface> browser;
  NiceMock<MockTabListInterface> mock_tab_list;
  ON_CALL(mock_tab_list, GetTabCount).WillByDefault(Return(1));
  ON_CALL(mock_tab_list, GetTab(0)).WillByDefault(Return(&mock_tab));
  ON_CALL(mock_tab_list, GetActiveTab).WillByDefault(Return(&mock_tab));
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      browser.GetUnownedUserDataHost(), mock_tab_list);

  webui::SetBrowserWindowInterface(panel_contents.get(), &browser);

  service_for_nav_->SetSidePanelWebContentsForTesting(panel_contents.get());

  GURL citation_url("https://example.com/article#:~:text=sample+text");

  // Without a user gesture, a renderer-initiated navigation to the citation URL
  // must be blocked without focusing the existing tab, creating a
  // TextFinderManager, or spawning a new tab via OpenUrl.
  {
    EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _)).Times(0);

    EXPECT_TRUE(service_for_nav_->HandleNavigation(
        CreateOpenUrlParams(citation_url, /*is_renderer_initiated=*/true,
                            ui::PageTransition::PAGE_TRANSITION_AUTO_TOPLEVEL,
                            /*user_gesture=*/false),
        panel_contents.get(), /*is_from_embedded_page=*/false,
        /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/false,
        /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
        blink::mojom::WindowFeatures()));

    base::RunLoop flush_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, flush_loop.QuitClosure());
    flush_loop.Run();
    EXPECT_FALSE(companion::TextFinderManager::GetForPage(
        tab_contents->GetPrimaryPage()));
    EXPECT_EQ(0, histogram_tester.GetBucketCount(
                     "ContextualTasks.AiResponse.UserAction.LinkClicked.Panel",
                     true));
    EXPECT_EQ(0,
              user_action_tester.GetActionCount(
                  "ContextualTasks.AiResponse.UserAction.LinkClicked.Panel"));
    testing::Mock::VerifyAndClearExpectations(service_for_nav_.get());
  }

  // With a user gesture, since the existing tab is found, it should highlight
  // text on that tab and NOT route to OpenUrl.
  EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _)).Times(0);

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(citation_url, /*is_renderer_initiated=*/true),
      panel_contents.get(), /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/false,
      /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  EXPECT_EQ(
      1, histogram_tester.GetBucketCount(
             "ContextualTasks.AiResponse.UserAction.LinkClicked.Panel", true));
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "ContextualTasks.AiResponse.UserAction.LinkClicked.Panel"));
}

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_PostRearchitecture_Lens_CitationFallback_WithoutUserGesture_Blocked) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {contextual_tasks::kContextualTasksSidePanelRearchitecture},
      {contextual_tasks::kContextualTasksClobberActiveTab});

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(testing::Return(false));

  base::HistogramTester histogram_tester;

  auto panel_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  auto tab_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      tab_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);
  ON_CALL(*contextual_tasks_service_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  GURL panel_url = net::AppendOrReplaceQueryParameter(
      GURL("https://www.google.com/search?q=lens"), "chrome_task_id",
      task_id.AsLowercaseString());
  content::WebContentsTester::For(panel_contents.get())
      ->SetLastCommittedURL(panel_url);

  GURL srp_url("https://www.google.com/search?q=secret");
  content::WebContentsTester::For(tab_contents.get())
      ->SetLastCommittedURL(srp_url);

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetContents).WillByDefault(Return(tab_contents.get()));
  NiceMock<MockBrowserWindowInterface> browser;
  NiceMock<MockTabListInterface> mock_tab_list;
  ON_CALL(mock_tab_list, GetTabCount).WillByDefault(Return(1));
  ON_CALL(mock_tab_list, GetTab(0)).WillByDefault(Return(&mock_tab));
  ON_CALL(mock_tab_list, GetActiveTab).WillByDefault(Return(&mock_tab));
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      browser.GetUnownedUserDataHost(), mock_tab_list);
  webui::SetBrowserWindowInterface(panel_contents.get(), &browser);
  service_for_nav_->SetSidePanelWebContentsForTesting(panel_contents.get());

  // A Google SRP URL with a text fragment enters HandleLensNavigation() and
  // falls back to HandleCitationClick(). Without a user gesture, it must be
  // blocked without creating a TextFinderManager, recording LinkClicked
  // metrics, or spawning a new tab via OpenUrl.
  GURL srp_citation_url("https://www.google.com/search?q=secret#:~:text=foo");
  EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _)).Times(0);

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(srp_citation_url, /*is_renderer_initiated=*/true,
                          ui::PageTransition::PAGE_TRANSITION_AUTO_TOPLEVEL,
                          /*user_gesture=*/false),
      panel_contents.get(), /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/false,
      /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  base::RunLoop flush_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_loop.QuitClosure());
  flush_loop.Run();
  EXPECT_FALSE(
      companion::TextFinderManager::GetForPage(tab_contents->GetPrimaryPage()));
  EXPECT_EQ(
      0, histogram_tester.GetBucketCount(
             "ContextualTasks.AiResponse.UserAction.LinkClicked.Panel", true));
}

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_PostRearchitecture_SidePanel_CitationLink_BackgroundTab_OpensNewTab) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {contextual_tasks::kContextualTasksSidePanelRearchitecture,
       contextual_tasks::kContextualTasksSidePanelTabState},
      {contextual_tasks::kContextualTasksClobberActiveTab});

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(testing::Return(false));

  auto panel_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  auto background_tab_contents =
      content::WebContentsTester::CreateTestWebContents(
          profile_.get(), content::SiteInstance::Create(profile_.get()));
  auto active_tab_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      background_tab_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));
  sessions::SessionTabHelper::CreateForWebContents(
      active_tab_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);
  ON_CALL(*contextual_tasks_service_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  GURL panel_url = net::AppendOrReplaceQueryParameter(
      GURL("https://www.google.com/search?udm=50"), "chrome_task_id",
      task_id.AsLowercaseString());
  content::WebContentsTester::For(panel_contents.get())
      ->SetLastCommittedURL(panel_url);

  GURL article_url("https://example.com/article");
  content::WebContentsTester::For(background_tab_contents.get())
      ->SetLastCommittedURL(article_url);
  content::WebContentsTester::For(active_tab_contents.get())
      ->SetLastCommittedURL(GURL("https://example.com/other"));

  tabs::MockTabInterface background_tab;
  ON_CALL(background_tab, GetContents)
      .WillByDefault(Return(background_tab_contents.get()));
  tabs::MockTabInterface active_tab;
  ON_CALL(active_tab, GetContents)
      .WillByDefault(Return(active_tab_contents.get()));

  NiceMock<MockBrowserWindowInterface> browser;
  NiceMock<MockTabListInterface> mock_tab_list;
  ON_CALL(mock_tab_list, GetTabCount).WillByDefault(Return(2));
  ON_CALL(mock_tab_list, GetTab(0)).WillByDefault(Return(&background_tab));
  ON_CALL(mock_tab_list, GetTab(1)).WillByDefault(Return(&active_tab));
  ON_CALL(mock_tab_list, GetActiveTab).WillByDefault(Return(&active_tab));
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      browser.GetUnownedUserDataHost(), mock_tab_list);

  webui::SetBrowserWindowInterface(panel_contents.get(), &browser);

  service_for_nav_->SetSidePanelWebContentsForTesting(panel_contents.get());

  GURL citation_url("https://example.com/article#:~:text=sample+text");

  // Background tab should NOT be activated; instead, a new foreground tab
  // should be opened via OpenUrl.
  EXPECT_CALL(mock_tab_list, ActivateTab(_)).Times(0);

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _))
      .WillOnce([&](const content::OpenURLParams& params,
                    const blink::mojom::WindowFeatures& features,
                    base::WeakPtr<BrowserWindowInterface> target_browser) {
        EXPECT_EQ(citation_url, params.url);
        EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewForegroundTab,
                  params.disposition);
        run_loop.Quit();
      });

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(citation_url, /*is_renderer_initiated=*/true),
      panel_contents.get(), /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/false,
      /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  run_loop.Run();
}

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_PreRearchitecture_SidePanel_ThreadLink_WithoutUserGesture_NotHandledAsThreadLink) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {}, {contextual_tasks::kContextualTasksSidePanelRearchitecture,
           kAimTriggeredThreadLinks});

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));
  ON_CALL(*aim_eligibility_service_, IsAimHost(_, _))
      .WillByDefault(Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(GURL(chrome::kChromeUIContextualTasksURL));

  GURL citation_url("https://example.com/article#:~:text=sample+text");

  // In the pre-rearchitecture flow, a renderer-initiated navigation without a
  // user gesture must not be dispatched to OnThreadLinkClicked and should
  // instead open as a standard new foreground tab via OpenUrl.
  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(_, _, _, _, _)).Times(0);
  EXPECT_CALL(
      *service_for_nav_,
      OpenUrl(testing::Field(&content::OpenURLParams::url, citation_url), _, _))
      .WillOnce(testing::InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));

  EXPECT_TRUE(service_for_nav_->HandleNavigationImpl(
      CreateOpenUrlParams(citation_url, /*is_renderer_initiated=*/true,
                          ui::PageTransition::PAGE_TRANSITION_AUTO_TOPLEVEL,
                          /*user_gesture=*/false),
      web_contents.get(), /*tab=*/nullptr,
      /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true,
      /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  run_loop.Run();
}

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_PostRearchitecture_Lens_OrganicResultClick_ExistingActiveTab_OpensNewTab) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {contextual_tasks::kContextualTasksSidePanelRearchitecture,
       contextual_tasks::kContextualTasksSidePanelTabState},
      {contextual_tasks::kContextualTasksClobberActiveTab});

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(testing::Return(false));

  auto panel_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  auto active_tab_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      active_tab_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);
  ON_CALL(*contextual_tasks_service_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  GURL panel_url = net::AppendOrReplaceQueryParameter(
      GURL("https://www.google.com/search?q=test"), "chrome_task_id",
      task_id.AsLowercaseString());
  content::WebContentsTester::For(panel_contents.get())
      ->SetLastCommittedURL(panel_url);

  GURL organic_url("https://example.com/organic_result");
  content::WebContentsTester::For(active_tab_contents.get())
      ->SetLastCommittedURL(organic_url);

  tabs::MockTabInterface active_tab;
  ON_CALL(active_tab, GetContents)
      .WillByDefault(Return(active_tab_contents.get()));

  NiceMock<MockBrowserWindowInterface> browser;
  NiceMock<MockTabListInterface> mock_tab_list;
  ON_CALL(mock_tab_list, GetTabCount).WillByDefault(Return(1));
  ON_CALL(mock_tab_list, GetTab(0)).WillByDefault(Return(&active_tab));
  ON_CALL(mock_tab_list, GetActiveTab).WillByDefault(Return(&active_tab));
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      browser.GetUnownedUserDataHost(), mock_tab_list);

  webui::SetBrowserWindowInterface(panel_contents.get(), &browser);

  service_for_nav_->SetSidePanelWebContentsForTesting(panel_contents.get());

  // Even though the active tab already has `organic_url` open and is associated
  // with the task, clicking an organic search result link without text
  // fragments must still open a new foreground tab.
  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _))
      .WillOnce([&](const content::OpenURLParams& params,
                    const blink::mojom::WindowFeatures& features,
                    base::WeakPtr<BrowserWindowInterface> target_browser) {
        EXPECT_EQ(organic_url, params.url);
        EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewForegroundTab,
                  params.disposition);
        run_loop.Quit();
      });

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(organic_url, /*is_renderer_initiated=*/true),
      panel_contents.get(), /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/false,
      /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  run_loop.Run();
}

TEST_F(ContextualTasksUiServiceTest,
       ShouldAllowNewTabOpen_OnlyBlocksActiveTabCitations) {
  auto background_tab_contents =
      content::WebContentsTester::CreateTestWebContents(
          profile_.get(), content::SiteInstance::Create(profile_.get()));
  auto active_tab_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      background_tab_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));
  sessions::SessionTabHelper::CreateForWebContents(
      active_tab_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);
  ON_CALL(*contextual_tasks_service_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  content::WebContentsTester::For(background_tab_contents.get())
      ->SetLastCommittedURL(GURL("https://example.com/background"));
  content::WebContentsTester::For(active_tab_contents.get())
      ->SetLastCommittedURL(GURL("https://example.com/active"));

  tabs::MockTabInterface background_tab;
  ON_CALL(background_tab, GetContents)
      .WillByDefault(Return(background_tab_contents.get()));
  tabs::MockTabInterface active_tab;
  ON_CALL(active_tab, GetContents)
      .WillByDefault(Return(active_tab_contents.get()));

  NiceMock<MockBrowserWindowInterface> browser;
  NiceMock<MockTabListInterface> mock_tab_list;
  ON_CALL(mock_tab_list, GetTabCount).WillByDefault(Return(2));
  ON_CALL(mock_tab_list, GetTab(0)).WillByDefault(Return(&background_tab));
  ON_CALL(mock_tab_list, GetTab(1)).WillByDefault(Return(&active_tab));
  ON_CALL(mock_tab_list, GetActiveTab).WillByDefault(Return(&active_tab));
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      browser.GetUnownedUserDataHost(), mock_tab_list);

  // When kContextualTasksSidePanelTabState is disabled, any matching open tab
  // in the task blocks opening a new tab.
  {
    base::test::ScopedFeatureList disabled_feature_list;
    disabled_feature_list.InitAndDisableFeature(
        contextual_tasks::kContextualTasksSidePanelTabState);
    EXPECT_FALSE(service_for_nav_->ShouldAllowNewTabOpen(
        GURL("https://example.com/active"), &browser, task_id));
    EXPECT_FALSE(service_for_nav_->ShouldAllowNewTabOpen(
        GURL("https://example.com/background#:~:text=foo"), &browser, task_id));
  }

  // When kContextualTasksSidePanelTabState is enabled, only text fragment
  // citations matching the active tab block opening a new tab.
  base::test::ScopedFeatureList enabled_feature_list(
      contextual_tasks::kContextualTasksSidePanelTabState);
  // Regular URL without text fragments on active tab allows new tab open.
  EXPECT_TRUE(service_for_nav_->ShouldAllowNewTabOpen(
      GURL("https://example.com/active"), &browser, task_id));

  // Text fragment citation matching background tab allows new tab open.
  EXPECT_TRUE(service_for_nav_->ShouldAllowNewTabOpen(
      GURL("https://example.com/background#:~:text=foo"), &browser, task_id));

  // Text fragment citation matching active tab blocks new tab open so it can
  // be highlighted in-place.
  EXPECT_FALSE(service_for_nav_->ShouldAllowNewTabOpen(
      GURL("https://example.com/active#:~:text=foo"), &browser, task_id));
}

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_PostRearchitecture_SidePanel_CitationLink_ExistingTab_ClobberEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {contextual_tasks::kContextualTasksSidePanelRearchitecture,
       contextual_tasks::kContextualTasksClobberActiveTab},
      {});

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(testing::Return(false));

  base::HistogramTester histogram_tester;

  auto panel_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  auto tab_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      tab_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);
  contextual_tasks_service_->AssociateTabWithTask(
      task_id, sessions::SessionTabHelper::IdForTab(tab_contents.get()));

  GURL panel_url = net::AppendOrReplaceQueryParameter(
      GURL("https://www.google.com/search?udm=50"), "chrome_task_id",
      task_id.AsLowercaseString());
  content::WebContentsTester::For(panel_contents.get())
      ->SetLastCommittedURL(panel_url);

  GURL article_url("https://example.com/article");
  content::WebContentsTester::For(tab_contents.get())
      ->SetLastCommittedURL(article_url);

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetContents).WillByDefault(Return(tab_contents.get()));

  NiceMock<MockBrowserWindowInterface> browser;
  NiceMock<MockTabListInterface> mock_tab_list;
  ON_CALL(mock_tab_list, GetTabCount).WillByDefault(Return(1));
  ON_CALL(mock_tab_list, GetTab(0)).WillByDefault(Return(&mock_tab));
  ON_CALL(mock_tab_list, GetActiveTab).WillByDefault(Return(&mock_tab));
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      browser.GetUnownedUserDataHost(), mock_tab_list);

  webui::SetBrowserWindowInterface(panel_contents.get(), &browser);

  service_for_nav_->SetSidePanelWebContentsForTesting(panel_contents.get());

  GURL citation_url("https://example.com/article#:~:text=sample+text");

  EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _)).Times(0);

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(citation_url, /*is_renderer_initiated=*/true),
      panel_contents.get(), /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/false,
      /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  // Active tab was clobbered to the citation URL.
  EXPECT_EQ(citation_url, tab_contents->GetVisibleURL());
  EXPECT_EQ(
      1, histogram_tester.GetBucketCount(
             "ContextualTasks.AiResponse.UserAction.LinkClicked.Panel", true));
}

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_PostRearchitecture_SidePanel_CitationLink_NoExistingTab_ClobberEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {contextual_tasks::kContextualTasksSidePanelRearchitecture,
       contextual_tasks::kContextualTasksClobberActiveTab},
      {});

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(testing::Return(false));

  base::HistogramTester histogram_tester;

  auto panel_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  auto active_tab_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  GURL initial_url("https://start.com/");
  content::WebContentsTester::For(active_tab_contents.get())
      ->SetLastCommittedURL(initial_url);

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetContents)
      .WillByDefault(Return(active_tab_contents.get()));

  NiceMock<MockBrowserWindowInterface> browser;
  NiceMock<MockTabListInterface> mock_tab_list;
  ON_CALL(mock_tab_list, GetTabCount).WillByDefault(Return(1));
  ON_CALL(mock_tab_list, GetTab(0)).WillByDefault(Return(&mock_tab));
  ON_CALL(mock_tab_list, GetActiveTab).WillByDefault(Return(&mock_tab));
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      browser.GetUnownedUserDataHost(), mock_tab_list);

  webui::SetBrowserWindowInterface(panel_contents.get(), &browser);

  service_for_nav_->SetSidePanelWebContentsForTesting(panel_contents.get());

  GURL new_citation_url(
      "https://new-citation.example.com/paper#:~:text=sample+citation");

  EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _)).Times(0);

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(new_citation_url, /*is_renderer_initiated=*/true),
      panel_contents.get(), /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/false,
      /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  // Active tab was clobbered to the new citation URL.
  EXPECT_EQ(new_citation_url, active_tab_contents->GetVisibleURL());
  EXPECT_EQ(
      1, histogram_tester.GetBucketCount(
             "ContextualTasks.AiResponse.UserAction.LinkClicked.Panel", true));
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.AiResponse.UserAction.LinkClicked.Panel.OpenDisposition",
      ContextualTasksLinkOpenDisposition::kCurrentTab, 1);
}

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_PostRearchitecture_SidePanel_CitationLink_NewBackgroundTab_DoesNotClobberActiveTab) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {contextual_tasks::kContextualTasksSidePanelRearchitecture,
       contextual_tasks::kContextualTasksClobberActiveTab},
      {});

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(testing::Return(false));

  base::HistogramTester histogram_tester;

  auto panel_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  auto active_tab_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  GURL initial_url("https://start.com/");
  content::WebContentsTester::For(active_tab_contents.get())
      ->SetLastCommittedURL(initial_url);

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetContents)
      .WillByDefault(Return(active_tab_contents.get()));

  NiceMock<MockBrowserWindowInterface> browser;
  NiceMock<MockTabListInterface> mock_tab_list;
  ON_CALL(mock_tab_list, GetTabCount).WillByDefault(Return(1));
  ON_CALL(mock_tab_list, GetTab(0)).WillByDefault(Return(&mock_tab));
  ON_CALL(mock_tab_list, GetActiveTab).WillByDefault(Return(&mock_tab));
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      browser.GetUnownedUserDataHost(), mock_tab_list);

  webui::SetBrowserWindowInterface(panel_contents.get(), &browser);

  service_for_nav_->SetSidePanelWebContentsForTesting(panel_contents.get());

  GURL citation_url(
      "https://new-citation.example.com/paper#:~:text=sample+citation");

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _))
      .WillOnce([&](const content::OpenURLParams& params,
                    const blink::mojom::WindowFeatures& features,
                    base::WeakPtr<BrowserWindowInterface> target_browser) {
        EXPECT_EQ(citation_url, params.url);
        EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
                  params.disposition);
        run_loop.Quit();
      });

  content::OpenURLParams open_params(
      citation_url, content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui::PageTransition::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/true);
  open_params.user_gesture = true;

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      std::move(open_params), panel_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/false, /*is_mobile_ua=*/false, std::nullopt,
      std::nullopt, blink::mojom::WindowFeatures()));

  run_loop.Run();

  // Active tab was NOT clobbered.
  EXPECT_EQ(initial_url, active_tab_contents->GetLastCommittedURL());
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.AiResponse.UserAction.LinkClicked.Panel", true, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.AiResponse.UserAction.LinkClicked.Panel.OpenDisposition",
      ContextualTasksLinkOpenDisposition::kNewBackgroundTab, 1);
}

TEST_F(ContextualTasksUiServiceTest, ShouldHandleLensNavigation_TargetIsSrp) {
  base::test::ScopedFeatureList scoped_feature_list(
      contextual_tasks::kContextualTasksSidePanelRearchitecture);

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(testing::Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  GURL srp_url("https://www.google.com/search?q=test");
  EXPECT_TRUE(service_for_nav_->ShouldHandleLensNavigation(srp_url,
                                                           web_contents.get()));
}

TEST_F(ContextualTasksUiServiceTest,
       ShouldHandleLensNavigation_SourceIsSrp_TargetIsExternal) {
  base::test::ScopedFeatureList scoped_feature_list(
      contextual_tasks::kContextualTasksSidePanelRearchitecture);

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(testing::Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(GURL("https://www.google.com/search?q=test"));

  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  GURL external_url("https://example.com/page");
  EXPECT_TRUE(service_for_nav_->ShouldHandleLensNavigation(external_url,
                                                           web_contents.get()));
}

TEST_F(ContextualTasksUiServiceTest,
       ShouldHandleLensNavigation_TargetIsAiUrl_ReturnsFalse) {
  base::test::ScopedFeatureList scoped_feature_list(
      contextual_tasks::kContextualTasksSidePanelRearchitecture);

  GURL ai_url("https://www.google.com/search?udm=50&q=test");
  ON_CALL(*aim_eligibility_service_, IsAimUrl(ai_url, _))
      .WillByDefault(testing::Return(true));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  EXPECT_FALSE(
      service_for_nav_->ShouldHandleLensNavigation(ai_url, web_contents.get()));
}

TEST_F(ContextualTasksUiServiceTest,
       ShouldHandleLensNavigation_NotInSidePanel_ReturnsFalse) {
  base::test::ScopedFeatureList scoped_feature_list(
      contextual_tasks::kContextualTasksSidePanelRearchitecture);

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  service_for_nav_->SetIsWebContentsInSidePanelForTesting(false);

  GURL srp_url("https://www.google.com/search?q=test");
  EXPECT_FALSE(service_for_nav_->ShouldHandleLensNavigation(
      srp_url, web_contents.get()));
}

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_PostRearchitecture_Lens_SrpRefinement_CommitsInSidePanel) {
  base::test::ScopedFeatureList scoped_feature_list(
      contextual_tasks::kContextualTasksSidePanelRearchitecture);

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(testing::Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  GURL srp_refinement(
      "https://www.google.com/search?q=refined_query&gsc=2&cs=0&hl=en&gl=us");

  EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _)).Times(0);

  // A valid SRP refinement with required parameters commits inside side panel.
  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(srp_refinement, /*is_renderer_initiated=*/true),
      web_contents.get(), /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true,
      /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
}

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_PostRearchitecture_Lens_CaptchaChallenge_CommitsInSidePanel) {
  base::test::ScopedFeatureList scoped_feature_list(
      contextual_tasks::kContextualTasksSidePanelRearchitecture);

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  GURL captcha_url("https://www.google.com/sorry/index?continue=foo");

  EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _)).Times(0);

  // Google CAPTCHA challenge is allowed to commit inside the side panel.
  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(captcha_url, /*is_renderer_initiated=*/true),
      web_contents.get(), /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true,
      /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
}

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_PostRearchitecture_Lens_ShoppingMode_DispatchedToTabStrip) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {contextual_tasks::kContextualTasksSidePanelRearchitecture},
      {contextual_tasks::kContextualTasksClobberActiveTab});

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(testing::Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  GURL shopping_url("https://www.google.com/search?udm=28&q=shoes");

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _))
      .WillOnce([&](const content::OpenURLParams& params,
                    const blink::mojom::WindowFeatures& features,
                    base::WeakPtr<BrowserWindowInterface> browser) {
        EXPECT_EQ(shopping_url, params.url);
        EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewForegroundTab,
                  params.disposition);
        run_loop.Quit();
      });

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(shopping_url, /*is_renderer_initiated=*/true),
      web_contents.get(), /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true,
      /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  run_loop.Run();
}

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_PostRearchitecture_Lens_OrganicResultClick_DispatchedToTabStrip) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {contextual_tasks::kContextualTasksSidePanelRearchitecture},
      {contextual_tasks::kContextualTasksClobberActiveTab});

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(testing::Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(GURL("https://www.google.com/search?q=test"));

  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  GURL organic_url("https://example.com/organic_result");

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _))
      .WillOnce([&](const content::OpenURLParams& params,
                    const blink::mojom::WindowFeatures& features,
                    base::WeakPtr<BrowserWindowInterface> browser) {
        EXPECT_EQ(organic_url, params.url);
        EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewForegroundTab,
                  params.disposition);
        run_loop.Quit();
      });

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(organic_url, /*is_renderer_initiated=*/true),
      web_contents.get(), /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/false,
      /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  run_loop.Run();
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_PostRearchitecture_AllowsWindowOpenWithUserGesture) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {contextual_tasks::kContextualTasksSidePanelRearchitecture},
      {contextual_tasks::kContextualTasksClobberActiveTab});

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(testing::Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(GURL("https://www.google.com/search?q=shoes"));
  web_contents->UpdateWebContentsVisibility(content::Visibility::VISIBLE);

  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  const GURL target_url("https://www.example.com/");
  EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _)).Times(0);

  content::OpenURLParams params =
      CreateOpenUrlParams(target_url, /*is_renderer_initiated=*/true);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.user_gesture = true;

  // Returning false allows `CanCreateWindow` to return true so `window.open()`
  // returns a non-null `Window` handle and forwards to `AddNewContents`.
  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      std::move(params), web_contents.get(), /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/true, /*is_same_site_or_from_ui=*/false,
      /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
}

TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_PostRearchitecture_KillswitchDisablesWindowOpen) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {contextual_tasks::kContextualTasksSidePanelRearchitecture},
      {contextual_tasks::kContextualTasksClobberActiveTab,
       contextual_tasks::kContextualTasksSidePanelAllowWindowOpen});

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(testing::Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(GURL("https://www.google.com/search?q=shoes"));
  web_contents->UpdateWebContentsVisibility(content::Visibility::VISIBLE);

  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  const GURL target_url("https://www.example.com/");
  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _))
      .WillOnce(testing::InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));

  content::OpenURLParams params =
      CreateOpenUrlParams(target_url, /*is_renderer_initiated=*/true);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.user_gesture = true;

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      std::move(params), web_contents.get(), /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/true, /*is_same_site_or_from_ui=*/false,
      /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
  run_loop.Run();
}

TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_PostRearchitecture_BlocksDisallowedWindowOpen) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {contextual_tasks::kContextualTasksSidePanelRearchitecture},
      {contextual_tasks::kContextualTasksClobberActiveTab});

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  web_contents->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _)).Times(0);

  // Without user gesture.
  {
    content::OpenURLParams params = CreateOpenUrlParams(
        GURL("https://www.example.com/"), /*is_renderer_initiated=*/true);
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    params.user_gesture = false;
    EXPECT_TRUE(service_for_nav_->HandleNavigation(
        std::move(params), web_contents.get(), /*is_from_embedded_page=*/false,
        /*from_can_create_window=*/true, /*is_same_site_or_from_ui=*/false,
        /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
        blink::mojom::WindowFeatures()));
  }

  // Disallowed scheme.
  {
    content::OpenURLParams params = CreateOpenUrlParams(
        GURL("javascript:alert(1)"), /*is_renderer_initiated=*/true);
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    params.user_gesture = true;
    EXPECT_TRUE(service_for_nav_->HandleNavigation(
        std::move(params), web_contents.get(), /*is_from_embedded_page=*/false,
        /*from_can_create_window=*/true, /*is_same_site_or_from_ui=*/false,
        /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
        blink::mojom::WindowFeatures()));
  }

  // Picture-in-Picture disposition.
  {
    content::OpenURLParams params = CreateOpenUrlParams(
        GURL("https://www.example.com/"), /*is_renderer_initiated=*/true);
    params.disposition = ui::mojom::WindowOpenDisposition::kNewPictureInPicture;
    params.user_gesture = true;
    EXPECT_TRUE(service_for_nav_->HandleNavigation(
        std::move(params), web_contents.get(), /*is_from_embedded_page=*/false,
        /*from_can_create_window=*/true, /*is_same_site_or_from_ui=*/false,
        /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
        blink::mojom::WindowFeatures()));
  }

  // Hidden side panel.
  web_contents->UpdateWebContentsVisibility(content::Visibility::HIDDEN);
  {
    content::OpenURLParams params = CreateOpenUrlParams(
        GURL("https://www.example.com/"), /*is_renderer_initiated=*/true);
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    params.user_gesture = true;
    EXPECT_TRUE(service_for_nav_->HandleNavigation(
        std::move(params), web_contents.get(), /*is_from_embedded_page=*/false,
        /*from_can_create_window=*/true, /*is_same_site_or_from_ui=*/false,
        /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
        blink::mojom::WindowFeatures()));
  }
}

TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_PostRearchitecture_BlocksCrossWebContentsOpenerNav) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {contextual_tasks::kContextualTasksSidePanelRearchitecture},
      {contextual_tasks::kContextualTasksClobberActiveTab});

  auto panel_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  auto child_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _)).Times(0);

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(GURL("https://www.google.com/search?q=hijack"),
                          /*is_renderer_initiated=*/true),
      panel_contents.get(), /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/false,
      /*is_mobile_ua=*/false, std::nullopt,
      child_contents->GetPrimaryMainFrame()->GetGlobalFrameToken(),
      blink::mojom::WindowFeatures()));
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_PostRearchitecture_Lens_OrganicResultClick_ClobberEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {contextual_tasks::kContextualTasksSidePanelRearchitecture,
       contextual_tasks::kContextualTasksClobberActiveTab},
      {});

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(testing::Return(false));

  auto panel_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(panel_contents.get())
      ->SetLastCommittedURL(GURL("https://www.google.com/search?q=test"));

  auto active_tab_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  GURL initial_url("https://initial.com/");
  content::WebContentsTester::For(active_tab_contents.get())
      ->SetLastCommittedURL(initial_url);

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetContents)
      .WillByDefault(Return(active_tab_contents.get()));

  NiceMock<MockBrowserWindowInterface> browser;
  NiceMock<MockTabListInterface> mock_tab_list;
  ON_CALL(mock_tab_list, GetTabCount).WillByDefault(Return(1));
  ON_CALL(mock_tab_list, GetTab(0)).WillByDefault(Return(&mock_tab));
  ON_CALL(mock_tab_list, GetActiveTab).WillByDefault(Return(&mock_tab));
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      browser.GetUnownedUserDataHost(), mock_tab_list);

  webui::SetBrowserWindowInterface(panel_contents.get(), &browser);

  service_for_nav_->SetSidePanelWebContentsForTesting(panel_contents.get());

  GURL organic_url("https://example.com/organic_result");

  EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _)).Times(0);

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(organic_url, /*is_renderer_initiated=*/true),
      panel_contents.get(), /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/false,
      /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  // Active tab was clobbered to the organic result URL.
  EXPECT_EQ(organic_url, active_tab_contents->GetVisibleURL());
}

TEST_F(ContextualTasksUiServiceTest, HandleNavigation_DisplayUrlRewritten) {
  GURL display_url("chrome://google.com/search?udm=50&q=test+query");
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  // Expect that the navigation to the virtual URL is intercepted.
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .WillOnce([&](const GURL& url, base::WeakPtr<tabs::TabInterface> tab,
                    bool is_to_new_tab, ui::PageTransition) {
        // Check that the base URL has been rewritten to the standard AIM Google
        // URL.
        EXPECT_EQ(url.scheme(), "https");
        EXPECT_EQ(url.host(), "www.google.com");
        EXPECT_EQ(url.path(), "/search");

        // Verify that the entire query string is copied verbatim.
        EXPECT_EQ(url.query(), display_url.query());
      });

  // Simulate navigation to the virtual URL.
  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(display_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

// Enter cobrowse if it's forward navigation and is originally from link
// click.
TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_ForwardButtonEnterCobrowseOnLink) {
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  service_for_nav_->SetSidePanelWebContentsForTesting(web_contents.get());
  content::WebContentsTester::For(web_contents.get())
      ->NavigateAndCommit(GURL("chrome://contextual-tasks"));
  content::WebContentsTester::For(web_contents.get())
      ->NavigateAndCommit(GURL("https://example.com"));
  web_contents->GetController().GoBack();
  content::WebContentsTester::For(web_contents.get())
      ->CommitPendingNavigation();
  web_contents->GetController().GoForward();

  base::RunLoop run_loop;
  GURL navigated_url("https://example.com");
  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(navigated_url, _, _, _, _))
      .WillOnce(testing::InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(
          navigated_url, false,
          ui::PageTransitionFromInt(
              ui::PageTransition::PAGE_TRANSITION_LINK |
              ui::PageTransition::PAGE_TRANSITION_FORWARD_BACK)),
      web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  run_loop.Run();
}

// Do not enter cobrowse if it's forward navigation and is originally from
// typed.
TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_ForwardButtonNotEnterCobrowseOnType) {
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  service_for_nav_->SetSidePanelWebContentsForTesting(web_contents.get());
  content::WebContentsTester::For(web_contents.get())
      ->NavigateAndCommit(GURL("chrome://contextual-tasks"));
  content::WebContentsTester::For(web_contents.get())
      ->NavigateAndCommit(GURL("https://example.com"));
  web_contents->GetController().GoBack();
  content::WebContentsTester::For(web_contents.get())
      ->CommitPendingNavigation();
  web_contents->GetController().GoForward();

  GURL navigated_url("https://example.com");
  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(
          navigated_url, false,
          ui::PageTransitionFromInt(
              ui::PageTransition::PAGE_TRANSITION_TYPED |
              ui::PageTransition::PAGE_TRANSITION_FORWARD_BACK)),
      web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
}

// Do not enter cobrowse if it's back navigation, even if originally from link
// click.
TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_BackButtonNotEnterCobrowseOnLink) {
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  service_for_nav_->SetSidePanelWebContentsForTesting(web_contents.get());
  content::WebContentsTester::For(web_contents.get())
      ->NavigateAndCommit(GURL("https://example.com"));
  content::WebContentsTester::For(web_contents.get())
      ->NavigateAndCommit(GURL("chrome://contextual-tasks"));
  web_contents->GetController().GoBack();

  GURL navigated_url("https://example.com");
  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(
          navigated_url, false,
          ui::PageTransitionFromInt(
              ui::PageTransition::PAGE_TRANSITION_LINK |
              ui::PageTransition::PAGE_TRANSITION_FORWARD_BACK)),
      web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
}

#if !BUILDFLAG(IS_ANDROID)
// Intercept navigation to contextual tasks URL on back/forward navigation
// if kContextualTasksBackButtonExpandsSidePanel is enabled.
TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_BackButtonExpandsSidePanel) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {contextual_tasks::kContextualTasks,
       kContextualTasksBackButtonExpandsSidePanel},
      {});

  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  tabs::TabModel::PreventFeatureInitializationForTesting prevent_feature_init;

  NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(Return(profile_.get()));
  ON_CALL(testing::Const(mock_browser_window), GetProfile())
      .WillByDefault(Return(profile_.get()));
  ui::UnownedUserDataHost unowned_user_data_host;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(ReturnRef(unowned_user_data_host));

  NiceMock<MockTabListInterface> mock_tab_list;
  auto tab_list_registration =
      std::make_unique<ui::ScopedUnownedUserData<TabListInterface>>(
          unowned_user_data_host, mock_tab_list);

  TestTabStripModelDelegate delegate;
  delegate.SetBrowserWindowInterface(&mock_browser_window);
  TabStripModel tab_strip_model(&delegate, profile_.get());
  ON_CALL(mock_browser_window, GetTabStripModel())
      .WillByDefault(Return(&tab_strip_model));

  NiceMock<MockActiveTaskContextProvider> mock_active_task_context_provider;
  auto mock_panel_host =
      std::make_unique<NiceMock<MockContextualTasksPanelHost>>();
  ON_CALL(*mock_panel_host, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));
  ON_CALL(*mock_panel_host, IsPanelInitialized()).WillByDefault(Return(true));

  // Create side panel web contents and set it on the mock panel host.
  auto side_panel_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(side_panel_contents.get())
      ->NavigateAndCommit(GURL("chrome://contextual-tasks"));
  mock_panel_host->SetWebContents(side_panel_contents.get());

  auto coordinator = std::make_unique<ContextualTasksSidePanelCoordinator>(
      &mock_browser_window, std::move(mock_panel_host),
      &mock_active_task_context_provider, nullptr);

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  GURL original_tab_url("https://example.com");
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(original_tab_url);

  // The WebContents must be added to the tab strip model to get a valid index.
  tab_strip_model.AppendWebContents(std::move(web_contents), true);
  EXPECT_EQ(tab_strip_model.count(), 1);
  tabs::TabInterface* tab = tab_strip_model.GetTabAtIndex(0);

  GURL navigated_url("chrome://contextual-tasks");

  EXPECT_TRUE(service_for_nav_->HandleNavigationImpl(
      CreateOpenUrlParams(
          navigated_url, false,
          ui::PageTransitionFromInt(
              ui::PageTransition::PAGE_TRANSITION_LINK |
              ui::PageTransition::PAGE_TRANSITION_FORWARD_BACK)),
      tab->GetContents(), tab,
      /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  // Verify that the tab was closed as part of expanding the side panel.
  EXPECT_EQ(tab_strip_model.count(), 0);

  // Verify that the side panel's web contents navigation controller
  // has the restored URL in the forward history.
  content::NavigationController& controller =
      side_panel_contents->GetController();
  EXPECT_EQ(controller.GetEntryCount(), 2);
  EXPECT_EQ(controller.GetEntryAtIndex(0)->GetURL(),
            GURL("chrome://contextual-tasks/"));
  EXPECT_FALSE(controller.NeedsReload());
  EXPECT_FALSE(side_panel_contents->IsLoading());

  // Verify that the back-button navigation metric was recorded.
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "ContextualTasks.BackButton.UserAction."
                   "NavigatedFromSidePanelToFullTab"));
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.BackButton.UserAction.NavigatedFromSidePanelToFullTab",
      true, 1);
}

// Regression test for crbug.com/576958456: `MoveTaskUiToNewTab()` may destroy
// the side panel `WebContents` synchronously (e.g. when the panel is showing a
// non-AI page). The back button handler must not use it afterwards.
TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_BackButtonExpandsSidePanel_SidePanelContentsDestroyed) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {contextual_tasks::kContextualTasks,
       kContextualTasksBackButtonExpandsSidePanel},
      {});

  tabs::TabModel::PreventFeatureInitializationForTesting prevent_feature_init;

  NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(Return(profile_.get()));
  ON_CALL(testing::Const(mock_browser_window), GetProfile())
      .WillByDefault(Return(profile_.get()));
  ui::UnownedUserDataHost unowned_user_data_host;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(ReturnRef(unowned_user_data_host));

  NiceMock<MockTabListInterface> mock_tab_list;
  auto tab_list_registration =
      std::make_unique<ui::ScopedUnownedUserData<TabListInterface>>(
          unowned_user_data_host, mock_tab_list);

  TestTabStripModelDelegate delegate;
  delegate.SetBrowserWindowInterface(&mock_browser_window);
  TabStripModel tab_strip_model(&delegate, profile_.get());
  ON_CALL(mock_browser_window, GetTabStripModel())
      .WillByDefault(Return(&tab_strip_model));

  std::unique_ptr<content::WebContents> side_panel_contents =
      content::WebContentsTester::CreateTestWebContents(
          profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(side_panel_contents.get())
      ->NavigateAndCommit(GURL("chrome://contextual-tasks"));

  NiceMock<MockContextualTasksPanelController> mock_controller(
      &mock_browser_window);
  ON_CALL(mock_controller, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));
  ON_CALL(mock_controller, GetActiveWebContents())
      .WillByDefault(
          [&side_panel_contents]() { return side_panel_contents.get(); });
  // Simulate the non-AI branch of `MoveTaskUiToNewTab()`, which closes the
  // panel and frees the cached side panel `WebContents`.
  EXPECT_CALL(mock_controller, MoveTaskUiToNewTab())
      .WillOnce([&side_panel_contents]() { side_panel_contents.reset(); });

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(
          profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(GURL("https://example.com"));
  tab_strip_model.AppendWebContents(std::move(web_contents), true);
  ASSERT_EQ(tab_strip_model.count(), 1);
  tabs::TabInterface* tab = tab_strip_model.GetTabAtIndex(0);

  EXPECT_TRUE(service_for_nav_->HandleNavigationImpl(
      CreateOpenUrlParams(
          GURL("chrome://contextual-tasks"), false,
          ui::PageTransitionFromInt(
              ui::PageTransition::PAGE_TRANSITION_LINK |
              ui::PageTransition::PAGE_TRANSITION_FORWARD_BACK)),
      tab->GetContents(), tab,
      /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  // The side panel `WebContents` was destroyed, and the original tab is still
  // closed as part of expanding the side panel.
  EXPECT_FALSE(side_panel_contents);
  EXPECT_EQ(tab_strip_model.count(), 0);
}
#endif

class MockCookieSynchronizer : public ContextualTasksCookieSynchronizer {
 public:
  MockCookieSynchronizer(content::BrowserContext* context,
                         signin::IdentityManager* identity_manager)
      : ContextualTasksCookieSynchronizer(context, identity_manager) {}
  MOCK_METHOD(void,
              CopyCookiesToWebviewStoragePartition,
              (base::OnceClosure callback),
              (override));
};

TEST_F(ContextualTasksUiServiceTest, EnsureCookiesSynced) {
  auto mock_synchronizer =
      std::make_unique<MockCookieSynchronizer>(profile_.get(), nullptr);
  MockCookieSynchronizer* mock_ptr = mock_synchronizer.get();

  ContextualTasksUiService service(
      profile_.get(),
      std::make_unique<NiceMock<MockContextualTasksUiServiceDelegate>>(),
      contextual_tasks_service_.get(),
      /*identity_manager=*/nullptr, aim_eligibility_service_.get(),
      std::make_unique<ContextualTasksEligibilityManager>(
          profile_->GetPrefs(), /*identity_manager=*/nullptr,
          aim_eligibility_service_.get()),
      std::move(mock_synchronizer));

  EXPECT_CALL(*mock_ptr, CopyCookiesToWebviewStoragePartition(testing::_))
      .Times(1);

  service.EnsureCookiesSynced();
}

TEST_F(ContextualTasksUiServiceTest, PrefetchOnEligibilityChange) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {contextual_tasks::kContextualTasks,
       contextual_tasks::kContextualTasksCookiePrefetch},
      {});

  auto account_info = identity_test_env_->MakePrimaryAccountAvailable(
      "test@example.com", signin::ConsentLevel::kSignin);
  identity_test_env_->SetCookieAccounts(
      {{.email = std::string(account_info.GetEmail()),
        .gaia_id = account_info.GetGaiaId()}});

  base::RepeatingClosure captured_callback;

  EXPECT_CALL(*aim_eligibility_service_, RegisterEligibilityChangedCallback(_))
      .WillOnce([&](base::RepeatingClosure callback) {
        captured_callback = callback;
        return base::CallbackListSubscription();
      });
  EXPECT_CALL(*aim_eligibility_service_, IsAimEligible())
      .WillOnce(Return(false));

  auto mock_synchronizer =
      std::make_unique<MockCookieSynchronizer>(profile_.get(), nullptr);
  MockCookieSynchronizer* mock_ptr = mock_synchronizer.get();

  ContextualTasksUiService service(
      profile_.get(),
      std::make_unique<NiceMock<MockContextualTasksUiServiceDelegate>>(),
      contextual_tasks_service_.get(), identity_test_env_->identity_manager(),
      aim_eligibility_service_.get(),
      std::make_unique<ContextualTasksEligibilityManager>(
          profile_->GetPrefs(), identity_test_env_->identity_manager(),
          aim_eligibility_service_.get()),
      std::move(mock_synchronizer));

  EXPECT_CALL(*aim_eligibility_service_, IsAimEligible())
      .WillOnce(Return(true));
  EXPECT_CALL(*mock_ptr, CopyCookiesToWebviewStoragePartition(testing::_))
      .Times(1);

  captured_callback.Run();
}

TEST_F(ContextualTasksUiServiceTest, PrefetchOnStartupIfAlreadyEligible) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {contextual_tasks::kContextualTasks,
       contextual_tasks::kContextualTasksCookiePrefetch},
      {});

  auto account_info = identity_test_env_->MakePrimaryAccountAvailable(
      "test@example.com", signin::ConsentLevel::kSignin);
  identity_test_env_->SetCookieAccounts(
      {{.email = std::string(account_info.GetEmail()),
        .gaia_id = account_info.GetGaiaId()}});

  EXPECT_CALL(*aim_eligibility_service_, RegisterEligibilityChangedCallback(_))
      .WillOnce(Return(base::CallbackListSubscription()));
  EXPECT_CALL(*aim_eligibility_service_, IsAimEligible())
      .WillOnce(Return(true));

  auto mock_synchronizer =
      std::make_unique<MockCookieSynchronizer>(profile_.get(), nullptr);
  MockCookieSynchronizer* mock_ptr = mock_synchronizer.get();

  EXPECT_CALL(*mock_ptr, CopyCookiesToWebviewStoragePartition(testing::_))
      .Times(1);

  ContextualTasksUiService service(
      profile_.get(),
      std::make_unique<NiceMock<MockContextualTasksUiServiceDelegate>>(),
      contextual_tasks_service_.get(), identity_test_env_->identity_manager(),
      aim_eligibility_service_.get(),
      std::make_unique<ContextualTasksEligibilityManager>(
          profile_->GetPrefs(), identity_test_env_->identity_manager(),
          aim_eligibility_service_.get()),
      std::move(mock_synchronizer));
}

TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_AiPage_CobrowseNotEligible_NotIntercepted) {
  GURL ai_url(kAiPageUrl);
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  EXPECT_CALL(*aim_eligibility_service_, IsCobrowseEligible())
      .WillRepeatedly(Return(false));

  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  EXPECT_CALL(*service_for_nav_, LoadUrlInWebContents(_, _)).Times(0);

  // Should return false to allow normal navigation to the AI page.
  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(ai_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, /*is_mobile_ua=*/false, std::nullopt,
      std::nullopt, blink::mojom::WindowFeatures()));

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_WebUI_NotEligible_Redirects) {
  GURL webui_url(chrome::kChromeUIContextualTasksURL);
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  service_for_nav_->GetFakeEligibilityManager()->SetIsEligible(false);

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(webui_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, /*is_mobile_ua=*/false, std::nullopt,
      std::nullopt, blink::mojom::WindowFeatures()));

  // Run the message loop to allow the navigation to complete.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    content::NavigationEntry* entry =
        web_contents->GetController().GetPendingEntry();
    return entry && entry->GetURL().host() == "www.google.com";
  }));
}

TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_WebUI_AimNotEligible_Redirects) {
  base::test::ScopedFeatureList scoped_feature_list(
      contextual_tasks::kContextualTasks);
  GURL webui_url(chrome::kChromeUIContextualTasksURL);
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  identity_test_env_->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);

  EXPECT_CALL(*aim_eligibility_service_, IsAimEligible())
      .WillRepeatedly(Return(false));

  EXPECT_TRUE(real_service_->HandleNavigation(
      CreateOpenUrlParams(webui_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, /*is_mobile_ua=*/false, std::nullopt,
      std::nullopt, blink::mojom::WindowFeatures()));

  // Run the message loop to allow the navigation to complete.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    content::NavigationEntry* entry =
        web_contents->GetController().GetPendingEntry();
    return entry && entry->GetURL().host() == "www.google.com";
  }));
}

TEST_F(ContextualTasksUiServiceTest, HandleNavigation_WebUI_TokensNotLoaded) {
  base::test::ScopedFeatureList scoped_feature_list(
      contextual_tasks::kContextualTasks);
  GURL webui_url(chrome::kChromeUIContextualTasksURL);
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  EXPECT_CALL(*aim_eligibility_service_, IsAimEligible())
      .WillRepeatedly(Return(true));

  identity_test_env_->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  identity_test_env_->ResetToAccountsNotYetLoadedFromDiskState();
  EXPECT_FALSE(real_service_->HandleNavigation(
      CreateOpenUrlParams(webui_url, false), web_contents.get(), false, false,
      true, false, std::nullopt, std::nullopt, blink::mojom::WindowFeatures()));
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_WebUI_SignedOut_NoRedirect_WhenInSidePanelUnderUnification) {
  base::test::ScopedFeatureList scoped_feature_list(kContextualTasksSidePanel);
  GURL webui_url(chrome::kChromeUIContextualTasksURL);
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  service_for_nav_->GetFakeEligibilityManager()->SetIsEligible(false);
  service_for_nav_->GetFakeEligibilityManager()->SetIsEligibleWithoutIdentity(
      true);
  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  // The navigation should not be redirected when the WebContents is in the side
  // panel and the side panel is available.
  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(webui_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, /*is_mobile_ua=*/false, std::nullopt,
      std::nullopt, blink::mojom::WindowFeatures()));
}

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_WebUI_SignedOut_NoRedirect_WhenPendingLensSessionUnderUnification) {
  base::test::ScopedFeatureList scoped_feature_list(kContextualTasksSidePanel);
  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  GURL webui_url =
      net::AppendQueryParameter(GURL(chrome::kChromeUIContextualTasksURL),
                                kTaskQueryParam, task_id.AsLowercaseString());
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  EXPECT_CALL(*aim_eligibility_service_, IsAimEligible())
      .WillRepeatedly(Return(true));

  // Create a Lens-initiated contextual search session.
  auto* contextual_search_service =
      ContextualSearchServiceFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(contextual_search_service);
  auto session_handle = contextual_search_service->CreateSession(
      contextual_tasks::CreateQueryControllerConfigParams(),
      contextual_search::ContextualSearchSource::kLens,
      /*invocation_source=*/std::nullopt);
  ASSERT_TRUE(session_handle);

  // Store in pending_session_handles_ instead of helper.
  real_service_->AddPendingSessionHandleForTesting(task_id,
                                                   std::move(session_handle));

  // The navigation should not be redirected, so HandleNavigation should return
  // false.
  EXPECT_FALSE(real_service_->HandleNavigation(
      CreateOpenUrlParams(webui_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, /*is_mobile_ua=*/false, std::nullopt,
      std::nullopt, blink::mojom::WindowFeatures()));
}

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_WebUI_AimNotEligible_NoRedirect_WhenLensSessionUnderUnification) {
  base::test::ScopedFeatureList scoped_feature_list(kContextualTasksSidePanel);
  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  GURL webui_url =
      net::AppendQueryParameter(GURL(chrome::kChromeUIContextualTasksURL),
                                kTaskQueryParam, task_id.AsLowercaseString());
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  identity_test_env_->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);

  EXPECT_CALL(*aim_eligibility_service_, IsAimEligible())
      .WillRepeatedly(Return(false));

  auto* contextual_search_service =
      ContextualSearchServiceFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(contextual_search_service);
  auto session_handle = contextual_search_service->CreateSession(
      contextual_tasks::CreateQueryControllerConfigParams(),
      contextual_search::ContextualSearchSource::kLens,
      /*invocation_source=*/std::nullopt);
  ASSERT_TRUE(session_handle);

  real_service_->AddPendingSessionHandleForTesting(task_id,
                                                   std::move(session_handle));

  // When AIM is not eligible, IsSidePanelAvailable() is true, so the
  // navigation should not be redirected.
  EXPECT_FALSE(real_service_->HandleNavigation(
      CreateOpenUrlParams(webui_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, /*is_mobile_ua=*/false, std::nullopt,
      std::nullopt, blink::mojom::WindowFeatures()));
}

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_WebUI_SignedOut_NoRedirect_WhenOmniboxSessionUnderUnification) {
  base::test::ScopedFeatureList scoped_feature_list(kContextualTasksSidePanel);
  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  GURL webui_url =
      net::AppendQueryParameter(GURL(chrome::kChromeUIContextualTasksURL),
                                kTaskQueryParam, task_id.AsLowercaseString());
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  EXPECT_CALL(*aim_eligibility_service_, IsAimEligible())
      .WillRepeatedly(Return(true));

  auto* contextual_search_service =
      ContextualSearchServiceFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(contextual_search_service);
  auto session_handle = contextual_search_service->CreateSession(
      contextual_tasks::CreateQueryControllerConfigParams(),
      contextual_search::ContextualSearchSource::kOmnibox,
      /*invocation_source=*/std::nullopt);
  ASSERT_TRUE(session_handle);

  real_service_->AddPendingSessionHandleForTesting(task_id,
                                                   std::move(session_handle));

  EXPECT_FALSE(real_service_->HandleNavigation(
      CreateOpenUrlParams(webui_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, /*is_mobile_ua=*/false, std::nullopt,
      std::nullopt, blink::mojom::WindowFeatures()));
}
#else
TEST_F(
    ContextualTasksUiServiceTest,
    ShouldRedirectIneligibleRequest_AimIneligible_InSidePanel_DesktopAndroid_Redirects) {
  ScopedDesktopAndroidForTesting desktop_android(true);
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasksSidePanel, kAllowSignedOutUserInDesktopAndroid}, {});
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  auto* eligibility_manager = service_for_nav_->GetFakeEligibilityManager();
  eligibility_manager->SetIsEligible(false);
  eligibility_manager->SetIsEligibleWithoutIdentity(false);
  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  EXPECT_TRUE(service_for_nav_->ShouldRedirectIneligibleRequest(
      GURL(chrome::kChromeUIContextualTasksURL), web_contents.get()));
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_WebUI_SignedOut_Redirects_WhenOmniboxSessionWithoutSidePanel) {
  base::test::ScopedFeatureList scoped_feature_list(kContextualTasksSidePanel);
  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  GURL webui_url =
      net::AppendQueryParameter(GURL(chrome::kChromeUIContextualTasksURL),
                                kTaskQueryParam, task_id.AsLowercaseString());
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  EXPECT_CALL(*aim_eligibility_service_, IsAimEligible())
      .WillRepeatedly(Return(true));

  // The request is not marked as side panel (is_side_panel_task is false and
  // web_contents is a tab, not in the side panel). Even with an Omnibox session
  // under unification, it should be redirected.
  EXPECT_TRUE(real_service_->HandleNavigation(
      CreateOpenUrlParams(webui_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, /*is_mobile_ua=*/false, std::nullopt,
      std::nullopt, blink::mojom::WindowFeatures()));
}

TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_WebUI_NotSignedIn_Redirects) {
  base::test::ScopedFeatureList scoped_feature_list(
      contextual_tasks::kContextualTasks);
  GURL webui_url(chrome::kChromeUIContextualTasksURL);
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  EXPECT_CALL(*aim_eligibility_service_, IsAimEligible())
      .WillRepeatedly(Return(true));

  EXPECT_TRUE(real_service_->HandleNavigation(
      CreateOpenUrlParams(webui_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, /*is_mobile_ua=*/false, std::nullopt,
      std::nullopt, blink::mojom::WindowFeatures()));

  // Run the message loop to allow the navigation to complete.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    content::NavigationEntry* entry =
        web_contents->GetController().GetPendingEntry();
    return entry && entry->GetURL().host() == "www.google.com";
  }));
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_WebUI_NotSignedIn_NoRedirect_WhenPinnedToolbarButton) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasksSidePanel, kEnableContextualTasksPinButtonInToolbar},
      {});
  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  GURL webui_url = net::AppendOrReplaceQueryParameter(
      GURL(chrome::kChromeUIContextualTasksURL), kTaskQueryParam,
      task_id.AsLowercaseString());
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  auto* eligibility_manager = service_for_nav_->GetFakeEligibilityManager();
  eligibility_manager->SetIsEligible(false);
  eligibility_manager->SetIsEligibleWithoutIdentity(true);
  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(webui_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, /*is_mobile_ua=*/false, std::nullopt,
      std::nullopt, blink::mojom::WindowFeatures()));
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_WebUI_DefaultSearchNotGoogle_Redirects) {
  base::test::ScopedFeatureList scoped_feature_list(
      contextual_tasks::kContextualTasks);
  GURL webui_url(chrome::kChromeUIContextualTasksURL);
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  identity_test_env_->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);

  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(profile_.get());
  TemplateURLData data;
  data.SetShortName(u"NonGoogle");
  data.SetKeyword(u"NonGoogle");
  data.SetURL("https://www.nongoogle.com/search?q={searchTerms}");
  TemplateURL* template_url =
      template_url_service->Add(std::make_unique<TemplateURL>(data));
  template_url_service->SetUserSelectedDefaultSearchProvider(template_url);

  EXPECT_CALL(*aim_eligibility_service_, IsAimEligible())
      .WillRepeatedly(Return(false));

  EXPECT_TRUE(real_service_->HandleNavigation(
      CreateOpenUrlParams(webui_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, /*is_mobile_ua=*/false, std::nullopt,
      std::nullopt, blink::mojom::WindowFeatures()));

  // Run the message loop to allow the navigation to complete.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    content::NavigationEntry* entry =
        web_contents->GetController().GetPendingEntry();
    return entry && entry->GetURL().host() == "www.google.com";
  }));
}

TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_WebUI_Internals_NotRedirected) {
  GURL webui_url(std::string(chrome::kChromeUIContextualTasksURL) +
                 "internals");
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  service_for_nav_->GetFakeEligibilityManager()->SetIsEligible(false);

  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(webui_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, /*is_mobile_ua=*/false, std::nullopt,
      std::nullopt, blink::mojom::WindowFeatures()));

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_EQ(web_contents->GetController().GetPendingEntry(), nullptr);
}

TEST_F(ContextualTasksUiServiceTest,
       HandleNavigation_WebUI_TestLoader_NotRedirected) {
  GURL webui_url(std::string(chrome::kChromeUIContextualTasksURL) +
                 "test_loader.html");
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  service_for_nav_->GetFakeEligibilityManager()->SetIsEligible(false);

  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(webui_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, /*is_mobile_ua=*/false, std::nullopt,
      std::nullopt, blink::mojom::WindowFeatures()));

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_EQ(web_contents->GetController().GetPendingEntry(), nullptr);
}

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_WebUI_DisabledContextualTasks_SidePanelEnabled_Redirects_WhenNotInSidePanel) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {contextual_tasks::kContextualTasksSidePanel},
      {contextual_tasks::kContextualTasks});
  GURL webui_url(chrome::kChromeUIContextualTasksURL);
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(
          profile_.get(), content::SiteInstance::Create(profile_.get()));

  EXPECT_CALL(*aim_eligibility_service_, IsAimEligible())
      .WillRepeatedly(Return(true));
  service_for_nav_->GetFakeEligibilityManager()->SetIsEligible(true);
  service_for_nav_->SetIsWebContentsInSidePanelForTesting(false);

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(webui_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, /*is_mobile_ua=*/false, std::nullopt,
      std::nullopt, blink::mojom::WindowFeatures()));

  EXPECT_TRUE(base::test::RunUntil([&]() {
    content::NavigationEntry* entry =
        web_contents->GetController().GetPendingEntry();
    return entry && entry->GetURL().host() == "www.google.com";
  }));
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_WebUI_DisabledContextualTasks_SidePanelDisabled_Redirects_WhenNotInSidePanel) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {}, {contextual_tasks::kContextualTasks,
           contextual_tasks::kContextualTasksSidePanel,
           contextual_tasks::kContextualTasksRearchitecture,
           contextual_tasks::kContextualTasksSidePanelRearchitecture});
  GURL webui_url(chrome::kChromeUIContextualTasksURL);
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(
          profile_.get(), content::SiteInstance::Create(profile_.get()));

  EXPECT_CALL(*aim_eligibility_service_, IsAimEligible())
      .WillRepeatedly(Return(true));
  service_for_nav_->GetFakeEligibilityManager()->SetIsEligible(true);
  service_for_nav_->SetIsWebContentsInSidePanelForTesting(false);

  EXPECT_TRUE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(webui_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, /*is_mobile_ua=*/false, std::nullopt,
      std::nullopt, blink::mojom::WindowFeatures()));

  EXPECT_TRUE(base::test::RunUntil([&]() {
    content::NavigationEntry* entry =
        web_contents->GetController().GetPendingEntry();
    return entry && entry->GetURL().host() == "www.google.com";
  }));
}
#endif

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_WebUI_DisabledContextualTasks_SidePanelEnabled_NoRedirect_WhenInSidePanel) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {contextual_tasks::kContextualTasksSidePanel},
      {contextual_tasks::kContextualTasks});
  GURL webui_url(chrome::kChromeUIContextualTasksURL);
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(
          profile_.get(), content::SiteInstance::Create(profile_.get()));

  EXPECT_CALL(*aim_eligibility_service_, IsAimEligible())
      .WillRepeatedly(Return(true));
  service_for_nav_->GetFakeEligibilityManager()->SetIsEligible(true);
  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(webui_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, /*is_mobile_ua=*/false, std::nullopt,
      std::nullopt, blink::mojom::WindowFeatures()));
}

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_WebUI_ContextualTasksEnabled_NoRedirect_WhenNotInSidePanel) {
  base::test::ScopedFeatureList scoped_feature_list(
      contextual_tasks::kContextualTasks);
  GURL webui_url(chrome::kChromeUIContextualTasksURL);
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(
          profile_.get(), content::SiteInstance::Create(profile_.get()));

  EXPECT_CALL(*aim_eligibility_service_, IsAimEligible())
      .WillRepeatedly(Return(true));
  service_for_nav_->GetFakeEligibilityManager()->SetIsEligible(true);
  service_for_nav_->SetIsWebContentsInSidePanelForTesting(false);

  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(webui_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, /*is_mobile_ua=*/false, std::nullopt,
      std::nullopt, blink::mojom::WindowFeatures()));
}

TEST_F(
    ContextualTasksUiServiceTest,
    HandleNavigation_WebUI_RearchitectureEnabled_NoRedirect_WhenNotInSidePanel) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {contextual_tasks::kContextualTasksRearchitecture,
       contextual_tasks::kContextualTasksSidePanel},
      {contextual_tasks::kContextualTasks});
  GURL webui_url(chrome::kChromeUIContextualTasksURL);
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(
          profile_.get(), content::SiteInstance::Create(profile_.get()));

  service_for_nav_->SetIsWebContentsInSidePanelForTesting(false);

  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(webui_url, false), web_contents.get(),
      /*is_from_embedded_page=*/false, /*from_can_create_window=*/false,
      /*is_same_site_or_from_ui=*/true, /*is_mobile_ua=*/false, std::nullopt,
      std::nullopt, blink::mojom::WindowFeatures()));

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_EQ(web_contents->GetController().GetPendingEntry(), nullptr);
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextualTasksUiServiceTest, RegisterWindow_UpdatesTracker) {
  GURL navigated_url(kTestUrl);
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_web_content_url);

  ContextualTaskId task_id(base::Uuid::GenerateRandomV4());
  GURL source_url =
      net::AppendQueryParameter(host_web_content_url, kTaskQueryParam,
                                task_id.value().AsLowercaseString());
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(source_url);

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));

  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(navigated_url, true), web_contents.get(),
      /*is_from_embedded_page=*/true, /*from_can_create_window=*/true,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
  if (!base::FeatureList::IsEnabled(
          contextual_tasks::kContextualTasksWindowTracking)) {
    EXPECT_TRUE(service_for_nav_->window_trackers_for_testing().empty());
    return;
  }

  const auto& trackers = service_for_nav_->window_trackers_for_testing();
  ASSERT_EQ(1U, trackers.size());
  EXPECT_FALSE(trackers[0]->window_id().has_value());

  ContextualWindowId window_id =
      ContextualWindowId(base::UnguessableToken::Create());
  service_for_nav_->RegisterWindow(task_id, navigated_url, window_id);

  EXPECT_TRUE(trackers[0]->window_id().has_value());
  EXPECT_EQ(window_id, trackers[0]->window_id().value());
}

TEST_F(ContextualTasksUiServiceTest, CloseTrackedWindow_ClosesTab) {
  GURL navigated_url(kTestUrl);
  GURL host_web_content_url(chrome::kChromeUIContextualTasksURL);

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(host_web_content_url);

  ContextualTaskId task_id(base::Uuid::GenerateRandomV4());
  GURL source_url =
      net::AppendQueryParameter(host_web_content_url, kTaskQueryParam,
                                task_id.value().AsLowercaseString());
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(source_url);

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));

  EXPECT_FALSE(service_for_nav_->HandleNavigation(
      CreateOpenUrlParams(navigated_url, true), web_contents.get(),
      /*is_from_embedded_page=*/true, /*from_can_create_window=*/true,
      /*is_same_site_or_from_ui=*/true, false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
  if (!base::FeatureList::IsEnabled(
          contextual_tasks::kContextualTasksWindowTracking)) {
    EXPECT_TRUE(service_for_nav_->window_trackers_for_testing().empty());
    return;
  }

  const auto& trackers = service_for_nav_->window_trackers_for_testing();
  ASSERT_EQ(1U, trackers.size());

  ContextualWindowId window_id =
      ContextualWindowId(base::UnguessableToken::Create());
  service_for_nav_->RegisterWindow(task_id, navigated_url, window_id);

  auto* tracker = trackers[0].get();
  auto new_web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(new_web_contents.get())
      ->NavigateAndCommit(navigated_url);

  tabs::MockTabInterface mock_tab;
  tabs::TabLookupFromWebContents::CreateForWebContents(new_web_contents.get(),
                                                       &mock_tab);
  tabs::TabInterface::WillDetach detach_callback;
  EXPECT_CALL(mock_tab, RegisterWillDetach(_))
      .WillOnce([&](tabs::TabInterface::WillDetach callback) {
        detach_callback = std::move(callback);
        return base::CallbackListSubscription();
      });
  ON_CALL(mock_tab, GetContents).WillByDefault(Return(new_web_contents.get()));

  tracker->SetTabWebContents(new_web_contents.get());

  service_for_nav_->CloseTrackedWindow(window_id);

  // Simulate the guest window being destroyed.
  ASSERT_FALSE(detach_callback.is_null());
  detach_callback.Run(&mock_tab, tabs::TabInterface::DetachReason::kDelete);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return service_for_nav_->window_trackers_for_testing().empty();
  }));

  EXPECT_EQ(0U, service_for_nav_->window_trackers_for_testing().size());
}
#endif

TEST_F(ContextualTasksUiServiceTest, IsValidUrlForSuggestedTab) {
  // The mock treats every URL as an AI Mode URL by default, so limit it to
  // g.ai, which only `ContextualTasksUiService::IsAiUrl()` knows about.
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(testing::WithArg<0>(
          [](const GURL& url) { return url.host() == "g.ai"; }));

  SiteExclusionDetail site_exclusion_detail;

  // HTTP / HTTPS urls are valid
  EXPECT_TRUE(IsValidUrlForSuggestedTab(GURL("http://example.com"),
                                        profile_.get(), site_exclusion_detail));
  EXPECT_TRUE(IsValidUrlForSuggestedTab(GURL("https://example.com"),
                                        profile_.get(), site_exclusion_detail));

  // File urls are valid
  EXPECT_TRUE(IsValidUrlForSuggestedTab(GURL("file:///tmp/mock_file.html"),
                                        profile_.get(), site_exclusion_detail));

  // NTP urls are invalid
  EXPECT_FALSE(IsValidUrlForSuggestedTab(
      GURL("chrome://newtab"), profile_.get(), site_exclusion_detail));

  // Internal about:blank urls are invalid
  EXPECT_FALSE(IsValidUrlForSuggestedTab(GURL("about:blank"), profile_.get(),
                                         site_exclusion_detail));

  // AI Mode urls are invalid, while a regular search results page is valid.
  EXPECT_FALSE(IsValidUrlForSuggestedTab(
      GURL("https://www.google.com/search?q=test&udm=50"), profile_.get(),
      site_exclusion_detail));
  EXPECT_FALSE(
      IsValidUrlForSuggestedTab(GURL("https://www.google.com/search?udm=50"),
                                profile_.get(), site_exclusion_detail));
  EXPECT_FALSE(IsValidUrlForSuggestedTab(GURL("https://www.google.com/?udm=50"),
                                         profile_.get(),
                                         site_exclusion_detail));
  EXPECT_TRUE(
      IsValidUrlForSuggestedTab(GURL("https://www.google.com/search?q=test"),
                                profile_.get(), site_exclusion_detail));

  // AI Mode urls that only the UI service knows about are invalid too.
  EXPECT_FALSE(IsValidUrlForSuggestedTab(GURL("https://g.ai/"), profile_.get(),
                                         site_exclusion_detail));
}

TEST_F(ContextualTasksUiServiceTest, SearchResultsLink_HandledAsThreadLink) {
  content::WebContents* outer_contents = web_contents();
  content::WebContentsTester::For(outer_contents)
      ->SetLastCommittedURL(GURL("chrome://contextual-tasks"));
  content::RenderFrameHost* main_frame = outer_contents->GetPrimaryMainFrame();
  ASSERT_NE(main_frame, nullptr);

  // Initialize the main frame tester.
  content::RenderFrameHostTester::For(main_frame)
      ->InitializeRenderFrameIfNeeded();

  // 1. Create a child frame (subframe) in the outer WebContents.
  // Inner WebContents cannot be attached directly to the main frame.
  content::RenderFrameHost* child_frame =
      content::RenderFrameHostTester::For(main_frame)->AppendChild("subframe");
  ASSERT_NE(child_frame, nullptr);
  content::RenderFrameHostTester::For(child_frame)
      ->InitializeRenderFrameIfNeeded();

  // Create the inner WebContents.
  std::unique_ptr<content::WebContents> inner_contents =
      content::WebContentsTester::CreateTestWebContents(
          outer_contents->GetBrowserContext(), nullptr);
  content::WebContentsTester::For(inner_contents.get())
      ->SetLastCommittedURL(GURL(kSrpUrl));

  // Attach the inner WebContents to the child frame.
  outer_contents->AttachInnerWebContents(std::move(inner_contents), child_frame,
                                         /*is_full_page=*/false);

  // Ensure the inner contents is not detected as an aim page.
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));

  // Test that a navigation from an embedded page that is the SRP is still
  // treated as a thread link.
  GURL navigated_url("http://example.com");
  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OnThreadLinkClicked(navigated_url, _, _, _, _))
      .WillOnce(testing::InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));
  EXPECT_CALL(*service_for_nav_, OnSearchResultsNavigationInSidePanel(_, _))
      .Times(0);
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .Times(0);
  EXPECT_TRUE(service_for_nav_->HandleNavigationImpl(
      CreateOpenUrlParams(navigated_url, true), outer_contents, nullptr,
      /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true,
      /*is_mobile_ua=*/false, std::nullopt, std::nullopt,
      blink::mojom::WindowFeatures()));
  run_loop.Run();
}

TEST_F(ContextualTasksUiServiceTest,
       OnNavigationToAiPageIntercepted_OmniboxSearch_WithAttachedTab) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      omnibox::kWebUIOmniboxAskGAboutThisPage);

  GURL intercepted_url("https://google.com/search?udm=50&q=test+query");

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      web_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));

  // Create mock session handle.
  auto mock_session = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();

  // Create a real metrics recorder with kOmnibox source.
  contextual_search::ContextualSearchMetricsRecorder metrics_recorder(
      contextual_search::ContextualSearchSource::kOmnibox);
  ON_CALL(*mock_session, GetMetricsRecorder)
      .WillByDefault(Return(&metrics_recorder));

  // Mock submitted files to contain a tab.
  contextual_search::FileInfo file_info;
  file_info.tab_session_id =
      sessions::SessionTabHelper::IdForTab(web_contents.get());
  std::vector<contextual_search::FileInfo> submitted_files = {file_info};
  ON_CALL(*mock_session, GetSubmittedContextFileInfos)
      .WillByDefault(Return(submitted_files));

  auto* helper = ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      web_contents.get());
  helper->SetTaskSession(std::nullopt, std::move(mock_session),
                         /*input_state_model=*/nullptr);

  ContextualTask task(base::Uuid::GenerateRandomV4());
  EXPECT_CALL(*contextual_tasks_service_, CreateTaskFromUrl(intercepted_url))
      .WillOnce(Return(task));

  base::WeakPtrFactory weak_factory(&tab);
  real_service_->OnNavigationToAiPageIntercepted(
      intercepted_url, weak_factory.GetWeakPtr(), false,
      ui::PAGE_TRANSITION_LINK);

  // Verify that the entry point was set to
  // DESKTOP_CHROME_COBROWSE_OMNIBOX_TAB_SEARCH.
  EXPECT_EQ(
      real_service_->GetInitialEntryPointForTask(task.GetTaskId()),
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_OMNIBOX_TAB_SEARCH);
}

TEST_F(ContextualTasksUiServiceTest,
       OnNavigationToAiPageIntercepted_OmniboxSearch_NoAttachedTab) {
  GURL intercepted_url("https://google.com/search?udm=50&q=test+query");

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      web_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));

  // Create mock session handle.
  auto mock_session = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();

  // Create a real metrics recorder with kOmnibox source.
  contextual_search::ContextualSearchMetricsRecorder metrics_recorder(
      contextual_search::ContextualSearchSource::kOmnibox);
  ON_CALL(*mock_session, GetMetricsRecorder)
      .WillByDefault(Return(&metrics_recorder));

  // Mock submitted files to be empty (no tab).
  std::vector<contextual_search::FileInfo> submitted_files = {};
  ON_CALL(*mock_session, GetSubmittedContextFileInfos)
      .WillByDefault(Return(submitted_files));

  auto* helper = ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      web_contents.get());
  helper->SetTaskSession(std::nullopt, std::move(mock_session),
                         /*input_state_model=*/nullptr);

  ContextualTask task(base::Uuid::GenerateRandomV4());
  EXPECT_CALL(*contextual_tasks_service_, CreateTaskFromUrl(intercepted_url))
      .WillOnce(Return(task));

  base::WeakPtrFactory weak_factory(&tab);
  real_service_->OnNavigationToAiPageIntercepted(
      intercepted_url, weak_factory.GetWeakPtr(), false,
      ui::PAGE_TRANSITION_LINK);

  // Verify that the entry point remains UNKNOWN.
  EXPECT_EQ(real_service_->GetInitialEntryPointForTask(task.GetTaskId()),
            omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
}

TEST_F(ContextualTasksUiServiceTest,
       OnNavigationToAiPageIntercepted_OmniboxSearch_FeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      omnibox::kWebUIOmniboxAskGAboutThisPage);

  GURL intercepted_url("https://google.com/search?udm=50&q=test+query");

  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      web_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(web_contents.get()));

  // Create mock session handle.
  auto mock_session = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();

  // Create a real metrics recorder with kOmnibox source.
  contextual_search::ContextualSearchMetricsRecorder metrics_recorder(
      contextual_search::ContextualSearchSource::kOmnibox);
  ON_CALL(*mock_session, GetMetricsRecorder)
      .WillByDefault(Return(&metrics_recorder));

  // Mock submitted files to contain a tab.
  contextual_search::FileInfo file_info;
  file_info.tab_session_id =
      sessions::SessionTabHelper::IdForTab(web_contents.get());
  std::vector<contextual_search::FileInfo> submitted_files = {file_info};
  ON_CALL(*mock_session, GetSubmittedContextFileInfos)
      .WillByDefault(Return(submitted_files));

  auto* helper = ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      web_contents.get());
  helper->SetTaskSession(std::nullopt, std::move(mock_session),
                         /*input_state_model=*/nullptr);

  ContextualTask task(base::Uuid::GenerateRandomV4());
  EXPECT_CALL(*contextual_tasks_service_, CreateTaskFromUrl(intercepted_url))
      .WillOnce(Return(task));

  base::WeakPtrFactory weak_factory(&tab);
  real_service_->OnNavigationToAiPageIntercepted(
      intercepted_url, weak_factory.GetWeakPtr(), false,
      ui::PAGE_TRANSITION_LINK);

  // Verify that the entry point remains UNKNOWN because the feature is
  // disabled.
  EXPECT_EQ(real_service_->GetInitialEntryPointForTask(task.GetTaskId()),
            omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
}

TEST_F(ContextualTasksUiServiceTest,
       OpenUrl_ClobbersActiveTabWhenFeatureEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kContextualTasksClobberActiveTab);

  auto source_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  tabs::MockTabInterface active_tab;
  ON_CALL(active_tab, GetContents).WillByDefault(Return(web_contents.get()));

  NiceMock<MockBrowserWindowInterface> browser;
  NiceMock<MockTabListInterface> mock_tab_list;
  ON_CALL(mock_tab_list, GetActiveTab).WillByDefault(Return(&active_tab));
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      browser.GetUnownedUserDataHost(), mock_tab_list);

  GURL target_url("https://target.example.com/");
  content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          target_url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui::PAGE_TRANSITION_LINK);
  params.frame_tree_node_id =
      source_contents->GetPrimaryMainFrame()->GetFrameTreeNodeId();

  base::WeakPtrFactory<BrowserWindowInterface> weak_browser_factory(&browser);
  real_service_->OpenUrlForTesting(params, blink::mojom::WindowFeatures(),
                                   weak_browser_factory.GetWeakPtr());

  EXPECT_EQ(web_contents->GetVisibleURL(), target_url);
}

TEST_F(ContextualTasksUiServiceTest,
       OpenUrlAsyncAssociatesTabWhenCallbackCompletes) {
  auto popup_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      popup_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  NiceMock<MockBrowserWindowInterface> browser;
  NiceMock<MockContextualTasksPanelController> panel_controller(&browser);
  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(panel_controller, GetCurrentTask()).WillByDefault(Return(task));

  auto delegate =
      std::make_unique<NiceMock<MockContextualTasksUiServiceDelegate>>();
  ContextualTasksUiServiceDelegate::NavigateCompleteCallback captured_callback;
  EXPECT_CALL(*delegate, Navigate(_, _))
      .WillOnce([&](NavigateParams* params,
                    ContextualTasksUiServiceDelegate::NavigateCompleteCallback
                        callback) { captured_callback = std::move(callback); });

  ContextualTasksUiService service(
      profile_.get(), std::move(delegate), contextual_tasks_service_.get(),
      identity_test_env_->identity_manager(), aim_eligibility_service_.get(),
      std::make_unique<ContextualTasksEligibilityManager>(
          profile_->GetPrefs(), identity_test_env_->identity_manager(),
          aim_eligibility_service_.get()),
      /*cookie_synchronizer=*/nullptr);

  content::OpenURLParams url_params =
      content::OpenURLParams::CreateBrowserInitiated(
          GURL("https://target.example.com/"),
          ui::mojom::WindowOpenDisposition::kNewPopup,
          ui::PAGE_TRANSITION_LINK);
  base::WeakPtrFactory<BrowserWindowInterface> weak_browser_factory(&browser);
  EXPECT_CALL(*contextual_tasks_service_, AssociateTabWithTask(_, _)).Times(0);
  service.OpenUrlForTesting(url_params, blink::mojom::WindowFeatures(),
                            weak_browser_factory.GetWeakPtr());
  ASSERT_TRUE(captured_callback);
  testing::Mock::VerifyAndClearExpectations(contextual_tasks_service_.get());

  EXPECT_CALL(*contextual_tasks_service_,
              AssociateTabWithTask(
                  task.GetTaskId(),
                  sessions::SessionTabHelper::IdForTab(popup_contents.get())))
      .Times(1);
  std::move(captured_callback).Run(popup_contents.get());
}

TEST_F(ContextualTasksUiServiceTest,
       OpenUrlAsyncSkipsAssociationWhenCallbackReturnsNull) {
  NiceMock<MockBrowserWindowInterface> browser;
  NiceMock<MockContextualTasksPanelController> panel_controller(&browser);
  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(panel_controller, GetCurrentTask()).WillByDefault(Return(task));

  auto delegate =
      std::make_unique<NiceMock<MockContextualTasksUiServiceDelegate>>();
  ContextualTasksUiServiceDelegate::NavigateCompleteCallback captured_callback;
  EXPECT_CALL(*delegate, Navigate(_, _))
      .WillOnce([&](NavigateParams* params,
                    ContextualTasksUiServiceDelegate::NavigateCompleteCallback
                        callback) { captured_callback = std::move(callback); });

  ContextualTasksUiService service(
      profile_.get(), std::move(delegate), contextual_tasks_service_.get(),
      identity_test_env_->identity_manager(), aim_eligibility_service_.get(),
      std::make_unique<ContextualTasksEligibilityManager>(
          profile_->GetPrefs(), identity_test_env_->identity_manager(),
          aim_eligibility_service_.get()),
      /*cookie_synchronizer=*/nullptr);

  content::OpenURLParams url_params =
      content::OpenURLParams::CreateBrowserInitiated(
          GURL("https://target.example.com/"),
          ui::mojom::WindowOpenDisposition::kNewPopup,
          ui::PAGE_TRANSITION_LINK);
  base::WeakPtrFactory<BrowserWindowInterface> weak_browser_factory(&browser);
  service.OpenUrlForTesting(url_params, blink::mojom::WindowFeatures(),
                            weak_browser_factory.GetWeakPtr());
  ASSERT_TRUE(captured_callback);

  EXPECT_CALL(*contextual_tasks_service_, AssociateTabWithTask(_, _)).Times(0);
  std::move(captured_callback).Run(nullptr);
}

TEST_F(ContextualTasksUiServiceTest,
       OpenUrlShutdownClearsProfileAndProxyWithoutDestroyingNavParams) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasksWindowTracking, kAimTriggeredThreadLinks}, {});

  NiceMock<MockBrowserWindowInterface> browser;
  auto delegate =
      std::make_unique<NiceMock<MockContextualTasksUiServiceDelegate>>();
  NavigateParams* captured_params = nullptr;
  ContextualTasksUiServiceDelegate::NavigateCompleteCallback captured_callback;
  EXPECT_CALL(*delegate, Navigate(_, _))
      .WillOnce([&](NavigateParams* params,
                    ContextualTasksUiServiceDelegate::NavigateCompleteCallback
                        callback) {
        captured_params = params;
        captured_callback = std::move(callback);
      });

  ContextualTasksUiService service(
      profile_.get(), std::move(delegate), contextual_tasks_service_.get(),
      identity_test_env_->identity_manager(), aim_eligibility_service_.get(),
      std::make_unique<ContextualTasksEligibilityManager>(
          profile_->GetPrefs(), identity_test_env_->identity_manager(),
          aim_eligibility_service_.get()),
      /*cookie_synchronizer=*/nullptr);

  content::OpenURLParams url_params =
      content::OpenURLParams::CreateBrowserInitiated(
          GURL("https://target.example.com/"),
          ui::mojom::WindowOpenDisposition::kNewPopup,
          ui::PAGE_TRANSITION_LINK);
  url_params.initiator_origin =
      url::Origin::Create(GURL("https://www.google.com/"));
  base::WeakPtrFactory<BrowserWindowInterface> weak_browser_factory(&browser);
  service.OpenUrlForTesting(url_params, blink::mojom::WindowFeatures(),
                            weak_browser_factory.GetWeakPtr());
  ASSERT_TRUE(captured_callback);
  ASSERT_NE(captured_params, nullptr);
  ASSERT_NE(captured_params->opener, nullptr);
  ASSERT_NE(captured_params->initiating_profile, nullptr);

  base::WeakPtr<content::WebContents> proxy_contents =
      content::WebContents::FromRenderFrameHost(captured_params->opener)
          ->GetWeakPtr();
  ASSERT_TRUE(proxy_contents);

  // Shutdown() clears opener, initiating_profile, browser, and source_contents
  // and releases message_proxy_web_contents while keeping NavigateParams alive
  // until the callback is run or dropped.
  service.Shutdown();
  EXPECT_EQ(captured_params->opener, nullptr);
  EXPECT_EQ(captured_params->initiating_profile, nullptr);
  EXPECT_EQ(captured_params->browser, nullptr);
  EXPECT_EQ(captured_params->source_contents, nullptr);
  EXPECT_FALSE(proxy_contents);
  EXPECT_EQ(captured_params->disposition,
            ui::mojom::WindowOpenDisposition::kNewPopup);

  // Running the callback after Shutdown() is a safe no-op.
  std::move(captured_callback).Run(nullptr);
}

TEST_F(ContextualTasksUiServiceTest, OpenUrlOffTheRecordSkipsTaskAssociation) {
  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  auto otr_contents = content::WebContentsTester::CreateTestWebContents(
      otr_profile, content::SiteInstance::Create(otr_profile));
  sessions::SessionTabHelper::CreateForWebContents(
      otr_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  NiceMock<MockBrowserWindowInterface> browser;
  NiceMock<MockContextualTasksPanelController> panel_controller(&browser);
  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(panel_controller, GetCurrentTask()).WillByDefault(Return(task));

  auto delegate =
      std::make_unique<NiceMock<MockContextualTasksUiServiceDelegate>>();
  ContextualTasksUiServiceDelegate::NavigateCompleteCallback captured_callback;
  EXPECT_CALL(*delegate, Navigate(_, _))
      .WillOnce([&](NavigateParams* params,
                    ContextualTasksUiServiceDelegate::NavigateCompleteCallback
                        callback) { captured_callback = std::move(callback); });

  ContextualTasksUiService service(
      profile_.get(), std::move(delegate), contextual_tasks_service_.get(),
      identity_test_env_->identity_manager(), aim_eligibility_service_.get(),
      std::make_unique<ContextualTasksEligibilityManager>(
          profile_->GetPrefs(), identity_test_env_->identity_manager(),
          aim_eligibility_service_.get()),
      /*cookie_synchronizer=*/nullptr);

  content::OpenURLParams url_params =
      content::OpenURLParams::CreateBrowserInitiated(
          GURL("https://target.example.com/"),
          ui::mojom::WindowOpenDisposition::kOffTheRecord,
          ui::PAGE_TRANSITION_LINK);
  base::WeakPtrFactory<BrowserWindowInterface> weak_browser_factory(&browser);
  service.OpenUrlForTesting(url_params, blink::mojom::WindowFeatures(),
                            weak_browser_factory.GetWeakPtr());
  ASSERT_TRUE(captured_callback);

  EXPECT_CALL(*contextual_tasks_service_, AssociateTabWithTask(_, _)).Times(0);
  std::move(captured_callback).Run(otr_contents.get());
}

TEST_F(ContextualTasksUiServiceTest, ResetZeroStateInOpenSidePanel) {
  auto panel_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  auto tab_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      tab_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(tab_contents.get()));

  GURL url("https://www.google.com/search?udm=50&aep=1");
  ContextualTask task(base::Uuid::GenerateRandomV4());
  EXPECT_CALL(*contextual_tasks_service_, CreateTaskFromUrl(url))
      .WillOnce(Return(task));
  EXPECT_CALL(*contextual_tasks_service_,
              AssociateTabWithTask(
                  task.GetTaskId(),
                  sessions::SessionTabHelper::IdForTab(tab_contents.get())))
      .Times(1);

  real_service_->ResetZeroStateInOpenSidePanel(
      panel_contents.get(), &tab, url, /*session_handle=*/nullptr,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_OMNIBOX_ACTION);

  EXPECT_EQ(real_service_->GetCreationUrlForTask(task.GetTaskId()), url);
}

namespace {

class MockContextualTasksUiServiceObserver
    : public ContextualTasksUiService::Observer {
 public:
  MOCK_METHOD(void, OnLensOverlayStateChanged, (bool is_showing), (override));
};

}  // namespace

TEST_F(ContextualTasksUiServiceTest,
       OnLensOverlayStateChanged_NotifiesObservers) {
  MockContextualTasksUiServiceObserver observer;
  real_service_->AddObserver(&observer);

  EXPECT_CALL(observer, OnLensOverlayStateChanged(true));
  real_service_->OnLensOverlayStateChanged(/*browser_window_interface=*/nullptr,
                                           /*is_showing=*/true,
                                           /*invocation_source=*/std::nullopt);

  EXPECT_CALL(observer, OnLensOverlayStateChanged(false));
  real_service_->OnLensOverlayStateChanged(/*browser_window_interface=*/nullptr,
                                           /*is_showing=*/false,
                                           /*invocation_source=*/std::nullopt);

  real_service_->RemoveObserver(&observer);
}

TEST_F(ContextualTasksUiServiceTest, DestroyClosedSidePanel) {
  auto tab_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      tab_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(tab_contents.get()));

  NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(Return(profile_.get()));
  ON_CALL(testing::Const(mock_browser_window), GetProfile())
      .WillByDefault(Return(profile_.get()));

  ui::UnownedUserDataHost unowned_user_data_host;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(ReturnRef(unowned_user_data_host));

  NiceMock<MockTabListInterface> mock_tab_list;
  ON_CALL(mock_tab_list, GetActiveTab).WillByDefault(Return(&tab));
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      unowned_user_data_host, mock_tab_list);

  auto mock_panel_host =
      std::make_unique<NiceMock<MockContextualTasksPanelHost>>();
  ON_CALL(*mock_panel_host, IsPanelInitialized())
      .WillByDefault(testing::Return(true));

  NiceMock<MockActiveTaskContextProvider> mock_active_task_context_provider;
  ContextualTasksSidePanelCoordinator coordinator(
      &mock_browser_window, std::move(mock_panel_host),
      &mock_active_task_context_provider, nullptr);

  auto tab_session_id = sessions::SessionTabHelper::IdForTab(tab_contents.get());
  ContextualTask task(base::Uuid::GenerateRandomV4());

  EXPECT_CALL(*contextual_tasks_service_, GetContextualTaskForTab(tab_session_id))
      .WillOnce(Return(task));
  EXPECT_CALL(*contextual_tasks_service_,
              DisassociateAllTabsFromTask(task.GetTaskId()))
      .Times(1);

  real_service_->DestroyClosedSidePanel(&mock_browser_window);
}

TEST_F(ContextualTasksUiServiceTest,
       DestroyClosedSidePanel_NoTaskDoesNotDisassociate) {
  auto tab_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      tab_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(tab_contents.get()));

  NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ui::UnownedUserDataHost unowned_user_data_host;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(ReturnRef(unowned_user_data_host));

  NiceMock<MockTabListInterface> mock_tab_list;
  ON_CALL(mock_tab_list, GetActiveTab).WillByDefault(Return(&tab));
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      unowned_user_data_host, mock_tab_list);

  auto tab_session_id = sessions::SessionTabHelper::IdForTab(tab_contents.get());

  EXPECT_CALL(*contextual_tasks_service_, GetContextualTaskForTab(tab_session_id))
      .WillOnce(Return(std::nullopt));
  EXPECT_CALL(*contextual_tasks_service_, DisassociateAllTabsFromTask)
      .Times(0);

  real_service_->DestroyClosedSidePanel(&mock_browser_window);
}

TEST_F(ContextualTasksUiServiceTest,
       StartTaskUiInSidePanel_AfterGhostLoaderConsumesInitialUrlInRearch) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksSidePanelRearchitecture}, {});

  auto tab_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  auto panel_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      tab_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(tab_contents.get()));
  ON_CALL(tab, IsActivated).WillByDefault(Return(true));

  NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(Return(profile_.get()));
  ON_CALL(testing::Const(mock_browser_window), GetProfile())
      .WillByDefault(Return(profile_.get()));

  ui::UnownedUserDataHost unowned_user_data_host;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(ReturnRef(unowned_user_data_host));

  NiceMock<MockContextualTasksPanelController> mock_panel_controller(
      &mock_browser_window);
  ON_CALL(mock_panel_controller, Show).WillByDefault([&] {
    ON_CALL(mock_panel_controller, GetActiveWebContents)
        .WillByDefault(Return(panel_contents.get()));
    ON_CALL(mock_panel_controller, IsPanelOpenForContextualTask)
        .WillByDefault(Return(true));
  });

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*contextual_tasks_service_, CreateTask).WillByDefault(Return(task));

  real_service_->InitSidePanelWithGhostLoader(
      &mock_browser_window, &tab,
      std::make_unique<
          NiceMock<contextual_search::MockContextualSearchSessionHandle>>());
  EXPECT_TRUE(real_service_->IsTaskWaitingForUrl(task.GetTaskId()));

  GURL lens_url("https://www.google.com/search?vsrid=123&lns_mode=un");
  real_service_->StartTaskUiInSidePanel(&mock_browser_window, &tab, lens_url,
                                        /*session_handle=*/nullptr);

  EXPECT_FALSE(real_service_->IsTaskWaitingForUrl(task.GetTaskId()));
  EXPECT_EQ(real_service_->GetCreationUrlForTask(task.GetTaskId()),
            std::nullopt);
  EXPECT_EQ(real_service_->GetInitialUrlForTask(task.GetTaskId()),
            std::nullopt);
}

TEST_F(ContextualTasksUiServiceTest,
       StartTaskUiInSidePanel_LoadsInBackgroundWhenTabInactive) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksSidePanelRearchitecture}, {});

  auto tab_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  auto panel_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      tab_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));
  SessionID tab_id = sessions::SessionTabHelper::IdForTab(tab_contents.get());

  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(tab_contents.get()));
  ON_CALL(tab, IsActivated).WillByDefault(Return(true));

  NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(Return(profile_.get()));
  ON_CALL(testing::Const(mock_browser_window), GetProfile())
      .WillByDefault(Return(profile_.get()));

  ui::UnownedUserDataHost unowned_user_data_host;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(ReturnRef(unowned_user_data_host));

  NiceMock<MockContextualTasksPanelController> mock_panel_controller(
      &mock_browser_window);
  ON_CALL(mock_panel_controller, Show).WillByDefault([&] {
    ON_CALL(mock_panel_controller, GetActiveWebContents)
        .WillByDefault(Return(panel_contents.get()));
    ON_CALL(mock_panel_controller, IsPanelOpenForContextualTask)
        .WillByDefault(Return(true));
    ON_CALL(mock_panel_controller, GetPanelWebContentsList)
        .WillByDefault(
            Return(std::vector<content::WebContents*>{panel_contents.get()}));
  });

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*contextual_tasks_service_, CreateTask).WillByDefault(Return(task));
  ON_CALL(*contextual_tasks_service_, GetContextualTaskForTab(tab_id))
      .WillByDefault(Return(task));

  real_service_->InitSidePanelWithGhostLoader(
      &mock_browser_window, &tab,
      std::make_unique<
          NiceMock<contextual_search::MockContextualSearchSessionHandle>>());
  EXPECT_TRUE(real_service_->IsTaskWaitingForUrl(task.GetTaskId()));

  // Simulate switching away to another tab without a side panel before the
  // search URL finishes building.
  ON_CALL(tab, IsActivated).WillByDefault(Return(false));
  ON_CALL(mock_panel_controller, GetActiveWebContents)
      .WillByDefault(Return(nullptr));
  ON_CALL(mock_panel_controller, IsPanelOpenForContextualTask)
      .WillByDefault(Return(false));
  EXPECT_CALL(mock_panel_controller, Show).Times(0);

  GURL lens_url("https://www.google.com/search?vsrid=123&lns_mode=un");
  real_service_->StartTaskUiInSidePanel(&mock_browser_window, &tab, lens_url,
                                        /*session_handle=*/nullptr);

  EXPECT_FALSE(real_service_->IsTaskWaitingForUrl(task.GetTaskId()));
  ASSERT_NE(panel_contents->GetController().GetPendingEntry(), nullptr);
  const GURL pending_url =
      panel_contents->GetController().GetPendingEntry()->GetURL();
  std::string vsrid;
  std::string gsc;
  EXPECT_TRUE(net::GetValueForKeyInQuery(pending_url, "vsrid", &vsrid));
  EXPECT_EQ(vsrid, "123");
  EXPECT_TRUE(net::GetValueForKeyInQuery(pending_url, "gsc", &gsc));
  EXPECT_EQ(gsc, "2");
}

TEST_F(ContextualTasksUiServiceTest,
       StartTaskUiInSidePanel_AbortsWhenInactiveTabNotWaitingOrUncached) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksSidePanelRearchitecture}, {});

  auto tab_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  auto closed_panel_contents =
      content::WebContentsTester::CreateTestWebContents(
          profile_.get(), content::SiteInstance::Create(profile_.get()));
  auto foreground_panel_contents =
      content::WebContentsTester::CreateTestWebContents(
          profile_.get(), content::SiteInstance::Create(profile_.get()));
  sessions::SessionTabHelper::CreateForWebContents(
      tab_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));
  SessionID tab_id = sessions::SessionTabHelper::IdForTab(tab_contents.get());

  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents).WillByDefault(Return(tab_contents.get()));
  ON_CALL(tab, IsActivated).WillByDefault(Return(false));

  NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(Return(profile_.get()));
  ON_CALL(testing::Const(mock_browser_window), GetProfile())
      .WillByDefault(Return(profile_.get()));

  ui::UnownedUserDataHost unowned_user_data_host;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(ReturnRef(unowned_user_data_host));

  ContextualTask foreground_task(base::Uuid::GenerateRandomV4());
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      foreground_panel_contents.get())
      ->SetTaskSession(foreground_task.GetTaskId(), nullptr, nullptr);

  ContextualTask closed_preserved_task(base::Uuid::GenerateRandomV4());
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      closed_panel_contents.get())
      ->SetTaskSession(closed_preserved_task.GetTaskId(), nullptr, nullptr);

  NiceMock<MockContextualTasksPanelController> mock_panel_controller(
      &mock_browser_window);
  ON_CALL(mock_panel_controller, IsPanelOpenForContextualTask)
      .WillByDefault(Return(true));
  ON_CALL(mock_panel_controller, GetActiveWebContents)
      .WillByDefault(Return(foreground_panel_contents.get()));
  ON_CALL(mock_panel_controller, GetPanelWebContentsList)
      .WillByDefault(Return(std::vector<content::WebContents*>{
          foreground_panel_contents.get(), closed_panel_contents.get()}));

  EXPECT_CALL(*contextual_tasks_service_, CreateTaskFromUrl(_)).Times(0);
  EXPECT_CALL(mock_panel_controller, Show).Times(0);

  GURL lens_url("https://www.google.com/search?vsrid=456&lns_mode=un");

  // Case 1: Inactive tab has no associated task.
  ON_CALL(*contextual_tasks_service_, GetContextualTaskForTab(tab_id))
      .WillByDefault(Return(std::nullopt));
  real_service_->StartTaskUiInSidePanel(&mock_browser_window, &tab, lens_url,
                                        /*session_handle=*/nullptr);
  EXPECT_EQ(foreground_panel_contents->GetController().GetPendingEntry(),
            nullptr);
  EXPECT_EQ(closed_panel_contents->GetController().GetPendingEntry(), nullptr);

  // Case 2: Inactive tab has a closed preserved task (not waiting for URL).
  ON_CALL(*contextual_tasks_service_, GetContextualTaskForTab(tab_id))
      .WillByDefault(Return(closed_preserved_task));
  real_service_->StartTaskUiInSidePanel(&mock_browser_window, &tab, lens_url,
                                        /*session_handle=*/nullptr);
  EXPECT_EQ(foreground_panel_contents->GetController().GetPendingEntry(),
            nullptr);
  EXPECT_EQ(closed_panel_contents->GetController().GetPendingEntry(), nullptr);
}

TEST_F(ContextualTasksUiServiceTest, SidePanelUrlChangesSyncStaleCsParam) {
#if BUILDFLAG(IS_ANDROID)
  ui::MockOsSettingsProvider os_settings_provider;
  auto set_dark_mode = [&](bool dark) {
    os_settings_provider.SetPreferredColorScheme(
        dark ? ui::NativeTheme::PreferredColorScheme::kDark
             : ui::NativeTheme::PreferredColorScheme::kLight);
  };
#else
  ThemeService* theme_service =
      ThemeServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(theme_service, nullptr);
  auto set_dark_mode = [&](bool dark) {
    theme_service->SetBrowserColorScheme(
        dark ? ThemeService::BrowserColorScheme::kDark
             : ThemeService::BrowserColorScheme::kLight);
  };
#endif
  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(
          profile_.get(), content::SiteInstance::Create(profile_.get()));
  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(true));

  set_dark_mode(false);
  const GURL stale_light_url = service_for_nav_->AddRequiredSidePanelUrlChanges(
      GURL("https://www.google.com/search?udm=50&q=test"),
      panel_contents.get());
  std::string cs_value;
  ASSERT_TRUE(net::GetValueForKeyInQuery(stale_light_url, "cs", &cs_value));
  ASSERT_EQ(cs_value, "0");
  EXPECT_FALSE(service_for_nav_->ShouldAddRequiredSidePanelUrlChanges(
      CreateOpenUrlParams(stale_light_url, /*is_renderer_initiated=*/true),
      panel_contents.get()));

  set_dark_mode(true);
  EXPECT_TRUE(service_for_nav_->ShouldAddRequiredSidePanelUrlChanges(
      CreateOpenUrlParams(stale_light_url, /*is_renderer_initiated=*/true),
      panel_contents.get()));
  GURL updated_dark = service_for_nav_->AddRequiredSidePanelUrlChanges(
      stale_light_url, panel_contents.get());
  EXPECT_TRUE(net::GetValueForKeyInQuery(updated_dark, "cs", &cs_value));
  EXPECT_EQ(cs_value, "1");
  EXPECT_FALSE(service_for_nav_->ShouldAddRequiredSidePanelUrlChanges(
      CreateOpenUrlParams(updated_dark, /*is_renderer_initiated=*/true),
      panel_contents.get()));

  set_dark_mode(false);
  EXPECT_TRUE(service_for_nav_->ShouldAddRequiredSidePanelUrlChanges(
      CreateOpenUrlParams(updated_dark, /*is_renderer_initiated=*/true),
      panel_contents.get()));
  GURL updated_light = service_for_nav_->AddRequiredSidePanelUrlChanges(
      updated_dark, panel_contents.get());
  EXPECT_TRUE(net::GetValueForKeyInQuery(updated_light, "cs", &cs_value));
  EXPECT_EQ(cs_value, "0");

  const GURL signin_url("https://login.corp.google.com/request");
  EXPECT_EQ(signin_url, service_for_nav_->AddRequiredSidePanelUrlChanges(
                            signin_url, panel_contents.get()));
  const GURL captcha_url(
      "https://www.google.com/sorry/index?continue=https://www.google.com/"
      "search");
  EXPECT_EQ(captcha_url, service_for_nav_->AddRequiredSidePanelUrlChanges(
                             captcha_url, panel_contents.get()));
}

// Incognito always uses dark mode, on all platforms.
TEST_F(ContextualTasksUiServiceTest,
       SidePanelUrlChangesUseDarkModeInIncognito) {
  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(
          otr_profile, content::SiteInstance::Create(otr_profile));

  const GURL url = ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
      GURL("https://www.google.com/search?udm=50&q=test"),
      panel_contents.get());

  std::string cs_value;
  ASSERT_TRUE(net::GetValueForKeyInQuery(url, "cs", &cs_value));
  EXPECT_EQ(cs_value, "1");
}

TEST_F(ContextualTasksUiServiceTest,
       AddRequiredSidePanelUrlChanges_UsesPanelControllerViewportSize) {
  NiceMock<MockBrowserWindowInterface> browser;
  NiceMock<MockContextualTasksPanelController> panel_controller(&browser);
  ON_CALL(panel_controller, GetContentViewportSize())
      .WillByDefault(Return(gfx::Size(440, 720)));

  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(
          profile_.get(), content::SiteInstance::Create(profile_.get()));
  webui::SetBrowserWindowInterface(panel_contents.get(), &browser);
  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(true));

  const GURL url("https://www.google.com/search?udm=50&q=test");
  EXPECT_TRUE(service_for_nav_->ShouldAddRequiredSidePanelUrlChanges(
      CreateOpenUrlParams(url, /*is_renderer_initiated=*/true),
      panel_contents.get()));

  const GURL updated_url =
      ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
          url, panel_contents.get());
  std::string biw_val;
  std::string bih_val;
  ASSERT_TRUE(net::GetValueForKeyInQuery(updated_url, "biw", &biw_val));
  ASSERT_TRUE(net::GetValueForKeyInQuery(updated_url, "bih", &bih_val));
  EXPECT_EQ(biw_val, "440");
  EXPECT_EQ(bih_val, "720");

  // Presence of biw/bih prevents redirect loops even if the live viewport size
  // changes slightly after layout or resize.
  EXPECT_FALSE(service_for_nav_->ShouldAddRequiredSidePanelUrlChanges(
      CreateOpenUrlParams(updated_url, /*is_renderer_initiated=*/true),
      panel_contents.get()));

  ON_CALL(panel_controller, GetContentViewportSize())
      .WillByDefault(Return(gfx::Size(444, 712)));
  EXPECT_FALSE(service_for_nav_->ShouldAddRequiredSidePanelUrlChanges(
      CreateOpenUrlParams(updated_url, /*is_renderer_initiated=*/true),
      panel_contents.get()));
  EXPECT_EQ(updated_url,
            ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
                updated_url, panel_contents.get()));
}

TEST_F(ContextualTasksUiServiceTest,
       AddRequiredSidePanelUrlChanges_MissingBiwOrBihTriggersUpdate) {
  NiceMock<MockBrowserWindowInterface> browser;
  NiceMock<MockContextualTasksPanelController> panel_controller(&browser);
  ON_CALL(panel_controller, GetContentViewportSize())
      .WillByDefault(Return(gfx::Size(440, 720)));

  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(
          profile_.get(), content::SiteInstance::Create(profile_.get()));
  webui::SetBrowserWindowInterface(panel_contents.get(), &browser);
  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(true));

  const GURL base_url =
      ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
          GURL("https://www.google.com/search?udm=50&q=test"),
          panel_contents.get());

  // Remove only `bih` and verify it is restored while preserving existing
  // `biw`.
  const GURL missing_bih = net::AppendOrReplaceQueryParameter(
      net::AppendOrReplaceQueryParameter(base_url, "bih", std::nullopt), "biw",
      "410");
  EXPECT_TRUE(service_for_nav_->ShouldAddRequiredSidePanelUrlChanges(
      CreateOpenUrlParams(missing_bih, /*is_renderer_initiated=*/true),
      panel_contents.get()));
  const GURL restored_bih =
      ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
          missing_bih, panel_contents.get());
  std::string biw_val;
  std::string bih_val;
  ASSERT_TRUE(net::GetValueForKeyInQuery(restored_bih, "biw", &biw_val));
  ASSERT_TRUE(net::GetValueForKeyInQuery(restored_bih, "bih", &bih_val));
  EXPECT_EQ(biw_val, "410");
  EXPECT_EQ(bih_val, "720");

  // Remove only `biw` and verify it is restored while preserving existing
  // `bih`.
  const GURL missing_biw = net::AppendOrReplaceQueryParameter(
      net::AppendOrReplaceQueryParameter(base_url, "biw", std::nullopt), "bih",
      "650");
  EXPECT_TRUE(service_for_nav_->ShouldAddRequiredSidePanelUrlChanges(
      CreateOpenUrlParams(missing_biw, /*is_renderer_initiated=*/true),
      panel_contents.get()));
  const GURL restored_biw =
      ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
          missing_biw, panel_contents.get());
  ASSERT_TRUE(net::GetValueForKeyInQuery(restored_biw, "biw", &biw_val));
  ASSERT_TRUE(net::GetValueForKeyInQuery(restored_biw, "bih", &bih_val));
  EXPECT_EQ(biw_val, "440");
  EXPECT_EQ(bih_val, "650");
}

TEST_F(ContextualTasksUiServiceTest,
       AddRequiredSidePanelUrlChanges_FallsBackToWebContentsSize) {
  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(
          profile_.get(), content::SiteInstance::Create(profile_.get()));
  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(true));

  const GURL url("https://www.google.com/search?udm=50&q=test");

  // When both panel controller size and `WebContents` size are empty, biw/bih
  // are omitted.
  const GURL empty_size_url =
      ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
          url, panel_contents.get());
  std::string val;
  EXPECT_FALSE(net::GetValueForKeyInQuery(empty_size_url, "biw", &val));
  EXPECT_FALSE(net::GetValueForKeyInQuery(empty_size_url, "bih", &val));

  // When `WebContents` has a non-empty size, biw/bih use that fallback size.
#if BUILDFLAG(IS_ANDROID)
  panel_contents->GetNativeView()->SetLayoutForTesting(0, 0, 500, 800);
#else
  panel_contents->Resize(gfx::Rect(0, 0, 500, 800));
#endif
  const GURL resized_url =
      ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
          url, panel_contents.get());
  ASSERT_TRUE(net::GetValueForKeyInQuery(resized_url, "biw", &val));
  EXPECT_EQ(val, "500");
  ASSERT_TRUE(net::GetValueForKeyInQuery(resized_url, "bih", &val));
  EXPECT_EQ(val, "800");
}

TEST_F(ContextualTasksUiServiceTest,
       AddRequiredSidePanelUrlChanges_ForcedParamsOverrideViewportWithoutLoop) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kContextualTasks,
      {{"contextual-tasks-forced-embedded-page-params", "biw=320&bih=500"}});

  NiceMock<MockBrowserWindowInterface> browser;
  NiceMock<MockContextualTasksPanelController> panel_controller(&browser);
  ON_CALL(panel_controller, GetContentViewportSize())
      .WillByDefault(Return(gfx::Size(440, 720)));

  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(
          profile_.get(), content::SiteInstance::Create(profile_.get()));
  webui::SetBrowserWindowInterface(panel_contents.get(), &browser);
  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);
  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(true));

  const GURL url("https://www.google.com/search?udm=50&q=test");
  const GURL updated_url =
      ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
          url, panel_contents.get());
  std::string val;
  ASSERT_TRUE(net::GetValueForKeyInQuery(updated_url, "biw", &val));
  EXPECT_EQ(val, "320");
  ASSERT_TRUE(net::GetValueForKeyInQuery(updated_url, "bih", &val));
  EXPECT_EQ(val, "500");

  EXPECT_FALSE(service_for_nav_->ShouldAddRequiredSidePanelUrlChanges(
      CreateOpenUrlParams(updated_url, /*is_renderer_initiated=*/true),
      panel_contents.get()));
}

TEST_F(ContextualTasksUiServiceTest,
       HandleSidePanelExternalNavigation_BrowserDestroyedBeforeTaskRuns) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kContextualTasksClobberActiveTab);

  auto panel_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  auto active_tab_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  GURL initial_url("https://initial.example.com/");
  content::WebContentsTester::For(active_tab_contents.get())
      ->SetLastCommittedURL(initial_url);

  tabs::MockTabInterface active_tab;
  ON_CALL(active_tab, GetContents)
      .WillByDefault(Return(active_tab_contents.get()));

  auto browser_window =
      std::make_unique<NiceMock<MockBrowserWindowInterface>>();
  base::WeakPtrFactory<BrowserWindowInterface> weak_browser_factory(
      browser_window.get());
  ON_CALL(*browser_window, GetWeakPtr())
      .WillByDefault(Return(weak_browser_factory.GetWeakPtr()));

  NiceMock<MockTabListInterface> mock_tab_list;
  ON_CALL(mock_tab_list, GetActiveTab).WillByDefault(Return(&active_tab));
  auto tab_list_registration =
      std::make_unique<ui::ScopedUnownedUserData<TabListInterface>>(
          browser_window->GetUnownedUserDataHost(), mock_tab_list);

  webui::SetBrowserWindowInterface(panel_contents.get(), browser_window.get());

  content::OpenURLParams params(
      GURL("https://example.com/article"), content::Referrer(),
      ui::mojom::WindowOpenDisposition::kCurrentTab, ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/true);
  params.user_gesture = true;
  params.initiator_origin = url::Origin::Create(GURL("https://www.google.com"));

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _))
      .WillOnce([&](const content::OpenURLParams& url_params,
                    const blink::mojom::WindowFeatures& window_features,
                    base::WeakPtr<BrowserWindowInterface> browser) {
        EXPECT_FALSE(browser);
        EXPECT_TRUE(browser.WasInvalidated());
        real_service_->OpenUrlForTesting(url_params, window_features,
                                         std::move(browser));
        run_loop.Quit();
      });

  EXPECT_TRUE(service_for_nav_->HandleSidePanelExternalNavigation(
      params, panel_contents.get(), /*tab=*/nullptr,
      blink::mojom::WindowFeatures()));

  // Destroy the BrowserWindowInterface before the posted OpenUrl task executes.
  webui::SetBrowserWindowInterface(panel_contents.get(), nullptr);
  tab_list_registration.reset();
  weak_browser_factory.InvalidateWeakPtrs();
  browser_window.reset();

  run_loop.Run();

  // The active tab must not have been navigated after the browser window was
  // destroyed.
  EXPECT_EQ(active_tab_contents->GetLastCommittedURL(), initial_url);
  EXPECT_TRUE(active_tab_contents->GetVisibleURL().is_empty());
}

TEST_F(ContextualTasksUiServiceTest,
       HandleCitationClick_BrowserDestroyedBeforeTaskRuns) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kContextualTasksClobberActiveTab);

  auto panel_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  auto browser_window =
      std::make_unique<NiceMock<MockBrowserWindowInterface>>();
  base::WeakPtrFactory<BrowserWindowInterface> weak_browser_factory(
      browser_window.get());
  ON_CALL(*browser_window, GetWeakPtr())
      .WillByDefault(Return(weak_browser_factory.GetWeakPtr()));

  NiceMock<MockTabListInterface> mock_tab_list;
  auto tab_list_registration =
      std::make_unique<ui::ScopedUnownedUserData<TabListInterface>>(
          browser_window->GetUnownedUserDataHost(), mock_tab_list);

  webui::SetBrowserWindowInterface(panel_contents.get(), browser_window.get());

  content::OpenURLParams params(
      GURL("https://example.com/article#:~:text=sample+text"),
      content::Referrer(), ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/true);
  params.user_gesture = true;
  params.initiator_origin = url::Origin::Create(GURL("https://www.google.com"));

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _))
      .WillOnce([&](const content::OpenURLParams& url_params,
                    const blink::mojom::WindowFeatures& window_features,
                    base::WeakPtr<BrowserWindowInterface> browser) {
        EXPECT_FALSE(browser);
        EXPECT_TRUE(browser.WasInvalidated());
        real_service_->OpenUrlForTesting(url_params, window_features,
                                         std::move(browser));
        run_loop.Quit();
      });

  EXPECT_TRUE(service_for_nav_->HandleCitationClick(
      params, panel_contents.get(), /*tab=*/nullptr,
      blink::mojom::WindowFeatures()));

  // Destroy the BrowserWindowInterface before the posted OpenUrl task executes.
  webui::SetBrowserWindowInterface(panel_contents.get(), nullptr);
  tab_list_registration.reset();
  weak_browser_factory.InvalidateWeakPtrs();
  browser_window.reset();

  run_loop.Run();
}

class ContextualTasksUiServiceDogfoodFeedbackTest
    : public ContextualTasksUiServiceTest {
 protected:
  // Returns a service that uses `delegate`, so that tests can check what it is
  // asked to open.
  std::unique_ptr<ContextualTasksUiService> CreateService(
      std::unique_ptr<ContextualTasksUiServiceDelegate> delegate) {
    return std::make_unique<ContextualTasksUiService>(
        profile_.get(), std::move(delegate), contextual_tasks_service_.get(),
        identity_test_env_->identity_manager(), aim_eligibility_service_.get(),
        std::make_unique<ContextualTasksEligibilityManager>(
            profile_->GetPrefs(), identity_test_env_->identity_manager(),
            aim_eligibility_service_.get()),
        /*cookie_synchronizer=*/nullptr);
  }
};

TEST_F(ContextualTasksUiServiceDogfoodFeedbackTest,
       OpenDogfoodFeedbackUi_DisabledByDefault) {
  // Fails the test if the form is opened.
  auto service = CreateService(
      std::make_unique<
          testing::StrictMock<MockContextualTasksUiServiceDelegate>>());
  NiceMock<MockBrowserWindowInterface> browser;

  service->OpenDogfoodFeedbackUi(&browser, GURL("https://www.google.com"));
}

TEST_F(ContextualTasksUiServiceDogfoodFeedbackTest,
       OpenDogfoodFeedbackUi_OpensFormWhenEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kContextualTasks, {{"ContextualTasks_DogfoodFeedback", "true"}});
  auto delegate = std::make_unique<
      testing::StrictMock<MockContextualTasksUiServiceDelegate>>();
  auto* delegate_ptr = delegate.get();
  auto service = CreateService(std::move(delegate));
  NiceMock<MockBrowserWindowInterface> browser;
  const GURL kPageUrl("https://www.google.com/search?udm=50");

  EXPECT_CALL(*delegate_ptr, OpenDogfoodFeedbackUi(&browser, kPageUrl));
  service->OpenDogfoodFeedbackUi(&browser, kPageUrl);
}

TEST_F(ContextualTasksUiServiceDogfoodFeedbackTest,
       OpenDogfoodFeedbackUi_NoBrowser) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kContextualTasks, {{"ContextualTasks_DogfoodFeedback", "true"}});
  // Fails the test if the form is opened.
  auto service = CreateService(
      std::make_unique<
          testing::StrictMock<MockContextualTasksUiServiceDelegate>>());

  service->OpenDogfoodFeedbackUi(nullptr, GURL("https://www.google.com"));
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextualTasksUiServiceTest,
       StartTaskUiInSidePanel_ResetsAlreadyOpenPanelToZeroStateInRearch) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksRearchitecture,
       kContextualTasksSidePanelRearchitecture,
       kContextualTasksUpdatedEntryPoints,
       kContextualTasksForceEntryPointEligibility,
       omnibox::kWebUIOmniboxAskGAboutThisPage},
      {});

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault([](const GURL& url, std::optional<HostOverride>) {
        return url.host() == "www.google.com" || url.host() == "google.com";
      });
  ON_CALL(*aim_eligibility_service_, IsAimHost(_, _))
      .WillByDefault([](const GURL& url, std::optional<HostOverride>) {
        return url.host() == "www.google.com" || url.host() == "google.com";
      });

  auto tab_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(tab_contents.get())
      ->NavigateAndCommit(GURL("https://example.com/article"));
  sessions::SessionTabHelper::CreateForWebContents(
      tab_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));
  const SessionID tab_session_id =
      sessions::SessionTabHelper::IdForTab(tab_contents.get());

  auto panel_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  ui::UnownedUserDataHost tab_user_data_host;
  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents()).WillByDefault(Return(tab_contents.get()));
  ON_CALL(tab, GetProfile()).WillByDefault(Return(profile_.get()));
  ON_CALL(tab, IsActivated()).WillByDefault(Return(true));
  ON_CALL(tab, GetUnownedUserDataHost())
      .WillByDefault(ReturnRef(tab_user_data_host));
  ON_CALL(testing::Const(tab), GetUnownedUserDataHost())
      .WillByDefault(ReturnRef(tab_user_data_host));

  NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(Return(profile_.get()));
  ON_CALL(testing::Const(mock_browser_window), GetProfile())
      .WillByDefault(Return(profile_.get()));
  ui::UnownedUserDataHost browser_user_data_host;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(ReturnRef(browser_user_data_host));
  NiceMock<MockTabListInterface> mock_tab_list;
  ON_CALL(mock_tab_list, GetActiveTab()).WillByDefault(Return(&tab));
  ON_CALL(mock_tab_list, GetAllTabs())
      .WillByDefault(Return(std::vector<tabs::TabInterface*>{&tab}));
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      browser_user_data_host, mock_tab_list);
  webui::SetBrowserWindowInterface(panel_contents.get(), &mock_browser_window);

  NiceMock<MockContextualTasksPanelController> mock_panel_controller(
      &mock_browser_window);
  ON_CALL(mock_panel_controller, GetActiveWebContents())
      .WillByDefault(Return(panel_contents.get()));
  ON_CALL(mock_panel_controller, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));

  const base::Uuid old_task_id = base::Uuid::GenerateRandomV4();
  const base::Uuid new_task_id = base::Uuid::GenerateRandomV4();
  const base::Uuid second_task_id = base::Uuid::GenerateRandomV4();
  auto* factory_service = static_cast<NiceMock<MockContextualTasksService>*>(
      ContextualTasksServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile_.get(),
          base::BindRepeating(
              [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
                return std::make_unique<NiceMock<MockContextualTasksService>>();
              })));
  EXPECT_CALL(*factory_service, CreateTask())
      .WillOnce(Return(ContextualTask(new_task_id)))
      .WillOnce(Return(ContextualTask(second_task_id)));

  auto* helper = ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      panel_contents.get());
  auto old_handle = std::make_unique<
      NiceMock<contextual_search::MockContextualSearchSessionHandle>>();
  helper->SetTaskSession(old_task_id, std::move(old_handle),
                         /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          panel_contents.get());
  ContextualTasksPanelThreadObserver::CreateForWebContents(
      panel_contents.get());
  content::WebContentsTester::For(panel_contents.get())
      ->NavigateAndCommit(GURL(
          "https://www.google.com/search?udm=50&mtid=thread_1&mstk=turn_1"));
  ON_CALL(mock_panel_controller, OnTaskChanged(_, _))
      .WillByDefault([&](content::WebContents*, base::Uuid target_task_id) {
        auto fresh_handle = std::make_unique<
            NiceMock<contextual_search::MockContextualSearchSessionHandle>>();
        helper->SetTaskSession(target_task_id, std::move(fresh_handle),
                               /*input_state_model=*/nullptr);
        user_data->ClearInputPlateState();
      });

  // Resetting from an active thread moves to a new task, installs the incoming
  // session handle, and navigates with the `aep` query parameter.
  auto incoming_handle = std::make_unique<
      NiceMock<contextual_search::MockContextualSearchSessionHandle>>();
  contextual_search::MockContextualSearchSessionHandle* incoming_ptr =
      incoming_handle.get();
  service_for_nav_->StartTaskUiInSidePanel(
      &mock_browser_window, &tab, GURL(kAimHomepage),
      std::move(incoming_handle),
      StartTaskUiOptions{
          .entry_point = omnibox::ChromeAimEntryPoint::
              DESKTOP_CHROME_COBROWSE_OMNIBOX_ACTION,
      });

  EXPECT_EQ(helper->task_id(), new_task_id);
  EXPECT_EQ(helper->session_handle(), incoming_ptr);
  content::NavigationEntry* pending_entry =
      panel_contents->GetController().GetPendingEntry();
  ASSERT_NE(pending_entry, nullptr);
  std::string aep_param;
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(pending_entry->GetURL(), "aep", &aep_param));
  EXPECT_EQ(aep_param, base::NumberToString(static_cast<int>(
                           omnibox::ChromeAimEntryPoint::
                               DESKTOP_CHROME_COBROWSE_OMNIBOX_ACTION)));

  // Resetting again from zero state creates a fresh task, clears stale input
  // plate state, installs the new handle, and updates `aep`.
  content::WebContentsTester::For(panel_contents.get())
      ->NavigateAndCommit(GURL(kAimHomepage));
  incoming_ptr->AddPendingDelayedTab(
      tab_session_id, GURL("https://example.com/stale"), "Stale");
  user_data->set_has_unsubmitted_query(true);
  auto second_handle = std::make_unique<
      NiceMock<contextual_search::MockContextualSearchSessionHandle>>();
  contextual_search::MockContextualSearchSessionHandle* second_ptr =
      second_handle.get();
  service_for_nav_->StartTaskUiInSidePanel(
      &mock_browser_window, &tab, GURL(kAimHomepage), std::move(second_handle),
      StartTaskUiOptions{
          .entry_point = omnibox::ChromeAimEntryPoint::
              DESKTOP_CHROME_CHROMNIENT_HOMEWORK_ACTION_CHIP,
      });

  EXPECT_EQ(helper->task_id(), second_task_id);
  EXPECT_EQ(helper->session_handle(), second_ptr);
  EXPECT_FALSE(user_data->HasUnsubmittedQuery());
  EXPECT_TRUE(second_ptr->GetTabContextState().attached.empty());
  pending_entry = panel_contents->GetController().GetPendingEntry();
  ASSERT_NE(pending_entry, nullptr);
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(pending_entry->GetURL(), "aep", &aep_param));
  EXPECT_EQ(aep_param,
            base::NumberToString(static_cast<int>(
                omnibox::ChromeAimEntryPoint::
                    DESKTOP_CHROME_CHROMNIENT_HOMEWORK_ACTION_CHIP)));

  webui::SetBrowserWindowInterface(panel_contents.get(), nullptr);
  panel_contents.reset();
  ContextualTasksServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), ContextualTasksServiceFactory::TestingFactory());
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace contextual_tasks
