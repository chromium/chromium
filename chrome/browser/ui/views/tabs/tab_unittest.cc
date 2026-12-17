// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/tab.h"

#include <stddef.h>

#include <memory>
#include <utility>
#include <variant>

#include "base/i18n/rtl.h"
#include "base/memory/raw_ptr.h"
#include "base/test/icu_test_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_tick_clock.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/collaboration_messaging_tab_data.h"
#include "chrome/browser/ui/tabs/tab_accessibility.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/tabs/tab_types.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/tabs/fake_base_tab_strip_controller.h"
#include "chrome/browser/ui/views/tabs/fake_tab_slot_controller.h"
#include "chrome/browser/ui/views/tabs/hovercard/tab_hover_card_controller.h"
#include "chrome/browser/ui/views/tabs/tab/alert_indicator_button.h"
#include "chrome/browser/ui/views/tabs/tab/tab_close_button.h"
#include "chrome/browser/ui/views/tabs/tab/tab_icon.h"
#include "chrome/browser/ui/views/tabs/tab/tab_title.h"
#include "chrome/browser/ui/views/tabs/tab_slot_controller.h"
#include "chrome/browser/ui/views/tabs/tab_strip.h"
#include "chrome/browser/ui/views/tabs/tab_style_views.h"
#include "chrome/grit/theme_resources.h"
#include "chrome/test/base/test_theme_provider.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_test_widget.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/collaboration/public/messaging/message.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_alert.h"
#include "components/vector_icons/vector_icons.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/pointer/touch_ui_controller.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/color/color_id.h"
#include "ui/compositor/canvas_painter.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/favicon_size.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/flex_layout.h"
#include "ui/views/paint_info.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"

using ::testing::NiceMock;
using views::Widget;

namespace {

using collaboration::messaging::CollaborationEvent;
using collaboration::messaging::PersistentMessage;
using collaboration::messaging::PersistentNotificationType;

PersistentMessage CreateMessage(std::string given_name,
                                CollaborationEvent event) {
  data_sharing::GroupMember user;
  user.given_name = given_name;

  collaboration::messaging::MessageAttribution attr;
  attr.triggering_user = user;

  collaboration::messaging::PersistentMessage message;
  message.collaboration_event = event;
  message.attribution = attr;
  message.type = PersistentNotificationType::CHIP;

  return message;
}

// Provides a custom toolbar image, so active tabs paint a theme image fill.
class ToolbarImageThemeProvider : public TestThemeProvider {
 public:
  ToolbarImageThemeProvider() {
    SkBitmap bitmap;
    bitmap.allocN32Pixels(16, 16);
    bitmap.eraseColor(SK_ColorRED);
    image_ = gfx::ImageSkia::CreateFrom1xBitmap(bitmap);
  }

  // TestThemeProvider:
  gfx::ImageSkia* GetImageSkiaNamed(int id) const override {
    return id == IDR_THEME_TOOLBAR ? &image_ : nullptr;
  }
  bool HasCustomImage(int id) const override { return id == IDR_THEME_TOOLBAR; }

 private:
  mutable gfx::ImageSkia image_;
};

}  // namespace

class TabTest : public ChromeViewsTestBase {
 public:
  TabTest() {
    // Prevent the fake clock from starting at 0 which is the null time.
    fake_clock_.Advance(base::Milliseconds(2000));
  }
  ~TabTest() override = default;

  static TabIcon* GetTabIcon(Tab* tab) { return tab->icon_; }

  static views::Label* GetTabTitle(Tab* tab) { return tab->title_; }

  static views::ImageButton* GetAlertIndicator(Tab* tab) {
    return tab->alert_indicator_button_;
  }

  static const ui::ImageModel& GetShowingAgentIcon(
      const AlertIndicatorButton* indicator) {
    return indicator->showing_agent_icon_;
  }

  static bool HasAlertFadeAnimation(const AlertIndicatorButton* indicator) {
    return indicator->fade_animation_ != nullptr;
  }

  static void PaintAlertIndicatorContents(AlertIndicatorButton* indicator,
                                          gfx::Canvas* canvas) {
    indicator->PaintButtonContents(canvas);
  }

  static const gfx::ImageSkia& GetCachedAgentIcon(
      const AlertIndicatorButton* indicator) {
    return indicator->cached_agent_icon_skia_;
  }

  static TabCloseButton* GetCloseButton(Tab* tab) { return tab->close_button_; }

  static int GetTitleWidth(Tab* tab) { return tab->title_->bounds().width(); }

  static void EndTitleAnimation(Tab* tab) { tab->title_animation_.End(); }

  static void LayoutTab(Tab* tab) { views::test::RunScheduledLayout(tab); }

  static SkPath GetTabPath(Tab* tab,
                           TabStyle::PathType path_type,
                           float scale) {
    return tab->tab_style_views()->GetPath(path_type, scale, {});
  }

  static int VisibleIconCount(const Tab& tab) {
    return tab.showing_icon_ + tab.showing_alert_indicator_ +
           tab.showing_close_button_;
  }

  static void CheckForExpectedLayoutAndVisibilityOfElements(const Tab& tab) {
    // Check whether elements are visible when they are supposed to be, given
    // Tab size and tabs::TabData state.
    if (tab.data_.pinned) {
      EXPECT_EQ(1, VisibleIconCount(tab));
      if (tab.data_.alert_state.has_value()) {
        EXPECT_FALSE(tab.showing_icon_);
        EXPECT_TRUE(tab.showing_alert_indicator_);
      } else {
        EXPECT_TRUE(tab.showing_icon_);
        EXPECT_FALSE(tab.showing_alert_indicator_);
      }
      EXPECT_FALSE(tab.title_->GetVisible());
      EXPECT_FALSE(tab.showing_close_button_);
    } else if (tab.IsActive() &&
               !features::IsTabStripDeclutterActiveTabCloseHideEnabled()) {
      EXPECT_TRUE(tab.showing_close_button_);
      switch (VisibleIconCount(tab)) {
        case 1:
          EXPECT_FALSE(tab.showing_icon_);
          EXPECT_FALSE(tab.showing_alert_indicator_);
          break;
        case 2:
          if (tab.data_.alert_state.has_value()) {
            EXPECT_FALSE(tab.showing_icon_);
            EXPECT_TRUE(tab.showing_alert_indicator_);
          } else {
            EXPECT_TRUE(tab.showing_icon_);
            EXPECT_FALSE(tab.showing_alert_indicator_);
          }
          break;
        default:
          EXPECT_EQ(3, VisibleIconCount(tab));
          EXPECT_TRUE(tab.data_.alert_state.has_value());
          break;
      }
    } else {
      switch (VisibleIconCount(tab)) {
        case 1:
          EXPECT_FALSE(tab.showing_close_button_);
          if (!tab.data_.alert_state.has_value()) {
            EXPECT_FALSE(tab.showing_alert_indicator_);
            EXPECT_TRUE(tab.showing_icon_);
          } else {
            EXPECT_FALSE(tab.showing_icon_);
            EXPECT_TRUE(tab.showing_alert_indicator_);
          }
          break;
        case 2:
          EXPECT_TRUE(tab.showing_icon_);
          if (tab.data_.alert_state.has_value()) {
            EXPECT_TRUE(tab.showing_alert_indicator_);
            EXPECT_FALSE(tab.showing_close_button_);
          } else {
            EXPECT_FALSE(tab.showing_alert_indicator_);
            EXPECT_TRUE(tab.showing_close_button_);
          }
          break;
        default:
          EXPECT_EQ(3, VisibleIconCount(tab));
          EXPECT_TRUE(tab.data_.alert_state.has_value());
          break;
      }
    }

    // Check the tab icon's positioning. Icons should be positioned at the
    // start of the tab. Favicons should be centered within their icons. We
    // extend the bounds vertically down along the tab so that the crashed tabs
    // and alerts icons can be placed. This means that the true bounds are not
    // centered on the contents bounds.
    const gfx::Rect contents_bounds = tab.GetContentsBounds();
    if (tab.showing_icon_) {
      gfx::Rect icon_bounds = tab.icon_->bounds();
      icon_bounds.Inset(tab.icon_->GetInsets());
      if (tab.center_icon_) {
        EXPECT_LE(std::abs(icon_bounds.CenterPoint().x() -
                           tab.GetLocalBounds().CenterPoint().x()),
                  1);
      } else {
        EXPECT_LE(contents_bounds.x(), icon_bounds.x());
      }
      if (tab.title_->GetVisible()) {
        EXPECT_LE(tab.icon_->bounds().right(), tab.title_->x());
      }

      // Tab Icon content now exactly fit the content bounds.
      EXPECT_EQ(icon_bounds.y(), contents_bounds.y());
      EXPECT_GE(tab.icon_->bounds().bottom(), contents_bounds.bottom());
    }

    if (tab.showing_icon_ && tab.showing_alert_indicator_) {
      // When checking for overlap, other views should not overlap the main
      // favicon (covered by kFaviconSize) but can overlap the extra space
      // reserved for the attention indicator.
      int icon_visual_right = tab.icon_->bounds().x() + gfx::kFaviconSize;
      EXPECT_LE(icon_visual_right, GetAlertIndicatorBounds(tab).x());
    }

    if (tab.showing_alert_indicator_) {
      if (tab.title_->GetVisible()) {
        EXPECT_LE(tab.title_->bounds().right(),
                  GetAlertIndicatorBounds(tab).x());
      }
      if (tab.center_icon_) {
        EXPECT_LE(std::abs(GetAlertIndicatorBounds(tab).CenterPoint().x() -
                           tab.GetLocalBounds().CenterPoint().x()),
                  1);
      } else {
        EXPECT_LE(GetAlertIndicatorBounds(tab).right(),
                  contents_bounds.right());
      }

      // The alert indicator should be centered in the content bounds.
      gfx::Rect alert_bounds = GetAlertIndicatorBounds(tab);
      EXPECT_EQ(alert_bounds.CenterPoint().y(),
                contents_bounds.CenterPoint().y());
    }

    if (tab.showing_alert_indicator_ && tab.showing_close_button_) {
      // Note: The alert indicator can overlap the left-insets of the close box,
      // but should otherwise be to the left of the close button.
      EXPECT_LE(GetAlertIndicatorBounds(tab).right(),
                tab.close_button_->bounds().x() +
                    tab.close_button_->GetInsets().left());
    }
    if (tab.showing_close_button_) {
      // Note: The title bounds can overlap the left-insets of the close box,
      // but should otherwise be to the left of the close button.
      if (tab.title_->GetVisible()) {
        EXPECT_LE(tab.title_->bounds().right(),
                  tab.close_button_->bounds().x() +
                      tab.close_button_->GetInsets().left());
      }

      // The close button has a larger hit target than the content bounds.
      const gfx::Rect close_bounds = tab.close_button_->ConvertRectToParent(
          tab.close_button_->GetContentsBounds());
      EXPECT_LE(close_bounds.right(), tab.GetLocalBounds().right());
      EXPECT_LE(close_bounds.y(), contents_bounds.y());
      EXPECT_LE(contents_bounds.bottom(), close_bounds.bottom());
    }
  }

