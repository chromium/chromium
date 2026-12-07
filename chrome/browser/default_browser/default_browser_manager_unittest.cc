// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/default_browser/default_browser_manager.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/statistics_recorder.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/default_browser/default_browser_changed_notification_handler.h"
#include "chrome/browser/default_browser/default_browser_controller.h"
#include "chrome/browser/default_browser/default_browser_features.h"
#include "chrome/browser/default_browser/default_browser_metrics.h"
#include "chrome/browser/default_browser/default_browser_setter.h"
#include "chrome/browser/default_browser/test_support/fake_default_browser_monitor.h"
#include "chrome/browser/default_browser/test_support/fake_default_browser_setter.h"
#include "chrome/browser/default_browser/test_support/fake_shell_delegate.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/notifications/notification_display_service_factory.h"
#include "chrome/browser/notifications/notification_display_service_tester.h"
#include "chrome/browser/notifications/notification_handler.h"
#include "chrome/browser/shell_integration.h"
#include "chrome/browser/ui/hats/hats_service.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/mock_hats_service.h"
#include "chrome/browser/ui/hats/survey_config.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/unowned_user_data/user_data_factory.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN)
#include "base/test/scoped_os_info_override_win.h"
#include "base/test/test_reg_util_win.h"
#include "base/win/registry.h"
#endif  // BUILDFLAG(IS_WIN)

namespace default_browser {

namespace {

#if BUILDFLAG(IS_WIN)
constexpr wchar_t kRegistryPath[] =
    L"Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\h"
    L"ttp\\UserChoice";
constexpr wchar_t kProgIdValue[] = L"ProgId";

void CreateDefaultBrowserKey(const std::wstring& prog_id) {
  base::win::RegKey key(HKEY_CURRENT_USER, kRegistryPath,
                        KEY_WRITE | KEY_CREATE_SUB_KEY);
  ASSERT_TRUE(key.Valid());
  ASSERT_EQ(key.WriteValue(kProgIdValue, prog_id.c_str()), ERROR_SUCCESS);
}
#endif  // BUILDFLAG(IS_WIN)

}  // namespace

class DefaultBrowserManagerTest : public testing::Test {
 protected:
  DefaultBrowserManagerTest()
      : task_environment_(
            content::BrowserTaskEnvironment::TimeSource::MOCK_TIME) {
    scoped_feature_list_.InitAndEnableFeature(
        kPerformDefaultBrowserCheckValidations);
  }

  ~DefaultBrowserManagerTest() override = default;

  void SetUp() override {
#if BUILDFLAG(IS_WIN)
    ASSERT_NO_FATAL_FAILURE(
        registry_override_manager_.OverrideRegistry(HKEY_CURRENT_USER));
    base::win::RegKey key;
    ASSERT_EQ(ERROR_SUCCESS,
              key.Create(HKEY_CURRENT_USER, kRegistryPath, KEY_WRITE));
#endif

    global_feature_override_ =
        GlobalFeatures::GetUserDataFactoryForTesting().AddOverrideForTesting(
            base::BindLambdaForTesting([&](BrowserProcess& browser_process) {
              auto fake_shell_delegate = std::make_unique<FakeShellDelegate>();
              fake_shell_delegate_ptr_ = fake_shell_delegate.get();
              auto fake_monitor = std::make_unique<FakeDefaultBrowserMonitor>();
              fake_monitor_ptr_ = fake_monitor.get();
              return std::make_unique<DefaultBrowserManager>(
                  TestingBrowserProcess::GetGlobal(),
                  std::move(fake_shell_delegate),
                  base::BindLambdaForTesting(
                      [&]() { return static_cast<Profile*>(profile_.get()); }),
                  std::move(fake_monitor),
                  base::BindLambdaForTesting(
                      [&](DefaultBrowserSetterType type) {
                        return setter_factory_.Run(type);
                      }));
            }));

    TestingBrowserProcess::GetGlobal()->SetUpGlobalFeaturesForTesting(
        /*profile_manager=*/false);

    profile_ = std::make_unique<TestingProfile>();
  }

