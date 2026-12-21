// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/shared/new_tab_button.h"

#include <memory>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/actions/chrome_action_properties.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/tabs/new_tab_button_menu_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/actions/actions.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/accessible_pane_view.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_state.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace shared {
namespace {

class TestCondensedNewTabButton : public NewTabButton {
 public:
  using NewTabButton::NewTabButton;

  void set_frame_condensed(bool condensed) { condensed_ = condensed; }

  // NewTabButton:
  bool IsFrameCondensed() const override { return condensed_; }

 private:
  bool condensed_ = false;
};

class NewTabButtonTest : public ChromeViewsTestBase {
 public:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    profile_ = std::make_unique<TestingProfile>();
    mock_browser_window_interface_ =
        std::make_unique<testing::NiceMock<MockBrowserWindowInterface>>();
    ON_CALL(*mock_browser_window_interface_, GetProfile())
        .WillByDefault(testing::Return(profile_.get()));
    ON_CALL(testing::Const(*mock_browser_window_interface_), GetProfile())
        .WillByDefault(testing::Return(profile_.get()));

    actions::ActionManager::Get().ResetActions();
    auto root = actions::ActionItem::Builder().Build();
    root->AddChild(actions::ActionItem::Builder(
                       base::BindRepeating(
                           [](bool* action_invoked,
                              chrome::ActionInvocationSource* invocation_source,
                              actions::ActionItem* item,
                              actions::ActionInvocationContext context) {
                             *action_invoked = true;
                             *invocation_source = context.GetProperty(
                                 chrome::kActionInvocationSourceKey);
                           },
                           &new_tab_action_invoked_, &invocation_source_))
                       .SetActionId(kActionNewTab)
                       .SetText(u"New Tab")
                       .Build());
    actions::ActionItem* root_action =
        actions::ActionManager::Get().AddAction(std::move(root));

    browser_actions_ =
        std::make_unique<BrowserActions>(mock_browser_window_interface_.get());
    browser_actions_->set_root_action_item_for_testing(root_action);

    widget_ = std::make_unique<views::Widget>();
    views::Widget::InitParams widget_params(
        views::Widget::InitParams::CLIENT_OWNS_WIDGET,
        views::Widget::InitParams::TYPE_WINDOW_FRAMELESS);
    widget_params.bounds = gfx::Rect(0, 0, 100, 100);
    widget_params.context = GetContext();
    widget_->Init(std::move(widget_params));

    button_ = widget_->SetContentsView(
        std::make_unique<NewTabButton>(mock_browser_window_interface_.get(),
                                       /*button_size=*/28, /*icon_size=*/16));
    button_->SetBounds(0, 0, 28, 28);
    widget_->Show();
  }

  void TearDown() override {
    button_ = nullptr;
    widget_.reset();
    browser_actions_.reset();
    actions::ActionManager::Get().ResetActions();
    mock_browser_window_interface_.reset();
    profile_.reset();
    ChromeViewsTestBase::TearDown();
  }

 protected:
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<testing::NiceMock<MockBrowserWindowInterface>>
      mock_browser_window_interface_;
  std::unique_ptr<BrowserActions> browser_actions_;
  bool new_tab_action_invoked_ = false;
  chrome::ActionInvocationSource invocation_source_ =
      chrome::ActionInvocationSource::kUnknown;
  std::unique_ptr<views::Widget> widget_;
  raw_ptr<NewTabButton> button_ = nullptr;
};

TEST_F(NewTabButtonTest, TriggerableEventFlags) {
#if BUILDFLAG(IS_LINUX)
  EXPECT_TRUE(button_->GetTriggerableEventFlags() & ui::EF_MIDDLE_MOUSE_BUTTON);
#else
  EXPECT_FALSE(button_->GetTriggerableEventFlags() &
               ui::EF_MIDDLE_MOUSE_BUTTON);
#endif
  EXPECT_TRUE(button_->GetTriggerableEventFlags() & ui::EF_LEFT_MOUSE_BUTTON);
}

TEST_F(NewTabButtonTest, LeftClickButtonCreatesNewTabAndUpdatesInkDrop) {
  base::UserActionTester user_action_tester;
  EXPECT_FALSE(new_tab_action_invoked_);

  ui::MouseEvent press_event(ui::EventType::kMousePressed, gfx::Point(5, 5),
                             gfx::Point(5, 5), base::TimeTicks::Now(),
                             ui::EF_LEFT_MOUSE_BUTTON,
                             ui::EF_LEFT_MOUSE_BUTTON);
  button_->OnMousePressed(press_event);
  EXPECT_EQ(views::InkDrop::Get(button_)->GetInkDrop()->GetTargetInkDropState(),
            views::InkDropState::ACTION_PENDING);

  ui::MouseEvent release_event(ui::EventType::kMouseReleased, gfx::Point(5, 5),
                               gfx::Point(5, 5), base::TimeTicks::Now(),
                               ui::EF_LEFT_MOUSE_BUTTON,
                               ui::EF_LEFT_MOUSE_BUTTON);
  button_->OnMouseReleased(release_event);

  EXPECT_TRUE(new_tab_action_invoked_);
  EXPECT_EQ(chrome::ActionInvocationSource::kViewButton, invocation_source_);
  EXPECT_EQ(1, user_action_tester.GetActionCount("NewTab_Button"));
  EXPECT_NE(views::InkDrop::Get(button_)->GetInkDrop()->GetTargetInkDropState(),
            views::InkDropState::ACTION_PENDING);
}

