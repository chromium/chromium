// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tab_search_bubble_host.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/views/bubble/webui_bubble_dialog_view.h"
#include "chrome/browser/ui/views/bubble/webui_bubble_manager.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/tab_search_bubble_host_observer.h"
#include "chrome/browser/ui/webui/tab_search/tab_search_ui.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_preload_manager.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "content/public/test/scoped_web_ui_controller_factory_registration.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_test_util.h"
#include "ui/base/interaction/safe_castable.h"
#include "ui/base/test/mock_base_window.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"

namespace {

using ::testing::NiceMock;
using ::testing::Return;

class TestBrowserElements : public BrowserElements {
 public:
  DECLARE_SAFE_CAST_TARGET()

  TestBrowserElements(BrowserWindowInterface& browser, views::Widget* widget)
      : BrowserElements(browser), widget_(widget) {}
  ~TestBrowserElements() override = default;

  ui::ElementContext GetContext() override {
    return widget_ ? views::ElementTrackerViews::GetContextForWidget(widget_)
                   : ui::ElementContext();
  }

 private:
  raw_ptr<views::Widget> widget_;
};

DEFINE_SAFE_CAST_TARGET(TestBrowserElements)

class MockTabSearchBubbleHostObserver : public TabSearchBubbleHostObserver {
 public:
  MOCK_METHOD(void, OnBubbleInitializing, (), (override));
  MOCK_METHOD(void, OnBubbleDestroying, (), (override));
  MOCK_METHOD(void, OnHostDestroying, (), (override));
};

class TabSearchBubbleHostTest : public ChromeViewsTestBase {
 public:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    WebUIContentsPreloadManager::GetInstance()->ReenableNavigationForTesting();

    profile_ = std::make_unique<TestingProfile>();

    ON_CALL(browser_, GetProfile()).WillByDefault(Return(profile_.get()));
    ON_CALL(std::as_const(browser_), GetProfile())
        .WillByDefault(Return(profile_.get()));
    ON_CALL(browser_, GetType())
        .WillByDefault(Return(BrowserWindowInterface::Type::TYPE_NORMAL));
    ON_CALL(browser_, GetWindow()).WillByDefault(Return(&test_window_));
    ON_CALL(std::as_const(browser_), GetWindow())
        .WillByDefault(Return(&test_window_));

    anchor_widget_ =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                         views::Widget::InitParams::TYPE_WINDOW);
    anchor_widget_->SetBounds(gfx::Rect(100, 100, 800, 600));
    anchor_widget_->Show();

    ON_CALL(test_window_, GetNativeWindow())
        .WillByDefault(Return(anchor_widget_->GetNativeWindow()));

    browser_elements_ =
        std::make_unique<TestBrowserElements>(browser_, anchor_widget_.get());