  static void StopFadeAnimationIfNecessary(const Tab& tab) {
    // Stop the fade animation directly instead of waiting an unknown number of
    // seconds.
    if (gfx::Animation* fade_animation =
            tab.alert_indicator_button_->fade_animation_.get()) {
      fade_animation->Stop();
    }
  }

  void SetupFakeClock(TabIcon* icon) { icon->clock_ = &fake_clock_; }

 private:
  static gfx::Rect GetAlertIndicatorBounds(const Tab& tab) {
    if (!tab.alert_indicator_button_) {
      ADD_FAILURE();
      return gfx::Rect();
    }
    return tab.alert_indicator_button_->bounds();
  }

  std::string original_locale_;
  base::SimpleTestTickClock fake_clock_;
};

class TabContentsTest : public ChromeViewsTestBase {
 public:
  TabContentsTest() = default;
  TabContentsTest(const TabContentsTest&) = delete;
  TabContentsTest& operator=(const TabContentsTest&) = delete;
  ~TabContentsTest() override = default;

  void SetUp() override {
    ChromeViewsTestBase::SetUp();

    controller_ = new FakeBaseTabStripController;
    tab_strip_ =
        new TabStrip(std::unique_ptr<TabStripController>(controller_),
                     std::unique_ptr<NiceMock<TabHoverCardController>>());
    tab_strip_->Initialize();
    controller_->set_tab_strip(tab_strip_);

    // The tab strip must be added to the view hierarchy for it to create the
    // buttons.
    auto parent = std::make_unique<views::View>();
    views::FlexLayout* layout_manager =
        parent->SetLayoutManager(std::make_unique<views::FlexLayout>());
    layout_manager->SetOrientation(views::LayoutOrientation::kHorizontal)
        .SetDefault(
            views::kFlexBehaviorKey,
            views::FlexSpecification(views::MinimumFlexSizeRule::kScaleToZero,
                                     views::MaximumFlexSizeRule::kUnbounded));
    parent->AddChildViewRaw(tab_strip_.get());

    widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    widget_->SetContentsView(std::move(parent));
  }

  void TearDown() override {
    // All windows need to be closed before tear down.
    controller_ = nullptr;
    tab_strip_ = nullptr;
    widget_.reset();

    ChromeViewsTestBase::TearDown();
  }

 protected:
  bool showing_close_button(Tab* tab) const {
    return tab->showing_close_button_;
  }
  bool showing_icon(Tab* tab) const { return tab->showing_icon_; }
  bool showing_alert_indicator(Tab* tab) const {
    return tab->showing_alert_indicator_;
  }

  base::Time get_camera_mic_indicator_start_time(Tab* tab) {
    return tab->alert_indicator_button_->camera_mic_indicator_start_time_;
  }

  base::TimeDelta get_fadeout_animation_duration_for_testing_(Tab* tab) {
    return tab->alert_indicator_button_
        ->fadeout_animation_duration_for_testing_;
  }

  void StopAnimation(Tab* tab) {
    ASSERT_TRUE(tab->alert_indicator_button_->fade_animation_);
    tab->alert_indicator_button_->fade_animation_->Stop();
  }

  std::unique_ptr<tab_groups::CollaborationMessagingTabData>
  GetCollaborationData(ui::UnownedUserDataHost& unowned_user_data_host) {
    tabs::MockTabInterface mock_tab_interface;
    MockBrowserWindowInterface mock_browser_window_interface;

    EXPECT_CALL(mock_tab_interface, GetUnownedUserDataHost())
        .Times(1)
        .WillRepeatedly(testing::ReturnRef(unowned_user_data_host));

    EXPECT_CALL(mock_tab_interface, GetBrowserWindowInterface())
        .Times(1)
        .WillRepeatedly(testing::Return(&mock_browser_window_interface));

    EXPECT_CALL(mock_browser_window_interface, GetProfile())
        .Times(1)
        .WillRepeatedly(testing::Return(profile()));

    return std::make_unique<tab_groups::CollaborationMessagingTabData>(
        &mock_tab_interface);
  }

  TestingProfile* profile() { return &profile_; }

  // Owned by TabStrip.
  raw_ptr<FakeBaseTabStripController> controller_ = nullptr;
  raw_ptr<TabStrip> tab_strip_ = nullptr;
  std::unique_ptr<views::Widget> widget_;

  TestingProfile profile_;
};

TEST_F(TabTest, HitTest) {
  auto tab_slot_controller = std::make_unique<FakeTabSlotController>();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  Tab* tab = widget->SetContentsView(
      std::make_unique<Tab>(tabs::TabHandle(1), tab_slot_controller.get()));
  tab->SizeToPreferredSize();

  // Attempt to click on the left curved extender. this is not a part of the
  // hit target.
  // x ╭─────────╮
  //   │ Content │
  // ┏─╯         ╰─┐
  int middle_y = tab->height() / 2;
  EXPECT_FALSE(tab->HitTestPoint(gfx::Point(0, middle_y)));

  // Attempt to click above the tab. this is not a part of the hit target.
  //        x
  //   ╭─────────╮
  //   │ Content │
  // ┏─╯         ╰─┐
  int middle_x = tab->width() / 2;
  EXPECT_FALSE(tab->HitTestPoint(gfx::Point(middle_x, -1)));

  int tab_starting_y = GetLayoutConstant(LayoutConstant::kTabStripHeight) -
                       GetLayoutConstant(LayoutConstant::kTabHeight);

  // Attempt to click on the top pixel of the tab. This should be part of the
  // hit target.
  //   ╭────x────╮
  //   │ Content │
  // ┏─╯         ╰─┐
  EXPECT_TRUE(tab->HitTestPoint(gfx::Point(middle_x, tab_starting_y)));

  // In maximized mode, attempt to click on the top pixel of the tab. This
  // should be part of the hit target.
  //   ╭────x────╮
  //   │ Content │
  // ┏─╯         ╰─┐
  widget->Maximize();
  EXPECT_TRUE(tab->HitTestPoint(gfx::Point(middle_x, tab_starting_y)));

  // Attempt to click on the left curved extender. this is not a part of the
  // hit target.
  // x ╭─────────╮
  //   │ Content │
  // ┏─╯         ╰─┐
  EXPECT_FALSE(tab->HitTestPoint(gfx::Point(0, tab_starting_y)));

  // Attempt to click on the right curved extender. this is not a part of the
  // hit target.
  //   ╭─────────╮ x
  //   │ Content │
  // ┏─╯         ╰─┐
  EXPECT_FALSE(tab->HitTestPoint(gfx::Point(tab->width() - 1, tab_starting_y)));
}

TEST_F(TabTest, LayoutAndVisibilityOfElements) {
  static const std::optional<tabs::TabAlert> kAlertStatesToTest[] = {
      std::nullopt,
      tabs::TabAlert::kTabCapturing,
      tabs::TabAlert::kAudioPlaying,
      tabs::TabAlert::kAudioMuting,
      tabs::TabAlert::kPipPlaying,
  };

  auto controller = std::make_unique<FakeTabSlotController>();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  Tab* tab = widget->SetContentsView(
      std::make_unique<Tab>(tabs::TabHandle(1), controller.get()));

  SkBitmap bitmap;
  bitmap.allocN32Pixels(16, 16);
  tabs::TabData data;
  data.favicon =
      ui::ImageModel::FromImageSkia(gfx::ImageSkia::CreateFrom1xBitmap(bitmap));

  // Perform layout over all possible combinations, checking for correct
  // results.
  for (bool is_pinned_tab : {false, true}) {
    for (bool is_active_tab : {false, true}) {
      for (std::optional<tabs::TabAlert> alert_state : kAlertStatesToTest) {
        SCOPED_TRACE(
            ::testing::Message()
            << (is_active_tab ? "Active " : "Inactive ")
            << (is_pinned_tab ? "pinned " : "")
            << "tab with alert indicator state "
            << (alert_state ? static_cast<int>(alert_state.value()) : -1));

        data.pinned = is_pinned_tab;
        controller->SetActiveTab(is_active_tab ? tab : nullptr);
        data.alert_state = alert_state;
        tab->SetDataForTesting(data);
        StopFadeAnimationIfNecessary(*tab);

        // Test layout for every width from standard to minimum.
        int width, min_width;
        if (is_pinned_tab) {
          width = min_width =
              tab->tab_style()->GetPinnedWidth(/*is_split=*/false);
        } else {
          width = tab->tab_style()->GetStandardWidth(/*is_split=*/false);
          min_width =
              is_active_tab
                  ? TabStyle::Get()->GetMinimumActiveWidth(/*is_split=*/false)
                  : TabStyle::Get()->GetMinimumInactiveWidth();
        }
        const int height = GetLayoutConstant(LayoutConstant::kTabHeight);
        for (; width >= min_width; --width) {
          SCOPED_TRACE(::testing::Message() << "width=" << width);
          tab->SetBounds(0, 0, width, height);  // Invokes layout.
          CheckForExpectedLayoutAndVisibilityOfElements(*tab);
        }
      }
    }
  }
}

