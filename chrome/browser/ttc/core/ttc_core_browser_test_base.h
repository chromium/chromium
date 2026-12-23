// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_TTC_CORE_BROWSER_TEST_BASE_H_
#define CHROME_BROWSER_TTC_CORE_TTC_CORE_BROWSER_TEST_BASE_H_

#include <memory>
#include <string_view>
#include <utility>
#include <variant>

#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/ttc/core/test_utils.h"
#include "chrome/test/base/platform_browser_test.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/ttc/app/public/page_context_types.h"
#include "components/ttc/app/public/test_utils.h"
#include "components/ttc/app/public/tool_types.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

class GURL;
class Profile;
class TabListInterface;

namespace base {
class CommandLine;
}

namespace content {
class BrowserContext;
class RenderFrameHost;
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
  void TearDownOnMainThread() override;

  Profile* profile();
  content::WebContents* web_contents();
  tabs::TabInterface* active_tab();
  // The tab list of the window containing `active_tab()`.
  TabListInterface* tab_list();
  TtcKeyedService& ttc_service();

  // Opens `url` in a new tab in the current window, waits for it to load, and
  // makes it the active tab. Fails the test on error.
  void OpenForegroundTab(const GURL& url);

  // Expects the conversation to receive a `SharedPageContext` matching
  // `tab_matcher` and `apc_matcher`.
  template <typename TabMatcher, typename ApcMatcher>
  base::test::TestFuture<PageContextUpdate> ExpectSharedContext(
      TabMatcher tab_matcher,
      ApcMatcher apc_matcher) {
    base::test::TestFuture<PageContextUpdate> future;
    EXPECT_CALL(*conversation(),
                SendContextUpdate(SharedContextIs(std::move(tab_matcher),
                                                  std::move(apc_matcher))))
        .WillOnce(base::test::InvokeFuture(future));
    return future;
  }

  template <typename TabMatcher>
  base::test::TestFuture<PageContextUpdate> ExpectSharedContext(
      TabMatcher tab_matcher) {
    return ExpectSharedContext(std::move(tab_matcher), testing::_);
  }

  // Triggers a user speech turn on the session controller.
  void TriggerUserSpeech();

  // Ends the user speech turn on the session controller (`Speaker::kIdle`).
  void EndUserSpeech();

  // Triggers a user speech turn, waits for a `SharedPageContext` matching
  // `tab_matcher` and `apc_matcher`, clears mock expectations while keeping
  // `Speaker::kUser` active, and returns the extracted `AnnotatedPageContent`.
  template <typename TabMatcher, typename ApcMatcher>
  optimization_guide::proto::AnnotatedPageContent StartSpeakingExpectingContext(
      TabMatcher tab_matcher,
      ApcMatcher apc_matcher) {
    auto sent =
        ExpectSharedContext(std::move(tab_matcher), std::move(apc_matcher));
    TriggerUserSpeech();
    const bool received = sent.Wait();
    EXPECT_TRUE(received);
    EXPECT_TRUE(testing::Mock::VerifyAndClearExpectations(conversation()));
    return received ? std::move(std::get<SharedPageContext>(sent.Take()).apc)
                    : optimization_guide::proto::AnnotatedPageContent{};
  }

  template <typename TabMatcher>
  optimization_guide::proto::AnnotatedPageContent StartSpeakingExpectingContext(
      TabMatcher tab_matcher) {
    return StartSpeakingExpectingContext(std::move(tab_matcher), testing::_);
  }

  // Triggers a user speech turn, waits for a `SharedPageContext` matching
  // `tab_matcher` and `apc_matcher`, ends the user turn (`kIdle`), clears mock
  // expectations, and returns the extracted `AnnotatedPageContent`.
  template <typename TabMatcher, typename ApcMatcher>
  optimization_guide::proto::AnnotatedPageContent SpeakExpectingContext(
      TabMatcher tab_matcher,
      ApcMatcher apc_matcher) {
    optimization_guide::proto::AnnotatedPageContent apc =
        StartSpeakingExpectingContext(std::move(tab_matcher),
                                      std::move(apc_matcher));
    EndUserSpeech();
    return apc;
  }

  template <typename TabMatcher>
  optimization_guide::proto::AnnotatedPageContent SpeakExpectingContext(
      TabMatcher tab_matcher) {
    return SpeakExpectingContext(std::move(tab_matcher), testing::_);
  }

  // Triggers an actionable page context refresh for the active `web_contents()`
  // and waits for it to be sent to the conversation.
  void RefreshPageContext();

  // Returns the first tab in `tab_list()` whose `WebContents` differs from
  // `source_contents`, or nullptr if none exists.
  content::WebContents* FindNewTabContents(
      content::WebContents* source_contents);

  // Waits until a single background tab opens with `expected_url` while
  // `source_contents` remains active.
  void ExpectBackgroundTabOpened(content::WebContents* source_contents,
                                 int initial_tab_count,
                                 const GURL& expected_url);

  // Appends an `<iframe>` pointing to `url` inside `parent_frame`, waits for it
  // to load, and returns its newly added direct child `RenderFrameHost`.
  content::RenderFrameHost* AppendIframe(content::RenderFrameHost* parent_frame,
                                         const GURL& url,
                                         std::string_view id = "",
                                         std::string_view style = "");

  // The conversation belonging to the service's current session, or null if
  // there's no session or it has no conversation.
  MockConversation* conversation();

 private:
  static std::unique_ptr<Conversation> MakeMockConversation(
      SessionController& session_controller,
      std::unique_ptr<AudioController> audio_controller);

  base::test::ScopedFeatureList scoped_feature_list_;
  ScopedNullOutputVolumeMonitor null_volume_monitor_;
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_TTC_CORE_BROWSER_TEST_BASE_H_
