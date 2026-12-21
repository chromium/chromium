// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/toolbar/toolbar_action_hover_card_controller.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ui/toolbar/test_toolbar_action_view_model.h"
#include "chrome/browser/ui/toolbar/toolbar_action_hover_card_types.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "content/public/test/test_web_contents_factory.h"
#include "extensions/common/extension_features.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace {

constexpr char kActionId[] = "test_action_id";
constexpr char kSecondActionId[] = "second_test_action_id";

class ReentrantAnchorView : public views::View {
  METADATA_HEADER(ReentrantAnchorView, views::View)

 public:
  void SetOnGetAnchorBounds(base::OnceClosure callback) {
    on_get_anchor_bounds_ = std::move(callback);
  }

  gfx::Rect GetAnchorBoundsInScreen() const override {
    if (on_get_anchor_bounds_) {
      std::move(on_get_anchor_bounds_).Run();
    }
    return views::View::GetAnchorBoundsInScreen();
  }

 private:
  mutable base::OnceClosure on_get_anchor_bounds_;
};

BEGIN_METADATA(ReentrantAnchorView)
END_METADATA

class ReentrantViewModel : public TestToolbarActionViewModel {
 public:
  using TestToolbarActionViewModel::TestToolbarActionViewModel;

  void SetOnGetHoverCardUiState(base::OnceClosure callback) {
    on_get_hover_card_ui_state_ = std::move(callback);
  }

  HoverCardUiState GetHoverCardUiState(
      const ToolbarActionViewModel::HoverCardState& state,
      content::WebContents* web_contents) const override {
    if (on_get_hover_card_ui_state_) {
      std::move(on_get_hover_card_ui_state_).Run();
    }
    return TestToolbarActionViewModel::GetHoverCardUiState(state, web_contents);
  }

 private:
  mutable base::OnceClosure on_get_hover_card_ui_state_;
};

class TestHoverCardDelegate
    : public ToolbarActionHoverCardController::Delegate {
 public:
  TestHoverCardDelegate(views::Widget* parent_widget,
                        content::WebContents* web_contents,
                        views::View* anchor_view,
                        views::View* second_anchor_view)
      : parent_widget_(parent_widget),
        web_contents_(web_contents),
        anchor_view_(anchor_view),
        second_anchor_view_(second_anchor_view),
        view_model_(kActionId),
        second_view_model_(kSecondActionId) {}

  void SetOnGetHoverCardUiState(base::OnceClosure callback) {
    view_model_.SetOnGetHoverCardUiState(std::move(callback));
  }

  void SetFocusedActionId(
      std::optional<ToolbarActionsModel::ActionId> action_id) {
    focused_action_id_ = std::move(action_id);
  }

  // ToolbarActionHoverCardController::Delegate:
  views::Widget* GetHoverCardParentWidget() override { return parent_widget_; }

  content::WebContents* GetHoverCardWebContents() override {
    return web_contents_;
  }

  ToolbarActionViewModel* GetHoverCardActionViewModel(
      const ToolbarActionsModel::ActionId& action_id) override {
    if (action_id == kActionId) {
      return &view_model_;
    }
    if (action_id == kSecondActionId) {
      return &second_view_model_;
    }
    return nullptr;
  }

  views::BubbleAnchor GetHoverCardAnchor(
      const ToolbarActionsModel::ActionId& action_id) const override {
    if (action_id == kActionId) {
      return views::BubbleAnchor(anchor_view_);
    }
    if (action_id == kSecondActionId) {
      return views::BubbleAnchor(second_anchor_view_);
    }
    return views::BubbleAnchor();
  }

  bool IsHoverCardActionFocused(
      const ToolbarActionsModel::ActionId& action_id) const override {
    return focused_action_id_ == action_id;
  }

  bool IsExtensionsContainerFocused() const override {
    return focused_action_id_.has_value();
  }

 private:
  raw_ptr<views::Widget> parent_widget_;
  raw_ptr<content::WebContents> web_contents_;
  raw_ptr<views::View> anchor_view_;
  raw_ptr<views::View> second_anchor_view_;
  ReentrantViewModel view_model_;
  TestToolbarActionViewModel second_view_model_;
  std::optional<ToolbarActionsModel::ActionId> focused_action_id_;
};

class ToolbarActionHoverCardControllerTest : public ChromeViewsTestBase {
 public:
  ToolbarActionHoverCardControllerTest()
      : animation_mode_reset_(gfx::AnimationTestApi::SetRichAnimationRenderMode(
            gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED)) {
    scoped_feature_list_.InitAndEnableFeature(
        extensions_features::kExtensionsMenuAccessControl);
  }

  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    ToolbarActionHoverCardController::SetDisableAnimationsForTesting(true);
    parent_widget_ =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    parent_widget_->SetBounds(gfx::Rect(0, 0, 400, 400));
    views::View* contents =
        parent_widget_->SetContentsView(std::make_unique<views::View>());
    anchor_view_ =
        contents->AddChildView(std::make_unique<ReentrantAnchorView>());
    anchor_view_->SetBounds(0, 0, 32, 32);
    second_anchor_view_ =
        contents->AddChildView(std::make_unique<views::View>());
    second_anchor_view_->SetBounds(40, 0, 32, 32);
    parent_widget_->Show();

