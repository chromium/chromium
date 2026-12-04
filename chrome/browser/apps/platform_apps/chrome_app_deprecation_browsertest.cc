// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/chrome_app_deprecation.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/auto_reset.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/location.h"
#include "base/one_shot_event.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/apps/platform_apps/platform_app_launch.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_system.h"
#include "extensions/browser/lazy_background_task_queue.h"
#include "extensions/browser/lazy_context_id.h"
#include "extensions/browser/lazy_context_task_queue.h"
#include "extensions/browser/process_manager.h"
#include "extensions/common/api/runtime.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/extension_set.h"
#include "extensions/test/extension_test_message_listener.h"
#include "extensions/test/test_extension_dir.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace extensions {
namespace {

constexpr char kTestAppName[] = "Deprecated Chrome App Background Socket Test";

constexpr char kTestAppManifest[] = R"({
  "name": "Deprecated Chrome App Background Socket Test",
  "version": "1.0",
  "manifest_version": 2,
  "app": {
    "background": {
      "scripts": ["bg.js"]
    }
  },
  "sockets": {
    "tcpServer": {
      "listen": "*"
    }
  }
})";

constexpr char kTestAppBackgroundJs[] = R"(
function bindTcpServer(trigger) {
  chrome.sockets.tcpServer.create({}, (createInfo) => {
    if (chrome.runtime.lastError || !createInfo) {
      chrome.test.sendMessage(
          `${trigger}:create_failed:${chrome.runtime.lastError?.message}`);
      return;
    }
    chrome.sockets.tcpServer.listen(
        createInfo.socketId, '127.0.0.1', 0, (result) => {
          if (chrome.runtime.lastError || result < 0) {
            chrome.test.sendMessage(
                `${trigger}:listen_failed:${result}:${
                    chrome.runtime.lastError?.message}`);
            return;
          }
          chrome.sockets.tcpServer.getInfo(
              createInfo.socketId, (socketInfo) => {
                if (chrome.runtime.lastError || !socketInfo ||
                    !socketInfo.localPort) {
                  chrome.test.sendMessage(
                      `${trigger}:get_info_failed:${
                          chrome.runtime.lastError?.message}`);
                  return;
                }
                const port = socketInfo.localPort;
                chrome.sockets.tcpServer.close(createInfo.socketId, () => {
                  chrome.test.sendMessage(`${trigger}:listening:${port}`);
                });
              });
        });
  });
}

chrome.runtime.onInstalled.addListener(() => {
  bindTcpServer('installed');
});

chrome.runtime.onStartup.addListener(() => {
  bindTcpServer('startup');
});
)";

bool IsPreTest() {
  std::string_view test_name =
      ::testing::UnitTest::GetInstance()->current_test_info()->name();
  return test_name.starts_with("PRE_");
}

std::optional<int> ParseBoundPort(std::string_view message,
                                  std::string_view expected_prefix) {
  if (!message.starts_with(expected_prefix)) {
    return std::nullopt;
  }
  int port = 0;
  if (!base::StringToInt(message.substr(expected_prefix.size()), &port) ||
      port <= 0) {
    return std::nullopt;
  }
  return port;
}

void ExpectSocketListeningMessage(ExtensionTestMessageListener& listener,
                                  std::string_view expected_prefix) {
  ASSERT_TRUE(listener.WaitUntilSatisfied());
  EXPECT_TRUE(ParseBoundPort(listener.message(), expected_prefix).has_value())
      << "Unexpected message from app: " << listener.message();
}

class ChromeAppDeprecationBrowserTestBase : public ExtensionBrowserTest {
 public:
  ChromeAppDeprecationBrowserTestBase() = default;
  ~ChromeAppDeprecationBrowserTestBase() override = default;

  // Keep MV2 deprecation and deprecated Chrome App background page blocking
  // active to reflect real-world Win/Mac/Linux behavior.
  bool ShouldAllowMV2Extensions() override { return false; }
  bool ShouldAllowDeprecatedChromeAppBackgroundPages() override {
    return false;
  }

