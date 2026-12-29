// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/toolbar/webui_glic_actor_task_icon_control.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/memory/raw_ref.h"
#include "base/test/bind.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/glic/browser_ui/glic_split_button_delegate.h"
#include "chrome/browser/glic/browser_ui/glic_split_button_ui_state.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/views/toolbar/mock_webui_toolbar_control_delegate.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "components/browser_apis/ui_controllers/toolbar/icon_handle.h"
#include "components/browser_apis/ui_controllers/toolbar/icon_handle.mojom.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api_data_model.mojom.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_test_util.h"
#include "ui/base/interaction/safe_castable.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/view.h"

namespace {

using toolbar_ui_api::mojom::GlicActorTaskIconState;

class TestBrowserElements : public BrowserElements {
 public:
  DECLARE_SAFE_CAST_TARGET()

  TestBrowserElements(BrowserWindowInterface& browser,
                      ui::ElementContext context)
      : BrowserElements(browser), context_(context) {}
  ~TestBrowserElements() override = default;

  ui::ElementContext GetContext() override { return context_; }

 private:
  const ui::ElementContext context_;
};

DEFINE_SAFE_CAST_TARGET(TestBrowserElements)

auto StateMatches(bool should_show,
                  std::optional<std::string> nudge_label,
                  const std::string& tooltip,
                  bool is_pressed) {
  return testing::Pointee(testing::AllOf(
      testing::Field("should_show", &GlicActorTaskIconState::should_show,
                     should_show),
      testing::Field("nudge_label", &GlicActorTaskIconState::nudge_label,
                     nudge_label),
      testing::Field("tooltip", &GlicActorTaskIconState::tooltip, tooltip),
      testing::Field("is_pressed", &GlicActorTaskIconState::is_pressed,
                     is_pressed)));
}

std::string DefaultTooltip() {
  return l10n_util::GetStringUTF8(IDS_ACTOR_TASK_INDICATOR_TOOLTIP);
}

std::string HubTooltip() {
  return l10n_util::GetStringUTF8(IDS_GLIC_ACTIVITY_INDICATOR_TOOLTIP);
}

// Applies secondary button requests to `control` the way ToolbarView does.
class FakeGlicSplitButtonDelegate : public glic::GlicSplitButtonDelegate {
 public:
  explicit FakeGlicSplitButtonDelegate(WebUIGlicActorTaskIconControl& control)
      : control_(control) {}

  void ShowGlicSecondaryButton() override {
    // ToolbarView hides a showing nudge and does nothing else.
    if (control_->GetIsShowingNudge()) {
      control_->SetIsShowingNudge(false);
      return;
    }
    control_->SetVisible(true);
  }

  void HideGlicSecondaryButton() override {
    control_->SetIsShowingNudge(false);
    control_->SetVisible(false);
  }

  bool GetIsShowingGlicSecondaryNudge() override {
    return control_->GetIsShowingNudge();
  }

  void SetGlicSecondaryNudgeLabel(const std::u16string& nudge_label) override {
    control_->ShowNudgeLabel(nudge_label);
  }

  void TriggerGlicSecondaryNudge(const std::u16string& nudge_label) override {
    control_->SetVisible(true);
    control_->ShowNudgeLabel(nudge_label);
    control_->SetIsShowingNudge(true);
  }

 private:
  const raw_ref<WebUIGlicActorTaskIconControl> control_;
};

}  // namespace

