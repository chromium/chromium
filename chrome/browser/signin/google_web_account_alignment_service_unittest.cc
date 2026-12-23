// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/google_web_account_alignment_service.h"

#include <memory>
#include <utility>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/power_monitor_test.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/metrics/profile_metrics_service_factory.h"
#include "chrome/browser/metrics/tab_stats/tab_stats_tracker.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/signin/google_web_account_alignment_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/ui/browser_manager_service.h"
#include "chrome/browser/ui/browser_manager_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/test/base/testing_profile.h"
#include "components/metrics/profile_metrics_service.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/browser/google_web_account_alignment_recorder.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "google_apis/gaia/gaia_id.h"
#include "net/base/net_errors.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

class TestTabStatsTracker : public metrics::TabStatsTracker {
 public:
  using metrics::TabStatsTracker::OnInitialOrInsertedTab;

  explicit TestTabStatsTracker(PrefService* pref_service)
      : metrics::TabStatsTracker(pref_service) {}
};

class ScopedMockBrowserWindow {
 public:
  explicit ScopedMockBrowserWindow(Profile* profile)
      : tab_strip_model_(&delegate_, profile) {
    delegate_.SetBrowserWindowInterface(&browser_);
    ON_CALL(browser_, GetProfile()).WillByDefault(testing::Return(profile));
    ON_CALL(browser_, GetType())
        .WillByDefault(testing::Return(BrowserWindowInterface::TYPE_NORMAL));
    ON_CALL(browser_, GetTabStripModel())
        .WillByDefault(testing::Return(&tab_strip_model_));
    ON_CALL(browser_, IsActive()).WillByDefault(testing::Return(true));
    ON_CALL(browser_, IsDeleteScheduled())
        .WillByDefault(testing::Return(false));
    ON_CALL(browser_, RegisterBrowserDidClose(testing::_))
        .WillByDefault(
            [this](BrowserWindowInterface::BrowserDidCloseCallback callback) {
              return close_callbacks_.Add(std::move(callback));
            });
    BrowserManagerServiceFactory::GetForProfile(profile)->AddBrowserForTesting(
        &browser_);
  }

  ~ScopedMockBrowserWindow() { close_callbacks_.Notify(&browser_); }

  TabStripModel* tab_strip_model() { return &tab_strip_model_; }

 private:
  tabs::TabModel::PreventFeatureInitializationForTesting prevent_feature_init_;
  testing::NiceMock<MockBrowserWindowInterface> browser_;
  TestTabStripModelDelegate delegate_;
  TabStripModel tab_strip_model_;
  base::RepeatingCallbackList<void(BrowserWindowInterface*)> close_callbacks_;
};

class GoogleWebAccountAlignmentServiceTest : public testing::Test {
 public:
  GoogleWebAccountAlignmentServiceTest() {
    // Ensure the factory registers its profile prefs before profiles are built.
    GoogleWebAccountAlignmentServiceFactory::GetInstance();

    TestingProfile::TestingFactories factories =
        IdentityTestEnvironmentProfileAdaptor::
            GetIdentityTestEnvironmentFactories();
    factories.emplace_back(
        ChromeSigninClientFactory::GetInstance(),
        base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                            &test_url_loader_factory_));

    TestingProfile::Builder profile_builder;
    profile_builder.AddTestingFactories(std::move(factories));
    profile_ = profile_builder.Build();

    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_.get());
    identity_test_env_adaptor_->identity_test_env()->SetTestURLLoaderFactory(
        &test_url_loader_factory_);
  }

  ~GoogleWebAccountAlignmentServiceTest() override = default;

 protected:
  std::unique_ptr<GoogleWebAccountAlignmentService> CreateService(
      metrics::TabStatsTracker* tab_stats_tracker = nullptr,
      ProfileBrowserCollection* browser_collection = nullptr) {
    return std::make_unique<GoogleWebAccountAlignmentService>(
        *profile_, *profile_->GetPrefs(),
        *IdentityManagerFactory::GetForProfile(profile_.get()),
        /*account_preview_data_service=*/nullptr,
        *ProfileMetricsServiceFactory::GetForProfile(profile_.get()),
        tab_stats_tracker, browser_collection);
  }

  std::unique_ptr<content::WebContents> CreateNavigatedWebContents(
      Profile* owner_profile,
      const GURL& url) {
    std::unique_ptr<content::WebContents> web_contents =
        content::WebContentsTester::CreateTestWebContents(owner_profile,
                                                          nullptr);
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents.get(), url);
    return web_contents;
  }

  signin::IdentityTestEnvironment* identity_test_env() {
    return identity_test_env_adaptor_->identity_test_env();
  }

  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  content::RenderViewHostTestEnabler render_view_host_test_enabler_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
};

