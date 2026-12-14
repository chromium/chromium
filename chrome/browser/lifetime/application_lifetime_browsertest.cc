// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/lifetime/application_lifetime.h"

#include <algorithm>

#include "base/command_line.h"
#include "base/test/mock_callback.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/chrome_browser_main.h"
#include "chrome/browser/first_run/scoped_relaunch_chrome_browser_override.h"
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/prefs/testing_pref_service.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include <optional>
#include <string>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/json/json_reader.h"
#include "base/path_service.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/common/chrome_paths.h"
#include "components/prefs/pref_service.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN)
#include "components/app_launch_prefetch/app_launch_prefetch.h"
#endif

namespace {

// A gMock matcher that is satisfied when its argument is a command line
// containing a given switch.
MATCHER_P(HasSwitch, switch_name, "") {
  return arg.HasSwitch(switch_name);
}

// A gMock matcher that is satisfied when its argument is a command line
// containing a given argument.
MATCHER_P(HasArg, arg_name, "") {
  const auto& args = arg.GetArgs();
  return std::find(args.begin(), args.end(), arg_name) != args.end();
}

}  // namespace

// Test Fixture for testing chrome::AttemptRestart method.
//
// The SetupCommandLine method takes care of initiating the browser with the
// incognito or guest switch. This switch is accessed via GetParam() method and
// the switches are passed during the testcase declaration which invokes the
// same test once per switch.
//
// The SetUpInProcessBrowserTestFixture method, creates a mock callback which
// gets hooked when chrome tries to Relaunch the browser. The hooking is thanks
// to the upgrade_util::ScopedRelaunchChromeBrowserOverride. Our mock callback
// runs the MATCHER_P.
//
// It is template parameterized on the type of switches::kIncognito and
// switches::kGuest which is const char*
class AttemptRestartTest : public InProcessBrowserTest,
                           public testing::WithParamInterface<const char*> {
 protected:
  AttemptRestartTest() = default;

  // InProcessBrowserTest:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch(GetParam());
  }

  void SetUpInProcessBrowserTestFixture() override {
    // Expect a browser relaunch late in browser shutdown.
    EXPECT_CALL(mock_relaunch_callback_,
                Run(testing::Not(HasSwitch(GetParam()))));
  }

 private:
  base::MockCallback<upgrade_util::RelaunchChromeBrowserCallback>
      mock_relaunch_callback_;
  upgrade_util::ScopedRelaunchChromeBrowserOverride relaunch_chrome_override_{
      mock_relaunch_callback_.Get()};
};

INSTANTIATE_TEST_SUITE_P(,
                         AttemptRestartTest,
                         testing::Values(switches::kIncognito,
                                         switches::kGuest));

IN_PROC_BROWSER_TEST_P(AttemptRestartTest, AttemptRestartWithOTRProfiles) {
  // We will now attempt restart, prior to (crbug.com/41478995)
  // the new session after restart defaulted to the browser type
  // of the last session. Now, we will restart always to regular mode.
  chrome::AttemptRestart(chrome::RestartReason::kAboutRestartUrl);
}

// Ensures that a relaunch actually happens without interaction when a
// beforeunload handler is in place when RelaunchIgnoreUnloadHandlers is called.
class RelaunchIgnoreUnloadHandlersTest : public InProcessBrowserTest {
 protected:
  RelaunchIgnoreUnloadHandlersTest() = default;

  // InProcessBrowserTest:
  void SetUpInProcessBrowserTestFixture() override {
    // Expect a browser relaunch late in browser shutdown.
    EXPECT_CALL(mock_relaunch_callback_, Run(::testing::_));
  }

 private:
  base::MockCallback<upgrade_util::RelaunchChromeBrowserCallback>
      mock_relaunch_callback_;
  upgrade_util::ScopedRelaunchChromeBrowserOverride relaunch_chrome_override_{
      mock_relaunch_callback_.Get()};
};

IN_PROC_BROWSER_TEST_F(RelaunchIgnoreUnloadHandlersTest, Do) {
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));
  content::WebContents* tab =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(
      content::ExecJs(tab,
                      "window.addEventListener('beforeunload',"
                      "function(event) { event.returnValue = 'Foo'; });"));
  content::PrepContentsForBeforeUnloadTest(tab);
  ui_test_utils::BrowserDestroyedObserver observer(browser());
  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE, base::BindOnce(&chrome::RelaunchIgnoreUnloadHandlers,
                                chrome::RestartReason::kAboutRestartUrl));
  observer.Wait();
}

using ApplicationLifetimeTest = InProcessBrowserTest;