class WebUIGlicActorTaskIconControlTest : public testing::Test {
 public:
  explicit WebUIGlicActorTaskIconControlTest(
      const std::vector<base::test::FeatureRef>& enabled_features = {},
      const std::vector<base::test::FeatureRef>& disabled_features = {
          features::kGlicActivityHub}) {
    feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

  void SetUp() override {
    testing::Test::SetUp();
    profile_ = std::make_unique<TestingProfile>();

    browser_interface_ =
        std::make_unique<testing::NiceMock<MockBrowserWindowInterface>>();
    ON_CALL(*browser_interface_, GetProfile())
        .WillByDefault(testing::Return(profile_.get()));
    ON_CALL(*browser_interface_, GetUnownedUserDataHost())
        .WillByDefault(testing::ReturnRef(unowned_user_data_host_));

    delegate_ =
        std::make_unique<testing::NiceMock<MockWebUIToolbarControlDelegate>>();
    ON_CALL(*delegate_, GetBrowser())
        .WillByDefault(testing::Return(browser_interface_.get()));
    ON_CALL(*delegate_, GetView())
        .WillByDefault(testing::Return(&anchor_view_));

    control_ = std::make_unique<WebUIGlicActorTaskIconControl>(delegate_.get());
  }

  void TearDown() override {
    control_.reset();
    delegate_.reset();
    browser_interface_.reset();
    profile_.reset();
    testing::Test::TearDown();
  }

 protected:
  std::string IconNameForHandle(const toolbar_ui_api::IconHandle& icon) const {
    if (icon.is_null()) {
      return {};
    }
    const uint64_t handle_id = icon.HandleId().value();
    for (const auto& update : delegate_->GetIconTable().GetFullState()) {
      if (update->handle_id == handle_id) {
        return update->icon_url_or_name.value_or("");
      }
    }
    return {};
  }

  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  views::View anchor_view_;
  ui::UnownedUserDataHost unowned_user_data_host_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<testing::NiceMock<MockBrowserWindowInterface>>
      browser_interface_;
  std::unique_ptr<testing::NiceMock<MockWebUIToolbarControlDelegate>> delegate_;
  std::unique_ptr<WebUIGlicActorTaskIconControl> control_;
};

TEST_F(WebUIGlicActorTaskIconControlTest, InitPushesDefaultState) {
  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged(StateMatches(
                              /*should_show=*/false, std::nullopt,
                              DefaultTooltip(), /*is_pressed=*/false)));
  control_->Init();
}

TEST_F(WebUIGlicActorTaskIconControlTest, InitPushesCursorSparkIcon) {
  toolbar_ui_api::IconHandle icon;
  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged)
      .WillOnce([&](toolbar_ui_api::mojom::GlicActorTaskIconStatePtr state) {
        icon = state->icon;
      });
  control_->Init();
  ASSERT_FALSE(icon.is_null());
  EXPECT_EQ("webui-toolbar:cursor_spark", IconNameForHandle(icon));
}

TEST_F(WebUIGlicActorTaskIconControlTest, NoStateUpdatesBeforeInit) {
  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged).Times(0);
  control_->SetVisible(true);
  control_->SetPressedState(true);
  EXPECT_TRUE(control_->IsVisible());
  EXPECT_TRUE(control_->GetIsPressed());
}

TEST_F(WebUIGlicActorTaskIconControlTest, SetVisible) {
  control_->Init();

  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged(StateMatches(
                              /*should_show=*/true, std::nullopt,
                              DefaultTooltip(), /*is_pressed=*/false)));
  EXPECT_CALL(*delegate_, OnPreferredSizeChanged());
  control_->SetVisible(true);
  EXPECT_TRUE(control_->IsVisible());
  testing::Mock::VerifyAndClearExpectations(delegate_.get());

  // No-op when unchanged.
  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged).Times(0);
  EXPECT_CALL(*delegate_, OnPreferredSizeChanged()).Times(0);
  control_->SetVisible(true);
}

