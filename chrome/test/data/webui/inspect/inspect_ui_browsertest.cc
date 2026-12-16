// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/devtools/features.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/url_constants.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/web_ui_mocha_browser_test.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/navigation_details.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/network/public/cpp/features.h"
#include "third_party/blink/public/common/features.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/test/base/android/android_ui_test_utils.h"
#else
// TODO(crbug.com/566012856, crbug.com/566012865): Enable ADB target tests on
// Android once DevToolsAndroidBridge is supported.
#include "chrome/browser/devtools/device/adb/adb_device_provider.h"
#include "chrome/browser/devtools/device/adb/mock_adb_server.h"
#include "chrome/browser/devtools/device/devtools_android_bridge.h"
#include "chrome/browser/devtools/devtools_ui_bindings.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"  // nogncheck
#include "chrome/test/base/ui_test_utils.h"          // nogncheck
#include "content/public/browser/devtools_agent_host.h"
#endif

using content::WebContents;

namespace {

const char kSharedWorkerTestPage[] = "/workers/workers_ui_shared_worker.html";

class InspectUITest : public WebUIMochaBrowserTest {
 public:
  InspectUITest() {
#if BUILDFLAG(IS_ANDROID)
    android_devtools_feature_list_.InitAndEnableFeature(
        features::kAndroidDevToolsInspect);
#endif
  }

  InspectUITest(const InspectUITest&) = delete;
  InspectUITest& operator=(const InspectUITest&) = delete;

  bool NavigateTo(const GURL& url) {
    return chrome_test_utils::NavigateToURL(
        chrome_test_utils::GetActiveWebContents(this), url);
  }

  testing::AssertionResult RunTestCase(const std::string& testCase) {
    return RunTestOnWebContents(
        chrome_test_utils::GetActiveWebContents(this),
        "inspect/inspect_ui_test.js",
        base::StringPrintf("runMochaTest('InspectUITest', '%s');",
                           testCase.c_str()),
        /* skip_test_loader= */ true);
  }

#if !BUILDFLAG(IS_ANDROID)
  content::WebContents* LaunchUIDevtools(content::WebUI* web_ui) {
    content::TestNavigationObserver new_tab_observer(nullptr);
    new_tab_observer.StartWatchingNewWebContents();

    // Fake clicking the "Inspect Native UI" button.
    web_ui->ProcessWebUIMessage(GURL(), "launch-ui-devtools",
                                base::ListValue());

    new_tab_observer.Wait();
    EXPECT_EQ(2, browser()->tab_strip_model()->count());

    return browser()->tab_strip_model()->GetActiveWebContents();
  }
#endif

#if BUILDFLAG(IS_ANDROID)
 private:
  base::test::ScopedFeatureList android_devtools_feature_list_;
#endif
};

IN_PROC_BROWSER_TEST_F(InspectUITest, InspectUIPage) {
  ASSERT_TRUE(NavigateTo(GURL(chrome::kChromeUIInspectURL)));
  ASSERT_TRUE(RunTestCase("InspectUIPage"));
}

IN_PROC_BROWSER_TEST_F(InspectUITest, SharedWorker) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL(kSharedWorkerTestPage);
  ASSERT_TRUE(NavigateTo(url));

#if BUILDFLAG(IS_ANDROID)
  android_ui_test_utils::OpenUrlInNewTab(
      chrome_test_utils::GetProfile(this),
      chrome_test_utils::GetActiveWebContents(this),
      GURL(chrome::kChromeUIInspectURL));
#else
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(chrome::kChromeUIInspectURL),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
#endif

  ASSERT_TRUE(RunTestCase("SharedWorker"));
}

#if !BUILDFLAG(IS_ANDROID)
// TODO(crbug.com/566012856, crbug.com/566012865): Enable on Android once
// DevToolsAndroidBridge is supported.
// Flaky due to failure to bind a hardcoded port. crbug.com/41226327
IN_PROC_BROWSER_TEST_F(InspectUITest, DISABLED_AndroidTargets) {
  DevToolsAndroidBridge* android_bridge =
      DevToolsAndroidBridge::Factory::GetForProfile(browser()->GetProfile());
  AndroidDeviceManager::DeviceProviders providers;
  providers.push_back(new AdbDeviceProvider());
  android_bridge->set_device_providers_for_test(providers);

  StartMockAdbServer(FlushWithSize);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           GURL(chrome::kChromeUIInspectURL)));

  ASSERT_TRUE(RunTestCase("AdbTargetsListed"));

  StopMockAdbServer();
}
#endif

IN_PROC_BROWSER_TEST_F(InspectUITest, ReloadCrash) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(NavigateTo(GURL(chrome::kChromeUIInspectURL)));
  ASSERT_TRUE(NavigateTo(GURL(chrome::kChromeUIInspectURL)));
}

