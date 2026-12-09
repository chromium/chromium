// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_TTC_CORE_BROWSER_TEST_BASE_H_
#define CHROME_BROWSER_TTC_CORE_TTC_CORE_BROWSER_TEST_BASE_H_

#include <memory>

#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ttc/core/test_utils.h"
#include "chrome/test/base/platform_browser_test.h"
#include "components/ttc/app/public/tool_types.h"

class GURL;
class Profile;
class TabListInterface;

namespace base {
class CommandLine;
}

namespace content {
class BrowserContext;
class WebContents;
}  // namespace content

namespace tabs {
class TabInterface;
}

namespace ttc {

class AudioController;
class Conversation;
class MockConversation;
class SessionController;
class TtcKeyedService;

// Base class for Ttc core browser tests with common settings and setup.
// Installs a TtcKeyedService that creates MockConversations, so tests can set
// expectations on the conversation belonging to the current session.
class TtcCoreBrowserTestBase : public PlatformBrowserTest {
 public:
  TtcCoreBrowserTestBase();
  ~TtcCoreBrowserTestBase() override;

  // PlatformBrowserTest:
  void SetUpCommandLine(base::CommandLine* command_line) override;
  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override;
  void SetUpOnMainThread() override;

  Profile* profile();
  content::WebContents* web_contents();
  tabs::TabInterface* active_tab();
  // The tab list of the window containing `active_tab()`.
  TabListInterface* tab_list();
  TtcKeyedService& ttc_service();

  // Opens `url` in a new tab in the current window, waits for it to load, and
  // makes it the active tab. Fails the test on error.
  void OpenForegroundTab(const GURL& url);

  // The conversation belonging to the service's current session, or null if
  // there's no session or it has no conversation.
  MockConversation* conversation();

  // Passes `tool_request` to `session_controller` as a batch of one call.
  static void ProcessToolCall(SessionController* session_controller,
                              ToolRequest tool_request,
                              ToolResponseCallback callback);

 private:
  static std::unique_ptr<Conversation> MakeMockConversation(
      SessionController& session_controller,
      std::unique_ptr<AudioController> audio_controller);

  base::test::ScopedFeatureList scoped_feature_list_;
  ScopedNullOutputVolumeMonitor null_volume_monitor_;
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_TTC_CORE_BROWSER_TEST_BASE_H_