    host_ = std::make_unique<TabSearchBubbleHost>(&browser_,
                                                  kTabSearchButtonElementId);
    host_->webui_bubble_manager_for_testing()
        ->DisableCloseBubbleHelperForTesting();
  }

  void TearDown() override {
    if (host_ && host_->webui_bubble_manager_for_testing()->GetBubbleWidget()) {
      host_->CloseTabSearchBubble();
      EXPECT_TRUE(base::test::RunUntil([&]() {
        return !host_->webui_bubble_manager_for_testing()->GetBubbleWidget();
      }));
    }
    host_.reset();
    browser_elements_.reset();
    anchor_widget_.reset();
    profile_.reset();
    WebUIContentsPreloadManager::GetInstance()->DisableNavigationForTesting();
    ChromeViewsTestBase::TearDown();
  }

 protected:
  std::unique_ptr<ui::test::TestElement> ShowTabSearchElement(
      const gfx::Rect& bounds) {
    auto element = std::make_unique<ui::test::TestElement>(
        kTabSearchButtonElementId, browser_elements_->GetContext());
    element->SetScreenBounds(bounds);
    element->Show();
    return element;
  }

  void ExpectShowTabSearchBubbleRejected(
      std::optional<gfx::Rect> anchor_rect = std::nullopt) {
    NiceMock<MockTabSearchBubbleHostObserver> observer;
    base::ScopedObservation<TabSearchBubbleHost, TabSearchBubbleHostObserver>
        observation(&observer);
    observation.Observe(host_.get());

    EXPECT_CALL(observer, OnBubbleInitializing()).Times(0);
    EXPECT_FALSE(host_->ShowTabSearchBubble(
        /*triggered_by_keyboard_shortcut=*/false, anchor_rect));
    EXPECT_EQ(nullptr,
              host_->webui_bubble_manager_for_testing()->GetBubbleWidget());
    EXPECT_FALSE(host_->bubble_created_time_for_testing().has_value());
  }

  content::RenderViewHostTestEnabler render_view_host_test_enabler_;
  content::ScopedWebUIConfigRegistration config_registration_{
      std::make_unique<TabSearchUIConfig>()};
  std::unique_ptr<TestingProfile> profile_;
  NiceMock<ui::MockBaseWindow> test_window_;
  NiceMock<MockBrowserWindowInterface> browser_;
  std::unique_ptr<views::Widget> anchor_widget_;
  std::unique_ptr<TestBrowserElements> browser_elements_;
  std::unique_ptr<TabSearchBubbleHost> host_;
};

TEST_F(TabSearchBubbleHostTest,
       ShowsBubbleAnchoredToTrackedElementWithoutView) {
  ASSERT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(&browser_));

  ui::test::TestElement anchor_element(kTabSearchButtonElementId,
                                       browser_elements_->GetContext());
  const gfx::Rect expected_bounds(140, 112, 28, 28);
  anchor_element.SetScreenBounds(expected_bounds);
  anchor_element.Show();

  NiceMock<MockTabSearchBubbleHostObserver> observer;
  base::ScopedObservation<TabSearchBubbleHost, TabSearchBubbleHostObserver>
      observation(&observer);
  observation.Observe(host_.get());

  EXPECT_CALL(observer, OnBubbleInitializing()).Times(1);
  EXPECT_TRUE(host_->ShowTabSearchBubble());

  auto* bubble_manager = host_->webui_bubble_manager_for_testing();
  ASSERT_NE(nullptr, bubble_manager->GetBubbleWidget());
  ASSERT_TRUE(bubble_manager->bubble_view_for_testing());
  EXPECT_EQ(expected_bounds,
            bubble_manager->bubble_view_for_testing()->GetAnchorRect());
  EXPECT_EQ(kTabSearchBubbleElementId,
            bubble_manager->bubble_view_for_testing()->GetProperty(
                views::kElementIdentifierKey));

  // Showing again while open returns false.
  EXPECT_FALSE(host_->ShowTabSearchBubble());

  EXPECT_CALL(observer, OnBubbleDestroying()).Times(1);
  host_->CloseTabSearchBubble();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !bubble_manager->GetBubbleWidget(); }));
}

TEST_F(TabSearchBubbleHostTest, ReturnsFalseWhenTrackedElementMissing) {
  ExpectShowTabSearchBubbleRejected();
}

TEST_F(TabSearchBubbleHostTest, ReturnsFalseWhenTrackedElementBoundsEmpty) {
  auto anchor_element = ShowTabSearchElement(gfx::Rect());
  ExpectShowTabSearchBubbleRejected();
}

TEST_F(TabSearchBubbleHostTest, ShowsBubbleWithExplicitAnchorRectOverride) {
  auto anchor_element = ShowTabSearchElement(gfx::Rect(140, 112, 28, 28));
  base::HistogramTester histogram_tester;
  const gfx::Rect explicit_bounds(220, 130, 32, 32);

  EXPECT_TRUE(host_->ShowTabSearchBubble(
      /*triggered_by_keyboard_shortcut=*/true, explicit_bounds));

  auto* bubble_manager = host_->webui_bubble_manager_for_testing();
  ASSERT_TRUE(bubble_manager->bubble_view_for_testing());
  EXPECT_EQ(explicit_bounds,
            bubble_manager->bubble_view_for_testing()->GetAnchorRect());
  histogram_tester.ExpectUniqueSample("Tabs.TabSearch.OpenAction",
                                      /*sample=*/2, 1);  // kKeyboardShortcut

  host_->CloseTabSearchBubble();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !bubble_manager->GetBubbleWidget(); }));
}