#if BUILDFLAG(IS_LINUX)
TEST_F(NewTabButtonTest, MiddleClickExecutesCallbackAndUpdatesInkDropOnLinux) {
  base::UserActionTester user_action_tester;
  bool will_invoke_called = false;
  base::CallbackListSubscription subscription =
      button_->RegisterWillInvokeActionCallback(base::BindRepeating(
          [](bool* called) { *called = true; }, &will_invoke_called));
  bool callback_called = false;
  button_->SetMiddleClickCallbackForTesting(base::BindRepeating(
      [](bool* called) { *called = true; }, &callback_called));

  ui::MouseEvent press_event(ui::EventType::kMousePressed, gfx::Point(5, 5),
                             gfx::Point(5, 5), base::TimeTicks::Now(),
                             ui::EF_MIDDLE_MOUSE_BUTTON,
                             ui::EF_MIDDLE_MOUSE_BUTTON);
  EXPECT_TRUE(button_->OnMousePressed(press_event));
  EXPECT_EQ(views::InkDrop::Get(button_)->GetInkDrop()->GetTargetInkDropState(),
            views::InkDropState::ACTION_PENDING);

  ui::MouseEvent release_event(ui::EventType::kMouseReleased, gfx::Point(5, 5),
                               gfx::Point(5, 5), base::TimeTicks::Now(),
                               ui::EF_MIDDLE_MOUSE_BUTTON,
                               ui::EF_MIDDLE_MOUSE_BUTTON);
  button_->OnMouseReleased(release_event);

  EXPECT_TRUE(will_invoke_called);
  EXPECT_TRUE(callback_called);
  EXPECT_EQ(1, user_action_tester.GetActionCount("NewTab_Button"));
  EXPECT_NE(views::InkDrop::Get(button_)->GetInkDrop()->GetTargetInkDropState(),
            views::InkDropState::ACTION_PENDING);
}
#else
TEST_F(NewTabButtonTest, MiddleClickIgnoredOnNonLinux) {
  bool callback_called = false;
  button_->SetMiddleClickCallbackForTesting(base::BindRepeating(
      [](bool* called) { *called = true; }, &callback_called));

  ui::MouseEvent press_event(ui::EventType::kMousePressed, gfx::Point(5, 5),
                             gfx::Point(5, 5), base::TimeTicks::Now(),
                             ui::EF_MIDDLE_MOUSE_BUTTON,
                             ui::EF_MIDDLE_MOUSE_BUTTON);
  button_->OnMousePressed(press_event);
  EXPECT_NE(views::InkDrop::Get(button_)->GetInkDrop()->GetTargetInkDropState(),
            views::InkDropState::ACTION_PENDING);

  ui::MouseEvent release_event(ui::EventType::kMouseReleased, gfx::Point(5, 5),
                               gfx::Point(5, 5), base::TimeTicks::Now(),
                               ui::EF_MIDDLE_MOUSE_BUTTON,
                               ui::EF_MIDDLE_MOUSE_BUTTON);
  button_->OnMouseReleased(release_event);

  EXPECT_FALSE(callback_called);
  EXPECT_NE(views::InkDrop::Get(button_)->GetInkDrop()->GetTargetInkDropState(),
            views::InkDropState::ACTION_PENDING);
}
#endif

TEST_F(NewTabButtonTest, MenuModelNewTabItemLabel) {
  TestTabStripModelDelegate delegate;
  TabStripModel tab_strip_model(&delegate, profile_.get());
  ON_CALL(*mock_browser_window_interface_, GetTabStripModel())
      .WillByDefault(testing::Return(&tab_strip_model));

  NewTabButtonMenuModel model(mock_browser_window_interface_.get());
  std::optional<size_t> new_tab_index = model.GetIndexOfCommandId(IDC_NEW_TAB);
  ASSERT_TRUE(new_tab_index.has_value());
  EXPECT_EQ(model.GetLabelAt(new_tab_index.value()),
            l10n_util::GetStringUTF16(IDS_NEW_TAB_BUTTON_CXMENU_NEW_TAB));
}