  void TearDown() override {
    local_state().ClearPref(prefs::kDefaultBrowserDeclinedCount);
    profile_.reset();
    fake_shell_delegate_ptr_ = nullptr;
    fake_monitor_ptr_ = nullptr;
    TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();
  }

  DefaultBrowserManager& default_browser_manager() {
    return *DefaultBrowserManager::From(TestingBrowserProcess::GetGlobal());
  }

  // Accepts `entrypoint` with a `setter_type` setter that fails right away.
  void AcceptWithFailingSetter(DefaultBrowserEntrypointType entrypoint,
                               DefaultBrowserSetterType setter_type) {
    SetSetterFactory(base::BindRepeating([](DefaultBrowserSetterType type) {
      return std::unique_ptr<DefaultBrowserSetter>(
          std::make_unique<FakeDefaultBrowserSetter>(
              DefaultBrowserState::NOT_DEFAULT, type));
    }));
    DefaultBrowserController(default_browser_manager(), setter_type, entrypoint)
        .OnAccepted(base::DoNothing());
  }

  // Sets what the manager's setter factory returns.
  void SetSetterFactory(DefaultBrowserManager::SetterFactory setter_factory) {
    setter_factory_ = std::move(setter_factory);
  }

  FakeShellDelegate& shell_delegate() { return *fake_shell_delegate_ptr_; }

  FakeDefaultBrowserMonitor& fake_monitor() { return *fake_monitor_ptr_; }

  PrefService& local_state() {
    return *TestingBrowserProcess::GetGlobal()->local_state();
  }

  MockHatsService& SetUpMockHatsService() {
    return *static_cast<MockHatsService*>(
        HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
            profile_.get(), base::BindRepeating(&BuildMockHatsService)));
  }

  content::BrowserTaskEnvironment task_environment_;
  raw_ptr<FakeShellDelegate> fake_shell_delegate_ptr_;
  raw_ptr<FakeDefaultBrowserMonitor> fake_monitor_ptr_;
  std::unique_ptr<TestingProfile> profile_;
  DefaultBrowserManager::SetterFactory setter_factory_;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
#if BUILDFLAG(IS_WIN)
  base::test::ScopedOSInfoOverride win11_os_{
      base::test::ScopedOSInfoOverride::Type::kWin11Pro};
  registry_util::RegistryOverrideManager registry_override_manager_;
#endif

  ui::UserDataFactory::ScopedOverride global_feature_override_;
};

TEST_F(DefaultBrowserManagerTest, GetDefaultBrowserState) {
  base::test::TestFuture<DefaultBrowserState> future;
  shell_delegate().set_default_state(shell_integration::IS_DEFAULT);
  default_browser_manager().GetDefaultBrowserState(future.GetCallback());

  ASSERT_TRUE(future.Wait()) << "GetDefaultBrowserState should trigger the "
                                "callback after fetching default browser state";
  EXPECT_EQ(future.Get(), shell_integration::IS_DEFAULT);
}

TEST_F(DefaultBrowserManagerTest, TrackTimeAfterSetterFailureSuccess) {
  base::HistogramTester histogram_tester;
  shell_delegate().set_default_state(shell_integration::IS_DEFAULT);

  AcceptWithFailingSetter(DefaultBrowserEntrypointType::kSettingsPage,
                          DefaultBrowserSetterType::kShellIntegration);

  histogram_tester.ExpectUniqueSample(
      "DefaultBrowser.SettingsPage.ShellIntegration."
      "DefaultSetAfterSetterFailure",
      true, 1);
  histogram_tester.ExpectTotalCount(
      "DefaultBrowser.SettingsPage.ShellIntegration.TimeAfterSetterFailure", 1);
}