  void CreatedBrowserMainParts(
      content::BrowserMainParts* browser_main_parts) override {
    ExtensionBrowserTest::CreatedBrowserMainParts(browser_main_parts);
    // Attach before profile startup so chrome.runtime.onStartup messages from
    // the persisted Chrome App are captured during restart.
    if (ShouldAttachStartupListener()) {
      startup_listener_.emplace();
    }
  }

  void TearDownOnMainThread() override {
    startup_listener_.reset();
    ExtensionBrowserTest::TearDownOnMainThread();
  }

 protected:
  virtual bool ShouldAttachStartupListener() const { return !IsPreTest(); }

  const Extension* InstallTestApp() {
    TestExtensionDir test_dir;
    test_dir.WriteManifest(kTestAppManifest);
    test_dir.WriteFile(FILE_PATH_LITERAL("bg.js"), kTestAppBackgroundJs);
    return InstallExtensionWithPermissionsGranted(test_dir.UnpackedPath(), 1);
  }

  const Extension* FindEnabledExtensionByName(std::string_view name) {
    for (const auto& extension : extension_registry()->enabled_extensions()) {
      if (extension->name() == name) {
        return extension.get();
      }
    }
    return nullptr;
  }

  void ExpectLaunchBlockedAsDeprecated(const ExtensionId& app_id) {
    ui_test_utils::AllBrowserTabAddedWaiter tab_added_waiter;
    // Try both window and tab launch entry points (matching
    // StartupBrowserCreator): whichever matches the app's launch container
    // invokes OpenDeprecatedApplicationPrompt and blocks launch.
    EXPECT_FALSE(apps::OpenExtensionApplicationWindow(
        profile(), app_id, base::CommandLine(base::CommandLine::NO_PROGRAM),
        base::FilePath()));
    EXPECT_EQ(nullptr, apps::OpenExtensionApplicationTab(profile(), app_id));

    content::WebContents* web_contents = tab_added_waiter.Wait();
    ASSERT_TRUE(web_contents);
    EXPECT_TRUE(content::WaitForLoadStop(web_contents));
    EXPECT_EQ(GURL(chrome::kChromeUIAppsWithDeprecationDialogURL + app_id),
              web_contents->GetVisibleURL());
  }

  void ExpectPendingTaskRejectedWithoutLeaks(const Extension* app) {
    ProcessManager* process_manager = ProcessManager::Get(profile());
    base::RunLoop task_loop;
    bool callback_ran = false;
    std::unique_ptr<LazyContextTaskQueue::ContextInfo> received_context;
    LazyBackgroundTaskQueue::Get(profile())->AddPendingTask(
        LazyContextId::ForExtension(profile(), app),
        base::BindLambdaForTesting(
            [&](std::unique_ptr<LazyContextTaskQueue::ContextInfo>
                    context_info) {
              callback_ran = true;
              received_context = std::move(context_info);
              task_loop.Quit();
            }));
    task_loop.Run();

    EXPECT_TRUE(callback_ran);
    EXPECT_EQ(nullptr, received_context);
    EXPECT_EQ(nullptr,
              process_manager->GetBackgroundHostForExtension(app->id()));
    EXPECT_EQ(0, process_manager->GetLazyKeepaliveCount(app));
  }

  std::optional<ExtensionTestMessageListener> startup_listener_;
};