TEST_F(WebUIGlicActorTaskIconControlTest,
       NudgeLifecycleRequiresIsShowingNudgeAndClearsOnHide) {
  control_->Init();
  control_->SetVisible(true);
  testing::Mock::VerifyAndClearExpectations(delegate_.get());

  // ToolbarView::ShowGlicActorNudge() stages `ShowNudgeLabel()` before
  // `ShowToolbarNudge()` (which may defer `SetIsShowingNudge(true)` while the
  // toolbar is hovered). Staged text is not pushed until the nudge is shown.
  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged).Times(0);
  control_->ShowNudgeLabel(u"Needs review");
  EXPECT_FALSE(control_->GetIsShowingNudge());
  testing::Mock::VerifyAndClearExpectations(delegate_.get());

  // Showing the nudge publishes the label and overrides the tooltip.
  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged(StateMatches(
                              /*should_show=*/true, "Needs review",
                              "Needs review", /*is_pressed=*/false)));
  EXPECT_CALL(*delegate_, OnPreferredSizeChanged()).Times(0);
  control_->SetIsShowingNudge(true);
  EXPECT_TRUE(control_->GetIsShowingNudge());
  testing::Mock::VerifyAndClearExpectations(delegate_.get());

  // Updating the label while already showing updates immediately.
  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged(StateMatches(
                              /*should_show=*/true, "2 tasks complete",
                              "2 tasks complete", /*is_pressed=*/false)));
  control_->ShowNudgeLabel(u"2 tasks complete");
  testing::Mock::VerifyAndClearExpectations(delegate_.get());

  // Setting the same label again is a no-op.
  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged).Times(0);
  control_->ShowNudgeLabel(u"2 tasks complete");
  testing::Mock::VerifyAndClearExpectations(delegate_.get());

  // ToolbarView::ShowGlicSecondaryButton() hides an active nudge via
  // `ExecuteHideToolbarNudge()` -> `SetIsShowingNudge(false)` without calling
  // `SetTaskIconToDefault()`, which must clear the nudge label and restore the
  // default tooltip while keeping the icon visible.
  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged(StateMatches(
                              /*should_show=*/true, std::nullopt,
                              DefaultTooltip(), /*is_pressed=*/false)));
  control_->SetIsShowingNudge(false);
  EXPECT_FALSE(control_->GetIsShowingNudge());
}

TEST_F(WebUIGlicActorTaskIconControlTest,
       SetTaskIconToDefaultClearsLabelWithoutClearingNudgeState) {
  control_->Init();
  control_->SetVisible(true);
  control_->ShowNudgeLabel(u"Needs review");
  control_->SetIsShowingNudge(true);
  testing::Mock::VerifyAndClearExpectations(delegate_.get());

  // SetTaskIconToDefault() clears the label and restores the default tooltip
  // while leaving GetIsShowingNudge() true, matching GlicActorTaskIcon<T> so
  // ToolbarView::ShowGlicSecondaryButton() still sees the active nudge and
  // hides it (and expands the Glic button under kGlicActivityHub).
  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged(StateMatches(
                              /*should_show=*/true, std::nullopt,
                              DefaultTooltip(), /*is_pressed=*/false)));
  control_->SetTaskIconToDefault();
  EXPECT_TRUE(control_->GetIsShowingNudge());
  testing::Mock::VerifyAndClearExpectations(delegate_.get());

  // Resetting again is a no-op.
  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged).Times(0);
  control_->SetTaskIconToDefault();

  // SetIsShowingNudge(false) clears the nudge flag without a redundant push.
  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged).Times(0);
  control_->SetIsShowingNudge(false);
  EXPECT_FALSE(control_->GetIsShowingNudge());
}

TEST_F(WebUIGlicActorTaskIconControlTest, SetVisibleFalseClearsNudgeState) {
  control_->Init();
  control_->SetVisible(true);
  control_->ShowNudgeLabel(u"Needs review");
  control_->SetIsShowingNudge(true);
  testing::Mock::VerifyAndClearExpectations(delegate_.get());

  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged(StateMatches(
                              /*should_show=*/false, std::nullopt,
                              DefaultTooltip(), /*is_pressed=*/false)));
  EXPECT_CALL(*delegate_, OnPreferredSizeChanged());
  control_->SetVisible(false);
  EXPECT_FALSE(control_->GetIsShowingNudge());
}

TEST_F(WebUIGlicActorTaskIconControlTest, PressedState) {
  control_->Init();
  control_->SetVisible(true);

  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged(StateMatches(
                              /*should_show=*/true, std::nullopt,
                              DefaultTooltip(), /*is_pressed=*/true)));
  control_->SetPressedState(true);
  EXPECT_TRUE(control_->GetIsPressed());
  testing::Mock::VerifyAndClearExpectations(delegate_.get());

  // Setting the same pressed state again is a no-op.
  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged).Times(0);
  control_->SetPressedState(true);
  testing::Mock::VerifyAndClearExpectations(delegate_.get());

  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged(StateMatches(
                              /*should_show=*/true, std::nullopt,
                              DefaultTooltip(), /*is_pressed=*/false)));
  control_->SetPressedState(false);
  EXPECT_FALSE(control_->GetIsPressed());
}