TEST_F(DefaultBrowserManagerTest, TrackTimeAfterSetterFailureSuperceded) {
  base::HistogramTester histogram_tester;
  shell_delegate().set_default_state(shell_integration::NOT_DEFAULT);

  AcceptWithFailingSetter(DefaultBrowserEntrypointType::kSettingsPage,
                          DefaultBrowserSetterType::kShellIntegration);

  task_environment_.FastForwardBy(base::Minutes(2));
  histogram_tester.ExpectTotalCount(
      "DefaultBrowser.SettingsPage.ShellIntegration."
      "DefaultSetAfterSetterFailure",
      0);

  // Start a new flow (superceding the first one).
  AcceptWithFailingSetter(DefaultBrowserEntrypointType::kSettingsPage,
                          DefaultBrowserSetterType::kShellIntegration);

  // The first flow should have recorded false now.
  histogram_tester.ExpectBucketCount(
      "DefaultBrowser.SettingsPage.ShellIntegration."
      "DefaultSetAfterSetterFailure",
      false, 1);
}

TEST_F(DefaultBrowserManagerTest, TrackTimeAfterSetterFailureChangeDetected) {
  base::HistogramTester histogram_tester;
  shell_delegate().set_default_state(shell_integration::NOT_DEFAULT);

  AcceptWithFailingSetter(DefaultBrowserEntrypointType::kSettingsPage,
                          DefaultBrowserSetterType::kShellIntegration);

  histogram_tester.ExpectTotalCount(
      "DefaultBrowser.SettingsPage.ShellIntegration."
      "DefaultSetAfterSetterFailure",
      0);

  // Change default state to IS_DEFAULT.
  shell_delegate().set_default_state(shell_integration::IS_DEFAULT);

  // Simulate monitor detecting change.
  fake_monitor().TriggerChange();

  histogram_tester.ExpectUniqueSample(
      "DefaultBrowser.SettingsPage.ShellIntegration."
      "DefaultSetAfterSetterFailure",
      true, 1);
  histogram_tester.ExpectTotalCount(
      "DefaultBrowser.SettingsPage.ShellIntegration.TimeAfterSetterFailure", 1);
}

TEST_F(DefaultBrowserManagerTest, TrackTimeAfterSetterFailureDestruction) {
  base::HistogramTester histogram_tester;
  shell_delegate().set_default_state(shell_integration::NOT_DEFAULT);

  AcceptWithFailingSetter(DefaultBrowserEntrypointType::kSettingsPage,
                          DefaultBrowserSetterType::kShellIntegration);

  histogram_tester.ExpectTotalCount(
      "DefaultBrowser.SettingsPage.ShellIntegration."
      "DefaultSetAfterSetterFailure",
      0);

  // Clear the raw_ptr and profile before the delegate/features are destroyed to
  // avoid dangling pointers.
  fake_shell_delegate_ptr_ = nullptr;
  fake_monitor_ptr_ = nullptr;
  profile_.reset();

  // Destroy DefaultBrowserManager by setting up new global features.
  TestingBrowserProcess::GetGlobal()->SetUpGlobalFeaturesForTesting(
      /*profile_manager=*/false);

  histogram_tester.ExpectUniqueSample(
      "DefaultBrowser.SettingsPage.ShellIntegration."
      "DefaultSetAfterSetterFailure",
      false, 1);
}

TEST_F(DefaultBrowserManagerTest, CreateControllerForSettingsPage) {
  auto controller = default_browser_manager().CreateControllerFor(
      DefaultBrowserEntrypointType::kSettingsPage);

  ASSERT_NE(controller, nullptr);
  EXPECT_EQ(controller->setter_type(),
            DefaultBrowserSetterType::kShellIntegration);
}

TEST_F(DefaultBrowserManagerTest, CreateControllerForStartupInfobar) {
  auto controller = default_browser_manager().CreateControllerFor(
      DefaultBrowserEntrypointType::kStartupInfobar);

  ASSERT_NE(controller, nullptr);
  EXPECT_EQ(controller->setter_type(),
            DefaultBrowserSetterType::kShellIntegration);
}

