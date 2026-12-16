// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/lifetime/restart_classifier.h"

#include <memory>
#include <optional>

#include "base/metrics/histogram_base.h"
#include "base/metrics/histogram_samples.h"
#include "base/metrics/statistics_recorder.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/first_run/scoped_relaunch_chrome_browser_override.h"
#include "chrome/browser/lifetime/application_lifetime.h"
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/lifetime/termination_notification.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/javascript_dialogs/app_modal_dialog_controller.h"
#include "components/javascript_dialogs/app_modal_dialog_view.h"
#include "components/keep_alive_registry/keep_alive_registry.h"
#include "components/metrics/clean_exit_beacon.h"
#include "components/metrics/metrics_pref_names.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_launcher.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace browser_lifetime {
namespace {

void ExpectUniqueStartupRestartReason(StartupRestartReason expected) {
  base::HistogramBase* histogram =
      base::StatisticsRecorder::FindHistogram(kStartupRestartReasonHistogram);
  ASSERT_TRUE(histogram) << "Startup.RestartReason was not recorded";
  std::unique_ptr<base::HistogramSamples> samples =
      histogram->SnapshotSamples();
  EXPECT_EQ(samples->GetCount(static_cast<int>(expected)), 1);
  EXPECT_EQ(samples->TotalCount(), 1);
}

class RestartClassifierBrowserTest : public InProcessBrowserTest {
 protected:
  RestartClassifierBrowserTest() {
    feature_list_.InitAndEnableFeature(features::kRecordStartupRestartReason);
    // InProcessBrowserTest appends "about:blank" as a positional command-line
    // argument by default, which RestartClassifier treats as an external URL
    // launch (kNonStandardLaunch). Disable it on the non-PRE_ launch so it
    // reflects a normal user startup without positional URL args.
    if (!content::IsPreTest()) {
      set_open_about_blank_on_browser_launch(false);
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class RestartClassifierMenuRelaunchUpgradeTest
    : public RestartClassifierBrowserTest {
 public:
  void SetUpInProcessBrowserTestFixture() override {
    RestartClassifierBrowserTest::SetUpInProcessBrowserTestFixture();
    if (!content::IsPreTest()) {
      return;
    }
    mock_relaunch_callback_ = std::make_unique<::testing::StrictMock<
        base::MockCallback<upgrade_util::RelaunchChromeBrowserCallback>>>();
    EXPECT_CALL(*mock_relaunch_callback_, Run);
    relaunch_chrome_override_ =
        std::make_unique<upgrade_util::ScopedRelaunchChromeBrowserOverride>(
            mock_relaunch_callback_->Get());
  }

  void SetUpLocalStatePrefService(PrefService* local_state) override {
    RestartClassifierBrowserTest::SetUpLocalStatePrefService(local_state);
    if (content::IsPreTest()) {
      return;
    }

    const base::DictValue& raw_snapshot =
        local_state->GetDict(prefs::kShutdownSnapshot);
    ASSERT_FALSE(raw_snapshot.empty());
    browser_shutdown::ShutdownSnapshot snapshot =
        browser_shutdown::ShutdownSnapshotFromDict(raw_snapshot);
    EXPECT_EQ(snapshot.previous_version, chrome::kChromeVersion);
    EXPECT_FALSE(snapshot.clean_quit);

    // Simulate a version upgrade across the restart boundary.
    snapshot.previous_version = "1.0.0.0";
    local_state->SetDict(prefs::kShutdownSnapshot,
                         browser_shutdown::ShutdownSnapshotToDict(snapshot));
  }

 private:
  std::unique_ptr<::testing::StrictMock<
      base::MockCallback<upgrade_util::RelaunchChromeBrowserCallback>>>
      mock_relaunch_callback_;
  std::unique_ptr<upgrade_util::ScopedRelaunchChromeBrowserOverride>
      relaunch_chrome_override_;
};

IN_PROC_BROWSER_TEST_F(RestartClassifierMenuRelaunchUpgradeTest,
                       PRE_MenuRelaunchClassifiedAfterUpgrade) {
  chrome::AttemptRestart(chrome::RestartReason::kMenuRelaunch);
}

IN_PROC_BROWSER_TEST_F(RestartClassifierMenuRelaunchUpgradeTest,
                       MenuRelaunchClassifiedAfterUpgrade) {
  ExpectUniqueStartupRestartReason(StartupRestartReason::kMenuRelaunch);

  PrefService* local_state = g_browser_process->local_state();
  EXPECT_FALSE(local_state->HasPrefPath(prefs::kPendingRestartReason));
  EXPECT_FALSE(local_state->HasPrefPath(prefs::kShutdownSnapshot));
}

// macOS quit flows go through Cocoa `NSApplication` termination outside
// `InProcessBrowserTest`'s shutdown harness; macOS shutdown and abort paths are
// covered in `AppControllerTest` and `DesktopBrowserShutdownTest`.
#if !BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(RestartClassifierBrowserTest,
                       PRE_CloseAllBrowsersAndQuitIsUserQuit) {
  base::RunLoop exit_waiter;
  auto subscription =
      browser_shutdown::AddAppTerminatingCallback(exit_waiter.QuitClosure());
  chrome::CloseAllBrowsersAndQuit();
  exit_waiter.Run();
}

IN_PROC_BROWSER_TEST_F(RestartClassifierBrowserTest,
                       CloseAllBrowsersAndQuitIsUserQuit) {
  ExpectUniqueStartupRestartReason(StartupRestartReason::kUserQuit);
}
#endif  // !BUILDFLAG(IS_MAC)

// On macOS, closing the last browser window or tab keeps Chrome running with
// zero windows rather than quitting the browser process.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
IN_PROC_BROWSER_TEST_F(RestartClassifierBrowserTest,
                       PRE_LastWindowCloseIsUserQuit) {
  CloseBrowserSynchronously(browser());
}

IN_PROC_BROWSER_TEST_F(RestartClassifierBrowserTest,
                       LastWindowCloseIsUserQuit) {
  ExpectUniqueStartupRestartReason(StartupRestartReason::kUserQuit);
}

IN_PROC_BROWSER_TEST_F(
    RestartClassifierBrowserTest,
    PRE_BeforeUnloadCancelClearsSnapshotAndRecoversAfterIsRestarting) {
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));
  content::WebContents* tab =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::ExecJs(
      tab,
      "window.onbeforeunload = function(event) { event.returnValue = 'stay'; "
      "};"));
  content::PrepContentsForBeforeUnloadTest(tab);