TEST_F(WebUIGlicActorTaskIconControlTest,
       GetBubbleAnchorAsyncRunsImmediatelyWhenActorTaskIconElementExists) {
  const ui::ElementContext context =
      ui::ElementContext::CreateFakeContextForTesting(1);
  TestBrowserElements browser_elements(*browser_interface_, context);
  control_->Init();
  control_->SetVisible(true);
  ui::test::TestElement actor_element(kGlicActorTaskIconElementId, context);
  actor_element.Show();

  std::optional<views::BubbleAnchor> anchor;
  control_->GetBubbleAnchorAsync(base::BindLambdaForTesting(
      [&](views::BubbleAnchor result) { anchor = result; }));
  ASSERT_TRUE(anchor);
  EXPECT_EQ(&actor_element, anchor->GetIfElement());
}

TEST_F(WebUIGlicActorTaskIconControlTest,
       GetBubbleAnchorAsyncWaitsForActorTaskIconElement) {
  const ui::ElementContext context =
      ui::ElementContext::CreateFakeContextForTesting(1);
  TestBrowserElements browser_elements(*browser_interface_, context);
  control_->Init();
  control_->SetVisible(true);

  std::optional<views::BubbleAnchor> anchor;
  control_->GetBubbleAnchorAsync(base::BindLambdaForTesting(
      [&](views::BubbleAnchor result) { anchor = result; }));
  EXPECT_FALSE(anchor);

  ui::test::TestElement actor_element(kGlicActorTaskIconElementId, context);
  actor_element.Show();
  ASSERT_TRUE(anchor);
  EXPECT_EQ(&actor_element, anchor->GetIfElement());
}

TEST_F(WebUIGlicActorTaskIconControlTest,
       GetBubbleAnchorAsyncDropsRequestWhileHidden) {
  const ui::ElementContext context =
      ui::ElementContext::CreateFakeContextForTesting(1);
  TestBrowserElements browser_elements(*browser_interface_, context);
  control_->Init();

  // Not visible. The request does not run once the icon shows and its element
  // appears.
  std::optional<views::BubbleAnchor> anchor;
  control_->GetBubbleAnchorAsync(base::BindLambdaForTesting(
      [&](views::BubbleAnchor result) { anchor = result; }));
  control_->SetVisible(true);
  ui::test::TestElement actor_element(kGlicActorTaskIconElementId, context);
  actor_element.Show();
  EXPECT_FALSE(anchor);

  // Visible but not allowed to show. The request does not run even though the
  // element exists, nor once the icon is allowed to show.
  control_->SetCanShow(false);
  control_->GetBubbleAnchorAsync(base::BindLambdaForTesting(
      [&](views::BubbleAnchor result) { anchor = result; }));
  EXPECT_FALSE(anchor);
  control_->SetCanShow(true);
  EXPECT_FALSE(anchor);
}

TEST_F(WebUIGlicActorTaskIconControlTest,
       GetBubbleAnchorAsyncDropsWaitingRequestOnSetCanShowFalse) {
  const ui::ElementContext context =
      ui::ElementContext::CreateFakeContextForTesting(1);
  TestBrowserElements browser_elements(*browser_interface_, context);
  control_->Init();
  control_->SetVisible(true);

  std::optional<views::BubbleAnchor> anchor;
  control_->GetBubbleAnchorAsync(base::BindLambdaForTesting(
      [&](views::BubbleAnchor result) { anchor = result; }));
  control_->SetCanShow(false);
  EXPECT_FALSE(anchor);

  // The request does not run once the element appears.
  control_->SetCanShow(true);
  ui::test::TestElement actor_element(kGlicActorTaskIconElementId, context);
  actor_element.Show();
  EXPECT_FALSE(anchor);
}

