// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/chromeos/arc/arc_external_protocol_dialog.h"

#include <utility>

#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/optional_ref.h"
#include "chrome/browser/ash/browser_delegate/browser_controller_impl.h"
#include "chrome/browser/chromeos/arc/arc_web_contents_data.h"
#include "chrome/browser/external_protocol/external_protocol_handler.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/browser_with_test_window_test.h"
#include "chromeos/ash/experiences/arc/intent_helper/arc_intent_helper_mojo_delegate.h"
#include "chromeos/ash/experiences/arc/intent_helper/arc_intent_helper_package.h"
#include "chromeos/ash/experiences/arc/test/fake_arc_icon_cache.h"
#include "chromeos/ash/experiences/arc/test/fake_arc_intent_helper_mojo.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "url/gurl.h"
#include "url/origin.h"

using ::testing::Property;

namespace arc {

namespace {


// Helper class to run tests that need a dummy WebContents and arc delegate.
class ArcExternalProtocolDialogTestUtils : public BrowserWithTestWindowTest {
 public:
  ArcExternalProtocolDialogTestUtils() = default;
  ArcExternalProtocolDialogTestUtils(
      const ArcExternalProtocolDialogTestUtils&) = delete;
  ArcExternalProtocolDialogTestUtils& operator=(
      const ArcExternalProtocolDialogTestUtils&) = delete;

  void SetUp() override {
    BrowserWithTestWindowTest::SetUp();
    arc_icon_cache_ = std::make_unique<FakeArcIconCache>();
    delegate_provider_ =
        std::make_unique<ArcIconCacheDelegateProvider>(arc_icon_cache_.get());
  }

  void TearDown() override {
    web_contents_.reset();
    BrowserWithTestWindowTest::TearDown();
  }

 protected:
  void CreateTab(bool started_from_arc) {
    web_contents_ =
        content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
    if (started_from_arc) {
      web_contents_->SetUserData(
          &ArcWebContentsData::kArcTransitionFlag,
          std::make_unique<ArcWebContentsData>(web_contents_.get()));
    }
  }

  bool WasTabStartedFromArc() {
    return GetAndResetSafeToRedirectToArcWithoutUserConfirmationFlagForTesting(
        web_contents_.get());
  }

  void DestroyTab() { web_contents_.reset(); }

  // Without a live renderer, ClosePage() closes the tab synchronously.
  void CrashPrimaryMainFrame() {
    static_cast<content::MockRenderProcessHost*>(
        web_contents_->GetPrimaryMainFrame()->GetProcess())
        ->SimulateCrash();
  }

  // Runs the tasks posted to the current sequence so far.
  void RunPostedTasks() {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  content::WebContents* web_contents() { return web_contents_.get(); }

  void SetIconCache(std::unique_ptr<ArcIconCacheDelegate> icon_cache) {
    delegate_provider_.reset();
    arc_icon_cache_ = std::move(icon_cache);
    delegate_provider_ =
        std::make_unique<ArcIconCacheDelegateProvider>(arc_icon_cache_.get());
  }

 private:
  // Keep only one |WebContents| at a time.
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<ArcIconCacheDelegate> arc_icon_cache_;
  std::unique_ptr<ArcIconCacheDelegateProvider> delegate_provider_;
};

// Counts CloseContents() requests for a WebContents.
class CloseContentsCounter : public content::WebContentsDelegate {
 public:
  // content::WebContentsDelegate:
  void CloseContents(content::WebContents* source) override { ++close_count_; }

  int close_count() const { return close_count_; }

 private:
  int close_count_ = 0;
};

// Creates a dummy GurlAndActivityInfo object.
GurlAndActivityInfo CreateEmptyGurlAndActivityInfo() {
  return std::make_pair(GURL(), ArcIntentHelperMojoDelegate::ActivityName(
                                    /*package_name=*/std::string(),
                                    /*activity_name=*/std::string()));
}

// Creates and returns a new IntentHandlerInfo object.
ArcIntentHelperMojoDelegate::IntentHandlerInfo Create(
    const std::string& name,
    const std::string& package_name,
    const std::string& activity_name,
    bool is_preferred,
    const GURL& fallback_url) {
  std::optional<std::string> url;
  if (!fallback_url.is_empty())
    url = fallback_url.spec();

  return ArcIntentHelperMojoDelegate::IntentHandlerInfo(
      std::move(name), std::move(package_name), std::move(activity_name),
      is_preferred, std::move(url));
}

}  // namespace

// Tests that when one app is passed to GetAction but the user hasn't selected
// it and |in_out_safe_to_bypass_ui| is true, the function returns
// HANDLE_URL_IN_ARC.
TEST(ArcExternalProtocolDialogTest,
     TestGetActionWithOneAppBypassesIntentPicker) {
  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create("package", "com.google.package.name",
                            /*activity_name=*/std::string(),
                            /*is_preferred=*/false, /*fallback_url=*/GURL()));