// Regression test for http://crbug.com/40310973. Performing layout more than
// once shouldn't change the insets of the close button.
TEST_F(TabTest, CloseButtonLayout) {
  FakeTabSlotController tab_slot_controller;
  Tab tab(tabs::TabHandle(1), &tab_slot_controller);
  tab.SetBounds(0, 0, 100, 50);
  LayoutTab(&tab);
  gfx::Insets close_button_insets = GetCloseButton(&tab)->GetInsets();
  LayoutTab(&tab);
  gfx::Insets close_button_insets_2 = GetCloseButton(&tab)->GetInsets();
  EXPECT_EQ(close_button_insets.top(), close_button_insets_2.top());
  EXPECT_EQ(close_button_insets.left(), close_button_insets_2.left());
  EXPECT_EQ(close_button_insets.bottom(), close_button_insets_2.bottom());
  EXPECT_EQ(close_button_insets.right(), close_button_insets_2.right());
}

// Regression test for http://crbug.com/40468176. Ensure TabCloseButton does not
// get focus on right click.
TEST_F(TabTest, CloseButtonFocus) {
  auto controller = std::make_unique<FakeTabSlotController>();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  Tab* tab = widget->SetContentsView(
      std::make_unique<Tab>(tabs::TabHandle(1), controller.get()));

  TabCloseButton* tab_close_button = GetCloseButton(tab);

  // Verify tab_close_button does not get focus on right click.
  ui::MouseEvent right_click_event(ui::EventType::kKeyPressed, gfx::Point(),
                                   gfx::Point(), base::TimeTicks(),
                                   ui::EF_RIGHT_MOUSE_BUTTON, 0);
  tab_close_button->OnMousePressed(right_click_event);
  EXPECT_NE(tab_close_button,
            tab_close_button->GetFocusManager()->GetFocusedView());
}

// Tests expected changes to the ThrobberView state when the WebContents loading
// state changes or the animation timer (usually in BrowserView) triggers.
TEST_F(TabTest, LayeredThrobber) {
  auto tab_slot_controller = std::make_unique<FakeTabSlotController>();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  Tab* tab = widget->SetContentsView(
      std::make_unique<Tab>(tabs::TabHandle(1), tab_slot_controller.get()));
  tab->SizeToPreferredSize();

  TabIcon* icon = GetTabIcon(tab);
  SetupFakeClock(icon);
  tabs::TabData data;
  data.visible_url = GURL("http://example.com");
  EXPECT_FALSE(icon->GetShowingLoadingAnimation());
  EXPECT_EQ(tabs::TabNetworkState::kNone, tab->data().network_state);

  // Simulate a "normal" tab load: should paint to a layer.
  data.network_state = tabs::TabNetworkState::kWaiting;
  tab->SetDataForTesting(data);
  EXPECT_TRUE(tab_slot_controller->CanPaintThrobberToLayer());
  EXPECT_TRUE(icon->GetShowingLoadingAnimation());
  EXPECT_TRUE(icon->layer());
  data.network_state = tabs::TabNetworkState::kLoading;
  tab->SetDataForTesting(data);
  EXPECT_TRUE(icon->GetShowingLoadingAnimation());
  EXPECT_TRUE(icon->layer());
  data.network_state = tabs::TabNetworkState::kNone;
  tab->SetDataForTesting(data);
  EXPECT_FALSE(icon->GetShowingLoadingAnimation());

  // Simulate a tab that should hide throbber.
  data.should_hide_throbber = true;
  tab->SetDataForTesting(data);
  EXPECT_FALSE(icon->GetShowingLoadingAnimation());
  data.network_state = tabs::TabNetworkState::kWaiting;
  tab->SetDataForTesting(data);
  EXPECT_FALSE(icon->GetShowingLoadingAnimation());
  data.network_state = tabs::TabNetworkState::kLoading;
  tab->SetDataForTesting(data);
  EXPECT_FALSE(icon->GetShowingLoadingAnimation());
  data.network_state = tabs::TabNetworkState::kNone;
  tab->SetDataForTesting(data);
  EXPECT_FALSE(icon->GetShowingLoadingAnimation());

  // Simulate a tab that should not hide throbber.
  data.should_hide_throbber = false;
  data.network_state = tabs::TabNetworkState::kWaiting;
  tab->SetDataForTesting(data);
  EXPECT_TRUE(tab_slot_controller->CanPaintThrobberToLayer());
  EXPECT_TRUE(icon->GetShowingLoadingAnimation());
  EXPECT_TRUE(icon->layer());
  data.network_state = tabs::TabNetworkState::kLoading;
  tab->SetDataForTesting(data);
  EXPECT_TRUE(icon->GetShowingLoadingAnimation());
  EXPECT_TRUE(icon->layer());
  data.network_state = tabs::TabNetworkState::kNone;
  tab->SetDataForTesting(data);
  EXPECT_FALSE(icon->GetShowingLoadingAnimation());

  // After loading is done, simulate another resource starting to load.
  data.network_state = tabs::TabNetworkState::kWaiting;
  tab->SetDataForTesting(data);
  EXPECT_TRUE(icon->GetShowingLoadingAnimation());

  // Reset.
  data.network_state = tabs::TabNetworkState::kNone;
  tab->SetDataForTesting(data);
  EXPECT_FALSE(icon->GetShowingLoadingAnimation());

  // Simulate a drag started and stopped during a load: layer painting stops
  // temporarily.
  data.network_state = tabs::TabNetworkState::kWaiting;
  tab->SetDataForTesting(data);
  EXPECT_TRUE(icon->GetShowingLoadingAnimation());
  EXPECT_TRUE(icon->layer());
  tab_slot_controller->set_paint_throbber_to_layer(false);
  tab->StepLoadingAnimation(base::Milliseconds(100));
  EXPECT_TRUE(icon->GetShowingLoadingAnimation());
  EXPECT_FALSE(icon->layer());
  tab_slot_controller->set_paint_throbber_to_layer(true);
  tab->StepLoadingAnimation(base::Milliseconds(100));
  EXPECT_TRUE(icon->GetShowingLoadingAnimation());
  EXPECT_TRUE(icon->layer());
  data.network_state = tabs::TabNetworkState::kNone;
  tab->SetDataForTesting(data);
  EXPECT_FALSE(icon->GetShowingLoadingAnimation());

  // Simulate a tab load starting and stopping during tab dragging:
  // no layer painting.
  tab_slot_controller->set_paint_throbber_to_layer(false);
  data.network_state = tabs::TabNetworkState::kWaiting;
  tab->SetDataForTesting(data);
  EXPECT_TRUE(icon->GetShowingLoadingAnimation());
  EXPECT_FALSE(icon->layer());
  data.network_state = tabs::TabNetworkState::kNone;
  tab->SetDataForTesting(data);
  EXPECT_FALSE(icon->GetShowingLoadingAnimation());
}

TEST_F(TabTest, EmptyBoundsDeferPaintToLayer) {
  TabIcon icon;
  ASSERT_TRUE(icon.GetContentsBounds().IsEmpty());

  tabs::TabData data;
  data.network_state = tabs::TabNetworkState::kWaiting;
  icon.SetData(data, /*can_paint_to_layer=*/true);
  EXPECT_FALSE(icon.layer());

  icon.SetBounds(0, 0, gfx::kFaviconSize, gfx::kFaviconSize);
  ASSERT_FALSE(icon.GetContentsBounds().IsEmpty());
  EXPECT_TRUE(icon.layer());

  icon.SetBounds(0, 0, 0, 0);
  EXPECT_TRUE(icon.layer());

  data.network_state = tabs::TabNetworkState::kNone;
  icon.SetData(data, /*can_paint_to_layer=*/true);
  EXPECT_FALSE(icon.layer());

  icon.SetBounds(0, 0, gfx::kFaviconSize, gfx::kFaviconSize);
  EXPECT_FALSE(icon.layer());
}

TEST_F(TabTest, SetDataUpdatesCanPaintToLayerBeforeUpdateThrobber) {
  TabIcon icon;
  icon.SetBounds(0, 0, 100, 100);
  ASSERT_FALSE(icon.GetContentsBounds().IsEmpty());

  tabs::TabData data;
  data.network_state = tabs::TabNetworkState::kNone;
  icon.SetData(data, /*can_paint_to_layer=*/true);
  ASSERT_FALSE(icon.layer());

  base::HistogramTester histogram_tester;
  data.network_state = tabs::TabNetworkState::kWaiting;
  icon.SetData(data, /*can_paint_to_layer=*/false);
  EXPECT_FALSE(icon.layer());
  histogram_tester.ExpectTotalCount("Tab.Icon.UpdateThrobber.Time.NotCached",
                                    0);
}

TEST_F(TabTest, TitleHiddenWhenSmall) {
  FakeTabSlotController tab_slot_controller;
  Tab tab(tabs::TabHandle(1), &tab_slot_controller);
  tab.SetBounds(0, 0, 100, 50);
  EXPECT_GT(GetTitleWidth(&tab), 0);
  tab.SetBounds(0, 0, 0, 50);
  EXPECT_EQ(0, GetTitleWidth(&tab));
}

TEST_F(TabTest, FaviconDoesntMoveWhenShowingAlertIndicator) {
  auto controller = std::make_unique<FakeTabSlotController>();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);

  for (bool is_active_tab : {false, true}) {
    Tab* tab = widget->SetContentsView(
        std::make_unique<Tab>(tabs::TabHandle(1), controller.get()));
    controller->SetActiveTab(is_active_tab ? tab : nullptr);
    tab->SizeToPreferredSize();

    views::View* icon = GetTabIcon(tab);
    int icon_x = icon->x();
    tabs::TabData data;
    data.alert_state = {tabs::TabAlert::kAudioPlaying};
    tab->SetDataForTesting(data);
    EXPECT_EQ(icon_x, icon->x());
  }
}

