// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_region_select_overlay.h"

#include <memory>
#include <string>
#include <vector>

#include "base/i18n/rtl.h"
#include "base/memory/raw_ptr.h"
#include "base/test/icu_test_util.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/vector_icons/vector_icons.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkRect.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_provider_key.h"
#include "ui/color/color_variant.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/display/test/test_screen.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/style/platform_style.h"
#include "ui/views/test/views_drawing_test_utils.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

#if defined(USE_AURA)
#include "ui/aura/window.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "ui/base/test/scoped_fake_full_keyboard_access.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "ui/base/win/internal_constants.h"
#include "ui/views/win/hwnd_util.h"
#endif

namespace omnibox_everywhere {

namespace {

// Overrides the active Screen instance for the scope of a test and restores
// the original instance installed by ChromeViewsTestBase upon destruction.
class ScopedScreenOverride {
 public:
  explicit ScopedScreenOverride(display::Screen* new_screen)
      : old_screen_(display::Screen::SetScreenInstance(nullptr)) {
    display::Screen::SetScreenInstance(new_screen);
  }
  ~ScopedScreenOverride() {
    display::Screen::SetScreenInstance(nullptr);
    if (old_screen_) {
      display::Screen::SetScreenInstance(old_screen_);
    }
  }

 private:
  raw_ptr<display::Screen> old_screen_;
};

#if BUILDFLAG(IS_MAC)
constexpr int kExpectedTopMargin = 56;
#else
constexpr int kExpectedTopMargin = 28;
#endif  // BUILDFLAG(IS_MAC)
constexpr int kExpectedCloseButtonSize = 36;
constexpr int kExpectedCloseButtonHorizontalMargin = 26;
// Vertically centered with the 40px instruction toast chip.
constexpr int kExpectedCloseButtonTop = kExpectedTopMargin + 2;

}  // namespace

class OmniboxEverywhereRegionSelectOverlayTest : public ChromeViewsTestBase {
 public:
  using RegionCaptureSource =
      OmniboxEverywhereRegionSelectOverlay::RegionCaptureSource;
  using RegionSelectDisplaysParams =
      OmniboxEverywhereRegionSelectOverlay::RegionSelectDisplaysParams;
  using RegionSelectDisplaysResult =
      OmniboxEverywhereRegionSelectOverlay::RegionSelectDisplaysResult;
  using Outcome = RegionSelectDisplaysResult::Outcome;

  OmniboxEverywhereRegionSelectOverlayTest() = default;
  ~OmniboxEverywhereRegionSelectOverlayTest() override = default;

  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    test_screen_ = std::make_unique<display::test::TestScreen>(
        /*create_display=*/false, /*register_screen=*/false);
    screen_override_ =
        std::make_unique<ScopedScreenOverride>(test_screen_.get());
    SetDisplays({display::Display(1, gfx::Rect(0, 0, 100, 100))});
  }

  void TearDown() override {
    screen_override_.reset();
    test_screen_.reset();
    ChromeViewsTestBase::TearDown();
  }

  void SetDisplays(const std::vector<display::Display>& displays,
                   size_t primary_index = 0) {
    // Remove non-primary displays first because `DisplayList::RemoveDisplay()`
    // requires the primary display to be removed last.
    if (const auto list = test_screen_->display_list().displays();
        !list.empty()) {
      const int64_t primary_id = test_screen_->GetPrimaryDisplay().id();
      for (const auto& d : list) {
        if (d.id() != primary_id) {
          test_screen_->display_list().RemoveDisplay(d.id());
        }
      }
      test_screen_->display_list().RemoveDisplay(primary_id);
    }
    if (primary_index < displays.size()) {
      test_screen_->display_list().AddDisplay(
          displays[primary_index], display::DisplayList::Type::PRIMARY);
    }
    for (size_t i = 0; i < displays.size(); ++i) {
      if (i != primary_index) {
        test_screen_->display_list().AddDisplay(
            displays[i], display::DisplayList::Type::NOT_PRIMARY);
      }
    }
  }

  void SetCursorScreenPoint(const gfx::Point& point) {
    test_screen_->set_cursor_screen_point(point);
  }

  SkBitmap CreateTestBitmap(int width = 100,
                            int height = 100,
                            SkColor color = SK_ColorBLUE) {
    SkBitmap bitmap;
    bitmap.allocN32Pixels(width, height);
    bitmap.eraseColor(color);
    return bitmap;
  }

  SkBitmap CreateSplitColorBitmap(int width,
                                  int height,
                                  int split_x,
                                  SkColor color1,
                                  SkColor color2) {
    SkBitmap bitmap;
    bitmap.allocN32Pixels(width, height);
    bitmap.eraseColor(color1);
    bitmap.eraseArea(SkIRect::MakeLTRB(split_x, 0, width, height), color2);
    return bitmap;
  }

  void StartMouseDrag(views::View* view,
                      const gfx::Point& start,
                      const gfx::Point& current) {
    ui::MouseEvent press(ui::EventType::kMousePressed, start, start,
                         base::TimeTicks::Now(), ui::EF_LEFT_MOUSE_BUTTON,
                         ui::EF_LEFT_MOUSE_BUTTON);
    view->OnMousePressed(press);

    ui::MouseEvent drag(ui::EventType::kMouseDragged, current, current,
                        base::TimeTicks::Now(), ui::EF_LEFT_MOUSE_BUTTON,
                        ui::EF_LEFT_MOUSE_BUTTON);
    view->OnMouseDragged(drag);
  }

  void ReleaseMouseDrag(views::View* view, const gfx::Point& end) {
    ui::MouseEvent release(ui::EventType::kMouseReleased, end, end,
                           base::TimeTicks::Now(), ui::EF_LEFT_MOUSE_BUTTON,
                           ui::EF_LEFT_MOUSE_BUTTON);
    view->OnMouseReleased(release);
  }

  void SimulateMouseDrag(views::View* view,
                         const gfx::Point& start,
                         const gfx::Point& end) {
    StartMouseDrag(view, start, end);
    ReleaseMouseDrag(view, end);
  }

  void SimulateMouseClick(views::View* view, const gfx::Point& point) {
    ui::MouseEvent press(ui::EventType::kMousePressed, point, point,
                         base::TimeTicks::Now(), ui::EF_LEFT_MOUSE_BUTTON,
                         ui::EF_LEFT_MOUSE_BUTTON);
    view->OnMousePressed(press);

    ui::MouseEvent release(ui::EventType::kMouseReleased, point, point,
                           base::TimeTicks::Now(), ui::EF_LEFT_MOUSE_BUTTON,
                           ui::EF_LEFT_MOUSE_BUTTON);
    view->OnMouseReleased(release);
  }

  // Clicks `button` through `widget`'s root view, verifying `button` is the
  // hit-test target so a stray overlay click cannot satisfy the test.
  void ClickButton(views::Widget* widget, views::Button* button) {
    gfx::Point point = button->GetLocalBounds().CenterPoint();
    views::View::ConvertPointToWidget(button, &point);
    EXPECT_EQ(widget->GetRootView()->GetEventHandlerForPoint(point), button);

    ui::MouseEvent press(ui::EventType::kMousePressed, point, point,
                         base::TimeTicks::Now(), ui::EF_LEFT_MOUSE_BUTTON,
                         ui::EF_LEFT_MOUSE_BUTTON);
    widget->OnMouseEvent(&press);

    ui::MouseEvent release(ui::EventType::kMouseReleased, point, point,
                           base::TimeTicks::Now(), ui::EF_LEFT_MOUSE_BUTTON,
                           ui::EF_LEFT_MOUSE_BUTTON);
    widget->OnMouseEvent(&release);
  }

  views::Button* GetCloseButton(views::Widget* widget) const {
    return views::ElementTrackerViews::GetInstance()
        ->GetUniqueViewAs<views::Button>(
            OmniboxEverywhereRegionSelectOverlay::kCloseButtonElementId,
            views::ElementTrackerViews::GetContextForWidget(widget));
  }

  // Dispatches a key event through `widget`'s `FocusManager` before falling
  // through to `Widget::OnKeyEvent()`, matching real native widget dispatch so
  // `SkipDefaultKeyEventProcessing()` and accelerators are exercised.
  void SendKeyEvent(views::Widget* widget,
                    ui::KeyboardCode key_code,
                    int flags = ui::EF_NONE,
                    ui::EventType type = ui::EventType::kKeyPressed) {
    ui::KeyEvent event(type, key_code, flags);
    if (!widget->GetFocusManager()->OnKeyEvent(event)) {
      return;
    }
    widget->OnKeyEvent(&event);
  }

  // Verifies Tab cycles forward through `expected_order` and wraps back to
  // `expected_order[0]`, and Shift+Tab traverses the exact reverse order.
  void ExpectTabFocusCycle(const std::vector<views::View*>& expected_order) {
    ASSERT_FALSE(expected_order.empty());
    const size_t count = expected_order.size();
    views::View* current = expected_order[0];
    ASSERT_TRUE(current->HasFocus());
    ASSERT_TRUE(current->GetWidget()->IsActive());

    auto step = [&](views::View* next, bool reverse) {
      SendKeyEvent(current->GetWidget(), ui::VKEY_TAB,
                   reverse ? ui::EF_SHIFT_DOWN : ui::EF_NONE);
      EXPECT_FALSE(current->HasFocus());
      EXPECT_TRUE(next->GetWidget()->IsActive());
      EXPECT_TRUE(next->HasFocus());
      current = next;
    };

    for (size_t i = 1; i <= count; ++i) {
      step(expected_order[i % count], /*reverse=*/false);
    }
    for (size_t i = count; i > 0; --i) {
      step(expected_order[i - 1], /*reverse=*/true);
    }
  }

  void ExpectDragIgnoresTab(
      views::View* dragging_view,
      views::View* other_focusable,
      const base::test::TestFuture<const RegionSelectDisplaysResult&>& future) {
    views::Widget* widget = dragging_view->GetWidget();
    auto expect_pinned = [&]() {
      EXPECT_FALSE(future.IsReady());
      EXPECT_TRUE(dragging_view->HasFocus());
      EXPECT_FALSE(other_focusable->HasFocus());
    };
    expect_pinned();
    SendKeyEvent(widget, ui::VKEY_TAB);
    expect_pinned();
    SendKeyEvent(widget, ui::VKEY_TAB, ui::EF_SHIFT_DOWN);
    expect_pinned();
  }

  views::Button* GetShareButton(views::Widget* access_widget) {
    return views::ElementTrackerViews::GetInstance()
        ->GetUniqueViewAs<views::Button>(
            OmniboxEverywhereRegionSelectOverlay::kShareScreenButtonElementId,
            views::ElementTrackerViews::GetContextForWidget(access_widget));
  }

  // Creates an overlay that shows a screenshot on display 1 and a bubble on
  // display 2, which has no screenshot yet.
  std::unique_ptr<OmniboxEverywhereRegionSelectOverlay> CreateOverlayWithBubble(
      OmniboxEverywhereRegionSelectOverlay::RegionSelectDisplaysCallback
          callback) {
    SetDisplays({display::Display(1, gfx::Rect(0, 0, 800, 600)),
                 display::Display(2, gfx::Rect(800, 0, 800, 600))});

    RegionSelectDisplaysParams params;
    params.screenshots.emplace(1, CreateTestBitmap(800, 600, SK_ColorGREEN));
    return OmniboxEverywhereRegionSelectOverlay::CreateForDisplays(
        params, std::move(callback), GetContext());
  }