  base::RunLoop cancel_loop;
  auto closing_subscription = chrome::AddClosingAllBrowsersCallback(
      base::BindLambdaForTesting([&cancel_loop](bool closing) {
        if (!closing) {
          cancel_loop.Quit();
        }
      }));

  chrome::AttemptRestart(chrome::RestartReason::kMenuRelaunch);

  javascript_dialogs::AppModalDialogController* dialog =
      ui_test_utils::WaitForAppModalDialog();
  ASSERT_NE(dialog->view(), nullptr);
  dialog->view()->CancelAppModalDialog();
  cancel_loop.Run();

  // KeepAliveRegistry::IsRestarting() remains true after abort, yet the
  // staged restart reason was cleared and no snapshot was written to disk.
  EXPECT_TRUE(KeepAliveRegistry::GetInstance()->IsRestarting());
  EXPECT_EQ(browser_shutdown::GetPendingRestartReasonForTesting(),
            std::nullopt);
  PrefService* local_state = g_browser_process->local_state();
  EXPECT_FALSE(local_state->HasPrefPath(prefs::kPendingRestartReason));
  EXPECT_FALSE(local_state->HasPrefPath(prefs::kShutdownSnapshot));

  // Remove the beforeunload handler and close the sole window cleanly; snapshot
  // recording must still succeed despite IsRestarting() remaining true.
  ASSERT_TRUE(content::ExecJs(tab, "window.onbeforeunload = null;"));
  CloseBrowserSynchronously(browser());
}

IN_PROC_BROWSER_TEST_F(
    RestartClassifierBrowserTest,
    BeforeUnloadCancelClearsSnapshotAndRecoversAfterIsRestarting) {
  ExpectUniqueStartupRestartReason(StartupRestartReason::kUserQuit);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)

class RestartClassifierCrashOverridesUpdateTest
    : public RestartClassifierBrowserTest {
 public:
  void SetUpLocalStatePrefService(PrefService* local_state) override {
    RestartClassifierBrowserTest::SetUpLocalStatePrefService(local_state);
    if (content::IsPreTest()) {
      return;
    }

    // Seed an unconsumed pending update restart tag and upgrade snapshot so
    // the post-crash launch exercises crash precedence over a valid upgrade.
    local_state->SetInteger(
        prefs::kPendingRestartReason,
        static_cast<int>(chrome::RestartReason::kMenuRelaunch));
    browser_shutdown::ShutdownSnapshot snapshot;
    snapshot.previous_version = "1.0.0.0";
    snapshot.clean_quit = false;
    local_state->SetDict(prefs::kShutdownSnapshot,
                         browser_shutdown::ShutdownSnapshotToDict(snapshot));
  }
};

IN_PROC_BROWSER_TEST_F(RestartClassifierCrashOverridesUpdateTest,
                       PRE_CrashOverridesPendingUpdateRestart) {
  // Simulate an unclean exit so the next launch sees a crash beacon.
  PrefService* local_state = g_browser_process->local_state();
  local_state->SetBoolean(metrics::prefs::kStabilityExitedCleanly, false);
  metrics::CleanExitBeacon::SkipCleanShutdownStepsForTesting();
}

IN_PROC_BROWSER_TEST_F(RestartClassifierCrashOverridesUpdateTest,
                       CrashOverridesPendingUpdateRestart) {
  ExpectUniqueStartupRestartReason(StartupRestartReason::kCrash);
  PrefService* local_state = g_browser_process->local_state();
  EXPECT_FALSE(local_state->HasPrefPath(prefs::kPendingRestartReason));
  EXPECT_FALSE(local_state->HasPrefPath(prefs::kShutdownSnapshot));
}

}  // namespace
}  // namespace browser_lifetime
