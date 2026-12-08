// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/constants/ash_features.h"
#include "ash/constants/ash_login_pref_names.h"
#include "ash/constants/ash_switches.h"
#include "base/check_deref.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_chromeos_version_info.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ash/login/oobe_screen.h"
#include "chrome/browser/ash/login/screens/hid_detection_screen.h"
#include "chrome/browser/ash/login/startup_utils.h"
#include "chrome/browser/ash/login/test/cryptohome_mixin.h"
#include "chrome/browser/ash/login/test/login_manager_mixin.h"
#include "chrome/browser/ash/login/test/oobe_base_test.h"
#include "chrome/browser/ash/login/test/oobe_screen_exit_waiter.h"
#include "chrome/browser/ash/login/test/oobe_screen_waiter.h"
#include "chrome/browser/ash/login/test/test_condition_waiter.h"
#include "chrome/browser/ash/login/test/user_policy_mixin.h"
#include "chrome/browser/ash/login/wizard_context.h"
#include "chrome/browser/ash/policy/enrollment/enrollment_requisition_manager.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/ui/ash/login/login_display_host.h"
#include "chrome/browser/ui/webui/ash/login/consolidated_consent_screen_handler.h"
#include "chrome/browser/ui/webui/ash/login/enrollment_screen_handler.h"
#include "chrome/browser/ui/webui/ash/login/gaia_screen_handler.h"
#include "chrome/browser/ui/webui/ash/login/marketing_opt_in_screen_handler.h"
#include "chrome/browser/ui/webui/ash/login/sync_consent_screen_handler.h"
#include "chromeos/ash/components/hid_detection/fake_hid_detection_manager.h"
#include "components/account_id/account_id.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_test.h"
#include "google_apis/gaia/gaia_id.h"

namespace ash {

class OobeTestApiTest : public OobeBaseTest {
 public:
  OobeTestApiTest() = default;
  ~OobeTestApiTest() override = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch(switches::kEnableOobeTestAPI);
    OobeBaseTest::SetUpCommandLine(command_line);
  }
};

IN_PROC_BROWSER_TEST_F(OobeTestApiTest, OobeAPI) {
  test::OobeJS().CreateWaiter("window.OobeAPI")->Wait();
  test::OobeJS()
      .CreateWaiter("OobeAPI.screens.WelcomeScreen.isVisible()")
      ->Wait();
  test::OobeJS().Evaluate("OobeAPI.screens.WelcomeScreen.clickNext()");
  test::OobeJS()
      .CreateWaiter("OobeAPI.screens.NetworkScreen.isVisible()")
      ->Wait();
  test::OobeJS().Evaluate("OobeAPI.screens.NetworkScreen.clickNext()");
}

class OobeTestApiTestChromebox : public OobeTestApiTest {
 public:
  OobeTestApiTestChromebox() = default;
  ~OobeTestApiTestChromebox() override = default;

  void CreatedBrowserMainParts(
      content::BrowserMainParts* browser_main_parts) override {
    OobeBaseTest::CreatedBrowserMainParts(browser_main_parts);

    auto fake_hid_detection_manager =
        std::make_unique<hid_detection::FakeHidDetectionManager>();
    fake_hid_detection_manager_ = fake_hid_detection_manager->GetWeakPtr();
    HIDDetectionScreen::OverrideHidDetectionManagerForTesting(
        std::move(fake_hid_detection_manager));
  }

 protected:
  base::test::ScopedChromeOSVersionInfo version_{"DEVICETYPE=CHROMEBASE",
                                                 base::Time::Now()};

  base::WeakPtr<hid_detection::FakeHidDetectionManager>
      fake_hid_detection_manager_;
};

