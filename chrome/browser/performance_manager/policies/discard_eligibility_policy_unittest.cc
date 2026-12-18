// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/performance_manager/policies/discard_eligibility_policy.h"

#include <memory>
#include <string>
#include <utility>

#include "base/strings/string_number_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/performance_manager/policies/policy_features.h"
#include "chrome/browser/performance_manager/test_support/page_discarding_utils.h"
#include "components/performance_manager/public/decorators/page_live_state_decorator.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace performance_manager::policies {

using DiscardReason = DiscardEligibilityPolicy::DiscardReason;
using CanDiscardResult::kDisallowed;
using CanDiscardResult::kEligible;
using CanDiscardResult::kProtected;
using performance_manager::testing::ExpectCanDiscardDisallowedAllReasons;
using performance_manager::testing::ExpectCanDiscardEligible;
using performance_manager::testing::ExpectCanDiscardEligibleAllReasons;
using performance_manager::testing::ExpectCanDiscardProtected;
using ::testing::Contains;
using ::testing::Return;

TEST(PageNodeSortProxyTest, Order) {
  auto absolute_time = [](int seconds) {
    return base::TimeTicks() + base::Seconds(seconds);
  };

  // Disabled tab is never discarded over focused tabs.
  EXPECT_TRUE(
      PageNodeSortProxy(nullptr, kProtected, true, true, absolute_time(10)) <
      PageNodeSortProxy(nullptr, kDisallowed, false, false, absolute_time(1)));
  // Focused tab is more important than visible & non-focused tab.
  EXPECT_TRUE(
      PageNodeSortProxy(nullptr, kProtected, true, false, absolute_time(10)) <
      PageNodeSortProxy(nullptr, kProtected, true, true, absolute_time(1)));
  // Visible tab is more important than protected & non-visible tab.
  EXPECT_TRUE(
      PageNodeSortProxy(nullptr, kProtected, false, false, absolute_time(10)) <
      PageNodeSortProxy(nullptr, kProtected, true, false, absolute_time(1)));
  // Protected tab is more important than non-protected tab.
  EXPECT_TRUE(
      PageNodeSortProxy(nullptr, kEligible, false, false, absolute_time(10)) <
      PageNodeSortProxy(nullptr, kProtected, false, false, absolute_time(1)));

  // Compare disabled tabs.
  EXPECT_TRUE(
      PageNodeSortProxy(nullptr, kDisallowed, false, false, absolute_time(1)) <
      PageNodeSortProxy(nullptr, kDisallowed, false, false, absolute_time(10)));
  // Sort visible tabs based on `last_visibility_change_time_`.
  // TODO(crbug.com/391243672): use focus status change instead of
  // last_visible_.
  EXPECT_TRUE(
      PageNodeSortProxy(nullptr, kProtected, true, false, absolute_time(1)) <
      PageNodeSortProxy(nullptr, kProtected, true, false, absolute_time(10)));
  // Sort protected tabs based on `last_visibility_change_time_`.
  EXPECT_TRUE(
      PageNodeSortProxy(nullptr, kProtected, false, false, absolute_time(1)) <
      PageNodeSortProxy(nullptr, kProtected, false, false, absolute_time(10)));
  // Sort non-protected tabs based on `last_visibility_change_time_`.
  EXPECT_TRUE(
      PageNodeSortProxy(nullptr, kEligible, false, false, absolute_time(1)) <
      PageNodeSortProxy(nullptr, kEligible, false, false, absolute_time(10)));
}

