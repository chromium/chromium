// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/hovercard/tab_hover_card_controller.h"

#include <memory>
#include <optional>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/ui/tabs/tab_data.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/views/tabs/hovercard/fade_label_view.h"
#include "chrome/browser/ui/views/tabs/hovercard/hover_card_anchor_target.h"
#include "chrome/browser/ui/views/tabs/hovercard/hover_card_update_type.h"
#include "chrome/browser/ui/views/tabs/hovercard/tab_hover_card_bubble_view.h"
#include "chrome/browser/ui/views/tabs/hovercard/tab_hover_card_host.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/test/event_generator.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/interaction/view_subregion_anchor.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace {

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTestHostViewElementId);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTestSubregionAnchorAId);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTestSubregionAnchorBId);

class FakeTabHoverCardHost : public TabHoverCardHost {
 public:
  explicit FakeTabHoverCardHost(views::Widget* widget) : widget_(widget) {}
  ~FakeTabHoverCardHost() override = default;

  // TabHoverCardHost:
  views::Widget* GetHostWidget() override { return widget_; }
  bool IsVisibleOnScreen() const override { return is_visible_on_screen_; }
  int GetShowDelayWidth(
      const HoverCardAnchorTarget* anchor_target) const override {
    if (show_delay_width_.has_value()) {
      return *show_delay_width_;
    }
    return anchor_target
               ? anchor_target->GetHoverCardAnchorBoundsInScreen().width()
               : 0;
  }
  bool IsTabStripFocused() const override { return is_tab_strip_focused_; }

  void set_widget(views::Widget* widget) { widget_ = widget; }
  void set_is_visible_on_screen(bool visible) {
    is_visible_on_screen_ = visible;
  }
  void set_show_delay_width(int width) { show_delay_width_ = width; }
  void set_is_tab_strip_focused(bool focused) {
    is_tab_strip_focused_ = focused;
  }

 private:
  raw_ptr<views::Widget> widget_ = nullptr;
  bool is_visible_on_screen_ = true;
  std::optional<int> show_delay_width_;
  bool is_tab_strip_focused_ = false;
};

// HoverCardAnchorTarget backed by a `views::ViewSubregionAnchor` on a shared
// host view (mirroring how WebUIBrowser anchors hover cards over its WebView).
class SubregionHoverCardAnchorTarget : public HoverCardAnchorTarget {
 public:
  SubregionHoverCardAnchorTarget(views::View* backing_view,
                                 views::View& subregion_host,
                                 ui::ElementIdentifier anchor_id,
                                 const gfx::Rect& local_bounds)
      : HoverCardAnchorTarget(backing_view),
        subregion_anchor_(anchor_id, subregion_host) {
    subregion_anchor_.MaybeUpdateAnchor(local_bounds);
  }
  ~SubregionHoverCardAnchorTarget() override = default;

  // HoverCardAnchorTarget:
  bool NeedsToShowThumbnail() const override { return false; }
  bool IsValidHoverCardTarget() const override { return true; }
  views::BubbleAnchor GetAnchor() override {
    return views::BubbleAnchor(&subregion_anchor_);
  }
  gfx::Rect GetHoverCardAnchorBoundsInScreen() const override {
    return subregion_anchor_.GetScreenBounds();
  }
  bool HasKeyboardFocus() const override { return has_keyboard_focus_; }
  views::BubbleBorder::Arrow GetAnchorPosition() const override {
    return views::BubbleBorder::Arrow::TOP_LEFT;
  }

  void SetTabData(const std::u16string& title, const GURL& url) {
    tabs::TabData data;
    data.title = title;
    data.last_committed_url = url;
    data.visible_url = url;
    data.should_display_url = true;
    SetHoverCardDataFrom(data);
  }

  void set_has_keyboard_focus(bool focused) { has_keyboard_focus_ = focused; }

 private:
  views::ViewSubregionAnchor subregion_anchor_;
  bool has_keyboard_focus_ = false;
};