  void SimulateGestureDrag(views::View* view,
                           const gfx::Point& start,
                           const gfx::Point& end) {
    ui::GestureEvent tap_down(
        start.x(), start.y(), ui::EF_NONE, base::TimeTicks::Now(),
        ui::GestureEventDetails(ui::EventType::kGestureTapDown));
    view->OnGestureEvent(&tap_down);

    ui::GestureEvent tap_cancel(
        start.x(), start.y(), ui::EF_NONE, base::TimeTicks::Now(),
        ui::GestureEventDetails(ui::EventType::kGestureTapCancel));
    view->OnGestureEvent(&tap_cancel);

    ui::GestureEvent begin(
        start.x(), start.y(), ui::EF_NONE, base::TimeTicks::Now(),
        ui::GestureEventDetails(ui::EventType::kGestureScrollBegin));
    view->OnGestureEvent(&begin);

    ui::GestureEvent update(
        end.x(), end.y(), ui::EF_NONE, base::TimeTicks::Now(),
        ui::GestureEventDetails(ui::EventType::kGestureScrollUpdate));
    view->OnGestureEvent(&update);

    ui::GestureEvent finish(
        end.x(), end.y(), ui::EF_NONE, base::TimeTicks::Now(),
        ui::GestureEventDetails(ui::EventType::kGestureScrollEnd));
    view->OnGestureEvent(&finish);
  }

 private:
  std::unique_ptr<display::test::TestScreen> test_screen_;
  std::unique_ptr<ScopedScreenOverride> screen_override_;
};

TEST_F(OmniboxEverywhereRegionSelectOverlayTest, CreateAndDismiss) {
  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(100, 100, SK_ColorRED),
      RegionCaptureSource::AllDisplays(), future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_TRUE(overlay->GetActiveWidgetForTesting());
  EXPECT_TRUE(overlay->GetActiveWidgetForTesting()->IsVisible());
#if defined(USE_AURA)
  EXPECT_TRUE(
      overlay->GetActiveWidgetForTesting()->GetNativeView()->GetTransparent());
#endif

  // Close the overlay widget (simulating Escape / dismiss).
  overlay->GetActiveWidgetForTesting()->CloseWithReason(
      views::Widget::ClosedReason::kEscKeyPressed);

  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get().empty());
}

#if BUILDFLAG(IS_WIN)
TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       DesktopWidgetIsTranslucentOnWin) {
  test_views_delegate()->set_use_desktop_native_widgets(true);

  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(100, 100, SK_ColorRED),
      RegionCaptureSource::AllDisplays(), future.GetCallback(),
      /*context=*/gfx::NativeWindow());
  ASSERT_TRUE(overlay);
  views::Widget* widget = overlay->GetActiveWidgetForTesting();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->GetNativeView()->GetTransparent());
  EXPECT_TRUE(::GetProp(views::HWNDForWidget(widget), ui::kWindowTranslucent));
}
#endif

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       DragSelectReturnsCroppedBitmap) {
  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(), RegionCaptureSource::AllDisplays(),
      future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);

  SimulateMouseDrag(overlay->GetActiveWidgetForTesting()->GetContentsView(),
                    gfx::Point(10, 10), gfx::Point(60, 60));

  ASSERT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get().empty());
  EXPECT_EQ(future.Get().width(), 50);
  EXPECT_EQ(future.Get().height(), 50);
  EXPECT_EQ(future.Get().getColor(0, 0), SK_ColorBLUE);
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest, ClickWithoutDragCancels) {
  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(), RegionCaptureSource::AllDisplays(),
      future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);

  // Single click without dragging (< 10px selection size threshold) should
  // cancel.
  SimulateMouseClick(overlay->GetActiveWidgetForTesting()->GetContentsView(),
                     gfx::Point(50, 50));

  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get().empty());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest, EscapeKeyPressedCancels) {
  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(100, 100, SK_ColorRED),
      RegionCaptureSource::AllDisplays(), future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);

  // Trigger Escape key via FocusManager accelerator.
  ui::Accelerator escape_accel(ui::VKEY_ESCAPE, ui::EF_NONE);
  EXPECT_TRUE(overlay->GetActiveWidgetForTesting()
                  ->GetFocusManager()
                  ->ProcessAccelerator(escape_accel));

  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get().empty());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       NativeCloseNowDismissesCleanly) {
  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(100, 100, SK_ColorRED),
      RegionCaptureSource::AllDisplays(), future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);

  // Synchronously closing native window directly.
  overlay->GetActiveWidgetForTesting()->CloseNow();

  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get().empty());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       DestructorDismissesPendingCallback) {
  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(100, 100, SK_ColorGREEN),
      RegionCaptureSource::AllDisplays(), future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);

  overlay.reset();

  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get().empty());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       MultiDisplayVirtualDesktop_SpansAllDisplays) {
  // Use non-zero origin (100, 100) away from edges to avoid OS menu bar
  // clamping on macOS (where y=0 at the top of the display is adjusted down to
  // y=30 for frameless top-level windows).
  SetDisplays({display::Display(1, gfx::Rect(100, 100, 800, 600)),
               display::Display(2, gfx::Rect(900, 100, 1024, 768))});

  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(1824, 768), RegionCaptureSource::AllDisplays(),
      future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 2u);
  EXPECT_EQ(overlay->widgets_for_testing()[0]->GetWindowBoundsInScreen(),
            gfx::Rect(100, 100, 800, 600));
  EXPECT_EQ(overlay->widgets_for_testing()[1]->GetWindowBoundsInScreen(),
            gfx::Rect(900, 100, 1024, 768));
}

// Verifies that when a specific display is requested but cannot be found (e.g.
// disconnected), GetOverlayBoundsForSource falls back to the primary display.
TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplay_DisconnectedDisplayFallsBackToPrimary) {
  // Use non-zero origin (100, 100) away from edges to avoid OS menu bar
  // clamping on macOS (where y=0 at the top of the display is adjusted down to
  // y=30 for frameless top-level windows).
  SetDisplays({display::Display(1, gfx::Rect(100, 100, 800, 600))});

  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(800, 600), RegionCaptureSource::ForDisplay(900),
      future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_TRUE(overlay->GetActiveWidgetForTesting());
  EXPECT_EQ(overlay->GetActiveWidgetForTesting()->GetWindowBoundsInScreen(),
            gfx::Rect(100, 100, 800, 600));
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       SingleDisplayMatch_MatchesTargetDisplay) {
  SetDisplays({display::Display(1, gfx::Rect(100, 100, 800, 600)),
               display::Display(2, gfx::Rect(900, 100, 1024, 768))});

  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(1024, 768), RegionCaptureSource::ForDisplay(2),
      future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_TRUE(overlay->GetActiveWidgetForTesting());
  EXPECT_EQ(overlay->GetActiveWidgetForTesting()->GetWindowBoundsInScreen(),
            gfx::Rect(900, 100, 1024, 768));
}