class DiscardEligibilityPolicyTest
    : public testing::GraphTestHarnessWithDiscardablePage {
 public:
  DiscardEligibilityPolicyTest() = default;
  ~DiscardEligibilityPolicyTest() override = default;
  DiscardEligibilityPolicyTest(const DiscardEligibilityPolicyTest& other) =
      delete;
  DiscardEligibilityPolicyTest& operator=(const DiscardEligibilityPolicyTest&) =
      delete;

  void SetUp() override {
    testing::GraphTestHarnessWithDiscardablePage::SetUp();
  }

  void TearDown() override {
    testing::GraphTestHarnessWithDiscardablePage::TearDown();
  }

  // Helper to update the url of `page` and `frame` (or the default page_node()
  // and frame_node() on nullptr). In production a real navigation will notify
  // both.
  void SetPageAndFrameUrl(const GURL& url,
                          PageNodeImpl* page = nullptr,
                          FrameNodeImpl* frame = nullptr) {
    SetPageAndFrameUrlWithMimeType(url, "text/html", page, frame);
  }

  // Helper to update the url and Content-Type of `page` and `frame` (or the
  // default page_node() and frame_node() on nullptr). In production a real
  // navigation will notify both.
  void SetPageAndFrameUrlWithMimeType(const GURL& url,
                                      const std::string& mime_type,
                                      PageNodeImpl* page = nullptr,
                                      FrameNodeImpl* frame = nullptr) {
    page = page ? page : page_node();
    frame = frame ? frame : frame_node();
    page->OnMainFrameNavigationCommitted(
        false, base::TimeTicks::Now(), page->GetNavigationID() + 1, url,
        mime_type, /* notification_permission_status=*/
        blink::mojom::PermissionStatus::ASK);
    frame->OnNavigationCommitted(url, url::Origin::Create(url),
                                 /*same_document=*/false,
                                 /*is_served_from_back_forward_cache=*/false);
  }
};

TEST_F(DiscardEligibilityPolicyTest, TestCanDiscardMultipleActiveMainFrames) {
  // Multiple main frames can transiently be marked "active" during a frame
  // swap. Make sure CanDiscard works around it. (See comment on
  // `PageNode::GetPrimaryMainFrameNode()`.)
  TestNodeWrapper<FrameNodeImpl> other_frame_node =
      CreateFrameNodeAutoId(process_node(), page_node());

  // frame_node() is created with a URL. `other_frame_node` starts without.
  ASSERT_FALSE(frame_node()->GetURL().is_empty());
  ASSERT_TRUE(frame_node()->IsActive());
  ASSERT_TRUE(other_frame_node->GetURL().is_empty());
  ASSERT_TRUE(other_frame_node->IsActive());

  // An arbitrary active frame will be returned by GetPrimaryMainFrameNode().
  // Make sure the page can be discarded even if the one without a url is
  // returned. Discarding is only blocked if neither have a url.
  ExpectCanDiscardEligibleAllReasons(page_node());

  SetPageAndFrameUrl(GURL(), page_node(), frame_node());

  ASSERT_TRUE(frame_node()->GetURL().is_empty());
  ASSERT_TRUE(frame_node()->IsActive());
  ASSERT_TRUE(other_frame_node->GetURL().is_empty());
  ASSERT_TRUE(other_frame_node->IsActive());

  ExpectCanDiscardProtected(page_node(),
                            {DiscardReason::URGENT, DiscardReason::PROACTIVE,
                             DiscardReason::SUGGESTED},
                            CannotDiscardReason::kInvalidURL);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});

  SetPageAndFrameUrl(GURL("https://foo.com"), page_node(),
                     other_frame_node.get());

  ASSERT_TRUE(frame_node()->GetURL().is_empty());
  ASSERT_TRUE(frame_node()->IsActive());
  ASSERT_FALSE(other_frame_node->GetURL().is_empty());
  ASSERT_TRUE(other_frame_node->IsActive());

  ExpectCanDiscardEligibleAllReasons(page_node());
}

TEST_F(DiscardEligibilityPolicyTest, TestCannotDiscardVisiblePage) {
  page_node()->SetIsVisible(true);
  ExpectCanDiscardProtected(
      page_node(),
      {DiscardReason::URGENT, DiscardReason::PROACTIVE,
       DiscardReason::SUGGESTED, DiscardReason::FROZEN_WITH_GROWING_MEMORY},
      CannotDiscardReason::kVisible);
  ExpectCanDiscardEligible(page_node(), {DiscardReason::EXTERNAL});
}

TEST_F(DiscardEligibilityPolicyTest, TestCannotDiscardAudiblePage) {
  page_node()->SetIsAudible(true);
  // Ensure that the discard is being blocked because audio is playing, not
  // because GetAudibleState().last_change_time is recent.
  task_env().FastForwardBy(kTabAudioProtectionTime * 2);
  ExpectCanDiscardProtected(page_node(),
                            {DiscardReason::URGENT, DiscardReason::PROACTIVE,
                             DiscardReason::SUGGESTED},
                            CannotDiscardReason::kAudible);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});
}

