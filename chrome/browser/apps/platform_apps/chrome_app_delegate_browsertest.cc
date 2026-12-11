// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/apps/chrome_app_delegate.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/types/optional_util.h"
#include "build/build_config.h"
#include "chrome/browser/external_protocol/external_protocol_handler.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/shell_integration.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "content/public/test/browser_test.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

constexpr char kAppOrigin[] =
    "chrome-extension://abcdefghijklmnopabcdefghijklmnop/";

class FakeDefaultSchemeClientWorker
    : public shell_integration::DefaultSchemeClientWorker {
 public:
  explicit FakeDefaultSchemeClientWorker(const GURL& url)
      : shell_integration::DefaultSchemeClientWorker(url) {}

 private:
  ~FakeDefaultSchemeClientWorker() override = default;

  shell_integration::DefaultWebClientState CheckIsDefaultImpl() override {
    return shell_integration::NOT_DEFAULT;
  }

  std::u16string GetDefaultClientNameImpl() override { return u"TestApp"; }

#if BUILDFLAG(IS_WIN)
  shell_integration::LocalOnlyAppProtocolState
  GetLocalOnlyAppProtocolStateImpl() override {
    return shell_integration::LocalOnlyAppProtocolState::kNotLocalOnly;
  }
#endif  // BUILDFLAG(IS_WIN)

  void SetAsDefaultImpl(base::OnceClosure on_finished_callback) override {
    std::move(on_finished_callback).Run();
  }
};

