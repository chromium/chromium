// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/favicon/favicon_java_script_feature.h"

#import <Foundation/Foundation.h>

#import <optional>
#import <vector>

#import "base/scoped_observation.h"
#import "base/test/ios/wait_util.h"
#import "ios/web/public/favicon/favicon_url.h"
#import "ios/web/public/js_messaging/script_message.h"
#import "ios/web/public/js_messaging/script_message_value.h"
#import "ios/web/public/test/web_test_with_web_state.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_observer.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "url/gurl.h"
#import "url/origin.h"

using base::test::ios::kWaitForActionTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;

namespace web {
namespace {

constexpr char kPageUrl[] = "https://chromium.test/page.html";
NSString* const kEvilIconUrl = @"https://attacker.test/evil.png";

// Observes `FaviconUrlUpdated` notifications from a `WebState`.
class TestFaviconUrlObserver : public WebStateObserver {
 public:
  TestFaviconUrlObserver() = default;
  TestFaviconUrlObserver(const TestFaviconUrlObserver&) = delete;
  TestFaviconUrlObserver& operator=(const TestFaviconUrlObserver&) = delete;

  void Reset() {
    update_count_ = 0;
    candidates_.clear();
  }

  int update_count() const { return update_count_; }
  const std::vector<FaviconURL>& candidates() const { return candidates_; }

  // WebStateObserver:
  void FaviconUrlUpdated(WebState* web_state,
                         const std::vector<FaviconURL>& candidates) override {
    update_count_++;
    candidates_ = candidates;
  }

 private:
  int update_count_ = 0;
  std::vector<FaviconURL> candidates_;
};

// Builds a `ScriptMessageValue` payload containing a single `<link rel=icon>`
// entry.
ScriptMessageValue CreateFaviconListBody(NSString* href) {
  return ScriptMessageValue(@[ @{@"href" : href, @"rel" : @"icon"} ]);
}

}  // namespace

class FaviconJavaScriptFeatureTest : public WebTestWithWebState {
 protected:
  void SetUp() override {
    WebTestWithWebState::SetUp();
    scoped_observation_.Observe(web_state());
  }

  void TearDown() override {
    scoped_observation_.Reset();
    WebTestWithWebState::TearDown();
  }

  // Loads an empty HTML page at `url`, waits for its initial favicon update,
  // and resets `observer_` so subsequent assertions only observe synthetic
  // messages.
  void LoadEmptyPageAndWaitForInitialFavicon(const GURL& url) {
    LoadHtml(@"<html></html>", url);
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForActionTimeout, ^{
      return observer_.update_count() > 0;
    }));
    observer_.Reset();
  }

  void DispatchScriptMessage(const ScriptMessage& message) {
    feature_.ScriptMessageReceived(web_state(), message);
  }

  TestFaviconUrlObserver* observer() { return &observer_; }

 private:
  FaviconJavaScriptFeature feature_;
  TestFaviconUrlObserver observer_;
  base::ScopedObservation<WebState, WebStateObserver> scoped_observation_{
      &observer_};
};

// Tests that a stale cross-origin `FaviconUrlsHandler` message (e.g., from an
// outgoing document delivered after a cross-origin navigation commits) is
// discarded and does not poison the currently committed page.
TEST_F(FaviconJavaScriptFeatureTest, IgnoresCrossOriginMessage) {
  LoadEmptyPageAndWaitForInitialFavicon(GURL("https://victim.test/page.html"));

  const GURL attacker_url("https://attacker.test/evil.html");
  ScriptMessage stale_message(CreateFaviconListBody(kEvilIconUrl),
                              /*is_user_interacting=*/false,
                              /*is_main_frame=*/true, attacker_url,
                              url::Origin::Create(attacker_url));
  DispatchScriptMessage(stale_message);

  EXPECT_EQ(0, observer()->update_count());
  EXPECT_TRUE(observer()->candidates().empty());
}

// Tests that a main-frame `FaviconUrlsHandler` message from the same origin as
// the committed document is accepted.
TEST_F(FaviconJavaScriptFeatureTest, AcceptsSameOriginMessage) {
  const GURL page_url(kPageUrl);
  LoadEmptyPageAndWaitForInitialFavicon(page_url);

  const GURL icon_url("https://chromium.test/custom.png");
  ScriptMessage message(
      CreateFaviconListBody(@"https://chromium.test/custom.png"),
      /*is_user_interacting=*/false,
      /*is_main_frame=*/true, page_url, url::Origin::Create(page_url));
  DispatchScriptMessage(message);

  EXPECT_EQ(1, observer()->update_count());
  ASSERT_EQ(1U, observer()->candidates().size());
  EXPECT_EQ(icon_url, observer()->candidates()[0].icon_url);
}

// Tests that an empty favicon list with no `request_url` derives the default
// `/favicon.ico` fallback from the committed URL.
TEST_F(FaviconJavaScriptFeatureTest,
       DerivesDefaultFaviconFromCommittedUrlWhenBodyIsEmpty) {
  const GURL page_url(kPageUrl);
  LoadEmptyPageAndWaitForInitialFavicon(page_url);

  ScriptMessage message(ScriptMessageValue(@[]),
                        /*is_user_interacting=*/false,
                        /*is_main_frame=*/true,
                        /*request_url=*/std::nullopt,
                        url::Origin::Create(page_url));
  DispatchScriptMessage(message);

  EXPECT_EQ(1, observer()->update_count());
  ASSERT_EQ(1U, observer()->candidates().size());
  EXPECT_EQ(GURL("https://chromium.test/favicon.ico"),
            observer()->candidates()[0].icon_url);
}

// Tests that a subframe `FaviconUrlsHandler` message is ignored even if it is
// same-origin with the committed document.
TEST_F(FaviconJavaScriptFeatureTest, IgnoresSubframeMessage) {
  const GURL page_url(kPageUrl);
  LoadEmptyPageAndWaitForInitialFavicon(page_url);

  ScriptMessage subframe_message(
      CreateFaviconListBody(@"https://chromium.test/subframe.png"),
      /*is_user_interacting=*/false,
      /*is_main_frame=*/false, page_url, url::Origin::Create(page_url));
  DispatchScriptMessage(subframe_message);

  EXPECT_EQ(0, observer()->update_count());
  EXPECT_TRUE(observer()->candidates().empty());
}

// Tests that a main-frame `FaviconUrlsHandler` message with an opaque origin is
// ignored.
TEST_F(FaviconJavaScriptFeatureTest, IgnoresOpaqueOriginMessage) {
  const GURL page_url(kPageUrl);
  LoadEmptyPageAndWaitForInitialFavicon(page_url);

  ScriptMessage opaque_message(CreateFaviconListBody(kEvilIconUrl),
                               /*is_user_interacting=*/false,
                               /*is_main_frame=*/true, page_url, url::Origin());
  DispatchScriptMessage(opaque_message);

  EXPECT_EQ(0, observer()->update_count());
  EXPECT_TRUE(observer()->candidates().empty());
}

}  // namespace web
