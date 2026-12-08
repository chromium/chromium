// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/input/cursor_manager.h"

#include <memory>
#include <optional>
#include <tuple>
#include <utility>

#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "components/input/features.h"
#include "content/browser/renderer_host/mock_render_widget_host.h"
#include "content/browser/renderer_host/render_widget_host_impl.h"
#include "content/browser/site_instance_group.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/test_browser_context.h"
#include "content/test/mock_render_widget_host_delegate.h"
#include "content/test/test_render_view_host.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/cursor/cursor.h"
#include "ui/base/cursor/mojom/cursor_type.mojom-shared.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

// CursorManager is only instantiated on Aura and Mac.
#if defined(USE_AURA) || BUILDFLAG(IS_MAC)

namespace content {

namespace {

const ui::Cursor kCursorHand(ui::mojom::CursorType::kHand);
const ui::Cursor kCursorCross(ui::mojom::CursorType::kCross);
const ui::Cursor kCursorPointer(ui::mojom::CursorType::kPointer);

ui::Cursor CreateCustomCursor(int width,
                              int height,
                              gfx::Point hotspot = gfx::Point(0, 0),
                              float image_scale_factor = 1.0f) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(width, height);
  bitmap.eraseColor(SK_ColorRED);

  return ui::Cursor::NewCustom(std::move(bitmap), hotspot, image_scale_factor);
}

const ui::Cursor kCursorCustom = CreateCustomCursor(0, 0);

class MockRenderWidgetHostViewForCursors : public TestRenderWidgetHostView {
 public:
  MockRenderWidgetHostViewForCursors(RenderWidgetHost* host, bool top_view)
      : TestRenderWidgetHostView(host) {
    if (top_view) {
      TestRenderWidgetHostView::SetBounds(gfx::Rect(0, 0, 800, 600));
      cursor_manager_ = std::make_unique<input::CursorManager>(this);
      cursor_manager_->UpdateCursorPosition(gfx::PointF(400, 300));
    }
  }

  void SetSize(const gfx::Size& size) override {
    TestRenderWidgetHostView::SetSize(size);
    if (cursor_manager_) {
      cursor_manager_->RefreshCursor();
    }
  }

  void SetBounds(const gfx::Rect& rect) override {
    TestRenderWidgetHostView::SetBounds(rect);
    if (cursor_manager_) {
      cursor_manager_->RefreshCursor();
    }
  }

  void UpdateCursor(const ui::Cursor& cursor) override {
    if (cursor_manager_) {
      cursor_manager_->UpdateCursor(this, cursor);
    } else {
      TestRenderWidgetHostView::UpdateCursor(cursor);
    }
  }

  void DisplayCursor(const ui::Cursor& cursor) override {
    current_cursor_ = cursor;
    ++display_cursor_count_;
  }

  int TakeDisplayCursorCount() {
    return std::exchange(display_cursor_count_, 0);
  }

  void UpdateTooltip(const std::u16string& tooltip_text) override {
    ++tooltip_update_count_;
  }

  int TakeTooltipUpdateCount() {
    return std::exchange(tooltip_update_count_, 0);
  }

  input::CursorManager* GetCursorManager() override {
    return cursor_manager_.get();
  }

  float GetCursorAccessibilityScaleFactor() const override {
    return cursor_accessibility_scale_factor_;
  }

  void set_cursor_accessibility_scale_factor(float scale) {
    cursor_accessibility_scale_factor_ = scale;
  }

  std::optional<int> GetCustomCursorSizeInDip() const override {
    return custom_cursor_size_in_dip_;
  }

  void set_custom_cursor_size_in_dip(std::optional<int> size) {
    custom_cursor_size_in_dip_ = size;
  }

  const ui::Cursor& cursor() { return current_cursor_; }

 private:
  ui::Cursor current_cursor_;
  int display_cursor_count_ = 0;
  int tooltip_update_count_ = 0;
  float cursor_accessibility_scale_factor_ = 1.0f;
  std::optional<int> custom_cursor_size_in_dip_;
  std::unique_ptr<input::CursorManager> cursor_manager_;
};

class CursorManagerTest : public testing::Test {
 public:
  CursorManagerTest() = default;

  CursorManagerTest(const CursorManagerTest&) = delete;
  CursorManagerTest& operator=(const CursorManagerTest&) = delete;

  void SetUp() override {
    browser_context_ = std::make_unique<TestBrowserContext>();
    process_host_ =
        std::make_unique<MockRenderProcessHost>(browser_context_.get());
    site_instance_group_ =
        base::WrapRefCounted(SiteInstanceGroup::CreateForTesting(
            browser_context_.get(), process_host_.get()));
    widget_host_ = MakeNewWidgetHost();
    top_view_ = std::make_unique<MockRenderWidgetHostViewForCursors>(
        widget_host_.get(), true);
  }

  std::unique_ptr<RenderWidgetHostImpl> MakeNewWidgetHost() {
    int32_t routing_id = process_host_->GetNextRoutingID();
    return MockRenderWidgetHost::Create(
        /*frame_tree=*/nullptr, &delegate_, site_instance_group_->GetSafeRef(),
        routing_id);
  }

  void TearDown() override {
    top_view_.reset();
    widget_host_ = nullptr;
    process_host_->Cleanup();
    site_instance_group_.reset();
    process_host_ = nullptr;
  }

 protected:
  BrowserTaskEnvironment task_environment_;