TEST_F(DefaultBrowserManagerTest, MaybeLaunchHatsSurveyPassesExpectedPsd) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kHappinessTrackingSurveysForDesktopDefaultBrowser);

  local_state().SetInteger(prefs::kDefaultBrowserDeclinedCount, 2);
  MockHatsService& mock_hats_service = SetUpMockHatsService();

  EXPECT_CALL(
      mock_hats_service,
      LaunchSurvey(testing::Eq(kHatsSurveyTriggerDefaultBrowser), testing::_,
                   testing::_, testing::IsEmpty(),
                   SurveyStringData{{"Prompt surface",
                                     "ModalDialogWithSettingsIllustration"},
                                    {"Setter type", "VisualGuide"},
                                    {"Dismiss count", "2"}},
                   testing::_, testing::_))
      .WillOnce(testing::Return(HatsService::LaunchError::kNone));

  AcceptWithFailingSetter(
      DefaultBrowserEntrypointType::kModalDialogWithSettingsIllustration,
      DefaultBrowserSetterType::kVisualGuide);
}

TEST_F(DefaultBrowserManagerTest, ControllerLaunchesHatsSurveyOnlyOnFailure) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kHappinessTrackingSurveysForDesktopDefaultBrowser);

  MockHatsService& mock_hats_service = SetUpMockHatsService();

  EXPECT_CALL(mock_hats_service, LaunchSurvey).Times(0);
  SetSetterFactory(base::BindRepeating([](DefaultBrowserSetterType) {
    return std::unique_ptr<DefaultBrowserSetter>(
        std::make_unique<FakeDefaultBrowserSetter>());
  }));
  DefaultBrowserController succeeding_controller(
      default_browser_manager(), DefaultBrowserSetterType::kShellIntegration,
      DefaultBrowserEntrypointType::
          kStickyModalDialogWithoutSettingsIllustration);
  succeeding_controller.OnAccepted(base::DoNothing());
  testing::Mock::VerifyAndClearExpectations(&mock_hats_service);

  SetSetterFactory(base::BindRepeating([](DefaultBrowserSetterType) {
    return std::unique_ptr<DefaultBrowserSetter>(
        std::make_unique<FakeDefaultBrowserSetter>(
            DefaultBrowserState::NOT_DEFAULT));
  }));
  for (DefaultBrowserEntrypointType entrypoint :
       {DefaultBrowserEntrypointType::kSettingsPage,
        DefaultBrowserEntrypointType::kStartupInfobar,
        DefaultBrowserEntrypointType::kChangeDetectedNotification,
        DefaultBrowserEntrypointType::kBubbleDialog,
        DefaultBrowserEntrypointType::kModalDialogWithSettingsIllustration,
        DefaultBrowserEntrypointType::kModalDialogWithoutSettingsIllustration,
        DefaultBrowserEntrypointType::
            kStickyModalDialogWithSettingsIllustration,
        DefaultBrowserEntrypointType::
            kStickyModalDialogWithoutSettingsIllustration,
        DefaultBrowserEntrypointType::kAppMenu,
        DefaultBrowserEntrypointType::kFirstRunDefaultBrowser,
        DefaultBrowserEntrypointType::kFirstRunFeatureShowcase,
        DefaultBrowserEntrypointType::kFirstRunWelcome}) {
    EXPECT_CALL(
        mock_hats_service,
        LaunchSurvey(testing::Eq(kHatsSurveyTriggerDefaultBrowser), testing::_,
                     testing::_, testing::IsEmpty(),
                     SurveyStringData{{"Prompt surface",
                                       UiEntrypointTypeToString(entrypoint)},
                                      {"Setter type", "ShellIntegration"},
                                      {"Dismiss count", "0"}},
                     testing::_, testing::_))
        .WillOnce(testing::Return(HatsService::LaunchError::kNone));

    DefaultBrowserController failing_controller(
        default_browser_manager(), DefaultBrowserSetterType::kShellIntegration,
        entrypoint);
    failing_controller.OnAccepted(base::DoNothing());
    testing::Mock::VerifyAndClearExpectations(&mock_hats_service);
  }
}

