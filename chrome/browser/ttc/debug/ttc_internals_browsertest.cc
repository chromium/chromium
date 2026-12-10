// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <string_view>

#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/debug/ttc_debug_session.h"
#include "chrome/browser/ttc/debug/ttc_debug_tools_service.h"
#include "chrome/browser/ttc/debug/ttc_internals_ui.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/platform_browser_test.h"
#include "components/prefs/pref_service.h"
#include "components/ttc/app/public/debug_sink.h"
#include "components/webui/chrome_urls/pref_names.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom.h"
#include "url/gurl.h"

namespace ttc {
namespace {

// Waits until the JS expression `condition` is true on the page. There is no
// time limit here: the test launcher's timeout catches real hangs.
[[nodiscard]] testing::AssertionResult WaitForJsCondition(
    content::WebContents* contents,
    std::string_view condition) {
  const content::EvalJsResult result = content::EvalJs(
      contents, base::StrCat({"(async () => {\n"
                              "  while (!(",
                              condition,
                              ")) {\n"
                              "    await new Promise(r => setTimeout(r, 50));\n"
                              "  }\n"
                              "  return true;\n"
                              "})()"}));
  if (result == true) {
    return testing::AssertionSuccess();
  }
  return testing::AssertionFailure()
         << "Waiting for `" << condition << "` failed: " << result;
}

class TtcInternalsBrowserTestBase : public PlatformBrowserTest {
 protected:
  content::WebContents* web_contents() {
    return chrome_test_utils::GetActiveWebContents(this);
  }
  Profile* profile() { return chrome_test_utils::GetProfile(this); }

  void EnableInternalDebugPages() {
    g_browser_process->local_state()->SetBoolean(
        chrome_urls::kInternalOnlyUisEnabled, true);
  }

  // Whether the active tab shows the TTC internals page itself, rather than
  // e.g. Chrome's page for disabled internal debugging pages.
  bool ShowsTtcInternals() {
    return content::EvalJs(web_contents(),
                           "!!document.getElementById('transport-chip')")
        .ExtractBool();
  }
};

class TtcInternalsBrowserTest : public TtcInternalsBrowserTestBase {
 public:
  TtcInternalsBrowserTest() {
    feature_list_.InitWithFeatures({kTtc, kTtcDebugTools}, {});
  }

  void SetUpOnMainThread() override {
    TtcInternalsBrowserTestBase::SetUpOnMainThread();
    EnableInternalDebugPages();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(TtcInternalsBrowserTest, ShowsEmptyStateWithoutSession) {
  content::WebContentsConsoleObserver console(web_contents());
  console.SetFilter(base::BindRepeating(
      [](const content::WebContentsConsoleObserver::Message& message) {
        return message.log_level == blink::mojom::ConsoleMessageLevel::kError;
      }));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kTtcInternalsURL)));
  EXPECT_TRUE(ShowsTtcInternals());
  ASSERT_TRUE(WaitForJsCondition(
      web_contents(),
      "document.getElementById('transport-chip').textContent === "
      "'No session'"));
  EXPECT_EQ(content::EvalJs(web_contents(), R"((async () => {
    // Let the first render frame run.
    await new Promise(r => requestAnimationFrame(() => setTimeout(r, 0)));
    // `hidden` must actually hide, whatever the element's display style.
    const shown = id => {
      const node = document.getElementById(id);
      return !node.hidden && node.getClientRects().length > 0;
    };
    // There is nothing to export.
    const exportDisabled = document.getElementById('export-json').disabled;
    return [document.title, shown('empty-state'), shown('events-empty'),
            shown('copy-session-id'), exportDisabled].join(',');
  })())"),
            "TTC internals,true,true,false,true");
  EXPECT_TRUE(console.messages().empty()) << console.GetMessageAt(0u);
}

// A session that starts after the page opened replaces what the page shows.
IN_PROC_BROWSER_TEST_F(TtcInternalsBrowserTest, FollowsNewSessions) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kTtcInternalsURL)));
  TtcDebugToolsService* service = TtcDebugToolsService::Get(profile());
  TtcDebugSession* first = service->BeginSession(/*journal=*/nullptr);
  first->OnServerFrame(
      DebugSink::SessionStatus{.server_session_id = "srv-first"});
  ASSERT_TRUE(WaitForJsCondition(
      web_contents(),
      "document.getElementById('session-id').textContent.includes("
      "'srv-first')"));
  EXPECT_EQ(content::EvalJs(web_contents(),
                            "[document.getElementById('empty-state').hidden, "
                            "document.getElementById('copy-session-id').hidden]"
                            ".join()"),
            "true,false");
  // With a session there is something to export.
  EXPECT_EQ(content::EvalJs(web_contents(),
                            "document.getElementById('export-json').disabled"),
            false);

  // Ending it and starting another reaches the page through OnSessionChanged().
  service->EndSession(first);
  TtcDebugSession* second = service->BeginSession(/*journal=*/nullptr);
  second->OnServerFrame(
      DebugSink::SessionStatus{.server_session_id = "srv-second"});
  ASSERT_TRUE(WaitForJsCondition(
      web_contents(),
      "document.getElementById('session-id').textContent.includes("
      "'srv-second')"));
  EXPECT_EQ(
      content::EvalJs(web_contents(),
                      "document.getElementById('session-id').textContent"),
      "server session srv-second");
  service->EndSession(second);
}