TEST_F(WebUIGlicActorTaskIconControlTest,
       GetBubbleAnchorAsyncDropsWaitingRequestWhenActorTaskIconHidden) {
  const ui::ElementContext context =
      ui::ElementContext::CreateFakeContextForTesting(1);
  TestBrowserElements browser_elements(*browser_interface_, context);
  control_->Init();
  control_->SetVisible(true);

  std::optional<views::BubbleAnchor> anchor;
  control_->GetBubbleAnchorAsync(base::BindLambdaForTesting(
      [&](views::BubbleAnchor result) { anchor = result; }));
  control_->SetVisible(false);
  EXPECT_FALSE(anchor);

  // The request does not run once the element appears.
  ui::test::TestElement actor_element(kGlicActorTaskIconElementId, context);
  actor_element.Show();
  EXPECT_FALSE(anchor);
}

TEST_F(WebUIGlicActorTaskIconControlTest,
       GetBubbleAnchorAsyncNewRequestReplacesWaitingRequest) {
  const ui::ElementContext context =
      ui::ElementContext::CreateFakeContextForTesting(1);
  TestBrowserElements browser_elements(*browser_interface_, context);
  control_->Init();
  control_->SetVisible(true);

  std::optional<views::BubbleAnchor> first_anchor;
  control_->GetBubbleAnchorAsync(base::BindLambdaForTesting(
      [&](views::BubbleAnchor result) { first_anchor = result; }));
  std::optional<views::BubbleAnchor> second_anchor;
  control_->GetBubbleAnchorAsync(base::BindLambdaForTesting(
      [&](views::BubbleAnchor result) { second_anchor = result; }));
  EXPECT_FALSE(first_anchor);
  EXPECT_FALSE(second_anchor);

  // Only the latest request runs once the element appears.
  ui::test::TestElement actor_element(kGlicActorTaskIconElementId, context);
  actor_element.Show();
  EXPECT_FALSE(first_anchor);
  ASSERT_TRUE(second_anchor);
  EXPECT_EQ(&actor_element, second_anchor->GetIfElement());
}

TEST_F(WebUIGlicActorTaskIconControlTest,
       OnClickedWithNoActivityManagerIsNoOp) {
  base::UserActionTester user_action_tester;
  control_->Init();
  control_->SetVisible(true);
  control_->OnClicked();
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "Actor.Ui.GlobalTaskIndicator.Default.Click"));
}

TEST_F(WebUIGlicActorTaskIconControlTest, OnClickedBeforeInitIsNoOp) {
  EXPECT_CALL(*delegate_, GetBrowser()).Times(0);
  control_->OnClicked();
}

TEST_F(WebUIGlicActorTaskIconControlTest, OnClickedWhenHiddenIsNoOp) {
  control_->Init();
  EXPECT_CALL(*delegate_, GetBrowser()).Times(0);
  control_->OnClicked();
}

TEST_F(WebUIGlicActorTaskIconControlTest,
       SetIsShowingNudgeTrueWhenHiddenOrWithoutLabel) {
  control_->Init();
  testing::Mock::VerifyAndClearExpectations(delegate_.get());

  // Hidden control ignores SetIsShowingNudge(true) even if a label was staged
  // before hiding while hover-locked.
  control_->SetVisible(true);
  control_->ShowNudgeLabel(u"Needs review");
  control_->SetVisible(false);
  testing::Mock::VerifyAndClearExpectations(delegate_.get());

  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged).Times(0);
  control_->SetIsShowingNudge(true);
  EXPECT_FALSE(control_->GetIsShowingNudge());

  // Visible control with no staged label records the nudge state (matching
  // GlicBaseShim::SetIsShowingNudge()) without pushing a nudge to WebUI.
  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged).Times(1);
  EXPECT_CALL(*delegate_, OnPreferredSizeChanged()).Times(1);
  control_->SetVisible(true);
  testing::Mock::VerifyAndClearExpectations(delegate_.get());

  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged).Times(0);
  control_->SetIsShowingNudge(true);
  EXPECT_TRUE(control_->GetIsShowingNudge());
}