// Verifies that RegionCaptureSource::ForDisplay correctly targets and scales to
// a display in portrait orientation.
TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplay_MatchesPortraitDisplayBounds) {
  SetDisplays({display::Display(1, gfx::Rect(100, 100, 1080, 1920))});

  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(1080, 1920), RegionCaptureSource::ForDisplay(1),
      future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_TRUE(overlay->GetActiveWidgetForTesting());
  EXPECT_EQ(overlay->GetActiveWidgetForTesting()->GetWindowBoundsInScreen(),
            gfx::Rect(100, 100, 1080, 1920));
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       GestureDragSelectReturnsCroppedBitmap) {
  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(), RegionCaptureSource::AllDisplays(),
      future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);

  SimulateGestureDrag(overlay->GetActiveWidgetForTesting()->GetContentsView(),
                      gfx::Point(10, 10), gfx::Point(70, 70));

  ASSERT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get().empty());
  EXPECT_EQ(future.Get().width(), 60);
  EXPECT_EQ(future.Get().height(), 60);
  EXPECT_EQ(future.Get().getColor(0, 0), SK_ColorBLUE);
  EXPECT_TRUE(overlay->widgets_for_testing().empty());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       DragOutOfBoundsClampsToImageIntersection) {
  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(), RegionCaptureSource::AllDisplays(),
      future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);

  // Drag from (50, 50) to (150, 150) (crossing outer image boundary).
  SimulateMouseDrag(overlay->GetActiveWidgetForTesting()->GetContentsView(),
                    gfx::Point(50, 50), gfx::Point(150, 150));

  ASSERT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get().empty());
  // Cropped area should be the intersection (50, 50) -> (100, 100), width=50,
  // height=50.
  EXPECT_EQ(future.Get().width(), 50);
  EXPECT_EQ(future.Get().height(), 50);
  EXPECT_EQ(future.Get().getColor(0, 0), SK_ColorBLUE);
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       InvertedDragSelectReturnsCroppedBitmap) {
  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(), RegionCaptureSource::AllDisplays(),
      future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);

  // Inverted drag: Press at bottom-right (60, 60), drag to top-left (10, 10).
  SimulateMouseDrag(overlay->GetActiveWidgetForTesting()->GetContentsView(),
                    gfx::Point(60, 60), gfx::Point(10, 10));

  ASSERT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get().empty());
  EXPECT_EQ(future.Get().width(), 50);
  EXPECT_EQ(future.Get().height(), 50);
  EXPECT_EQ(future.Get().getColor(0, 0), SK_ColorBLUE);
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       DragNegativeOutOfBoundsClampsToImageIntersection) {
  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(), RegionCaptureSource::AllDisplays(),
      future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);

  // Drag from (50, 50) to negative coordinates (-50, -50).
  SimulateMouseDrag(overlay->GetActiveWidgetForTesting()->GetContentsView(),
                    gfx::Point(50, 50), gfx::Point(-50, -50));

  ASSERT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get().empty());
  // Cropped area should be the intersection (0, 0) -> (50, 50), width=50,
  // height=50.
  EXPECT_EQ(future.Get().width(), 50);
  EXPECT_EQ(future.Get().height(), 50);
  EXPECT_EQ(future.Get().getColor(0, 0), SK_ColorBLUE);
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       SmallSelectionAboveThresholdClampsCornersAndReturnsBitmap) {
  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(), RegionCaptureSource::AllDisplays(),
      future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);

  // Drag 14x14 rectangle (above 10px min size, below 20px default corner
  // radius).
  SimulateMouseDrag(overlay->GetActiveWidgetForTesting()->GetContentsView(),
                    gfx::Point(10, 10), gfx::Point(24, 24));

  ASSERT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get().empty());
  EXPECT_EQ(future.Get().width(), 14);
  EXPECT_EQ(future.Get().height(), 14);
  EXPECT_EQ(future.Get().getColor(0, 0), SK_ColorBLUE);
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       MouseCaptureLostCancelsSelection) {
  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(), RegionCaptureSource::AllDisplays(),
      future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);

  views::View* contents_view =
      overlay->GetActiveWidgetForTesting()->GetContentsView();
  ASSERT_TRUE(contents_view);

  // Press at (10, 10), drag to (50, 50).
  ui::MouseEvent press_event(ui::EventType::kMousePressed, gfx::Point(10, 10),
                             gfx::Point(10, 10), base::TimeTicks::Now(),
                             ui::EF_LEFT_MOUSE_BUTTON,
                             ui::EF_LEFT_MOUSE_BUTTON);
  contents_view->OnMousePressed(press_event);

  ui::MouseEvent drag_event(ui::EventType::kMouseDragged, gfx::Point(50, 50),
                            gfx::Point(50, 50), base::TimeTicks::Now(),
                            ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  contents_view->OnMouseDragged(drag_event);

  // Simulate mouse capture lost during drag.
  contents_view->OnMouseCaptureLost();

  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get().empty());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       MouseMoveUpdatesHoverStateAndPaints) {
  SetDisplays({display::Display(1, gfx::Rect(0, 0, 200, 200))});
  SkBitmap bitmap;
  bitmap.allocN32Pixels(200, 200);
  bitmap.eraseColor(SK_ColorGREEN);

  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      bitmap, RegionCaptureSource::AllDisplays(), future.GetCallback(),
      GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_TRUE(overlay->GetActiveWidgetForTesting());

  views::View* contents_view =
      overlay->GetActiveWidgetForTesting()->GetContentsView();
  ASSERT_TRUE(contents_view);

  // Mouse move updates hover cursor position and triggers repaint.
  ui::MouseEvent move_event(ui::EventType::kMouseMoved, gfx::Point(50, 50),
                            gfx::Point(50, 50), base::TimeTicks::Now(), 0, 0);
  contents_view->OnMouseMoved(move_event);

  // Paint during hover state (rendering rainbow gradient wash and teardrop
  // chip).
  SkBitmap hover_painted = views::test::PaintViewToBitmap(
      overlay->GetActiveWidgetForTesting()->GetRootView());
  EXPECT_FALSE(hover_painted.empty());

  // Mouse press and drag to create selection.
  ui::MouseEvent press_event(ui::EventType::kMousePressed, gfx::Point(20, 20),
                             gfx::Point(20, 20), base::TimeTicks::Now(),
                             ui::EF_LEFT_MOUSE_BUTTON,
                             ui::EF_LEFT_MOUSE_BUTTON);
  contents_view->OnMousePressed(press_event);

  ui::MouseEvent drag_event(ui::EventType::kMouseDragged, gfx::Point(120, 120),
                            gfx::Point(120, 120), base::TimeTicks::Now(),
                            ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  contents_view->OnMouseDragged(drag_event);

  // Paint during drag selection state (rendering rounded punch-out and
  // continuous perimeter).
  SkBitmap drag_painted = views::test::PaintViewToBitmap(
      overlay->GetActiveWidgetForTesting()->GetRootView());
  EXPECT_FALSE(drag_painted.empty());

  // Release mouse to complete selection.
  ui::MouseEvent release_event(ui::EventType::kMouseReleased,
                               gfx::Point(120, 120), gfx::Point(120, 120),
                               base::TimeTicks::Now(), ui::EF_LEFT_MOUSE_BUTTON,
                               ui::EF_LEFT_MOUSE_BUTTON);
  contents_view->OnMouseReleased(release_event);

  ASSERT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get().empty());
  EXPECT_EQ(future.Get().width(), 100);
  EXPECT_EQ(future.Get().height(), 100);
  EXPECT_EQ(future.Get().getColor(0, 0), SK_ColorGREEN);
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       InvertedClippingPreservesSelectionAndDimsBackground) {
  SetDisplays({display::Display(1, gfx::Rect(0, 0, 200, 200))});
  SkBitmap bitmap;
  bitmap.allocN32Pixels(200, 200);
  bitmap.eraseColor(SK_ColorGREEN);

  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      bitmap, RegionCaptureSource::AllDisplays(), future.GetCallback(),
      GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_TRUE(overlay->GetActiveWidgetForTesting());

  views::View* contents_view =
      overlay->GetActiveWidgetForTesting()->GetContentsView();
  ASSERT_TRUE(contents_view);

  // Drag select a 100x100 region from (20, 20) to (120, 120).
  ui::MouseEvent press_event(ui::EventType::kMousePressed, gfx::Point(20, 20),
                             gfx::Point(20, 20), base::TimeTicks::Now(),
                             ui::EF_LEFT_MOUSE_BUTTON,
                             ui::EF_LEFT_MOUSE_BUTTON);
  contents_view->OnMousePressed(press_event);

  ui::MouseEvent drag_event(ui::EventType::kMouseDragged, gfx::Point(120, 120),
                            gfx::Point(120, 120), base::TimeTicks::Now(),
                            ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  contents_view->OnMouseDragged(drag_event);

  // Paint the view hierarchy to an SkBitmap.
  SkBitmap painted = views::test::PaintViewToBitmap(
      overlay->GetActiveWidgetForTesting()->GetRootView());
  ASSERT_FALSE(painted.empty());

  // 1. Center of selection (70, 70): Inverted clipping punches out the
  // selection, leaving pixels untouched with the pristine screenshot color.
  EXPECT_EQ(painted.getColor(70, 70), SK_ColorGREEN);

  // 2. Far outside the selection (5, 5): The dark scrim and rainbow gradient
  // wash are painted, dimming and tinting the unselected background.
  EXPECT_NE(painted.getColor(5, 5), SK_ColorGREEN);

  // 3. Selection corner (21, 21): Because the selection has a 14px rounded
  // corner radius, the sharp corner (21, 21) lies outside the rounded
  // punch-out and is dimmed by the scrim, verifying the rounded clip path.
  EXPECT_NE(painted.getColor(21, 21), SK_ColorGREEN);

  // 4. Perimeter border (top-edge center at 70, 20): DrawSelectionBorder()
  // strokes a white border (R=255, G=255, B=255), introducing high red and
  // blue components over the green background.
  SkColor border_pixel = painted.getColor(70, 20);
  EXPECT_GT(SkColorGetR(border_pixel), 100u);
  EXPECT_GT(SkColorGetB(border_pixel), 100u);
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ChildViewsAndToastPositioning) {
  SetDisplays({display::Display(1, gfx::Rect(0, 0, 800, 600))});
  SkBitmap bitmap;
  bitmap.allocN32Pixels(800, 600);
  bitmap.eraseColor(SK_ColorBLUE);

  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      bitmap, RegionCaptureSource::AllDisplays(), future.GetCallback(),
      GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_TRUE(overlay->GetActiveWidgetForTesting());

  views::View* contents_view =
      overlay->GetActiveWidgetForTesting()->GetContentsView();
  ASSERT_TRUE(contents_view);

  // Contains toast chip, cursor chip, and close button child views.
  EXPECT_EQ(contents_view->children().size(), 3u);

  views::View* toast_chip = contents_view->children()[0];
  views::View* cursor_chip = contents_view->children()[1];

  ASSERT_TRUE(toast_chip);
  ASSERT_TRUE(cursor_chip);

  // Toast chip is visible and positioned at the top of the display.
  views::Widget* widget = overlay->GetActiveWidgetForTesting();
  EXPECT_TRUE(toast_chip->GetVisible());
  EXPECT_GT(toast_chip->width(), 0);
  EXPECT_EQ(toast_chip->y(), kExpectedTopMargin);
  EXPECT_EQ(
      toast_chip->x(),
      (widget->GetWindowBoundsInScreen().width() - toast_chip->width()) / 2);

  // Resizing the widget re-centers the toast chip via the layout manager.
  widget->SetSize(gfx::Size(600, 600));
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(toast_chip->x(), (600 - toast_chip->width()) / 2);
  widget->SetSize(gfx::Size(800, 600));
  widget->LayoutRootViewIfNecessary();

  // Cursor chip is initially hidden before mouse enters.
  EXPECT_FALSE(cursor_chip->GetVisible());

  // Moving mouse makes cursor chip visible and positions it near the cursor.
  ui::MouseEvent move_event(ui::EventType::kMouseMoved, gfx::Point(100, 100),
                            gfx::Point(100, 100), base::TimeTicks::Now(), 0, 0);
  contents_view->OnMouseMoved(move_event);

  EXPECT_TRUE(cursor_chip->GetVisible());
  EXPECT_EQ(cursor_chip->width(), 56);
  EXPECT_EQ(cursor_chip->height(), 56);
  EXPECT_EQ(cursor_chip->x(), 98);
  EXPECT_EQ(cursor_chip->y(), 98);
  EXPECT_FALSE(widget->GetRootView()->needs_layout());
  widget->GetRootView()->InvalidateLayout();
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(cursor_chip->bounds(), gfx::Rect(98, 98, 56, 56));

  // Moving mouse near bottom-right edge keeps constant offset and clips at
  // edge.
  ui::MouseEvent move_edge(ui::EventType::kMouseMoved, gfx::Point(780, 580),
                           gfx::Point(780, 580), base::TimeTicks::Now(), 0, 0);
  contents_view->OnMouseMoved(move_edge);
  EXPECT_TRUE(cursor_chip->GetVisible());
  EXPECT_EQ(cursor_chip->x(), 778);
  EXPECT_EQ(cursor_chip->y(), 578);

  // Relayout does not snap the cursor chip back to cached bounds.
  widget->GetRootView()->InvalidateLayout();
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(cursor_chip->bounds(), gfx::Rect(778, 578, 56, 56));

  // Mouse leaving hides the cursor chip.
  ui::MouseEvent exit_event(ui::EventType::kMouseExited, gfx::Point(),
                            gfx::Point(), base::TimeTicks::Now(), 0, 0);
  contents_view->OnMouseExited(exit_event);
  EXPECT_FALSE(cursor_chip->GetVisible());

  // Mouse press starts drag and hides both toast and cursor chips.
  ui::MouseEvent press_event(ui::EventType::kMousePressed, gfx::Point(50, 50),
                             gfx::Point(50, 50), base::TimeTicks::Now(),
                             ui::EF_LEFT_MOUSE_BUTTON,
                             ui::EF_LEFT_MOUSE_BUTTON);
  contents_view->OnMousePressed(press_event);
  EXPECT_FALSE(toast_chip->GetVisible());
  EXPECT_FALSE(cursor_chip->GetVisible());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ToastPositioning_MultiDisplayNegativeCoordinates) {
  display::Display display1(1, gfx::Rect(0, 0, 800, 600));
  display::Display display2(2, gfx::Rect(-800, 0, 800, 600));
  SetDisplays({display1, display2});

  SkBitmap bitmap;
  bitmap.allocN32Pixels(1600, 600);
  bitmap.eraseColor(SK_ColorBLUE);

  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      bitmap, RegionCaptureSource::AllDisplays(), future.GetCallback(),
      GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 2u);

  // Both widgets have an instruction toast chip visible and centered on its
  // display.
  for (const auto& w : overlay->widgets_for_testing()) {
    ASSERT_TRUE(w);
    views::View* contents_view = w->GetContentsView();
    ASSERT_TRUE(contents_view);
    ASSERT_GE(contents_view->children().size(), 1u);
    views::View* toast_chip = contents_view->children()[0];
    ASSERT_TRUE(toast_chip);
    EXPECT_TRUE(toast_chip->GetVisible());
    EXPECT_EQ(toast_chip->y(), kExpectedTopMargin);
    EXPECT_EQ(toast_chip->x(),
              (contents_view->width() - toast_chip->width()) / 2);
  }
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ToastPositioning_PortraitPrimaryAndLandscapeSecondaryMixedDpi) {
  display::Display display1(1, gfx::Rect(0, 0, 1440, 2560));
  display1.set_device_scale_factor(1.5f);

  display::Display display2(2, gfx::Rect(1440, 864, 2048, 1153));
  display2.set_device_scale_factor(1.25f);

  SetDisplays({display1, display2});

  SkBitmap bitmap;
  bitmap.allocN32Pixels(4720, 3840);
  bitmap.eraseColor(SK_ColorBLUE);

  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      bitmap, RegionCaptureSource::AllDisplays(), future.GetCallback(),
      GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 2u);

  // Widget 1 on portrait primary monitor.
  views::View* contents_view1 =
      overlay->widgets_for_testing()[0]->GetContentsView();
  ASSERT_TRUE(contents_view1);
  views::View* toast1 = contents_view1->children()[0];
  ASSERT_TRUE(toast1);
  EXPECT_TRUE(toast1->GetVisible());
  EXPECT_EQ(toast1->y(), kExpectedTopMargin);
  EXPECT_EQ(toast1->x(), (1440 - toast1->width()) / 2);

  // Widget 2 on landscape secondary monitor.
  views::View* contents_view2 =
      overlay->widgets_for_testing()[1]->GetContentsView();
  ASSERT_TRUE(contents_view2);
  views::View* toast2 = contents_view2->children()[0];
  ASSERT_TRUE(toast2);
  EXPECT_TRUE(toast2->GetVisible());
  EXPECT_EQ(toast2->y(), kExpectedTopMargin);
  EXPECT_EQ(toast2->x(), (2048 - toast2->width()) / 2);
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       MultiDisplay_CloseOnOneWidgetClosesAllInUnison) {
  SetDisplays({display::Display(1, gfx::Rect(0, 0, 800, 600)),
               display::Display(2, gfx::Rect(800, 0, 800, 600))});

  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(1600, 600), RegionCaptureSource::AllDisplays(),
      future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 2u);

  // Closing the first widget synchronously closes all widgets in unison and
  // runs the completion callback.
  overlay->widgets_for_testing()[0]->CloseWithReason(
      views::Widget::ClosedReason::kEscKeyPressed);

  ASSERT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get().empty());
  EXPECT_TRUE(overlay->widgets_for_testing().empty());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       MultiDisplay_CloseNowOnOneWidgetClosesAllInUnison) {
  SetDisplays({display::Display(1, gfx::Rect(0, 0, 800, 600)),
               display::Display(2, gfx::Rect(800, 0, 800, 600))});

  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(1600, 600), RegionCaptureSource::AllDisplays(),
      future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 2u);

  // Destroying one widget without going through the overlay synchronously
  // cancels the selection and closes the remaining widgets.
  overlay->widgets_for_testing()[0]->CloseNow();

  ASSERT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get().empty());
  EXPECT_TRUE(overlay->widgets_for_testing().empty());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       MultiDisplay_DragSelectionOnSecondaryMonitorConfirmsAndClosesAll) {
  SetDisplays({display::Display(1, gfx::Rect(0, 0, 800, 600)),
               display::Display(2, gfx::Rect(800, 0, 800, 600))});

  // Create a 1600x600 bitmap: left half green, right half blue.
  SkBitmap bitmap =
      CreateSplitColorBitmap(1600, 600, 800, SK_ColorGREEN, SK_ColorBLUE);

  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      bitmap, RegionCaptureSource::AllDisplays(), future.GetCallback(),
      GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 2u);

  // Drag select a 50x50 box on the secondary monitor (widget 1).
  views::View* contents_view1 =
      overlay->widgets_for_testing()[1]->GetContentsView();
  ASSERT_TRUE(contents_view1);

  SimulateMouseDrag(contents_view1, gfx::Point(10, 10), gfx::Point(60, 60));

  ASSERT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get().empty());
  EXPECT_EQ(future.Get().width(), 50);
  EXPECT_EQ(future.Get().height(), 50);
  EXPECT_EQ(future.Get().getColor(0, 0), SK_ColorBLUE);

  // Both widgets closed in unison.
  EXPECT_TRUE(overlay->widgets_for_testing().empty());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       MultiDisplay_BitmapSliceVerifiedPerDisplay) {
  SetDisplays({display::Display(1, gfx::Rect(0, 0, 800, 600)),
               display::Display(2, gfx::Rect(800, 0, 800, 600))});

  // Create a 1600x600 bitmap: left half Red, right half Blue.
  SkBitmap bitmap =
      CreateSplitColorBitmap(1600, 600, 800, SK_ColorRED, SK_ColorBLUE);

  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      bitmap, RegionCaptureSource::AllDisplays(), future.GetCallback(),
      GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 2u);

  // Widget 0 received the 800x600 Red slice.
  const SkBitmap& slice0 = overlay->GetBitmapForWidgetForTesting(0);
  EXPECT_EQ(slice0.width(), 800);
  EXPECT_EQ(slice0.height(), 600);
  EXPECT_EQ(slice0.getColor(0, 0), SK_ColorRED);
  EXPECT_EQ(slice0.getColor(799, 599), SK_ColorRED);

  // Widget 1 received the 800x600 Blue slice.
  const SkBitmap& slice1 = overlay->GetBitmapForWidgetForTesting(1);
  EXPECT_EQ(slice1.width(), 800);
  EXPECT_EQ(slice1.height(), 600);
  EXPECT_EQ(slice1.getColor(0, 0), SK_ColorBLUE);
  EXPECT_EQ(slice1.getColor(799, 599), SK_ColorBLUE);
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       EmptyDisplays_EarlyExitDoesNotCrashOrLeak) {
  SetDisplays({});

  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(100, 100), RegionCaptureSource::AllDisplays(),
      future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);
  EXPECT_TRUE(overlay->widgets_for_testing().empty());
  EXPECT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get().empty());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       MultiDisplay_OnlyWidgetWithCursorIsActive) {
  SetDisplays({display::Display(1, gfx::Rect(0, 0, 800, 600)),
               display::Display(2, gfx::Rect(800, 0, 800, 600))});

  // Position cursor on secondary display (Display 2).
  SetCursorScreenPoint(gfx::Point(1000, 300));

  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(1600, 600), RegionCaptureSource::AllDisplays(),
      future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 2u);

  // Widget 1 (Display 2) contains the cursor and should be the active widget.
  EXPECT_EQ(overlay->GetActiveWidgetForTesting(),
            overlay->widgets_for_testing()[1].get());
  EXPECT_TRUE(overlay->widgets_for_testing()[1]->IsActive());
  EXPECT_FALSE(overlay->widgets_for_testing()[0]->IsActive());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       MultiDisplay_DragStartHidesToastOnAllWidgets) {
  SetDisplays({display::Display(1, gfx::Rect(0, 0, 800, 600)),
               display::Display(2, gfx::Rect(800, 0, 800, 600))});

  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(1600, 600), RegionCaptureSource::AllDisplays(),
      future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 2u);

  views::View* contents_view0 =
      overlay->widgets_for_testing()[0]->GetContentsView();
  views::View* contents_view1 =
      overlay->widgets_for_testing()[1]->GetContentsView();
  ASSERT_TRUE(contents_view0);
  ASSERT_TRUE(contents_view1);

  // Both toast chips and close buttons are initially visible.
  views::View* toast0 = contents_view0->children()[0];
  views::View* toast1 = contents_view1->children()[0];
  views::Button* close0 =
      GetCloseButton(overlay->widgets_for_testing()[0].get());
  views::Button* close1 =
      GetCloseButton(overlay->widgets_for_testing()[1].get());
  ASSERT_TRUE(close0);
  ASSERT_TRUE(close1);
  EXPECT_TRUE(toast0->GetVisible());
  EXPECT_TRUE(toast1->GetVisible());
  EXPECT_TRUE(close0->GetVisible());
  EXPECT_TRUE(close1->GetVisible());

  // Mouse press on monitor 0 starts dragging.
  ui::MouseEvent press(ui::EventType::kMousePressed, gfx::Point(100, 100),
                       gfx::Point(100, 100), base::TimeTicks::Now(),
                       ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  contents_view0->OnMousePressed(press);

  // Both toast chips and close buttons are now hidden across all widgets.
  EXPECT_FALSE(toast0->GetVisible());
  EXPECT_FALSE(toast1->GetVisible());
  EXPECT_FALSE(close0->GetVisible());
  EXPECT_FALSE(close1->GetVisible());

  // Cancel selection to clean up.
  ui::KeyEvent esc(ui::EventType::kKeyPressed, ui::VKEY_ESCAPE, ui::EF_NONE);
  contents_view0->GetFocusManager()->OnKeyEvent(esc);
  ASSERT_TRUE(future.Wait());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       MultiDisplay_SelectionSpanningDisplaysCompositesAllSlices) {
  SetDisplays({display::Display(1, gfx::Rect(0, 0, 800, 600)),
               display::Display(2, gfx::Rect(800, 0, 800, 600))});

  // Left half (display 1) green, right half (display 2) blue.
  SkBitmap bitmap =
      CreateSplitColorBitmap(1600, 600, 800, SK_ColorGREEN, SK_ColorBLUE);

  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      bitmap, RegionCaptureSource::AllDisplays(), future.GetCallback(),
      GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 2u);

  views::View* contents_view1 =
      overlay->widgets_for_testing()[1]->GetContentsView();
  ASSERT_TRUE(contents_view1);

  // Drag on display 2 from local (100, 100) to local (-20, 300), i.e. global
  // (900, 100) -> (780, 300). 100x200 lies on display 2 and 20x200 on
  // display 1; both contribute to the composite.
  SimulateMouseDrag(contents_view1, gfx::Point(100, 100), gfx::Point(-20, 300));

  ASSERT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get().empty());
  EXPECT_EQ(future.Get().width(), 120);
  EXPECT_EQ(future.Get().height(), 200);
  EXPECT_EQ(future.Get().getColor(0, 100), SK_ColorGREEN);
  EXPECT_EQ(future.Get().getColor(19, 100), SK_ColorGREEN);
  EXPECT_EQ(future.Get().getColor(20, 100), SK_ColorBLUE);
  EXPECT_EQ(future.Get().getColor(119, 100), SK_ColorBLUE);
  EXPECT_TRUE(overlay->widgets_for_testing().empty());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest, GestureTapCancelResetsDrag) {
  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(100, 100), RegionCaptureSource::AllDisplays(),
      future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);

  views::View* contents_view =
      overlay->GetActiveWidgetForTesting()->GetContentsView();
  ASSERT_TRUE(contents_view);

  // Begin gesture scroll.
  ui::GestureEvent scroll_begin(
      10, 10, 0, base::TimeTicks::Now(),
      ui::GestureEventDetails(ui::EventType::kGestureScrollBegin));
  contents_view->OnGestureEvent(&scroll_begin);

  // Cancel gesture (e.g. OS palm rejection).
  ui::GestureEvent tap_cancel(
      10, 10, 0, base::TimeTicks::Now(),
      ui::GestureEventDetails(ui::EventType::kGestureTapCancel));
  contents_view->OnGestureEvent(&tap_cancel);

  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get().empty());
  EXPECT_TRUE(overlay->widgets_for_testing().empty());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       MultiDisplay_BalancedMixedDpiDragCompositesAtSharperScale) {
  display::Display display1(1, gfx::Rect(0, 0, 800, 600));
  display1.set_device_scale_factor(1.0f);

  display::Display display2(2, gfx::Rect(800, 0, 800, 600));
  display2.set_device_scale_factor(2.0f);

  SetDisplays({display1, display2});

  // Physical bounds:
  // display1: (0, 0, 800, 600)
  // display2: (1600, 0, 1600, 1200)
  // Virtual desktop pixel bounds: (0, 0, 3200, 1200)
  SkBitmap bitmap;
  bitmap.allocN32Pixels(3200, 1200);
  bitmap.eraseColor(SK_ColorBLACK);
  bitmap.eraseArea(SkIRect::MakeXYWH(0, 0, 800, 600), SK_ColorRED);
  bitmap.eraseArea(SkIRect::MakeXYWH(1600, 0, 1600, 1200), SK_ColorGREEN);

  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      bitmap, RegionCaptureSource::AllDisplays(), future.GetCallback(),
      GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 2u);

  views::View* contents_view1 =
      overlay->widgets_for_testing()[1]->GetContentsView();
  ASSERT_TRUE(contents_view1);

  // Drag spanning from (750, 100) to (850, 200) in virtual desktop DIP
  // coordinates. Starting on display2 locally at (-50, 100) and ending at (50,
  // 200).
  SimulateMouseDrag(contents_view1, gfx::Point(-50, 100), gfx::Point(50, 200));

  ASSERT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get().empty());
  // The two displays contribute equal area, so the tie resolves to the sharper
  // of the two and the 100x100 DIP selection is composited at 200x200 pixels.
  EXPECT_EQ(future.Get().width(), 200);
  EXPECT_EQ(future.Get().height(), 200);

  // Left half is upscaled from 1.0x monitor (RED).
  EXPECT_EQ(future.Get().getColor(50, 100), SK_ColorRED);
  // Right half is from 2.0x monitor (GREEN).
  EXPECT_EQ(future.Get().getColor(150, 100), SK_ColorGREEN);
  // Boundary check around x = 100.
  EXPECT_EQ(future.Get().getColor(99, 100), SK_ColorRED);
  EXPECT_EQ(future.Get().getColor(100, 100), SK_ColorGREEN);
}