  std::unique_ptr<BrowserContext> browser_context_;
  std::unique_ptr<MockRenderProcessHost> process_host_;
  scoped_refptr<SiteInstanceGroup> site_instance_group_;
  std::unique_ptr<RenderWidgetHostImpl> widget_host_;
  std::unique_ptr<MockRenderWidgetHostViewForCursors> top_view_;

  MockRenderWidgetHostDelegate delegate_;
};

}  // namespace

// Verify basic CursorManager functionality when no OOPIFs are present.
TEST_F(CursorManagerTest, CursorOnSingleView) {
  // Simulate mouse over the top-level frame without an UpdateCursor message.
  top_view_->GetCursorManager()->UpdateViewUnderCursor(top_view_.get());

  // The view should be using the default cursor.
  EXPECT_EQ(top_view_->cursor(), ui::Cursor());

  // Update the view with a non-default cursor.
  top_view_->GetCursorManager()->UpdateCursor(top_view_.get(), kCursorHand);

  // Verify the RenderWidgetHostView now uses the correct cursor.
  EXPECT_EQ(top_view_->cursor(), kCursorHand);
}

// Verify cursor interactions between a parent frame and an out-of-process
// child frame.
TEST_F(CursorManagerTest, CursorOverChildView) {
  std::unique_ptr<RenderWidgetHostImpl> widget_host(MakeNewWidgetHost());
  std::unique_ptr<MockRenderWidgetHostViewForCursors> child_view(
      new MockRenderWidgetHostViewForCursors(widget_host.get(), false));

  // Set the child frame's cursor to a hand. This should not propagate to the
  // top-level view without the mouse moving over the child frame.
  top_view_->GetCursorManager()->UpdateCursor(child_view.get(), kCursorHand);
  EXPECT_NE(top_view_->cursor(), kCursorHand);

  // Now moving the mouse over the child frame should update the overall cursor.
  top_view_->GetCursorManager()->UpdateViewUnderCursor(child_view.get());
  EXPECT_EQ(top_view_->cursor(), kCursorHand);

  // Destruction of the child view should restore the parent frame's cursor.
  top_view_->GetCursorManager()->ViewBeingDestroyed(child_view.get());
  EXPECT_NE(top_view_->cursor(), kCursorHand);
}

// Verify interactions between two independent OOPIFs, including interleaving
// cursor updates and mouse movements. This simulates potential race
// conditions between cursor updates.
TEST_F(CursorManagerTest, CursorOverMultipleChildViews) {
  std::unique_ptr<RenderWidgetHostImpl> widget_host1(MakeNewWidgetHost());
  std::unique_ptr<MockRenderWidgetHostViewForCursors> child_view1(
      new MockRenderWidgetHostViewForCursors(widget_host1.get(), false));
  std::unique_ptr<RenderWidgetHostImpl> widget_host2(MakeNewWidgetHost());
  std::unique_ptr<MockRenderWidgetHostViewForCursors> child_view2(
      new MockRenderWidgetHostViewForCursors(widget_host2.get(), false));

  // Initialize each View to a different cursor.
  top_view_->GetCursorManager()->UpdateCursor(top_view_.get(), kCursorHand);
  top_view_->GetCursorManager()->UpdateCursor(child_view1.get(), kCursorCross);
  top_view_->GetCursorManager()->UpdateCursor(child_view2.get(),
                                              kCursorPointer);
  EXPECT_EQ(top_view_->cursor(), kCursorHand);

  // Simulate moving the mouse between child views and receiving cursor updates.
  top_view_->GetCursorManager()->UpdateViewUnderCursor(child_view1.get());
  EXPECT_EQ(top_view_->cursor(), kCursorCross);
  top_view_->GetCursorManager()->UpdateViewUnderCursor(child_view2.get());
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);

  // Simulate cursor updates to both child views and the parent view. An
  // update to child_view1 or the parent view should not change the current
  // cursor because the mouse is over child_view2.
  top_view_->GetCursorManager()->UpdateCursor(child_view1.get(), kCursorHand);
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);
  top_view_->GetCursorManager()->UpdateCursor(child_view2.get(), kCursorCross);
  EXPECT_EQ(top_view_->cursor(), kCursorCross);
  top_view_->GetCursorManager()->UpdateCursor(top_view_.get(), kCursorHand);
  EXPECT_EQ(top_view_->cursor(), kCursorCross);

  // Similarly, destroying child_view1 should have no effect on the cursor,
  // but destroying child_view2 should change it.
  top_view_->GetCursorManager()->ViewBeingDestroyed(child_view1.get());
  EXPECT_EQ(top_view_->cursor(), kCursorCross);
  top_view_->GetCursorManager()->ViewBeingDestroyed(child_view2.get());
  EXPECT_EQ(top_view_->cursor(), kCursorHand);
}

TEST_F(CursorManagerTest,
       CustomCursorDisallowedScope_CustomCursorsAreNotAllowed) {
  top_view_->GetCursorManager()->UpdateCursor(top_view_.get(), kCursorCustom);
  EXPECT_EQ(top_view_->cursor(), kCursorCustom);

  {
    auto disallow_scope =
        top_view_->GetCursorManager()->CreateDisallowCustomCursorScope(
            /*max_dimension_dips=*/0);
    EXPECT_EQ(top_view_->cursor(), kCursorPointer);
  }

  EXPECT_EQ(top_view_->cursor(), kCursorCustom);
}

