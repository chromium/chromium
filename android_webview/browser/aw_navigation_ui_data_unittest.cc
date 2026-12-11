// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/aw_navigation_ui_data.h"

#include <memory>
#include <optional>

#include "components/page_load_metrics/browser/navigation_initiator.h"
#include "content/public/browser/navigation_ui_data.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace android_webview {
namespace {

constexpr page_load_metrics::NavigationInitiator kTestInitiator{
    255, "TestInitiator"};

// An `AwNavigationUIData` with `std::nullopt` preserves `std::nullopt` on
// same-navigation copy (`Clone()`) and returns `nullptr` on re-dispatch.
TEST(AwNavigationUIDataTest, NulloptInitiatorCloneAndRedispatch) {
  AwNavigationUIData ui_data(/*navigation_initiator=*/std::nullopt);
  EXPECT_EQ(std::nullopt, ui_data.navigation_initiator());

  std::unique_ptr<content::NavigationUIData> cloned = ui_data.Clone();
  ASSERT_NE(nullptr, cloned);
  EXPECT_NE(&ui_data, cloned.get());
  EXPECT_EQ(
      std::nullopt,
      static_cast<AwNavigationUIData*>(cloned.get())->navigation_initiator());

  EXPECT_EQ(nullptr, ui_data.MaybeCreateForRedispatchedNavigation());
}

// An `AwNavigationUIData` with an initiator preserves it across both
// same-navigation copy (`Clone()`) and re-dispatch.
TEST(AwNavigationUIDataTest, InitiatorSurvivesCloneAndRedispatch) {
  AwNavigationUIData ui_data(kTestInitiator);
  EXPECT_EQ(kTestInitiator, ui_data.navigation_initiator());

  std::unique_ptr<content::NavigationUIData> cloned = ui_data.Clone();
  ASSERT_NE(nullptr, cloned);
  EXPECT_NE(&ui_data, cloned.get());
  EXPECT_EQ(
      kTestInitiator,
      static_cast<AwNavigationUIData*>(cloned.get())->navigation_initiator());

  std::unique_ptr<content::NavigationUIData> redispatched =
      ui_data.MaybeCreateForRedispatchedNavigation();
  ASSERT_NE(nullptr, redispatched);
  EXPECT_NE(&ui_data, redispatched.get());
  EXPECT_EQ(kTestInitiator, static_cast<AwNavigationUIData*>(redispatched.get())
                                ->navigation_initiator());
}

}  // namespace
}  // namespace android_webview