// Minimal HoverCardAnchorTarget with no backing views::View at all, used to
// verify null-view safety of default virtual methods.
class NullViewHoverCardAnchorTarget : public HoverCardAnchorTarget {
 public:
  explicit NullViewHoverCardAnchorTarget(views::ViewSubregionAnchor* anchor)
      : HoverCardAnchorTarget(nullptr), anchor_(anchor) {}
  ~NullViewHoverCardAnchorTarget() override = default;

  bool NeedsToShowThumbnail() const override { return false; }
  bool IsValidHoverCardTarget() const override { return true; }
  views::BubbleAnchor GetAnchor() override {
    return views::BubbleAnchor(anchor_.get());
  }
  views::BubbleBorder::Arrow GetAnchorPosition() const override {
    return views::BubbleBorder::Arrow::TOP_LEFT;
  }

  void SetTabData(const std::u16string& title, const GURL& url) {
    tabs::TabData data;
    data.title = title;
    data.last_committed_url = url;
    data.visible_url = url;
    data.should_display_url = true;
    SetHoverCardDataFrom(data);
  }

 private:
  raw_ptr<views::ViewSubregionAnchor> anchor_;
};

}  // namespace

class TabHoverCardControllerHostTest : public ChromeViewsTestBase {
 public:
  TabHoverCardControllerHostTest() = default;
  ~TabHoverCardControllerHostTest() override = default;