TEST_F(CursorManagerTest,
       CustomCursorDisallowedScope_CustomCursorsAreNotAllowedAboveSizeLimit) {
  const ui::Cursor kCursorCustomLarge = CreateCustomCursor(20, 50);

  top_view_->GetCursorManager()->UpdateCursor(top_view_.get(),
                                              kCursorCustomLarge);
  EXPECT_EQ(top_view_->cursor(), kCursorCustomLarge);

  {
    auto disallow_scope =
        top_view_->GetCursorManager()->CreateDisallowCustomCursorScope(
            /*max_dimension_dips=*/40);
    EXPECT_EQ(top_view_->cursor(), kCursorPointer);
  }

  EXPECT_EQ(top_view_->cursor(), kCursorCustomLarge);
}

TEST_F(CursorManagerTest,
       CustomCursorDisallowedScope_CustomCursorsAreAllowedBelowSizeLimit) {
  const ui::Cursor kCursorCustomLarge = CreateCustomCursor(20, 35);

  top_view_->GetCursorManager()->UpdateCursor(top_view_.get(),
                                              kCursorCustomLarge);
  EXPECT_EQ(top_view_->cursor(), kCursorCustomLarge);

  {
    auto disallow_scope =
        top_view_->GetCursorManager()->CreateDisallowCustomCursorScope(
            /*max_dimension_dips=*/40);
    EXPECT_EQ(top_view_->cursor(), kCursorCustomLarge);
  }

  EXPECT_EQ(top_view_->cursor(), kCursorCustomLarge);
}

TEST_F(CursorManagerTest,
       CustomCursorDisallowedScope_CustomCursorSubjectToMultipleSizeLimits) {
  const ui::Cursor kCursorCustomLarge = CreateCustomCursor(20, 35);

  top_view_->GetCursorManager()->UpdateCursor(top_view_.get(),
                                              kCursorCustomLarge);
  EXPECT_EQ(top_view_->cursor(), kCursorCustomLarge);

  {
    auto disallow_scope1 =
        top_view_->GetCursorManager()->CreateDisallowCustomCursorScope(
            /*max_dimension_dips=*/40);
    EXPECT_EQ(top_view_->cursor(), kCursorCustomLarge);

    auto disallow_scope2 =
        top_view_->GetCursorManager()->CreateDisallowCustomCursorScope(
            /*max_dimension_dips=*/30);
    EXPECT_EQ(top_view_->cursor(), kCursorPointer);

    // Running the first closure leaves the restriction from the second closure
    // in place.
    disallow_scope1.RunAndReset();
    EXPECT_EQ(top_view_->cursor(), kCursorPointer);
  }

  EXPECT_EQ(top_view_->cursor(), kCursorCustomLarge);
}

TEST_F(CursorManagerTest,
       CustomCursorDisallowedScope_OtherCursorsStillAllowed) {
  top_view_->GetCursorManager()->UpdateCursor(top_view_.get(), kCursorHand);
  EXPECT_EQ(top_view_->cursor(), kCursorHand);

  {
    auto disallow_scope =
        top_view_->GetCursorManager()->CreateDisallowCustomCursorScope(
            /*max_dimension_dips=*/0);
    EXPECT_EQ(top_view_->cursor(), kCursorHand);
  }

  EXPECT_EQ(top_view_->cursor(), kCursorHand);
}

TEST_F(CursorManagerTest,
       CustomCursorDisallowedScope_CustomCursorSetDuringScope) {
  top_view_->GetCursorManager()->UpdateCursor(top_view_.get(), kCursorHand);
  EXPECT_EQ(top_view_->cursor(), kCursorHand);

  {
    auto disallow_scope =
        top_view_->GetCursorManager()->CreateDisallowCustomCursorScope(
            /*max_dimension_dips=*/0);
    EXPECT_EQ(top_view_->cursor(), kCursorHand);

    top_view_->GetCursorManager()->UpdateCursor(top_view_.get(), kCursorCustom);
    EXPECT_EQ(top_view_->cursor(), kCursorPointer);
  }

  EXPECT_EQ(top_view_->cursor(), kCursorCustom);
}

TEST_F(CursorManagerTest,
       CustomCursorDisallowedScope_CustomCursorRemovedDuringScope) {
  top_view_->GetCursorManager()->UpdateCursor(top_view_.get(), kCursorCustom);
  EXPECT_EQ(top_view_->cursor(), kCursorCustom);

  {
    auto disallow_scope =
        top_view_->GetCursorManager()->CreateDisallowCustomCursorScope(
            /*max_dimension_dips=*/0);
    EXPECT_EQ(top_view_->cursor(), kCursorPointer);

    top_view_->GetCursorManager()->UpdateCursor(top_view_.get(), kCursorHand);
    EXPECT_EQ(top_view_->cursor(), kCursorHand);
  }

  EXPECT_EQ(top_view_->cursor(), kCursorHand);
}

TEST_F(CursorManagerTest, CustomCursorDisallowedScope_MultipleScopes) {
  top_view_->GetCursorManager()->UpdateCursor(top_view_.get(), kCursorCustom);
  EXPECT_EQ(top_view_->cursor(), kCursorCustom);

  auto disallow_scope1 =
      top_view_->GetCursorManager()->CreateDisallowCustomCursorScope(
          /*max_dimension_dips=*/0);
  auto disallow_scope2 =
      top_view_->GetCursorManager()->CreateDisallowCustomCursorScope(
          /*max_dimension_dips=*/0);
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);

  disallow_scope1.RunAndReset();
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);

  auto disallow_scope3 =
      top_view_->GetCursorManager()->CreateDisallowCustomCursorScope(
          /*max_dimension_dips=*/0);
  disallow_scope2.RunAndReset();
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);

  disallow_scope3.RunAndReset();
  EXPECT_EQ(top_view_->cursor(), kCursorCustom);
}