// A sliver clipped from a high-DPI neighbour must not rescale the whole
// composite: the output is rasterized at the scale of the display covering
// most of the selection.
TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       MultiDisplay_HighDpiSliverDoesNotRescaleComposite) {
  display::Display display1(1, gfx::Rect(0, 0, 800, 600));
  display1.set_device_scale_factor(1.0f);

  display::Display display2(2, gfx::Rect(800, 0, 800, 600));
  display2.set_device_scale_factor(2.0f);

  SetDisplays({display1, display2});

  // Virtual desktop pixel bounds: (0, 0, 3200, 1200). display1 occupies
  // x 0..799 (RED), display2 occupies x 1600..3199 (GREEN).
  SkBitmap bitmap;
  bitmap.allocN32Pixels(3200, 1200);
  bitmap.eraseColor(SK_ColorBLACK);
  bitmap.eraseArea(SkIRect::MakeXYWH(0, 0, 800, 600), SK_ColorRED);
  bitmap.eraseArea(SkIRect::MakeXYWH(1600, 0, 1600, 1200), SK_ColorGREEN);

  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      bitmap, RegionCaptureSource::AllDisplays(), future.GetCallback(),
      GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 2u);

  views::View* contents_view0 =
      overlay->widgets_for_testing()[0]->GetContentsView();
  ASSERT_TRUE(contents_view0);

  // Drag from (100, 100) to (802, 300): 700x200 DIP lands on the 1.0x display
  // and only a 2x200 DIP sliver on the 2.0x display.
  SimulateMouseDrag(contents_view0, gfx::Point(100, 100), gfx::Point(802, 300));

  ASSERT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get().empty());
  // Composited at the dominant display's 1.0x scale, not the neighbour's 2.0x.
  EXPECT_EQ(future.Get().width(), 702);
  EXPECT_EQ(future.Get().height(), 200);

  // The dominant slice is a 1:1 blit, so its pixels are exact.
  EXPECT_EQ(future.Get().getColor(0, 100), SK_ColorRED);
  EXPECT_EQ(future.Get().getColor(699, 100), SK_ColorRED);
  // The sliver still contributes its own display's content.
  EXPECT_EQ(future.Get().getColor(700, 100), SK_ColorGREEN);
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       CropGlobalSelection_ClampedAreaBelowMinSelectionCancels) {
  SetDisplays({display::Display(1, gfx::Rect(0, 0, 100, 100))});

  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(100, 100, SK_ColorRED),
      RegionCaptureSource::AllDisplays(), future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);

  views::View* contents_view =
      overlay->GetActiveWidgetForTesting()->GetContentsView();
  ASSERT_TRUE(contents_view);

  // Drag from (-95, -95) to (2, 2).
  // Bounding rect is 97x97 (>= kMinSelectionSize of 10), but only (0, 0, 2, 2)
  // intersects the display, which is below kMinSelectionSize.
  SimulateMouseDrag(contents_view, gfx::Point(-95, -95), gfx::Point(2, 2));

  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get().empty());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       RTL_OverlayCoordinatesAreNotMirrored) {
  base::test::ScopedRestoreICUDefaultLocale scoped_locale("he");
  ASSERT_TRUE(base::i18n::IsRTL());

  SetDisplays({display::Display(1, gfx::Rect(0, 0, 800, 600))});
  SkBitmap bitmap = CreateTestBitmap(800, 600, SK_ColorBLUE);

  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      bitmap, RegionCaptureSource::AllDisplays(), future.GetCallback(),
      GetContext());
  ASSERT_TRUE(overlay);

  views::Widget* widget = overlay->GetActiveWidgetForTesting();
  ASSERT_TRUE(widget);
  views::View* contents_view = widget->GetContentsView();
  ASSERT_TRUE(contents_view);
  EXPECT_FALSE(widget->GetRootView()->GetMirrored());
  EXPECT_FALSE(contents_view->GetMirrored());

  ASSERT_EQ(contents_view->children().size(), 3u);
  views::View* toast_chip = contents_view->children()[0];
  views::View* cursor_chip = contents_view->children()[1];

  // The toast container sits at its unmirrored center position while still
  // mirroring its internal icon/label layout in RTL.
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(toast_chip->GetMirroredBounds(), toast_chip->bounds());
  EXPECT_TRUE(toast_chip->GetMirrored());

  // The close button sits in the top-left corner in RTL.
  views::Button* close_button = GetCloseButton(widget);
  ASSERT_TRUE(close_button);
  EXPECT_EQ(
      close_button->GetMirroredBounds(),
      gfx::Rect(kExpectedCloseButtonHorizontalMargin, kExpectedCloseButtonTop,
                kExpectedCloseButtonSize, kExpectedCloseButtonSize));

  // Moving the mouse to (100, 100) keeps the cursor chip at (98, 98, 56, 56)
  // on the left rather than mirroring it to x=646 on the right.
  ui::MouseEvent move_event(ui::EventType::kMouseMoved, gfx::Point(100, 100),
                            gfx::Point(100, 100), base::TimeTicks::Now(), 0, 0);
  contents_view->OnMouseMoved(move_event);
  EXPECT_EQ(cursor_chip->GetMirroredBounds(), gfx::Rect(98, 98, 56, 56));
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_ShowsEachScreenshotOnItsDisplay) {
  // Use non-zero origin (100, 100) away from edges to avoid OS menu bar
  // clamping on macOS (where y=0 at the top of the display is adjusted down to
  // y=30 for frameless top-level windows).
  SetDisplays({display::Display(1, gfx::Rect(100, 100, 800, 600)),
               display::Display(2, gfx::Rect(900, 100, 1024, 768))});

  RegionSelectDisplaysParams params;
  params.screenshots.emplace(1, CreateTestBitmap(800, 600, SK_ColorRED));
  params.screenshots.emplace(2, CreateTestBitmap(1024, 768, SK_ColorBLUE));

  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::CreateForDisplays(
      params, future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 2u);

  EXPECT_EQ(overlay->widgets_for_testing()[0]->GetWindowBoundsInScreen(),
            gfx::Rect(100, 100, 800, 600));
  const SkBitmap& bitmap0 = overlay->GetBitmapForWidgetForTesting(0);
  EXPECT_EQ(bitmap0.width(), 800);
  EXPECT_EQ(bitmap0.height(), 600);
  EXPECT_EQ(bitmap0.getColor(0, 0), SK_ColorRED);

  EXPECT_EQ(overlay->widgets_for_testing()[1]->GetWindowBoundsInScreen(),
            gfx::Rect(900, 100, 1024, 768));
  const SkBitmap& bitmap1 = overlay->GetBitmapForWidgetForTesting(1);
  EXPECT_EQ(bitmap1.width(), 1024);
  EXPECT_EQ(bitmap1.height(), 768);
  EXPECT_EQ(bitmap1.getColor(0, 0), SK_ColorBLUE);
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_DragCropsFromScreenshotOfItsDisplay) {
  SetDisplays({display::Display(1, gfx::Rect(0, 0, 800, 600)),
               display::Display(2, gfx::Rect(800, 0, 800, 600))});

  RegionSelectDisplaysParams params;
  params.screenshots.emplace(1, CreateTestBitmap(800, 600, SK_ColorGREEN));
  params.screenshots.emplace(2, CreateTestBitmap(800, 600, SK_ColorBLUE));

  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::CreateForDisplays(
      params, future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 2u);

  // Drag select a 50x50 box on the second display.
  SimulateMouseDrag(overlay->widgets_for_testing()[1]->GetContentsView(),
                    gfx::Point(10, 10), gfx::Point(60, 60));

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get().outcome, Outcome::kSelected);
  EXPECT_EQ(future.Get().bitmap.width(), 50);
  EXPECT_EQ(future.Get().bitmap.height(), 50);
  EXPECT_EQ(future.Get().bitmap.getColor(0, 0), SK_ColorBLUE);

  // Both widgets closed in unison.
  EXPECT_TRUE(overlay->widgets_for_testing().empty());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_CropUsesScreenshotResolution) {
  SetDisplays({display::Display(1, gfx::Rect(0, 0, 800, 600))});

  // The screenshot has twice the resolution of the display's DIP bounds.
  RegionSelectDisplaysParams params;
  params.screenshots.emplace(1, CreateTestBitmap(1600, 1200, SK_ColorGREEN));

  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::CreateForDisplays(
      params, future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_TRUE(overlay->GetActiveWidgetForTesting());

  // A 50x50 DIP selection covers 100x100 pixels of the screenshot.
  SimulateMouseDrag(overlay->GetActiveWidgetForTesting()->GetContentsView(),
                    gfx::Point(10, 10), gfx::Point(60, 60));

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get().outcome, Outcome::kSelected);
  EXPECT_EQ(future.Get().bitmap.width(), 100);
  EXPECT_EQ(future.Get().bitmap.height(), 100);
  EXPECT_EQ(future.Get().bitmap.getColor(0, 0), SK_ColorGREEN);
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_SelectionIsConfinedToDisplayItStartsOn) {
  SetDisplays({display::Display(1, gfx::Rect(0, 0, 800, 600)),
               display::Display(2, gfx::Rect(800, 0, 800, 600))});

  RegionSelectDisplaysParams params;
  params.screenshots.emplace(1, CreateTestBitmap(800, 600, SK_ColorGREEN));
  params.screenshots.emplace(2, CreateTestBitmap(800, 600, SK_ColorBLUE));

  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::CreateForDisplays(
      params, future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 2u);

  // Drag on display 2 from local (100, 100) to local (-20, 300), which is 20
  // DIPs into display 1. Only the 100x200 part on display 2 is selected.
  SimulateMouseDrag(overlay->widgets_for_testing()[1]->GetContentsView(),
                    gfx::Point(100, 100), gfx::Point(-20, 300));

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get().outcome, Outcome::kSelected);
  EXPECT_EQ(future.Get().bitmap.width(), 100);
  EXPECT_EQ(future.Get().bitmap.height(), 200);
  EXPECT_EQ(future.Get().bitmap.getColor(0, 100), SK_ColorBLUE);
  EXPECT_EQ(future.Get().bitmap.getColor(99, 100), SK_ColorBLUE);
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_EscapeCancelsAndClosesAllWidgets) {
  SetDisplays({display::Display(1, gfx::Rect(0, 0, 800, 600)),
               display::Display(2, gfx::Rect(800, 0, 800, 600))});

  RegionSelectDisplaysParams params;
  params.screenshots.emplace(1, CreateTestBitmap(800, 600, SK_ColorGREEN));
  params.screenshots.emplace(2, CreateTestBitmap(800, 600, SK_ColorBLUE));

  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::CreateForDisplays(
      params, future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 2u);

  // Trigger Escape key via FocusManager accelerator.
  ui::Accelerator escape_accel(ui::VKEY_ESCAPE, ui::EF_NONE);
  EXPECT_TRUE(overlay->GetActiveWidgetForTesting()
                  ->GetFocusManager()
                  ->ProcessAccelerator(escape_accel));

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get().outcome, Outcome::kCancelled);
  EXPECT_TRUE(future.Get().bitmap.empty());
  EXPECT_TRUE(overlay->widgets_for_testing().empty());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_SkipsScreenshotOfDisconnectedDisplay) {
  // Use non-zero origin (100, 100) away from edges to avoid OS menu bar
  // clamping on macOS (where y=0 at the top of the display is adjusted down to
  // y=30 for frameless top-level windows).
  SetDisplays({display::Display(1, gfx::Rect(100, 100, 800, 600))});

  // Display 2 is not connected.
  RegionSelectDisplaysParams params;
  params.screenshots.emplace(1, CreateTestBitmap(800, 600, SK_ColorRED));
  params.screenshots.emplace(2, CreateTestBitmap(800, 600, SK_ColorBLUE));

  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::CreateForDisplays(
      params, future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 1u);
  EXPECT_TRUE(overlay->access_widgets_for_testing().empty());
  EXPECT_EQ(overlay->widgets_for_testing()[0]->GetWindowBoundsInScreen(),
            gfx::Rect(100, 100, 800, 600));
  EXPECT_EQ(overlay->GetBitmapForWidgetForTesting(0).getColor(0, 0),
            SK_ColorRED);
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_NoScreenshotWidgetOnDisplayWithoutScreenshot) {
  // Use non-zero origin (100, 100) away from edges to avoid OS menu bar
  // clamping on macOS (where y=0 at the top of the display is adjusted down to
  // y=30 for frameless top-level windows).
  SetDisplays({display::Display(1, gfx::Rect(100, 100, 800, 600)),
               display::Display(2, gfx::Rect(900, 100, 800, 600))});

  // Only display 2 has a screenshot; display 1 gets an access bubble widget
  // rather than a screenshot widget.
  RegionSelectDisplaysParams params;
  params.screenshots.emplace(2, CreateTestBitmap(800, 600, SK_ColorBLUE));

  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::CreateForDisplays(
      params, future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 1u);
  EXPECT_EQ(overlay->widgets_for_testing()[0]->GetWindowBoundsInScreen(),
            gfx::Rect(900, 100, 800, 600));
  EXPECT_EQ(overlay->GetBitmapForWidgetForTesting(0).getColor(0, 0),
            SK_ColorBLUE);
  ASSERT_EQ(overlay->access_widgets_for_testing().size(), 1u);
  EXPECT_EQ(overlay->access_widgets_for_testing()[0]->GetWindowBoundsInScreen(),
            gfx::Rect(100, 100, 800, 600));
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_NothingToShowFinishesWithEmptyBitmap) {
  // The only connected display has an empty screenshot, so neither screenshot
  // nor access widgets are shown.
  RegionSelectDisplaysParams params;
  params.screenshots.emplace(1, SkBitmap());

  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::CreateForDisplays(
      params, future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);
  EXPECT_TRUE(overlay->widgets_for_testing().empty());
  EXPECT_TRUE(overlay->access_widgets_for_testing().empty());
  EXPECT_FALSE(future.IsReady());
  EXPECT_TRUE(future.Wait());
  EXPECT_EQ(future.Get().outcome, Outcome::kCancelled);
  EXPECT_TRUE(future.Get().bitmap.empty());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_ConfinedSelectionBelowMinSizeCancels) {
  SetDisplays({display::Display(1, gfx::Rect(0, 0, 800, 600)),
               display::Display(2, gfx::Rect(800, 0, 800, 600))});

  RegionSelectDisplaysParams params;
  params.screenshots.emplace(1, CreateTestBitmap(800, 600, SK_ColorGREEN));
  params.screenshots.emplace(2, CreateTestBitmap(800, 600, SK_ColorBLUE));

  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::CreateForDisplays(
      params, future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 2u);

  // Unconfined width is 55 DIP (>= kMinSelectionSize), but only 5 DIP lies on
  // display 2 where the drag started.
  SimulateMouseDrag(overlay->widgets_for_testing()[1]->GetContentsView(),
                    gfx::Point(5, 100), gfx::Point(-50, 200));

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get().outcome, Outcome::kCancelled);
  EXPECT_TRUE(future.Get().bitmap.empty());
  EXPECT_TRUE(overlay->widgets_for_testing().empty());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_ConfinedSelectionDoesNotPaintOnAdjacentDisplay) {
  // Use non-zero origin (100, 100) away from edges to avoid OS menu bar
  // clamping on macOS.
  SetDisplays({display::Display(1, gfx::Rect(100, 100, 200, 200)),
               display::Display(2, gfx::Rect(300, 100, 200, 200))});

  RegionSelectDisplaysParams params;
  params.screenshots.emplace(1, CreateTestBitmap(200, 200, SK_ColorGREEN));
  params.screenshots.emplace(2, CreateTestBitmap(200, 200, SK_ColorBLUE));

  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::CreateForDisplays(
      params, future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 2u);

  views::Widget* widget0 = overlay->widgets_for_testing()[0].get();
  views::Widget* widget1 = overlay->widgets_for_testing()[1].get();
  views::View* contents_view1 = widget1->GetContentsView();

  // Start a drag on display 2, hiding the toast chip on both displays.
  ui::MouseEvent press(ui::EventType::kMousePressed, gfx::Point(50, 50),
                       gfx::Point(50, 50), base::TimeTicks::Now(),
                       ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  contents_view1->OnMousePressed(press);

  SkBitmap before0 = views::test::PaintViewToBitmap(widget0->GetRootView());
  ASSERT_EQ(before0.width(), 200);
  ASSERT_EQ(before0.height(), 200);

  // Drag left across the seam so the confined selection touches display 2's
  // left edge adjacent to display 1's right edge.
  ui::MouseEvent drag(ui::EventType::kMouseDragged, gfx::Point(-20, 150),
                      gfx::Point(-20, 150), base::TimeTicks::Now(),
                      ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  contents_view1->OnMouseDragged(drag);

  SkBitmap during0 = views::test::PaintViewToBitmap(widget0->GetRootView());
  ASSERT_EQ(during0.width(), 200);
  ASSERT_EQ(during0.height(), 200);
  EXPECT_EQ(during0.getColor(199, 100), before0.getColor(199, 100));

  // Verify display 2 itself painted the confined selection punch-out.
  SkBitmap during1 = views::test::PaintViewToBitmap(widget1->GetRootView());
  ASSERT_EQ(during1.width(), 200);
  ASSERT_EQ(during1.height(), 200);
  EXPECT_EQ(during1.getColor(25, 100), SK_ColorBLUE);
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_OverlappingDisplaysCropOnlyOriginatingDisplay) {
  // Two distinct displays occupying identical DIP bounds (e.g. mirrored).
  SetDisplays({display::Display(1, gfx::Rect(0, 0, 800, 600)),
               display::Display(2, gfx::Rect(0, 0, 800, 600))});

  RegionSelectDisplaysParams params;
  params.screenshots.emplace(1, CreateTestBitmap(800, 600, SK_ColorGREEN));
  params.screenshots.emplace(2, CreateTestBitmap(800, 600, SK_ColorBLUE));

  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::CreateForDisplays(
      params, future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 2u);

  // Drag on display 1; result must come solely from display 1's screenshot,
  // not composited with display 2.
  SimulateMouseDrag(overlay->widgets_for_testing()[0]->GetContentsView(),
                    gfx::Point(10, 10), gfx::Point(60, 60));

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get().outcome, Outcome::kSelected);
  EXPECT_EQ(future.Get().bitmap.width(), 50);
  EXPECT_EQ(future.Get().bitmap.height(), 50);
  EXPECT_EQ(future.Get().bitmap.getColor(0, 0), SK_ColorGREEN);
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_ShowsBubbleOnDisplaysWithoutScreenshot) {
  // Use non-zero origin (100, 100) away from edges to avoid OS menu bar
  // clamping on macOS.
  SetDisplays({display::Display(1, gfx::Rect(100, 100, 800, 600)),
               display::Display(2, gfx::Rect(900, 100, 800, 600)),
               display::Display(3, gfx::Rect(1700, 100, 800, 600))});
  // Place the cursor on display 2 (which has no screenshot) to verify that the
  // screenshot widget is still the one activated.
  SetCursorScreenPoint(gfx::Point(1000, 300));

  // Display 1 has a screenshot, display 2 has no entry, and display 3 has an
  // empty bitmap. Displays 2 and 3 both get bubbles.
  RegionSelectDisplaysParams params;
  params.screenshots.emplace(1, CreateTestBitmap(800, 600, SK_ColorRED));
  params.screenshots.emplace(3, SkBitmap());

  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::CreateForDisplays(
      params, future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);

  ASSERT_EQ(overlay->widgets_for_testing().size(), 1u);
  views::Widget* screenshot_widget = overlay->widgets_for_testing()[0].get();
  EXPECT_EQ(screenshot_widget->GetWindowBoundsInScreen(),
            gfx::Rect(100, 100, 800, 600));

  ASSERT_EQ(overlay->access_widgets_for_testing().size(), 2u);
  views::Widget* access_widget = overlay->access_widgets_for_testing()[0].get();
  EXPECT_EQ(access_widget->GetWindowBoundsInScreen(),
            gfx::Rect(900, 100, 800, 600));
  EXPECT_EQ(overlay->access_widgets_for_testing()[1]->GetWindowBoundsInScreen(),
            gfx::Rect(1700, 100, 800, 600));
  EXPECT_TRUE(access_widget->IsVisible());

  // Only a widget that shows a screenshot is activated.
  EXPECT_TRUE(screenshot_widget->IsActive());
  EXPECT_FALSE(access_widget->IsActive());

  // The top toast pill, which holds the icon, label, and button, is
  // horizontally centered near the top of its display.
  views::Button* share_button = GetShareButton(access_widget);
  ASSERT_TRUE(share_button);
  access_widget->LayoutRootViewIfNecessary();
  views::View* contents_view = access_widget->GetContentsView();
  views::View* toast = share_button->parent();
  ASSERT_EQ(toast->parent(), contents_view);
  EXPECT_FALSE(toast->bounds().IsEmpty());
  EXPECT_NEAR(toast->bounds().CenterPoint().x(),
              contents_view->GetLocalBounds().CenterPoint().x(), 1);
  constexpr int kExpectedPillVerticalPadding = 6;
  gfx::Point button_top_left;
  views::View::ConvertPointToWidget(share_button, &button_top_left);
  EXPECT_EQ(button_top_left.y(),
            kExpectedTopMargin + kExpectedPillVerticalPadding);

  ASSERT_EQ(toast->children().size(), 3u);
  auto* icon_view = views::AsViewClass<views::ImageView>(toast->children()[0]);
  auto* label = views::AsViewClass<views::Label>(toast->children()[1]);
  auto* label_button = views::AsViewClass<views::LabelButton>(share_button);
  ASSERT_TRUE(icon_view);
  ASSERT_TRUE(label);
  ASSERT_TRUE(label_button);
  EXPECT_EQ(label->GetText(),
            l10n_util::GetStringUTF16(IDS_OMNIBOX_EVERYWHERE_NAME));
  EXPECT_EQ(label_button->GetText(),
            l10n_util::GetStringUTF16(
                IDS_OMNIBOX_EVERYWHERE_REGION_SELECT_SHARE_SCREEN_BUTTON));
  const std::u16string expected_description = l10n_util::GetStringUTF16(
      IDS_OMNIBOX_EVERYWHERE_REGION_SELECT_SHARE_SCREEN_BUTTON_DESCRIPTION);
  EXPECT_EQ(share_button->GetViewAccessibility().GetCachedDescription(),
            expected_description);
  // The button stays visually enabled (prominent) even while its access widget
  // is inactive, without taking initial keyboard focus.
  EXPECT_EQ(label_button->GetVisualState(), views::Button::STATE_NORMAL);
  EXPECT_FALSE(share_button->HasFocus());
  // Horizontal layout: icon, then label, then button.
  EXPECT_LT(icon_view->bounds().right(), label->bounds().x());
  EXPECT_LT(label->bounds().right(), share_button->bounds().x());
  // Empty `access_toast_icon` falls back to the monochrome search vector icon.
  const ui::ImageModel image_model = icon_view->GetImageModel();
  ASSERT_TRUE(image_model.IsVectorIcon());
  EXPECT_EQ(image_model.GetVectorIcon().vector_icon(),
            &vector_icons::kSearchIcon);
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_AccessToastHonorsColorModeOverride) {
  SetDisplays({display::Display(1, gfx::Rect(100, 100, 800, 600)),
               display::Display(2, gfx::Rect(900, 100, 800, 600))});
  RegionSelectDisplaysParams params;
  params.screenshots.emplace(1, CreateTestBitmap(800, 600, SK_ColorRED));

  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::CreateForDisplays(
      params, future.GetCallback(), GetContext(), ui::ImageModel(),
      ui::ColorProviderKey::ColorMode::kDark);
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->access_widgets_for_testing().size(), 1u);

  views::Widget* access_widget = overlay->access_widgets_for_testing()[0].get();
  EXPECT_EQ(access_widget->GetColorProviderKeyForTesting().color_mode,
            ui::ColorProviderKey::ColorMode::kDark);

  views::Button* share_button = GetShareButton(access_widget);
  ASSERT_TRUE(share_button);
  views::View* toast = share_button->parent();
  ASSERT_TRUE(toast->GetBorder());
  EXPECT_EQ(toast->GetBorder()->color(),
            ui::ColorVariant(ui::kColorSysSurface));
  EXPECT_TRUE(toast->GetBackground());

  ASSERT_EQ(toast->children().size(), 3u);
  auto* label = views::AsViewClass<views::Label>(toast->children()[1]);
  ASSERT_TRUE(label);
  EXPECT_EQ(
      label->GetEnabledColor(),
      access_widget->GetColorProvider()->GetColor(ui::kColorSysOnSurface));
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_AccessToastUpdatesColorsOnColorModeChange) {
  SetDisplays({display::Display(1, gfx::Rect(100, 100, 800, 600)),
               display::Display(2, gfx::Rect(900, 100, 800, 600))});
  RegionSelectDisplaysParams params;
  params.screenshots.emplace(1, CreateTestBitmap(800, 600, SK_ColorRED));

  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::CreateForDisplays(
      params, future.GetCallback(), GetContext(), ui::ImageModel(),
      ui::ColorProviderKey::ColorMode::kDark);
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->access_widgets_for_testing().size(), 1u);

  views::Widget* access_widget = overlay->access_widgets_for_testing()[0].get();
  views::Button* share_button = GetShareButton(access_widget);
  ASSERT_TRUE(share_button);
  views::View* toast = share_button->parent();
  ASSERT_EQ(toast->children().size(), 3u);
  auto* label = views::AsViewClass<views::Label>(toast->children()[1]);
  ASSERT_TRUE(label);

  const SkColor dark_label_color = label->GetEnabledColor();
  EXPECT_EQ(dark_label_color, access_widget->GetColorProvider()->GetColor(
                                  ui::kColorSysOnSurface));

  access_widget->SetColorModeOverride(ui::ColorProviderKey::ColorMode::kLight);
  const SkColor expected_light_label =
      access_widget->GetColorProvider()->GetColor(ui::kColorSysOnSurface);
  EXPECT_NE(expected_light_label, dark_label_color);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return label->GetEnabledColor() == expected_light_label; }));
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_AccessToastDisplaysProvidedIcon) {
  SetDisplays({display::Display(1, gfx::Rect(100, 100, 800, 600)),
               display::Display(2, gfx::Rect(900, 100, 800, 600))});
  RegionSelectDisplaysParams params;
  params.screenshots.emplace(1, CreateTestBitmap(800, 600, SK_ColorRED));

  const ui::ImageModel expected_icon =
      ui::ImageModel::FromImageSkia(gfx::ImageSkia::CreateFrom1xBitmap(
          CreateTestBitmap(16, 16, SK_ColorBLUE)));

  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::CreateForDisplays(
      params, future.GetCallback(), GetContext(), expected_icon);
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->access_widgets_for_testing().size(), 1u);

  views::Widget* access_widget = overlay->access_widgets_for_testing()[0].get();
  views::Button* share_button = GetShareButton(access_widget);
  ASSERT_TRUE(share_button);
  ASSERT_EQ(share_button->parent()->children().size(), 3u);
  auto* icon_view = views::AsViewClass<views::ImageView>(
      share_button->parent()->children()[0]);
  ASSERT_TRUE(icon_view);
  EXPECT_EQ(icon_view->GetImageModel(), expected_icon);
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_AccessToastElidesLabelOnNarrowDisplay) {
  SetDisplays({display::Display(1, gfx::Rect(100, 100, 800, 600)),
               display::Display(2, gfx::Rect(900, 100, 800, 600))});
  RegionSelectDisplaysParams params;
  params.screenshots.emplace(1, CreateTestBitmap(800, 600, SK_ColorRED));

  base::test::TestFuture<const RegionSelectDisplaysResult&> full_future;
  auto full_overlay = OmniboxEverywhereRegionSelectOverlay::CreateForDisplays(
      params, full_future.GetCallback(), GetContext());
  ASSERT_TRUE(full_overlay);
  ASSERT_EQ(full_overlay->access_widgets_for_testing().size(), 1u);
  views::Widget* full_widget =
      full_overlay->access_widgets_for_testing()[0].get();
  full_widget->LayoutRootViewIfNecessary();
  views::Button* full_button = GetShareButton(full_widget);
  ASSERT_TRUE(full_button);
  const int full_toast_width = full_button->parent()->width();
  full_overlay.reset();

  const int narrow_display_width = full_toast_width - 40;
  ASSERT_GT(narrow_display_width, 0);
  SetDisplays(
      {display::Display(1, gfx::Rect(100, 100, 800, 600)),
       display::Display(2, gfx::Rect(900, 100, narrow_display_width, 600))});

  base::test::TestFuture<const RegionSelectDisplaysResult&> narrow_future;
  auto narrow_overlay = OmniboxEverywhereRegionSelectOverlay::CreateForDisplays(
      params, narrow_future.GetCallback(), GetContext());
  ASSERT_TRUE(narrow_overlay);
  ASSERT_EQ(narrow_overlay->access_widgets_for_testing().size(), 1u);

  views::Widget* narrow_widget =
      narrow_overlay->access_widgets_for_testing()[0].get();
  narrow_widget->LayoutRootViewIfNecessary();
  views::Button* share_button = GetShareButton(narrow_widget);
  ASSERT_TRUE(share_button);
  views::View* toast = share_button->parent();
  ASSERT_EQ(toast->children().size(), 3u);
  auto* label = views::AsViewClass<views::Label>(toast->children()[1]);
  ASSERT_TRUE(label);

  EXPECT_LE(toast->width(), narrow_display_width);
  EXPECT_LT(label->width(), label->GetPreferredSize({}).width());
  EXPECT_EQ(share_button->width(), share_button->GetPreferredSize({}).width());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_AccessToastMirrorsInRTL) {
  base::test::ScopedRestoreICUDefaultLocale scoped_locale("he");
  ASSERT_TRUE(base::i18n::IsRTL());

  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = CreateOverlayWithBubble(future.GetCallback());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->access_widgets_for_testing().size(), 1u);

  views::Widget* access_widget = overlay->access_widgets_for_testing()[0].get();
  access_widget->LayoutRootViewIfNecessary();
  views::Button* share_button = GetShareButton(access_widget);
  ASSERT_TRUE(share_button);
  views::View* toast = share_button->parent();
  ASSERT_EQ(toast->children().size(), 3u);
  views::View* icon_view = toast->children()[0];
  views::View* label = toast->children()[1];

  EXPECT_TRUE(toast->GetMirrored());
  EXPECT_NEAR(
      toast->GetMirroredBounds().CenterPoint().x(),
      access_widget->GetContentsView()->GetLocalBounds().CenterPoint().x(), 1);
  // In RTL, the button is visually on the left and the icon is on the right.
  EXPECT_LT(share_button->GetMirroredBounds().right(),
            label->GetMirroredBounds().x());
  EXPECT_LT(label->GetMirroredBounds().right(),
            icon_view->GetMirroredBounds().x());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_ShareButtonClosesWidgetsAndRequestsShare) {
  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = CreateOverlayWithBubble(future.GetCallback());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 1u);
  ASSERT_EQ(overlay->access_widgets_for_testing().size(), 1u);

  // Dispatch a real mouse click through the access widget's root view to cover
  // synchronous widget teardown during `ButtonController::OnMouseReleased()`.
  views::Widget* access_widget = overlay->access_widgets_for_testing()[0].get();
  access_widget->LayoutRootViewIfNecessary();
  views::Button* share_button = GetShareButton(access_widget);
  ASSERT_TRUE(share_button);
  ClickButton(access_widget, share_button);

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get().outcome, Outcome::kShareDisplayRequested);
  EXPECT_TRUE(future.Get().bitmap.empty());
  EXPECT_TRUE(overlay->widgets_for_testing().empty());
  EXPECT_TRUE(overlay->access_widgets_for_testing().empty());

  // Destroying the overlay afterwards does not invoke the callback again.
  overlay.reset();
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_EscapeOnAccessWidgetCancelsWithoutRequestingShare) {
  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = CreateOverlayWithBubble(future.GetCallback());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 1u);
  ASSERT_EQ(overlay->access_widgets_for_testing().size(), 1u);

  // Activate the access widget (as a click would) and dispatch Escape through
  // its FocusManager to verify accelerator registration end-to-end.
  views::Widget* access_widget = overlay->access_widgets_for_testing()[0].get();
  access_widget->Activate();
  EXPECT_TRUE(access_widget->GetFocusManager()->ProcessAccelerator(
      ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE)));

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get().outcome, Outcome::kCancelled);
  EXPECT_TRUE(future.Get().bitmap.empty());
  EXPECT_TRUE(overlay->widgets_for_testing().empty());
  EXPECT_TRUE(overlay->access_widgets_for_testing().empty());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest, CloseButtonCancelsOverlay) {
  SetDisplays({display::Display(1, gfx::Rect(0, 0, 800, 600))});

  base::test::TestFuture<const SkBitmap&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::Create(
      CreateTestBitmap(800, 600, SK_ColorRED),
      RegionCaptureSource::AllDisplays(), future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);

  views::Widget* widget = overlay->GetActiveWidgetForTesting();
  ASSERT_TRUE(widget);
  widget->LayoutRootViewIfNecessary();
  views::Button* close_button = GetCloseButton(widget);
  ASSERT_TRUE(close_button);
  EXPECT_TRUE(close_button->GetVisible());
  EXPECT_EQ(close_button->bounds(),
            gfx::Rect(800 - kExpectedCloseButtonHorizontalMargin -
                          kExpectedCloseButtonSize,
                      kExpectedCloseButtonTop, kExpectedCloseButtonSize,
                      kExpectedCloseButtonSize));

  ClickButton(widget, close_button);

  ASSERT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get().empty());
  EXPECT_TRUE(overlay->widgets_for_testing().empty());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_CloseButtonOnAccessWidgetCancelsWithoutRequestingShare) {
  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = CreateOverlayWithBubble(future.GetCallback());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->access_widgets_for_testing().size(), 1u);

  views::Widget* access_widget = overlay->access_widgets_for_testing()[0].get();
  access_widget->LayoutRootViewIfNecessary();
  views::Button* close_button = GetCloseButton(access_widget);
  ASSERT_TRUE(close_button);
  EXPECT_TRUE(close_button->GetVisible());
  EXPECT_EQ(close_button->bounds(),
            gfx::Rect(800 - kExpectedCloseButtonHorizontalMargin -
                          kExpectedCloseButtonSize,
                      kExpectedCloseButtonTop, kExpectedCloseButtonSize,
                      kExpectedCloseButtonSize));

  ClickButton(access_widget, close_button);

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get().outcome, Outcome::kCancelled);
  EXPECT_TRUE(future.Get().bitmap.empty());
  EXPECT_TRUE(overlay->widgets_for_testing().empty());
  EXPECT_TRUE(overlay->access_widgets_for_testing().empty());
}