  const size_t no_selection = handlers.size();
  GurlAndActivityInfo url_and_activity_name = CreateEmptyGurlAndActivityInfo();
  bool in_out_safe_to_bypass_ui = true;
  EXPECT_EQ(
      GetActionResult::HANDLE_URL_IN_ARC,
      GetActionForTesting(GURL("external-protocol:foo"), handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_TRUE(in_out_safe_to_bypass_ui);
}

// Tests that when one app is passed to GetAction but the user hasn't selected
// it and |in_out_safe_to_bypass_ui| is false, the function returns
// ASK_USER.
TEST(ArcExternalProtocolDialogTest,
     TestGetActionWithOneAppDoesntBypassIntentPicker) {
  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create("package", "com.google.package.name",
                            /*activity_name=*/std::string(),
                            /*is_preferred=*/false, /*fallback_url=*/GURL()));

  const size_t no_selection = handlers.size();
  GurlAndActivityInfo url_and_activity_name = CreateEmptyGurlAndActivityInfo();
  bool in_out_safe_to_bypass_ui = false;
  EXPECT_EQ(
      GetActionResult::ASK_USER,
      GetActionForTesting(GURL("external-protocol:foo"), handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_FALSE(in_out_safe_to_bypass_ui);
}

// Tests that when 2+ apps are passed to GetAction but the user hasn't selected
// any the function returns ASK_USER, independently of whether or not is marked
// as safe to bypass the ui.
TEST(ArcExternalProtocolDialogTest,
     TestGetActionWithTwoAppWontBypassIntentPicker) {
  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create("package", "com.google.package.name",
                            /*activity_name=*/std::string(),
                            /*is_preferred=*/false, /*fallback_url=*/GURL()));
  handlers.push_back(Create("package2", "com.google.package.name2",
                            /*activity_name=*/std::string(),
                            /*is_preferred=*/false, /*fallback_url=*/GURL()));

  const size_t no_selection = handlers.size();
  GurlAndActivityInfo url_and_activity_name = CreateEmptyGurlAndActivityInfo();
  bool in_out_safe_to_bypass_ui = true;
  EXPECT_EQ(
      GetActionResult::ASK_USER,
      GetActionForTesting(GURL("external-protocol:foo"), handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_FALSE(in_out_safe_to_bypass_ui);

  in_out_safe_to_bypass_ui = false;
  EXPECT_EQ(
      GetActionResult::ASK_USER,
      GetActionForTesting(GURL("external-protocol:foo"), handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_FALSE(in_out_safe_to_bypass_ui);
}

// Tests that when one preferred app is passed to GetAction, the function
// returns HANDLE_URL_IN_ARC even if the user hasn't selected the app, safe to
// bypass the UI is not relevant for this context.
TEST(ArcExternalProtocolDialogTest, TestGetActionWithOnePreferredApp) {
  const GURL external_url("external-protocol:foo");
  const std::string package_name("com.google.package.name");
  const std::string activity_name("com.google.activity");

  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create("package", package_name, activity_name,
                            /*is_preferred=*/true,
                            /*fallback_url=*/GURL()));

  const size_t no_selection = handlers.size();
  GurlAndActivityInfo url_and_activity_name = CreateEmptyGurlAndActivityInfo();

  bool in_out_safe_to_bypass_ui = true;
  EXPECT_EQ(
      GetActionResult::HANDLE_URL_IN_ARC,
      GetActionForTesting(external_url, handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_EQ(external_url, url_and_activity_name.first);
  EXPECT_EQ(package_name, url_and_activity_name.second.package_name);
  EXPECT_EQ(activity_name, url_and_activity_name.second.activity_name);
  EXPECT_TRUE(in_out_safe_to_bypass_ui);

  // ARC's global `is_preferred` is not trusted to bypass UI for web-initiated
  // navigations.
  in_out_safe_to_bypass_ui = false;
  EXPECT_EQ(
      GetActionResult::ASK_USER,
      GetActionForTesting(external_url, handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_FALSE(in_out_safe_to_bypass_ui);
}

// Tests that when one app is passed to GetAction, the user has already selected
// it, the function returns HANDLE_URL_IN_ARC. Since the user already selected
// safe to bypass ui it's always false.
TEST(ArcExternalProtocolDialogTest, TestGetActionWithOneAppSelected) {
  const GURL external_url("external-protocol:foo");
  const std::string package_name("com.google.package.name");
  const std::string activity_name("fake_activity_name");

  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create("package", package_name, activity_name,
                            /*is_preferred=*/false,
                            /*fallback_url=*/GURL()));

  constexpr size_t kSelection = 0;
  GurlAndActivityInfo url_and_activity_name = CreateEmptyGurlAndActivityInfo();
  bool in_out_safe_to_bypass_ui = true;
  EXPECT_EQ(
      GetActionResult::HANDLE_URL_IN_ARC,
      GetActionForTesting(external_url, handlers, kSelection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_EQ(external_url, url_and_activity_name.first);
  EXPECT_EQ(package_name, url_and_activity_name.second.package_name);
  EXPECT_EQ(activity_name, url_and_activity_name.second.activity_name);
  EXPECT_FALSE(in_out_safe_to_bypass_ui);

  in_out_safe_to_bypass_ui = false;
  EXPECT_EQ(
      GetActionResult::HANDLE_URL_IN_ARC,
      GetActionForTesting(external_url, handlers, kSelection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_EQ(external_url, url_and_activity_name.first);
  EXPECT_EQ(package_name, url_and_activity_name.second.package_name);
  EXPECT_EQ(activity_name, url_and_activity_name.second.activity_name);
  EXPECT_FALSE(in_out_safe_to_bypass_ui);
}

// Tests the same as TestGetActionWithOnePreferredApp but with two apps.
TEST(ArcExternalProtocolDialogTest,
     TestGetActionWithOnePreferredAppAndOneOther) {
  const GURL external_url("external-protocol:foo");
  const std::string package_name("com.google.package2.name");
  const std::string activity_name("fake_activity_name2");

  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create("package", "com.google.package.name",
                            "fake_activity_name",
                            /*is_preferred=*/false, /*fallback_url=*/GURL()));
  handlers.push_back(Create("package2", package_name, activity_name,
                            /*is_preferred=*/true,
                            /*fallback_url=*/GURL()));

  const size_t no_selection = handlers.size();
  GurlAndActivityInfo url_and_activity_name = CreateEmptyGurlAndActivityInfo();
  // ARC's global `is_preferred` does not bypass UI for web-initiated requests.
  bool in_out_safe_to_bypass_ui = false;
  EXPECT_EQ(
      GetActionResult::ASK_USER,
      GetActionForTesting(external_url, handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_FALSE(in_out_safe_to_bypass_ui);

  in_out_safe_to_bypass_ui = true;
  EXPECT_EQ(
      GetActionResult::HANDLE_URL_IN_ARC,
      GetActionForTesting(external_url, handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_EQ(external_url, url_and_activity_name.first);
  EXPECT_EQ(package_name, url_and_activity_name.second.package_name);
  EXPECT_EQ(activity_name, url_and_activity_name.second.activity_name);
  EXPECT_TRUE(in_out_safe_to_bypass_ui);
}

// Tests that HANDLE_URL_IN_ARC is returned for geo: URL. The URL is special in
// that intent_helper (i.e. the Chrome proxy) can handle it but Chrome cannot.
// We have to send such a URL to intent_helper to let the helper rewrite the
// URL to https://maps.google.com/?latlon=xxx which Chrome can handle. Since the
// url needs to be fixed in ARC first, safe to bypass doesn't modify this
// behavior.
TEST(ArcExternalProtocolDialogTest, TestGetActionWithGeoUrl) {
  const GURL geo_url("geo:37.7749,-122.4194");

  const std::string activity_name("chrome_activity_name");

  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create("Chrome", kArcIntentHelperPackageName,
                            activity_name,
                            /*is_preferred=*/true,
                            /*fallback_url=*/GURL()));

  const size_t no_selection = handlers.size();
  GurlAndActivityInfo url_and_activity_name = CreateEmptyGurlAndActivityInfo();
  bool in_out_safe_to_bypass_ui = false;
  EXPECT_EQ(
      GetActionResult::ASK_USER,
      GetActionForTesting(geo_url, handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_FALSE(in_out_safe_to_bypass_ui);

  in_out_safe_to_bypass_ui = true;
  EXPECT_EQ(
      GetActionResult::HANDLE_URL_IN_ARC,
      GetActionForTesting(geo_url, handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_EQ(geo_url, url_and_activity_name.first);
  EXPECT_EQ(kArcIntentHelperPackageName,
            url_and_activity_name.second.package_name);
  EXPECT_EQ(activity_name, url_and_activity_name.second.activity_name);
  EXPECT_TRUE(in_out_safe_to_bypass_ui);
}

// Tests that OPEN_URL_IN_CHROME is returned when a handler with a fallback http
// URL and kArcIntentHelperPackageName is passed to GetAction, even if the
// handler is not a preferred one.
TEST(ArcExternalProtocolDialogTest, TestGetActionWithOneFallbackUrl) {
  const GURL intent_url_with_fallback(
      "intent://scan/#Intent;scheme=abc;package=com.google.abc;"
      "S.browser_fallback_url=http://zxing.org;end");
  const GURL fallback_url("http://zxing.org");
  const std::string activity_name("fake_activity_name");

  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create("Chrome", kArcIntentHelperPackageName,
                            activity_name,
                            /*is_preferred=*/false, fallback_url));

  const size_t no_selection = handlers.size();
  GurlAndActivityInfo url_and_activity_name = CreateEmptyGurlAndActivityInfo();

  // Since the navigation is intended to stay in Chrome the UI is bypassed.
  bool in_out_safe_to_bypass_ui = false;
  EXPECT_EQ(
      GetActionResult::OPEN_URL_IN_CHROME,
      GetActionForTesting(intent_url_with_fallback, handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_EQ(fallback_url, url_and_activity_name.first);
  EXPECT_EQ(kArcIntentHelperPackageName,
            url_and_activity_name.second.package_name);
  EXPECT_EQ(activity_name, url_and_activity_name.second.activity_name);
  EXPECT_TRUE(in_out_safe_to_bypass_ui);

  in_out_safe_to_bypass_ui = true;
  EXPECT_EQ(
      GetActionResult::OPEN_URL_IN_CHROME,
      GetActionForTesting(intent_url_with_fallback, handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_EQ(fallback_url, url_and_activity_name.first);
  EXPECT_EQ(kArcIntentHelperPackageName,
            url_and_activity_name.second.package_name);
  EXPECT_EQ(activity_name, url_and_activity_name.second.activity_name);
  EXPECT_TRUE(in_out_safe_to_bypass_ui);
}

// Tests the same with https and is_preferred == true.
TEST(ArcExternalProtocolDialogTest, TestGetActionWithOnePreferredFallbackUrl) {
  const GURL intent_url_with_fallback(
      "intent://scan/#Intent;scheme=abc;package=com.google.abc;"
      "S.browser_fallback_url=https://zxing.org;end");
  const GURL fallback_url("https://zxing.org");
  const std::string activity_name("fake_activity_name");

  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create("Chrome", kArcIntentHelperPackageName,
                            activity_name,
                            /*is_preferred=*/true, fallback_url));

  const size_t no_selection = handlers.size();
  GurlAndActivityInfo url_and_activity_name = CreateEmptyGurlAndActivityInfo();

  // Safe to bypass should be marked as true in the end, since the
  // OPEN_URL_IN_CHROME actually bypasses the UI, regardless of the flag.
  bool in_out_safe_to_bypass_ui = false;
  EXPECT_EQ(
      GetActionResult::OPEN_URL_IN_CHROME,
      GetActionForTesting(intent_url_with_fallback, handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_EQ(fallback_url, url_and_activity_name.first);
  EXPECT_EQ(kArcIntentHelperPackageName,
            url_and_activity_name.second.package_name);
  EXPECT_EQ(activity_name, url_and_activity_name.second.activity_name);
  EXPECT_TRUE(in_out_safe_to_bypass_ui);

  // Changing the flag will not modify the outcome.
  in_out_safe_to_bypass_ui = true;
  EXPECT_EQ(
      GetActionResult::OPEN_URL_IN_CHROME,
      GetActionForTesting(intent_url_with_fallback, handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_EQ(fallback_url, url_and_activity_name.first);
  EXPECT_EQ(kArcIntentHelperPackageName,
            url_and_activity_name.second.package_name);
  EXPECT_EQ(activity_name, url_and_activity_name.second.activity_name);
  EXPECT_TRUE(in_out_safe_to_bypass_ui);
}

// Tests that ASK_USER is returned when two handlers with fallback URLs are
// passed to GetAction. This may happen when the user has installed a 3rd party
// browser app, and then clicks a intent: URI with a http fallback.
TEST(ArcExternalProtocolDialogTest, TestGetActionWithTwoFallbackUrls) {
  const GURL intent_url_with_fallback(
      "intent://scan/#Intent;scheme=abc;package=com.google.abc;"
      "S.browser_fallback_url=http://zxing.org;end");
  const GURL fallback_url("http://zxing.org");

  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create("Other browser", "com.other.browser",
                            /*activity_name=*/std::string(),
                            /*is_preferred=*/false, fallback_url));
  handlers.push_back(Create("Chrome", kArcIntentHelperPackageName,
                            /*activity_name=*/std::string(),
                            /*is_preferred=*/false, fallback_url));

  const size_t no_selection = handlers.size();
  GurlAndActivityInfo url_and_activity_name = CreateEmptyGurlAndActivityInfo();
  bool in_out_safe_to_bypass_ui = false;
  EXPECT_EQ(
      GetActionResult::ASK_USER,
      GetActionForTesting(intent_url_with_fallback, handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_FALSE(in_out_safe_to_bypass_ui);
}

// Tests the same but set Chrome as a preferred app. In this case, ASK_USER
// shouldn't be returned.
TEST(ArcExternalProtocolDialogTest,
     TestGetActionWithTwoFallbackUrlsChromePreferred) {
  const GURL intent_url_with_fallback(
      "intent://scan/#Intent;scheme=abc;package=com.google.abc;"
      "S.browser_fallback_url=http://zxing.org;end");
  const GURL fallback_url("http://zxing.org");
  const std::string chrome_activity("chrome_activity");

  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create("Other browser", "com.other.browser",
                            "fake_activity",
                            /*is_preferred=*/false, fallback_url));
  handlers.push_back(Create("Chrome", kArcIntentHelperPackageName,
                            chrome_activity,
                            /*is_preferred=*/true, fallback_url));

  const size_t no_selection = handlers.size();
  GurlAndActivityInfo url_and_activity_name = CreateEmptyGurlAndActivityInfo();
  bool in_out_safe_to_bypass_ui = false;
  EXPECT_EQ(
      GetActionResult::OPEN_URL_IN_CHROME,
      GetActionForTesting(intent_url_with_fallback, handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_EQ(fallback_url, url_and_activity_name.first);
  EXPECT_EQ(kArcIntentHelperPackageName,
            url_and_activity_name.second.package_name);
  EXPECT_EQ(chrome_activity, url_and_activity_name.second.activity_name);
  // Remember that this flag gets fixed under the presence of a preferred app.
  EXPECT_TRUE(in_out_safe_to_bypass_ui);
}

// Tests the same but set "other browser" as a preferred app. In this case,
// ASK_USER shouldn't be returned either.
TEST(ArcExternalProtocolDialogTest,
     TestGetActionWithTwoFallbackUrlsOtherBrowserPreferred) {
  const GURL intent_url_with_fallback(
      "intent://scan/#Intent;scheme=abc;package=com.google.abc;"
      "S.browser_fallback_url=http://zxing.org;end");
  const GURL fallback_url("http://zxing.org");
  const std::string package_name = "com.other.browser";
  const std::string chrome_activity_name("chrome_activity_name");
  const std::string other_activity_name("other_activity_name");

  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create("Other browser", package_name, other_activity_name,
                            /*is_preferred=*/true, fallback_url));
  handlers.push_back(Create("Chrome", kArcIntentHelperPackageName,
                            chrome_activity_name,
                            /*is_preferred=*/false, fallback_url));

  const size_t no_selection = handlers.size();
  GurlAndActivityInfo url_and_activity_name = CreateEmptyGurlAndActivityInfo();
  bool in_out_safe_to_bypass_ui = false;
  EXPECT_EQ(
      GetActionResult::ASK_USER,
      GetActionForTesting(intent_url_with_fallback, handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_FALSE(in_out_safe_to_bypass_ui);

  in_out_safe_to_bypass_ui = true;
  EXPECT_EQ(
      GetActionResult::HANDLE_URL_IN_ARC,
      GetActionForTesting(intent_url_with_fallback, handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_EQ(fallback_url, url_and_activity_name.first);
  EXPECT_EQ(package_name, url_and_activity_name.second.package_name);
  EXPECT_EQ(other_activity_name, url_and_activity_name.second.activity_name);
  EXPECT_TRUE(in_out_safe_to_bypass_ui);
}

// Tests the same but set Chrome as a user-selected app.
TEST(ArcExternalProtocolDialogTest,
     TestGetActionWithTwoFallbackUrlsChromeSelected) {
  const GURL intent_url_with_fallback(
      "intent://scan/#Intent;scheme=abc;package=com.google.abc;"
      "S.browser_fallback_url=http://zxing.org;end");
  const GURL fallback_url("http://zxing.org");
  const std::string chrome_activity_name("chrome_activity");

  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create("Other browser", "com.other.browser",
                            /*activity_name=*/std::string(),
                            /*is_preferred=*/false, fallback_url));
  handlers.push_back(Create("Chrome", kArcIntentHelperPackageName,
                            chrome_activity_name,
                            /*is_preferred=*/false, fallback_url));

  constexpr size_t kSelection = 1;  // Chrome
  GurlAndActivityInfo url_and_activity_name = CreateEmptyGurlAndActivityInfo();
  bool in_out_safe_to_bypass_ui = true;
  EXPECT_EQ(
      GetActionResult::OPEN_URL_IN_CHROME,
      GetActionForTesting(intent_url_with_fallback, handlers, kSelection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_EQ(fallback_url, url_and_activity_name.first);
  EXPECT_EQ(kArcIntentHelperPackageName,
            url_and_activity_name.second.package_name);
  EXPECT_EQ(chrome_activity_name, url_and_activity_name.second.activity_name);
  EXPECT_FALSE(in_out_safe_to_bypass_ui);
}

// Tests the same but set "other browser" as a preferred app.
TEST(ArcExternalProtocolDialogTest,
     TestGetActionWithTwoFallbackUrlsOtherBrowserSelected) {
  const GURL intent_url_with_fallback(
      "intent://scan/#Intent;scheme=abc;package=com.google.abc;"
      "S.browser_fallback_url=http://zxing.org;end");
  const GURL fallback_url("http://zxing.org");
  const std::string package_name = "com.other.browser";
  const std::string other_activity_name("other_activity_name");

  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create("Other browser", package_name, other_activity_name,
                            /*is_preferred=*/false, fallback_url));
  handlers.push_back(Create("Chrome", kArcIntentHelperPackageName,
                            "chrome_activity",
                            /*is_preferred=*/false, fallback_url));

  constexpr size_t kSelection = 0;  // the other browser
  GurlAndActivityInfo url_and_activity_name = CreateEmptyGurlAndActivityInfo();
  // Already selected app index, output should be corrected to false.
  bool in_out_safe_to_bypass_ui = true;
  EXPECT_EQ(
      GetActionResult::HANDLE_URL_IN_ARC,
      GetActionForTesting(intent_url_with_fallback, handlers, kSelection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_EQ(fallback_url, url_and_activity_name.first);
  EXPECT_EQ(package_name, url_and_activity_name.second.package_name);
  EXPECT_EQ(other_activity_name, url_and_activity_name.second.activity_name);
  EXPECT_FALSE(in_out_safe_to_bypass_ui);
}

// Tests that HANDLE_URL_IN_ARC is returned when a handler with a fallback
// market: URL is passed to GetAction iff the flag to bypass the UI is set,
// otherwise UI will prompt to ASK_USER.
TEST(ArcExternalProtocolDialogTest, TestGetActionWithOneMarketFallbackUrl) {
  const GURL intent_url_with_fallback(
      "intent://scan/#Intent;scheme=abc;package=com.google.abc;end");
  const GURL fallback_url("market://details?id=com.google.abc");

  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create("Play Store", "com.google.play.store",
                            /*activity_name=*/std::string(),
                            /*is_preferred=*/false, fallback_url));

  const size_t no_selection = handlers.size();
  GurlAndActivityInfo url_and_activity_name = CreateEmptyGurlAndActivityInfo();
  bool in_out_safe_to_bypass_ui = true;
  EXPECT_EQ(
      GetActionResult::HANDLE_URL_IN_ARC,
      GetActionForTesting(intent_url_with_fallback, handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_TRUE(in_out_safe_to_bypass_ui);

  in_out_safe_to_bypass_ui = false;
  EXPECT_EQ(
      GetActionResult::ASK_USER,
      GetActionForTesting(intent_url_with_fallback, handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_FALSE(in_out_safe_to_bypass_ui);
}

// Tests the same but with is_preferred == true.
TEST(ArcExternalProtocolDialogTest,
     TestGetActionWithOnePreferredMarketFallbackUrl) {
  const GURL intent_url_with_fallback(
      "intent://scan/#Intent;scheme=abc;package=com.google.abc;end");
  const GURL fallback_url("market://details?id=com.google.abc");
  const std::string play_store_package_name = "com.google.play.store";
  const std::string play_store_activity("play_store_activity");

  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create("Play Store", play_store_package_name,
                            play_store_activity,
                            /*is_preferred=*/true, fallback_url));

  const size_t no_selection = handlers.size();
  GurlAndActivityInfo url_and_activity_name = CreateEmptyGurlAndActivityInfo();
  bool in_out_safe_to_bypass_ui = true;
  EXPECT_EQ(
      GetActionResult::HANDLE_URL_IN_ARC,
      GetActionForTesting(intent_url_with_fallback, handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_EQ(fallback_url, url_and_activity_name.first);
  EXPECT_EQ(play_store_package_name, url_and_activity_name.second.package_name);
  EXPECT_EQ(play_store_activity, url_and_activity_name.second.activity_name);
  EXPECT_TRUE(in_out_safe_to_bypass_ui);

  in_out_safe_to_bypass_ui = false;
  EXPECT_EQ(
      GetActionResult::ASK_USER,
      GetActionForTesting(intent_url_with_fallback, handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_FALSE(in_out_safe_to_bypass_ui);
}

// Tests the same but with an app_seleteced_index.
TEST(ArcExternalProtocolDialogTest,
     TestGetActionWithOneSelectedMarketFallbackUrl) {
  const GURL intent_url_with_fallback(
      "intent://scan/#Intent;scheme=abc;package=com.google.abc;end");
  const GURL fallback_url("market://details?id=com.google.abc");
  const std::string play_store_package_name = "com.google.play.store";
  const std::string play_store_activity("play_store_activity");

  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create("Play Store", play_store_package_name,
                            play_store_activity,
                            /*is_preferred=*/false, fallback_url));

  constexpr size_t kSelection = 0;
  GurlAndActivityInfo url_and_activity_name = CreateEmptyGurlAndActivityInfo();
  // App already selected, it doesn't really makes sense to call GetAction with
  // |in_out_safe_to_bypass_ui| set to true here.
  bool in_out_safe_to_bypass_ui = false;
  EXPECT_EQ(
      GetActionResult::HANDLE_URL_IN_ARC,
      GetActionForTesting(intent_url_with_fallback, handlers, kSelection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_EQ(fallback_url, url_and_activity_name.first);
  EXPECT_EQ(play_store_package_name, url_and_activity_name.second.package_name);
  EXPECT_EQ(play_store_activity, url_and_activity_name.second.activity_name);
  EXPECT_FALSE(in_out_safe_to_bypass_ui);
}

// Tests that HANDLE_URL_IN_ARC is returned when a handler with a fallback
// market: URL is passed to GetAction.
TEST(ArcExternalProtocolDialogTest,
     TestGetActionWithOneMarketFallbackUrlBypassIntentPicker) {
  const GURL intent_url_with_fallback(
      "intent://scan/#Intent;scheme=abc;package=com.google.abc;end");
  const GURL fallback_url("market://details?id=com.google.abc");

  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create("Play Store", "com.google.play.store",
                            "play_store_activity", /*is_preferred=*/false,
                            fallback_url));

  const size_t no_selection = handlers.size();
  GurlAndActivityInfo url_and_activity_name = CreateEmptyGurlAndActivityInfo();
  bool in_out_safe_to_bypass_ui = true;
  EXPECT_EQ(
      GetActionResult::HANDLE_URL_IN_ARC,
      GetActionForTesting(intent_url_with_fallback, handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_TRUE(in_out_safe_to_bypass_ui);
}

// Tests that ASK_USER is returned when two handlers with fallback market: URLs
// are passed to GetAction. Unlike the two browsers case, this rarely happens on
// the user's device, though.
TEST(ArcExternalProtocolDialogTest, TestGetActionWithTwoMarketFallbackUrls) {
  const GURL intent_url_with_fallback(
      "intent://scan/#Intent;scheme=abc;package=com.google.abc;end");
  const GURL fallback_url("market://details?id=com.google.abc");

  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create("Play Store", "com.google.play.store",
                            /*activity_name=*/std::string(),
                            /*is_preferred=*/false, fallback_url));
  handlers.push_back(Create("Other Store app", "com.other.play.store",
                            /*activity_name=*/std::string(),
                            /*is_preferred=*/false, fallback_url));

  const size_t no_selection = handlers.size();
  GurlAndActivityInfo url_and_activity_name = CreateEmptyGurlAndActivityInfo();
  bool in_out_safe_to_bypass_ui = false;
  EXPECT_EQ(
      GetActionResult::ASK_USER,
      GetActionForTesting(intent_url_with_fallback, handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_FALSE(in_out_safe_to_bypass_ui);
}

// Tests the same, but make the second handler a preferred one.
TEST(ArcExternalProtocolDialogTest,
     TestGetActionWithTwoMarketFallbackUrlsOnePreferred) {
  const GURL intent_url_with_fallback(
      "intent://scan/#Intent;scheme=abc;package=com.google.abc;end");
  const GURL fallback_url("market://details?id=com.google.abc");
  const std::string play_store_package_name = "com.google.play.store";
  const std::string play_store_activity("play.store.act1");

  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create("Other Store app", "com.other.play.store",
                            /*activity_name=*/std::string(),
                            /*is_preferred=*/false, fallback_url));
  handlers.push_back(Create("Play Store", play_store_package_name,
                            play_store_activity,
                            /*is_preferred=*/true, fallback_url));

  const size_t no_selection = handlers.size();
  GurlAndActivityInfo url_and_activity_name = CreateEmptyGurlAndActivityInfo();
  bool in_out_safe_to_bypass_ui = false;
  EXPECT_EQ(
      GetActionResult::ASK_USER,
      GetActionForTesting(intent_url_with_fallback, handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_FALSE(in_out_safe_to_bypass_ui);

  in_out_safe_to_bypass_ui = true;
  EXPECT_EQ(
      GetActionResult::HANDLE_URL_IN_ARC,
      GetActionForTesting(intent_url_with_fallback, handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_EQ(fallback_url, url_and_activity_name.first);
  EXPECT_EQ(play_store_package_name, url_and_activity_name.second.package_name);
  EXPECT_EQ(play_store_activity, url_and_activity_name.second.activity_name);
  EXPECT_TRUE(in_out_safe_to_bypass_ui);
}

// Tests the same, but make the second handler a selected one.
TEST(ArcExternalProtocolDialogTest,
     TestGetActionWithTwoMarketFallbackUrlsOneSelected) {
  const GURL intent_url_with_fallback(
      "intent://scan/#Intent;scheme=abc;package=com.google.abc;end");
  const GURL fallback_url("market://details?id=com.google.abc");
  const std::string play_store_package_name = "com.google.play.store";
  const std::string play_store_activity("play.store.act1");

  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create("Other Store app", "com.other.play.store",
                            /*activity_name=*/std::string(),
                            /*is_preferred=*/false, fallback_url));
  handlers.push_back(Create("Play Store", play_store_package_name,
                            play_store_activity,
                            /*is_preferred=*/false, fallback_url));

  const size_t kSelection = 1;  // Play Store
  GurlAndActivityInfo url_and_activity_name = CreateEmptyGurlAndActivityInfo();
  // After selection doesn't really makes sense to check this value.
  bool in_out_safe_to_bypass_ui = false;
  EXPECT_EQ(
      GetActionResult::HANDLE_URL_IN_ARC,
      GetActionForTesting(intent_url_with_fallback, handlers, kSelection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_EQ(fallback_url, url_and_activity_name.first);
  EXPECT_EQ(play_store_package_name, url_and_activity_name.second.package_name);
  EXPECT_EQ(play_store_activity, url_and_activity_name.second.activity_name);
}

// Tests the case where geo: URL is returned as a fallback. This should never
// happen because intent_helper ignores such a fallback, but just in case.
// GetAction shouldn't crash at least.
TEST(ArcExternalProtocolDialogTest, TestGetActionWithGeoUrlAsFallback) {
  // Note: geo: as a browser fallback is banned in the production code.
  const GURL intent_url_with_fallback(
      "intent://scan/#Intent;scheme=abc;package=com.google.abc;"
      "S.browser_fallback_url=geo:37.7749,-122.4194;end");
  const GURL geo_url("geo:37.7749,-122.4194");
  const std::string chrome_activity("chrome.activity");

  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create("Chrome", kArcIntentHelperPackageName,
                            chrome_activity,
                            /*is_preferred=*/true, geo_url));

  const size_t no_selection = handlers.size();
  GurlAndActivityInfo url_and_activity_name = CreateEmptyGurlAndActivityInfo();
  bool in_out_safe_to_bypass_ui = false;
  // GetAction shouldn't return OPEN_URL_IN_CHROME because Chrome doesn't
  // directly support geo:.
  EXPECT_EQ(
      GetActionResult::ASK_USER,
      GetActionForTesting(intent_url_with_fallback, handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_FALSE(in_out_safe_to_bypass_ui);

  in_out_safe_to_bypass_ui = true;
  EXPECT_EQ(
      GetActionResult::HANDLE_URL_IN_ARC,
      GetActionForTesting(intent_url_with_fallback, handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_EQ(geo_url, url_and_activity_name.first);
  EXPECT_EQ(kArcIntentHelperPackageName,
            url_and_activity_name.second.package_name);
  EXPECT_EQ(chrome_activity, url_and_activity_name.second.activity_name);
  EXPECT_TRUE(in_out_safe_to_bypass_ui);
}

// Test that GetUrlToNavigateOnDeactivate returns an empty GURL when |handlers|
// is empty.
TEST(ArcExternalProtocolDialogTest, TestGetUrlToNavigateOnDeactivateEmpty) {
  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  EXPECT_EQ(GURL(), GetUrlToNavigateOnDeactivateForTesting(handlers));
}

// Test that GetUrlToNavigateOnDeactivate returns an empty GURL when |handlers|
// only contains a (non-Chrome) app.
TEST(ArcExternalProtocolDialogTest, TestGetUrlToNavigateOnDeactivateAppOnly) {
  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  // On production, when |handlers| only contains app(s), the fallback field is
  // empty, but to make the test more reliable, use non-empty fallback URL.
  handlers.push_back(Create("App", "app.package",
                            /*activity_name=*/std::string(),
                            /*is_preferred=*/false, GURL("http://www")));
  EXPECT_EQ(GURL(), GetUrlToNavigateOnDeactivateForTesting(handlers));
}

// Test that GetUrlToNavigateOnDeactivate returns an empty GURL when |handlers|
// only contains (non-Chrome) apps.
TEST(ArcExternalProtocolDialogTest, TestGetUrlToNavigateOnDeactivateAppsOnly) {
  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  // On production, when |handlers| only contains app(s), the fallback field is
  // empty, but to make the test more reliable, use non-empty fallback URL.
  handlers.push_back(Create("App1", "app1.package",
                            /*activity_name=*/std::string(),
                            /*is_preferred=*/false, GURL("http://www")));
  handlers.push_back(Create("App2", "app2.package",
                            /*activity_name=*/std::string(),
                            /*is_preferred=*/false, GURL("http://www")));
  EXPECT_EQ(GURL(), GetUrlToNavigateOnDeactivateForTesting(handlers));
}

// Test that GetUrlToNavigateOnDeactivate returns an empty GURL when |handlers|
// contains Chrome, but it's not for http(s).
TEST(ArcExternalProtocolDialogTest, TestGetUrlToNavigateOnDeactivateGeoUrl) {
  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create(
      "Chrome", kArcIntentHelperPackageName, /*activity_name=*/std::string(),
      /*is_preferred=*/false, GURL("geo:37.4220,-122.0840")));
  EXPECT_EQ(GURL(), GetUrlToNavigateOnDeactivateForTesting(handlers));
}

// Test that GetUrlToNavigateOnDeactivate returns non-empty GURL when |handlers|
// contains Chrome and an app.
TEST(ArcExternalProtocolDialogTest,
     TestGetUrlToNavigateOnDeactivateChromeAndApp) {
  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  // On production, all handlers have the same fallback URL, but to make sure
  // that "Chrome" is actually selected by the function, use different URLs.
  handlers.push_back(Create("A browser app", "browser.app.package",
                            /*activity_name=*/std::string(),
                            /*is_preferred=*/false, GURL("http://www1/")));
  handlers.push_back(Create("Chrome", kArcIntentHelperPackageName,
                            /*activity_name=*/std::string(),
                            /*is_preferred=*/false, GURL("http://www2/")));
  handlers.push_back(Create("Yet another browser app",
                            "yet.another.browser.app.package",
                            /*activity_name=*/std::string(),
                            /*is_preferred=*/false, GURL("http://www3/")));

  EXPECT_EQ(GURL("http://www2/"),
            GetUrlToNavigateOnDeactivateForTesting(handlers));
}

// Does the same with https, just in case.
TEST(ArcExternalProtocolDialogTest,
     TestGetUrlToNavigateOnDeactivateChromeAndAppHttps) {
  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create("A browser app", "browser.app.package",
                            /*activity_name=*/std::string(),
                            /*is_preferred=*/false, GURL("https://www1/")));
  handlers.push_back(Create("Chrome", kArcIntentHelperPackageName,
                            /*activity_name=*/std::string(),
                            /*is_preferred=*/false, GURL("https://www2/")));
  handlers.push_back(Create("Yet another browser app",
                            "yet.another.browser.app.package",
                            /*activity_name=*/std::string(),
                            /*is_preferred=*/false, GURL("https://www3/")));

  EXPECT_EQ(GURL("https://www2/"),
            GetUrlToNavigateOnDeactivateForTesting(handlers));
}

// Checks that the flag is correctly attached to the current tab.
TEST_F(ArcExternalProtocolDialogTestUtils, TestTabIsStartedFromArc) {
  CreateTab(/*started_from_arc=*/true);

  EXPECT_TRUE(WasTabStartedFromArc());
}

// Tests the same as the previous, just for when the data is not attached to the
// tab.
TEST_F(ArcExternalProtocolDialogTestUtils, TestTabIsNotStartedFromArc) {
  CreateTab(/*started_from_arc=*/false);

  EXPECT_FALSE(WasTabStartedFromArc());
}

// Tests that the tab is closed asynchronously. CloseTabIfNeeded() runs from
// intent picker callbacks in the middle of other browser UI work, which does
// not expect the WebContents to be destroyed synchronously.
TEST_F(ArcExternalProtocolDialogTestUtils, CloseTabIfNeededClosesAsync) {
  CreateTab(/*started_from_arc=*/false);
  CloseContentsCounter delegate;
  web_contents()->SetDelegate(&delegate);

  CloseTabIfNeededForTesting(web_contents()->GetWeakPtr(),
                             /*safe_to_bypass_ui=*/false);
  EXPECT_EQ(0, delegate.close_count());

  EXPECT_TRUE(
      base::test::RunUntil([&]() { return delegate.close_count() > 0; }));
  EXPECT_EQ(1, delegate.close_count());

  web_contents()->SetDelegate(nullptr);
}

// Tests that a tab which navigated away from the initial navigation is kept
// open unless it is safe to bypass the UI.
TEST_F(ArcExternalProtocolDialogTestUtils, CloseTabIfNeededKeepsNavigatedTab) {
  CreateTab(/*started_from_arc=*/false);
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com/"));
  CrashPrimaryMainFrame();
  CloseContentsCounter delegate;
  web_contents()->SetDelegate(&delegate);

  CloseTabIfNeededForTesting(web_contents()->GetWeakPtr(),
                             /*safe_to_bypass_ui=*/false);
  RunPostedTasks();
  EXPECT_EQ(0, delegate.close_count());

  CloseTabIfNeededForTesting(web_contents()->GetWeakPtr(),
                             /*safe_to_bypass_ui=*/true);
  RunPostedTasks();
  EXPECT_EQ(1, delegate.close_count());

  web_contents()->SetDelegate(nullptr);
}

// Tests that the tab is not closed from a run loop nested in the task that
// requested the close.
TEST_F(ArcExternalProtocolDialogTestUtils, CloseTabIfNeededNotInNestedLoop) {
  CreateTab(/*started_from_arc=*/false);
  CloseContentsCounter delegate;
  web_contents()->SetDelegate(&delegate);

  base::RunLoop outer_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        CloseTabIfNeededForTesting(web_contents()->GetWeakPtr(),
                                   /*safe_to_bypass_ui=*/false);
        base::RunLoop nested_loop(base::RunLoop::Type::kNestableTasksAllowed);
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, nested_loop.QuitClosure());
        nested_loop.Run();
        EXPECT_EQ(0, delegate.close_count());
        outer_loop.Quit();
      }));
  outer_loop.Run();
  RunPostedTasks();
  EXPECT_EQ(1, delegate.close_count());

  web_contents()->SetDelegate(nullptr);
}

// Tests that a pending close is a no-op if the tab is destroyed before the
// close task runs.
TEST_F(ArcExternalProtocolDialogTestUtils, CloseTabIfNeededAfterTabDestroyed) {
  CreateTab(/*started_from_arc=*/false);
  CloseContentsCounter delegate;
  web_contents()->SetDelegate(&delegate);
  base::WeakPtr<content::WebContents> weak_web_contents =
      web_contents()->GetWeakPtr();

  CloseTabIfNeededForTesting(weak_web_contents, /*safe_to_bypass_ui=*/true);
  DestroyTab();
  ASSERT_FALSE(weak_web_contents);

  // The pending task must neither crash nor request to close the tab.
  RunPostedTasks();
  EXPECT_EQ(0, delegate.close_count());
}

// Tests that a pending close is skipped if the tab commits another document
// (cross-origin or same-origin) before the close task runs, even when
// safe_to_bypass_ui is true.
TEST_F(ArcExternalProtocolDialogTestUtils,
       CloseTabIfNeededKeepsTabNavigatedBeforeClose) {
  for (const char* new_url :
       {"https://other.example/", "https://www.example.com/b"}) {
    SCOPED_TRACE(new_url);
    CreateTab(/*started_from_arc=*/false);
    content::WebContentsTester::For(web_contents())
        ->NavigateAndCommit(GURL("https://www.example.com/a"));
    CloseContentsCounter delegate;
    web_contents()->SetDelegate(&delegate);

    CloseTabIfNeededForTesting(web_contents()->GetWeakPtr(),
                               /*safe_to_bypass_ui=*/true);
    content::WebContentsTester::For(web_contents())
        ->NavigateAndCommit(GURL(new_url));
    CrashPrimaryMainFrame();

    RunPostedTasks();
    EXPECT_EQ(0, delegate.close_count());

    web_contents()->SetDelegate(nullptr);
  }
}

// Tests that IsChromeAnAppCandidate works as intended.
TEST(ArcExternalProtocolDialogTest, TestIsChromeAnAppCandidate) {
  // First 3 cases are valid, just switching the position of Chrome.
  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(
      Create("fake app 1", "fake.app.package", /*activity_name=*/std::string(),
             /*is_preferred=*/false, GURL("https://www.fo.com")));
  handlers.push_back(
      Create("fake app 2", "fake.app.package2", /*activity_name=*/std::string(),
             /*is_preferred=*/false, GURL("https://www.bar.com")));
  handlers.push_back(Create("Chrome", kArcIntentHelperPackageName,
                            /*activity_name=*/std::string(),
                            /*is_preferred=*/false, GURL("https://www/")));
  EXPECT_TRUE(IsChromeAnAppCandidateForTesting(handlers));

  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers2;
  handlers2.push_back(
      Create("fake app 1", "fake.app.package", /*activity_name=*/std::string(),
             /*is_preferred=*/false, GURL("https://www.fo.com")));
  handlers2.push_back(Create("Chrome", kArcIntentHelperPackageName,
                             /*activity_name=*/std::string(),
                             /*is_preferred=*/false, GURL("https://www/")));
  handlers2.push_back(
      Create("fake app 2", "fake.app.package2", /*activity_name=*/std::string(),
             /*is_preferred=*/false, GURL("https://www.bar.com")));
  EXPECT_TRUE(IsChromeAnAppCandidateForTesting(handlers2));

  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers3;
  handlers3.push_back(Create("Chrome", kArcIntentHelperPackageName,
                             /*activity_name=*/std::string(),
                             /*is_preferred=*/false, GURL("https://www/")));
  handlers3.push_back(
      Create("fake app 1", "fake.app.package", /*activity_name=*/std::string(),
             /*is_preferred=*/false, GURL("https://www.fo.com")));
  handlers3.push_back(
      Create("fake app 2", "fake.app.package2", /*activity_name=*/std::string(),
             /*is_preferred=*/false, GURL("https://www.bar.com")));
  EXPECT_TRUE(IsChromeAnAppCandidateForTesting(handlers3));

  // Only non-Chrome apps.
  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers4;
  handlers4.push_back(
      Create("fake app 1", "fake.app.package", /*activity_name=*/std::string(),
             /*is_preferred=*/false, GURL("https://www.fo.com")));
  handlers4.push_back(
      Create("fake app 2", "fake.app.package2", /*activity_name=*/std::string(),
             /*is_preferred=*/false, GURL("https://www.bar.com")));
  handlers4.push_back(Create("fake app 3", "fake.app.package3",
                             /*activity_name=*/std::string(),
                             /*is_preferred=*/false, GURL("https://www/")));
  EXPECT_FALSE(IsChromeAnAppCandidateForTesting(handlers4));

  // Empty vector case.
  EXPECT_FALSE(IsChromeAnAppCandidateForTesting(
      std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo>()));
}

// Tests that when one app is passed to GetAction and it's for ARC IME, the
// picker won't be triggered.
TEST(ArcExternalProtocolDialogTest,
     TestGetActionWithArcImeSettingsActivityBypassesIntentPicker) {
  constexpr char kPackageForOpeningArcImeSettingsPage[] =
      "org.chromium.arc.applauncher";
  constexpr char kActivityForOpeningArcImeSettingsPage[] =
      "org.chromium.arc.applauncher.InputMethodSettingsActivity";

  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
  handlers.push_back(Create("ARC IME settings",
                            kPackageForOpeningArcImeSettingsPage,
                            kActivityForOpeningArcImeSettingsPage,
                            /*is_preferred=*/false, /*fallback_url=*/GURL()));

  const size_t no_selection = handlers.size();
  GurlAndActivityInfo url_and_activity_name = CreateEmptyGurlAndActivityInfo();
  bool in_out_safe_to_bypass_ui = false;
  EXPECT_EQ(
      GetActionResult::HANDLE_URL_IN_ARC,
      GetActionForTesting(GURL("intent:foo"), handlers, no_selection,
                          &url_and_activity_name, &in_out_safe_to_bypass_ui));
  EXPECT_TRUE(in_out_safe_to_bypass_ui);
}

MATCHER_P(ProtoEquals, message, "") {
  std::string expected_serialized, actual_serialized;
  message.SerializeToString(&expected_serialized);
  arg.SerializeToString(&actual_serialized);
  return expected_serialized == actual_serialized;
}

// Defers RequestUrlHandlerList() so tests can simulate navigations occurring
// while the ARC handler lookup IPC is in flight, and counts HandleIntent() and
// AddPreferredPackage() calls. Stores the callback externally to avoid a
// self-owning reference cycle with the bound ArcIntentHelperMojoDelegate.
class DeferredArcIntentHelperMojo : public FakeArcIntentHelperMojo {
 public:
  DeferredArcIntentHelperMojo(RequestUrlHandlerListCallback* pending_callback,
                              int* handle_intent_count,
                              int* add_preferred_package_count = nullptr)
      : pending_callback_(pending_callback),
        handle_intent_count_(handle_intent_count),
        add_preferred_package_count_(add_preferred_package_count) {}

  bool RequestUrlHandlerList(const std::string& url,
                             RequestUrlHandlerListCallback callback) override {
    *pending_callback_ = std::move(callback);
    return true;
  }

  bool HandleIntent(const IntentInfo& intent,
                    const ActivityName& activity) override {
    ++(*handle_intent_count_);
    return true;
  }

  bool AddPreferredPackage(const std::string& package_name) override {
    if (add_preferred_package_count_) {
      ++(*add_preferred_package_count_);
    }
    return true;
  }

 private:
  raw_ptr<RequestUrlHandlerListCallback> pending_callback_;
  raw_ptr<int> handle_intent_count_;
  raw_ptr<int> add_preferred_package_count_;
};

// Replaces FakeArcIconCache (which passes a null ActivityToIconsMap and would
// crash OnAppIconsReceived()) with an empty map, and optionally defers icon
// delivery so tests can simulate a navigation committing before
// ShowArcIntentPicker() runs.
class DeferredArcIconCache : public FakeArcIconCache {
 public:
  explicit DeferredArcIconCache(bool defer = true) : defer_(defer) {}

  GetResult GetActivityIcons(const std::vector<ActivityName>& activities,
                             OnIconsReadyCallback callback) override {
    if (!defer_) {
      std::move(callback).Run(std::make_unique<ActivityToIconsMap>());
      return GetResult::SUCCEEDED_SYNC;
    }
    pending_callback_ = std::move(callback);
    return GetResult::SUCCEEDED_ASYNC;
  }

  void RunPendingIconsCallback() {
    ASSERT_TRUE(pending_callback_);
    std::move(pending_callback_).Run(std::make_unique<ActivityToIconsMap>());
  }

 private:
  bool defer_;
  OnIconsReadyCallback pending_callback_;
};

// Intercepts ShowIntentPicker() calls so tests can verify whether the picker
// was shown and invoke OnIntentPickerClosed() callbacks directly without
// instantiating a full browser window.
class RecordingBrowserController : public ash::BrowserControllerImpl {
 public:
  bool ShowIntentPicker(base::WeakPtr<content::WebContents> web_contents,
                        std::vector<apps::IntentPickerAppInfo> app_info,
                        bool show_stay_in_chrome,
                        bool show_remember_selection,
                        apps::IntentPickerBubbleType bubble_type,
                        base::optional_ref<const url::Origin> initiating_origin,
                        IntentPickerResponse callback) override {
    ++show_intent_picker_count_;
    last_show_remember_selection_ = show_remember_selection;
    last_callback_ = std::move(callback);
    return true;
  }

  int show_intent_picker_count() const { return show_intent_picker_count_; }

  std::optional<bool> TakeLastShowRememberSelection() {
    return std::exchange(last_show_remember_selection_, std::nullopt);
  }

  void RunLastCallback(const std::string& launch_name,
                       apps::PickerEntryType entry_type,
                       apps::IntentPickerCloseReason reason,
                       bool should_persist) {
    ASSERT_TRUE(last_callback_);
    std::move(last_callback_)
        .Run(launch_name, entry_type, reason, should_persist);
  }

 private:
  int show_intent_picker_count_ = 0;
  std::optional<bool> last_show_remember_selection_;
  IntentPickerResponse last_callback_;
};

class ArcExternalProtocolDialogNavigationTest
    : public ArcExternalProtocolDialogTestUtils {
 public:
  void TearDown() override {
    pending_handler_list_callback_.Reset();
    ArcExternalProtocolDialogTestUtils::TearDown();
  }

 protected:
  void StartDialog(const GURL& page_url,
                   int* handle_intent_count,
                   std::optional<bool>* handled,
                   int* add_preferred_package_count = nullptr,
                   bool started_from_arc = false,
                   bool has_initiator_document = true) {
    CreateTab(started_from_arc);
    content::WebContentsTester::For(web_contents())
        ->NavigateAndCommit(page_url);

    auto mojo_delegate = std::make_unique<DeferredArcIntentHelperMojo>(
        &pending_handler_list_callback_, handle_intent_count,
        add_preferred_package_count);

    content::WeakDocumentPtr initiator_document =
        has_initiator_document
            ? web_contents()->GetPrimaryMainFrame()->GetWeakDocumentPtr()
            : content::WeakDocumentPtr();
    RunArcExternalProtocolDialog(
        GURL("external-protocol:foo"), url::Origin::Create(page_url),
        std::move(initiator_document), web_contents()->GetWeakPtr(),
        ui::PAGE_TRANSITION_LINK,
        /*has_user_gesture=*/true, /*is_in_fenced_frame_tree=*/false,
        std::move(mojo_delegate),
        base::BindLambdaForTesting(
            [handled](bool result) { *handled = result; }));
  }

  void RunPendingHandlerListCallback(
      std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers) {
    ASSERT_TRUE(pending_handler_list_callback_);
    std::move(pending_handler_list_callback_).Run(std::move(handlers));
  }

  std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo>
  CreateSingleHandler(bool is_preferred = false) {
    std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
    handlers.push_back(Create("App", "com.example.app", "Activity",
                              is_preferred, /*fallback_url=*/GURL()));
    return handlers;
  }

 private:
  ArcIntentHelperMojoDelegate::RequestUrlHandlerListCallback
      pending_handler_list_callback_;
};

TEST_F(ArcExternalProtocolDialogNavigationTest,
       CrossOriginNavigationDuringHandlerLookupAborts) {
  RecordingBrowserController browser_controller;
  int handle_intent_count = 0;
  std::optional<bool> handled;
  StartDialog(GURL("https://attacker.example/"), &handle_intent_count,
              &handled);

  // Navigate to a different origin before ARC replies with handlers.
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://trusted.example/"));

  RunPendingHandlerListCallback(CreateSingleHandler(/*is_preferred=*/true));

  EXPECT_EQ(handled, true);
  EXPECT_EQ(browser_controller.show_intent_picker_count(), 0);
  EXPECT_EQ(handle_intent_count, 0);
}

// Tests that an ARC-started tab with no initiator document is kept open if it
// commits a new same-origin document after the intent is handled and before
// the deferred close task runs.
TEST_F(ArcExternalProtocolDialogNavigationTest,
       ArcStartedTabDeferredSameOriginNavigationWithoutInitiatorKeepsTab) {
  int handle_intent_count = 0;
  std::optional<bool> handled;
  StartDialog(GURL("https://www.example.com/a"), &handle_intent_count, &handled,
              /*add_preferred_package_count=*/nullptr,
              /*started_from_arc=*/true, /*has_initiator_document=*/false);
  CloseContentsCounter delegate;
  web_contents()->SetDelegate(&delegate);

  RunPendingHandlerListCallback(CreateSingleHandler());
  EXPECT_EQ(handled, true);
  EXPECT_EQ(handle_intent_count, 1);

  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com/b"));
  CrashPrimaryMainFrame();

  RunPostedTasks();
  EXPECT_EQ(0, delegate.close_count());

  web_contents()->SetDelegate(nullptr);
}

TEST_F(ArcExternalProtocolDialogNavigationTest,
       CrossOriginNavigationBeforeShowingPickerAbortsPrompt) {
  RecordingBrowserController browser_controller;
  auto deferred_icon_cache = std::make_unique<DeferredArcIconCache>();
  auto* icon_cache_ptr = deferred_icon_cache.get();
  SetIconCache(std::move(deferred_icon_cache));

  int handle_intent_count = 0;
  std::optional<bool> handled;
  StartDialog(GURL("https://attacker.example/"), &handle_intent_count,
              &handled);
  RunPendingHandlerListCallback(CreateSingleHandler());

  // Navigate to a different origin before ShowArcIntentPicker() runs.
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://trusted.example/"));

  icon_cache_ptr->RunPendingIconsCallback();

  EXPECT_EQ(handled, true);
  EXPECT_EQ(browser_controller.show_intent_picker_count(), 0);
  EXPECT_EQ(handle_intent_count, 0);
}

TEST_F(ArcExternalProtocolDialogNavigationTest,
       CrossOriginNavigationBeforePickerAcceptAbortsLaunchAndPersist) {
  RecordingBrowserController browser_controller;
  SetIconCache(std::make_unique<DeferredArcIconCache>(/*defer=*/false));

  int handle_intent_count = 0;
  int add_preferred_package_count = 0;
  std::optional<bool> handled;
  StartDialog(GURL("https://attacker.example/"), &handle_intent_count, &handled,
              &add_preferred_package_count);
  RunPendingHandlerListCallback(CreateSingleHandler());

  ASSERT_EQ(handled, true);
  ASSERT_EQ(browser_controller.show_intent_picker_count(), 1);

  // Navigate away before the picker callback fires with OPEN_APP.
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://trusted.example/"));

  browser_controller.RunLastCallback("com.example.app",
                                     apps::PickerEntryType::kArc,
                                     apps::IntentPickerCloseReason::OPEN_APP,
                                     /*should_persist=*/true);

  EXPECT_EQ(add_preferred_package_count, 0);
  EXPECT_TRUE(profile()
                  ->GetPrefs()
                  ->GetDict(prefs::kArcExternalProtocolPerOriginAllowedPackages)
                  .empty());
  EXPECT_EQ(handle_intent_count, 0);
}

namespace {

// Holds recorded mojo calls via WeakPtr so delegates owned by picker callbacks
// cannot dangle across test teardown.
struct ArcIntentHelperRecorder {
  int handle_intent_count = 0;
  int add_preferred_package_count = 0;
  std::string last_handled_package;
  base::WeakPtrFactory<ArcIntentHelperRecorder> weak_factory{this};
};

// Returns test handlers and records HandleIntent/AddPreferredPackage calls.
class RecordingArcIntentHelperMojo : public FakeArcIntentHelperMojo {
 public:
  RecordingArcIntentHelperMojo(
      std::vector<IntentHandlerInfo> handlers,
      base::WeakPtr<ArcIntentHelperRecorder> recorder = nullptr)
      : handlers_(std::move(handlers)), recorder_(std::move(recorder)) {}

  bool RequestUrlHandlerList(const std::string& url,
                             RequestUrlHandlerListCallback callback) override {
    std::move(callback).Run(std::move(handlers_));
    return true;
  }

  bool HandleIntent(const IntentInfo& intent,
                    const ActivityName& activity) override {
    if (recorder_) {
      ++recorder_->handle_intent_count;
      recorder_->last_handled_package = activity.package_name;
    }
    return true;
  }

  bool AddPreferredPackage(const std::string& package_name) override {
    if (recorder_) {
      ++recorder_->add_preferred_package_count;
    }
    return true;
  }

 private:
  std::vector<IntentHandlerInfo> handlers_;
  base::WeakPtr<ArcIntentHelperRecorder> recorder_;
};

}  // namespace

TEST_F(ArcExternalProtocolDialogTestUtils,
       RememberSelectionGatedOnTrustworthyOriginAndPolicy) {
  RecordingBrowserController browser_controller;
  SetIconCache(std::make_unique<DeferredArcIconCache>(/*defer=*/false));
  CreateTab(/*started_from_arc=*/false);

  auto run_request = [&](const GURL& page_url,
                         std::optional<url::Origin> initiating_origin,
                         bool use_valid_initiator_document = true) {
    content::WebContentsTester::For(web_contents())
        ->NavigateAndCommit(page_url);
    std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
    handlers.push_back(Create("App", "com.example.app", "Activity",
                              /*is_preferred=*/false, /*fallback_url=*/GURL()));
    content::WeakDocumentPtr initiator_document =
        use_valid_initiator_document
            ? web_contents()->GetPrimaryMainFrame()->GetWeakDocumentPtr()
            : content::WeakDocumentPtr();
    base::test::TestFuture<bool> handled;
    RunArcExternalProtocolDialog(
        GURL("external-protocol:foo"), initiating_origin,
        std::move(initiator_document), web_contents()->GetWeakPtr(),
        ui::PAGE_TRANSITION_LINK,
        /*has_user_gesture=*/true, /*is_in_fenced_frame_tree=*/false,
        std::make_unique<RecordingArcIntentHelperMojo>(std::move(handlers)),
        handled.GetCallback());
    ASSERT_TRUE(handled.Get());
  };

  profile()->GetPrefs()->SetBoolean(
      prefs::kExternalProtocolDialogShowAlwaysOpenCheckbox, true);
  const GURL https_url("https://trusted.example/");
  const GURL http_url("http://insecure.example/");

  // Missing origin, insecure origin, opaque document with precursor, and
  // invalidated initiator document all suppress the remember checkbox.
  run_request(https_url, std::nullopt);
  EXPECT_EQ(browser_controller.TakeLastShowRememberSelection(), false);

  run_request(http_url, url::Origin::Create(http_url));
  EXPECT_EQ(browser_controller.TakeLastShowRememberSelection(), false);

  run_request(GURL("data:text/html,sandboxed"), url::Origin::Create(https_url));
  EXPECT_EQ(browser_controller.TakeLastShowRememberSelection(), false);

  run_request(https_url, url::Origin::Create(https_url),
              /*use_valid_initiator_document=*/false);
  EXPECT_EQ(browser_controller.TakeLastShowRememberSelection(), false);

  // Policy disabling the checkbox hides it even for trustworthy origins.
  profile()->GetPrefs()->SetBoolean(
      prefs::kExternalProtocolDialogShowAlwaysOpenCheckbox, false);
  run_request(https_url, url::Origin::Create(https_url));
  EXPECT_EQ(browser_controller.TakeLastShowRememberSelection(), false);

  // Trustworthy origin with valid initiator document and policy enabled shows
  // the checkbox.
  profile()->GetPrefs()->SetBoolean(
      prefs::kExternalProtocolDialogShowAlwaysOpenCheckbox, true);
  run_request(https_url, url::Origin::Create(https_url));
  EXPECT_EQ(browser_controller.TakeLastShowRememberSelection(), true);
  EXPECT_EQ(browser_controller.show_intent_picker_count(), 6);
}

TEST_F(ArcExternalProtocolDialogTestUtils,
       RememberSelectionScopedToOriginAndScheme) {
  ArcIntentHelperRecorder recorder;
  RecordingBrowserController browser_controller;
  SetIconCache(std::make_unique<DeferredArcIconCache>(/*defer=*/false));
  profile()->GetPrefs()->SetBoolean(
      prefs::kExternalProtocolDialogShowAlwaysOpenCheckbox, true);

  auto run_request = [&](const GURL& page_url,
                         const url::Origin& initiating_origin,
                         const GURL& protocol_url, bool mark_arc_preferred,
                         bool use_valid_initiator_document = true) {
    CreateTab(/*started_from_arc=*/false);
    content::WebContentsTester::For(web_contents())
        ->NavigateAndCommit(page_url);
    std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers;
    handlers.push_back(Create("App", "com.example.app", "Activity",
                              /*is_preferred=*/mark_arc_preferred,
                              /*fallback_url=*/GURL()));
    handlers.push_back(Create("Other", "com.example.other", "OtherActivity",
                              /*is_preferred=*/false, /*fallback_url=*/GURL()));
    content::WeakDocumentPtr initiator_document =
        use_valid_initiator_document
            ? web_contents()->GetPrimaryMainFrame()->GetWeakDocumentPtr()
            : content::WeakDocumentPtr();
    base::test::TestFuture<bool> handled;
    RunArcExternalProtocolDialog(
        protocol_url, initiating_origin, std::move(initiator_document),
        web_contents()->GetWeakPtr(), ui::PAGE_TRANSITION_LINK,
        /*has_user_gesture=*/true, /*is_in_fenced_frame_tree=*/false,
        std::make_unique<RecordingArcIntentHelperMojo>(
            std::move(handlers), recorder.weak_factory.GetWeakPtr()),
        handled.GetCallback());
    ASSERT_TRUE(handled.Get());
  };

  const GURL trusted_url("https://trusted.example/");
  const url::Origin trusted_origin = url::Origin::Create(trusted_url);
  const GURL other_url("https://other.example/");
  const url::Origin other_origin = url::Origin::Create(other_url);

  // Accepting with should_persist saves in Chrome prefs without writing a
  // global ARC preference.
  run_request(trusted_url, trusted_origin, GURL("external-protocol:foo"),
              /*mark_arc_preferred=*/false);
  ASSERT_EQ(browser_controller.show_intent_picker_count(), 1);
  browser_controller.RunLastCallback("com.example.app",
                                     apps::PickerEntryType::kArc,
                                     apps::IntentPickerCloseReason::OPEN_APP,
                                     /*should_persist=*/true);
  EXPECT_EQ(recorder.add_preferred_package_count, 0);
  EXPECT_EQ(recorder.handle_intent_count, 1);
  EXPECT_EQ(recorder.last_handled_package, "com.example.app");

  // Same origin + same scheme auto-launches without prompting, even if the
  // checkbox policy is later disabled.
  profile()->GetPrefs()->SetBoolean(
      prefs::kExternalProtocolDialogShowAlwaysOpenCheckbox, false);
  run_request(trusted_url, trusted_origin, GURL("external-protocol:bar"),
              /*mark_arc_preferred=*/false);
  EXPECT_EQ(browser_controller.show_intent_picker_count(), 1);
  EXPECT_EQ(recorder.handle_intent_count, 2);

  // Opaque document with precursor and invalidated initiator document fail
  // closed and must prompt instead of auto-launching.
  run_request(GURL("data:text/html,sandboxed"), trusted_origin,
              GURL("external-protocol:bar"), /*mark_arc_preferred=*/true);
  EXPECT_EQ(browser_controller.show_intent_picker_count(), 2);
  EXPECT_EQ(recorder.handle_intent_count, 2);

  run_request(trusted_url, trusted_origin, GURL("external-protocol:bar"),
              /*mark_arc_preferred=*/true,
              /*use_valid_initiator_document=*/false);
  EXPECT_EQ(browser_controller.show_intent_picker_count(), 3);
  EXPECT_EQ(recorder.handle_intent_count, 2);

  // Different origin or different scheme must prompt even with ARC
  // is_preferred=true.
  run_request(other_url, other_origin, GURL("external-protocol:bar"),
              /*mark_arc_preferred=*/true);
  EXPECT_EQ(browser_controller.show_intent_picker_count(), 4);
  EXPECT_EQ(recorder.handle_intent_count, 2);

  run_request(trusted_url, trusted_origin, GURL("other-scheme:bar"),
              /*mark_arc_preferred=*/true);
  EXPECT_EQ(browser_controller.show_intent_picker_count(), 5);
  EXPECT_EQ(recorder.handle_intent_count, 2);

  // Clearing external protocol data clears the remembered ARC preference.
  ExternalProtocolHandler::ClearData(profile());
  run_request(trusted_url, trusted_origin, GURL("external-protocol:baz"),
              /*mark_arc_preferred=*/false);
  EXPECT_EQ(browser_controller.show_intent_picker_count(), 6);
  EXPECT_EQ(recorder.handle_intent_count, 2);
}
}  // namespace arc