TEST_F(CursorManagerTest, CustomCursorDisallowedScope_CustomCursorViewFocused) {
  std::unique_ptr<RenderWidgetHostImpl> widget_host(MakeNewWidgetHost());
  std::unique_ptr<MockRenderWidgetHostViewForCursors> child_view(
      new MockRenderWidgetHostViewForCursors(widget_host.get(), false));

  top_view_->GetCursorManager()->UpdateCursor(top_view_.get(), kCursorHand);
  top_view_->GetCursorManager()->UpdateCursor(child_view.get(), kCursorCustom);
  EXPECT_EQ(top_view_->cursor(), kCursorHand);

  {
    auto disallow_scope =
        top_view_->GetCursorManager()->CreateDisallowCustomCursorScope(
            /*max_dimension_dips=*/0);
    EXPECT_EQ(top_view_->cursor(), kCursorHand);

    top_view_->GetCursorManager()->UpdateViewUnderCursor(child_view.get());
    EXPECT_EQ(top_view_->cursor(), kCursorPointer);
  }

  EXPECT_EQ(top_view_->cursor(), kCursorCustom);
  top_view_->GetCursorManager()->ViewBeingDestroyed(child_view.get());
}

TEST_F(CursorManagerTest,
       CustomCursorDisallowedScope_CustomCursorViewFocusRemoved) {
  std::unique_ptr<RenderWidgetHostImpl> widget_host(MakeNewWidgetHost());
  std::unique_ptr<MockRenderWidgetHostViewForCursors> child_view(
      new MockRenderWidgetHostViewForCursors(widget_host.get(), false));

  top_view_->GetCursorManager()->UpdateCursor(top_view_.get(), kCursorHand);
  top_view_->GetCursorManager()->UpdateCursor(child_view.get(), kCursorCustom);
  top_view_->GetCursorManager()->UpdateViewUnderCursor(child_view.get());
  EXPECT_EQ(top_view_->cursor(), kCursorCustom);

  {
    auto disallow_scope =
        top_view_->GetCursorManager()->CreateDisallowCustomCursorScope(
            /*max_dimension_dips=*/0);
    EXPECT_EQ(top_view_->cursor(), kCursorPointer);

    top_view_->GetCursorManager()->UpdateViewUnderCursor(top_view_.get());
    EXPECT_EQ(top_view_->cursor(), kCursorHand);
  }

  EXPECT_EQ(top_view_->cursor(), kCursorHand);
}

TEST_F(CursorManagerTest, ViewUnderCursorOverride) {
  std::unique_ptr<RenderWidgetHostImpl> widget_host(MakeNewWidgetHost());
  auto child_view = std::make_unique<MockRenderWidgetHostViewForCursors>(
      widget_host.get(), false);

  input::CursorManager* cursor_manager = top_view_->GetCursorManager();
  cursor_manager->UpdateCursor(top_view_.get(), kCursorHand);
  cursor_manager->UpdateCursor(child_view.get(), kCursorCross);
  EXPECT_TRUE(cursor_manager->IsViewUnderCursor(top_view_.get()));
  EXPECT_EQ(top_view_->cursor(), kCursorHand);

  // Overriding the view under the cursor switches to `child_view` without
  // overwriting the underlying `view_under_cursor_`.
  cursor_manager->SetViewUnderCursorOverride(child_view.get());
  EXPECT_TRUE(cursor_manager->IsViewUnderCursor(child_view.get()));
  EXPECT_FALSE(cursor_manager->IsViewUnderCursor(top_view_.get()));
  EXPECT_EQ(top_view_->cursor(), kCursorCross);

  cursor_manager->UpdateCursor(child_view.get(), kCursorPointer);
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);

  // Clearing the override falls back to `top_view_`.
  cursor_manager->SetViewUnderCursorOverride(nullptr);
  EXPECT_TRUE(cursor_manager->IsViewUnderCursor(top_view_.get()));
  EXPECT_EQ(top_view_->cursor(), kCursorHand);

  cursor_manager->ViewBeingDestroyed(child_view.get());
}

TEST_F(CursorManagerTest,
       ViewUnderCursorOverride_OrderIndependentWithUpdateViewUnderCursor) {
  std::unique_ptr<RenderWidgetHostImpl> widget_host(MakeNewWidgetHost());
  auto child_view = std::make_unique<MockRenderWidgetHostViewForCursors>(
      widget_host.get(), false);

  input::CursorManager* cursor_manager = top_view_->GetCursorManager();
  cursor_manager->UpdateCursor(top_view_.get(), kCursorHand);
  cursor_manager->UpdateCursor(child_view.get(), kCursorCross);

  // Simulate moving from `child_view` onto an unbounded surface owned by
  // `child_view`.
  cursor_manager->UpdateViewUnderCursor(child_view.get());
  EXPECT_EQ(1, top_view_->TakeTooltipUpdateCount());
  cursor_manager->SetViewUnderCursorOverride(child_view.get());
  EXPECT_EQ(0, top_view_->TakeTooltipUpdateCount());
  EXPECT_TRUE(cursor_manager->IsViewUnderCursor(child_view.get()));
  EXPECT_EQ(top_view_->cursor(), kCursorCross);

  // Simulate the root window's mouse move arriving before the surface window's
  // mouse leave: `UpdateViewUnderCursor(top_view_)` updates the underlying
  // view, and clearing the override afterward reveals `top_view_`.
  cursor_manager->UpdateViewUnderCursor(top_view_.get());
  EXPECT_EQ(0, top_view_->TakeTooltipUpdateCount());
  EXPECT_TRUE(cursor_manager->IsViewUnderCursor(child_view.get()));
  EXPECT_EQ(top_view_->cursor(), kCursorCross);

  cursor_manager->SetViewUnderCursorOverride(nullptr);
  EXPECT_EQ(1, top_view_->TakeTooltipUpdateCount());
  EXPECT_TRUE(cursor_manager->IsViewUnderCursor(top_view_.get()));
  EXPECT_EQ(top_view_->cursor(), kCursorHand);

  cursor_manager->ViewBeingDestroyed(child_view.get());
}

