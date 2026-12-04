// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/chrome_app_deprecation.h"

#include <optional>
#include <string>
#include <string_view>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/strings/string_number_conversions.h"
#include "chrome/browser/apps/platform_apps/platform_app_launch.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/extension_registry.h"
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

class ChromeAppDeprecationBrowserTest : public ExtensionBrowserTest {
 public:
  ChromeAppDeprecationBrowserTest() = default;
  ~ChromeAppDeprecationBrowserTest() override = default;

  // Keep MV2 deprecation active (no ScopedTestMV2Enabler) to reflect real-world
  // Win/Mac/Linux behavior where platform_apps remain exempted from MV2
  // disabling.
  bool ShouldAllowMV2Extensions() override { return false; }

  void CreatedBrowserMainParts(
      content::BrowserMainParts* browser_main_parts) override {
    ExtensionBrowserTest::CreatedBrowserMainParts(browser_main_parts);
    // Attach before profile startup so chrome.runtime.onStartup messages from
    // the persisted Chrome App are captured during restart.
    if (!IsPreTest()) {
      startup_listener_.emplace();
    }
  }

  void TearDownOnMainThread() override {
    startup_listener_.reset();
    ExtensionBrowserTest::TearDownOnMainThread();
  }

 protected:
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

  std::optional<ExtensionTestMessageListener> startup_listener_;
};

// Installs an MV2 platform_app on Win/Mac/Linux with real deprecation active
// (`g_enable_chrome_apps_for_testing == false`) and verifies that although UI
// launch is blocked as deprecated, the app stays enabled and binds a TCP
// listening socket from its background page.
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

// Verifies that across browser restart the deprecated MV2 platform_app stays
// enabled, wakes via chrome.runtime.onStartup, and binds a TCP listening socket
// again while UI launch remains blocked.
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

}  // namespace
}  // namespace extensions