// Verifies legacy behavior with `kBlockDeprecatedChromeAppBackgroundPages`
// explicitly disabled so future field trial configs do not affect this test.
class ChromeAppDeprecationBrowserTest
    : public ChromeAppDeprecationBrowserTestBase {
 public:
  ChromeAppDeprecationBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(
        chrome_app_deprecation::kBlockDeprecatedChromeAppBackgroundPages);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Installs an MV2 platform_app on Win/Mac/Linux with real deprecation active
// (`g_enable_chrome_apps_for_testing == false`) and verifies that with
// `kBlockDeprecatedChromeAppBackgroundPages` disabled, the app stays enabled
// and binds a TCP listening socket from its background page while UI launch is
// blocked.
IN_PROC_BROWSER_TEST_F(ChromeAppDeprecationBrowserTest,
                       PRE_DeprecatedAppBackgroundPageBindsTcpServerOnStartup) {
  ASSERT_FALSE(testing::g_enable_chrome_apps_for_testing);

  ExtensionTestMessageListener install_listener;
  const Extension* app = InstallTestApp();
  ASSERT_TRUE(app);

  EXPECT_TRUE(app->is_platform_app());
  EXPECT_TRUE(extension_registry()->enabled_extensions().Contains(app->id()));
  EXPECT_TRUE(IsExtensionUnsupportedDeprecatedApp(profile(), app->id()));

  ExpectSocketListeningMessage(install_listener, "installed:listening:");
  ExpectLaunchBlockedAsDeprecated(app->id());
}

// Verifies that across browser restart with the feature flag disabled, the
// deprecated MV2 platform_app stays enabled, wakes via
// chrome.runtime.onStartup, and binds a TCP listening socket again while UI
// launch remains blocked.
IN_PROC_BROWSER_TEST_F(ChromeAppDeprecationBrowserTest,
                       DeprecatedAppBackgroundPageBindsTcpServerOnStartup) {
  ASSERT_FALSE(testing::g_enable_chrome_apps_for_testing);

  const Extension* app = FindEnabledExtensionByName(kTestAppName);
  ASSERT_TRUE(app);
  EXPECT_TRUE(app->is_platform_app());
  EXPECT_TRUE(extension_registry()->enabled_extensions().Contains(app->id()));
  EXPECT_TRUE(IsExtensionUnsupportedDeprecatedApp(profile(), app->id()));

  ASSERT_TRUE(startup_listener_.has_value());
  ExpectSocketListeningMessage(*startup_listener_, "startup:listening:");
  ExpectLaunchBlockedAsDeprecated(app->id());
}

// Simulates an existing installation across feature enablement: the deprecated
// MV2 platform_app was installed before the block took effect (persisting its
// lazy `runtime.onStartup` listener), then Chrome restarts with the default
// enabled `kBlockDeprecatedChromeAppBackgroundPages` state.
class ChromeAppDeprecationRolloutBrowserTest
    : public ChromeAppDeprecationBrowserTestBase {
 public:
  ChromeAppDeprecationRolloutBrowserTest() {
    if (IsPreTest()) {
      scoped_feature_list_.InitAndDisableFeature(
          chrome_app_deprecation::kBlockDeprecatedChromeAppBackgroundPages);
    }
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    ChromeAppDeprecationRolloutBrowserTest,
    PRE_PersistedDeprecatedAppCannotWakeOnStartupWhenBlocked) {
  ASSERT_FALSE(testing::g_enable_chrome_apps_for_testing);

  ExtensionTestMessageListener install_listener;
  const Extension* app = InstallTestApp();
  ASSERT_TRUE(app);

  ExpectSocketListeningMessage(install_listener, "installed:listening:");

  // Confirm the lazy runtime.onStartup listener was persisted before restart.
  EXPECT_TRUE(EventRouter::Get(profile())->ExtensionHasEventListener(
      app->id(), api::runtime::OnStartup::kEventName));
}

IN_PROC_BROWSER_TEST_F(ChromeAppDeprecationRolloutBrowserTest,
                       PersistedDeprecatedAppCannotWakeOnStartupWhenBlocked) {
  ASSERT_TRUE(base::FeatureList::IsEnabled(
      chrome_app_deprecation::kBlockDeprecatedChromeAppBackgroundPages));
  ASSERT_FALSE(testing::g_enable_chrome_apps_for_testing);

  base::RunLoop ready_loop;
  ExtensionSystem::Get(profile())->ready().Post(
      FROM_HERE, ready_loop.QuitWhenIdleClosure());
  ready_loop.Run();
  // Drain any asynchronously posted startup event dispatch tasks.
  base::RunLoop().RunUntilIdle();

  const Extension* app = FindEnabledExtensionByName(kTestAppName);
  ASSERT_TRUE(app);
  EXPECT_TRUE(app->is_platform_app());
  EXPECT_TRUE(IsExtensionUnsupportedDeprecatedApp(profile(), app->id()));

  // The persisted runtime.onStartup listener still exists, proving startup
  // dispatch attempted to wake the background page and was blocked.
  EXPECT_TRUE(EventRouter::Get(profile())->ExtensionHasEventListener(
      app->id(), api::runtime::OnStartup::kEventName));

  ProcessManager* process_manager = ProcessManager::Get(profile());
  EXPECT_EQ(nullptr, process_manager->GetBackgroundHostForExtension(app->id()));
  EXPECT_EQ(0, process_manager->GetLazyKeepaliveCount(app));

  ExpectPendingTaskRejectedWithoutLeaks(app);
  base::RunLoop().RunUntilIdle();
  ASSERT_TRUE(startup_listener_.has_value());
  EXPECT_FALSE(startup_listener_->was_satisfied());

  // Deprecation UI launch prompt and uninstall remain functional.
  ExpectLaunchBlockedAsDeprecated(app->id());
  ExtensionId app_id = app->id();
  UninstallExtension(app_id);
  EXPECT_EQ(nullptr, extension_registry()->GetInstalledExtension(app_id));
}

class ChromeAppDeprecationBlockBackgroundPagesBrowserTest
    : public ChromeAppDeprecationBrowserTestBase {
 public:
  ChromeAppDeprecationBlockBackgroundPagesBrowserTest() = default;

 protected:
  bool ShouldAttachStartupListener() const override { return false; }
};

// With `kBlockDeprecatedChromeAppBackgroundPages` enabled by default, a freshly
// installed deprecated MV2 platform_app stays installed so chrome://apps
// deprecation and uninstall flows continue working, but its background page is
// never created and cannot execute `chrome.sockets.tcpServer.listen`.
IN_PROC_BROWSER_TEST_F(ChromeAppDeprecationBlockBackgroundPagesBrowserTest,
                       FreshlyInstalledDeprecatedAppBackgroundPageIsBlocked) {
  ASSERT_TRUE(base::FeatureList::IsEnabled(
      chrome_app_deprecation::kBlockDeprecatedChromeAppBackgroundPages));
  ASSERT_FALSE(testing::g_enable_chrome_apps_for_testing);

  ExtensionTestMessageListener install_listener;
  const Extension* app = InstallTestApp();
  ASSERT_TRUE(app);

  // Pump asynchronously posted onInstalled dispatch tasks.
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(app->is_platform_app());
  EXPECT_TRUE(extension_registry()->enabled_extensions().Contains(app->id()));
  EXPECT_TRUE(IsExtensionUnsupportedDeprecatedApp(profile(), app->id()));

  ProcessManager* process_manager = ProcessManager::Get(profile());
  EXPECT_EQ(nullptr, process_manager->GetBackgroundHostForExtension(app->id()));
  EXPECT_EQ(0, process_manager->GetLazyKeepaliveCount(app));

  ExpectPendingTaskRejectedWithoutLeaks(app);
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(install_listener.was_satisfied());

  ExpectLaunchBlockedAsDeprecated(app->id());
}

// Ensures `g_enable_chrome_apps_for_testing` continues to bypass the background
// page block so `PlatformAppBrowserTest` suites keep working when the feature
// is enabled.
IN_PROC_BROWSER_TEST_F(
    ChromeAppDeprecationBlockBackgroundPagesBrowserTest,
    EnableChromeAppsForTestingAllowsBackgroundPageExecution) {
  base::AutoReset<bool> allow_chrome_apps(
      &testing::g_enable_chrome_apps_for_testing, true);

  ExtensionTestMessageListener install_listener;
  const Extension* app = InstallTestApp();
  ASSERT_TRUE(app);

  EXPECT_TRUE(app->is_platform_app());
  EXPECT_FALSE(IsExtensionUnsupportedDeprecatedApp(profile(), app->id()));
  ExpectSocketListeningMessage(install_listener, "installed:listening:");
}

}  // namespace
}  // namespace extensions