TEST_F(CursorManagerTest, ViewUnderCursorOverride_ViewBeingDestroyed) {
  std::unique_ptr<RenderWidgetHostImpl> widget_host1(MakeNewWidgetHost());
  auto child_view1 = std::make_unique<MockRenderWidgetHostViewForCursors>(
      widget_host1.get(), false);
  std::unique_ptr<RenderWidgetHostImpl> widget_host2(MakeNewWidgetHost());
  auto child_view2 = std::make_unique<MockRenderWidgetHostViewForCursors>(
      widget_host2.get(), false);

  input::CursorManager* cursor_manager = top_view_->GetCursorManager();
  cursor_manager->UpdateCursor(top_view_.get(), kCursorHand);
  cursor_manager->UpdateCursor(child_view1.get(), kCursorCross);

  cursor_manager->UpdateViewUnderCursor(child_view1.get());
  // Set the override without a prior UpdateCursor/UpdateViewUnderCursor on
  // `child_view2` so SetViewUnderCursorOverride registers the observation.
  cursor_manager->SetViewUnderCursorOverride(child_view2.get());
  EXPECT_TRUE(cursor_manager->IsViewUnderCursor(child_view2.get()));
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);

  // Destroying the overridden view clears the override via its observer and
  // falls back to `child_view1`.
  child_view2.reset();
  EXPECT_TRUE(cursor_manager->IsViewUnderCursor(child_view1.get()));
  EXPECT_EQ(top_view_->cursor(), kCursorCross);

  // If both the underlying view and the override point to the destroyed view,
  // destroying it falls back to `top_view_`.
  cursor_manager->SetViewUnderCursorOverride(child_view1.get());
  cursor_manager->ViewBeingDestroyed(child_view1.get());
  EXPECT_TRUE(cursor_manager->IsViewUnderCursor(top_view_.get()));
  EXPECT_EQ(top_view_->cursor(), kCursorHand);

  // When `top_view_` shuts down while a child view is overridden (e.g.
  // deferred destruction under ScopedInputDispatchPin), `ViewBeingDestroyed`
  // clears the override and unregisters all child observations so destroying
  // the child afterward does not call back into `top_view_`.
  cursor_manager->SetViewUnderCursorOverride(child_view1.get());
  std::ignore = top_view_->TakeTooltipUpdateCount();
  cursor_manager->ViewBeingDestroyed(top_view_.get());
  child_view1.reset();
  EXPECT_EQ(0, top_view_->TakeTooltipUpdateCount());
}

TEST_F(CursorManagerTest, ViewUnderCursorOverride_CustomCursorDisallowedScope) {
  std::unique_ptr<RenderWidgetHostImpl> widget_host(MakeNewWidgetHost());
  auto child_view = std::make_unique<MockRenderWidgetHostViewForCursors>(
      widget_host.get(), false);

  input::CursorManager* cursor_manager = top_view_->GetCursorManager();
  cursor_manager->UpdateCursor(top_view_.get(), kCursorHand);
  cursor_manager->UpdateCursor(child_view.get(), kCursorCustom);
  cursor_manager->SetViewUnderCursorOverride(child_view.get());
  EXPECT_EQ(top_view_->cursor(), kCursorCustom);

  {
    auto disallow_scope = cursor_manager->CreateDisallowCustomCursorScope(
        /*max_dimension_dips=*/0);
    EXPECT_EQ(top_view_->cursor(), kCursorPointer);
  }

  EXPECT_EQ(top_view_->cursor(), kCursorCustom);
}