TEST_F(TabTest, SmallTabsHideCloseButton) {
  auto controller = std::make_unique<FakeTabSlotController>();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  Tab* tab = widget->SetContentsView(
      std::make_unique<Tab>(tabs::TabHandle(1), controller.get()));
  const bool use_declutter_threshold =
      features::IsTabStripDeclutterInactiveTabCloseHideEnabled();
  const int width =
      tab->tab_style_views()->GetContentsInsets().width() +
      (use_declutter_threshold
           ? gfx::kFaviconSize +
                 features::kTabStripDeclutterMaxTabWidthForCloseHide.Get() + 1
           : Tab::kMinimumContentsWidthForCloseButtons);
  tab->SetBounds(0, 0, width, 50);
  const views::View* close = GetCloseButton(tab);
  EXPECT_TRUE(close->GetVisible());

  // Shrink the tab. The close button should disappear.
  tab->SetBounds(0, 0, width - 1, 50);
  EXPECT_FALSE(close->GetVisible());
}

TEST_F(TabTest, CloseButtonVisibilityInDeclutteredState) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kTabStripDeclutter, features::kTabStripDeclutterFollowUp}, {});

  auto controller = std::make_unique<FakeTabSlotController>();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  Tab* tab = widget->SetContentsView(
      std::make_unique<Tab>(tabs::TabHandle(1), controller.get()));

  // Use a large enough initial width to ensure non-decluttered state.
  const int initial_available_width = 150;
  const int initial_width =
      tab->tab_style_views()->GetContentsInsets().width() +
      initial_available_width + gfx::kFaviconSize;
  tab->parent()->SetBounds(0, 0, initial_width, 50);
  const views::View* close = GetCloseButton(tab);

  widget->Show();
  widget->Activate();
  tab->GetFocusManager()->ClearFocus();

  // In non-decluttered state (available width > max), close button should be
  // visible. We add favicon width because it's subtracted before the declutter
  // check.
  const int non_decluttered_available_width = 150;
  const int non_decluttered_width =
      tab->tab_style_views()->GetContentsInsets().width() +
      non_decluttered_available_width + gfx::kFaviconSize;
  tab->parent()->SetBounds(0, 0, non_decluttered_width, 50);
  tab->InvalidateLayout();
  LayoutTab(tab);
  EXPECT_TRUE(close->GetVisible());

  // In decluttered state (available width <= max), close button should be
  // hidden for an inactive, unhovered tab.
  const int decluttered_available_width = 80;
  const int decluttered_width =
      tab->tab_style_views()->GetContentsInsets().width() +
      decluttered_available_width + gfx::kFaviconSize;
  tab->parent()->SetBounds(0, 0, decluttered_width, 50);
  tab->InvalidateLayout();
  LayoutTab(tab);
  EXPECT_FALSE(close->GetVisible());

  // If hovered, it should be visible even in decluttered state.
  tab->OnMouseEntered(ui::MouseEvent(ui::EventType::kMouseMoved, gfx::Point(),
                                     gfx::Point(), base::TimeTicks(), 0, 0));
  tab->InvalidateLayout();
  LayoutTab(tab);
  EXPECT_TRUE(close->GetVisible());

  tab->OnMouseExited(ui::MouseEvent(ui::EventType::kMouseMoved, gfx::Point(),
                                    gfx::Point(), base::TimeTicks(), 0, 0));
  tab->InvalidateLayout();
  LayoutTab(tab);
  EXPECT_FALSE(close->GetVisible());

  // If the tab is focused, the close button becomes visible and can then be
  // focused.
  tab->GetFocusManager()->SetFocusedView(tab);
  tab->InvalidateLayout();
  LayoutTab(tab);
  EXPECT_TRUE(close->GetVisible());

  // If focus moves to the close button, it should remain visible.
  tab->GetFocusManager()->SetFocusedView(const_cast<views::View*>(close));
  tab->InvalidateLayout();
  LayoutTab(tab);
  EXPECT_TRUE(close->GetVisible());

  tab->GetFocusManager()->ClearFocus();
  tab->InvalidateLayout();
  LayoutTab(tab);
  EXPECT_FALSE(close->GetVisible());

  // Active tab should show close button at decluttered width.
  controller->SetActiveTab(tab);
  tab->InvalidateLayout();
  LayoutTab(tab);
  EXPECT_TRUE(close->GetVisible());
}

TEST_F(TabTest, ActiveTabFaviconSwapWithCloseOnHover) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kTabStripDeclutter, features::kTabStripDeclutterFollowUp}, {});

  auto controller = std::make_unique<FakeTabSlotController>();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  Tab* tab = widget->SetContentsView(
      std::make_unique<Tab>(tabs::TabHandle(1), controller.get()));
  controller->SetActiveTab(tab);

  tabs::TabData data;
  data.should_display_favicon = true;
  tab->SetDataForTesting(data);

  const int close_button_width =
      GetLayoutConstant(LayoutConstant::kTabCloseButtonSize) +
      GetLayoutConstant(LayoutConstant::kTabAfterTitlePadding);
  const int favicon_width = gfx::kFaviconSize;

  // Set width such that it can fit favicon OR close button, but not both.
  const int insets_width = tab->tab_style_views()->GetContentsInsets().width();
  const int available_width = favicon_width + close_button_width - 1;
  const int total_width = available_width + insets_width;

  widget->SetBounds(gfx::Rect(0, 0, total_width, 50));
  tab->InvalidateLayout();
  LayoutTab(tab);

  const views::View* close = GetCloseButton(tab);
  const views::View* icon = GetTabIcon(tab);

  // Active tab should show favicon and hide close button when space is limited.
  EXPECT_FALSE(close->GetVisible());
  EXPECT_TRUE(icon->GetVisible());

  // On hover, it should show close button and hide favicon.
  tab->OnMouseEntered(ui::MouseEvent(ui::EventType::kMouseMoved, gfx::Point(),
                                     gfx::Point(), base::TimeTicks(), 0, 0));
  tab->InvalidateLayout();
  LayoutTab(tab);
  EXPECT_TRUE(close->GetVisible());
  EXPECT_FALSE(icon->GetVisible());

  // On exit, it should swap back.
  tab->OnMouseExited(ui::MouseEvent(ui::EventType::kMouseMoved, gfx::Point(),
                                    gfx::Point(), base::TimeTicks(), 0, 0));
  tab->InvalidateLayout();
  LayoutTab(tab);
  EXPECT_FALSE(close->GetVisible());
  EXPECT_TRUE(icon->GetVisible());
}

TEST_F(TabTest, ActiveTabCloseHideDisabledByParam) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kTabStripDeclutter, {}},
       {features::kTabStripDeclutterFollowUp,
        {{features::kTabStripDeclutterActiveTabCloseHideEnabled.name,
          "false"}}}},
      {});

  auto controller = std::make_unique<FakeTabSlotController>();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  Tab* tab = widget->SetContentsView(
      std::make_unique<Tab>(tabs::TabHandle(1), controller.get()));
  controller->SetActiveTab(tab);

  tabs::TabData data;
  data.should_display_favicon = true;
  tab->SetDataForTesting(data);

  const int close_button_width =
      GetLayoutConstant(LayoutConstant::kTabCloseButtonSize) +
      GetLayoutConstant(LayoutConstant::kTabAfterTitlePadding);
  const int favicon_width = gfx::kFaviconSize;

  // Set width such that it can fit favicon OR close button, but not both.
  const int insets_width = tab->tab_style_views()->GetContentsInsets().width();
  const int available_width = favicon_width + close_button_width - 1;
  const int total_width = available_width + insets_width;

  widget->SetBounds(gfx::Rect(0, 0, total_width, 50));
  tab->InvalidateLayout();
  LayoutTab(tab);

  const views::View* close = GetCloseButton(tab);
  const views::View* icon = GetTabIcon(tab);

  // With active_tab_close_hide disabled, the active tab should always show the
  // close button and hide the favicon when space is limited, even unhovered.
  EXPECT_TRUE(close->GetVisible());
  EXPECT_FALSE(icon->GetVisible());
}

TEST_F(TabTest, CloseButtonVisibilityCustomMaxTabWidthParam) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kTabStripDeclutter, {}},
       {features::kTabStripDeclutterFollowUp,
        {{features::kTabStripDeclutterMaxTabWidthForCloseHide.name, "120"}}}},
      {});

  auto controller = std::make_unique<FakeTabSlotController>();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  Tab* tab = widget->SetContentsView(
      std::make_unique<Tab>(tabs::TabHandle(1), controller.get()));

  const int insets_width = tab->tab_style_views()->GetContentsInsets().width();
  const views::View* close = GetCloseButton(tab);

  widget->Show();
  widget->Activate();
  tab->GetFocusManager()->ClearFocus();

  // At available width 110 (above the default 100, but <= custom 120), close
  // button should be hidden for an inactive, unhovered tab.
  tab->parent()->SetBounds(0, 0, insets_width + 110 + gfx::kFaviconSize, 50);
  tab->InvalidateLayout();
  LayoutTab(tab);
  EXPECT_FALSE(close->GetVisible());

  // At available width 130 (> custom 120), close button should be visible.
  tab->parent()->SetBounds(0, 0, insets_width + 130 + gfx::kFaviconSize, 50);
  tab->InvalidateLayout();
  LayoutTab(tab);
  EXPECT_TRUE(close->GetVisible());
}