#if BUILDFLAG(IS_WIN)
constexpr std::string_view kHttpProgIdValidationHistogramName =
    "DefaultBrowser.HttpProgIdAssocValidationResult";

TEST_F(DefaultBrowserManagerTest,
       DefaultBrowserCheckTruePositiveWithHTTPAssoc) {
  shell_delegate().set_default_state(shell_integration::IS_DEFAULT);
  shell_delegate().set_http_assoc_prog_id(u"ChromeHTML");

  base::HistogramTester histogram_tester;
  default_browser_manager().GetDefaultBrowserState(base::DoNothing());
  histogram_tester.ExpectTotalCount(kHttpProgIdValidationHistogramName, 1);
  histogram_tester.ExpectBucketCount(kHttpProgIdValidationHistogramName, 0, 1);
}

TEST_F(DefaultBrowserManagerTest,
       DefaultBrowserCheckTrueNegativeWithHTTPAssoc) {
  shell_delegate().set_default_state(shell_integration::NOT_DEFAULT);
  shell_delegate().set_http_assoc_prog_id(u"NotChromeHTML");

  base::HistogramTester histogram_tester;
  default_browser_manager().GetDefaultBrowserState(base::DoNothing());
  histogram_tester.ExpectTotalCount(kHttpProgIdValidationHistogramName, 1);
  histogram_tester.ExpectBucketCount(kHttpProgIdValidationHistogramName, 1, 1);
}

TEST_F(DefaultBrowserManagerTest,
       DefaultBrowserCheckFalsePositiveWithHTTPAssoc) {
  shell_delegate().set_default_state(shell_integration::IS_DEFAULT);
  shell_delegate().set_http_assoc_prog_id(u"NotChromeHTML");

  base::HistogramTester histogram_tester;
  default_browser_manager().GetDefaultBrowserState(base::DoNothing());
  histogram_tester.ExpectTotalCount(kHttpProgIdValidationHistogramName, 1);
  histogram_tester.ExpectBucketCount(kHttpProgIdValidationHistogramName, 2, 1);
}

TEST_F(DefaultBrowserManagerTest,
       DefaultBrowserCheckFalseNegativeWithHTTPAssoc) {
  shell_delegate().set_default_state(shell_integration::NOT_DEFAULT);
  shell_delegate().set_http_assoc_prog_id(u"ChromeHTML");

  base::HistogramTester histogram_tester;
  default_browser_manager().GetDefaultBrowserState(base::DoNothing());
  histogram_tester.ExpectTotalCount(kHttpProgIdValidationHistogramName, 1);
  histogram_tester.ExpectBucketCount(kHttpProgIdValidationHistogramName, 3, 1);
}

TEST_F(DefaultBrowserManagerTest,
       DefaultBrowserCheckNotValidatedForNonDefinitiveResult) {
  shell_delegate().set_default_state(shell_integration::OTHER_MODE_IS_DEFAULT);
  shell_delegate().set_http_assoc_prog_id(u"ChromeHTML");

  base::HistogramTester histogram_tester;
  default_browser_manager().GetDefaultBrowserState(base::DoNothing());
  histogram_tester.ExpectTotalCount(kHttpProgIdValidationHistogramName, 0);
}

constexpr std::string_view kHttpProgIdRegistryValidationHistogramName =
    "DefaultBrowser.HttpProgIdRegistryValidationResult";

TEST_F(DefaultBrowserManagerTest, DefaultBrowserCheckTruePositiveWithRegistry) {
  shell_delegate().set_default_state(shell_integration::IS_DEFAULT);
  CreateDefaultBrowserKey(L"ChromeHTML");

  base::HistogramTester histogram_tester;
  base::StatisticsRecorder::HistogramWaiter waiter(
      kHttpProgIdRegistryValidationHistogramName);
  default_browser_manager().GetDefaultBrowserState(base::DoNothing());
  waiter.Wait();
  histogram_tester.ExpectTotalCount(kHttpProgIdRegistryValidationHistogramName,
                                    1);
  histogram_tester.ExpectBucketCount(kHttpProgIdRegistryValidationHistogramName,
                                     0, 1);
}