#if !BUILDFLAG(IS_ANDROID)
// Disabled due to excessive flakiness. http://crbug.com/40826687
#if BUILDFLAG(IS_MAC)
#define MAYBE_LaunchUIDevtools DISABLED_LaunchUIDevtools
#else
#define MAYBE_LaunchUIDevtools LaunchUIDevtools
#endif
IN_PROC_BROWSER_TEST_F(InspectUITest, MAYBE_LaunchUIDevtools) {
  ASSERT_TRUE(embedded_test_server()->Start());
  TabStripModel* tab_strip_model = browser()->tab_strip_model();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           GURL(chrome::kChromeUIInspectURL)));
  content::WebContents* inspect_ui_contents =
      tab_strip_model->GetActiveWebContents();
  const int inspect_ui_tab_idx = tab_strip_model->active_index();

  content::WebContents* front_end_tab =
      LaunchUIDevtools(tab_strip_model->GetActiveWebContents()->GetWebUI());

  tab_strip_model->ActivateTabAt(inspect_ui_tab_idx);

  // Run an empty test, to load the mocha test file on the page.
  ASSERT_TRUE(RunTestCase("Empty"));
  // Ensure that "Inspect Native UI" button is disabled.
  ASSERT_TRUE(ExecJs(inspect_ui_contents->GetPrimaryMainFrame(),
                     "assertNativeUIButtonDisabled(true);"));

  // Navigate away from the front-end page.
  ASSERT_TRUE(NavigateToURL(front_end_tab,
                            embedded_test_server()->GetURL("/title1.html")));

  // Ensure that "Inspect Native UI" button is enabled.
  ASSERT_TRUE(ExecJs(inspect_ui_contents->GetPrimaryMainFrame(),
                     "assertNativeUIButtonDisabled(false);"));
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
class InspectUIDisabledOnAndroidTest : public PlatformBrowserTest {
 public:
  InspectUIDisabledOnAndroidTest() {
    scoped_feature_list_.InitAndDisableFeature(
        features::kAndroidDevToolsInspect);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(InspectUIDisabledOnAndroidTest,
                       DisabledWithoutFeatureFlag) {
  EXPECT_FALSE(chrome_test_utils::NavigateToURL(
      chrome_test_utils::GetActiveWebContents(this),
      GURL(chrome::kChromeUIInspectURL)));
}

IN_PROC_BROWSER_TEST_F(InspectUITest, RemoteDebuggingHiddenOnAndroid) {
  PrefService* local_state = g_browser_process->local_state();
  local_state->SetBoolean(prefs::kDevToolsRemoteDebuggingAllowed, true);
  local_state->SetBoolean(prefs::kDevToolsRemoteDebuggingEnabled, false);

  ASSERT_TRUE(NavigateTo(GURL(chrome::kChromeUIInspectURL)));
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  EXPECT_EQ(true, content::EvalJs(
                      web_contents,
                      "document.querySelector('#remote-debugging').hidden"));

  base::ListValue args;
  args.Append(true);
  web_contents->GetWebUI()->ProcessWebUIMessage(
      GURL(), "set-remote-debugging-enabled", std::move(args));
  EXPECT_FALSE(local_state->GetBoolean(prefs::kDevToolsRemoteDebuggingEnabled));
}
#endif  // BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID)
// TODO(crbug.com/566010658): Enable on Android once DevToolsServer is wired to
// remote debugging prefs.
class InspectUIRemoteDebuggingTest : public InspectUITest {
 public:
  InspectUIRemoteDebuggingTest() {
    scoped_feature_list_.InitAndEnableFeature(
        features::kDevToolsAcceptDebuggingConnections);
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(InspectUIRemoteDebuggingTest, RemoteDebugging) {
  PrefService* local_state = g_browser_process->local_state();

  // 1. Remote debugging not allowed.
  local_state->SetBoolean(prefs::kDevToolsRemoteDebuggingAllowed, false);
  local_state->SetBoolean(prefs::kDevToolsRemoteDebuggingEnabled, false);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           GURL(chrome::kChromeUIInspectURL)));
  EXPECT_TRUE(RunTestCase("RemoteDebuggingNotAllowed"));

  // 2. Remote debugging allowed, but disabled.
  local_state->SetBoolean(prefs::kDevToolsRemoteDebuggingAllowed, true);
  local_state->SetBoolean(prefs::kDevToolsRemoteDebuggingEnabled, false);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           GURL(chrome::kChromeUIInspectURL)));
  EXPECT_TRUE(RunTestCase("RemoteDebuggingAllowedAndDisabled"));

  // 3. Remote debugging allowed and enabled.
  local_state->SetBoolean(prefs::kDevToolsRemoteDebuggingAllowed, true);
  local_state->SetBoolean(prefs::kDevToolsRemoteDebuggingEnabled, true);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           GURL(chrome::kChromeUIInspectURL)));
  EXPECT_TRUE(RunTestCase("RemoteDebuggingAllowedAndEnabled"));
}

