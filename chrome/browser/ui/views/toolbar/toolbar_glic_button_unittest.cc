// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/toolbar/toolbar_glic_button.h"

#include <memory>
#include <optional>
#include <string>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/views/glic/wayfinding_cue.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/animation/linear_animation.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_highlight.h"
#include "ui/views/animation/ink_drop_host.h"
#include "ui/views/animation/ink_drop_impl.h"
#include "ui/views/animation/ink_drop_state.h"
#include "ui/views/animation/test/ink_drop_impl_test_api.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/widget/widget.h"

namespace glic {
namespace {

class ToolbarGlicButtonWayfindingTest : public ChromeViewsTestBase {
 public:
  ToolbarGlicButtonWayfindingTest()
      : animation_mode_reset_(gfx::AnimationTestApi::SetRichAnimationRenderMode(
            gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED)) {
    feature_list_.InitAndEnableFeature(features::kGlicAskGeminiWayfinding);
  }
  ToolbarGlicButtonWayfindingTest(const ToolbarGlicButtonWayfindingTest&) =
      delete;
  ToolbarGlicButtonWayfindingTest& operator=(
      const ToolbarGlicButtonWayfindingTest&) = delete;
  ~ToolbarGlicButtonWayfindingTest() override = default;

  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    // Views tests finish animations at once by default.
    normal_animations_.emplace(
        gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
    profile_ = std::make_unique<TestingProfile>();
    browser_window_interface_ =
        std::make_unique<testing::NiceMock<MockBrowserWindowInterface>>();
    ON_CALL(*browser_window_interface_, GetProfile())
        .WillByDefault(testing::Return(profile_.get()));
    ON_CALL(*browser_window_interface_, IsActive())
        .WillByDefault(testing::Return(true));

    widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    button_ = widget_->SetContentsView(std::make_unique<ToolbarGlicButton>(
        browser_window_interface_.get(), base::DoNothing(), u"Ask Gemini",
        views::Button::PressedCallback()));
    widget_->Show();
  }

  void TearDown() override {
    button_ = nullptr;
    widget_.reset();
    browser_window_interface_.reset();
    profile_.reset();
    normal_animations_.reset();
    ChromeViewsTestBase::TearDown();
  }

 protected:
  void CloseGlicAndCue() {
    button_->SetGlicPanelIsOpen(false);
    button_->PlayWayfindingCue();
    gfx::AnimationTestApi(&GetCueAnimation()).SetStartTime(cue_start_);
  }

  gfx::LinearAnimation& GetCueAnimation() {
    return button_->wayfinding_cue_for_testing()->animation_for_testing();
  }

  void StepCueTo(base::TimeDelta elapsed) {
    gfx::AnimationTestApi(&GetCueAnimation()).Step(cue_start_ + elapsed);
  }

  views::InkDropImpl* GetInkDrop() {
    return static_cast<views::InkDropImpl*>(
        views::InkDrop::Get(button_->ink_drop_view())->GetInkDrop());
  }

  const views::InkDropHighlight* GetHighlight() {
    return views::test::InkDropImplTestApi(GetInkDrop()).highlight();
  }

  raw_ptr<ToolbarGlicButton> button_ = nullptr;

 private:
  gfx::AnimationTestApi::RenderModeResetter animation_mode_reset_;
  base::test::ScopedFeatureList feature_list_;
  std::optional<gfx::ScopedAnimationDurationScaleMode> normal_animations_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<testing::NiceMock<MockBrowserWindowInterface>>
      browser_window_interface_;
  std::unique_ptr<views::Widget> widget_;
  const base::TimeTicks cue_start_ = base::TimeTicks::Now();
};

TEST_F(ToolbarGlicButtonWayfindingTest, CueEndsUpdatesHighlight) {
  button_->SetGlicPanelIsOpen(true);
  CloseGlicAndCue();
  ASSERT_TRUE(GetHighlight());
  ASSERT_TRUE(GetHighlight()->layer()->visible());

  StepCueTo(base::Seconds(1));
  ASSERT_FALSE(GetCueAnimation().is_animating());
  const views::InkDropHighlight* highlight = GetHighlight();
  EXPECT_TRUE(!highlight || !highlight->layer()->visible());
  EXPECT_FALSE(GetInkDrop()->IsHighlightFadingInOrVisible());
  EXPECT_EQ(GetInkDrop()->GetTargetInkDropState(), views::InkDropState::HIDDEN);
  EXPECT_EQ(button_->GetOpenHighlightOpacityForTesting(), 1.0f);

  // While hovered, the highlight stays visible until the pointer leaves.
  button_->SetGlicPanelIsOpen(true);
  CloseGlicAndCue();
  GetInkDrop()->SetHovered(true);
  StepCueTo(base::Seconds(1));
  highlight = GetHighlight();
  ASSERT_TRUE(highlight);
  EXPECT_TRUE(highlight->IsFadingInOrVisible());
  EXPECT_TRUE(highlight->layer()->visible());
  EXPECT_EQ(button_->GetOpenHighlightOpacityForTesting(), 1.0f);

  GetInkDrop()->SetHovered(false);
  EXPECT_FALSE(GetInkDrop()->IsHighlightFadingInOrVisible());
}

}  // namespace
}  // namespace glic