TEST_F(DiscardEligibilityPolicyTest,
       TestCannotDiscardPageWithDiscardAttemptMarker) {
  DiscardEligibilityPolicy::AddDiscardAttemptMarker(page_node());

  // When `kIgnoreDiscardAttemptMarker` is disabled, the marker disallows
  // discarding.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(kIgnoreDiscardAttemptMarker);
    ExpectCanDiscardDisallowedAllReasons(
        page_node(), CannotDiscardReason::kDiscardAttempted);
  }

  // When `kIgnoreDiscardAttemptMarker` is enabled, the marker is ignored.
  {
    base::test::ScopedFeatureList feature_list(kIgnoreDiscardAttemptMarker);
    ExpectCanDiscardEligibleAllReasons(page_node());
  }
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(DiscardEligibilityPolicyTest, TestCannotDiscardRecentlyAudiblePage) {
  page_node()->SetIsAudible(true);
  page_node()->SetIsAudible(false);

  ExpectCanDiscardProtected(page_node(),
                            {DiscardReason::URGENT, DiscardReason::PROACTIVE,
                             DiscardReason::SUGGESTED},
                            CannotDiscardReason::kRecentlyAudible);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});
}
#endif

TEST_F(DiscardEligibilityPolicyTest, TestCanDiscardNeverAudiblePage) {
  // Ensure that if a page node is created without ever becoming audible, it
  // isn't marked as "recently playing audio". MakePageNodeDiscardable() which
  // is run on the default page_node() overrides audio properties, so need to
  // create a new page node and make it discardable by hand.
  TestNodeWrapper<PageNodeImpl> new_page_node = CreateNode<PageNodeImpl>();
  new_page_node->SetType(PageType::kTab);
  TestNodeWrapper<FrameNodeImpl> new_frame_node =
      CreateFrameNodeAutoId(process_node(), new_page_node.get());
  new_page_node->SetIsVisible(false);
  const GURL kUrl("https://example.com");
  new_page_node->OnMainFrameNavigationCommitted(
      false, base::TimeTicks::Now(), 42, kUrl, "text/html",
      /* notification_permission_status=*/blink::mojom::PermissionStatus::ASK);
  new_frame_node->OnNavigationCommitted(
      kUrl, url::Origin::Create(kUrl), /*same_document=*/false,
      /*is_served_from_back_forward_cache=*/false);

  EXPECT_FALSE(new_page_node->IsAudible());

  // Use a short `minimum_time_in_background` so that the page is discardable
  // but still created inside kTabAudioProtectionTime. It should NOT be blocked
  // from discarding due to kTabAudioProtectionTime.
  constexpr base::TimeDelta kMinTimeInBackground = kTabAudioProtectionTime / 2;
  task_env().FastForwardBy(kMinTimeInBackground);

  ExpectCanDiscardEligibleAllReasons(new_page_node.get(),
                                     /*ignore_recent_visibility=*/true);
}

#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)
TEST_F(DiscardEligibilityPolicyTest,
       TestCannotDiscardRecentlyVisiblePageUnlessExplicitlyRequested) {
  page_node()->SetIsVisible(true);
  page_node()->SetIsVisible(false);
  AdvanceClock(internal::kNonVisiblePagesUrgentProtectionTime -
               base::Seconds(1));

  ExpectCanDiscardProtected(page_node(),
                            {DiscardReason::URGENT, DiscardReason::PROACTIVE,
                             DiscardReason::SUGGESTED},
                            CannotDiscardReason::kRecentlyVisible);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});

  AdvanceClock(base::Seconds(1));

  ExpectCanDiscardEligibleAllReasons(page_node());
}
#endif

TEST_F(DiscardEligibilityPolicyTest, TestCannotDiscardPdf) {
  SetPageAndFrameUrlWithMimeType(GURL("https://foo.com/doc.pdf"),
                                 "application/pdf");

  ExpectCanDiscardProtected(page_node(),
                            {DiscardReason::URGENT, DiscardReason::PROACTIVE,
                             DiscardReason::SUGGESTED},
                            CannotDiscardReason::kPdf);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});
}