  void SetUp() override {
    ChromeViewsTestBase::SetUp();

    animation_mode_reset_ = gfx::AnimationTestApi::SetRichAnimationRenderMode(
        gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
    TabHoverCardController::set_disable_animations_for_testing(true);

    widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    widget_->SetBounds(gfx::Rect(0, 0, 800, 600));

    auto contents = std::make_unique<views::View>();
    auto shared_host = std::make_unique<views::View>();
    shared_host->SetBounds(0, 0, 800, 600);
    shared_host->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
    shared_host->GetViewAccessibility().SetRole(ax::mojom::Role::kWebView);
    shared_host->GetViewAccessibility().SetName(u"Test Host");
    shared_host->SetProperty(views::kElementIdentifierKey,
                             kTestHostViewElementId);
    shared_host_view_ = contents->AddChildView(std::move(shared_host));
    widget_->SetContentsView(std::move(contents));
    widget_->Show();

    host_ = std::make_unique<FakeTabHoverCardHost>(widget_.get());
    controller_ = std::make_unique<TabHoverCardController>(host_.get(),
                                                           /*browser=*/nullptr);
  }

  void TearDown() override {
    TabHoverCardController::set_disable_animations_for_testing(false);
    controller_.reset();
    host_.reset();
    shared_host_view_ = nullptr;
    widget_.reset();
    animation_mode_reset_.reset();
    ChromeViewsTestBase::TearDown();
  }

 protected:
  gfx::AnimationTestApi::RenderModeResetter animation_mode_reset_;
  std::unique_ptr<views::Widget> widget_;
  raw_ptr<views::View> shared_host_view_ = nullptr;
  std::unique_ptr<FakeTabHoverCardHost> host_;
  std::unique_ptr<TabHoverCardController> controller_;
};

TEST_F(TabHoverCardControllerHostTest, RespectsHostIsVisibleOnScreen) {
  SubregionHoverCardAnchorTarget target(shared_host_view_, *shared_host_view_,
                                        kTestSubregionAnchorAId,
                                        gfx::Rect(10, 0, 120, 40));
  target.SetTabData(u"Hidden Host Tab", GURL("https://example.com"));

  host_->set_is_visible_on_screen(false);
  controller_->UpdateHoverCard(&target, HoverCardUpdateType::kHover);
  EXPECT_FALSE(controller_->IsHoverCardVisible());

  host_->set_is_visible_on_screen(true);
  controller_->UpdateHoverCard(&target, HoverCardUpdateType::kHover);
  EXPECT_TRUE(controller_->IsHoverCardVisible());
  EXPECT_TRUE(controller_->IsHoverCardShowingForTab(&target));

  controller_->UpdateHoverCard(nullptr, HoverCardUpdateType::kHover);
  EXPECT_FALSE(controller_->IsHoverCardVisible());
}

TEST_F(TabHoverCardControllerHostTest,
       ShowsAndTransitionsWithPingPongViewSubregionAnchors) {
  SubregionHoverCardAnchorTarget target_a(shared_host_view_, *shared_host_view_,
                                          kTestSubregionAnchorAId,
                                          gfx::Rect(10, 0, 120, 40));
  target_a.SetTabData(u"First Tab", GURL("https://first.example"));

  SubregionHoverCardAnchorTarget target_b(shared_host_view_, *shared_host_view_,
                                          kTestSubregionAnchorBId,
                                          gfx::Rect(140, 0, 120, 40));
  target_b.SetTabData(u"Second Tab", GURL("https://second.example"));

  // Hover target A.
  controller_->UpdateHoverCard(&target_a, HoverCardUpdateType::kHover);
  ASSERT_TRUE(controller_->IsHoverCardVisible());
  EXPECT_TRUE(controller_->IsHoverCardShowingForTab(&target_a));
  TabHoverCardBubbleView* hover_card = controller_->hover_card_for_testing();
  ASSERT_TRUE(hover_card);
  EXPECT_EQ(hover_card->GetTitleViewForTesting()->GetText(), u"First Tab");
  EXPECT_EQ(hover_card->GetDomainViewForTesting()->GetText(), u"first.example");
  EXPECT_TRUE(hover_card->IsSameAnchor(target_a.GetAnchor()));

  // Transition to target B sharing the same `shared_host_view_`.
  controller_->UpdateHoverCard(&target_b, HoverCardUpdateType::kHover);
  ASSERT_TRUE(controller_->IsHoverCardVisible());
  EXPECT_TRUE(controller_->IsHoverCardShowingForTab(&target_b));
  EXPECT_EQ(hover_card->GetTitleViewForTesting()->GetText(), u"Second Tab");
  EXPECT_EQ(hover_card->GetDomainViewForTesting()->GetText(),
            u"second.example");
  EXPECT_TRUE(hover_card->IsSameAnchor(target_b.GetAnchor()));
  EXPECT_FALSE(hover_card->IsSameAnchor(target_a.GetAnchor()));

  // Update data on target B in place.
  target_b.SetTabData(u"Second Tab Updated", GURL("https://second.example"));
  controller_->UpdateHoverCard(&target_b, HoverCardUpdateType::kTabDataChanged);
  EXPECT_EQ(hover_card->GetTitleViewForTesting()->GetText(),
            u"Second Tab Updated");

  controller_->UpdateHoverCard(nullptr, HoverCardUpdateType::kHover);
  EXPECT_FALSE(controller_->IsHoverCardVisible());
}

TEST_F(TabHoverCardControllerHostTest,
       SharedHostViewFocusDoesNotForceImmediateShow) {
  TabHoverCardController::set_disable_animations_for_testing(false);

  // Give the shared host view Views focus (simulating an active WebView).
  shared_host_view_->RequestFocus();
  ASSERT_TRUE(shared_host_view_->HasFocus());

  host_->set_show_delay_width(
      TabStyle::Get()->GetPinnedWidth(/*is_split=*/false));

  SubregionHoverCardAnchorTarget target_a(shared_host_view_, *shared_host_view_,
                                          kTestSubregionAnchorAId,
                                          gfx::Rect(10, 0, 120, 40));
  target_a.SetTabData(u"Unfocused Logical Tab", GURL("https://example.com"));
  target_a.set_has_keyboard_focus(false);

  controller_->UpdateHoverCard(&target_a, HoverCardUpdateType::kHover);
  // Even though `shared_host_view_->HasFocus()` is true, `target_a` reports
  // `HasKeyboardFocus() == false`, so the show delay must apply.
  EXPECT_FALSE(controller_->IsHoverCardVisible());

  task_environment()->FastForwardBy(base::Milliseconds(299));
  EXPECT_FALSE(controller_->IsHoverCardVisible());

  task_environment()->FastForwardBy(base::Milliseconds(2));
  EXPECT_TRUE(controller_->IsHoverCardVisible());

  // Dismiss and prevent immediate reshow.
  controller_->UpdateHoverCard(nullptr, HoverCardUpdateType::kHover);
  controller_->PreventImmediateReshow();
  EXPECT_FALSE(controller_->IsHoverCardVisible());

  // When the logical target itself reports keyboard focus, show immediately.
  target_a.set_has_keyboard_focus(true);
  controller_->UpdateHoverCard(&target_a, HoverCardUpdateType::kFocus);
  EXPECT_TRUE(controller_->IsHoverCardVisible());

  controller_->UpdateHoverCard(nullptr, HoverCardUpdateType::kHover);
}

TEST_F(TabHoverCardControllerHostTest,
       LogarithmicShowDelayUsesHostShowDelayWidth) {
  TabHoverCardController::set_disable_animations_for_testing(false);

  SubregionHoverCardAnchorTarget target(shared_host_view_, *shared_host_view_,
                                        kTestSubregionAnchorAId,
                                        gfx::Rect(10, 0, 100, 40));
  target.SetTabData(u"Delayed Tab", GURL("https://example.com"));

  // At pinned (minimum) width, delay is the minimum trigger delay (300ms).
  host_->set_show_delay_width(
      TabStyle::Get()->GetPinnedWidth(/*is_split=*/false));
  controller_->UpdateHoverCard(&target, HoverCardUpdateType::kHover);
  EXPECT_FALSE(controller_->IsHoverCardVisible());

  task_environment()->FastForwardBy(base::Milliseconds(299));
  EXPECT_FALSE(controller_->IsHoverCardVisible());

  task_environment()->FastForwardBy(base::Milliseconds(2));
  EXPECT_TRUE(controller_->IsHoverCardVisible());

  controller_->UpdateHoverCard(nullptr, HoverCardUpdateType::kHover);
  controller_->PreventImmediateReshow();
  EXPECT_FALSE(controller_->IsHoverCardVisible());

  // At standard width, delay is 800ms + 500ms = 1300ms.
  host_->set_show_delay_width(
      TabStyle::Get()->GetStandardWidth(/*is_split=*/false));
  controller_->UpdateHoverCard(&target, HoverCardUpdateType::kHover);
  EXPECT_FALSE(controller_->IsHoverCardVisible());

  task_environment()->FastForwardBy(base::Milliseconds(1250));
  EXPECT_FALSE(controller_->IsHoverCardVisible());

  task_environment()->FastForwardBy(base::Milliseconds(100));
  EXPECT_TRUE(controller_->IsHoverCardVisible());

  controller_->UpdateHoverCard(nullptr, HoverCardUpdateType::kHover);
}

TEST_F(TabHoverCardControllerHostTest,
       SharedHostViewVisibilityAndDeletionHideCardSafely) {
  SubregionHoverCardAnchorTarget target(shared_host_view_, *shared_host_view_,
                                        kTestSubregionAnchorAId,
                                        gfx::Rect(10, 0, 120, 40));
  target.SetTabData(u"Transient Host Tab", GURL("https://example.com"));

  controller_->UpdateHoverCard(&target, HoverCardUpdateType::kHover);
  ASSERT_TRUE(controller_->IsHoverCardVisible());

  // Hiding the shared host view should hide the card and clear target_tab().
  shared_host_view_->SetVisible(false);
  EXPECT_FALSE(controller_->IsHoverCardVisible());
  EXPECT_EQ(controller_->target_tab(), nullptr);

  // Showing again and re-hovering works cleanly.
  shared_host_view_->SetVisible(true);
  controller_->UpdateHoverCard(&target, HoverCardUpdateType::kHover);
  ASSERT_TRUE(controller_->IsHoverCardVisible());

  // Deleting the shared host view while `target` and `controller_` are still
  // alive must cleanly clear observations without UAF or dangling pointers.
  views::View* host_to_remove = shared_host_view_.ExtractAsDangling();
  widget_->GetContentsView()->RemoveChildViewT(host_to_remove);

  EXPECT_EQ(controller_->target_tab(), nullptr);
  EXPECT_EQ(target.GetView(), nullptr);
  EXPECT_FALSE(controller_->IsHoverCardVisible());
}

TEST_F(TabHoverCardControllerHostTest,
       EventSnifferRespectsHostIsTabStripFocused) {
  SubregionHoverCardAnchorTarget target(shared_host_view_, *shared_host_view_,
                                        kTestSubregionAnchorAId,
                                        gfx::Rect(10, 0, 120, 40));
  target.SetTabData(u"Keyboard Nav Tab", GURL("https://example.com"));

  ui::test::EventGenerator generator(GetContext(), widget_->GetNativeWindow());
  generator.set_target(ui::test::EventGenerator::Target::APPLICATION);

  // While host reports tab strip focus, arrow keys should keep the card open,
  // while Escape should dismiss it.
  host_->set_is_tab_strip_focused(true);
  controller_->UpdateHoverCard(&target, HoverCardUpdateType::kHover);
  ASSERT_TRUE(controller_->IsHoverCardVisible());

  generator.PressAndReleaseKey(ui::VKEY_RIGHT);
  EXPECT_TRUE(controller_->IsHoverCardVisible());

  generator.PressAndReleaseKey(ui::VKEY_ESCAPE);
  EXPECT_FALSE(controller_->IsHoverCardVisible());

  // When host reports tab strip is NOT focused, any keypress dismisses it.
  host_->set_is_tab_strip_focused(false);
  controller_->UpdateHoverCard(&target, HoverCardUpdateType::kHover);
  ASSERT_TRUE(controller_->IsHoverCardVisible());

  generator.PressAndReleaseKey(ui::VKEY_RIGHT);
  EXPECT_FALSE(controller_->IsHoverCardVisible());
}

TEST_F(TabHoverCardControllerHostTest,
       NullHostWidgetFallsBackToApplicationEventMonitor) {
  host_->set_widget(nullptr);

  SubregionHoverCardAnchorTarget target(shared_host_view_, *shared_host_view_,
                                        kTestSubregionAnchorAId,
                                        gfx::Rect(10, 0, 120, 40));
  target.SetTabData(u"Null Host Widget Tab", GURL("https://example.com"));

  controller_->UpdateHoverCard(&target, HoverCardUpdateType::kHover);
  ASSERT_TRUE(controller_->IsHoverCardVisible());

  ui::test::EventGenerator generator(GetContext(), widget_->GetNativeWindow());
  generator.set_target(ui::test::EventGenerator::Target::APPLICATION);
  generator.PressAndReleaseKey(ui::VKEY_ESCAPE);
  EXPECT_FALSE(controller_->IsHoverCardVisible());
}

TEST_F(TabHoverCardControllerHostTest, NullBackingViewAnchorTargetWorksSafely) {
  views::ViewSubregionAnchor subregion_anchor(kTestSubregionAnchorAId,
                                              *shared_host_view_);
  subregion_anchor.MaybeUpdateAnchor(gfx::Rect(20, 0, 100, 40));

  NullViewHoverCardAnchorTarget target(&subregion_anchor);
  target.SetTabData(u"Null View Target", GURL("https://nullview.example"));

  EXPECT_EQ(target.GetView(), nullptr);
  EXPECT_FALSE(target.HasKeyboardFocus());
  EXPECT_TRUE(target.GetHoverCardAnchorBoundsInScreen().IsEmpty());

  controller_->UpdateHoverCard(&target, HoverCardUpdateType::kHover);
  ASSERT_TRUE(controller_->IsHoverCardVisible());
  EXPECT_EQ(controller_->hover_card_for_testing()
                ->GetTitleViewForTesting()
                ->GetText(),
            u"Null View Target");

  controller_->UpdateHoverCard(nullptr, HoverCardUpdateType::kHover);
  EXPECT_FALSE(controller_->IsHoverCardVisible());
}