class RecordingExternalProtocolDelegate
    : public ExternalProtocolHandler::Delegate {
 public:
  explicit RecordingExternalProtocolDelegate(
      std::optional<url::Origin> initiating_origin)
      : initiating_origin_(std::move(initiating_origin)) {}

  void WaitForEventCount(int expected_count) {
    if (event_count_ >= expected_count) {
      return;
    }
    base::RunLoop run_loop;
    expected_event_count_ = expected_count;
    on_event_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  int blocked_count() const { return blocked_count_; }
  const std::vector<GURL>& prompted_urls() const { return prompted_urls_; }
  const std::vector<GURL>& launched_urls() const { return launched_urls_; }

  // ExternalProtocolHandler::Delegate:
  scoped_refptr<shell_integration::DefaultSchemeClientWorker> CreateShellWorker(
      const GURL& url) override {
    return base::MakeRefCounted<FakeDefaultSchemeClientWorker>(url);
  }

  ExternalProtocolHandler::BlockState GetBlockState(const std::string& scheme,
                                                    Profile* profile) override {
    return ExternalProtocolHandler::GetBlockState(
        scheme, base::OptionalToPtr(initiating_origin_), profile);
  }

  void BlockRequest() override {
    ++blocked_count_;
    NotifyEvent();
  }

  void RunExternalProtocolDialog(
      const GURL& url,
      content::WebContents* web_contents,
      ui::PageTransition page_transition,
      bool has_user_gesture,
      const std::optional<url::Origin>& initiating_origin,
      const std::u16string& program_name) override {
    prompted_urls_.push_back(url);
    NotifyEvent();
  }

  void LaunchUrlWithoutSecurityCheck(
      const GURL& url,
      content::WebContents* web_contents) override {
    launched_urls_.push_back(url);
    NotifyEvent();
  }

  void FinishedProcessingCheck() override {}

 private:
  void NotifyEvent() {
    ++event_count_;
    if (on_event_ && event_count_ >= expected_event_count_) {
      std::move(on_event_).Run();
    }
  }

  std::optional<url::Origin> initiating_origin_;
  int event_count_ = 0;
  int expected_event_count_ = 0;
  int blocked_count_ = 0;
  std::vector<GURL> prompted_urls_;
  std::vector<GURL> launched_urls_;
  base::OnceClosure on_event_;
};

content::OpenURLParams MakeOpenURLParams(const GURL& url) {
  content::OpenURLParams params(
      url, content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_LINK, /*is_renderer_initiated=*/true);
  params.initiator_origin = url::Origin::Create(GURL(kAppOrigin));
  params.user_gesture = true;
  return params;
}

class ChromeAppDelegateBrowserTest : public InProcessBrowserTest {
 protected:
  void OpenUrlAfterCheck(const GURL& url,
                         shell_integration::DefaultWebClientState state,
                         std::vector<GURL>& external_urls) {
    std::unique_ptr<content::WebContents> source = content::WebContents::Create(
        content::WebContents::CreateParams(browser()->GetProfile()));
    ChromeAppDelegate::OpenURLAfterCheckIsDefaultBrowserForTesting(
        std::move(source), MakeOpenURLParams(url), state,
        base::BindOnce(
            [](std::vector<GURL>& out, const GURL& external_url) {
              out.push_back(external_url);
            },
            std::ref(external_urls)));
  }
};

IN_PROC_BROWSER_TEST_F(ChromeAppDelegateBrowserTest,
                       NotDefaultOpensEscapedHttpAndHttpsExternally) {
  std::vector<GURL> external_urls;
  const int initial_tab_count = browser()->GetTabStripModel()->count();

  OpenUrlAfterCheck(GURL("https://example.com/path?q=a|b#frag"),
                    shell_integration::NOT_DEFAULT, external_urls);
  OpenUrlAfterCheck(GURL("http://example.com/index.html"),
                    shell_integration::UNKNOWN_DEFAULT, external_urls);
  OpenUrlAfterCheck(GURL("https://example.org/"),
                    shell_integration::OTHER_MODE_IS_DEFAULT, external_urls);

  EXPECT_THAT(external_urls,
              ElementsAre(GURL("https://example.com/path?q=a%7Cb#frag"),
                          GURL("http://example.com/index.html"),
                          GURL("https://example.org/")));
  EXPECT_EQ(initial_tab_count, browser()->GetTabStripModel()->count());
}

IN_PROC_BROWSER_TEST_F(ChromeAppDelegateBrowserTest,
                       IsDefaultOpensHttpAndHttpsInternally) {
  std::vector<GURL> external_urls;
  const int initial_tab_count = browser()->GetTabStripModel()->count();

  OpenUrlAfterCheck(GURL("https://example.com/"), shell_integration::IS_DEFAULT,
                    external_urls);
  OpenUrlAfterCheck(GURL("http://example.com/"), shell_integration::IS_DEFAULT,
                    external_urls);

  EXPECT_THAT(external_urls, IsEmpty());
  EXPECT_EQ(initial_tab_count + 2, browser()->GetTabStripModel()->count());
}

IN_PROC_BROWSER_TEST_F(ChromeAppDelegateBrowserTest,
                       NotDefaultBlocksDeniedSchemesViaExternalProtocol) {
  RecordingExternalProtocolDelegate delegate(
      url::Origin::Create(GURL(kAppOrigin)));
  ExternalProtocolHandler::SetDelegateForTesting(&delegate);
  base::ScopedClosureRunner reset_delegate(
      base::BindOnce(&ExternalProtocolHandler::SetDelegateForTesting, nullptr));

  std::vector<GURL> external_urls;
  int expected_events = 0;
  for (const char* raw_url :
       {"shell:AppsFolder", "vbscript:x", "nntp://example.com/news"}) {
    ExternalProtocolHandler::PermitLaunchUrl();
    OpenUrlAfterCheck(GURL(raw_url), shell_integration::NOT_DEFAULT,
                      external_urls);
    delegate.WaitForEventCount(++expected_events);
  }

  EXPECT_THAT(external_urls, IsEmpty());
  EXPECT_EQ(3, delegate.blocked_count());
  EXPECT_THAT(delegate.prompted_urls(), IsEmpty());
  EXPECT_THAT(delegate.launched_urls(), IsEmpty());
}

IN_PROC_BROWSER_TEST_F(ChromeAppDelegateBrowserTest,
                       NotDefaultRoutesUnknownAndAllowedSchemesViaHandler) {
  const url::Origin app_origin = url::Origin::Create(GURL(kAppOrigin));
  ASSERT_TRUE(ExternalProtocolHandler::MayRememberAllowDecisionsForThisOrigin(
      &app_origin));
  RecordingExternalProtocolDelegate delegate(app_origin);
  ExternalProtocolHandler::SetDelegateForTesting(&delegate);
  base::ScopedClosureRunner reset_delegate(
      base::BindOnce(&ExternalProtocolHandler::SetDelegateForTesting, nullptr));

  std::vector<GURL> external_urls;

  // Unknown external schemes must go through `ExternalProtocolHandler` and
  // prompt rather than calling `platform_util::OpenExternal()` directly.
  ExternalProtocolHandler::PermitLaunchUrl();
  const GURL unknown_url("custom-proto://example/action");
  OpenUrlAfterCheck(unknown_url, shell_integration::NOT_DEFAULT, external_urls);
  delegate.WaitForEventCount(1);

  // Schemes allowed by `ExternalProtocolHandler` still route through the
  // handler rather than calling `platform_util::OpenExternal()` directly.
  ExternalProtocolHandler::SetBlockState("allowed-proto", app_origin,
                                         ExternalProtocolHandler::DONT_BLOCK,
                                         browser()->GetProfile());
  ExternalProtocolHandler::PermitLaunchUrl();
  const GURL allowed_url("allowed-proto://example/action");
  OpenUrlAfterCheck(allowed_url, shell_integration::NOT_DEFAULT, external_urls);
  delegate.WaitForEventCount(2);

  EXPECT_THAT(external_urls, IsEmpty());
  EXPECT_EQ(0, delegate.blocked_count());
  EXPECT_THAT(delegate.prompted_urls(), ElementsAre(unknown_url));
  EXPECT_THAT(delegate.launched_urls(), ElementsAre(allowed_url));
}

IN_PROC_BROWSER_TEST_F(ChromeAppDelegateBrowserTest,
                       NotDefaultDoesNotOpenFileUrlExternally) {
  std::vector<GURL> external_urls;
  const int initial_tab_count = browser()->GetTabStripModel()->count();

  OpenUrlAfterCheck(GURL("file:///tmp/test.txt"),
                    shell_integration::NOT_DEFAULT, external_urls);

  EXPECT_THAT(external_urls, IsEmpty());
  EXPECT_EQ(initial_tab_count + 1, browser()->GetTabStripModel()->count());
}

}  // namespace