TEST_F(TabSearchBubbleHostTest, ReturnsFalseWhenExplicitAnchorRectIsEmpty) {
  auto anchor_element = ShowTabSearchElement(gfx::Rect(140, 112, 28, 28));
  ExpectShowTabSearchBubbleRejected(gfx::Rect());
}

TEST_F(TabSearchBubbleHostTest, ShowsBubbleWithPointAnchorRectOverride) {
  const gfx::Rect point_bounds(20, 4, 0, 0);

  EXPECT_TRUE(host_->ShowTabSearchBubble(
      /*triggered_by_keyboard_shortcut=*/false, point_bounds));

  auto* bubble_manager = host_->webui_bubble_manager_for_testing();
  ASSERT_TRUE(bubble_manager->bubble_view_for_testing());
  EXPECT_EQ(point_bounds,
            bubble_manager->bubble_view_for_testing()->GetAnchorRect());

  host_->CloseTabSearchBubble();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !bubble_manager->GetBubbleWidget(); }));
}

TEST_F(TabSearchBubbleHostTest,
       ShowsBubbleAnchoredToButtonWithPressedLockAndAnchorRectOverride) {
  views::LabelButton* const button =
      anchor_widget_->GetContentsView()->AddChildView(
          std::make_unique<views::LabelButton>(views::Button::PressedCallback(),
                                               u"Tab Search"));
  button->SetBounds(20, 30, 40, 28);

  TabSearchBubbleHost button_host(button, &browser_);
  auto* const bubble_manager = button_host.webui_bubble_manager_for_testing();
  bubble_manager->DisableCloseBubbleHelperForTesting();
  EXPECT_NE(views::Button::STATE_PRESSED, button->GetState());

  EXPECT_TRUE(button_host.ShowTabSearchBubble());
  ASSERT_NE(nullptr, bubble_manager->GetBubbleWidget());
  ASSERT_TRUE(bubble_manager->bubble_view_for_testing());
  EXPECT_EQ(button, bubble_manager->bubble_view_for_testing()->GetAnchorView());
  EXPECT_EQ(button->GetAnchorBoundsInScreen(),
            bubble_manager->bubble_view_for_testing()->GetAnchorRect());
  EXPECT_EQ(views::Button::STATE_PRESSED, button->GetState());

  button_host.CloseTabSearchBubble();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !bubble_manager->GetBubbleWidget(); }));
  EXPECT_NE(views::Button::STATE_PRESSED, button->GetState());

  const gfx::Rect explicit_bounds(220, 130, 32, 32);
  EXPECT_TRUE(button_host.ShowTabSearchBubble(
      /*triggered_by_keyboard_shortcut=*/false, explicit_bounds));
  ASSERT_TRUE(bubble_manager->bubble_view_for_testing());
  EXPECT_EQ(nullptr,
            bubble_manager->bubble_view_for_testing()->GetAnchorView());
  EXPECT_EQ(explicit_bounds,
            bubble_manager->bubble_view_for_testing()->GetAnchorRect());
  EXPECT_EQ(views::Button::STATE_PRESSED, button->GetState());

  button_host.CloseTabSearchBubble();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !bubble_manager->GetBubbleWidget(); }));
  EXPECT_NE(views::Button::STATE_PRESSED, button->GetState());
  EXPECT_FALSE(button_host.ShowTabSearchBubble(
      /*triggered_by_keyboard_shortcut=*/false, gfx::Rect()));
}

}  // namespace