TEST_F(TabTest, InactiveTabCloseHideDisabledByParam) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kTabStripDeclutter, {}},
       {features::kTabStripDeclutterFollowUp,
        {{features::kTabStripDeclutterInactiveTabCloseHideEnabled.name,
          "false"}}}},
      {});

  auto controller = std::make_unique<FakeTabSlotController>();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  Tab* tab = widget->SetContentsView(
      std::make_unique<Tab>(tabs::TabHandle(1), controller.get()));

  const int insets_width = tab->tab_style_views()->GetContentsInsets().width();
  const views::View* close = GetCloseButton(tab);

  widget->Show();
  widget->Activate();
  tab->GetFocusManager()->ClearFocus();

  // At available width 80 (<= default 100, but >= minimum width for close
  // buttons), close button should remain visible when inactive_tab_close_hide
  // is false.
  tab->parent()->SetBounds(0, 0, insets_width + 80 + gfx::kFaviconSize, 50);
  tab->InvalidateLayout();
  LayoutTab(tab);
  EXPECT_TRUE(close->GetVisible());
}

TEST_F(TabTest, CloseButtonOnlyIconShowingOnHoverAndCentered) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kTabStripDeclutter);

  auto controller = std::make_unique<FakeTabSlotController>();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  Tab* tab = widget->SetContentsView(
      std::make_unique<Tab>(tabs::TabHandle(1), controller.get()));
  controller->SetActiveTab(tab);

  tabs::TabData data;
  data.should_display_favicon = true;
  tab->SetDataForTesting(data);

  // Make the tab small enough so that only the close button shows
  // and it is centered.
  const int max_width_to_center_icon =
      GetLayoutConstant(LayoutConstant::kTabPreTitlePadding) +
      GetLayoutConstant(LayoutConstant::kTabAfterTitlePadding);

  const int insets_width = tab->tab_style_views()->GetContentsInsets().width();
  const int total_width =
      insets_width + GetLayoutConstant(LayoutConstant::kTabCloseButtonSize) +
      max_width_to_center_icon - 1;

  widget->SetBounds(gfx::Rect(0, 0, total_width, 50));
  LayoutTab(tab);
  // On hover, it should show close button and hide favicon.
  tab->OnMouseEntered(ui::MouseEvent(ui::EventType::kMouseMoved, gfx::Point(),
                                     gfx::Point(), base::TimeTicks(), 0, 0));
  tab->InvalidateLayout();
  LayoutTab(tab);

  // Active tab should show favicon and hide close button when space is limited.
  EXPECT_TRUE(GetCloseButton(tab)->GetVisible());
  EXPECT_FALSE(GetTabIcon(tab)->GetVisible());
  // Close button should be centered.
  EXPECT_LE(std::abs(tab->width() / 2 -
                     GetCloseButton(tab)->bounds().CenterPoint().x()),
            1);
}

TEST_F(TabTest, ExtraLeftPaddingShownOnSiteWithoutFavicon) {
  auto controller = std::make_unique<FakeTabSlotController>();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  Tab* tab = widget->SetContentsView(
      std::make_unique<Tab>(tabs::TabHandle(1), controller.get()));

  tab->SizeToPreferredSize();
  const views::View* icon = GetTabIcon(tab);
  const int icon_x = icon->x() + icon->GetInsets().left();

  // Remove the favicon.
  tabs::TabData data;
  data.should_display_favicon = false;
  tab->SetDataForTesting(data);
  EndTitleAnimation(tab);
  EXPECT_FALSE(icon->GetVisible());
  // Title should be placed where the favicon was.
  EXPECT_EQ(icon_x, GetTabTitle(tab)->x());
}

TEST_F(TabTest, ExtraAlertPaddingNotShownOnSmallActiveTab) {
  auto controller = std::make_unique<FakeTabSlotController>();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  Tab* tab = widget->SetContentsView(
      std::make_unique<Tab>(tabs::TabHandle(1), controller.get()));
  controller->SetActiveTab(tab);
  tabs::TabData data;
  data.alert_state = {tabs::TabAlert::kAudioPlaying};
  tab->SetDataForTesting(data);

  tab->SetBounds(0, 0, 200, 50);
  EXPECT_TRUE(GetTabIcon(tab)->GetVisible());
  const views::View* close = GetCloseButton(tab);
  const views::View* alert = GetAlertIndicator(tab);
  const int original_spacing = close->x() - alert->bounds().right();

  if (features::IsTabStripDeclutterActiveTabCloseHideEnabled()) {
    tab->SetBounds(0, 0, 90, 50);
    EXPECT_TRUE(GetTabIcon(tab)->GetVisible());
    EXPECT_TRUE(close->GetVisible());
    EXPECT_TRUE(alert->GetVisible());

    // The alert indicator moves closer because the extra padding is gone.
    EXPECT_LT(close->x() - alert->bounds().right(), original_spacing);

    tab->SetBounds(0, 0, 89, 50);
    EXPECT_TRUE(GetTabIcon(tab)->GetVisible());
    EXPECT_FALSE(close->GetVisible());
    EXPECT_TRUE(alert->GetVisible());

    tab->SetBounds(0, 0, 71, 50);
    EXPECT_FALSE(GetTabIcon(tab)->GetVisible());
    EXPECT_FALSE(close->GetVisible());
    EXPECT_TRUE(alert->GetVisible());
  } else {
    tab->SetBounds(0, 0, 90, 50);
    EXPECT_FALSE(GetTabIcon(tab)->GetVisible());

    tab->SetBounds(0, 0, 76, 50);
    EXPECT_TRUE(close->GetVisible());
    EXPECT_TRUE(alert->GetVisible());

    // The alert indicator moves closer because the extra padding is gone.
    EXPECT_LT(close->x() - alert->bounds().right(), original_spacing);

    tab->SetBounds(0, 0, 75, 50);
    EXPECT_TRUE(close->GetVisible());
    EXPECT_FALSE(alert->GetVisible());
  }
}

TEST_F(TabTest, TitleTextHasSufficientContrast) {
  constexpr SkColor kDarkGray = SkColorSetRGB(0x22, 0x22, 0x22);
  constexpr SkColor kLightGray = SkColorSetRGB(0x99, 0x99, 0x99);
  struct ColorScheme {
    SkColor bg_active;
    SkColor fg_active;
    SkColor bg_inactive;
    SkColor fg_inactive;
  } color_schemes[] = {
      {
          SK_ColorBLACK,
          SK_ColorWHITE,
          SK_ColorBLACK,
          SK_ColorWHITE,
      },
      {
          SK_ColorBLACK,
          SK_ColorWHITE,
          SK_ColorWHITE,
          SK_ColorBLACK,
      },
      {
          kDarkGray,
          kLightGray,
          kDarkGray,
          kLightGray,
      },
  };

  auto controller = std::make_unique<FakeTabSlotController>();
  // Create a tab inside a Widget, so it has a theme provider, so the call to
  // UpdateForegroundColors() below doesn't no-op.
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  Tab* tab = widget->SetContentsView(
      std::make_unique<Tab>(tabs::TabHandle(1), controller.get()));

  for (const auto& colors : color_schemes) {
    tab->GetColorProvider()->SetColorForTesting(
        kColorTabBackgroundActiveFrameActive, colors.bg_active);
    tab->GetColorProvider()->SetColorForTesting(
        kColorTabBackgroundActiveFrameInactive, colors.bg_active);
    tab->GetColorProvider()->SetColorForTesting(
        kColorTabBackgroundInactiveFrameActive, colors.bg_inactive);
    tab->GetColorProvider()->SetColorForTesting(
        kColorTabBackgroundInactiveFrameInactive, colors.bg_inactive);
    tab->GetColorProvider()->SetColorForTesting(
        kColorTabForegroundActiveFrameActive, colors.fg_active);
    tab->GetColorProvider()->SetColorForTesting(
        kColorTabForegroundActiveFrameInactive, colors.fg_active);
    tab->GetColorProvider()->SetColorForTesting(
        kColorTabForegroundInactiveFrameActive, colors.fg_inactive);
    tab->GetColorProvider()->SetColorForTesting(
        kColorTabForegroundInactiveFrameInactive, colors.fg_inactive);
    for (TabActive active : {TabActive::kInactive, TabActive::kActive}) {
      controller->SetActiveTab(active == TabActive::kActive ? tab : nullptr);
      tab->UpdateForegroundColors();
      const SkColor fg_color = tab->title_->GetEnabledColor();
      const SkColor bg_color = TabStyle::Get()->GetTabBackgroundColor(
          active == TabActive::kActive ? TabStyle::TabSelectionState::kActive
                                       : TabStyle::TabSelectionState::kInactive,
          /*hovered=*/false, tab->GetWidget()->ShouldPaintAsActive(),
          tab->GetColorProvider());
      const float contrast = color_utils::GetContrastRatio(fg_color, bg_color);
      EXPECT_GE(contrast, color_utils::kMinimumReadableContrastRatio);
    }
  }
}

// Painting an active tab with a custom theme image must not crash when the
// tab has no BrowserView to align the image to.
TEST_F(TabTest, PaintActiveTabWithThemeImageWithoutBrowserView) {
  FakeTabSlotController controller;
  ASSERT_FALSE(controller.GetBrowserWindowInterface());
  auto widget = std::make_unique<ChromeTestWidget>();
  widget->Init(CreateParams(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                            views::Widget::InitParams::TYPE_WINDOW_FRAMELESS));
  widget->SetThemeProvider(std::make_unique<ToolbarImageThemeProvider>());
  Tab* tab = widget->SetContentsView(
      std::make_unique<Tab>(tabs::TabHandle(1), &controller));
  controller.SetActiveTab(tab);
  tab->SetBounds(0, 0, 100, GetLayoutConstant(LayoutConstant::kTabHeight));

  gfx::Canvas canvas(tab->size(), 1.0f, false);
  tab->tab_style_views()->PaintTab(&canvas);
}