TEST_F(WebUIGlicActorTaskIconControlTest, SetCanShowFalseHidesActorTaskIcon) {
  control_->Init();
  control_->SetVisible(true);
  testing::Mock::VerifyAndClearExpectations(delegate_.get());

  // SetCanShow(false) hides the icon without changing its own visibility.
  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged(StateMatches(
                              /*should_show=*/false, std::nullopt,
                              DefaultTooltip(), /*is_pressed=*/false)));
  EXPECT_CALL(*delegate_, OnPreferredSizeChanged());
  control_->SetCanShow(false);
  EXPECT_FALSE(control_->ShouldShow());
  EXPECT_TRUE(control_->IsVisible());
  testing::Mock::VerifyAndClearExpectations(delegate_.get());

  // Repeating the same value is a no-op.
  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged).Times(0);
  control_->SetCanShow(false);
  testing::Mock::VerifyAndClearExpectations(delegate_.get());

  // SetCanShow(true) restores the icon.
  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged(StateMatches(
                              /*should_show=*/true, std::nullopt,
                              DefaultTooltip(), /*is_pressed=*/false)));
  EXPECT_CALL(*delegate_, OnPreferredSizeChanged());
  control_->SetCanShow(true);
  EXPECT_TRUE(control_->ShouldShow());
  testing::Mock::VerifyAndClearExpectations(delegate_.get());

  // SetCanShow(true) does not show an icon that is not visible itself.
  control_->SetVisible(false);
  control_->SetCanShow(false);
  testing::Mock::VerifyAndClearExpectations(delegate_.get());
  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged(StateMatches(
                              /*should_show=*/false, std::nullopt,
                              DefaultTooltip(), /*is_pressed=*/false)));
  EXPECT_CALL(*delegate_, OnPreferredSizeChanged()).Times(0);
  control_->SetCanShow(true);
  testing::Mock::VerifyAndClearExpectations(delegate_.get());

  // SetVisible() does not change the preferred size while the icon cannot
  // show.
  control_->SetCanShow(false);
  testing::Mock::VerifyAndClearExpectations(delegate_.get());
  EXPECT_CALL(*delegate_, OnPreferredSizeChanged()).Times(0);
  control_->SetVisible(true);
  EXPECT_FALSE(control_->ShouldShow());
}

class WebUIGlicActorTaskIconControlActivityHubTest
    : public WebUIGlicActorTaskIconControlTest {
 public:
  explicit WebUIGlicActorTaskIconControlActivityHubTest(
      const std::vector<base::test::FeatureRef>& enabled_features =
          {features::kGlicActivityHub, features::kRoundedIcons},
      const std::vector<base::test::FeatureRef>& disabled_features = {})
      : WebUIGlicActorTaskIconControlTest(enabled_features, disabled_features) {
  }

 protected:
  const GlicActorTaskIconState& last_state() const { return *last_state_; }

  std::string LastIconName() const {
    return IconNameForHandle(last_state().icon);
  }

  void InitAndRecordState() {
    ON_CALL(*delegate_, OnGlicActorTaskIconStateChanged)
        .WillByDefault(
            [this](toolbar_ui_api::mojom::GlicActorTaskIconStatePtr state) {
              last_state_ = std::move(state);
            });
    control_->Init();
  }

 private:
  toolbar_ui_api::mojom::GlicActorTaskIconStatePtr last_state_;
};

TEST_F(WebUIGlicActorTaskIconControlActivityHubTest,
       UpdateSplitButtonUiBeforeInitRegistersUpdatedIcon) {
  FakeGlicSplitButtonDelegate split_button_delegate(*control_);
  glic::GlicSplitButtonUiState state;
  state.secondary_action =
      glic::GlicSplitButtonUiState::SecondaryAction::kChevron;

  EXPECT_CALL(*delegate_, OnGlicActorTaskIconStateChanged).Times(0);
  control_->UpdateSplitButtonUi(state, split_button_delegate);
  testing::Mock::VerifyAndClearExpectations(delegate_.get());

  InitAndRecordState();
  EXPECT_TRUE(last_state().should_show);
  EXPECT_EQ("webui-toolbar:keyboard_arrow_down", LastIconName());
  EXPECT_EQ(HubTooltip(), last_state().tooltip);
}