// Access views mirror automatically in RTL; verify the close button is not
// double-mirrored back to the top-right.
TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_RTLCloseButtonOnAccessWidgetIsTopLeft) {
  base::test::ScopedRestoreICUDefaultLocale scoped_locale("he");
  ASSERT_TRUE(base::i18n::IsRTL());

  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = CreateOverlayWithBubble(future.GetCallback());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->access_widgets_for_testing().size(), 1u);

  views::Widget* access_widget = overlay->access_widgets_for_testing()[0].get();
  access_widget->LayoutRootViewIfNecessary();
  views::Button* close_button = GetCloseButton(access_widget);
  ASSERT_TRUE(close_button);
  EXPECT_EQ(
      close_button->GetMirroredBounds(),
      gfx::Rect(kExpectedCloseButtonHorizontalMargin, kExpectedCloseButtonTop,
                kExpectedCloseButtonSize, kExpectedCloseButtonSize));
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_TabTraversesFocusBetweenOverlayAndAccessButtons) {
  SetDisplays({display::Display(1, gfx::Rect(100, 100, 800, 600)),
               display::Display(2, gfx::Rect(900, 100, 800, 600)),
               display::Display(3, gfx::Rect(1700, 100, 800, 600))});

  RegionSelectDisplaysParams params;
  params.screenshots.emplace(1, CreateTestBitmap(800, 600, SK_ColorRED));

  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::CreateForDisplays(
      params, future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 1u);
  ASSERT_EQ(overlay->access_widgets_for_testing().size(), 2u);

  views::Widget* screenshot_widget = overlay->widgets_for_testing()[0].get();
  views::Widget* access_widget_0 =
      overlay->access_widgets_for_testing()[0].get();
  views::Widget* access_widget_1 =
      overlay->access_widgets_for_testing()[1].get();
  views::Button* screenshot_close = GetCloseButton(screenshot_widget);
  views::Button* share_0 = GetShareButton(access_widget_0);
  views::Button* close_0 = GetCloseButton(access_widget_0);
  views::Button* share_1 = GetShareButton(access_widget_1);
  views::Button* close_1 = GetCloseButton(access_widget_1);
  ASSERT_TRUE(screenshot_close);
  ASSERT_TRUE(share_0);
  ASSERT_TRUE(close_0);
  ASSERT_TRUE(share_1);
  ASSERT_TRUE(close_1);

  ExpectTabFocusCycle({screenshot_widget->GetContentsView(), screenshot_close,
                       share_0, close_0, share_1, close_1});
}