TEST_F(TabTest, GlassFrameTabBackgroundColors) {
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  const ui::ColorProvider* color_provider = widget->GetColorProvider();

  // In a glass frame, selected tabs should have 80% opacity, and hovering a
  // selected tab should blend the hover state over the translucent color.
  constexpr SkAlpha kExpectedSelectedAlpha = 0.80 * SK_AlphaOPAQUE;
  for (bool frame_active : {false, true}) {
    const SkColor selected_bg = TabStyle::Get()->GetTabBackgroundColor(
        TabStyle::TabSelectionState::kSelected, /*hovered=*/false, frame_active,
        /*frame_glass=*/true, color_provider);
    EXPECT_EQ(SkColorGetA(selected_bg), kExpectedSelectedAlpha);

    const SkColor selected_hovered_bg = TabStyle::Get()->GetTabBackgroundColor(
        TabStyle::TabSelectionState::kSelected, /*hovered=*/true, frame_active,
        /*frame_glass=*/true, color_provider);
    EXPECT_NE(selected_hovered_bg, selected_bg);
    EXPECT_LT(SkColorGetA(selected_hovered_bg), SK_AlphaOPAQUE);
  }

  // Unhovered inactive tabs in a glass frame should be fully transparent.
  for (bool frame_active : {false, true}) {
    const SkColor inactive_bg = TabStyle::Get()->GetTabBackgroundColor(
        TabStyle::TabSelectionState::kInactive, /*hovered=*/false, frame_active,
        /*frame_glass=*/true, color_provider);
    EXPECT_EQ(SkColorGetA(inactive_bg), 0u);
  }
}

// This test verifies that the tab has its icon state updated when the alert
// animation fade-out finishes.
TEST_F(TabContentsTest, ShowsAndHidesAlertIndicator) {
  controller_->AddTab(0, TabActive::kInactive, TabPinned::kPinned);
  controller_->AddTab(1, TabActive::kActive);
  views::test::RunScheduledLayout(tab_strip_);
  Tab* media_tab = tab_strip_->tab_at(0);

  // Pinned inactive tab only has an icon.
  EXPECT_TRUE(showing_icon(media_tab));
  EXPECT_FALSE(showing_alert_indicator(media_tab));
  EXPECT_FALSE(showing_close_button(media_tab));

  tabs::TabData start_media;
  start_media.alert_state = {tabs::TabAlert::kAudioPlaying};
  start_media.pinned = media_tab->data().pinned;
  media_tab->SetDataForTesting(std::move(start_media));

  // When audio starts, pinned inactive tab shows indicator.
  EXPECT_FALSE(showing_icon(media_tab));
  EXPECT_TRUE(showing_alert_indicator(media_tab));
  EXPECT_FALSE(showing_close_button(media_tab));

  tabs::TabData stop_media;
  stop_media.pinned = media_tab->data().pinned;
  media_tab->SetDataForTesting(std::move(stop_media));

  // When audio ends, pinned inactive tab fades out indicator.
  EXPECT_FALSE(showing_icon(media_tab));
  EXPECT_TRUE(showing_alert_indicator(media_tab));
  EXPECT_FALSE(showing_close_button(media_tab));

  // Rather than flakily waiting some unknown number of seconds for the fade
  // out animation to stop, reach out and stop the fade animation directly,
  // to make sure that it updates the tab appropriately when it's done.
  StopAnimation(media_tab);

  EXPECT_TRUE(showing_icon(media_tab));
  EXPECT_FALSE(showing_alert_indicator(media_tab));
  EXPECT_FALSE(showing_close_button(media_tab));
}

// This test verifies that the alert indicator for a camera and/or mic is
// visible at least for 5 seconds even if a camera/mic stopped being used.
TEST_F(TabContentsTest, MinHoldDurationTest) {
  base::test::ScopedFeatureList scoped_feature_list_;

  controller_->AddTab(0, TabActive::kActive);
  views::test::RunScheduledLayout(tab_strip_);
  Tab* media_tab = tab_strip_->tab_at(0);

  EXPECT_FALSE(showing_alert_indicator(media_tab));

  EXPECT_EQ(base::Time(), get_camera_mic_indicator_start_time(media_tab));

  tabs::TabData start_media;
  start_media.alert_state = {tabs::TabAlert::kMediaRecording};
  start_media.pinned = media_tab->data().pinned;
  media_tab->SetDataForTesting(std::move(start_media));

  // When audio starts, pinned inactive tab shows indicator.
  EXPECT_TRUE(showing_alert_indicator(media_tab));
  EXPECT_NE(base::Time(), get_camera_mic_indicator_start_time(media_tab));

  tabs::TabData stop_media;
  stop_media.pinned = media_tab->data().pinned;
  media_tab->SetDataForTesting(std::move(stop_media));

  // The indicator's start time should be reset.
  EXPECT_EQ(base::Time(), get_camera_mic_indicator_start_time(media_tab));
  EXPECT_EQ(base::Seconds(5),
            get_fadeout_animation_duration_for_testing_(media_tab));
}

// This test verifies that the alert indicator for a camera and/or mic has
// 1-second fadeout animation after it was visible for longer than 5 seconds.
TEST_F(TabContentsTest, 1SecondFadeoutAnimationTest) {
  base::test::ScopedFeatureList scoped_feature_list_;

  controller_->AddTab(0, TabActive::kActive);
  views::test::RunScheduledLayout(tab_strip_);
  Tab* media_tab = tab_strip_->tab_at(0);

  EXPECT_FALSE(showing_alert_indicator(media_tab));

  EXPECT_EQ(base::Time(), get_camera_mic_indicator_start_time(media_tab));

  tabs::TabData start_media;
  start_media.alert_state = {tabs::TabAlert::kMediaRecording};
  start_media.pinned = media_tab->data().pinned;
  media_tab->SetDataForTesting(std::move(start_media));

  // When audio starts, pinned inactive tab shows indicator.
  EXPECT_TRUE(showing_alert_indicator(media_tab));
  EXPECT_NE(base::Time(), get_camera_mic_indicator_start_time(media_tab));

  // After the indicator was displayed for 6 seconds, it should have 1-second
  // fadeout animation.
  task_environment()->AdvanceClock(base::Seconds(6));
  base::RunLoop().RunUntilIdle();

  tabs::TabData stop_media;
  stop_media.pinned = media_tab->data().pinned;
  media_tab->SetDataForTesting(std::move(stop_media));

  // The indicator's start time should be reset.
  EXPECT_EQ(base::Time(), get_camera_mic_indicator_start_time(media_tab));
  EXPECT_EQ(base::Seconds(1),
            get_fadeout_animation_duration_for_testing_(media_tab));
}

TEST_F(TabTest, DiscardIndicatorResponsiveness) {
  auto controller = std::make_unique<FakeTabSlotController>();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  Tab* tab = widget->SetContentsView(
      std::make_unique<Tab>(tabs::TabHandle(1), controller.get()));
  const TabIcon* tab_icon = GetTabIcon(tab);

  struct TestCase {
    int tab_width;
    int expected_increased_radius;
  };
  std::list<TestCase> test_cases{
      {256, 2}, {45, 2}, {44, 2}, {43, 0}, {32, 0},
  };

  for (auto const& test_case : test_cases) {
    tab->SetBounds(0, 0, test_case.tab_width, 50);
    EXPECT_EQ(test_case.expected_increased_radius,
              tab_icon->increased_discard_indicator_radius_);
  }
}

TEST_F(TabTest, AccessibleProperties) {
  auto controller = std::make_unique<FakeTabSlotController>();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  Tab* tab = widget->SetContentsView(
      std::make_unique<Tab>(tabs::TabHandle(1), controller.get()));
  ui::AXNodeData data;

  tab->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(ax::mojom::Role::kTab, data.role);
}

TEST_F(TabContentsTest, AccessibleNameChanged) {
  controller_->AddTab(0, TabActive::kInactive, TabPinned::kPinned);

  tabs::TabData old_data = tab_strip_->tab_at(0)->data();
  tabs::TabData new_data = tab_strip_->tab_at(0)->data();
  EXPECT_FALSE(tabs::ShouldUpdateAccessibleName(old_data, new_data));

  EXPECT_FALSE(tabs::ShouldUpdateAccessibleName(old_data, new_data));

  new_data.title = u"new_title";
  EXPECT_TRUE(tabs::ShouldUpdateAccessibleName(old_data, new_data));
}

TEST_F(TabContentsTest, AccessibleNameChangesWithCollaborationMessages) {
  controller_->AddTab(0, TabActive::kInactive, TabPinned::kPinned);

  tabs::TabData old_data = tab_strip_->tab_at(0)->data();
  tabs::TabData new_data = tab_strip_->tab_at(0)->data();
  EXPECT_FALSE(tabs::ShouldUpdateAccessibleName(old_data, new_data));

  // Create message for new_data.
  ui::UnownedUserDataHost unowned_user_data_1;
  std::unique_ptr<tab_groups::CollaborationMessagingTabData>
      collaboration_messaging1 = GetCollaborationData(unowned_user_data_1);
  collaboration_messaging1->set_mocked_avatar_for_testing(gfx::Image());
  collaboration_messaging1->SetMessage(
      CreateMessage("Name1", CollaborationEvent::TAB_ADDED));
  new_data.collaboration_messaging = collaboration_messaging1->GetWeakPtr();

  EXPECT_TRUE(tabs::ShouldUpdateAccessibleName(old_data, new_data));

  // Create message with a different name for old_data.
  ui::UnownedUserDataHost unowned_user_data_2;
  std::unique_ptr<tab_groups::CollaborationMessagingTabData>
      collaboration_messaging2 = GetCollaborationData(unowned_user_data_2);
  collaboration_messaging2->set_mocked_avatar_for_testing(gfx::Image());
  collaboration_messaging2->SetMessage(
      CreateMessage("Name2", CollaborationEvent::TAB_ADDED));
  old_data.collaboration_messaging = collaboration_messaging2->GetWeakPtr();

  EXPECT_TRUE(tabs::ShouldUpdateAccessibleName(old_data, new_data));

  // Create message with a different event for old_data.
  ui::UnownedUserDataHost unowned_user_data_3;
  std::unique_ptr<tab_groups::CollaborationMessagingTabData>
      collaboration_messaging3 = GetCollaborationData(unowned_user_data_3);
  collaboration_messaging3->set_mocked_avatar_for_testing(gfx::Image());
  collaboration_messaging3->SetMessage(
      CreateMessage("Name1", CollaborationEvent::TAB_UPDATED));
  old_data.collaboration_messaging = collaboration_messaging3->GetWeakPtr();

  EXPECT_TRUE(tabs::ShouldUpdateAccessibleName(old_data, new_data));

  // Create a duplicate message for old_data.
  ui::UnownedUserDataHost unowned_user_data_4;
  std::unique_ptr<tab_groups::CollaborationMessagingTabData>
      collaboration_messaging4 = GetCollaborationData(unowned_user_data_4);
  collaboration_messaging4->set_mocked_avatar_for_testing(gfx::Image());
  collaboration_messaging4->SetMessage(
      CreateMessage("Name1", CollaborationEvent::TAB_ADDED));
  old_data.collaboration_messaging = collaboration_messaging4->GetWeakPtr();

  EXPECT_FALSE(tabs::ShouldUpdateAccessibleName(old_data, new_data));
}