IN_PROC_BROWSER_TEST_F(OobeTestApiTestChromebox, HIDDetectionScreen) {
  test::OobeJS().CreateWaiter("window.OobeAPI")->Wait();
  test::OobeJS()
      .CreateWaiter("OobeAPI.screens.HIDDetectionScreen.isVisible()")
      ->Wait();

  test::OobeJS().ExpectFalse(
      "OobeAPI.screens.HIDDetectionScreen.touchscreenDetected()");
  test::OobeJS().ExpectFalse(
      "OobeAPI.screens.HIDDetectionScreen.mouseDetected()");
  test::OobeJS().ExpectFalse(
      "OobeAPI.screens.HIDDetectionScreen.keyboardDetected()");
  test::OobeJS().ExpectFalse(
      "OobeAPI.screens.HIDDetectionScreen.canClickNext()");

  fake_hid_detection_manager_->SetHidStatusTouchscreenDetected(true);
  fake_hid_detection_manager_->SetHidStatusPointerMetadata(
      {hid_detection::HidDetectionManager::InputState::kConnectedViaUsb,
       "fake_mouse"});
  fake_hid_detection_manager_->SetHidStatusKeyboardMetadata(
      {hid_detection::HidDetectionManager::InputState::kConnectedViaUsb,
       "fake_keyboard"});

  test::OobeJS().ExpectTrue(
      "OobeAPI.screens.HIDDetectionScreen.touchscreenDetected()");
  test::OobeJS().ExpectTrue(
      "OobeAPI.screens.HIDDetectionScreen.mouseDetected()");
  test::OobeJS().ExpectTrue(
      "OobeAPI.screens.HIDDetectionScreen.keyboardDetected()");
  test::OobeJS().ExpectTrue(
      "OobeAPI.screens.HIDDetectionScreen.canClickNext()");

  test::OobeJS().Evaluate("OobeAPI.screens.HIDDetectionScreen.clickNext()");

  test::OobeJS()
      .CreateWaiter("OobeAPI.screens.WelcomeScreen.isVisible()")
      ->Wait();
}

class NoOobeTestApiTest : public OobeBaseTest {
 public:
  NoOobeTestApiTest() = default;
  ~NoOobeTestApiTest() override = default;
};

IN_PROC_BROWSER_TEST_F(NoOobeTestApiTest, NoOobeAPI) {
  test::OobeJS().ExpectFalse("window.OobeAPI");
}

class OobeTestApiRemoraRequisitionTest : public OobeTestApiTest {
 public:
  OobeTestApiRemoraRequisitionTest() = default;
  ~OobeTestApiRemoraRequisitionTest() override = default;

  void SetUpLocalStatePrefService(PrefService* local_state) override {
    OobeTestApiTest::SetUpLocalStatePrefService(local_state);
    policy::EnrollmentRequisitionManager::SetDeviceRequisition(
        *local_state, policy::EnrollmentRequisitionManager::kRemoraRequisition);
  }
};

class OobeTestApiLoginPinTest : public OobeTestApiTest {
 public:
  OobeTestApiLoginPinTest() { login_mixin_.AppendRegularUsers(1); }

 protected:
  CryptohomeMixin cryptohome_mixin_{&mixin_host_};
  LoginManagerMixin login_mixin_{&mixin_host_, {}, nullptr, &cryptohome_mixin_};
};

IN_PROC_BROWSER_TEST_F(OobeTestApiLoginPinTest, Success) {
  test::OobeJS().CreateWaiter("window.OobeAPI")->Wait();
  const std::string username =
      login_mixin_.users()[0].account_id.GetUserEmail();
  test::OobeJS().ExecuteAsync(base::StringPrintf(
      "OobeAPI.loginWithPin('%s', '123456')", username.c_str()));
  login_mixin_.WaitForActiveSession();
}

class OobeTestApiWizardControllerTest : public OobeTestApiTest {
 public:
  OobeTestApiWizardControllerTest() = default;

 protected:
  LoginManagerMixin login_mixin_{&mixin_host_};
};

IN_PROC_BROWSER_TEST_F(OobeTestApiWizardControllerTest, AdvanceToScreen) {
  // Make sure that OOBE is run as a "branded" build so sync screen won't be
  // skipped.
  LoginDisplayHost::default_host()->GetWizardContext()->is_branded_build = true;
  login_mixin_.LoginAsNewRegularUser();

  OobeScreenWaiter(ConsolidatedConsentScreenView::kScreenId).Wait();
  test::OobeJS().ExecuteAsync(
      base::StringPrintf("OobeAPI.advanceToScreen('%s')",
                         MarketingOptInScreenView::kScreenId.name));
  OobeScreenWaiter(MarketingOptInScreenView::kScreenId).Wait();
}