TEST_F(CursorManagerTest,
       CustomCursorViewportContainment_AllEdgesAndRestoration) {
  base::test::ScopedFeatureList enabled_feature(
      input::features::kCustomCursorViewportContainment);
  // 128x96 custom cursor with hotspot (64, 95) inside an 800x600 viewport.
  const ui::Cursor custom_cursor =
      CreateCustomCursor(128, 96, gfx::Point(64, 95));
  top_view_->SetSize(gfx::Size(800, 600));
  input::CursorManager* cursor_manager = top_view_->GetCursorManager();
  cursor_manager->UpdateCursorPosition(gfx::PointF(400, 300));
  std::ignore = top_view_->TakeDisplayCursorCount();

  cursor_manager->UpdateCursor(top_view_.get(), custom_cursor);
  EXPECT_EQ(top_view_->cursor(), custom_cursor);
  EXPECT_EQ(1, top_view_->TakeDisplayCursorCount());

  // Exact top-left boundary: cursor rect is [0, 128] x [0, 96]. Moving within
  // the valid region does not trigger redundant DisplayCursor() calls.
  cursor_manager->UpdateCursorPosition(gfx::PointF(64, 95));
  EXPECT_EQ(top_view_->cursor(), custom_cursor);
  EXPECT_EQ(0, top_view_->TakeDisplayCursorCount());

  // 1 DIP past top edge: extends above y=0, falls back to kPointer.
  cursor_manager->UpdateCursorPosition(gfx::PointF(64, 94));
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);
  EXPECT_EQ(1, top_view_->TakeDisplayCursorCount());

  // Moving back inside restores the custom cursor without a new UpdateCursor.
  cursor_manager->UpdateCursorPosition(gfx::PointF(64, 95));
  EXPECT_EQ(top_view_->cursor(), custom_cursor);
  EXPECT_EQ(1, top_view_->TakeDisplayCursorCount());

  // 1 DIP past left edge: extends left of x=0.
  cursor_manager->UpdateCursorPosition(gfx::PointF(63, 95));
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);

  // Exact bottom-right boundary: cursor rect is [672, 800] x [504, 600].
  cursor_manager->UpdateCursorPosition(gfx::PointF(736, 599));
  EXPECT_EQ(top_view_->cursor(), custom_cursor);

  // 1 DIP past right edge: extends past x=800.
  cursor_manager->UpdateCursorPosition(gfx::PointF(737, 599));
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);

  // 1 DIP past bottom edge: extends past y=600.
  cursor_manager->UpdateCursorPosition(gfx::PointF(736, 600));
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);

  // Stored cursor in cursor_map_ remains intact and restores in the interior.
  ui::Cursor stored_cursor;
  ASSERT_TRUE(
      cursor_manager->GetCursorForTesting(top_view_.get(), stored_cursor));
  EXPECT_EQ(stored_cursor, custom_cursor);
  cursor_manager->UpdateCursorPosition(gfx::PointF(400, 300));
  EXPECT_EQ(top_view_->cursor(), custom_cursor);

  // Disabling the rollout kill switch restores pre-patch behavior at edges.
  {
    base::test::ScopedFeatureList disabled_feature;
    disabled_feature.InitAndDisableFeature(
        input::features::kCustomCursorViewportContainment);
    cursor_manager->UpdateCursorPosition(gfx::PointF(64, 10));
    EXPECT_EQ(top_view_->cursor(), custom_cursor);
  }
  cursor_manager->RefreshCursor();
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);
}

TEST_F(CursorManagerTest,
       CustomCursorViewportContainment_PointerLeaveAndReentry) {
  base::test::ScopedFeatureList enabled_feature(
      input::features::kCustomCursorViewportContainment);
  const ui::Cursor custom_cursor =
      CreateCustomCursor(64, 64, gfx::Point(32, 32));
  top_view_->SetSize(gfx::Size(800, 600));
  input::CursorManager* cursor_manager = top_view_->GetCursorManager();

  // When no pointer position is known, non-empty web custom cursors fall back
  // to kPointer until a pointer enters the interior.
  cursor_manager->ClearCursorPosition();
  cursor_manager->UpdateCursor(top_view_.get(), custom_cursor);
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);

  cursor_manager->UpdateCursorPosition(gfx::PointF(200, 200));
  EXPECT_EQ(top_view_->cursor(), custom_cursor);

  cursor_manager->ClearCursorPosition();
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);
}