TEST_F(TabTest, HideContentsWhenVeryNarrow) {
  auto controller = std::make_unique<FakeTabSlotController>();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  Tab* tab = widget->SetContentsView(
      std::make_unique<Tab>(tabs::TabHandle(1), controller.get()));

  // Set tab width to 1px.
  tab->SetBounds(0, 0, 1, 50);
  LayoutTab(tab);

  // Verify that all contents are hidden.
  EXPECT_FALSE(tab->showing_icon());
  EXPECT_FALSE(tab->showing_alert_indicator());
  EXPECT_FALSE(tab->showing_close_button());

  // Set tab width to 0px.
  tab->SetBounds(0, 0, 0, 50);
  LayoutTab(tab);

  // Verify that all contents are still hidden.
  EXPECT_FALSE(tab->showing_icon());
  EXPECT_FALSE(tab->showing_alert_indicator());
  EXPECT_FALSE(tab->showing_close_button());
}

TEST_F(TabTest, TabCloseButtonSizeInTouchMode) {
  ui::TouchUiController::TouchUiScoperForTesting scoper(true);

  auto controller = std::make_unique<FakeTabSlotController>();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  Tab* tab = widget->SetContentsView(
      std::make_unique<Tab>(tabs::TabHandle(1), controller.get()));
  tab->SizeToPreferredSize();

  TabCloseButton* button = GetCloseButton(tab);
  EXPECT_EQ(24, GetLayoutConstant(LayoutConstant::kTabCloseButtonSize));
  EXPECT_EQ(gfx::Size(36, 36), button->GetPreferredSize());
}

TEST_F(TabTest, SingleElementCentering) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kTabStripDeclutter);

  auto controller = std::make_unique<FakeTabSlotController>();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);

  // Put the tab in a container to prevent the widget from resizing it.
  views::View* container =
      widget->SetContentsView(std::make_unique<views::View>());
  Tab* tab = container->AddChildView(
      std::make_unique<Tab>(tabs::TabHandle(1), controller.get()));

  SkBitmap bitmap;
  bitmap.allocN32Pixels(16, 16);

  {
    SCOPED_TRACE("Favicon only");
    tabs::TabData data;
    data.favicon = ui::ImageModel::FromImageSkia(
        gfx::ImageSkia::CreateFrom1xBitmap(bitmap));
    data.should_display_favicon = true;
    data.alert_state = std::nullopt;
    tab->SetDataForTesting(data);
    StopFadeAnimationIfNecessary(*tab);
    // Inactive tab doesn't show close button by default if small.
    controller->SetActiveTab(nullptr);
    // Small width to hide title, but large enough for favicon.
    tab->SetBounds(0, 0, 40, 50);
    LayoutTab(tab);
    EXPECT_TRUE(tab->showing_icon());
    EXPECT_FALSE(tab->showing_alert_indicator());
    EXPECT_FALSE(tab->showing_close_button());
    EXPECT_FALSE(GetTabTitle(tab)->GetVisible());
    EXPECT_EQ(tab->width() / 2, GetTabIcon(tab)->bounds().CenterPoint().x());
  }

  {
    SCOPED_TRACE("Alert indicator only");
    tabs::TabData data;
    data.should_display_favicon = false;
    data.alert_state = {tabs::TabAlert::kAudioPlaying};
    tab->SetDataForTesting(data);
    StopFadeAnimationIfNecessary(*tab);
    tab->SetBounds(0, 0, 40, 50);
    LayoutTab(tab);
    EXPECT_FALSE(tab->showing_icon());
    EXPECT_TRUE(tab->showing_alert_indicator());
    EXPECT_FALSE(tab->showing_close_button());
    EXPECT_EQ(tab->width() / 2,
              GetAlertIndicator(tab)->bounds().CenterPoint().x());
  }

  {
    SCOPED_TRACE("Close button only");
    tabs::TabData data;
    data.should_display_favicon = false;
    data.alert_state = std::nullopt;
    tab->SetDataForTesting(data);
    StopFadeAnimationIfNecessary(*tab);
    // Active tab always shows close button.
    controller->SetActiveTab(tab);
    tab->ActiveStateChanged();
    // Width small enough that favicon/alert wouldn't fit, and title is hidden.
    tab->SetBounds(0, 0, 40, 50);
    tab->OnMouseEntered(ui::MouseEvent(ui::EventType::kMouseMoved, gfx::Point(),
                                       gfx::Point(), base::TimeTicks(), 0, 0));
    tab->InvalidateLayout();
    LayoutTab(tab);
    EXPECT_TRUE(tab->IsActive());
    EXPECT_FALSE(tab->showing_icon());
    EXPECT_FALSE(tab->showing_alert_indicator());
    EXPECT_TRUE(tab->showing_close_button());
    EXPECT_EQ(tab->width() / 2,
              GetCloseButton(tab)->bounds().CenterPoint().x());
  }

  {
    SCOPED_TRACE("Title only (no icons or close button)");
    tabs::TabData data;
    data.should_display_favicon = false;
    data.alert_state = std::nullopt;
    tab->SetDataForTesting(data);
    StopFadeAnimationIfNecessary(*tab);
    controller->SetActiveTab(nullptr);
    tab->ActiveStateChanged();
    tab->OnMouseExited(ui::MouseEvent(ui::EventType::kMouseMoved, gfx::Point(),
                                      gfx::Point(), base::TimeTicks(), 0, 0));
    tab->SetBounds(0, 0, 60, 50);
    LayoutTab(tab);
    EXPECT_FALSE(tab->IsActive());
    EXPECT_FALSE(tab->showing_icon());
    EXPECT_FALSE(tab->showing_alert_indicator());
    EXPECT_FALSE(tab->showing_close_button());
    EXPECT_TRUE(GetTabTitle(tab)->GetVisible());
  }
}

namespace {
class SeparatorTestTabSlotController : public FakeTabSlotController {
 public:
  void SetTabs(std::vector<raw_ptr<Tab>> tabs) { tabs_ = std::move(tabs); }

  Tab* GetAdjacentTab(const Tab* tab, int offset) override {
    auto it = std::find(tabs_.begin(), tabs_.end(), tab);
    if (it == tabs_.end()) {
      return nullptr;
    }
    int index = std::distance(tabs_.begin(), it) + offset;
    if (index >= 0 && index < static_cast<int>(tabs_.size())) {
      return tabs_[index];
    }
    return nullptr;
  }

  int GetTabCount() const override { return static_cast<int>(tabs_.size()); }

 private:
  std::vector<raw_ptr<Tab>> tabs_;
};
}  // namespace

TEST_F(TabTest, HorizontalSeparators) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({}, {tabs::kTabStripUnification});

  auto controller = std::make_unique<SeparatorTestTabSlotController>();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  views::View* contents_view =
      widget->SetContentsView(std::make_unique<views::View>());

  Tab* tab0 = contents_view->AddChildView(
      std::make_unique<Tab>(tabs::TabHandle(1), controller.get()));
  Tab* tab1 = contents_view->AddChildView(
      std::make_unique<Tab>(tabs::TabHandle(2), controller.get()));
  Tab* tab2 = contents_view->AddChildView(
      std::make_unique<Tab>(tabs::TabHandle(3), controller.get()));

  controller->SetTabs({tab0, tab1, tab2});

  // When unification is disabled (legacy), trailing separators are drawn as
  // well.
  auto opacities0 = tab0->tab_style_views()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities0.left, 0.0f);
  EXPECT_EQ(opacities0.right, 1.0f);

  auto opacities1 = tab1->tab_style_views()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities1.left, 1.0f);
  EXPECT_EQ(opacities1.right, 1.0f);

  auto opacities2 = tab2->tab_style_views()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities2.left, 1.0f);
  EXPECT_EQ(opacities2.right, 1.0f);

  controller->SetTabs({});
}

#if BUILDFLAG(IS_MAC)
class TestContextMenuController : public views::ContextMenuController {
 public:
  TestContextMenuController() = default;
  ~TestContextMenuController() override = default;

  void ShowContextMenuForViewImpl(
      views::View* source,
      const gfx::Point& point,
      ui::mojom::MenuSourceType source_type) override {
    opened_ = true;
  }

  bool opened() const { return opened_; }

 private:
  bool opened_ = false;
};

TEST_F(TabTest, ContextMenuFromControlReturnMac) {
  auto controller = std::make_unique<FakeTabSlotController>();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  Tab* tab = widget->SetContentsView(
      std::make_unique<Tab>(tabs::TabHandle(1), controller.get()));

  TestContextMenuController menu_controller;
  tab->set_context_menu_controller(&menu_controller);

  EXPECT_TRUE(tab->OnKeyPressed(ui::KeyEvent(
      ui::EventType::kKeyPressed, ui::VKEY_RETURN, ui::EF_CONTROL_DOWN)));
  EXPECT_TRUE(menu_controller.opened());
}
#endif