IN_PROC_BROWSER_TEST_F(OobeTestApiWizardControllerTest, SkipPostLoginScreens) {
  // Make sure that OOBE is run as a "branded" build so sync screen won't be
  // skipped.
  LoginDisplayHost::default_host()->GetWizardContext()->is_branded_build = true;
  login_mixin_.LoginAsNewRegularUser();

  OobeScreenWaiter(ConsolidatedConsentScreenView::kScreenId).Wait();

  test::OobeJS().ExecuteAsync("OobeAPI.skipPostLoginScreens()");
  login_mixin_.WaitForActiveSession();
}

IN_PROC_BROWSER_TEST_F(OobeTestApiTest,
                       AdvanceToEnrollmentMarksAutoEnrollmentCheckExited) {
  PrefService& local_state = CHECK_DEREF(g_browser_process->local_state());
  ASSERT_FALSE(StartupUtils::IsOobeCompleted(local_state));
  ASSERT_FALSE(local_state.GetBoolean(prefs::kAutoEnrollmentCheckExited));

  test::OobeJS().CreateWaiter("window.OobeAPI")->Wait();
  test::OobeJS().ExecuteAsync(base::StringPrintf(
      "OobeAPI.advanceToScreen('%s')", EnrollmentScreenView::kScreenId.name));
  OobeScreenWaiter(EnrollmentScreenView::kScreenId).Wait();

  EXPECT_TRUE(local_state.GetBoolean(prefs::kAutoEnrollmentCheckExited));
}

// The AI and Gemini intro screens answer for the user being onboarded, so the
// values OobeUI computed before anyone signed in do not survive that user
// signing in. Asking the screens again does.
class OobeTestApiShouldSkipTest : public OobeTestApiTest {
 public:
  OobeTestApiShouldSkipTest() {
    scoped_feature_list_.InitWithFeatures(
        {features::kFeatureManagementOobeAiIntro,
         features::kFeatureManagementOobeGeminiIntro},
        {});
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
  LoginManagerMixin login_mixin_{&mixin_host_};
  const LoginManagerMixin::TestUserInfo test_user_{
      AccountId::FromUserEmailGaiaId("user@example.com", GaiaId("1111"))};
  UserPolicyMixin user_policy_mixin_{&mixin_host_, test_user_.account_id};
};

IN_PROC_BROWSER_TEST_F(OobeTestApiShouldSkipTest, ManagedUser) {
  test::OobeJS().CreateWaiter("window.OobeAPI")->Wait();

  // Nobody has signed in, so the screens answer for no user and say they
  // would show.
  test::OobeJS().ExpectFalse(
      "OobeAPI.screens.AiIntroScreen.isShouldSkipReceived()");
  test::OobeJS().ExpectFalse("OobeAPI.screens.AiIntroScreen.shouldSkip()");
  test::OobeJS().ExpectFalse(
      "OobeAPI.screens.GeminiIntroScreen.isShouldSkipReceived()");
  test::OobeJS().ExpectFalse("OobeAPI.screens.GeminiIntroScreen.shouldSkip()");

  // Make sure that OOBE is run as a "branded" build, so that it is not torn
  // down after login with every post-login screen skipped.
  LoginDisplayHost::default_host()->GetWizardContext()->is_branded_build = true;

  // Mark user as managed. Both screens are skipped for a managed user.
  user_policy_mixin_.RequestPolicyUpdate();
  login_mixin_.LoginWithDefaultContext(test_user_);
  OobeScreenExitWaiter(GetFirstSigninScreen()).Wait();

  test::OobeJS().ExecuteAsync(
      "OobeAPI.screens.AiIntroScreen.requestShouldSkip()");
  test::OobeJS().ExecuteAsync(
      "OobeAPI.screens.GeminiIntroScreen.requestShouldSkip()");
  test::OobeJS()
      .CreateWaiter(
          "OobeAPI.screens.AiIntroScreen.isShouldSkipReceived() && "
          "OobeAPI.screens.GeminiIntroScreen.isShouldSkipReceived()")
      ->Wait();

  test::OobeJS().ExpectTrue("OobeAPI.screens.AiIntroScreen.shouldSkip()");
  test::OobeJS().ExpectTrue("OobeAPI.screens.GeminiIntroScreen.shouldSkip()");
}

}  // namespace ash