#if BUILDFLAG(IS_MAC)
TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_TabReachesAccessButtonWithoutFullKeyboardAccess) {
  ui::test::ScopedFakeFullKeyboardAccess::GetInstance()
      ->set_full_keyboard_access_state(false);

  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = CreateOverlayWithBubble(future.GetCallback());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 1u);
  ASSERT_EQ(overlay->access_widgets_for_testing().size(), 1u);

  views::Widget* screenshot_widget = overlay->widgets_for_testing()[0].get();
  views::Widget* access_widget = overlay->access_widgets_for_testing()[0].get();
  views::Button* share_button = GetShareButton(access_widget);
  ASSERT_TRUE(share_button);

  // Without Full Keyboard Access, Tab and Shift+Tab skip ACCESSIBLE_ONLY close
  // buttons and traverse directly between the overlay and the share button.
  ExpectTabFocusCycle({screenshot_widget->GetContentsView(), share_button});
}
#endif  // BUILDFLAG(IS_MAC)

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_SpaceActivatesFocusedAccessButton) {
  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = CreateOverlayWithBubble(future.GetCallback());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 1u);
  ASSERT_EQ(overlay->access_widgets_for_testing().size(), 1u);

  views::Widget* screenshot_widget = overlay->widgets_for_testing()[0].get();
  views::Widget* access_widget = overlay->access_widgets_for_testing()[0].get();
  views::Button* screenshot_close = GetCloseButton(screenshot_widget);
  views::Button* share_button = GetShareButton(access_widget);
  ASSERT_TRUE(screenshot_close);
  ASSERT_TRUE(share_button);

  SendKeyEvent(screenshot_widget, ui::VKEY_TAB);
  ASSERT_TRUE(screenshot_close->HasFocus());
  SendKeyEvent(screenshot_widget, ui::VKEY_TAB);
  ASSERT_TRUE(share_button->HasFocus());

  SendKeyEvent(access_widget, ui::VKEY_SPACE);
  if (views::PlatformStyle::kKeyClickActionOnSpace ==
      views::Button::KeyClickAction::kOnKeyRelease) {
    EXPECT_FALSE(future.IsReady());
    SendKeyEvent(access_widget, ui::VKEY_SPACE, ui::EF_NONE,
                 ui::EventType::kKeyReleased);
  }

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get().outcome, Outcome::kShareDisplayRequested);
  EXPECT_TRUE(future.Get().bitmap.empty());
  EXPECT_TRUE(overlay->widgets_for_testing().empty());
  EXPECT_TRUE(overlay->access_widgets_for_testing().empty());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_ReturnActivatesFocusedAccessButton) {
  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = CreateOverlayWithBubble(future.GetCallback());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 1u);
  ASSERT_EQ(overlay->access_widgets_for_testing().size(), 1u);

  views::Widget* access_widget = overlay->access_widgets_for_testing()[0].get();
  views::Button* share_button = GetShareButton(access_widget);
  ASSERT_TRUE(share_button);

  // Return must not trigger sharing when the access widget is active without
  // the share button focused (e.g. after clicking the dimmed scrim).
  access_widget->Activate();
  SendKeyEvent(access_widget, ui::VKEY_RETURN);
  EXPECT_FALSE(future.IsReady());

  SendKeyEvent(access_widget, ui::VKEY_TAB);
  ASSERT_TRUE(share_button->HasFocus());