TEST_F(WebUIGlicActorTaskIconControlActivityHubTest,
       UpdateSplitButtonUiSetsIconLabelAndTooltip) {
  InitAndRecordState();
  FakeGlicSplitButtonDelegate split_button_delegate(*control_);
  EXPECT_FALSE(last_state().should_show);
  EXPECT_EQ("webui-toolbar:cursor_spark", LastIconName());
  EXPECT_EQ(HubTooltip(), last_state().tooltip);

  // A chevron shows the icon without a label.
  glic::GlicSplitButtonUiState state;
  state.secondary_action =
      glic::GlicSplitButtonUiState::SecondaryAction::kChevron;
  control_->UpdateSplitButtonUi(state, split_button_delegate);
  EXPECT_TRUE(last_state().should_show);
  EXPECT_EQ("webui-toolbar:keyboard_arrow_down", LastIconName());
  EXPECT_EQ(std::nullopt, last_state().nudge_label);
  EXPECT_EQ(HubTooltip(), last_state().tooltip);

  // A text alert shows its icon with the label as nudge and tooltip.
  state.secondary_action = glic::GlicSplitButtonUiState::SecondaryAction::kText;
  state.secondary_icon =
      glic::GlicSplitButtonUiState::SecondaryIcon::kCursorSpark;
  state.secondary_label = u"Check task";
  control_->UpdateSplitButtonUi(state, split_button_delegate);
  EXPECT_EQ("webui-toolbar:cursor_spark", LastIconName());
  EXPECT_EQ("Check task", last_state().nudge_label);
  EXPECT_EQ("Check task", last_state().tooltip);

  // Another text alert replaces the icon and the label of the showing nudge.
  state.secondary_icon =
      glic::GlicSplitButtonUiState::SecondaryIcon::kTaskSpark;
  state.secondary_label = u"Task complete";
  control_->UpdateSplitButtonUi(state, split_button_delegate);
  EXPECT_EQ("webui-toolbar:task_spark", LastIconName());
  EXPECT_EQ("Task complete", last_state().nudge_label);

  state.secondary_icon =
      glic::GlicSplitButtonUiState::SecondaryIcon::kChatSpark;
  state.secondary_label = u"Response ready";
  control_->UpdateSplitButtonUi(state, split_button_delegate);
  EXPECT_EQ("webui-toolbar:chat_spark", LastIconName());
  EXPECT_EQ("Response ready", last_state().nudge_label);

  // Going back to a chevron hides the nudge.
  state = glic::GlicSplitButtonUiState();
  state.secondary_action =
      glic::GlicSplitButtonUiState::SecondaryAction::kChevron;
  control_->UpdateSplitButtonUi(state, split_button_delegate);
  EXPECT_TRUE(last_state().should_show);
  EXPECT_EQ("webui-toolbar:keyboard_arrow_down", LastIconName());
  EXPECT_EQ(std::nullopt, last_state().nudge_label);
  EXPECT_EQ(HubTooltip(), last_state().tooltip);

  // No secondary action hides the icon.
  state.secondary_action = glic::GlicSplitButtonUiState::SecondaryAction::kNone;
  control_->UpdateSplitButtonUi(state, split_button_delegate);
  EXPECT_FALSE(last_state().should_show);
}

class WebUIGlicActorTaskIconControlActivityHubLegacyIconsTest
    : public WebUIGlicActorTaskIconControlActivityHubTest {
 public:
  WebUIGlicActorTaskIconControlActivityHubLegacyIconsTest()
      : WebUIGlicActorTaskIconControlActivityHubTest(
            {features::kGlicActivityHub},
            {features::kRoundedIcons}) {}
};

TEST_F(WebUIGlicActorTaskIconControlActivityHubLegacyIconsTest,
       TaskSparkUsesOldIconWhenRoundedIconsDisabled) {
  InitAndRecordState();
  FakeGlicSplitButtonDelegate split_button_delegate(*control_);

  glic::GlicSplitButtonUiState state;
  state.secondary_action = glic::GlicSplitButtonUiState::SecondaryAction::kText;
  state.secondary_icon =
      glic::GlicSplitButtonUiState::SecondaryIcon::kTaskSpark;
  state.secondary_label = u"Task complete";
  control_->UpdateSplitButtonUi(state, split_button_delegate);
  EXPECT_EQ("webui-toolbar:task_spark_old", LastIconName());
  EXPECT_EQ("Task complete", last_state().nudge_label);
}
