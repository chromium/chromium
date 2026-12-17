// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/page_load_metrics/chrome_navigation_initiator.h"

#include <optional>

#include "testing/gtest/include/gtest/gtest.h"

namespace chrome_navigation_initiator {
namespace {

TEST(ChromeNavigationInitiatorTest, FromIdResolvesKnownAndUnknownIds) {
  EXPECT_EQ(kBookmarkBar, FromId(kBookmarkBar.id()));
  EXPECT_EQ(kNewTabPage, FromId(kNewTabPage.id()));
  EXPECT_EQ(kOmniboxDirectUrlInput, FromId(kOmniboxDirectUrlInput.id()));
  EXPECT_EQ(kOmniboxDefaultSearchEngine,
            FromId(kOmniboxDefaultSearchEngine.id()));
  EXPECT_EQ(kContextMenuSearch, FromId(kContextMenuSearch.id()));
  EXPECT_EQ(kContextMenuOpenLink, FromId(kContextMenuOpenLink.id()));
  EXPECT_EQ(kNewTabPageRealbox, FromId(kNewTabPageRealbox.id()));
  EXPECT_EQ(kChromeCustomTabs, FromId(kChromeCustomTabs.id()));
  EXPECT_EQ(kOmniboxAiMode, FromId(kOmniboxAiMode.id()));
  EXPECT_EQ(kNewTabPageAiMode, FromId(kNewTabPageAiMode.id()));
  // 0 is `page_load_metrics::navigation_initiator::kOther` in
  // //components/page_load_metrics, not a //chrome initiator.
  EXPECT_EQ(std::nullopt, FromId(0));
  EXPECT_EQ(std::nullopt, FromId(999));
}

}  // namespace
}  // namespace chrome_navigation_initiator