TEST_F(DiscardEligibilityPolicyTest, TestCannotDiscardPageWithoutMainFrame) {
  ResetFrameNode();

  ExpectCanDiscardDisallowedAllReasons(page_node(),
                                       CannotDiscardReason::kNoMainFrame);
}

TEST_F(DiscardEligibilityPolicyTest, TestCannotDiscardPageAlreadyDiscarded) {
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(page_node())
      ->SetIsDiscardedForTesting(true);

  ExpectCanDiscardDisallowedAllReasons(page_node(),
                                       CannotDiscardReason::kAlreadyDiscarded);
}

TEST_F(DiscardEligibilityPolicyTest, TestCannotDiscardExtension) {
  SetPageAndFrameUrl(GURL("chrome-extension://foo"));

  ExpectCanDiscardProtected(page_node(),
                            {DiscardReason::URGENT, DiscardReason::PROACTIVE,
                             DiscardReason::SUGGESTED},
                            CannotDiscardReason::kNotWebOrInternal);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});
}

TEST_F(DiscardEligibilityPolicyTest, TestCannotDiscardPageWithInvalidURL) {
  SetPageAndFrameUrl(GURL("foo42"));

  ExpectCanDiscardProtected(page_node(),
                            {DiscardReason::URGENT, DiscardReason::PROACTIVE,
                             DiscardReason::SUGGESTED},
                            CannotDiscardReason::kInvalidURL);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});
}

TEST_F(DiscardEligibilityPolicyTest,
       TestCannotDiscardPageProtectedByExtension) {
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(page_node())
      ->SetIsAutoDiscardableForTesting(false);

  ExpectCanDiscardProtected(page_node(),
                            {DiscardReason::URGENT, DiscardReason::PROACTIVE,
                             DiscardReason::SUGGESTED},
                            CannotDiscardReason::kExtensionProtected);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});
}

TEST_F(DiscardEligibilityPolicyTest, TestCannotDiscardPageCapturingVideo) {
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(page_node())
      ->SetIsCapturingVideoForTesting(true);

  ExpectCanDiscardProtected(page_node(),
                            {DiscardReason::URGENT, DiscardReason::PROACTIVE,
                             DiscardReason::SUGGESTED},
                            CannotDiscardReason::kCapturingVideo);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});
}

TEST_F(DiscardEligibilityPolicyTest, TestCannotDiscardPageCapturingAudio) {
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(page_node())
      ->SetIsCapturingAudioForTesting(true);

  ExpectCanDiscardProtected(page_node(),
                            {DiscardReason::URGENT, DiscardReason::PROACTIVE,
                             DiscardReason::SUGGESTED},
                            CannotDiscardReason::kCapturingAudio);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});
}

TEST_F(DiscardEligibilityPolicyTest, TestCannotDiscardPageBeingMirrored) {
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(page_node())
      ->SetIsBeingMirroredForTesting(true);

  ExpectCanDiscardProtected(page_node(),
                            {DiscardReason::URGENT, DiscardReason::PROACTIVE,
                             DiscardReason::SUGGESTED},
                            CannotDiscardReason::kBeingMirrored);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});
}

TEST_F(DiscardEligibilityPolicyTest, TestCannotDiscardPageCapturingWindow) {
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(page_node())
      ->SetIsCapturingWindowForTesting(true);

  ExpectCanDiscardProtected(page_node(),
                            {DiscardReason::URGENT, DiscardReason::PROACTIVE,
                             DiscardReason::SUGGESTED},
                            CannotDiscardReason::kCapturingWindow);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});
}

TEST_F(DiscardEligibilityPolicyTest, TestCannotDiscardPageCapturingDisplay) {
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(page_node())
      ->SetIsCapturingDisplayForTesting(true);

  ExpectCanDiscardProtected(page_node(),
                            {DiscardReason::URGENT, DiscardReason::PROACTIVE,
                             DiscardReason::SUGGESTED},
                            CannotDiscardReason::kCapturingDisplay);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});
}