TEST_F(GoogleWebAccountAlignmentServiceTest,
       RecordsVisibleTabTransitionsAndPrimaryMainFrameNavigation) {
  const GaiaId personal_gaia("gaia_personal");
  const GaiaId work_gaia("gaia_work");
  identity_test_env()->MakeAccountAvailable(
      "personal@gmail.com",
      {.primary_account_consent_level = signin::ConsentLevel::kSignin,
       .gaia_id = personal_gaia});
  identity_test_env()->SetCookieAccounts(
      {{"personal@gmail.com", personal_gaia}, {"work@example.com", work_gaia}});

  std::unique_ptr<GoogleWebAccountAlignmentService> service = CreateService();

  std::unique_ptr<content::WebContents> visibility_tab =
      CreateNavigatedWebContents(
          profile_.get(), GURL("https://mail.google.com/mail/u/0/#inbox"));
  // Hidden and occluded transitions must not record activity.
  visibility_tab->WasHidden();
  ASSERT_EQ(visibility_tab->GetVisibility(), content::Visibility::HIDDEN);
  service->OnTabVisibilityChanged(visibility_tab.get());
  visibility_tab->WasOccluded();
  ASSERT_EQ(visibility_tab->GetVisibility(), content::Visibility::OCCLUDED);
  service->OnTabVisibilityChanged(visibility_tab.get());
  EXPECT_EQ(
      service->recorder_for_testing().GetActiveDaysLast28Days(personal_gaia),
      0);

  // Becoming visible records activity.
  visibility_tab->WasShown();
  ASSERT_EQ(visibility_tab->GetVisibility(), content::Visibility::VISIBLE);
  service->OnTabVisibilityChanged(visibility_tab.get());

  EXPECT_EQ(
      service->recorder_for_testing().GetActiveDaysLast28Days(personal_gaia),
      1);
  EXPECT_EQ(service->recorder_for_testing().GetActiveDaysLast28Days(work_gaia),
            0);
  EXPECT_EQ(service->recorder_for_testing()
                .GetUnparameterizedNonSearchActiveDaysLast28Days(),
            0);

  // Hidden and occluded navigations must also be ignored.
  std::unique_ptr<content::WebContents> navigation_tab =
      CreateNavigatedWebContents(
          profile_.get(),
          GURL("https://calendar.google.com/calendar/?authuser=1"));
  navigation_tab->WasHidden();
  ASSERT_EQ(navigation_tab->GetVisibility(), content::Visibility::HIDDEN);
  service->OnPrimaryMainFrameNavigationCommitted(navigation_tab.get());
  EXPECT_EQ(service->recorder_for_testing().GetActiveDaysLast28Days(work_gaia),
            0);

  // Error pages must be ignored even when visible.
  std::unique_ptr<content::WebContents> error_tab =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  error_tab->WasShown();
  content::NavigationSimulator::NavigateAndFailFromBrowser(
      error_tab.get(), GURL("https://calendar.google.com/calendar/?authuser=1"),
      net::ERR_INTERNET_DISCONNECTED);
  service->OnPrimaryMainFrameNavigationCommitted(error_tab.get());
  service->OnTabVisibilityChanged(error_tab.get());
  EXPECT_EQ(service->recorder_for_testing().GetActiveDaysLast28Days(work_gaia),
            0);

  // Visible primary main-frame navigation records activity.
  navigation_tab->WasShown();
  ASSERT_EQ(navigation_tab->GetVisibility(), content::Visibility::VISIBLE);
  service->OnPrimaryMainFrameNavigationCommitted(navigation_tab.get());

  EXPECT_EQ(service->recorder_for_testing().GetActiveDaysLast28Days(work_gaia),
            1);

  std::unique_ptr<content::WebContents> unparameterized_tab =
      CreateNavigatedWebContents(
          profile_.get(), GURL("https://docs.google.com/document/d/abc/edit"));
  unparameterized_tab->WasShown();
  service->OnTabVisibilityChanged(unparameterized_tab.get());

  EXPECT_EQ(service->recorder_for_testing()
                .GetUnparameterizedNonSearchActiveDaysLast28Days(),
            1);
  service->Shutdown();
}