// The Events list leaves out frequent events, can hide server frames, and
// highlights events that mean data was lost.
IN_PROC_BROWSER_TEST_F(TtcInternalsBrowserTest, ListsEvents) {
  TtcDebugToolsService* service = TtcDebugToolsService::Get(profile());
  TtcDebugSession* session = service->BeginSession(/*journal=*/nullptr);
  session->OnTransportStateChanged(true);
  session->OnMicLevel(0.1f);
  session->OnServerFrame(
      DebugSink::SessionStatus{.server_session_id = "srv-events"});
  session->OnFrameDropped();
  // Raises an error problem, whose event is labelled "error: <title>".
  session->OnError("boom");
  ASSERT_TRUE(std::ranges::any_of(
      session->events(), [](const TtcDebugSession::TimelineEvent& event) {
        return event.kind == TtcDebugSession::EventKind::kMicLevel;
      }));

  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kTtcInternalsURL)));
  ASSERT_TRUE(WaitForJsCondition(
      web_contents(), "document.querySelector('#events .error') !== null"));
  EXPECT_EQ(content::EvalJs(web_contents(), R"((() => {
    // Each line is "<time>  <kind> <label>".
    const lines = () => [...document.querySelectorAll('#events > div')];
    const kind = line => line.textContent.trim().split(/\s+/)[1];
    const kinds = () => lines().map(kind);
    const problems = [];
    if (kinds().includes('mic_level')) {
      problems.push('mic levels are listed');
    }
    if (!kinds().includes('server_frame')) {
      problems.push('server frames are not listed');
    }
    const dropped = lines().find(line => kind(line) === 'frame_dropped');
    if (!dropped) {
      problems.push('the dropped frame is not listed');
    } else if (!dropped.classList.contains('error')) {
      problems.push('the dropped frame is not highlighted');
    }
    const issue = lines().find(line => kind(line) === 'issue');
    if (!issue) {
      problems.push('the error problem is not listed');
    } else if (!issue.classList.contains('error')) {
      problems.push('the error problem is not highlighted');
    }
    if (lines().some(line => kind(line) === 'server_frame' &&
                             line.classList.contains('error'))) {
      problems.push('a server frame is highlighted');
    }
    const checkbox = document.getElementById('show-frames');
    checkbox.click();
    if (kinds().includes('server_frame')) {
      problems.push('server frames are listed while hidden');
    }
    if (!kinds().includes('frame_dropped')) {
      problems.push('hiding server frames hides other events');
    }
    checkbox.click();
    if (!kinds().includes('server_frame')) {
      problems.push('server frames are not listed again');
    }
    return problems.join('\n') || 'ok';
  })())"),
            "ok");
  service->EndSession(session);
}

class TtcInternalsDisabledDebugPagesBrowserTest
    : public TtcInternalsBrowserTestBase {
 public:
  TtcInternalsDisabledDebugPagesBrowserTest() {
    feature_list_.InitWithFeatures({kTtc, kTtcDebugTools}, {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Like every internal debugging page, chrome://ttc-internals needs internal
// debugging pages to be enabled in chrome://chrome-urls.
IN_PROC_BROWSER_TEST_F(TtcInternalsDisabledDebugPagesBrowserTest,
                       ShowsDisabledPage) {
  // Chrome shows its page for disabled internal debugging pages instead, but
  // keeps the URL.
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kTtcInternalsURL)));
  EXPECT_FALSE(ShowsTtcInternals());

  EnableInternalDebugPages();
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kTtcInternalsURL)));
  EXPECT_TRUE(ShowsTtcInternals());
}

class TtcInternalsFlagOffBrowserTest : public TtcInternalsBrowserTestBase {
 public:
  TtcInternalsFlagOffBrowserTest() {
    feature_list_.InitWithFeatures({kTtc}, {kTtcDebugTools});
  }

  void SetUpOnMainThread() override {
    TtcInternalsBrowserTestBase::SetUpOnMainThread();
    EnableInternalDebugPages();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(TtcInternalsFlagOffBrowserTest, PageDoesNotExist) {
  EXPECT_FALSE(TtcDebugToolsService::Get(profile()));
  // chrome:// URLs without a registered, enabled WebUI show an error page.
  EXPECT_FALSE(content::NavigateToURL(web_contents(), GURL(kTtcInternalsURL)));
  EXPECT_TRUE(web_contents()->GetPrimaryMainFrame()->IsErrorDocument());
}

}  // namespace
}  // namespace ttc
