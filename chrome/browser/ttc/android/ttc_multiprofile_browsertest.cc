// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>

#include "base/android/android_info.h"
#include "base/check_deref.h"
#include "base/command_line.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/android/flags/chrome_cached_flags.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ttc/core/session_controller_impl.h"
#include "chrome/browser/ttc/core/ttc_core_browser_test_base.h"
#include "chrome/browser/ttc/core/ttc_keyed_service.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/base_window.h"

namespace ttc {
namespace {

// TTC sessions while windows of two regular profiles are open.
class TtcMultiProfileBrowserTest : public TtcCoreBrowserTestBase {
 public:
  TtcMultiProfileBrowserTest() {
    feature_list_.InitAndEnableFeature(chrome::android::kAndroidMultiprofile);
  }

  void SetUp() override {
    // A second window needs Chrome's multi-instance support, which is only
    // available on Android S and later.
    if (base::android::android_info::sdk_int() <
        base::android::android_info::SDK_VERSION_S) {
      GTEST_SKIP() << "Multiple windows require Android S+";
    }
    // The Java side reads the feature as a cached flag, which doesn't follow
    // `feature_list_`. Without this, the second profile's window would open in
    // the last used profile.
    java_feature_.emplace(chrome::android::kAndroidMultiprofile, true);
    TtcCoreBrowserTestBase::SetUp();
  }

  void TearDown() override {
    TtcCoreBrowserTestBase::TearDown();
    java_feature_.reset();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    TtcCoreBrowserTestBase::SetUpCommandLine(command_line);
    // Opening a second window launches ChromeTabbedActivity, which would show
    // the first-run experience instead of a browser window.
    command_line->AppendSwitch("disable-fre");
  }

 protected:
  // Creates a second regular profile and opens a window for it. Returns the
  // window once its active tab has loaded, or null on failure.
  BrowserWindowInterface* OpenWindowInSecondProfile() {
    ProfileManager* profile_manager = g_browser_process->profile_manager();
    Profile& second_profile = profiles::testing::CreateProfileSync(
        profile_manager, profile_manager->GenerateNextProfileDirectoryPath());
    base::test::TestFuture<BrowserWindowInterface*> window_future;
    chrome_test_utils::CreateBrowserWindowForTesting(
        BrowserWindowCreateParams(second_profile, /*from_user_gesture=*/true),
        window_future.GetCallback());
    BrowserWindowInterface* window = window_future.Get();
    if (!window) {
      return nullptr;
    }
    tabs::TabInterface* tab = nullptr;
    if (!base::test::RunUntil([&]() {
          TabListInterface* tab_list = TabListInterface::From(window);
          tab = tab_list ? tab_list->GetActiveTab() : nullptr;
          return tab && tab->GetContents();
        })) {
      return nullptr;
    }
    return content::WaitForLoadStop(tab->GetContents()) ? window : nullptr;
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::optional<chrome::android::ScopedJavaDrivenFeatureForTesting>
      java_feature_;
};

// A profile's session ends when that profile's last window closes, even though
// a window of another profile is still visible. Microphone capture must not
// carry on for a profile that has no window left.
IN_PROC_BROWSER_TEST_F(TtcMultiProfileBrowserTest,
                       ClosingProfilesLastWindowEndsItsSession) {
  BrowserWindowInterface* second_window = OpenWindowInSecondProfile();
  ASSERT_TRUE(second_window);
  Profile* second_profile = second_window->GetProfile();
  ASSERT_NE(second_profile, profile());

  TtcKeyedService& second_service =
      CHECK_DEREF(TtcKeyedService::Get(second_profile));
  second_service.StartSession();
  ASSERT_TRUE(second_service.is_session_active());
  // The session follows the second profile's window.
  content::WebContents* second_contents =
      TabListInterface::From(second_window)->GetActiveTab()->GetContents();
  auto* controller =
      static_cast<SessionControllerImpl*>(second_service.session_controller());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller->GetVoiceFocusedWebContents() == second_contents;
  }));

  // The first profile's window stays open.
  second_window->GetWindow()->Close();
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !second_service.is_session_active(); }));
  // The first profile never had a session.
  EXPECT_FALSE(ttc_service().is_session_active());
}

// Only one session runs at a time. Starting one in a profile ends the session
// that another profile has.
IN_PROC_BROWSER_TEST_F(TtcMultiProfileBrowserTest,
                       StartingSessionEndsOtherProfilesSession) {
  BrowserWindowInterface* second_window = OpenWindowInSecondProfile();
  ASSERT_TRUE(second_window);
  ASSERT_NE(second_window->GetProfile(), profile());
  TtcKeyedService* second_service =
      TtcKeyedService::Get(second_window->GetProfile());
  ASSERT_TRUE(second_service);
  second_service->StartSession();
  ASSERT_TRUE(second_service->is_session_active());

  ttc_service().StartSession();
  EXPECT_FALSE(second_service->is_session_active());
  EXPECT_TRUE(ttc_service().is_session_active());

  // No session is left running for the test's teardown.
  ttc_service().EndSession();
}

}  // namespace
}  // namespace ttc
