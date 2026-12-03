// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/url_loading/model/java_script_url_target.h"

#import <memory>
#import <optional>
#import <utility>

#import "ios/web/public/js_messaging/content_world.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"
#import "url/origin.h"
#import "url/url_constants.h"

namespace {

using JavaScriptURLTargetTest = PlatformTest;

// Creates a FakeWebState with `url`, a FakeNavigationManager, and optionally a
// main frame with `origin` in the page content world.
std::unique_ptr<web::FakeWebState> CreateWebState(
    const GURL& url,
    std::optional<url::Origin> origin) {
  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetCurrentURL(url);
  web_state->SetNavigationManager(
      std::make_unique<web::FakeNavigationManager>());
  auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
  if (origin) {
    frames_manager->AddWebFrame(web::FakeWebFrame::CreateMainWebFrame(*origin));
  }
  web_state->SetWebFramesManager(web::ContentWorld::kPageContentWorld,
                                 std::move(frames_manager));
  return web_state;
}

// Tests that a default-constructed target never matches any WebState.
TEST_F(JavaScriptURLTargetTest, DefaultConstructedNeverMatches) {
  const GURL url("https://example.com/page");
  auto web_state = CreateWebState(url, url::Origin::Create(url));

  JavaScriptURLTarget target;
  EXPECT_FALSE(target.Matches(nullptr));
  EXPECT_FALSE(target.Matches(web_state.get()));
}

// Tests that capturing from a null WebState produces a target that never
// matches.
TEST_F(JavaScriptURLTargetTest, CaptureNullNeverMatches) {
  const GURL url("https://example.com/page");
  auto web_state = CreateWebState(url, url::Origin::Create(url));

  JavaScriptURLTarget target = JavaScriptURLTarget::Capture(nullptr);
  EXPECT_FALSE(target.Matches(nullptr));
  EXPECT_FALSE(target.Matches(web_state.get()));
}

// Tests that capturing when no main frame is registered yet fails closed, even
// if a main frame becomes available later. This is an accepted limitation to
// keep the check simple (avoiding async frame and navigation observers), not a
// desired specification.
TEST_F(JavaScriptURLTargetTest, CaptureWithoutMainFrameNeverMatches) {
  const GURL url("https://example.com/page");
  auto web_state = CreateWebState(url, std::nullopt);

  JavaScriptURLTarget target = JavaScriptURLTarget::Capture(web_state.get());
  EXPECT_FALSE(target.Matches(web_state.get()));

  // Adding a main frame later still does not match.
  auto* frames_manager = static_cast<web::FakeWebFramesManager*>(
      web_state->GetPageWorldWebFramesManager());
  frames_manager->AddWebFrame(
      web::FakeWebFrame::CreateMainWebFrame(url::Origin::Create(url)));
  EXPECT_FALSE(target.Matches(web_state.get()));
}

// Tests that a captured target matches the same WebState when the page has not
// changed.
TEST_F(JavaScriptURLTargetTest, MatchesUnchangedPage) {
  const GURL url("https://example.com/page");
  auto web_state = CreateWebState(url, url::Origin::Create(url));

  JavaScriptURLTarget target = JavaScriptURLTarget::Capture(web_state.get());
  EXPECT_TRUE(target.Matches(web_state.get()));
}

// Tests that a captured target matches an unchanged page with an opaque origin
// (such as about:blank).
TEST_F(JavaScriptURLTargetTest, MatchesUnchangedOpaqueOriginPage) {
  const GURL url(url::kAboutBlankURL);
  auto web_state = CreateWebState(url, url::Origin());

  JavaScriptURLTarget target = JavaScriptURLTarget::Capture(web_state.get());
  EXPECT_TRUE(target.Matches(web_state.get()));
}

// Tests that a valid captured target does not match a null WebState.
TEST_F(JavaScriptURLTargetTest, DoesNotMatchNullWebState) {
  const GURL url("https://example.com/page");
  auto web_state = CreateWebState(url, url::Origin::Create(url));

  JavaScriptURLTarget target = JavaScriptURLTarget::Capture(web_state.get());
  EXPECT_FALSE(target.Matches(nullptr));
}

// Tests that a captured target does not match a different WebState, even when
// both tabs show the same URL and origin.
TEST_F(JavaScriptURLTargetTest,
       DoesNotMatchDifferentWebStateWithSameURLAndOrigin) {
  const GURL url("https://example.com/page");
  const url::Origin origin = url::Origin::Create(url);
  auto first_web_state = CreateWebState(url, origin);
  auto second_web_state = CreateWebState(url, origin);

  JavaScriptURLTarget target =
      JavaScriptURLTarget::Capture(first_web_state.get());
  EXPECT_FALSE(target.Matches(second_web_state.get()));
}

// Tests that a captured target does not match after the last committed URL
// changes, even within the same origin.
TEST_F(JavaScriptURLTargetTest, DoesNotMatchWhenLastCommittedURLChanged) {
  const GURL url("https://example.com/page1");
  auto web_state = CreateWebState(url, url::Origin::Create(url));

  JavaScriptURLTarget target = JavaScriptURLTarget::Capture(web_state.get());
  web_state->SetCurrentURL(GURL("https://example.com/page2"));
  EXPECT_FALSE(target.Matches(web_state.get()));
}

// Tests that a captured target does not match if the main frame's security
// origin changed while the URL stayed the same.
TEST_F(JavaScriptURLTargetTest, DoesNotMatchWhenMainFrameOriginChanged) {
  const GURL url(url::kAboutBlankURL);
  auto web_state = CreateWebState(url, url::Origin());

  JavaScriptURLTarget target = JavaScriptURLTarget::Capture(web_state.get());
  auto* frames_manager = static_cast<web::FakeWebFramesManager*>(
      web_state->GetPageWorldWebFramesManager());
  frames_manager->RemoveWebFrame(web::kMainFakeFrameId);
  frames_manager->AddWebFrame(
      web::FakeWebFrame::CreateMainWebFrame(url::Origin()));
  EXPECT_FALSE(target.Matches(web_state.get()));
}

// Tests that a captured target does not match if the main frame is removed
// after capture.
TEST_F(JavaScriptURLTargetTest, DoesNotMatchWhenMainFrameRemoved) {
  const GURL url("https://example.com/page");
  auto web_state = CreateWebState(url, url::Origin::Create(url));

  JavaScriptURLTarget target = JavaScriptURLTarget::Capture(web_state.get());
  auto* frames_manager = static_cast<web::FakeWebFramesManager*>(
      web_state->GetPageWorldWebFramesManager());
  frames_manager->RemoveWebFrame(web::kMainFakeFrameId);
  EXPECT_FALSE(target.Matches(web_state.get()));
}

// Tests that a captured target does not match while a navigation is pending,
// even when the committed URL and origin have not changed yet.
TEST_F(JavaScriptURLTargetTest, DoesNotMatchWhenNavigationPending) {
  const GURL url("https://example.com/page");
  auto web_state = CreateWebState(url, url::Origin::Create(url));

  JavaScriptURLTarget target = JavaScriptURLTarget::Capture(web_state.get());
  std::unique_ptr<web::NavigationItem> pending_item =
      web::NavigationItem::Create();
  pending_item->SetURL(GURL("https://other.example/"));
  static_cast<web::FakeNavigationManager*>(web_state->GetNavigationManager())
      ->SetPendingItem(pending_item.get());
  EXPECT_FALSE(target.Matches(web_state.get()));
}

// Tests that a captured target does not match if the WebState has no
// NavigationManager.
TEST_F(JavaScriptURLTargetTest, DoesNotMatchWhenNavigationManagerNull) {
  const GURL url("https://example.com/page");
  auto web_state = CreateWebState(url, url::Origin::Create(url));

  JavaScriptURLTarget target = JavaScriptURLTarget::Capture(web_state.get());
  web_state->SetNavigationManager(nullptr);
  EXPECT_FALSE(target.Matches(web_state.get()));
}

}  // namespace