TEST_F(CursorManagerTest,
       CustomCursorViewportContainment_ScaleFactorsAndViewportResize) {
  base::test::ScopedFeatureList enabled_feature(
      input::features::kCustomCursorViewportContainment);
  top_view_->SetSize(gfx::Size(800, 600));
  input::CursorManager* cursor_manager = top_view_->GetCursorManager();

  // 96x96 px image at 3x scale = 32x32 DIPs, hotspot (93, 93) = (31, 31) DIPs.
  // Verify exact boundary at (31, 31) without reciprocal float rounding drift.
  const ui::Cursor scaled_3x =
      CreateCustomCursor(96, 96, gfx::Point(93, 93), /*image_scale_factor=*/3);
  cursor_manager->UpdateCursorPosition(gfx::PointF(31, 31));
  cursor_manager->UpdateCursor(top_view_.get(), scaled_3x);
  EXPECT_EQ(top_view_->cursor(), scaled_3x);

  cursor_manager->UpdateCursorPosition(gfx::PointF(30, 31));
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);

  // 96x96 physical bitmap at 2x image scale = 48x48 DIPs, hotspot (48, 48)
  // physical = (24, 24) DIPs.
  const ui::Cursor scaled_2x =
      CreateCustomCursor(96, 96, gfx::Point(48, 48), /*image_scale_factor=*/2);
  cursor_manager->UpdateCursorPosition(gfx::PointF(40, 40));
  cursor_manager->UpdateCursor(top_view_.get(), scaled_2x);
  EXPECT_EQ(top_view_->cursor(), scaled_2x);

  // Accessibility scale factors below 1.0f clamp to 1.0f rather than shrinking
  // the cursor: at (20, 20) the unshrunk 48x48 cursor (hotspot 24, 24) still
  // overflows (0, 0), while at (24, 24) it remains allowed.
  top_view_->set_cursor_accessibility_scale_factor(0.5f);
  cursor_manager->UpdateCursorPosition(gfx::PointF(20, 20));
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);
  cursor_manager->UpdateCursorPosition(gfx::PointF(24, 24));
  EXPECT_EQ(top_view_->cursor(), scaled_2x);
  top_view_->set_cursor_accessibility_scale_factor(1.0f);
  cursor_manager->UpdateCursorPosition(gfx::PointF(40, 40));

  // Doubling accessibility cursor magnification scales cursor to 96x96 DIPs
  // with hotspot (48, 48), so at (40, 40) it extends past (0, 0).
  top_view_->set_cursor_accessibility_scale_factor(2.0f);
  cursor_manager->RefreshCursor();
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);

  top_view_->set_cursor_accessibility_scale_factor(1.0f);
  cursor_manager->RefreshCursor();
  EXPECT_EQ(top_view_->cursor(), scaled_2x);

  // Setting a platform custom cursor target height (e.g. ChromeOS large mouse
  // cursor) to 96 DIPs also doubles the 48x48 DIP cursor to 96x96 DIPs.
  top_view_->set_custom_cursor_size_in_dip(96);
  cursor_manager->RefreshCursor();
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);

  // Combining accessibility scale (2x) and custom_cursor_size_in_dip (72 DIPs
  // = 1.5x of 48 DIPs) yields a 3x scale (144x144 DIPs, hotspot 72, 72).
  top_view_->set_cursor_accessibility_scale_factor(2.0f);
  top_view_->set_custom_cursor_size_in_dip(72);
  cursor_manager->RefreshCursor();
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);
  cursor_manager->UpdateCursorPosition(gfx::PointF(72, 72));
  EXPECT_EQ(top_view_->cursor(), scaled_2x);
  cursor_manager->UpdateCursorPosition(gfx::PointF(71, 72));
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);

  top_view_->set_cursor_accessibility_scale_factor(1.0f);
  top_view_->set_custom_cursor_size_in_dip(std::nullopt);
  cursor_manager->RefreshCursor();
  cursor_manager->UpdateCursorPosition(gfx::PointF(40, 40));
  EXPECT_EQ(top_view_->cursor(), scaled_2x);

  // Shrinking the viewport to 60x60 makes [16, 64] x [16, 64] overflow right
  // and bottom edges without any pointer movement.
  top_view_->SetSize(gfx::Size(60, 60));
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);

  // An empty root viewport suppresses non-empty web custom cursors as well.
  top_view_->SetSize(gfx::Size(0, 0));
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);

  top_view_->SetSize(gfx::Size(800, 600));
  EXPECT_EQ(top_view_->cursor(), scaled_2x);
}

TEST_F(CursorManagerTest,
       CustomCursorViewportContainment_EmptyRootViewportSuppressesCursor) {
  base::test::ScopedFeatureList enabled_feature(
      input::features::kCustomCursorViewportContainment);
  const ui::Cursor custom_cursor =
      CreateCustomCursor(32, 32, gfx::Point(16, 16));
  top_view_->SetSize(gfx::Size(0, 0));
  input::CursorManager* cursor_manager = top_view_->GetCursorManager();
  cursor_manager->UpdateCursorPosition(gfx::PointF(16, 16));

  cursor_manager->UpdateCursor(top_view_.get(), custom_cursor);
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);

  top_view_->SetSize(gfx::Size(800, 600));
  EXPECT_EQ(top_view_->cursor(), custom_cursor);
}

TEST_F(CursorManagerTest,
       CustomCursorViewportContainment_RootViewDestroyedIgnoresUpdates) {
  base::test::ScopedFeatureList enabled_feature(
      input::features::kCustomCursorViewportContainment);
  const ui::Cursor custom_cursor =
      CreateCustomCursor(64, 64, gfx::Point(32, 32));
  top_view_->SetSize(gfx::Size(800, 600));
  input::CursorManager* cursor_manager = top_view_->GetCursorManager();
  cursor_manager->UpdateCursorPosition(gfx::PointF(400, 300));
  cursor_manager->UpdateCursor(top_view_.get(), custom_cursor);
  ASSERT_EQ(top_view_->cursor(), custom_cursor);
  std::ignore = top_view_->TakeDisplayCursorCount();

  // Destroying the root view clears containment/cursor state and causes
  // subsequent updates and refreshes to be ignored without calling back into
  // `top_view_`.
  cursor_manager->ViewBeingDestroyed(top_view_.get());
  ui::Cursor stored_cursor;
  EXPECT_FALSE(cursor_manager->IsViewUnderCursor(top_view_.get()));
  EXPECT_FALSE(cursor_manager->IsViewUnderCursor(nullptr));
  EXPECT_FALSE(
      cursor_manager->GetCursorForTesting(top_view_.get(), stored_cursor));

  cursor_manager->UpdateCursorPosition(gfx::PointF(0, 0));
  cursor_manager->RefreshCursor();
  cursor_manager->UpdateCursor(top_view_.get(), custom_cursor);
  cursor_manager->UpdateBrowserCursor(top_view_.get(), custom_cursor);
  {
    auto scope = cursor_manager->CreateDisallowCustomCursorScope(32);
  }
  EXPECT_EQ(0, top_view_->TakeDisplayCursorCount());
  EXPECT_FALSE(
      cursor_manager->GetCursorForTesting(top_view_.get(), stored_cursor));
}

