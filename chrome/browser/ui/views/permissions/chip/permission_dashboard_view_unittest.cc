// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/permissions/chip/permission_dashboard_view.h"

#include <memory>
#include <optional>

#include "base/i18n/test/scoped_rtl_for_testing.h"
#include "chrome/browser/ui/views/permissions/chip/permission_chip_view.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/rrect_f.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

using PermissionDashboardViewTest = ChromeViewsTestBase;

TEST_F(PermissionDashboardViewTest, DividerAndRequestChipMirrorForRTL) {
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  PermissionDashboardView* dashboard_view =
      widget->SetContentsView(std::make_unique<PermissionDashboardView>());

  PermissionChipView* indicator = dashboard_view->GetIndicatorChip();
  PermissionChipView* request = dashboard_view->GetRequestChip();
  views::View* divider = dashboard_view->GetDividerView();
  ASSERT_TRUE(indicator);
  ASSERT_TRUE(request);
  ASSERT_TRUE(divider);

  // The divider paints a hardcoded directional arc, so its canvas must flip
  // in RTL UI to face the mirrored request chip.
  EXPECT_TRUE(divider->GetFlipCanvasOnPaintForRTLUI());

  dashboard_view->SetVisible(true);
  indicator->SetVisible(true);
  request->SetVisible(true);
  request->SetBounds(0, 0, 100, 24);
  ASSERT_TRUE(divider->GetVisible());

  // In LTR, the request chip sits to the right of the divider: its inner left
  // corners are square and its outer right corners are rounded.
  {
    base::i18n::ScopedRTLForTesting scoped_ltr(false);
    dashboard_view->UpdateDividerViewVisibility();
    std::optional<gfx::RRectF> ltr_rrect =
        views::HighlightPathGenerator::GetRoundRectForView(request);
    ASSERT_TRUE(ltr_rrect.has_value());
    EXPECT_EQ(ltr_rrect->GetCornerRadii(gfx::RRectF::Corner::kUpperLeft).x(),
              0.0f);
    EXPECT_EQ(ltr_rrect->GetCornerRadii(gfx::RRectF::Corner::kLowerLeft).x(),
              0.0f);
    EXPECT_GT(ltr_rrect->GetCornerRadii(gfx::RRectF::Corner::kUpperRight).x(),
              0.0f);
    EXPECT_GT(ltr_rrect->GetCornerRadii(gfx::RRectF::Corner::kLowerRight).x(),
              0.0f);
  }

  // In RTL, the request chip sits to the left of the divider: its outer left
  // corners must be rounded and its inner right corners must be square.
  {
    base::i18n::ScopedRTLForTesting scoped_rtl(true);
    dashboard_view->UpdateDividerViewVisibility();
    std::optional<gfx::RRectF> rtl_rrect =
        views::HighlightPathGenerator::GetRoundRectForView(request);
    ASSERT_TRUE(rtl_rrect.has_value());
    EXPECT_GT(rtl_rrect->GetCornerRadii(gfx::RRectF::Corner::kUpperLeft).x(),
              0.0f);
    EXPECT_GT(rtl_rrect->GetCornerRadii(gfx::RRectF::Corner::kLowerLeft).x(),
              0.0f);
    EXPECT_EQ(rtl_rrect->GetCornerRadii(gfx::RRectF::Corner::kUpperRight).x(),
              0.0f);
    EXPECT_EQ(rtl_rrect->GetCornerRadii(gfx::RRectF::Corner::kLowerRight).x(),
              0.0f);
  }
}