TEST_F(NewTabButtonTest, OuterInsetsExpandPreferredSize) {
  constexpr int kButtonSize = 28;
  button_->SetButtonSize(kButtonSize);
  EXPECT_EQ(button_->GetPreferredSize(), gfx::Size(kButtonSize, kButtonSize));

  // NewTabButton uses SetButtonSize() rather than SetPreferredSize(), so outer
  // insets expand its layout height (28 + 6 + 7 = 41).
  button_->SetOuterInsets(gfx::Insets::TLBR(6, 0, 7, 0));
  EXPECT_EQ(button_->GetPreferredSize(), gfx::Size(kButtonSize, 41));

  // Without a BrowserView/BrowserFrameView, IsFrameCondensed() returns false,
  // so top-edge hit-test extension does not apply.
  button_->SetExtendHitTestToTop(true);
  button_->SetSize(button_->GetPreferredSize());
  EXPECT_FALSE(button_->HitTestPoint(gfx::Point(kButtonSize / 2, 0)));
  EXPECT_TRUE(button_->HitTestPoint(gfx::Point(kButtonSize / 2, 20)));
}

TEST_F(NewTabButtonTest, ExtendHitTestToTopWhenCondensed) {
  auto widget = std::make_unique<views::Widget>();
  views::Widget::InitParams widget_params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  widget_params.bounds = gfx::Rect(0, 0, 100, 100);
  widget_params.context = GetContext();
  widget->Init(std::move(widget_params));

  constexpr int kButtonSize = 28;
  auto* button =
      widget->SetContentsView(std::make_unique<TestCondensedNewTabButton>(
          mock_browser_window_interface_.get(), kButtonSize, /*icon_size=*/16));
  button->SetOuterInsets(gfx::Insets::TLBR(6, 0, 7, 0));
  button->SetExtendHitTestToTop(true);
  button->SetSize(button->GetPreferredSize());

  button->set_frame_condensed(false);
  EXPECT_FALSE(button->HitTestPoint(gfx::Point(kButtonSize / 2, 0)));

  button->set_frame_condensed(true);
  EXPECT_TRUE(button->HitTestPoint(gfx::Point(kButtonSize / 2, 0)));
  EXPECT_FALSE(button->HitTestPoint(gfx::Point(kButtonSize / 2, 38)));
}

TEST_F(NewTabButtonTest, AccessibleOnlyFocusAndFocusRingColor) {
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  views::View* root_container =
      widget->SetContentsView(std::make_unique<views::View>());
  views::View* focusable_sibling =
      root_container->AddChildView(std::make_unique<views::View>());
  focusable_sibling->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
  focusable_sibling->SetBounds(0, 0, 20, 20);
  auto* pane = root_container->AddChildView(
      std::make_unique<views::AccessiblePaneView>());
  pane->SetBounds(20, 0, 40, 40);
  auto* button = pane->AddChildView(std::make_unique<NewTabButton>(
      mock_browser_window_interface_.get(), /*button_size=*/28,
      /*icon_size=*/16));
  button->SetBounds(0, 0, 28, 28);
  widget->Show();

  views::FocusManager* const focus_manager = widget->GetFocusManager();
  ASSERT_NE(focus_manager, nullptr);
  views::FocusRing* const focus_ring = views::FocusRing::Get(button);
  ASSERT_NE(focus_ring, nullptr);

  EXPECT_EQ(button->GetFocusBehavior(),
            views::View::FocusBehavior::ACCESSIBLE_ONLY);
  EXPECT_EQ(focus_ring->GetColorId(), kColorNewTabButtonFocusRing);
  EXPECT_FALSE(focus_ring->ShouldPaintForTesting());
  EXPECT_FALSE(button->IsFocusable());
  EXPECT_TRUE(button->GetViewAccessibility().IsAccessibilityFocusable());

#if BUILDFLAG(IS_MAC)
  // ViewsTestHelperMac enables Full Keyboard Access by default, which allows
  // FocusManager traversal to visit ACCESSIBLE_ONLY views.
  focus_manager->SetKeyboardAccessible(false);
#endif
  focus_manager->AdvanceFocus(/*reverse=*/false);
  EXPECT_EQ(focus_manager->GetFocusedView(), focusable_sibling);
  focus_manager->AdvanceFocus(/*reverse=*/false);
  EXPECT_EQ(focus_manager->GetFocusedView(), focusable_sibling);
  button->RequestFocus();
  EXPECT_FALSE(button->HasFocus());
  EXPECT_FALSE(focus_ring->ShouldPaintForTesting());

#if BUILDFLAG(IS_MAC)
  focus_manager->SetKeyboardAccessible(true);
#endif
  EXPECT_TRUE(pane->SetPaneFocus(/*initial_focus=*/nullptr));
  EXPECT_TRUE(button->HasFocus());
  EXPECT_TRUE(focus_ring->ShouldPaintForTesting());
}

}  // namespace
}  // namespace shared