TEST_F(DiscardEligibilityPolicyTest,
       TestCannotDiscardPageConnectedToBluetoothDevice) {
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(page_node())
      ->SetIsConnectedToBluetoothDeviceForTesting(true);

  ExpectCanDiscardProtected(page_node(),
                            {DiscardReason::URGENT, DiscardReason::PROACTIVE,
                             DiscardReason::SUGGESTED},
                            CannotDiscardReason::kConnectedToBluetooth);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});
}

TEST_F(DiscardEligibilityPolicyTest, TestCannotDiscardIsConnectedToUSBDevice) {
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(page_node())
      ->SetIsConnectedToUSBDeviceForTesting(true);

  ExpectCanDiscardProtected(page_node(),
                            {DiscardReason::URGENT, DiscardReason::PROACTIVE,
                             DiscardReason::SUGGESTED},
                            CannotDiscardReason::kConnectedToUSB);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});
}

TEST_F(DiscardEligibilityPolicyTest,
       TestCannotDiscardPageWithFormInteractions) {
  frame_node()->SetHadFormInteraction();

  ExpectCanDiscardProtected(page_node(),
                            {DiscardReason::URGENT, DiscardReason::PROACTIVE,
                             DiscardReason::SUGGESTED},
                            CannotDiscardReason::kFormInteractions);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});
}

TEST_F(DiscardEligibilityPolicyTest, TestCannotDiscardPageWithUserEdits) {
  frame_node()->SetHadUserEdits();

  ExpectCanDiscardProtected(page_node(),
                            {DiscardReason::URGENT, DiscardReason::PROACTIVE,
                             DiscardReason::SUGGESTED},
                            CannotDiscardReason::kUserEdits);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});
}

TEST_F(DiscardEligibilityPolicyTest, TestCannotDiscardActiveTab) {
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(page_node())
      ->SetIsActiveTabForTesting(true);

  ExpectCanDiscardProtected(page_node(),
                            {DiscardReason::URGENT, DiscardReason::PROACTIVE,
                             DiscardReason::SUGGESTED},
                            CannotDiscardReason::kActiveTab);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});
}

TEST_F(DiscardEligibilityPolicyTest,
       TestCannotProactivelyDiscardWithNotificationPermission) {
  // The page is discardable if notification permission is denied.
  page_node()->OnNotificationPermissionStatusChange(
      blink::mojom::PermissionStatus::DENIED);

  ExpectCanDiscardEligibleAllReasons(page_node());

  // The page is discardable if notification permission is granted.
  page_node()->OnNotificationPermissionStatusChange(
      blink::mojom::PermissionStatus::GRANTED);

  ExpectCanDiscardEligible(page_node(), {DiscardReason::URGENT});
  ExpectCanDiscardProtected(
      page_node(), {DiscardReason::PROACTIVE, DiscardReason::SUGGESTED},
      CannotDiscardReason::kNotificationsEnabled);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});
}

TEST_F(DiscardEligibilityPolicyTest, TestCannotDiscardPageOnNoDiscardList) {
  // static_cast page_node() because it's declared as a PageNodeImpl which hides
  // the members it overrides from PageNode.
  const auto* page = static_cast<const PageNode*>(page_node());
  DiscardEligibilityPolicy::GetFromGraph(graph())
      ->SetNoDiscardPatternsForProfile(page->GetBrowserContextID(),
                                       {"youtube.com"});
  SetPageAndFrameUrl(GURL("https://www.youtube.com"));

  ExpectCanDiscardProtected(page_node(),
                            {DiscardReason::URGENT, DiscardReason::PROACTIVE,
                             DiscardReason::SUGGESTED},
                            CannotDiscardReason::kOptedOut);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});

  SetPageAndFrameUrl(GURL("https://www.example.com"));

  ExpectCanDiscardEligibleAllReasons(page_node());

  // Changing the no discard list rebuilds the matcher
  DiscardEligibilityPolicy::GetFromGraph(graph())
      ->SetNoDiscardPatternsForProfile(page->GetBrowserContextID(),
                                       {"google.com"});
  SetPageAndFrameUrl(GURL("https://www.youtube.com"));

  ExpectCanDiscardEligibleAllReasons(page_node());

  SetPageAndFrameUrl(GURL("https://www.google.com"));

  ExpectCanDiscardProtected(page_node(),
                            {DiscardReason::URGENT, DiscardReason::PROACTIVE,
                             DiscardReason::SUGGESTED},
                            CannotDiscardReason::kOptedOut);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});

  // Setting the no discard list to empty makes all URLs discardable again.
  DiscardEligibilityPolicy::GetFromGraph(graph())
      ->SetNoDiscardPatternsForProfile(page->GetBrowserContextID(), {});
  SetPageAndFrameUrl(GURL("https://www.google.com"));

  ExpectCanDiscardEligibleAllReasons(page_node());
}

