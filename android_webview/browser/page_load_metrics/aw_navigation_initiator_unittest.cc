// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/page_load_metrics/aw_navigation_initiator.h"

#include <optional>

#include "components/page_load_metrics/browser/navigation_initiator.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace aw_navigation_initiator {
namespace {

TEST(AwNavigationInitiatorTest, FromIdResolvesKnownAndUnknownIds) {
  EXPECT_EQ(kWebViewLoadUrl, FromId(kWebViewLoadUrl.id()));
  EXPECT_EQ(kWebViewNavigate, FromId(kWebViewNavigate.id()));
  EXPECT_EQ(std::nullopt,
            FromId(page_load_metrics::navigation_initiator::kOther.id()));
  EXPECT_EQ(std::nullopt, FromId(999));
}

}  // namespace
}  // namespace aw_navigation_initiator