TEST_F(TabTest, AgentAlertIndicatorBadgeBehavior) {
  auto controller = std::make_unique<FakeTabSlotController>();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  Tab* tab = widget->SetContentsView(
      std::make_unique<Tab>(tabs::TabHandle(1), controller.get()));
  tab->SetBounds(0, 0, 200, GetLayoutConstant(LayoutConstant::kTabHeight));

  AlertIndicatorButton* indicator = tab->alert_indicator_button_for_testing();
  ASSERT_NE(nullptr, indicator);

  SkBitmap bitmap;
  bitmap.allocN32Pixels(16, 16);
  bitmap.eraseColor(SK_ColorRED);
  const ui::ImageModel custom_icon =
      ui::ImageModel::FromImageSkia(gfx::ImageSkia::CreateFrom1xBitmap(bitmap));

  // Entering kAgentWorking uses 20x20 preferred size and displays custom icon.
  tabs::TabData data;
  data.alert_state = tabs::TabAlert::kAgentWorking;
  data.agent_icon = custom_icon;
  tab->SetDataForTesting(data);
  EXPECT_EQ(gfx::Size(20, 20), indicator->GetPreferredSize());
  EXPECT_EQ(tabs::TabAlert::kAgentWorking, indicator->showing_alert_state());
  EXPECT_EQ(custom_icon, GetShowingAgentIcon(indicator));

  // Transitions between kAgent* states are instant (no fade animation).
  data.alert_state = tabs::TabAlert::kAgentNeedsAttention;
  tab->SetDataForTesting(data);
  EXPECT_EQ(tabs::TabAlert::kAgentNeedsAttention,
            indicator->showing_alert_state());
  EXPECT_FALSE(HasAlertFadeAnimation(indicator));

  data.alert_state = tabs::TabAlert::kAgentDone;
  tab->SetDataForTesting(data);
  EXPECT_EQ(tabs::TabAlert::kAgentDone, indicator->showing_alert_state());
  EXPECT_FALSE(HasAlertFadeAnimation(indicator));

  // Painting across all agent states caches the 12x12 resized icon and does not
  // crash with custom or fallback icons.
  indicator->SetBounds(0, 0, 20, 20);
  for (tabs::TabAlert state :
       {tabs::TabAlert::kAgentWorking, tabs::TabAlert::kAgentNeedsAttention,
        tabs::TabAlert::kAgentDone}) {
    data.alert_state = state;
    tab->SetDataForTesting(data);
    gfx::Canvas canvas(gfx::Size(20, 20), 1.0f, /*is_opaque=*/false);
    PaintAlertIndicatorContents(indicator, &canvas);
    EXPECT_EQ(gfx::Size(12, 12), GetCachedAgentIcon(indicator).size());
  }

  // Vector icons (e.g., Agent::GetPlaceholderIcon()) are rebuilt directly at
  // 12x12 in ui::kColorSysPrimary rather than downscaling a 24px raster.
  data.agent_icon = ui::ImageModel::FromVectorIcon(
      vector_icons::kExtensionFilledIcon, SK_ColorRED, 24);
  tab->SetDataForTesting(data);
  {
    gfx::Canvas canvas(gfx::Size(20, 20), 1.0f, /*is_opaque=*/false);
    PaintAlertIndicatorContents(indicator, &canvas);
    const gfx::ImageSkia expected =
        ui::ImageModel::FromVectorIcon(vector_icons::kExtensionFilledIcon,
                                       ui::kColorSysPrimary, 12)
            .Rasterize(indicator->GetColorProvider());
    EXPECT_TRUE(gfx::test::AreBitmapsEqual(
        *expected.bitmap(), *GetCachedAgentIcon(indicator).bitmap()));
  }

  // Handing off to an agent with an empty icon in the same TabAlert state
  // updates `showing_agent_icon_` instead of leaving the stale icon stuck.
  data.agent_icon = ui::ImageModel();
  tab->SetDataForTesting(data);
  EXPECT_TRUE(GetShowingAgentIcon(indicator).IsEmpty());
  {
    gfx::Canvas canvas(gfx::Size(20, 20), 1.0f, /*is_opaque=*/false);
    PaintAlertIndicatorContents(indicator, &canvas);
    EXPECT_EQ(gfx::Size(12, 12), GetCachedAgentIcon(indicator).size());
  }

  // Clearing the alert to idle preserves the last non-empty icon during
  // fade-out, then clears it once fade-out completes.
  data.agent_icon = custom_icon;
  tab->SetDataForTesting(data);
  EXPECT_EQ(custom_icon, GetShowingAgentIcon(indicator));

  data.alert_state = std::nullopt;
  data.agent_icon = ui::ImageModel();
  tab->SetDataForTesting(data);
  EXPECT_EQ(tabs::TabAlert::kAgentDone, indicator->showing_alert_state());
  EXPECT_EQ(custom_icon, GetShowingAgentIcon(indicator));

  StopFadeAnimationIfNecessary(*tab);
  EXPECT_EQ(std::nullopt, indicator->showing_alert_state());
  EXPECT_TRUE(GetShowingAgentIcon(indicator).IsEmpty());

  // Non-agent alerts revert to non-20x20 preferred size.
  data.alert_state = tabs::TabAlert::kAudioPlaying;
  tab->SetDataForTesting(data);
  EXPECT_NE(gfx::Size(20, 20), indicator->GetPreferredSize());

  // Under RTL, AlertIndicatorButton::Paint() counter-flips ImageButton's RTL
  // canvas transform so asymmetric agent icons stay upright while the corner
  // status dot mirrors to the bottom-left.
  {
    base::test::ScopedRestoreICUDefaultLocale rtl_locale("he");
    ASSERT_TRUE(base::i18n::IsRTL());
    ASSERT_TRUE(indicator->GetFlipCanvasOnPaintForRTLUI());

    SkBitmap asym_bitmap;
    asym_bitmap.allocN32Pixels(12, 12);
    asym_bitmap.eraseColor(SK_ColorRED);
    asym_bitmap.erase(SK_ColorGREEN, SkIRect::MakeXYWH(6, 0, 6, 12));
    data.alert_state = tabs::TabAlert::kAgentWorking;
    data.agent_icon = ui::ImageModel::FromImageSkia(
        gfx::ImageSkia::CreateFrom1xBitmap(asym_bitmap));
    tab->SetDataForTesting(data);
    // Agent-to-agent transitions are instant and clear `fade_animation_` so
    // the badge paints at full opacity.
    data.alert_state = tabs::TabAlert::kAgentNeedsAttention;
    tab->SetDataForTesting(data);
    tab->SetBounds(0, 0, 20, 20);
    indicator->SetBounds(0, 0, 20, 20);
    indicator->SetVisible(true);

    SkBitmap rendered;
    {
      ui::CanvasPainter painter(&rendered, indicator->size(), 1.0f,
                                SK_ColorTRANSPARENT, /*is_pixel_canvas=*/true);
      indicator->Paint(views::PaintInfo::CreateRootPaintInfo(
          painter.context(), indicator->size()));
    }

    // Centered 12x12 icon in the RTL badge (`badge_x = 1.5`, center `10.5`)
    // occupies x in [5, 16]: left half must remain red and right half green.
    EXPECT_EQ(SK_ColorRED, rendered.getColor(6, 9));
    EXPECT_EQ(SK_ColorGREEN, rendered.getColor(14, 9));

    // Needs-attention status dot mirrors to bottom-left (`(3.5, 16.5)`), not
    // bottom-right.
    const SkColor dot_color = indicator->GetColorProvider()->GetColor(
        kColorTabAlertAgentNeedsAttentionDot);
    EXPECT_EQ(dot_color, rendered.getColor(3, 16));
    EXPECT_NE(dot_color, rendered.getColor(16, 16));
  }
}

TEST_F(TabTest, AgentIndicatorStyleFiltersOnlyRightAlertIndicator) {
  auto controller = std::make_unique<FakeTabSlotController>();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  Tab* tab = widget->SetContentsView(
      std::make_unique<Tab>(tabs::TabHandle(1), controller.get()));
  AlertIndicatorButton* indicator = tab->alert_indicator_button_for_testing();
  ASSERT_TRUE(indicator);

  tabs::TabData data;
  data.title = u"Agent Tab";
  data.last_committed_url = GURL("https://example.com");
  data.alert_state = tabs::TabAlert::kAgentWorking;
  data.non_agent_alert_state = tabs::TabAlert::kAudioPlaying;
  data.agent_tab_indicator_style = tabs::AgentTabIndicatorStyle::kRightOfTab;
  tab->SetDataForTesting(data);
  auto hover_card_alert = [&]() {
    return std::get<TabCardData>(
               static_cast<const HoverCardAnchorTarget*>(tab)->data())
        .alert_data.alert_state;
  };
  EXPECT_EQ(tabs::TabAlert::kAgentWorking, indicator->showing_alert_state());
  EXPECT_EQ(tabs::TabAlert::kAgentWorking, hover_card_alert());

  // Switching to kLeftOfFavicon surfaces the lower-priority non-agent alert in
  // AlertIndicatorButton while keeping the agent alert in hover card data.
  data.agent_tab_indicator_style = tabs::AgentTabIndicatorStyle::kLeftOfFavicon;
  tab->SetDataForTesting(data);
  EXPECT_EQ(tabs::TabAlert::kAudioPlaying, indicator->showing_alert_state());
  EXPECT_EQ(tabs::TabAlert::kAgentWorking, hover_card_alert());

  // With no non-agent alert active, AlertIndicatorButton clears once fade-out
  // completes while hover card data still reports the agent state.
  data.non_agent_alert_state = std::nullopt;
  tab->SetDataForTesting(data);
  StopFadeAnimationIfNecessary(*tab);
  EXPECT_EQ(std::nullopt, indicator->showing_alert_state());
  EXPECT_EQ(tabs::TabAlert::kAgentWorking, hover_card_alert());
}