TEST_F(DefaultBrowserManagerTest, DefaultBrowserCheckTrueNegativeWithRegistry) {
  shell_delegate().set_default_state(shell_integration::NOT_DEFAULT);
  CreateDefaultBrowserKey(L"NotChromeHTML");

  base::HistogramTester histogram_tester;
  base::StatisticsRecorder::HistogramWaiter waiter(
      kHttpProgIdRegistryValidationHistogramName);
  default_browser_manager().GetDefaultBrowserState(base::DoNothing());
  waiter.Wait();
  histogram_tester.ExpectTotalCount(kHttpProgIdRegistryValidationHistogramName,
                                    1);
  histogram_tester.ExpectBucketCount(kHttpProgIdRegistryValidationHistogramName,
                                     1, 1);
}

TEST_F(DefaultBrowserManagerTest,
       DefaultBrowserCheckFalsePositiveWithRegistry) {
  shell_delegate().set_default_state(shell_integration::IS_DEFAULT);
  CreateDefaultBrowserKey(L"NotChromeHTML");

  base::HistogramTester histogram_tester;
  base::StatisticsRecorder::HistogramWaiter waiter(
      kHttpProgIdRegistryValidationHistogramName);
  default_browser_manager().GetDefaultBrowserState(base::DoNothing());
  waiter.Wait();
  histogram_tester.ExpectTotalCount(kHttpProgIdRegistryValidationHistogramName,
                                    1);
  histogram_tester.ExpectBucketCount(kHttpProgIdRegistryValidationHistogramName,
                                     2, 1);
}

TEST_F(DefaultBrowserManagerTest,
       DefaultBrowserCheckFalseNegativeWithRegistry) {
  shell_delegate().set_default_state(shell_integration::NOT_DEFAULT);
  CreateDefaultBrowserKey(L"ChromeHTML");

  base::HistogramTester histogram_tester;
  base::StatisticsRecorder::HistogramWaiter waiter(
      kHttpProgIdRegistryValidationHistogramName);
  default_browser_manager().GetDefaultBrowserState(base::DoNothing());
  waiter.Wait();
  histogram_tester.ExpectTotalCount(kHttpProgIdRegistryValidationHistogramName,
                                    1);
  histogram_tester.ExpectBucketCount(kHttpProgIdRegistryValidationHistogramName,
                                     3, 1);
}

#endif  // BUILDFLAG(IS_WIN)