TEST_F(DiscardEligibilityPolicyTest, TestCannotDiscardPinnedTab) {
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(page_node())
      ->SetIsPinnedTabForTesting(true);

  ExpectCanDiscardProtected(page_node(),
                            {DiscardReason::URGENT, DiscardReason::PROACTIVE,
                             DiscardReason::SUGGESTED},
                            CannotDiscardReason::kPinnedTab);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});
}

TEST_F(DiscardEligibilityPolicyTest, TestCannotDiscardWithDevToolsOpen) {
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(page_node())
      ->SetIsDevToolsOpenForTesting(true);

  ExpectCanDiscardProtected(page_node(),
                            {DiscardReason::URGENT, DiscardReason::PROACTIVE,
                             DiscardReason::SUGGESTED},
                            CannotDiscardReason::kDevToolsOpen);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});
}

TEST_F(DiscardEligibilityPolicyTest,
       TestCannotProactivelyDiscardAfterUpdatedTitleOrFaviconInBackground) {
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(page_node())
      ->SetUpdatedTitleOrFaviconInBackgroundForTesting(true);

  ExpectCanDiscardEligible(page_node(), {DiscardReason::URGENT});
  ExpectCanDiscardProtected(
      page_node(), {DiscardReason::PROACTIVE, DiscardReason::SUGGESTED},
      CannotDiscardReason::kBackgroundActivity);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});
}

TEST_F(DiscardEligibilityPolicyTest, TestCannotDiscardWithPictureInPicture) {
  page_node()->SetHasPictureInPicture(true);

  ExpectCanDiscardProtected(page_node(),
                            {DiscardReason::URGENT, DiscardReason::PROACTIVE,
                             DiscardReason::SUGGESTED},
                            CannotDiscardReason::kPictureInPicture);
  ExpectCanDiscardEligible(
      page_node(),
      {DiscardReason::EXTERNAL, DiscardReason::FROZEN_WITH_GROWING_MEMORY});
}

TEST_F(DiscardEligibilityPolicyTest, TestAlwaysDiscardForTesting) {
  DiscardEligibilityPolicy::GetFromGraph(graph())
      ->set_always_discard_for_testing(true);
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(page_node())
      ->SetIsActiveTabForTesting(true);

  ExpectCanDiscardEligibleAllReasons(page_node());
}

TEST_F(DiscardEligibilityPolicyTest, RecordsDiscardDecisionMetrics) {
  base::HistogramTester histogram_tester;

  // Set the page as visible so that the discard attempt is rejected.
  page_node()->SetIsVisible(true);

  // Create a vector to capture the reasons.
  std::vector<CannotDiscardReason> reasons;

  const auto* policy = DiscardEligibilityPolicy::GetFromGraph(graph());

  // Pass the address of 'reasons' instead of nullptr
  policy->CanDiscard(page_node(), DiscardReason::URGENT,
                     /*ignore_recent_visibility=*/true, &reasons);

  histogram_tester.ExpectBucketCount(
      "PerformanceManager.Discarding.DecisionResult",
      CanDiscardResult::kProtected, 1);

  histogram_tester.ExpectBucketCount(
      "PerformanceManager.Discarding.DecisionResult.Urgent",
      CanDiscardResult::kProtected, 1);

  histogram_tester.ExpectBucketCount(
      "PerformanceManager.Discarding.ProtectionReason",
      CannotDiscardReason::kVisible, 1);
}

}  // namespace performance_manager::policies