TEST_F(GoogleWebAccountAlignmentServiceTest,
       IgnoresEventsFromOtherProfilesAndNullWebContents) {
  const GaiaId personal_gaia("gaia_personal");
  identity_test_env()->MakeAccountAvailable(
      "personal@gmail.com",
      {.primary_account_consent_level = signin::ConsentLevel::kSignin,
       .gaia_id = personal_gaia});
  identity_test_env()->SetCookieAccounts(
      {{"personal@gmail.com", personal_gaia}});

  std::unique_ptr<TestingProfile> other_profile =
      TestingProfile::Builder().Build();
  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  std::unique_ptr<GoogleWebAccountAlignmentService> service = CreateService();

  service->OnTabVisibilityChanged(nullptr);
  service->OnPrimaryMainFrameNavigationCommitted(nullptr);

  std::unique_ptr<content::WebContents> other_profile_tab =
      CreateNavigatedWebContents(
          other_profile.get(), GURL("https://mail.google.com/mail/u/0/#inbox"));
  other_profile_tab->WasShown();
  service->OnTabVisibilityChanged(other_profile_tab.get());
  service->OnPrimaryMainFrameNavigationCommitted(other_profile_tab.get());

  std::unique_ptr<content::WebContents> otr_tab = CreateNavigatedWebContents(
      otr_profile, GURL("https://mail.google.com/mail/u/0/#inbox"));
  otr_tab->WasShown();
  service->OnTabVisibilityChanged(otr_tab.get());
  service->OnPrimaryMainFrameNavigationCommitted(otr_tab.get());

  EXPECT_EQ(
      service->recorder_for_testing().GetActiveDaysLast28Days(personal_gaia),
      0);
  EXPECT_EQ(service->recorder_for_testing()
                .GetUnparameterizedNonSearchActiveDaysLast28Days(),
            0);
  service->Shutdown();
}

TEST_F(GoogleWebAccountAlignmentServiceTest,
       FactoryReturnsNullWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      switches::kMeasureGoogleWebAccountAlignment);

  TestingProfile::Builder profile_builder;
  profile_builder.AddTestingFactory(
      GoogleWebAccountAlignmentServiceFactory::GetInstance(),
      GoogleWebAccountAlignmentServiceFactory::GetDefaultFactoryForTesting());
  std::unique_ptr<TestingProfile> regular_profile = profile_builder.Build();
  EXPECT_EQ(GoogleWebAccountAlignmentServiceFactory::GetForProfile(
                regular_profile.get()),
            nullptr);
}

TEST_F(GoogleWebAccountAlignmentServiceTest,
       FactoryReturnsServiceForRegularProfileAndNullForOtrByDefault) {
  TestingProfile::Builder profile_builder;
  profile_builder.AddTestingFactory(
      GoogleWebAccountAlignmentServiceFactory::GetInstance(),
      GoogleWebAccountAlignmentServiceFactory::GetDefaultFactoryForTesting());
  std::unique_ptr<TestingProfile> regular_profile = profile_builder.Build();
  EXPECT_NE(GoogleWebAccountAlignmentServiceFactory::GetForProfile(
                regular_profile.get()),
            nullptr);

  Profile* otr_profile =
      regular_profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  EXPECT_EQ(GoogleWebAccountAlignmentServiceFactory::GetForProfile(otr_profile),
            nullptr);
  EXPECT_EQ(GoogleWebAccountAlignmentServiceFactory::GetForProfile(nullptr),
            nullptr);
}

TEST_F(GoogleWebAccountAlignmentServiceTest,
       ShutdownUnregistersObserverFromTabStatsTracker) {
  const GaiaId personal_gaia("gaia_personal");
  const GaiaId work_gaia("gaia_work");
  identity_test_env()->MakeAccountAvailable(
      "personal@gmail.com",
      {.primary_account_consent_level = signin::ConsentLevel::kSignin,
       .gaia_id = personal_gaia});
  identity_test_env()->SetCookieAccounts(
      {{"personal@gmail.com", personal_gaia}, {"work@example.com", work_gaia}});

  base::test::ScopedPowerMonitorTestSource power_monitor_source;
  TestingPrefServiceSimple local_state;
  metrics::TabStatsTracker::RegisterPrefs(local_state.registry());
  TestTabStatsTracker tab_stats_tracker(&local_state);

  std::unique_ptr<GoogleWebAccountAlignmentService> service =
      CreateService(&tab_stats_tracker);

  std::unique_ptr<content::WebContents> tab =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  tab_stats_tracker.OnInitialOrInsertedTab(tab.get());

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab.get(), GURL("https://mail.google.com/mail/u/0/#inbox"));
  EXPECT_EQ(
      service->recorder_for_testing().GetActiveDaysLast28Days(personal_gaia),
      1);

  service->Shutdown();

  // Subsequent tab events from TabStatsTracker must be ignored.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab.get(), GURL("https://mail.google.com/mail/u/1/#inbox"));
  EXPECT_EQ(service->recorder_for_testing().GetActiveDaysLast28Days(work_gaia),
            0);

  // Destroying the service while TabStatsTracker is still alive and dispatching
  // further events must be safe with no dangling observer.
  service.reset();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab.get(), GURL("https://docs.google.com/document/d/after/edit"));
}