TEST_F(DefaultBrowserManagerTest, ReplacedRunRecordsFailure) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kHappinessTrackingSurveysForDesktopDefaultBrowser);
  EXPECT_CALL(SetUpMockHatsService(), LaunchSurvey).Times(0);
  base::HistogramTester histogram_tester;
  std::vector<DefaultBrowserSetterType> requested_types;
  std::vector<base::WeakPtr<DeferredDefaultBrowserSetter>> setters;
  SetSetterFactory(
      base::BindLambdaForTesting([&](DefaultBrowserSetterType setter_type) {
        requested_types.push_back(setter_type);
        auto setter =
            std::make_unique<DeferredDefaultBrowserSetter>(setter_type);
        setters.push_back(setter->GetWeakPtr());
        return std::unique_ptr<DefaultBrowserSetter>(std::move(setter));
      }));
  DefaultBrowserController infobar(
      default_browser_manager(), DefaultBrowserSetterType::kVisualGuide,
      DefaultBrowserEntrypointType::kStartupInfobar);
  DefaultBrowserController settings(
      default_browser_manager(), DefaultBrowserSetterType::kShellIntegration,
      DefaultBrowserEntrypointType::kSettingsPage);
  base::test::TestFuture<DefaultBrowserState> first_future;
  base::test::TestFuture<DefaultBrowserState> second_future;

  infobar.OnAccepted(first_future.GetCallback());
  task_environment_.FastForwardBy(base::Seconds(10));
  settings.OnAccepted(second_future.GetCallback());

  // The first run counts as one failure, its callback is dropped, and it
  // doesn't start the failure tracker or a survey.
  EXPECT_THAT(
      requested_types,
      testing::ElementsAre(DefaultBrowserSetterType::kVisualGuide,
                           DefaultBrowserSetterType::kShellIntegration));
  ASSERT_EQ(setters.size(), 2u);
  EXPECT_FALSE(setters[0]);
  EXPECT_FALSE(first_future.IsReady());
  histogram_tester.ExpectUniqueSample(
      "DefaultBrowser.InfoBar.VisualGuide.OutcomeV2", false, 1);
  histogram_tester.ExpectUniqueSample("DefaultBrowser.VisualGuide.Result",
                                      false, 1);
  shell_delegate().set_default_state(shell_integration::IS_DEFAULT);
  fake_monitor().TriggerChange();
  histogram_tester.ExpectTotalCount(
      "DefaultBrowser.InfoBar.VisualGuide.DefaultSetAfterSetterFailure", 0);

  task_environment_.FastForwardBy(base::Seconds(3));
  setters[1]->Complete(DefaultBrowserState::IS_DEFAULT);

  // The finished setter is gone.
  EXPECT_FALSE(setters[1]);
  EXPECT_EQ(second_future.Get(), DefaultBrowserState::IS_DEFAULT);
  histogram_tester.ExpectUniqueSample(
      "DefaultBrowser.SettingsPage.ShellIntegration.OutcomeV2", true, 1);
  histogram_tester.ExpectUniqueSample("DefaultBrowser.ShellIntegration.Result",
                                      true, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "DefaultBrowser.ShellIntegration.SuccessDuration", base::Seconds(3), 1);
}

TEST_F(DefaultBrowserManagerTest, DestroyingManagerEndsRunWithoutReporting) {
  base::HistogramTester histogram_tester;
  base::WeakPtr<DeferredDefaultBrowserSetter> setter;
  SetSetterFactory(base::BindLambdaForTesting([&](DefaultBrowserSetterType) {
    auto new_setter = std::make_unique<DeferredDefaultBrowserSetter>();
    setter = new_setter->GetWeakPtr();
    return std::unique_ptr<DefaultBrowserSetter>(std::move(new_setter));
  }));
  base::test::TestFuture<DefaultBrowserState> future;
  DefaultBrowserController(default_browser_manager(),
                           DefaultBrowserSetterType::kShellIntegration,
                           DefaultBrowserEntrypointType::kSettingsPage)
      .OnAccepted(future.GetCallback());

  fake_shell_delegate_ptr_ = nullptr;
  fake_monitor_ptr_ = nullptr;
  TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();

  EXPECT_FALSE(setter);
  EXPECT_FALSE(future.IsReady());
  histogram_tester.ExpectTotalCount("DefaultBrowser.ShellIntegration.Result",
                                    0);
  histogram_tester.ExpectTotalCount(
      "DefaultBrowser.SettingsPage.ShellIntegration.OutcomeV2", 0);
}

// The notification handler belongs to a profile service, which outlives the
// manager at shutdown.
TEST_F(DefaultBrowserManagerTest,
       NotificationEventsAfterManagerIsGoneDoNothing) {
  base::HistogramTester histogram_tester;
  DefaultBrowserChangedNotificationHandler handler;
  NotificationHandler& notification_handler = handler;
  notification_handler.OnShow(/*profile=*/nullptr,
                              DefaultBrowserManager::kNotificationId);
  fake_shell_delegate_ptr_ = nullptr;
  fake_monitor_ptr_ = nullptr;
  TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();

  notification_handler.OnClose(/*profile=*/nullptr, GURL(),
                               DefaultBrowserManager::kNotificationId,
                               /*by_user=*/true, base::DoNothing());

  histogram_tester.ExpectTotalCount(
      "DefaultBrowser.ChangeDetectedNotification.ShellIntegration.Shown", 1);
  histogram_tester.ExpectTotalCount(
      "DefaultBrowser.ChangeDetectedNotification.ShellIntegration.Interaction",
      0);
}