IN_PROC_BROWSER_TEST_F(InspectUIRemoteDebuggingTest,
                       RemoteDebuggingCheckboxUpdatesAddress) {
  PrefService* local_state = g_browser_process->local_state();
  local_state->SetBoolean(prefs::kDevToolsRemoteDebuggingAllowed, true);
  local_state->SetBoolean(prefs::kDevToolsRemoteDebuggingEnabled, false);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           GURL(chrome::kChromeUIInspectURL)));
  ASSERT_FALSE(local_state->GetBoolean(prefs::kDevToolsRemoteDebuggingEnabled));

  ASSERT_TRUE(RunTestCase("ClickRemoteDebuggingCheckboxAndCheckAddress"));

  // After the test, the checkbox has been clicked twice, so the state is back
  // to disabled.
  EXPECT_FALSE(local_state->GetBoolean(prefs::kDevToolsRemoteDebuggingEnabled));
}

IN_PROC_BROWSER_TEST_F(InspectUIRemoteDebuggingTest, DynamicPolicyChange) {
  PrefService* local_state = g_browser_process->local_state();

  // 1. Start with remote debugging allowed and enabled.
  local_state->SetBoolean(prefs::kDevToolsRemoteDebuggingAllowed, true);
  local_state->SetBoolean(prefs::kDevToolsRemoteDebuggingEnabled, true);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           GURL(chrome::kChromeUIInspectURL)));
  ASSERT_TRUE(RunTestCase("Empty"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  EXPECT_EQ(true,
            content::EvalJs(web_contents,
                            "assertRemoteDebuggingCheckbox(true, false);"));

  // 2. Dynamically change policy to disallowed without re-navigating.
  local_state->SetBoolean(prefs::kDevToolsRemoteDebuggingAllowed, false);
  EXPECT_EQ(true,
            content::EvalJs(web_contents,
                            "assertRemoteDebuggingCheckbox(false, true);"));
  EXPECT_FALSE(local_state->GetBoolean(prefs::kDevToolsRemoteDebuggingEnabled));

  // 3. Dynamically change policy back to allowed without re-navigating.
  // The UI should show AllowedAndDisabled because the enabled pref was cleared.
  local_state->SetBoolean(prefs::kDevToolsRemoteDebuggingAllowed, true);
  EXPECT_EQ(true,
            content::EvalJs(web_contents,
                            "assertRemoteDebuggingCheckbox(false, false);"));
}

using InspectTracesRecorderTest = InProcessBrowserTest;

IN_PROC_BROWSER_TEST_F(InspectTracesRecorderTest,
                       RemoteTracesRecorderViaDevToolsHost) {
  scoped_refptr<content::DevToolsAgentHost> browser_agent_host =
      content::DevToolsAgentHost::CreateForBrowser(
          nullptr, content::DevToolsAgentHost::CreateServerSocketCallback());

  WebContents* front_end = browser()->tab_strip_model()->GetActiveWebContents();
  auto bindings = std::make_unique<DevToolsUIBindings>(front_end);
  bindings->AttachTo(browser_agent_host);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           GURL("chrome://traces/recorder")));

  // Verify DevToolsHost was injected into chrome://traces/recorder.
  EXPECT_EQ(true,
            content::EvalJs(front_end, "window.DevToolsHost !== undefined"));

  // Start and stop a trace session over CDP and verify a non-empty trace is
  // received by onTraceComplete_.
  EXPECT_EQ(true, content::EvalJs(front_end, R"(
    (async () => {
      const app = document.querySelector('traces-app');
      const recorder = app.shadowRoot.querySelector('trace-recorder');
      const tracePromise = new Promise(resolve => {
        recorder.downloadData_ = (trace, uuid) => {
          if (!trace || !trace.sharedMemory || trace.sharedMemory.size <= 0 ||
              !uuid) {
            resolve(false);
            return;
          }
          const {result, buffer} = trace.sharedMemory.bufferHandle.mapBuffer(
              0, trace.sharedMemory.size);
          resolve(result === Mojo.RESULT_OK &&
                  buffer.byteLength === trace.sharedMemory.size);
        };
      });
      await recorder.onStartTracingClick_();
      if (recorder.tracingState !== 'Recording') {
        return false;
      }
      // Snapshot button should be disabled when connected to remote DevTools.
      if (recorder.isCloneEnabled()) {
        return false;
      }
      await recorder.onStopTracingClick_();
      return await tracePromise;
    })()
  )"));

  // Verify getTrackEventCategories populates categories via CDP
  // Tracing.getTrackEventDescriptor.
  EXPECT_EQ(true, content::EvalJs(front_end, R"(
    (async () => {
      const app = document.querySelector('traces-app');
      const recorder = app.shadowRoot.querySelector('trace-recorder');
      await recorder.loadEventCategories_();
      return recorder.trackEventCategories.length > 0;
    })()
  )"));
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace
