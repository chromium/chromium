// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/web_apps/image_carousel_view.h"

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/numerics/safe_conversions.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/browser/web_applications/web_app_screenshot_fetcher.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/animation/bounds_animator.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

namespace web_app {

namespace {

SkBitmap CreateSolidBitmap(int width, int height, SkColor color = SK_ColorRED) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(width, height);
  bitmap.eraseColor(color);
  return bitmap;
}

ui::KeyEvent CreateReturnKeyEvent() {
  return ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_RETURN, ui::EF_NONE);
}

class FakeScreenshotFetcher : public WebAppScreenshotFetcher {
 public:
  explicit FakeScreenshotFetcher(std::vector<gfx::Size> sizes,
                                 bool delay_fetch = false)
      : sizes_(std::move(sizes)), delay_fetch_(delay_fetch) {}
  ~FakeScreenshotFetcher() override = default;

  void GetScreenshot(
      int index,
      base::OnceCallback<void(SkBitmap, std::optional<std::u16string>)>
          callback) override {
    const size_t screenshot_index = base::checked_cast<size_t>(index);
    if (delay_fetch_ || delayed_indices_.contains(screenshot_index)) {
      pending_callbacks_[screenshot_index] = std::move(callback);
      return;
    }
    const gfx::Size& size = sizes_[screenshot_index];
    std::move(callback).Run(CreateSolidBitmap(size.width(), size.height()),
                            u"Screenshot");
  }

  const std::vector<gfx::Size>& GetScreenshotSizes() override { return sizes_; }

  void set_delayed_indices(base::flat_set<size_t> delayed_indices) {
    delayed_indices_ = std::move(delayed_indices);
  }

  void DeliverScreenshot(size_t index,
                         SkBitmap bitmap,
                         std::optional<std::u16string> label = u"Screenshot") {
    auto it = pending_callbacks_.find(index);
    ASSERT_NE(it, pending_callbacks_.end());
    auto callback = std::move(it->second);
    pending_callbacks_.erase(it);
    std::move(callback).Run(std::move(bitmap), std::move(label));
  }

  base::WeakPtr<WebAppScreenshotFetcher> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  std::vector<gfx::Size> sizes_;
  bool delay_fetch_ = false;
  base::flat_set<size_t> delayed_indices_;
  std::map<size_t,
           base::OnceCallback<void(SkBitmap, std::optional<std::u16string>)>>
      pending_callbacks_;
  base::WeakPtrFactory<FakeScreenshotFetcher> weak_ptr_factory_{this};
};

class ImageCarouselViewTest : public ChromeViewsTestBase {
 public:
  ImageCarouselViewTest() = default;
  ~ImageCarouselViewTest() override = default;

 protected:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    widget_->SetBounds(gfx::Rect(0, 0, 500, 300));
  }

  void TearDown() override {
    carousel_ = nullptr;
    widget_.reset();
    ChromeViewsTestBase::TearDown();
  }

  ImageCarouselView* CreateCarousel(
      base::WeakPtr<WebAppScreenshotFetcher> fetcher,
      gfx::Insets inner_container_insets = gfx::Insets()) {
    auto container = std::make_unique<views::View>();
    carousel_ = container->AddChildView(
        std::make_unique<ImageCarouselView>(fetcher, inner_container_insets));
    widget_->SetContentsView(std::move(container));
    return carousel_;
  }

  void LayoutCarousel(int width, int height = 200) {
    carousel_->SetBounds(0, 0, width, height);
    widget_->LayoutRootViewIfNecessary();
  }

  void ClickButton(views::View* button_view) {
    views::Button* button = views::AsViewClass<views::Button>(button_view);
    ASSERT_NE(button, nullptr);
    views::test::ButtonTestApi(button).NotifyClick(CreateReturnKeyEvent());
  }

  std::unique_ptr<ImageCarouselView> DetachCarousel() {
    ImageCarouselView* raw_carousel = std::exchange(carousel_, nullptr);
    return raw_carousel->parent()->RemoveChildViewT(raw_carousel);
  }

  enum class CarouselState {
    kLoading = 0,
    kScreenshot = 1,
  };

  std::vector<CarouselState> GetCarouselStates() {
    std::vector<CarouselState> states;
    views::BoxLayoutView* inner =
        carousel()->image_inner_container_for_testing();
    for (views::View* view : inner->children()) {
      if (views::IsViewClass<views::BoxLayoutView>(view)) {
        states.push_back(CarouselState::kLoading);
        continue;
      }
      CHECK(views::IsViewClass<views::ImageView>(view));
      states.push_back(CarouselState::kScreenshot);
    }
    return states;
  }

  views::Widget* widget() { return widget_.get(); }
  ImageCarouselView* carousel() { return carousel_.get(); }

 private:
  std::unique_ptr<views::Widget> widget_;
  raw_ptr<ImageCarouselView> carousel_ = nullptr;
};

TEST_F(ImageCarouselViewTest, DynamicResizeUpdatesButtonVisibility) {
  FakeScreenshotFetcher fetcher(
      {gfx::Size(400, 300), gfx::Size(400, 300), gfx::Size(400, 300)});
  CreateCarousel(fetcher.GetWeakPtr());

  // Wide container fits all 3 screenshots (3 * 240 + 2 * 8 = 736dp).
  LayoutCarousel(/*width=*/900);
  EXPECT_FALSE(carousel()->leading_button_for_testing()->GetVisible());
  EXPECT_FALSE(carousel()->trailing_button_for_testing()->GetVisible());

  // Narrowing container overflows, exposing the trailing scroll button.
  LayoutCarousel(/*width=*/400);
  EXPECT_FALSE(carousel()->leading_button_for_testing()->GetVisible());
  EXPECT_TRUE(carousel()->trailing_button_for_testing()->GetVisible());

  // Scroll right and complete the animation so `bounds().x()` is negative, then
  // widen incrementally to verify the scroll offset is preserved while still
  // in range and clamped as the container grows past the right edge.
  views::BoxLayoutView* inner = carousel()->image_inner_container_for_testing();
  const int full_width = inner->GetPreferredSize().width();
  ClickButton(carousel()->trailing_button_for_testing());
  carousel()->bounds_animator_for_testing()->Complete();
  const int scrolled_x = inner->bounds().x();
  ASSERT_LT(scrolled_x, 0);
  ASSERT_GT(scrolled_x, 450 - full_width);
  ASSERT_LT(scrolled_x, 500 - full_width);
  EXPECT_TRUE(carousel()->leading_button_for_testing()->GetVisible());

  LayoutCarousel(/*width=*/450);
  EXPECT_EQ(inner->bounds().x(), scrolled_x);
  EXPECT_TRUE(carousel()->leading_button_for_testing()->GetVisible());
  EXPECT_TRUE(carousel()->trailing_button_for_testing()->GetVisible());

  LayoutCarousel(/*width=*/500);
  EXPECT_EQ(inner->bounds().x(), 500 - full_width);
  EXPECT_TRUE(carousel()->leading_button_for_testing()->GetVisible());
  EXPECT_FALSE(carousel()->trailing_button_for_testing()->GetVisible());

  // Widening until all screenshots fit clamps `bounds().x()` cleanly to 0 and
  // hides both scroll buttons.
  LayoutCarousel(/*width=*/900);
  EXPECT_FALSE(carousel()->bounds_animator_for_testing()->IsAnimating(inner));
  EXPECT_FALSE(carousel()->leading_button_for_testing()->GetVisible());
  EXPECT_FALSE(carousel()->trailing_button_for_testing()->GetVisible());
  EXPECT_EQ(inner->bounds().x(), 0);
}

TEST_F(ImageCarouselViewTest, UsesBetweenChildSpacingWithoutChildMargins) {
  const int expected_padding = ChromeLayoutProvider::Get()->GetDistanceMetric(
      views::DISTANCE_RELATED_BUTTON_HORIZONTAL);
  FakeScreenshotFetcher fetcher({gfx::Size(400, 300), gfx::Size(400, 300)},
                                /*delay_fetch=*/true);
  CreateCarousel(fetcher.GetWeakPtr(), gfx::Insets::VH(0, 16));
  LayoutCarousel(/*width=*/400);

  views::BoxLayoutView* inner = carousel()->image_inner_container_for_testing();
  EXPECT_EQ(inner->GetBetweenChildSpacing(), expected_padding);
  ASSERT_EQ(inner->children().size(), 2u);
  for (views::View* child : inner->children()) {
    EXPECT_EQ(child->GetProperty(views::kMarginsKey), nullptr);
  }

  // Deliver screenshots and ensure the replacement `views::ImageView`s also use
  // `BoxLayout` spacing with no trailing per-child margin.
  fetcher.DeliverScreenshot(0, CreateSolidBitmap(400, 300));
  fetcher.DeliverScreenshot(1, CreateSolidBitmap(400, 300));
  widget()->LayoutRootViewIfNecessary();

  int children_width = 0;
  for (views::View* child : inner->children()) {
    EXPECT_TRUE(views::IsViewClass<views::ImageView>(child));
    EXPECT_EQ(child->GetProperty(views::kMarginsKey), nullptr);
    children_width += child->GetPreferredSize().width();
  }
  EXPECT_EQ(inner->GetPreferredSize().width(),
            children_width + expected_padding + 32);
}

TEST_F(ImageCarouselViewTest, DetachedWidgetScreenshotCallbackIsSafe) {
  FakeScreenshotFetcher fetcher({gfx::Size(400, 300)}, /*delay_fetch=*/true);
  CreateCarousel(fetcher.GetWeakPtr());
  LayoutCarousel(/*width=*/400);

  // Detach the carousel from the widget before the screenshot arrives.
  std::unique_ptr<ImageCarouselView> detached = DetachCarousel();
  EXPECT_EQ(detached->GetWidget(), nullptr);

  fetcher.DeliverScreenshot(0, CreateSolidBitmap(400, 300));

  // Throbber placeholder remains intact because the view had no widget.
  ASSERT_EQ(detached->image_inner_container_for_testing()->children().size(),
            1u);
  EXPECT_TRUE(views::IsViewClass<views::BoxLayoutView>(
      detached->image_inner_container_for_testing()->children()[0]));
}

TEST_F(ImageCarouselViewTest, NullFetcherInAddedToWidgetIsSafe) {
  auto fetcher = std::make_unique<FakeScreenshotFetcher>(
      std::vector<gfx::Size>{gfx::Size(400, 300)});
  auto carousel = std::make_unique<ImageCarouselView>(fetcher->GetWeakPtr());
  fetcher.reset();

  // Attaching after the fetcher is destroyed must not crash.
  ImageCarouselView* added = widget()->SetContentsView(std::move(carousel));
  EXPECT_EQ(added->image_inner_container_for_testing()->children().size(), 1u);
}

TEST_F(ImageCarouselViewTest, WideScreenshotScrollingDoesNotDeadlock) {
  // 2.3:1 aspect ratio screenshots scale to 414dp width at 180dp height,
  // exceeding a 408dp container width (where `container_width / image_width`
  // truncates to 0).
  FakeScreenshotFetcher fetcher({gfx::Size(460, 200), gfx::Size(460, 200)});
  CreateCarousel(fetcher.GetWeakPtr());
  LayoutCarousel(/*width=*/408);

  ASSERT_TRUE(carousel()->trailing_button_for_testing()->GetVisible());
  EXPECT_FALSE(carousel()->leading_button_for_testing()->GetVisible());

  views::BoxLayoutView* inner = carousel()->image_inner_container_for_testing();
  const int full_width = inner->GetPreferredSize().width();
  ASSERT_GT(full_width, 408);

  ClickButton(carousel()->trailing_button_for_testing());
  int first_target_x =
      carousel()->bounds_animator_for_testing()->GetTargetBounds(inner).x();
  EXPECT_LT(first_target_x, 0);
  EXPECT_TRUE(carousel()->leading_button_for_testing()->GetVisible());

  // Second trailing click reaches the clamped right edge and hides the
  // trailing button.
  ClickButton(carousel()->trailing_button_for_testing());
  int second_target_x =
      carousel()->bounds_animator_for_testing()->GetTargetBounds(inner).x();
  EXPECT_EQ(second_target_x, 408 - full_width);
  EXPECT_FALSE(carousel()->trailing_button_for_testing()->GetVisible());

  // Leading click scrolls back toward 0.
  ClickButton(carousel()->leading_button_for_testing());
  int back_target_x =
      carousel()->bounds_animator_for_testing()->GetTargetBounds(inner).x();
  EXPECT_GT(back_target_x, second_target_x);
  EXPECT_LE(back_target_x, 0);
}

TEST_F(ImageCarouselViewTest, ContentFitsContainerClampsToZero) {
  FakeScreenshotFetcher fetcher({gfx::Size(300, 300)});
  CreateCarousel(fetcher.GetWeakPtr());
  LayoutCarousel(/*width=*/600);

  views::BoxLayoutView* inner = carousel()->image_inner_container_for_testing();
  ASSERT_LT(inner->GetPreferredSize().width(), 600);

  ClickButton(carousel()->trailing_button_for_testing());
  EXPECT_EQ(
      carousel()->bounds_animator_for_testing()->GetTargetBounds(inner).x(), 0);
  EXPECT_FALSE(carousel()->leading_button_for_testing()->GetVisible());
  EXPECT_FALSE(carousel()->trailing_button_for_testing()->GetVisible());

  ClickButton(carousel()->leading_button_for_testing());
  EXPECT_EQ(
      carousel()->bounds_animator_for_testing()->GetTargetBounds(inner).x(), 0);
  EXPECT_FALSE(carousel()->leading_button_for_testing()->GetVisible());
  EXPECT_FALSE(carousel()->trailing_button_for_testing()->GetVisible());
}

TEST_F(ImageCarouselViewTest,
       ActiveAnimationPreservedAndOffsetClampedOnLateLoad) {
  FakeScreenshotFetcher fetcher(
      {gfx::Size(400, 300), gfx::Size(400, 300), gfx::Size(400, 300)},
      /*delay_fetch=*/true);
  CreateCarousel(fetcher.GetWeakPtr());
  LayoutCarousel(/*width=*/400);

  views::BoxLayoutView* inner = carousel()->image_inner_container_for_testing();
  ClickButton(carousel()->trailing_button_for_testing());
  ASSERT_TRUE(carousel()->bounds_animator_for_testing()->IsAnimating(inner));
  const int target_x =
      carousel()->bounds_animator_for_testing()->GetTargetBounds(inner).x();
  ASSERT_LT(target_x, 0);
  EXPECT_TRUE(carousel()->leading_button_for_testing()->GetVisible());

  // A layout pass triggered without resizing or changing `image_container_`
  // children (such as button visibility layout) must preserve the animation.
  carousel()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  EXPECT_TRUE(carousel()->bounds_animator_for_testing()->IsAnimating(inner));
  EXPECT_EQ(
      carousel()->bounds_animator_for_testing()->GetTargetBounds(inner).x(),
      target_x);
  EXPECT_TRUE(carousel()->leading_button_for_testing()->GetVisible());

  // A late screenshot arrival replaces a child and invalidates
  // `image_container_`, canceling the active scroll animation while preserving
  // `target_x` rather than resetting to `x = 0`.
  fetcher.DeliverScreenshot(0, CreateSolidBitmap(400, 300));
  widget()->LayoutRootViewIfNecessary();
  EXPECT_FALSE(carousel()->bounds_animator_for_testing()->IsAnimating(inner));
  EXPECT_EQ(
      carousel()->bounds_animator_for_testing()->GetTargetBounds(inner).x(),
      target_x);
  EXPECT_EQ(inner->bounds().x(), target_x);
  EXPECT_TRUE(carousel()->leading_button_for_testing()->GetVisible());
  EXPECT_TRUE(carousel()->trailing_button_for_testing()->GetVisible());

  // Scroll to the right edge, then deliver a narrower screenshot so the total
  // width shrinks; the scroll offset must clamp to the new right edge instead
  // of leaving an empty gap.
  ClickButton(carousel()->trailing_button_for_testing());
  carousel()->bounds_animator_for_testing()->Complete();
  const int width_before_narrow_load = inner->GetPreferredSize().width();
  ASSERT_EQ(inner->bounds().x(), 400 - width_before_narrow_load);
  ASSERT_FALSE(carousel()->trailing_button_for_testing()->GetVisible());

  fetcher.DeliverScreenshot(1, CreateSolidBitmap(200, 300));
  widget()->LayoutRootViewIfNecessary();
  const int width_after_narrow_load = inner->GetPreferredSize().width();
  ASSERT_LT(width_after_narrow_load, width_before_narrow_load);
  EXPECT_EQ(inner->bounds().x(), 400 - width_after_narrow_load);
  EXPECT_TRUE(carousel()->leading_button_for_testing()->GetVisible());
  EXPECT_FALSE(carousel()->trailing_button_for_testing()->GetVisible());
}

TEST_F(ImageCarouselViewTest,
       DelayedScreenshotOverflowUpdatesButtonVisibility) {
  // Two square placeholders (180dp each + 8dp spacing = 368dp) fit within the
  // 400dp container, so both scroll buttons start hidden.
  FakeScreenshotFetcher fetcher({gfx::Size(200, 200), gfx::Size(200, 200)},
                                /*delay_fetch=*/true);
  CreateCarousel(fetcher.GetWeakPtr());
  LayoutCarousel(/*width=*/400);

  views::BoxLayoutView* inner = carousel()->image_inner_container_for_testing();
  ASSERT_LE(inner->GetPreferredSize().width(), 400);
  EXPECT_FALSE(carousel()->leading_button_for_testing()->GetVisible());
  EXPECT_FALSE(carousel()->trailing_button_for_testing()->GetVisible());

  // Delivering a wider bitmap (460x200 scales to 414dp wide) causes the
  // carousel to overflow the container and exposes `trailing_button_`.
  fetcher.DeliverScreenshot(0, CreateSolidBitmap(460, 200));
  widget()->LayoutRootViewIfNecessary();
  EXPECT_GT(inner->GetPreferredSize().width(), 400);
  EXPECT_FALSE(carousel()->leading_button_for_testing()->GetVisible());
  EXPECT_TRUE(carousel()->trailing_button_for_testing()->GetVisible());
}

TEST_F(ImageCarouselViewTest, RapidClicksAdvanceFromTargetBounds) {
  FakeScreenshotFetcher fetcher({gfx::Size(400, 300), gfx::Size(400, 300),
                                 gfx::Size(400, 300), gfx::Size(400, 300)});
  CreateCarousel(fetcher.GetWeakPtr());
  LayoutCarousel(/*width=*/400);

  views::BoxLayoutView* inner = carousel()->image_inner_container_for_testing();
  ClickButton(carousel()->trailing_button_for_testing());
  const int first_target_x =
      carousel()->bounds_animator_for_testing()->GetTargetBounds(inner).x();
  ASSERT_LT(first_target_x, 0);

  // Clicking again before the first animation finishes advances from
  // `first_target_x` rather than current `bounds().x() == 0`.
  ClickButton(carousel()->trailing_button_for_testing());
  const int second_target_x =
      carousel()->bounds_animator_for_testing()->GetTargetBounds(inner).x();
  EXPECT_LT(second_target_x, first_target_x);
}

TEST_F(ImageCarouselViewTest, EmptyBitmapLeavesThrobberIntact) {
  FakeScreenshotFetcher fetcher({gfx::Size(400, 300)}, /*delay_fetch=*/true);
  CreateCarousel(fetcher.GetWeakPtr());
  LayoutCarousel(/*width=*/400);

  fetcher.DeliverScreenshot(0, SkBitmap(), std::nullopt);
  widget()->LayoutRootViewIfNecessary();

  ASSERT_EQ(carousel()->image_inner_container_for_testing()->children().size(),
            1u);
  EXPECT_TRUE(views::IsViewClass<views::BoxLayoutView>(
      carousel()->image_inner_container_for_testing()->children()[0]));
}

TEST_F(ImageCarouselViewTest, PendingScreenshots) {
  FakeScreenshotFetcher fetcher(
      {gfx::Size(400, 300), gfx::Size(400, 300), gfx::Size(400, 300)},
      /*delay_fetch=*/true);
  CreateCarousel(fetcher.GetWeakPtr());
  LayoutCarousel(/*width=*/400);

  EXPECT_EQ(GetCarouselStates(),
            std::vector<CarouselState>({CarouselState::kLoading,
                                        CarouselState::kLoading,
                                        CarouselState::kLoading}));
}

TEST_F(ImageCarouselViewTest, PartialScreenshots) {
  FakeScreenshotFetcher fetcher(
      {gfx::Size(400, 300), gfx::Size(400, 300), gfx::Size(400, 300)});
  fetcher.set_delayed_indices({1});
  CreateCarousel(fetcher.GetWeakPtr());
  LayoutCarousel(/*width=*/400);

  EXPECT_EQ(GetCarouselStates(),
            std::vector<CarouselState>({CarouselState::kScreenshot,
                                        CarouselState::kLoading,
                                        CarouselState::kScreenshot}));
}

TEST_F(ImageCarouselViewTest, PendingScreenshotsDelay) {
  FakeScreenshotFetcher fetcher(
      {gfx::Size(400, 300), gfx::Size(400, 300), gfx::Size(400, 300)});
  fetcher.set_delayed_indices({2});
  CreateCarousel(fetcher.GetWeakPtr());
  LayoutCarousel(/*width=*/400);

  EXPECT_EQ(GetCarouselStates(),
            std::vector<CarouselState>({CarouselState::kScreenshot,
                                        CarouselState::kScreenshot,
                                        CarouselState::kLoading}));

  fetcher.DeliverScreenshot(2, CreateSolidBitmap(400, 300));
  widget()->LayoutRootViewIfNecessary();

  EXPECT_EQ(GetCarouselStates(),
            std::vector<CarouselState>({CarouselState::kScreenshot,
                                        CarouselState::kScreenshot,
                                        CarouselState::kScreenshot}));
}

}  // namespace

}  // namespace web_app
