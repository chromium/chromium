// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_load_metrics/browser/navigation_initiator.h"

#include <cstdint>

#include "components/page_load_metrics/browser/observers/page_load_metrics_observer_content_test_harness.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/test/navigation_simulator.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace page_load_metrics {

namespace {

inline constexpr NavigationInitiator kTestEmbedderInitiator{200,
                                                            "TestEmbedder"};
inline constexpr NavigationInitiator kTestHolderInitiator{201, "TestHolder"};

}  // namespace

// Test harness for `GetNavigationInitiator()` routing and precedence.
// Real `DidStartNavigation()` timing with upfront `NavigationUIData` is
// covered by embedder tests (e.g. `PageLoadMetricsInitializeTest`).
class NavigationInitiatorTest
    : public PageLoadMetricsObserverContentTestHarness {};

// Verifies `GetNavigationInitiator()` routes through
// `MetricsWebContentsObserver` to the embedder interface for the given
// `NavigationHandle` and takes precedence over `NavigationInitiatorHolder`.
TEST_F(NavigationInitiatorTest, EmbedderInitiatorTakesPrecedenceOverHolder) {
  auto nav1 = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://example.com/"), web_contents());
  nav1->Start();

  ASSERT_NE(nullptr, nav1->GetNavigationHandle());
  const int64_t nav1_id = nav1->GetNavigationHandle()->GetNavigationId();
  tester()->SetNavigationInitiator(nav1_id, kTestEmbedderInitiator);
  EXPECT_EQ(kTestEmbedderInitiator,
            GetNavigationInitiator(*nav1->GetNavigationHandle()));

  NavigationInitiatorHolder::AttacherCallback(kTestHolderInitiator)
      .Run(*nav1->GetNavigationHandle());
  EXPECT_EQ(kTestEmbedderInitiator,
            GetNavigationInitiator(*nav1->GetNavigationHandle()));

  // A different navigation whose ID is not registered must not receive
  // `nav1`'s embedder initiator.
  auto nav2 = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://example.com/other"), web_contents());
  nav2->SetTransition(ui::PAGE_TRANSITION_RELOAD);
  nav2->Start();

  ASSERT_NE(nullptr, nav2->GetNavigationHandle());
  ASSERT_NE(nav1_id, nav2->GetNavigationHandle()->GetNavigationId());
  EXPECT_EQ(navigation_initiator::kReload,
            GetNavigationInitiator(*nav2->GetNavigationHandle()));
}

// Verifies `GetNavigationInitiator()` falls back to `NavigationInitiatorHolder`
// and `ui::PageTransition` when the embedder returns `std::nullopt`.
TEST_F(NavigationInitiatorTest, FallsBackToHolderAndPageTransition) {
  auto nav = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://example.com/"), web_contents());
  nav->SetTransition(ui::PAGE_TRANSITION_RELOAD);
  nav->Start();

  ASSERT_NE(nullptr, nav->GetNavigationHandle());
  EXPECT_EQ(navigation_initiator::kReload,
            GetNavigationInitiator(*nav->GetNavigationHandle()));

  NavigationInitiatorHolder::AttacherCallback(kTestHolderInitiator)
      .Run(*nav->GetNavigationHandle());
  EXPECT_EQ(kTestHolderInitiator,
            GetNavigationInitiator(*nav->GetNavigationHandle()));
}

}  // namespace page_load_metrics