TEST_F(GoogleWebAccountAlignmentServiceTest,
       DailyEmissionSweepsVisibleTabsAcrossProfileBrowsersOnly) {
  const GaiaId personal_gaia("gaia_personal");
  const GaiaId work_gaia("gaia_work");
  identity_test_env()->MakeAccountAvailable(
      "personal@gmail.com",
      {.primary_account_consent_level = signin::ConsentLevel::kSignin,
       .gaia_id = personal_gaia});
  identity_test_env()->SetCookieAccounts(
      {{"personal@gmail.com", personal_gaia}, {"work@example.com", work_gaia}});

  ScopedMockBrowserWindow profile_browser(profile_.get());

  std::unique_ptr<content::WebContents> visible_tab =
      CreateNavigatedWebContents(
          profile_.get(), GURL("https://mail.google.com/mail/u/0/#inbox"));
  content::WebContents* visible_tab_ptr = visible_tab.get();
  profile_browser.tab_strip_model()->AppendWebContents(std::move(visible_tab),
                                                       /*foreground=*/true);
  visible_tab_ptr->WasShown();

  std::unique_ptr<content::WebContents> hidden_tab = CreateNavigatedWebContents(
      profile_.get(), GURL("https://calendar.google.com/calendar/?authuser=1"));
  content::WebContents* hidden_tab_ptr = hidden_tab.get();
  profile_browser.tab_strip_model()->AppendWebContents(std::move(hidden_tab),
                                                       /*foreground=*/false);
  hidden_tab_ptr->WasHidden();

  std::unique_ptr<content::WebContents> error_tab =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  content::NavigationSimulator::NavigateAndFailFromBrowser(
      error_tab.get(), GURL("https://calendar.google.com/calendar/?authuser=1"),
      net::ERR_INTERNET_DISCONNECTED);
  content::WebContents* error_tab_ptr = error_tab.get();
  profile_browser.tab_strip_model()->AppendWebContents(std::move(error_tab),
                                                       /*foreground=*/false);
  error_tab_ptr->WasShown();

  // Another profile's browser with a visible Google tab must not be swept.
  std::unique_ptr<TestingProfile> other_profile =
      TestingProfile::Builder().Build();
  ScopedMockBrowserWindow other_profile_browser(other_profile.get());
  std::unique_ptr<content::WebContents> other_profile_tab =
      CreateNavigatedWebContents(
          other_profile.get(),
          GURL("https://docs.google.com/document/d/other/edit"));
  content::WebContents* other_profile_tab_ptr = other_profile_tab.get();
  other_profile_browser.tab_strip_model()->AppendWebContents(
      std::move(other_profile_tab), /*foreground=*/true);
  other_profile_tab_ptr->WasShown();

  // Pre-seed the last-recorded timestamp so the daily timer fires after 1
  // second instead of requiring a 24-hour mock-time jump (which hits macOS 26
  // FastForwardBy timeouts; see crbug.com/434660312).
  profile_->GetPrefs()->SetTime(
      prefs::kGoogleWebAccountAlignmentLastRecordedTime,
      base::Time::Now() - base::Days(1) + base::Seconds(1));

  base::HistogramTester histogram_tester;
  std::unique_ptr<GoogleWebAccountAlignmentService> service = CreateService(
      /*tab_stats_tracker=*/nullptr,
      ProfileBrowserCollection::GetForProfile(profile_.get()));

  // Trigger the daily timer; the pre-emission sweep should record only the
  // visible non-error tab belonging to `profile_`.
  task_environment_.FastForwardBy(base::Seconds(1));

  histogram_tester.ExpectUniqueSample(
      "Signin.GoogleWebAccountAlignment.MostActiveAccount.Last28Days",
      signin::GoogleWebMostActiveAccount::kPrimaryAccount, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.GoogleWebAccountAlignment.ActiveDays.PrimaryAccount.Last28Days",
      1, 1);
  EXPECT_EQ(
      service->recorder_for_testing().GetActiveDaysLast28Days(personal_gaia),
      1);
  EXPECT_EQ(service->recorder_for_testing().GetActiveDaysLast28Days(work_gaia),
            0);
  EXPECT_EQ(service->recorder_for_testing()
                .GetUnparameterizedNonSearchActiveDaysLast28Days(),
            0);

  service->Shutdown();
}

}  // namespace