TEST_F(DefaultBrowserManagerTest,
       NotificationClickWithUnexpectedActionIndexIsIgnored) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kDefaultBrowserSetterSelection);

  base::HistogramTester histogram_tester;
  NotificationDisplayServiceTester display_service_tester(profile_.get());
  int close_count = 0;
  display_service_tester.SetNotificationClosedClosure(
      base::BindLambdaForTesting([&]() { ++close_count; }));

  bool setter_called = false;
  SetSetterFactory(
      base::BindLambdaForTesting([&](DefaultBrowserSetterType type)
                                     -> std::unique_ptr<DefaultBrowserSetter> {
        setter_called = true;
        return std::make_unique<FakeDefaultBrowserSetter>(
            DefaultBrowserState::IS_DEFAULT, type);
      }));

  DefaultBrowserChangedNotificationHandler handler;
  NotificationHandler& notification_handler = handler;
  notification_handler.OnShow(profile_.get(),
                              DefaultBrowserManager::kNotificationId);

  for (int invalid_index : {-2, -1, 2}) {
    base::test::TestFuture<void> completed_future;
    notification_handler.OnClick(
        profile_.get(), GURL(), DefaultBrowserManager::kNotificationId,
        invalid_index, /*reply=*/std::nullopt, completed_future.GetCallback());
    EXPECT_TRUE(completed_future.IsReady());
  }

  EXPECT_FALSE(setter_called);
  EXPECT_EQ(close_count, 0);
  histogram_tester.ExpectTotalCount(
      "DefaultBrowser.ChangeDetectedNotification.ShellIntegration.Interaction",
      0);

  base::test::TestFuture<void> dismiss_future;
  notification_handler.OnClick(
      profile_.get(), GURL(), DefaultBrowserManager::kNotificationId,
      /*action_index=*/1, /*reply=*/std::nullopt, dismiss_future.GetCallback());

  EXPECT_TRUE(dismiss_future.IsReady());
  EXPECT_EQ(close_count, 1);
  histogram_tester.ExpectUniqueSample(
      "DefaultBrowser.ChangeDetectedNotification.ShellIntegration.Interaction",
      DefaultBrowserInteractionType::kDismissed, 1);
}

TEST_F(DefaultBrowserManagerTest,
       NotificationClickWithoutDisplayServiceDoesNotCrash) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kDefaultBrowserSetterSelection);

  base::HistogramTester histogram_tester;
  NotificationDisplayServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), base::NullCallback());

  DefaultBrowserChangedNotificationHandler handler;
  NotificationHandler& notification_handler = handler;
  notification_handler.OnShow(profile_.get(),
                              DefaultBrowserManager::kNotificationId);

  base::test::TestFuture<void> null_service_future;
  notification_handler.OnClick(profile_.get(), GURL(),
                               DefaultBrowserManager::kNotificationId,
                               /*action_index=*/1, /*reply=*/std::nullopt,
                               null_service_future.GetCallback());

  EXPECT_TRUE(null_service_future.IsReady());
  histogram_tester.ExpectUniqueSample(
      "DefaultBrowser.ChangeDetectedNotification.ShellIntegration.Interaction",
      DefaultBrowserInteractionType::kDismissed, 1);

  notification_handler.OnShow(/*profile=*/nullptr,
                              DefaultBrowserManager::kNotificationId);

  base::test::TestFuture<void> null_profile_future;
  notification_handler.OnClick(/*profile=*/nullptr, GURL(),
                               DefaultBrowserManager::kNotificationId,
                               /*action_index=*/1, /*reply=*/std::nullopt,
                               null_profile_future.GetCallback());

  EXPECT_TRUE(null_profile_future.IsReady());
  histogram_tester.ExpectUniqueSample(
      "DefaultBrowser.ChangeDetectedNotification.ShellIntegration.Interaction",
      DefaultBrowserInteractionType::kDismissed, 2);
}

}  // namespace default_browser