#if BUILDFLAG(IS_MAC)
  // On macOS, Return while the close button is focused must not trigger Share.
  views::Button* access_close = GetCloseButton(access_widget);
  ASSERT_TRUE(access_close);
  SendKeyEvent(access_widget, ui::VKEY_TAB);
  ASSERT_TRUE(access_close->HasFocus());
  SendKeyEvent(access_widget, ui::VKEY_RETURN);
  EXPECT_FALSE(future.IsReady());

  SendKeyEvent(access_widget, ui::VKEY_TAB, ui::EF_SHIFT_DOWN);
  ASSERT_TRUE(share_button->HasFocus());
#endif  // BUILDFLAG(IS_MAC)

  SendKeyEvent(access_widget, ui::VKEY_RETURN);

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get().outcome, Outcome::kShareDisplayRequested);
  EXPECT_TRUE(future.Get().bitmap.empty());
  EXPECT_TRUE(overlay->widgets_for_testing().empty());
  EXPECT_TRUE(overlay->access_widgets_for_testing().empty());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_TabIgnoredWhileDraggingSelection) {
  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = CreateOverlayWithBubble(future.GetCallback());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 1u);
  ASSERT_EQ(overlay->access_widgets_for_testing().size(), 1u);

  views::Widget* screenshot_widget = overlay->widgets_for_testing()[0].get();
  views::Widget* access_widget = overlay->access_widgets_for_testing()[0].get();
  views::View* overlay_view = screenshot_widget->GetContentsView();
  views::Button* screenshot_close = GetCloseButton(screenshot_widget);
  views::Button* share_button = GetShareButton(access_widget);
  ASSERT_TRUE(overlay_view);
  ASSERT_TRUE(screenshot_close);
  ASSERT_TRUE(share_button);

  // Move focus onto the close button first so hiding it on drag start would
  // bounce activation to `access_widget` if `OnMousePressed()` did not reclaim
  // focus first.
  SendKeyEvent(screenshot_widget, ui::VKEY_TAB);
  ASSERT_TRUE(screenshot_close->HasFocus());

  StartMouseDrag(overlay_view, gfx::Point(10, 10), gfx::Point(60, 60));
  EXPECT_TRUE(screenshot_widget->IsActive());
  ExpectDragIgnoresTab(overlay_view, share_button, future);
  EXPECT_TRUE(screenshot_widget->IsActive());

  ReleaseMouseDrag(overlay_view, gfx::Point(60, 60));
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get().outcome, Outcome::kSelected);
  EXPECT_FALSE(future.Get().bitmap.empty());
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_TabIgnoredWhileDraggingOnSecondaryDisplay) {
  SetDisplays({display::Display(1, gfx::Rect(100, 100, 800, 600)),
               display::Display(2, gfx::Rect(900, 100, 800, 600)),
               display::Display(3, gfx::Rect(1700, 100, 800, 600))});
  SetCursorScreenPoint(gfx::Point(200, 200));

  RegionSelectDisplaysParams params;
  params.screenshots.emplace(1, CreateTestBitmap(800, 600, SK_ColorRED));
  params.screenshots.emplace(2, CreateTestBitmap(800, 600, SK_ColorBLUE));

  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::CreateForDisplays(
      params, future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 2u);
  ASSERT_EQ(overlay->access_widgets_for_testing().size(), 1u);

  views::View* secondary_view =
      overlay->widgets_for_testing()[1]->GetContentsView();
  views::Button* share_button =
      GetShareButton(overlay->access_widgets_for_testing()[0].get());
  ASSERT_TRUE(secondary_view);
  ASSERT_TRUE(share_button);

  StartMouseDrag(secondary_view, gfx::Point(10, 10), gfx::Point(60, 60));
  ExpectDragIgnoresTab(secondary_view, share_button, future);

  ReleaseMouseDrag(secondary_view, gfx::Point(60, 60));
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get().outcome, Outcome::kSelected);
  EXPECT_EQ(future.Get().bitmap.getColor(0, 0), SK_ColorBLUE);
}