    profile_ = std::make_unique<TestingProfile>();
    web_contents_factory_ = std::make_unique<content::TestWebContentsFactory>();
    web_contents_ = web_contents_factory_->CreateWebContents(profile_.get());
    delegate_ = std::make_unique<TestHoverCardDelegate>(
        parent_widget_.get(), web_contents_, anchor_view_, second_anchor_view_);
    controller_ =
        std::make_unique<ToolbarActionHoverCardController>(delegate_.get());
  }

  void TearDown() override {
    controller_.reset();
    delegate_.reset();
    web_contents_ = nullptr;
    web_contents_factory_.reset();
    profile_.reset();
    second_anchor_view_ = nullptr;
    anchor_view_ = nullptr;
    parent_widget_.reset();
    ToolbarActionHoverCardController::SetDisableAnimationsForTesting(false);
    ChromeViewsTestBase::TearDown();
  }

 protected:
  gfx::AnimationTestApi::RenderModeResetter animation_mode_reset_;
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<content::TestWebContentsFactory> web_contents_factory_;
  raw_ptr<content::WebContents> web_contents_ = nullptr;
  std::unique_ptr<views::Widget> parent_widget_;
  raw_ptr<ReentrantAnchorView> anchor_view_ = nullptr;
  raw_ptr<views::View> second_anchor_view_ = nullptr;
  std::unique_ptr<TestHoverCardDelegate> delegate_;
  std::unique_ptr<ToolbarActionHoverCardController> controller_;
};

// Regression test: a re-entrant callback during CreateHoverCard() can reset
// `target_action_id_` to std::nullopt before UpdateHoverCardContent() runs.
TEST_F(ToolbarActionHoverCardControllerTest,
       ReentrantTargetResetDuringCreateHoverCardDoesNotCrash) {
  anchor_view_->SetOnGetAnchorBounds(base::BindOnce(
      [](ToolbarActionHoverCardController* controller) {
        controller->UpdateHoverCard(std::nullopt,
                                    ToolbarActionHoverCardUpdateType::kFocus);
      },
      controller_.get()));

  controller_->UpdateHoverCard(kActionId,
                               ToolbarActionHoverCardUpdateType::kHover);
  EXPECT_FALSE(controller_->IsHoverCardVisible());
}

// Regression test: a re-entrant callback during UpdateHoverCardContent() can
// reset `target_action_id_` to std::nullopt before the card is shown.
TEST_F(ToolbarActionHoverCardControllerTest,
       ReentrantTargetResetDuringUpdateHoverCardContentDoesNotCrash) {
  delegate_->SetOnGetHoverCardUiState(base::BindOnce(
      [](ToolbarActionHoverCardController* controller) {
        controller->UpdateHoverCard(std::nullopt,
                                    ToolbarActionHoverCardUpdateType::kFocus);
      },
      controller_.get()));

  controller_->UpdateHoverCard(kActionId,
                               ToolbarActionHoverCardUpdateType::kHover);
  EXPECT_FALSE(controller_->IsHoverCardVisible());
}

// Regression test: a re-entrant callback during CreateHoverCard() that switches
// `target_action_id_` to another valid action should show the card for the new
// target rather than hiding it and cancelling the new target's show timer.
TEST_F(ToolbarActionHoverCardControllerTest,
       ReentrantTargetSwitchDuringCreateHoverCardShowsNewTarget) {
  ToolbarActionHoverCardController::SetDisableAnimationsForTesting(false);
  delegate_->SetFocusedActionId(kActionId);
  anchor_view_->SetOnGetAnchorBounds(base::BindOnce(
      [](ToolbarActionHoverCardController* controller) {
        controller->UpdateHoverCard(kSecondActionId,
                                    ToolbarActionHoverCardUpdateType::kHover);
      },
      controller_.get()));

  controller_->UpdateHoverCard(kActionId,
                               ToolbarActionHoverCardUpdateType::kFocus);
  EXPECT_TRUE(controller_->IsHoverCardVisible());
  EXPECT_TRUE(controller_->IsHoverCardShowingForAction(kSecondActionId));
  EXPECT_FALSE(controller_->IsHoverCardShowingForAction(kActionId));
}

// Regression test: a re-entrant callback during CreateHoverCard() that switches
// `target_action_id_` to another valid action when ShowHoverCard() would run
// immediately must not recursively create a second hover card.
TEST_F(ToolbarActionHoverCardControllerTest,
       ReentrantImmediateTargetSwitchDuringCreateHoverCardShowsNewTarget) {
  anchor_view_->SetOnGetAnchorBounds(base::BindOnce(
      [](ToolbarActionHoverCardController* controller) {
        controller->UpdateHoverCard(kSecondActionId,
                                    ToolbarActionHoverCardUpdateType::kHover);
      },
      controller_.get()));

  controller_->UpdateHoverCard(kActionId,
                               ToolbarActionHoverCardUpdateType::kHover);
  EXPECT_TRUE(controller_->IsHoverCardVisible());
  EXPECT_TRUE(controller_->IsHoverCardShowingForAction(kSecondActionId));
  EXPECT_FALSE(controller_->IsHoverCardShowingForAction(kActionId));
}

}  // namespace