IN_PROC_BROWSER_TEST_F(ApplicationLifetimeTest, AttemptRestart) {
  ASSERT_TRUE(g_browser_process);

  PrefService* testing_pref_service = g_browser_process->local_state();
  EXPECT_FALSE(testing_pref_service->GetBoolean(prefs::kWasRestarted));
  chrome::AttemptRestart(chrome::RestartReason::kAboutRestartUrl);
  EXPECT_TRUE(testing_pref_service->GetBoolean(prefs::kWasRestarted));

  // Cancel the effects of us calling chrome::AttemptRestart. Otherwise
  // this test and tests ran after this one will fail.
  browser_shutdown::SetTryingToQuit(false);
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
class ApplicationLifetimePendingRestartReasonTest
    : public ApplicationLifetimeTest {
 public:
  ApplicationLifetimePendingRestartReasonTest() {
    feature_list_.InitAndEnableFeature(features::kRecordStartupRestartReason);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ApplicationLifetimePendingRestartReasonTest,
                       AttemptRestartOverwritesPendingReasonAndUserExitClears) {
  ASSERT_TRUE(g_browser_process);
  PrefService* local_state = g_browser_process->local_state();

  chrome::AttemptRestart(chrome::RestartReason::kMenuRelaunch);
  EXPECT_EQ(browser_shutdown::GetPendingRestartReasonForTesting(),
            chrome::RestartReason::kMenuRelaunch);
  EXPECT_FALSE(local_state->HasPrefPath(prefs::kPendingRestartReason));

  // A subsequent restart overwrites the in-memory pending reason and commits
  // the overwritten reason during shutdown.
  chrome::AttemptRestart(chrome::RestartReason::kConfigurationChanged);
  EXPECT_EQ(browser_shutdown::GetPendingRestartReasonForTesting(),
            chrome::RestartReason::kConfigurationChanged);
  EXPECT_FALSE(local_state->HasPrefPath(prefs::kPendingRestartReason));
  EXPECT_EQ(browser_shutdown::RecordShutdownInfoPrefs(),
            browser_shutdown::RestartMode::kRestartLastSession);
  EXPECT_TRUE(local_state->HasPrefPath(prefs::kPendingRestartReason));
  EXPECT_EQ(local_state->GetInteger(prefs::kPendingRestartReason),
            static_cast<int>(chrome::RestartReason::kConfigurationChanged));

  // Clear the committed pref from the first scenario before exercising user
  // exit, then re-arm a background restart and trigger a user exit.
  // `AttemptUserExit()` must clear restart preferences and the in-memory
  // pending reason before `RecordShutdownInfoPrefs()` runs.
  local_state->ClearPref(prefs::kPendingRestartReason);
  chrome::AttemptRestartWithMode(chrome::RelaunchMode::kBackground,
                                 chrome::RestartReason::kMenuRelaunch);
  chrome::AttemptUserExit();
  EXPECT_FALSE(local_state->GetBoolean(prefs::kWasRestarted));
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartLastSessionOnShutdown));
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartInBackgroundOnShutdown));
  EXPECT_EQ(browser_shutdown::GetPendingRestartReasonForTesting(),
            std::nullopt);
  EXPECT_EQ(browser_shutdown::RecordShutdownInfoPrefs(),
            browser_shutdown::RestartMode::kNoRestart);
  EXPECT_FALSE(local_state->HasPrefPath(prefs::kPendingRestartReason));

  browser_shutdown::SetTryingToQuit(false);
}

// Verifies end-to-end that `chrome::AttemptRestart()` persists
// `prefs::kPendingRestartReason` to Local State on disk during real browser
// shutdown (`ShutdownPreThreadsStop()`) before relaunching.
class AttemptRestartPendingReasonShutdownTest : public InProcessBrowserTest {
 protected:
  AttemptRestartPendingReasonShutdownTest() {
    feature_list_.InitAndEnableFeature(features::kRecordStartupRestartReason);
  }

  void SetUpInProcessBrowserTestFixture() override {
    EXPECT_CALL(mock_relaunch_callback_, Run(testing::_))
        .WillOnce([this](const base::CommandLine&) -> bool {
          base::ScopedAllowBlockingForTesting allow_blocking;
          std::string json;
          if (!base::ReadFileToString(
                  user_data_dir_.Append(chrome::kLocalStateFilename), &json)) {
            ADD_FAILURE() << "Failed to read Local State file";
            return false;
          }
          std::optional<base::DictValue> local_state_dict =
              base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
          if (!local_state_dict.has_value()) {
            ADD_FAILURE() << "Failed to parse Local State JSON";
            return false;
          }
          EXPECT_EQ(local_state_dict->FindIntByDottedPath(
                        prefs::kPendingRestartReason),
                    static_cast<int>(chrome::RestartReason::kMenuRelaunch));
          return true;
        });
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(base::PathService::Get(chrome::DIR_USER_DATA, &user_data_dir_));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  base::FilePath user_data_dir_;
  base::MockCallback<upgrade_util::RelaunchChromeBrowserCallback>
      mock_relaunch_callback_;
  upgrade_util::ScopedRelaunchChromeBrowserOverride relaunch_chrome_override_{
      mock_relaunch_callback_.Get()};
};

IN_PROC_BROWSER_TEST_F(AttemptRestartPendingReasonShutdownTest,
                       PersistsPendingRestartReasonToLocalStateOnShutdown) {
  chrome::AttemptRestart(chrome::RestartReason::kMenuRelaunch);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

// Ensures that a background restart launches with the background switch and
// the background prefetch argument.
class AttemptRestartInBackgroundTest : public InProcessBrowserTest {
 protected:
  AttemptRestartInBackgroundTest() = default;

  void SetUpInProcessBrowserTestFixture() override {
    // Expect a browser relaunch late in browser shutdown.
    testing::Matcher<const base::CommandLine&> matcher =
        HasSwitch(switches::kNoStartupWindow);
#if BUILDFLAG(IS_WIN)
    matcher = testing::AllOf(
        matcher, HasArg(app_launch_prefetch::GetPrefetchSwitch(
                     app_launch_prefetch::SubprocessType::kBrowserBackground)));
#endif
    EXPECT_CALL(mock_relaunch_callback_, Run(matcher));
  }

 private:
  base::MockCallback<upgrade_util::RelaunchChromeBrowserCallback>
      mock_relaunch_callback_;
  upgrade_util::ScopedRelaunchChromeBrowserOverride relaunch_chrome_override_{
      mock_relaunch_callback_.Get()};
};

IN_PROC_BROWSER_TEST_F(AttemptRestartInBackgroundTest,
                       AttemptRestartInBackground) {
  chrome::AttemptRestartWithMode(chrome::RelaunchMode::kBackground,
                                 chrome::RestartReason::kAboutRestartUrl);
}