TEST_F(CursorManagerTest,
       CustomCursorViewportContainment_ChildViewOverrideAndBrowserCursor) {
  base::test::ScopedFeatureList enabled_feature(
      input::features::kCustomCursorViewportContainment);
  std::unique_ptr<RenderWidgetHostImpl> child_host(MakeNewWidgetHost());
  auto child_view = std::make_unique<MockRenderWidgetHostViewForCursors>(
      child_host.get(), false);

  const ui::Cursor web_custom_cursor =
      CreateCustomCursor(100, 100, gfx::Point(50, 90));
  const ui::Cursor browser_custom_cursor =
      CreateCustomCursor(150, 150, gfx::Point(25, 25));
  top_view_->SetSize(gfx::Size(800, 600));
  input::CursorManager* cursor_manager = top_view_->GetCursorManager();
  cursor_manager->UpdateCursorPosition(gfx::PointF(400, 300));

  // Child view (OOPIF) custom cursor is checked against root viewport bounds.
  cursor_manager->UpdateViewUnderCursor(child_view.get());
  cursor_manager->UpdateCursor(child_view.get(), web_custom_cursor);
  EXPECT_EQ(top_view_->cursor(), web_custom_cursor);

  cursor_manager->UpdateCursorPosition(gfx::PointF(200, 50));
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);
  cursor_manager->UpdateCursorPosition(gfx::PointF(300, 300));
  EXPECT_EQ(top_view_->cursor(), web_custom_cursor);

  // Override surface position is tracked independently of root cursor_position_
  // so a late root MouseLeave does not clobber an interior surface cursor, and
  // moving the override outside root bounds suppresses the custom cursor.
  cursor_manager->UpdateCursorPositionOverride(gfx::PointF(300, 300));
  cursor_manager->SetViewUnderCursorOverride(child_view.get());
  cursor_manager->ClearCursorPosition();
  EXPECT_EQ(top_view_->cursor(), web_custom_cursor);

  cursor_manager->UpdateCursorPositionOverride(gfx::PointF(300, -10));
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);

  // Clearing the override falls back to cleared cursor_position_ (kPointer).
  cursor_manager->SetViewUnderCursorOverride(nullptr);
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);

  // Browser-supplied custom cursors (e.g. DevTools eye-dropper / touch
  // emulation) remain allowed at (0, 0), while still respecting explicit
  // disallow scopes.
  cursor_manager->UpdateViewUnderCursor(top_view_.get());
  cursor_manager->UpdateCursorPosition(gfx::PointF(0, 0));
  cursor_manager->UpdateBrowserCursor(top_view_.get(), browser_custom_cursor);
  EXPECT_EQ(top_view_->cursor(), browser_custom_cursor);

  {
    auto disallow_scope = cursor_manager->CreateDisallowCustomCursorScope(
        /*max_dimension_dips=*/0);
    EXPECT_EQ(top_view_->cursor(), kCursorPointer);
  }
  EXPECT_EQ(top_view_->cursor(), browser_custom_cursor);

  cursor_manager->ViewBeingDestroyed(child_view.get());
}

TEST_F(CursorManagerTest, CustomCursorViewportContainment_ForwardMouseEvent) {
  base::test::ScopedFeatureList enabled_feature(
      input::features::kCustomCursorViewportContainment);
  widget_host_->SetView(top_view_.get());
  top_view_->SetSize(gfx::Size(800, 600));
  input::CursorManager* cursor_manager = top_view_->GetCursorManager();
  cursor_manager->ClearCursorPosition();

  const ui::Cursor custom_cursor =
      CreateCustomCursor(100, 100, gfx::Point(50, 50));

  // Direct RenderWidgetHost::ForwardMouseEvent (used by DevTools CDP) updates
  // CursorManager pointer coordinates.
  blink::WebMouseEvent move_interior(
      blink::WebInputEvent::Type::kMouseMove,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  move_interior.SetPositionInWidget(300, 300);
  widget_host_->ForwardMouseEvent(move_interior);

  widget_host_->SetCursor(custom_cursor);
  EXPECT_EQ(top_view_->cursor(), custom_cursor);

  blink::WebMouseEvent move_edge(
      blink::WebInputEvent::Type::kMouseMove,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  move_edge.SetPositionInWidget(300, 20);
  widget_host_->ForwardMouseEvent(move_edge);
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);
}

TEST_F(CursorManagerTest,
       CustomCursorViewportContainment_PopupWidgetAndBrowserCursor) {
  base::test::ScopedFeatureList enabled_feature(
      input::features::kCustomCursorViewportContainment);
  widget_host_->SetView(top_view_.get());
  top_view_->SetSize(gfx::Size(800, 600));
  top_view_->SetWidgetType(WidgetType::kPopup);
  top_view_->GetCursorManager()->UpdateCursorPosition(gfx::PointF(300, 300));

  const ui::Cursor custom_cursor =
      CreateCustomCursor(100, 100, gfx::Point(50, 50));

  // Start from an explicit non-pointer cursor so the kCross -> kPointer
  // replacement on WidgetType::kPopup is verified directly.
  widget_host_->SetCursor(kCursorCross);
  ASSERT_EQ(top_view_->cursor(), kCursorCross);

  // Custom cursors on WidgetType::kPopup widgets are replaced with kPointer
  // even at interior coordinates, while SetBrowserCursor remains allowed.
  widget_host_->SetCursor(custom_cursor);
  EXPECT_EQ(top_view_->cursor(), kCursorPointer);

  widget_host_->SetBrowserCursor(custom_cursor);
  EXPECT_EQ(top_view_->cursor(), custom_cursor);
}

}  // namespace content

#endif  // defined(USE_AURA) || BUILDFLAG(IS_MAC)