TEST_F(OmniboxEverywhereRegionSelectOverlayTest,
       ForDisplays_TabTraversesAcrossMultipleSharedDisplays) {
  SetDisplays({display::Display(1, gfx::Rect(100, 100, 800, 600)),
               display::Display(2, gfx::Rect(900, 100, 800, 600))});
  SetCursorScreenPoint(gfx::Point(200, 200));

  RegionSelectDisplaysParams params;
  params.screenshots.emplace(1, CreateTestBitmap(800, 600, SK_ColorRED));
  params.screenshots.emplace(2, CreateTestBitmap(800, 600, SK_ColorBLUE));

  base::test::TestFuture<const RegionSelectDisplaysResult&> future;
  auto overlay = OmniboxEverywhereRegionSelectOverlay::CreateForDisplays(
      params, future.GetCallback(), GetContext());
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->widgets_for_testing().size(), 2u);
  EXPECT_TRUE(overlay->access_widgets_for_testing().empty());

  views::Widget* widget_0 = overlay->widgets_for_testing()[0].get();
  views::Widget* widget_1 = overlay->widgets_for_testing()[1].get();
  views::Button* close_0 = GetCloseButton(widget_0);
  views::Button* close_1 = GetCloseButton(widget_1);
  ASSERT_TRUE(close_0);
  ASSERT_TRUE(close_1);

  ExpectTabFocusCycle({widget_0->GetContentsView(), close_0,
                       widget_1->GetContentsView(), close_1});
}

}  // namespace omnibox_everywhere
