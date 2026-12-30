// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/page_action/page_action_view.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/page_action/page_action_controller.h"
#include "chrome/browser/ui/page_action/page_action_model.h"
#include "chrome/browser/ui/page_action/page_action_triggers.h"
#include "chrome/browser/ui/page_action/test_support/fake_tab_interface.h"
#include "chrome/browser/ui/page_action/test_support/mock_page_action_model.h"
#include "chrome/browser/ui/page_action/test_support/test_page_action_properties_provider.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/location_bar/icon_label_bubble_view.h"
#include "chrome/browser/ui/views/page_action/page_action_view_params.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/browser/web_contents.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/actions/actions.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/interaction_test_util.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/ui_base_features.h"
#include "ui/compositor/layer.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/test/test_event.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/actions/action_view_controller.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/widget_fade_animator.h"
#include "ui/views/background.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/interaction/interaction_test_util_views.h"
#include "ui/views/layout/flex_layout.h"
#include "ui/views/test/ax_event_counter.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_tracker.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"

namespace page_actions {
namespace {

using ::testing::Return;
using ::testing::ReturnRef;
using ::ui::EventType;

constexpr int kDefaultIconSize = 16;
const std::u16string kTestText = u"Test text";

static constexpr actions::ActionId kTestPageActionId = 0;
static const PageActionPropertiesMap kTestProperties = PageActionPropertiesMap{
    {
        kTestPageActionId,
        PageActionProperties{
            .histogram_name = "Test",
        },
    },
};

class MockIconLabelViewDelegate : public IconLabelBubbleView::Delegate {
 public:
  MOCK_METHOD(SkColor,
              GetIconLabelBubbleSurroundingForegroundColor,
              (),
              (const, override));
  MOCK_METHOD(SkColor,
              GetIconLabelBubbleBackgroundColor,
              (),
              (const, override));
};

class AlwaysActiveTabInterface : public FakeTabInterface {
 public:
  explicit AlwaysActiveTabInterface(TestingProfile* profile = nullptr)
      : FakeTabInterface(profile) {}

  ~AlwaysActiveTabInterface() override = default;
  bool IsActivated() const override { return true; }
};

// Test class that includes a real controller and model. Prefer to use simpler
// PageActionViewTest where possible.
class PageActionViewWithControllerTest : public ChromeViewsTestBase {
 public:
  PageActionViewWithControllerTest() = default;

  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    // Use any arbitrary vector icon.
    auto image = ui::ImageModel::FromVectorIcon(
        features::IsRoundedIconsEnabled() ? vector_icons::kArrowBackIcon
                                          : vector_icons::kBackArrowOldIcon,
        ui::kColorSysPrimary, kDefaultIconSize);
    action_item_ = actions::ActionManager::Get().AddAction(
        actions::ActionItem::Builder()
            .SetActionId(kTestPageActionId)
            .SetImage(image)
            .Build());
    widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    widget_->SetBounds(gfx::Rect(0, 0, 800, 600));
    widget_->Show();

    test_page_action_view_ =
        widget_->SetContentsView(std::make_unique<PageActionView>(
            action_item_,
            PageActionViewParams{
                .icon_size = kDefaultIconSize,
                .icon_label_bubble_delegate = &icon_label_view_delegate_,
            },
            PageActionIconType::kLensOverlay, ui::ElementIdentifier()));

    pinned_actions_model_ =
        std::make_unique<PinnedToolbarActionsModel>(&profile_);
  }

  void TearDown() override {
    test_page_action_view_ = nullptr;
    widget_.reset();
    ChromeViewsTestBase::TearDown();
    action_item_ = nullptr;
    actions::ActionManager::Get().ResetActions();
    pinned_actions_model_.reset();
  }

  std::unique_ptr<PageActionController> NewPageActionController(
      tabs::TabInterface& tab) const {
    return std::make_unique<PageActionControllerImpl>(
        tab,
        std::vector<actions::ActionId>{action_item_->GetActionId().value()},
        TestPageActionPropertiesProvider(kTestProperties),
        pinned_actions_model_.get());
  }

  PageActionView* page_action_view() { return test_page_action_view_.get(); }
  actions::ActionItem* action_item() { return action_item_; }

 protected:
  TestingProfile profile_;

 private:
  std::unique_ptr<views::Widget> widget_;
  raw_ptr<PageActionView> test_page_action_view_;
  raw_ptr<actions::ActionItem> action_item_;

  testing::NiceMock<MockIconLabelViewDelegate> icon_label_view_delegate_;

  std::unique_ptr<PinnedToolbarActionsModel> pinned_actions_model_;

  // Must exist in order to create PageActionView during the test.
  views::LayoutProvider layout_provider_;
};

// Base test class for PageActionView.  Uses a mock PageActionModel.
class PageActionViewTest : public ChromeViewsTestBase {
 public:
  PageActionViewTest() = default;

  void SetUp() override {
    ChromeViewsTestBase::SetUp();

    action_item_ =
        actions::ActionItem::Builder().SetActionId(kTestPageActionId).Build();

    // Host the view in a Widget so it can handle things like mouse input.
    widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    widget_->SetBounds(gfx::Rect(0, 0, 800, 600));
    widget_->Show();

    page_action_view_ =
        widget_->SetContentsView(std::make_unique<PageActionView>(
            action_item_.get(),
            PageActionViewParams{
                .icon_size = view_icon_size_,
                .icon_label_bubble_delegate = &icon_label_view_delegate_},
            PageActionIconType::kLensOverlay, ui::ElementIdentifier()));

    page_action_view_->GetSlideAnimationForTesting().SetSlideDuration(
        base::Seconds(0));

    ON_CALL(mock_model_, GetVisible()).WillByDefault(Return(false));
    ON_CALL(mock_model_, ShouldShowSuggestionChip())
        .WillByDefault(Return(false));
    ON_CALL(mock_model_, GetShouldAnimateChipIn()).WillByDefault(Return(false));
    ON_CALL(mock_model_, GetShouldAnimateChipOut())
        .WillByDefault(Return(false));
    ON_CALL(mock_model_, GetText()).WillByDefault(ReturnRef(mock_string_));
    ON_CALL(mock_model_, GetAccessibleName())
        .WillByDefault(ReturnRef(mock_string_));
    ON_CALL(mock_model_, GetTooltipText())
        .WillByDefault(ReturnRef(mock_string_));
    ON_CALL(mock_model_, GetImage()).WillByDefault(ReturnRef(mock_image_));

    page_action_view_->SetModel(model());
  }

  void TearDown() override {
    page_action_view_ = nullptr;
    widget_.reset();
    ChromeViewsTestBase::TearDown();
  }

  PageActionView* page_action_view() { return page_action_view_.get(); }
  MockPageActionModel* model() { return &mock_model_; }
  actions::ActionItem* action_item() { return action_item_.get(); }
  int view_icon_size() const { return view_icon_size_; }
  views::Widget* widget() { return widget_.get(); }

  void DestroyPageActionView() {
    page_action_view_ = nullptr;
    widget_->SetContentsView(std::make_unique<views::View>());
  }

  AnchoredMessageBubbleView* ShowTestAnchoredMessage() {
    EXPECT_CALL(mock_model_, GetVisible()).WillRepeatedly(Return(true));
    EXPECT_CALL(mock_model_, ShouldShowAnchoredMessage())
        .WillRepeatedly(Return(true));
    EXPECT_CALL(mock_model_, GetAnchoredMessageText())
        .WillRepeatedly(ReturnRef(mock_string_));
    EXPECT_CALL(mock_model_, GetAnchoredMessageIcon())
        .WillRepeatedly(ReturnRef(no_anchored_message_icon_));
    EXPECT_CALL(mock_model_, GetAnchoredMessageExpandableContent())
        .WillRepeatedly(ReturnRef(no_expandable_content_));
    EXPECT_CALL(mock_model_, GetAnchoredMessageActionIconType())
        .WillRepeatedly(Return(AnchoredMessageActionIconType::kNone));
    page_action_view_->OnPageActionModelChanged(mock_model_);
    return page_action_view_->GetAnchoredMessageForTesting();
  }

 protected:
  testing::NiceMock<MockIconLabelViewDelegate> icon_label_view_delegate_;

 private:
  std::unique_ptr<actions::ActionItem> action_item_;

  std::unique_ptr<views::Widget> widget_;

  // Owned by widget_.
  raw_ptr<PageActionView> page_action_view_;

  // Must exist in order to create PageActionView during the test.
  views::LayoutProvider layout_provider_;

  // Mock model and associated placeholder data.
  testing::NiceMock<MockPageActionModel> mock_model_;
  const ui::ImageModel mock_image_ = ui::ImageModel::FromVectorIcon(
      features::IsRoundedIconsEnabled() ? vector_icons::kArrowBackIcon
                                        : vector_icons::kBackArrowOldIcon,
      ui::kColorSysPrimary,
      kDefaultIconSize);
  std::u16string mock_string_ = kTestText;
  std::optional<ui::ImageModel> no_anchored_message_icon_;
  std::optional<AnchoredMessageExpandableContent> no_expandable_content_;

  const int view_icon_size_ = kDefaultIconSize;
};

TEST_F(PageActionViewTest, ViewHasCorrectElementIdentifier) {
  const ui::ElementIdentifier kCustomIdentifier =
      ui::ElementIdentifier::FromName("PageActionViewTestIdentifier");

  auto view_with_id = std::make_unique<PageActionView>(
      action_item(),
      PageActionViewParams{
          .icon_size = view_icon_size(),
          .icon_label_bubble_delegate = &icon_label_view_delegate_},
      PageActionIconType::kLensOverlay, kCustomIdentifier);

  EXPECT_EQ(view_with_id->GetProperty(views::kElementIdentifierKey),
            kCustomIdentifier);
}

// Tests that calling Show/Hide on an inactive controller will not affect the
// view.
TEST_F(PageActionViewWithControllerTest, ViewIgnoresInactiveController) {
  // Use always-active tabs to ensure consistent visibility updates.
  AlwaysActiveTabInterface tab_a;
  AlwaysActiveTabInterface tab_b;
  auto controller_a = NewPageActionController(tab_a);
  auto controller_b = NewPageActionController(tab_b);
  actions::ActionItem* item = action_item();
  item->SetEnabled(true);
  item->SetVisible(true);
  PageActionView* view = page_action_view();
  view->OnNewActiveController(controller_a.get());

  controller_a->Show(0);
  EXPECT_TRUE(view->GetVisible());

  controller_b->Hide(0);
  EXPECT_TRUE(view->GetVisible());

  controller_a->Hide(0);
  EXPECT_FALSE(view->GetVisible());

  controller_b->Show(0);
  EXPECT_FALSE(view->GetVisible());

  // Updating the active controller should apply the new model's state.
  view->OnNewActiveController(controller_b.get());
  EXPECT_TRUE(view->GetVisible());
}

// Tests that the PageActionView should never display when it doesn't have an
// active PageActionController.
TEST_F(PageActionViewWithControllerTest, NoActiveController) {
  actions::ActionItem* item = action_item();
  item->SetEnabled(true);
  item->SetVisible(true);
  PageActionView* view = page_action_view();
  EXPECT_FALSE(view->GetVisible());

  // Use an always-active tab to ensure consistent visibility updates.
  AlwaysActiveTabInterface tab(&profile_);
  auto controller = NewPageActionController(tab);
  view->OnNewActiveController(controller.get());
  controller->Show(0);
  EXPECT_TRUE(view->GetVisible());

  view->OnNewActiveController(nullptr);
  EXPECT_FALSE(view->GetVisible());
}

TEST_F(PageActionViewWithControllerTest,
       AnchoredMessagePersistsOnSameActiveController) {
  AlwaysActiveTabInterface tab_a;
  AlwaysActiveTabInterface tab_b;
  auto controller_a = NewPageActionController(tab_a);
  auto controller_b = NewPageActionController(tab_b);

  actions::ActionItem* item = action_item();
  item->SetEnabled(true);
  item->SetVisible(true);
  item->SetText(kTestText);

  PageActionView* view = page_action_view();
  view->OnNewActiveController(controller_a.get());
  controller_a->Show(kTestPageActionId);
  controller_a->SetAnchoredMessageText(kTestPageActionId, kTestText);
  controller_a->ShowAnchoredMessage(kTestPageActionId, {});

  AnchoredMessageBubbleView* bubble = view->GetAnchoredMessageForTesting();
  ASSERT_TRUE(bubble);
  EXPECT_TRUE(view->IsAnchoredMessageVisible());

  view->OnNewActiveController(controller_a.get());
  EXPECT_TRUE(view->IsAnchoredMessageVisible());
  ASSERT_EQ(view->GetAnchoredMessageForTesting(), bubble);

  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble->GetWidget());
  view->OnNewActiveController(controller_b.get());
  EXPECT_FALSE(view->GetAnchoredMessageForTesting());
  destroyed_waiter.Wait();
}

// Verifies that if an animation ends after the active controller has
// been reset to nullptr, the deferred task does not crash.
TEST_F(PageActionViewWithControllerTest,
       AnimationEndedAfterControllerResetDoesNotCrash) {
  AlwaysActiveTabInterface tab(&profile_);
  auto controller = NewPageActionController(tab);

  actions::ActionItem* item = action_item();
  item->SetEnabled(true);
  item->SetVisible(true);
  item->SetText(kTestText);

  PageActionView* view = page_action_view();
  view->OnNewActiveController(controller.get());
  controller->Show(kTestPageActionId);
  controller->ShowSuggestionChip(kTestPageActionId, {.should_animate = false});
  EXPECT_TRUE(view->GetVisible());
  EXPECT_TRUE(view->IsChipVisible());

  view->OnNewActiveController(nullptr);
  EXPECT_FALSE(view->GetVisible());

  view->AnimationEnded(nullptr);

  // Post a callback to the same sequence.
  base::test::TestFuture<void> future;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, future.GetCallback());
  EXPECT_TRUE(future.Wait());
}

TEST_F(PageActionViewWithControllerTest,
       HiddenAnchoredMessageClosesOnControllerChange) {
  gfx::ScopedAnimationDurationScaleMode non_zero(
      gfx::ScopedAnimationDurationScaleMode::NON_ZERO_DURATION);

  FakeTabInterface tab(&profile_);
  tab.Activate();
  auto controller = NewPageActionController(tab);

  actions::ActionItem* item = action_item();
  item->SetEnabled(true);
  item->SetVisible(true);
  item->SetText(kTestText);

  PageActionView* view = page_action_view();
  view->OnNewActiveController(controller.get());
  controller->Show(kTestPageActionId);
  controller->SetAnchoredMessageText(kTestPageActionId, kTestText);
  controller->ShowAnchoredMessage(kTestPageActionId, {});

  AnchoredMessageBubbleView* bubble = view->GetAnchoredMessageForTesting();
  ASSERT_TRUE(bubble);
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble->GetWidget());

  // Simulates the tab being deactivated while the message should still show.
  tab.Deactivate();
  EXPECT_FALSE(view->IsAnchoredMessageVisible());
  EXPECT_EQ(view->GetAnchoredMessageForTesting(), bubble);

  view->OnNewActiveController(nullptr);
  EXPECT_FALSE(view->GetAnchoredMessageForTesting());
  destroyed_waiter.Wait();
}

TEST_F(PageActionViewTest, Visibility) {
  // Ensure view defaults to invisible.
  EXPECT_FALSE(page_action_view()->GetVisible());

  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));
  page_action_view()->OnPageActionModelChanged(*model());
  EXPECT_TRUE(page_action_view()->GetVisible());

  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(false));
  page_action_view()->OnPageActionModelChanged(*model());
  EXPECT_FALSE(page_action_view()->GetVisible());
}

TEST_F(PageActionViewTest, LabelVisibility) {
  // Ensure view defaults to invisible.
  EXPECT_FALSE(page_action_view()->GetVisible());

  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), ShouldShowSuggestionChip())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), GetText()).WillRepeatedly(ReturnRef(kTestText));
  page_action_view()->OnPageActionModelChanged(*model());
  EXPECT_TRUE(page_action_view()->GetVisible());
  EXPECT_TRUE(page_action_view()->IsChipVisible());

  EXPECT_CALL(*model(), ShouldShowSuggestionChip())
      .WillRepeatedly(Return(false));
  page_action_view()->OnPageActionModelChanged(*model());
  EXPECT_TRUE(page_action_view()->GetVisible());
  EXPECT_FALSE(page_action_view()->IsChipVisible());
}

TEST_F(PageActionViewTest, ChipStateUpdatesBackgroundColor) {
  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), ShouldShowSuggestionChip())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), GetText()).WillRepeatedly(ReturnRef(kTestText));
  page_action_view()->OnPageActionModelChanged(*model());

  ASSERT_NE(page_action_view()->GetBackground(), nullptr);
  EXPECT_EQ(page_action_view()->GetBackground()->color(),
            page_action_view()->GetColorProvider()->GetColor(
                kColorOmniboxIconBackgroundTonal));

  EXPECT_CALL(*model(), ShouldShowSuggestionChip())
      .WillRepeatedly(Return(false));
  page_action_view()->OnPageActionModelChanged(*model());

  EXPECT_EQ(page_action_view()->GetBackground(), nullptr);
}

TEST_F(PageActionViewTest, ChipStateUpdatesForegroundColor) {
  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), ShouldShowSuggestionChip())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), GetText()).WillRepeatedly(ReturnRef(kTestText));
  page_action_view()->OnPageActionModelChanged(*model());

  ASSERT_TRUE(page_action_view()->GetVisible());
  ASSERT_TRUE(page_action_view()->IsChipVisible());

  const SkColor expected_color =
      page_action_view()->GetColorProvider()->GetColor(
          kColorOmniboxIconForegroundTonal);
  EXPECT_EQ(page_action_view()->GetCurrentTextColor(), expected_color);
}

// `SetEnabled(false)` paints the same visual state as an inactive Mac window.
TEST_F(PageActionViewTest, ChipProvidesInactiveColors) {
  const auto icon_image = ui::ImageModel::FromVectorIcon(
      vector_icons::kBackArrowOldIcon, ui::kColorSysPrimary, view_icon_size());
  EXPECT_CALL(*model(), GetImage()).WillRepeatedly(ReturnRef(icon_image));
  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), ShouldShowSuggestionChip())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), GetText()).WillRepeatedly(ReturnRef(kTestText));
  page_action_view()->OnPageActionModelChanged(*model());
  ASSERT_TRUE(page_action_view()->IsChipVisible());

  EXPECT_EQ(page_action_view()->GetImageModel(views::Button::STATE_DISABLED),
            ui::ImageModel::FromVectorIcon(
                vector_icons::kBackArrowOldIcon,
                kColorOmniboxIconForegroundTonalInactive, view_icon_size()));
  page_action_view()->SetEnabled(false);
  EXPECT_EQ(page_action_view()->GetCurrentTextColor(),
            page_action_view()->GetColorProvider()->GetColor(
                kColorOmniboxIconForegroundTonalInactive));
}

// `SetEnabled(false)` paints the same visual state as an inactive Mac window.
TEST_F(PageActionViewTest, IconProvidesInactiveColors) {
  const auto icon_image = ui::ImageModel::FromVectorIcon(
      vector_icons::kBackArrowOldIcon, ui::kColorSysPrimary, view_icon_size());
  EXPECT_CALL(*model(), GetImage()).WillRepeatedly(ReturnRef(icon_image));
  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), ShouldShowSuggestionChip())
      .WillRepeatedly(Return(false));
  page_action_view()->OnPageActionModelChanged(*model());
  ASSERT_FALSE(page_action_view()->IsChipVisible());

  EXPECT_EQ(page_action_view()->GetImageModel(views::Button::STATE_DISABLED),
            ui::ImageModel::FromVectorIcon(vector_icons::kBackArrowOldIcon,
                                           kColorOmniboxActionIconInactive,
                                           view_icon_size()));
  page_action_view()->SetEnabled(false);
  EXPECT_EQ(page_action_view()->GetCurrentTextColor(),
            page_action_view()->GetColorProvider()->GetColor(
                kColorOmniboxActionIconInactive));
}

TEST_F(PageActionViewTest, NonVectorIconProvidesDisabledImage) {
  const auto icon_image =
      ui::ImageModel::FromImageSkia(gfx::test::CreateImageSkia(16));
  EXPECT_CALL(*model(), GetImage()).WillRepeatedly(ReturnRef(icon_image));
  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));
  page_action_view()->OnPageActionModelChanged(*model());

  const std::optional<ui::ImageModel> disabled_image =
      page_action_view()->GetImageModel(views::Button::STATE_DISABLED);
  ASSERT_TRUE(disabled_image.has_value() && disabled_image->IsImage());
  EXPECT_LT(SkColorGetA(disabled_image->GetImage().AsBitmap().getColor(0, 0)),
            SK_AlphaOPAQUE);
}

TEST_F(PageActionViewTest, SuggestionText) {
  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), GetText()).WillRepeatedly(ReturnRef(kTestText));
  page_action_view()->OnPageActionModelChanged(*model());
  EXPECT_EQ(page_action_view()->GetText(), kTestText);
}

TEST_F(PageActionViewTest, TooltipText) {
  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), GetTooltipText()).WillRepeatedly(ReturnRef(kTestText));
  page_action_view()->OnPageActionModelChanged(*model());
  EXPECT_EQ(page_action_view()->GetTooltipText(), kTestText);
}

TEST_F(PageActionViewTest, TooltipTextWithAnchoredMessage) {
  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), GetTooltipText()).WillRepeatedly(ReturnRef(kTestText));
  page_action_view()->OnPageActionModelChanged(*model());
  EXPECT_EQ(page_action_view()->GetTooltipText(), kTestText);

  std::u16string anchored_text = u"Test Anchored Message";
  std::optional<ui::ImageModel> icon = std::nullopt;
  std::optional<AnchoredMessageExpandableContent> content = std::nullopt;
  EXPECT_CALL(*model(), ShouldShowAnchoredMessage())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), GetAnchoredMessageText())
      .WillRepeatedly(ReturnRef(anchored_text));
  EXPECT_CALL(*model(), GetAnchoredMessageIcon())
      .WillRepeatedly(ReturnRef(icon));
  EXPECT_CALL(*model(), GetAnchoredMessageExpandableContent())
      .WillRepeatedly(ReturnRef(content));
  EXPECT_CALL(*model(), GetAnchoredMessageActionIconType())
      .WillRepeatedly(Return(AnchoredMessageActionIconType::kNone));

  page_action_view()->OnPageActionModelChanged(*model());
  EXPECT_TRUE(page_action_view()->IsAnchoredMessageVisible());
  EXPECT_EQ(page_action_view()->GetTooltipText(),
            l10n_util::GetStringFUTF16(IDS_PAGE_ACTION_ANCHORED_MESSAGE_SHOWING,
                                       kTestText));

  EXPECT_CALL(*model(), ShouldShowAnchoredMessage())
      .WillRepeatedly(Return(false));
  page_action_view()->OnPageActionModelChanged(*model());
  EXPECT_FALSE(page_action_view()->IsAnchoredMessageVisible());
  EXPECT_EQ(page_action_view()->GetTooltipText(), kTestText);
}

TEST_F(PageActionViewTest, Highlight) {
  auto scoped_mode = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);

  views::InkDropHost* const ink_drop =
      views::InkDrop::Get(page_action_view()->ink_drop_view());

  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), GetActionActive()).WillRepeatedly(Return(true));
  page_action_view()->OnPageActionModelChanged(*model());
  EXPECT_TRUE(ink_drop->GetHighlighted());

  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), GetActionActive()).WillRepeatedly(Return(true));
  page_action_view()->OnPageActionModelChanged(*model());
  EXPECT_TRUE(ink_drop->GetHighlighted());

  EXPECT_CALL(*model(), GetActionActive()).WillRepeatedly(Return(false));
  page_action_view()->OnPageActionModelChanged(*model());
  EXPECT_FALSE(ink_drop->GetHighlighted());
}

TEST_F(PageActionViewTest, AnchoredMessageUpdatesBackground) {
  auto scoped_mode = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);

  views::InkDropHost* const ink_drop =
      views::InkDrop::Get(page_action_view()->ink_drop_view());

  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), ShouldShowSuggestionChip())
      .WillRepeatedly(Return(false));
  EXPECT_CALL(*model(), ShouldShowAnchoredMessage())
      .WillRepeatedly(Return(true));
  std::u16string test_message = u"Message";
  EXPECT_CALL(*model(), GetAnchoredMessageText())
      .WillRepeatedly(ReturnRef(test_message));

  std::optional<ui::ImageModel> mock_icon;
  EXPECT_CALL(*model(), GetAnchoredMessageIcon())
      .WillRepeatedly(ReturnRef(mock_icon));

  std::optional<AnchoredMessageExpandableContent> mock_content;
  EXPECT_CALL(*model(), GetAnchoredMessageExpandableContent())
      .WillRepeatedly(ReturnRef(mock_content));

  EXPECT_CALL(*model(), GetAnchoredMessageActionIconType())
      .WillRepeatedly(Return(AnchoredMessageActionIconType::kNone));

  page_action_view()->OnPageActionModelChanged(*model());

  ASSERT_TRUE(page_action_view()->IsAnchoredMessageVisible());
  ASSERT_NE(page_action_view()->GetBackground(), nullptr);
  EXPECT_EQ(page_action_view()->GetBackground()->color().ResolveToSkColor(
                page_action_view()->GetColorProvider()),
            page_action_view()->GetColorProvider()->GetColor(
                kColorOmniboxIconBackgroundTonal));
  EXPECT_EQ(page_action_view()->GetForegroundColorForTesting(),
            page_action_view()->GetColorProvider()->GetColor(
                kColorOmniboxIconForegroundTonal));
  EXPECT_FALSE(ink_drop->GetHighlighted());

  // Close the anchored message.
  page_action_view()->GetAnchoredMessageForTesting()->GetWidget()->Close();

  ASSERT_FALSE(page_action_view()->IsAnchoredMessageVisible());
  EXPECT_EQ(page_action_view()->GetBackground(), nullptr);
  EXPECT_NE(page_action_view()->GetForegroundColorForTesting(),
            page_action_view()->GetColorProvider()->GetColor(
                kColorOmniboxIconForegroundTonal));
  EXPECT_FALSE(ink_drop->GetHighlighted());
}

// Regression test to ensure proper clean up when the view is destroyed while
// highlighted.
TEST_F(PageActionViewTest, HandleDestructionWhileHighlighted) {
  auto scoped_mode = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);

  views::InkDropHost* const ink_drop =
      views::InkDrop::Get(page_action_view()->ink_drop_view());

  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), GetActionActive()).WillRepeatedly(Return(true));
  page_action_view()->OnPageActionModelChanged(*model());
  EXPECT_TRUE(ink_drop->GetHighlighted());
}

// Test that OnThemeChanged updates the icon image correctly.
TEST_F(PageActionViewTest, OnThemeChangedUpdatesIconImage) {
  // If the default size is the intended icon size, this test is useless.
  const int kOriginalIconSize = view_icon_size() + 1;
  auto icon_image = ui::ImageModel::FromVectorIcon(
      features::IsRoundedIconsEnabled() ? vector_icons::kArrowBackIcon
                                        : vector_icons::kBackArrowOldIcon,
      ui::kColorSysPrimary, kOriginalIconSize);
  EXPECT_CALL(*model(), GetImage()).WillRepeatedly(ReturnRef(icon_image));

  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));
  page_action_view()->OnPageActionModelChanged(*model());
  EXPECT_EQ(page_action_view()
                ->GetImageModel(views::Button::STATE_NORMAL)
                ->Size()
                .width(),
            view_icon_size());

  // Icon maintains required size on theme change.
  page_action_view()->OnThemeChanged();
  EXPECT_EQ(page_action_view()
                ->GetImageModel(views::Button::STATE_NORMAL)
                ->Size()
                .width(),
            view_icon_size());
}

// Test that UpdateIconImage() correctly handles ImageModels created without a
// vector icon
TEST_F(PageActionViewTest, UpdateIconImageHandlesDifferentImageTypes) {
  // Set up for a non vector icon.
  SkBitmap bitmap;
  bitmap.allocN32Pixels(kDefaultIconSize, kDefaultIconSize);
  const ui::ImageModel bitmap_image =
      ui::ImageModel::FromImage(gfx::Image::CreateFrom1xBitmap(bitmap));
  EXPECT_CALL(*model(), GetImage()).WillRepeatedly(ReturnRef(bitmap_image));

  // Trigger the icon update.
  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));
  page_action_view()->OnPageActionModelChanged(*model());

  // Check that the image model in the PageActionView is correctly set and is
  // not a vector icon.
  EXPECT_FALSE(page_action_view()
                   ->GetImageModel(views::Button::STATE_NORMAL)
                   ->IsEmpty());
  EXPECT_FALSE(page_action_view()
                   ->GetImageModel(views::Button::STATE_NORMAL)
                   ->IsVectorIcon());
}

// Test that the corner radii are consistent for chips, regardless of whether
// the icon is a vector or bitmap.
TEST_F(PageActionViewTest, ChipCornerRadiiConsistentForVectorAndBitmapIcons) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(kDefaultIconSize, kDefaultIconSize);
  const ui::ImageModel bitmap_image =
      ui::ImageModel::FromImage(gfx::Image::CreateFrom1xBitmap(bitmap));

  const ui::ImageModel vector_image = ui::ImageModel::FromVectorIcon(
      features::IsRoundedIconsEnabled() ? vector_icons::kArrowBackIcon
                                        : vector_icons::kBackArrowOldIcon,
      ui::kColorSysPrimary, kDefaultIconSize);

  EXPECT_CALL(*model(), ShouldShowSuggestionChip())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));

  EXPECT_CALL(*model(), GetImage()).WillRepeatedly(ReturnRef(bitmap_image));
  page_action_view()->OnPageActionModelChanged(*model());
  gfx::RoundedCornersF bitmap_radii = page_action_view()->GetCornerRadii();
  EXPECT_FALSE(bitmap_radii.IsEmpty());

  EXPECT_CALL(*model(), GetImage()).WillRepeatedly(ReturnRef(vector_image));
  page_action_view()->OnPageActionModelChanged(*model());
  gfx::RoundedCornersF vector_radii = page_action_view()->GetCornerRadii();
  EXPECT_FALSE(vector_radii.IsEmpty());

  EXPECT_EQ(bitmap_radii, vector_radii);
}

// TODO(crbug.com/411078148): Re-enable on Mac.
#if BUILDFLAG(IS_MAC)
#define MAYBE_ChipAnnouncements DISABLED_ChipAnnouncements
#else
#define MAYBE_ChipAnnouncements ChipAnnouncements
#endif
TEST_F(PageActionViewTest, MAYBE_ChipAnnouncements) {
  views::test::AXEventCounter counter(views::AXUpdateNotifier::Get());
  ASSERT_EQ(0, counter.GetCount(ax::mojom::Event::kAlert));

  // Initialize the page action so that the chip is showing, but announcements
  // are disabled.
  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), ShouldShowSuggestionChip())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), GetShouldAnnounceChip()).WillRepeatedly(Return(false));
  page_action_view()->OnPageActionModelChanged(*model());
  EXPECT_EQ(0, counter.GetCount(ax::mojom::Event::kAlert));

  // Enabling the announcements now shouldn't trigger anything, since the chip
  // is already showing.
  EXPECT_CALL(*model(), GetShouldAnnounceChip()).WillRepeatedly(Return(true));
  page_action_view()->OnPageActionModelChanged(*model());
  EXPECT_EQ(0, counter.GetCount(ax::mojom::Event::kAlert));

  // Hide the suggestion chip, then re-show it. This should trigger an
  // announcement.
  EXPECT_CALL(*model(), ShouldShowSuggestionChip())
      .WillRepeatedly(Return(false));
  page_action_view()->OnPageActionModelChanged(*model());
  EXPECT_EQ(0, counter.GetCount(ax::mojom::Event::kAlert));

  EXPECT_CALL(*model(), ShouldShowSuggestionChip())
      .WillRepeatedly(Return(true));
  page_action_view()->OnPageActionModelChanged(*model());
  EXPECT_EQ(1, counter.GetCount(ax::mojom::Event::kAlert));
}

TEST_F(PageActionViewTest, ChipExpandedCallbackNoAnimation) {
  base::MockCallback<PageActionView::IsChipShowingChangedCallback>
      mock_callback;
  page_action_view()->SetIsChipShowingChangedCallback(mock_callback.Get());

  base::RunLoop first_loop;
  EXPECT_CALL(mock_callback, Run(/*is_chip_showing=*/true))
      .WillOnce([&first_loop](bool) { first_loop.Quit(); });

  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), GetShouldAnimateChipIn()).WillRepeatedly(Return(false));
  EXPECT_CALL(*model(), ShouldShowSuggestionChip())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), GetText()).WillRepeatedly(ReturnRef(kTestText));
  EXPECT_CALL(*model(), GetAccessibleName())
      .WillRepeatedly(ReturnRef(kTestText));

  page_action_view()->OnPageActionModelChanged(*model());
  first_loop.Run();
  testing::Mock::VerifyAndClearExpectations(&mock_callback);

  base::RunLoop second_loop;
  EXPECT_CALL(mock_callback, Run(/*is_chip_showing=*/false))
      .WillOnce([&second_loop](bool) { second_loop.Quit(); });

  EXPECT_CALL(*model(), ShouldShowSuggestionChip())
      .WillRepeatedly(Return(false));
  EXPECT_CALL(*model(), GetShouldAnimateChipOut())
      .WillRepeatedly(Return(false));

  page_action_view()->OnPageActionModelChanged(*model());
  second_loop.Run();
}

TEST_F(PageActionViewTest, AnchoredMessageChipClickCallbackOrder) {
  base::MockCallback<base::RepeatingCallback<void(PageActionTrigger)>>
      click_callback;
  base::MockCallback<base::RepeatingClosure> close_callback;

  page_action_view()->SetClickCallback(click_callback.Get());
  page_action_view()->SetAnchoredMessageCloseCallback(close_callback.Get());

  testing::InSequence s;
  EXPECT_CALL(click_callback, Run(PageActionTrigger::kMouse));
  EXPECT_CALL(close_callback, Run());

  page_action_view()->AnchoredMessageChipClick();
}

TEST_F(PageActionViewTest, AnchoredMessageCloseOnDeactivateNoCrash) {
  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), ShouldShowAnchoredMessage())
      .WillRepeatedly(Return(true));

  std::u16string text = u"Test Anchored Message";
  std::optional<ui::ImageModel> icon = std::nullopt;
  std::optional<AnchoredMessageExpandableContent> content = std::nullopt;

  EXPECT_CALL(*model(), GetAnchoredMessageText())
      .WillRepeatedly(ReturnRef(text));
  EXPECT_CALL(*model(), GetAnchoredMessageIcon())
      .WillRepeatedly(ReturnRef(icon));
  EXPECT_CALL(*model(), GetAnchoredMessageExpandableContent())
      .WillRepeatedly(ReturnRef(content));
  EXPECT_CALL(*model(), GetAnchoredMessageActionIconType())
      .WillRepeatedly(Return(AnchoredMessageActionIconType::kNone));

  // Show anchored message
  page_action_view()->OnPageActionModelChanged(*model());
  ASSERT_TRUE(page_action_view()->IsAnchoredMessageVisible());

  // Get bubble widget
  views::Widget* bubble_widget =
      page_action_view()->GetAnchoredMessageForTesting()->GetWidget();
  ASSERT_TRUE(bubble_widget);

  page_action_view()->GetAnchoredMessageForTesting()->set_close_on_deactivate(
      true);
#if BUILDFLAG(IS_MAC)
  bubble_widget->Activate();
  // Deactivate the bubble widget by activating the parent widget.
  widget()->Activate();

  // Wait for the deferred close task to execute.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !page_action_view()->IsAnchoredMessageVisible(); }));
#else
  // Close the bubble widget directly. On non-Mac Aura platforms, simulating
  // native activation loss during unit tests is unreliable due to window
  // manager constraints, but calling CloseWithReason(kLostFocus) executes the
  // exact same deactivation close codepath.
  bubble_widget->CloseWithReason(views::Widget::ClosedReason::kLostFocus);

  // Since CloseWithReason is synchronous on non-Mac, verify visibility
  // immediately.
  EXPECT_FALSE(page_action_view()->IsAnchoredMessageVisible());
#endif
}

TEST_F(PageActionViewTest, AnchoredMessageCreateBeforeAsyncDestroy) {
  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), ShouldShowAnchoredMessage())
      .WillRepeatedly(Return(true));

  std::u16string text = u"Test message";
  std::optional<ui::ImageModel> icon = std::nullopt;
  std::optional<AnchoredMessageExpandableContent> content = std::nullopt;

  EXPECT_CALL(*model(), GetAnchoredMessageText())
      .WillRepeatedly(ReturnRef(text));
  EXPECT_CALL(*model(), GetAnchoredMessageIcon())
      .WillRepeatedly(ReturnRef(icon));
  EXPECT_CALL(*model(), GetAnchoredMessageExpandableContent())
      .WillRepeatedly(ReturnRef(content));
  EXPECT_CALL(*model(), GetAnchoredMessageActionIconType())
      .WillRepeatedly(Return(AnchoredMessageActionIconType::kNone));

  // 1. Show the first bubble.
  page_action_view()->OnPageActionModelChanged(*model());
  ASSERT_TRUE(page_action_view()->IsAnchoredMessageVisible());

  views::Widget* first_bubble_widget =
      page_action_view()->GetAnchoredMessageForTesting()->GetWidget();
  ASSERT_TRUE(first_bubble_widget);

  // 2. Close the first bubble, which posts the deferred destroy task.
  first_bubble_widget->CloseWithReason(views::Widget::ClosedReason::kLostFocus);

  // 3. Immediately show a second bubble (before the task runs).
  page_action_view()->OnPageActionModelChanged(*model());
  ASSERT_TRUE(page_action_view()->IsAnchoredMessageVisible());

  views::Widget* second_bubble_widget =
      page_action_view()->GetAnchoredMessageForTesting()->GetWidget();
  ASSERT_TRUE(second_bubble_widget);
  ASSERT_NE(first_bubble_widget, second_bubble_widget);

  // 4. Flush the task queue to run the first bubble's deferred close task
  // and verify it does not close the second bubble.
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  // 5. Verify the second bubble remains visible and was NOT deleted by the
  // first task.
  EXPECT_TRUE(page_action_view()->IsAnchoredMessageVisible());
  EXPECT_EQ(second_bubble_widget,
            page_action_view()->GetAnchoredMessageForTesting()->GetWidget());
}

TEST_F(PageActionViewTest, AnchoredMessageAnimation) {
  gfx::ScopedAnimationDurationScaleMode non_zero(
      gfx::ScopedAnimationDurationScaleMode::NON_ZERO_DURATION);

  AnchoredMessageBubbleView* bubble = ShowTestAnchoredMessage();
  ASSERT_TRUE(bubble);
  EXPECT_FALSE(bubble->GetBubbleFrameView()->layer());
  views::WidgetFadeAnimator* fade_animator =
      bubble->fade_animator_for_testing();
  ASSERT_TRUE(fade_animator);
  EXPECT_TRUE(fade_animator->IsFadingIn());
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble->GetWidget());

  EXPECT_CALL(*model(), ShouldShowAnchoredMessage())
      .WillRepeatedly(Return(false));
  page_action_view()->OnPageActionModelChanged(*model());

  EXPECT_TRUE(fade_animator->IsFadingOut());
  EXPECT_FALSE(page_action_view()->IsAnchoredMessageVisible());
  EXPECT_EQ(page_action_view()->GetAnchoredMessageForTesting(), bubble);

  gfx::AnimationContainerTestApi(fade_animator->container())
      .IncrementTime(base::Milliseconds(150));
  destroyed_waiter.Wait();
  EXPECT_FALSE(page_action_view()->GetAnchoredMessageForTesting());
}

TEST_F(PageActionViewTest, AnchoredMessageAnimatesOutWhenPageActionHidden) {
  gfx::ScopedAnimationDurationScaleMode non_zero(
      gfx::ScopedAnimationDurationScaleMode::NON_ZERO_DURATION);

  AnchoredMessageBubbleView* bubble = ShowTestAnchoredMessage();
  ASSERT_TRUE(bubble);
  views::WidgetFadeAnimator* fade_animator =
      bubble->fade_animator_for_testing();
  ASSERT_TRUE(fade_animator);
  views::Widget* bubble_widget = bubble->GetWidget();
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);

  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(false));
  EXPECT_CALL(*model(), ShouldShowAnchoredMessage())
      .WillRepeatedly(Return(false));
  page_action_view()->OnPageActionModelChanged(*model());

  EXPECT_FALSE(page_action_view()->IsAnchoredMessageVisible());
  EXPECT_TRUE(bubble_widget->IsVisible());
  EXPECT_TRUE(fade_animator->IsFadingOut());

  gfx::AnimationContainerTestApi(fade_animator->container())
      .IncrementTime(base::Milliseconds(150));
  destroyed_waiter.Wait();
}

class PageActionViewTriggerTest : public PageActionViewTest {
 public:
  PageActionViewTriggerTest() = default;
  ~PageActionViewTriggerTest() override = default;

  void SetUp() override {
    PageActionViewTest::SetUp();
    action_item()->SetInvokeActionCallback(base::BindRepeating(
        &PageActionViewTriggerTest::ActionInvocationCallback,
        base::Unretained(this)));
  }

  void ActionInvocationCallback(actions::ActionItem* item,
                                actions::ActionInvocationContext context) {
    const PageActionTrigger trigger = static_cast<PageActionTrigger>(
        context.GetProperty(kPageActionTriggerKey));
    switch (trigger) {
      case PageActionTrigger::kMouse:
        ++mouse_trigger_count_;
        break;
      case PageActionTrigger::kKeyboard:
        ++key_trigger_count_;
        break;
      case PageActionTrigger::kGesture:
        ++gesture_trigger_count_;
        break;
    }
  }

  int TotalTriggerCount() const {
    return mouse_trigger_count_ + key_trigger_count_ + gesture_trigger_count_;
  }
  int mouse_trigger_count() const { return mouse_trigger_count_; }
  int key_trigger_count() const { return key_trigger_count_; }
  int gesture_trigger_count() const { return gesture_trigger_count_; }

 private:
  int mouse_trigger_count_ = 0;
  int key_trigger_count_ = 0;
  int gesture_trigger_count_ = 0;
};

TEST_F(PageActionViewTriggerTest, PageActionKeyTriggerPropagation) {
  page_action_view()->NotifyClick(ui::test::TestEvent(EventType::kKeyPressed));
  EXPECT_EQ(1, key_trigger_count());
  EXPECT_EQ(1, TotalTriggerCount());
}

TEST_F(PageActionViewTriggerTest, PageActionMouseTriggerPropagation) {
  page_action_view()->NotifyClick(
      ui::test::TestEvent(EventType::kMousePressed));
  EXPECT_EQ(1, mouse_trigger_count());
  EXPECT_EQ(1, TotalTriggerCount());
}

TEST_F(PageActionViewTriggerTest, PageActionGestureTriggerPropagation) {
  page_action_view()->NotifyClick(ui::test::TestEvent(EventType::kGestureTap));
  EXPECT_EQ(1, gesture_trigger_count());
  EXPECT_EQ(1, TotalTriggerCount());
}

TEST_F(PageActionViewTriggerTest,
       ClickWhenAnchoredMessageVisibleDowngradesWithoutTriggeringAction) {
  base::MockCallback<base::RepeatingClosure> downgrade_callback;
  page_action_view()->SetAnchoredMessageDowngradeCallback(
      downgrade_callback.Get());

  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), GetActionItemIsShowingBubble())
      .WillRepeatedly(Return(false));
  EXPECT_CALL(*model(), ShouldShowAnchoredMessage())
      .WillRepeatedly(Return(true));

  std::u16string text = u"Test Anchored Message";
  std::optional<ui::ImageModel> icon = std::nullopt;
  std::optional<AnchoredMessageExpandableContent> content = std::nullopt;

  EXPECT_CALL(*model(), GetAnchoredMessageText())
      .WillRepeatedly(ReturnRef(text));
  EXPECT_CALL(*model(), GetAnchoredMessageIcon())
      .WillRepeatedly(ReturnRef(icon));
  EXPECT_CALL(*model(), GetAnchoredMessageExpandableContent())
      .WillRepeatedly(ReturnRef(content));
  EXPECT_CALL(*model(), GetAnchoredMessageActionIconType())
      .WillRepeatedly(Return(AnchoredMessageActionIconType::kNone));

  page_action_view()->OnPageActionModelChanged(*model());
  ASSERT_TRUE(page_action_view()->IsAnchoredMessageVisible());

  EXPECT_CALL(downgrade_callback, Run()).Times(1);
  views::test::InteractionTestUtilSimulatorViews::PressButton(
      page_action_view(), ui::test::InteractionTestUtil::InputType::kMouse);
  EXPECT_EQ(0, TotalTriggerCount());
}

TEST_F(PageActionViewTriggerTest, PageActionTriggersOnKeyboardClick) {
  EXPECT_CALL(*model(), GetActionItemIsShowingBubble())
      .WillRepeatedly(Return(false));
  views::test::InteractionTestUtilSimulatorViews::PressButton(
      page_action_view(), ui::test::InteractionTestUtil::InputType::kKeyboard);
  EXPECT_EQ(1, TotalTriggerCount());
}

TEST_F(PageActionViewTriggerTest, PageActionTriggersOnMouseClick) {
  EXPECT_CALL(*model(), GetActionItemIsShowingBubble())
      .WillRepeatedly(Return(false));
  views::test::InteractionTestUtilSimulatorViews::PressButton(
      page_action_view(), ui::test::InteractionTestUtil::InputType::kMouse);
  EXPECT_EQ(1, TotalTriggerCount());
}

TEST_F(PageActionViewTriggerTest, PageActionMouseRightClickIgnored) {
  ui::MouseEvent mouse_press(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(),
                             ui::EF_RIGHT_MOUSE_BUTTON,
                             ui::EF_RIGHT_MOUSE_BUTTON);
  ui::MouseEvent mouse_release(ui::EventType::kMouseReleased, gfx::Point(),
                               gfx::Point(), ui::EventTimeForNow(),
                               ui::EF_RIGHT_MOUSE_BUTTON,
                               ui::EF_RIGHT_MOUSE_BUTTON);
  page_action_view()->OnMouseEvent(&mouse_press);
  page_action_view()->OnMouseEvent(&mouse_release);
  EXPECT_EQ(0, TotalTriggerCount());
}

// Action invocations are suppressed when the ActionItem is displaying UI.
TEST_F(PageActionViewTriggerTest, PageActionDoesNotTriggerIfBubbleShowing) {
  EXPECT_CALL(*model(), GetActionItemIsShowingBubble())
      .WillRepeatedly(Return(true));
  views::test::InteractionTestUtilSimulatorViews::PressButton(
      page_action_view(), ui::test::InteractionTestUtil::InputType::kMouse);
  EXPECT_EQ(0, TotalTriggerCount());
}

class PageActionViewAnimationTest : public PageActionViewTest {
 public:
  using PageActionViewTest::PageActionViewTest;

  void SetUp() override {
    PageActionViewTest::SetUp();
    animation_ = std::make_unique<gfx::AnimationTestApi>(
        &page_action_view()->GetSlideAnimationForTesting());
  }

  void TearDown() override {
    animation_.reset();
    PageActionViewTest::TearDown();
  }

  void SetInitialChipVisibility(bool showing) {
    // Make the visibility change instant.
    page_action_view()->GetSlideAnimationForTesting().SetSlideDuration(
        base::Seconds(0));
    EXPECT_CALL(*model(), ShouldShowSuggestionChip())
        .WillRepeatedly(Return(showing));
    EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));
    EXPECT_CALL(*model(), GetText()).WillRepeatedly(ReturnRef(kTestText));
    EXPECT_CALL(*model(), GetAccessibleName())
        .WillRepeatedly(ReturnRef(kTestText));
    page_action_view()->OnPageActionModelChanged(*model());

    ASSERT_FALSE(page_action_view()->is_animating_label());
    ASSERT_EQ(page_action_view()->IsChipVisible(), showing);
  }

  // Force the animation to extend beyond the duration of this test, allowing
  // us to inspect the view's state mid-animation.
  void ExtendAnimations() {
    page_action_view()->GetSlideAnimationForTesting().SetSlideDuration(
        extended_animation_duration_);
  }

  // Force the current animation to given percentage.
  void FastForwardAnimation(double progress = 1.0) {
    auto now = base::TimeTicks::Now();
    animation_->SetStartTime(now);
    animation_->Step(now + (progress * extended_animation_duration_));
  }

  gfx::AnimationTestApi& animation() { return *animation_.get(); }

 private:
  std::unique_ptr<gfx::AnimationTestApi> animation_;

  const base::TimeDelta extended_animation_duration_ = base::Hours(1);
};

TEST_F(PageActionViewAnimationTest, ChipStateDuringAnimateOut) {
  EXPECT_CALL(*model(), GetShouldAnimateChipOut()).WillRepeatedly(Return(true));
  SetInitialChipVisibility(true);
  ExtendAnimations();

  EXPECT_CALL(*model(), ShouldShowSuggestionChip())
      .WillRepeatedly(Return(false));
  page_action_view()->OnPageActionModelChanged(*model());

  // The page action should be in the middle of animating and its chip should
  // be visible.
  EXPECT_TRUE(page_action_view()->is_animating_label());
  EXPECT_TRUE(page_action_view()->IsChipVisible());
  EXPECT_NE(page_action_view()->GetBackground(), nullptr);

  // Skip the animation to its ending.
  FastForwardAnimation();

  // The page action should no longer be animating and its chip should be
  // hidden.
  EXPECT_FALSE(page_action_view()->is_animating_label());
  EXPECT_FALSE(page_action_view()->IsChipVisible());
  EXPECT_EQ(page_action_view()->GetBackground(), nullptr);
}

TEST_F(PageActionViewAnimationTest, ChipStateDuringAnimateIn) {
  EXPECT_CALL(*model(), GetShouldAnimateChipIn()).WillRepeatedly(Return(true));
  SetInitialChipVisibility(false);
  ExtendAnimations();

  EXPECT_CALL(*model(), ShouldShowSuggestionChip())
      .WillRepeatedly(Return(true));
  page_action_view()->OnPageActionModelChanged(*model());

  // The page action should be in the middle of animating and its chip should
  // be visible.
  EXPECT_TRUE(page_action_view()->is_animating_label());
  EXPECT_TRUE(page_action_view()->IsChipVisible());
  EXPECT_NE(page_action_view()->GetBackground(), nullptr);

  // Skip the animation to its ending.
  FastForwardAnimation();

  // The page action should no longer be animating and its chip should be
  // visible.
  EXPECT_FALSE(page_action_view()->is_animating_label());
  EXPECT_TRUE(page_action_view()->IsChipVisible());
  EXPECT_NE(page_action_view()->GetBackground(), nullptr);
}

TEST_F(PageActionViewAnimationTest, AnimationsDisabled) {
  gfx::Animation::SetPrefersReducedMotionForTesting(false);
  ASSERT_FALSE(gfx::Animation::PrefersReducedMotion());
  SetInitialChipVisibility(false);

  ExtendAnimations();
  EXPECT_CALL(*model(), GetShouldAnimateChipIn()).WillRepeatedly(Return(false));
  EXPECT_CALL(*model(), ShouldShowSuggestionChip())
      .WillRepeatedly(Return(true));
  page_action_view()->OnPageActionModelChanged(*model());

  EXPECT_FALSE(page_action_view()->is_animating_label());
  EXPECT_TRUE(page_action_view()->IsChipVisible());

  EXPECT_CALL(*model(), ShouldShowSuggestionChip())
      .WillRepeatedly(Return(false));
  EXPECT_CALL(*model(), GetShouldAnimateChipOut())
      .WillRepeatedly(Return(false));
  page_action_view()->OnPageActionModelChanged(*model());

  EXPECT_FALSE(page_action_view()->is_animating_label());
  EXPECT_FALSE(page_action_view()->IsChipVisible());
}

TEST_F(PageActionViewAnimationTest, ChipExpandedCallbackAnimateIn) {
  base::RunLoop run_loop;
  base::MockCallback<PageActionView::IsChipShowingChangedCallback>
      mock_callback;

  // 1)  Start with the chip completely hidden (no animation).
  SetInitialChipVisibility(false);

  // 2)  Register the observer *after* the initial setup so we only count
  //     the animate-in completion.
  page_action_view()->SetIsChipShowingChangedCallback(mock_callback.Get());

  // One call when the chip is fully expanded – quit the loop so the test waits
  // for the async PostTask fired by the view.
  EXPECT_CALL(mock_callback, Run(/*is_chip_showing=*/true))
      .WillOnce([&run_loop](bool) { run_loop.Quit(); });

  // 3)  Animate-in path.
  EXPECT_CALL(*model(), GetShouldAnimateChipIn()).WillRepeatedly(Return(true));
  ExtendAnimations();
  EXPECT_CALL(*model(), ShouldShowSuggestionChip())
      .WillRepeatedly(Return(true));
  page_action_view()->OnPageActionModelChanged(*model());

  // 4)  Fast-forward to the end → AnimationEnded() → callback fires.
  FastForwardAnimation();
  run_loop.Run();
}

TEST_F(PageActionViewAnimationTest, ChipExpandedCallbackAnimateOut) {
  base::RunLoop run_loop;
  base::MockCallback<PageActionView::IsChipShowingChangedCallback>
      mock_callback;

  // Register *before* the initial setup; we expect one "expanded" callback.
  page_action_view()->SetIsChipShowingChangedCallback(mock_callback.Get());

  // 1)  Start with the chip fully visible.
  SetInitialChipVisibility(/*showing=*/true);
  testing::Mock::VerifyAndClearExpectations(&mock_callback);

  // 2)  Expect a second call after collapse.
  {
    testing::InSequence seq;

    // (a) Still showing when the animation starts.
    EXPECT_CALL(mock_callback, Run(/*is_chip_showing=*/true));

    // (b) Hidden once the animation ends → quit the loop.
    EXPECT_CALL(mock_callback, Run(/*is_chip_showing=*/false))
        .WillOnce([&run_loop](bool) { run_loop.Quit(); });
  }

  // 3)  Animate-out path.
  EXPECT_CALL(*model(), GetShouldAnimateChipOut()).WillRepeatedly(Return(true));
  ExtendAnimations();
  EXPECT_CALL(*model(), ShouldShowSuggestionChip())
      .WillRepeatedly(Return(false));
  page_action_view()->OnPageActionModelChanged(*model());

  // 4)  Fast-forward to the end → AnimationEnded() → callback fires again.
  FastForwardAnimation();
  run_loop.Run();
}

struct PageActionViewNonVectorImagePaddingTestParams {
  int image_size_delta;
};

class PageActionViewNonVectorImagePaddingTest
    : public PageActionViewTest,
      public ::testing::WithParamInterface<
          PageActionViewNonVectorImagePaddingTestParams> {};

// Test that UpdateBorder() applies correct padding to image against different
// sizes.
TEST_P(PageActionViewNonVectorImagePaddingTest,
       UpdateBorderUsesChipPaddingForBitmapIcon) {
  const int image_size = kDefaultIconSize - GetParam().image_size_delta;

  SkBitmap bitmap;
  bitmap.allocN32Pixels(image_size, image_size);
  const ui::ImageModel bitmap_image =
      ui::ImageModel::FromImage(gfx::Image::CreateFrom1xBitmap(bitmap));
  EXPECT_CALL(*model(), GetImage()).WillRepeatedly(ReturnRef(bitmap_image));
  ASSERT_FALSE(bitmap_image.IsVectorIcon());

  EXPECT_CALL(*model(), ShouldShowSuggestionChip())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));

  page_action_view()->OnPageActionModelChanged(*model());
  page_action_view()->UpdateBorder();

  const int padding = (kDefaultIconSize - image_size) / 2;
  const gfx::Insets expected_insets = gfx::Insets(padding);

  EXPECT_EQ(page_action_view()->GetInsets(), expected_insets);
  EXPECT_EQ(page_action_view()->GetMinimumSize(),
            page_action_view()->GetImageContainerView()->GetPreferredSize() +
                expected_insets.size());
}

INSTANTIATE_TEST_SUITE_P(
    ,
    PageActionViewNonVectorImagePaddingTest,
    ::testing::Values(
        PageActionViewNonVectorImagePaddingTestParams{
            .image_size_delta = 4,
        },
        PageActionViewNonVectorImagePaddingTestParams{
            .image_size_delta = 2,
        },
        PageActionViewNonVectorImagePaddingTestParams{
            .image_size_delta = 0,
        }),
    [](const ::testing::TestParamInfo<
        PageActionViewNonVectorImagePaddingTest::ParamType>& info) {
      switch (info.param.image_size_delta) {
        case 4:
          return "VerySmallImage";
        case 2:
          return "SmallImage";
        case 0:
          return "SimilarImage";
        default:
          NOTREACHED();
      }
    });

TEST_F(PageActionViewTest, CollapsedDueToSpaceMetrics) {
  base::HistogramTester histogram_tester;

  // 1. Show the chip in a large widget.
  widget()->SetSize(gfx::Size(400, 100));
  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), ShouldShowSuggestionChip())
      .WillRepeatedly(Return(true));
  page_action_view()->OnPageActionModelChanged(*model());
  page_action_view()->GetWidget()->LayoutRootViewIfNecessary();

  EXPECT_TRUE(page_action_view()->GetVisible());
  EXPECT_TRUE(page_action_view()->IsChipVisible());

  // Verify no metrics logged yet (because it is expanded).
  histogram_tester.ExpectTotalCount(
      "PageActionController.Chip.CollapsedDueToSpace.ActionType", 0);
  histogram_tester.ExpectUniqueSample(
      "PageActionController.ChipCollapseAnalysisCount.ActionType",
      PageActionIconType::kLensOverlay, 1);

  // 2. Hide the VIEW completely (not just the chip).
  // This resets the flag and also allows us to change bounds while invisible.
  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(false));
  page_action_view()->OnPageActionModelChanged(*model());
  EXPECT_FALSE(page_action_view()->GetVisible());

  // 3. Resize the widget to be small.
  int min_width = page_action_view()->GetMinimumSize().width();
  widget()->SetSize(gfx::Size(min_width, 100));

  // 4. Show the view and the chip again.
  // When it becomes visible, it should be laid out at the new small size,
  // triggering OnBoundsChanged and logging the metric.
  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));
  EXPECT_CALL(*model(), ShouldShowSuggestionChip())
      .WillRepeatedly(Return(true));
  page_action_view()->OnPageActionModelChanged(*model());

  page_action_view()->GetWidget()->LayoutRootViewIfNecessary();

  EXPECT_TRUE(page_action_view()->GetVisible());
  EXPECT_TRUE(page_action_view()->IsChipVisible());
  EXPECT_LE(page_action_view()->width(), min_width);

  // Verify metrics.
  histogram_tester.ExpectUniqueSample(
      "PageActionController.Chip.CollapsedDueToSpace.ActionType",
      PageActionIconType::kLensOverlay, 1);
  histogram_tester.ExpectUniqueSample(
      "PageActionController.ChipCollapseAnalysisCount.ActionType",
      PageActionIconType::kLensOverlay, 2);

  histogram_tester.ExpectTotalCount(
      "PageActionController.Chip.CollapsedDueToSpace.PreferredWidth", 1);
  std::vector<base::Bucket> buckets = histogram_tester.GetAllSamples(
      "PageActionController.Chip.CollapsedDueToSpace.PreferredWidth");
  ASSERT_EQ(buckets.size(), 1u);
  EXPECT_GT(buckets[0].min, 0);
}

TEST_F(PageActionViewTest, SlideAndCrossfadeAnimationPropagated) {
  ON_CALL(*model(), GetVisible()).WillByDefault(Return(true));
  ON_CALL(*model(), GetAnimationStyle())
      .WillByDefault(Return(PageActionAnimationStyle::kSlideAndCrossfade));
  ON_CALL(*model(), GetShowTrailingIcon()).WillByDefault(Return(false));

  const ui::ImageModel trailing_icon = ui::ImageModel::FromVectorIcon(
      vector_icons::kArrowForwardIcon, ui::kColorSysPrimary, view_icon_size());
  ON_CALL(*model(), GetTrailingImage()).WillByDefault(Return(trailing_icon));

  page_action_view()->OnPageActionModelChanged(*model());

  EXPECT_EQ(page_action_view()->animation_style(),
            IconLabelBubbleView::AnimationStyle::kSlideAndCrossfade);
}

TEST_F(PageActionViewTest, DoesNotFlipNonVectorIconInRtl) {
  EXPECT_CALL(*model(), GetVisible()).WillRepeatedly(Return(true));

  // Vector icons should flip in RTL.
  page_action_view()->OnPageActionModelChanged(*model());
  EXPECT_TRUE(page_action_view()
                  ->GetImageContainerView()
                  ->GetFlipCanvasOnPaintForRTLUI());

  // Non-vector (bitmap/favicon) icons should not flip in RTL.
  SkBitmap bitmap;
  bitmap.allocN32Pixels(kDefaultIconSize, kDefaultIconSize);
  const ui::ImageModel bitmap_image =
      ui::ImageModel::FromImage(gfx::Image::CreateFrom1xBitmap(bitmap));
  EXPECT_CALL(*model(), GetImage()).WillRepeatedly(ReturnRef(bitmap_image));
  page_action_view()->OnPageActionModelChanged(*model());
  EXPECT_FALSE(page_action_view()
                   ->GetImageContainerView()
                   ->GetFlipCanvasOnPaintForRTLUI());

  // Switching back to a vector icon should re-enable RTL flipping.
  const ui::ImageModel vector_image = ui::ImageModel::FromVectorIcon(
      vector_icons::kArrowBackIcon, ui::kColorSysPrimary, kDefaultIconSize);
  EXPECT_CALL(*model(), GetImage()).WillRepeatedly(ReturnRef(vector_image));
  page_action_view()->OnPageActionModelChanged(*model());
  EXPECT_TRUE(page_action_view()
                  ->GetImageContainerView()
                  ->GetFlipCanvasOnPaintForRTLUI());
}

class PageActionViewVisibilityAnimationTest : public PageActionViewTest {
 public:
  void SetUp() override {
    PageActionViewTest::SetUp();
    normal_duration_.emplace(
        gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
    reduced_motion_resetter_ =
        gfx::AnimationTestApi::SetPrefersReducedMotionForTesting(false);
    page_action_view()->GetVisibilityAnimationForTesting().SetSlideDuration(
        kExtendedDuration);
  }

  void TearDown() override {
    reduced_motion_resetter_.reset();
    normal_duration_.reset();
    PageActionViewTest::TearDown();
  }

  void UpdateModelVisibility(bool visible,
                             bool should_animate = true,
                             PageActionView* target = nullptr) {
    ON_CALL(*model(), GetVisible()).WillByDefault(Return(visible));
    ON_CALL(*model(), GetShouldAnimateVisibilityIn())
        .WillByDefault(Return(should_animate));
    ON_CALL(*model(), GetShouldAnimateVisibilityOut())
        .WillByDefault(Return(should_animate));
    (target ? target : page_action_view())->OnPageActionModelChanged(*model());
  }

  void StepVisibilityAnimation(double fraction,
                               PageActionView* target = nullptr) {
    gfx::AnimationTestApi anim_api(&(target ? target : page_action_view())
                                        ->GetVisibilityAnimationForTesting());
    const base::TimeTicks now = base::TimeTicks::Now();
    anim_api.SetStartTime(now);
    anim_api.Step(now + fraction * kExtendedDuration);
  }

 protected:
  static constexpr base::TimeDelta kExtendedDuration = base::Hours(1);

 private:
  base::test::ScopedFeatureList feature_list_{
      features::kPageActionsElevatedToolbar};
  std::optional<gfx::ScopedAnimationDurationScaleMode> normal_duration_;
  gfx::AnimationTestApi::PrefersReducedMotionResetter reduced_motion_resetter_;
};

TEST_F(PageActionViewVisibilityAnimationTest, VisibilityAnimateIn) {
  auto container_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  container_widget->SetBounds(gfx::Rect(0, 0, 800, 600));
  container_widget->Show();
  auto* container =
      container_widget->SetContentsView(std::make_unique<views::View>())
          ->AddChildView(std::make_unique<views::View>());
  container->SetBounds(0, 0, 800, 600);
  container->SetLayoutManager(std::make_unique<views::FlexLayout>())
      ->SetMainAxisAlignment(views::LayoutAlignment::kEnd);
  auto* view = container->AddChildView(std::make_unique<PageActionView>(
      action_item(),
      PageActionViewParams{
          .icon_size = view_icon_size(),
          .icon_insets = gfx::Insets(3),
          .icon_label_bubble_delegate = &icon_label_view_delegate_},
      PageActionIconType::kLensOverlay, ui::ElementIdentifier()));
  view->SetModel(model());
  view->GetVisibilityAnimationForTesting().SetSlideDuration(kExtendedDuration);

  UpdateModelVisibility(/*visible=*/true, /*should_animate=*/false, view);
  const int full_width = view->GetPreferredSize().width();
  ASSERT_GT(full_width, 0);
  UpdateModelVisibility(/*visible=*/false, /*should_animate=*/false, view);
  ASSERT_FALSE(view->GetVisible());

  base::MockCallback<PageActionView::VisibilityAnimationStartedCallback>
      started_callback;
  view->SetVisibilityAnimationStartedCallback(started_callback.Get());
  EXPECT_CALL(started_callback, Run()).Times(1);

  auto icon_x = [&]() {
    return view->bounds().x() + view->GetImageContainerView()->bounds().x();
  };

  UpdateModelVisibility(/*visible=*/true, /*should_animate=*/true, view);
  container_widget->LayoutRootViewIfNecessary();
  EXPECT_TRUE(view->GetVisible());
  EXPECT_TRUE(view->GetDeclaredVisible());
  EXPECT_TRUE(view->GetEnabled());
  EXPECT_FALSE(view->GetViewAccessibility().GetIsIgnored());
  EXPECT_TRUE(view->GetVisibilityAnimationForTesting().is_animating());
  EXPECT_EQ(view->GetPreferredSize().width(), 1);
  EXPECT_EQ(view->GetMinimumSize().width(), 1);
  ASSERT_NE(view->layer(), nullptr);
  EXPECT_FLOAT_EQ(view->layer()->opacity(), 0.0f);
  const int start_icon_x = icon_x();

  StepVisibilityAnimation(0.5, view);
  container_widget->LayoutRootViewIfNecessary();
  EXPECT_TRUE(view->GetVisibilityAnimationForTesting().is_animating());
  EXPECT_GT(view->GetPreferredSize().width(), 1);
  EXPECT_LT(view->GetPreferredSize().width(), full_width);
  EXPECT_EQ(view->GetMinimumSize().width(), view->GetPreferredSize().width());
  EXPECT_GT(view->layer()->opacity(), 0.0f);
  EXPECT_LT(view->layer()->opacity(), 1.0f);
  const int mid_icon_x = icon_x();
  EXPECT_LT(mid_icon_x, start_icon_x);

  // A concurrent model update must not snap a running entrance to full width.
  UpdateModelVisibility(/*visible=*/true, /*should_animate=*/false, view);
  container_widget->LayoutRootViewIfNecessary();
  EXPECT_TRUE(view->GetVisibilityAnimationForTesting().is_animating());
  EXPECT_LT(view->bounds().width(), full_width);

  StepVisibilityAnimation(1.0, view);
  container_widget->LayoutRootViewIfNecessary();
  EXPECT_FALSE(view->GetVisibilityAnimationForTesting().is_animating());
  EXPECT_TRUE(view->GetVisible());
  EXPECT_EQ(view->GetPreferredSize().width(), full_width);
  EXPECT_EQ(view->GetMinimumSize().width(), full_width);
  EXPECT_EQ(view->layer(), nullptr);
  EXPECT_LT(icon_x(), mid_icon_x);
}

TEST_F(PageActionViewVisibilityAnimationTest,
       AnimateOutCompletesWhenSnappedToZeroByFlexLayout) {
  auto container_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  container_widget->SetBounds(gfx::Rect(0, 0, 800, 600));
  container_widget->Show();
  auto* container =
      container_widget->SetContentsView(std::make_unique<views::View>())
          ->AddChildView(std::make_unique<views::View>());
  container->SetBounds(0, 0, 800, 600);
  container->SetLayoutManager(std::make_unique<views::FlexLayout>());
  auto* view = container->AddChildView(std::make_unique<PageActionView>(
      action_item(),
      PageActionViewParams{
          .icon_size = view_icon_size(),
          .icon_insets = gfx::Insets(3),
          .icon_label_bubble_delegate = &icon_label_view_delegate_},
      PageActionIconType::kLensOverlay, ui::ElementIdentifier()));
  view->SetModel(model());
  view->GetVisibilityAnimationForTesting().SetSlideDuration(kExtendedDuration);
  view->SetProperty(views::kFlexBehaviorKey,
                    views::FlexSpecification(
                        views::MinimumFlexSizeRule::kScaleToMinimumSnapToZero,
                        views::MaximumFlexSizeRule::kPreferred));

  UpdateModelVisibility(/*visible=*/true, /*should_animate=*/false, view);
  container_widget->LayoutRootViewIfNecessary();
  ASSERT_TRUE(view->GetVisible());

  UpdateModelVisibility(/*visible=*/false, /*should_animate=*/true, view);
  container->SetBounds(0, 0, 0, 600);
  container_widget->LayoutRootViewIfNecessary();
  EXPECT_FALSE(view->GetVisible());
  EXPECT_TRUE(view->GetVisibilityAnimationForTesting().is_animating());

  StepVisibilityAnimation(1.0, view);
  container->SetBounds(0, 0, 800, 600);
  container_widget->LayoutRootViewIfNecessary();
  EXPECT_FALSE(view->GetVisibilityAnimationForTesting().is_animating());
  EXPECT_FALSE(view->GetVisible());
}

TEST_F(PageActionViewVisibilityAnimationTest, VisibilityAnimateOut) {
  UpdateModelVisibility(/*visible=*/true, /*should_animate=*/false);
  const int full_width = page_action_view()->GetPreferredSize().width();
  ASSERT_GT(full_width, 0);
  page_action_view()->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
  page_action_view()->RequestFocus();
  ASSERT_TRUE(page_action_view()->HasFocus());

  UpdateModelVisibility(/*visible=*/false);
  EXPECT_FALSE(page_action_view()->GetDeclaredVisible());
  EXPECT_TRUE(page_action_view()->GetVisible());
  EXPECT_TRUE(page_action_view()->GetEnabled());
  EXPECT_FALSE(page_action_view()->GetCanProcessEventsWithinSubtree());
  EXPECT_FALSE(page_action_view()->HasFocus());
  EXPECT_EQ(page_action_view()->GetFocusBehavior(),
            views::View::FocusBehavior::NEVER);
  EXPECT_TRUE(page_action_view()->GetViewAccessibility().GetIsIgnored());
  EXPECT_TRUE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());

  StepVisibilityAnimation(0.5);
  EXPECT_GT(page_action_view()->GetPreferredSize().width(), 0);
  EXPECT_LT(page_action_view()->GetPreferredSize().width(), full_width);
  ASSERT_NE(page_action_view()->layer(), nullptr);
  EXPECT_GT(page_action_view()->layer()->opacity(), 0.0f);
  EXPECT_LT(page_action_view()->layer()->opacity(), 1.0f);

  StepVisibilityAnimation(1.0);
  EXPECT_FALSE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());
  EXPECT_FALSE(page_action_view()->GetVisible());
  EXPECT_FALSE(page_action_view()->GetEnabled());
  EXPECT_TRUE(page_action_view()->GetCanProcessEventsWithinSubtree());
  EXPECT_FALSE(page_action_view()->GetViewAccessibility().GetIsIgnored());
  EXPECT_EQ(page_action_view()->layer(), nullptr);
}

TEST_F(PageActionViewVisibilityAnimationTest, ExpandedChipHidesImmediately) {
  ON_CALL(*model(), ShouldShowSuggestionChip()).WillByDefault(Return(true));
  UpdateModelVisibility(/*visible=*/true, /*should_animate=*/false);
  ASSERT_TRUE(page_action_view()->IsChipVisible());

  ON_CALL(*model(), ShouldShowSuggestionChip()).WillByDefault(Return(false));
  UpdateModelVisibility(/*visible=*/false);
  EXPECT_FALSE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());
  EXPECT_FALSE(page_action_view()->GetVisible());
  EXPECT_FALSE(page_action_view()->IsChipVisible());
}

TEST_F(PageActionViewVisibilityAnimationTest, InterruptedShowReversesToHide) {
  UpdateModelVisibility(/*visible=*/true, /*should_animate=*/false);
  const int full_width = page_action_view()->GetPreferredSize().width();
  UpdateModelVisibility(/*visible=*/false, /*should_animate=*/false);

  UpdateModelVisibility(/*visible=*/true);
  StepVisibilityAnimation(0.5);
  const int mid_width = page_action_view()->GetPreferredSize().width();
  ASSERT_GT(mid_width, 0);
  ASSERT_LT(mid_width, full_width);

  UpdateModelVisibility(/*visible=*/false);
  EXPECT_TRUE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());
  EXPECT_TRUE(page_action_view()->GetVisible());
  EXPECT_TRUE(page_action_view()->GetEnabled());
  EXPECT_FALSE(page_action_view()->GetCanProcessEventsWithinSubtree());
  EXPECT_TRUE(page_action_view()->GetViewAccessibility().GetIsIgnored());
  EXPECT_EQ(page_action_view()->GetPreferredSize().width(), mid_width);

  StepVisibilityAnimation(0.25);
  EXPECT_GT(page_action_view()->GetPreferredSize().width(), 0);
  EXPECT_LT(page_action_view()->GetPreferredSize().width(), mid_width);

  StepVisibilityAnimation(1.0);
  EXPECT_FALSE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());
  EXPECT_FALSE(page_action_view()->GetVisible());
  EXPECT_FALSE(page_action_view()->GetEnabled());
}

TEST_F(PageActionViewVisibilityAnimationTest, InterruptedHideReversesToShow) {
  UpdateModelVisibility(/*visible=*/true, /*should_animate=*/false);
  const int full_width = page_action_view()->GetPreferredSize().width();

  UpdateModelVisibility(/*visible=*/false);
  StepVisibilityAnimation(0.5);
  const int mid_width = page_action_view()->GetPreferredSize().width();
  ASSERT_GT(mid_width, 0);
  ASSERT_LT(mid_width, full_width);

  UpdateModelVisibility(/*visible=*/true);
  EXPECT_TRUE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());
  EXPECT_TRUE(page_action_view()->GetVisible());
  EXPECT_TRUE(page_action_view()->GetEnabled());
  EXPECT_TRUE(page_action_view()->GetCanProcessEventsWithinSubtree());
  EXPECT_FALSE(page_action_view()->GetViewAccessibility().GetIsIgnored());
  EXPECT_EQ(page_action_view()->GetPreferredSize().width(), mid_width);

  StepVisibilityAnimation(0.25);
  EXPECT_GT(page_action_view()->GetPreferredSize().width(), mid_width);
  EXPECT_LT(page_action_view()->GetPreferredSize().width(), full_width);

  StepVisibilityAnimation(1.0);
  EXPECT_FALSE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());
  EXPECT_TRUE(page_action_view()->GetVisible());
  EXPECT_EQ(page_action_view()->GetPreferredSize().width(), full_width);
}

TEST_F(PageActionViewVisibilityAnimationTest,
       SkipsAnimationOnOptOutReducedMotionAndFlagOff) {
  auto expect_instant_show_and_hide = [&](bool should_animate) {
    UpdateModelVisibility(/*visible=*/true, should_animate);
    EXPECT_FALSE(
        page_action_view()->GetVisibilityAnimationForTesting().is_animating());
    EXPECT_TRUE(page_action_view()->GetVisible());

    UpdateModelVisibility(/*visible=*/false, should_animate);
    EXPECT_FALSE(
        page_action_view()->GetVisibilityAnimationForTesting().is_animating());
    EXPECT_FALSE(page_action_view()->GetVisible());
  };

  expect_instant_show_and_hide(/*should_animate=*/false);

  {
    auto reduced_motion =
        gfx::AnimationTestApi::SetPrefersReducedMotionForTesting(true);
    expect_instant_show_and_hide(/*should_animate=*/true);
  }

  {
    base::test::ScopedFeatureList disabled_feature;
    disabled_feature.InitAndDisableFeature(
        features::kPageActionsElevatedToolbar);
    expect_instant_show_and_hide(/*should_animate=*/true);
  }
}

TEST_F(PageActionViewVisibilityAnimationTest,
       CleanupOnModelDeletionAndDestruction) {
  UpdateModelVisibility(/*visible=*/true);
  StepVisibilityAnimation(0.5);
  ASSERT_TRUE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());

  UpdateModelVisibility(/*visible=*/false);
  ASSERT_TRUE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());
  ASSERT_TRUE(page_action_view()->GetViewAccessibility().GetIsIgnored());

  page_action_view()->OnPageActionModelWillBeDeleted(*model());
  EXPECT_FALSE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());
  EXPECT_FALSE(page_action_view()->GetVisible());
  EXPECT_FALSE(page_action_view()->GetViewAccessibility().GetIsIgnored());

  // Leave an animation running so TearDown() verifies mid-flight destruction.
  page_action_view()->SetModel(model());
  UpdateModelVisibility(/*visible=*/true);
  ASSERT_TRUE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());
}

TEST_F(PageActionViewVisibilityAnimationTest,
       ShowThenSuggestionChipCancelsVisibilityAnimation) {
  UpdateModelVisibility(/*visible=*/true);
  StepVisibilityAnimation(0.5);
  ASSERT_TRUE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());

  ON_CALL(*model(), ShouldShowSuggestionChip()).WillByDefault(Return(true));
  page_action_view()->OnPageActionModelChanged(*model());
  EXPECT_FALSE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());
  EXPECT_EQ(
      1.0,
      page_action_view()->GetVisibilityAnimationForTesting().GetCurrentValue());
}

TEST_F(PageActionViewVisibilityAnimationTest,
       SlideAndCrossfadeScalesPreferredSize) {
  const std::u16string text = u"Test";
  ON_CALL(*model(), GetText()).WillByDefault(ReturnRef(text));
  ON_CALL(*model(), GetAnimationStyle())
      .WillByDefault(Return(PageActionAnimationStyle::kSlideAndCrossfade));

  UpdateModelVisibility(/*visible=*/true);
  ASSERT_TRUE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());
  EXPECT_EQ(1, page_action_view()->CalculatePreferredSize({}).width());

  StepVisibilityAnimation(0.5);
  const int mid_width = page_action_view()->CalculatePreferredSize({}).width();

  StepVisibilityAnimation(1.0);
  const int full_width = page_action_view()->CalculatePreferredSize({}).width();
  EXPECT_GT(mid_width, 1);
  EXPECT_LT(mid_width, full_width);
}

TEST_F(PageActionViewVisibilityAnimationTest,
       AnimateOutFinishedCallbackFiresOncePerExit) {
  int finish_count = 0;
  auto sub =
      page_action_view()->AddAnimateOutFinishedCallback(base::BindRepeating(
          [](int* count, PageActionView*) { ++*count; }, &finish_count));

  UpdateModelVisibility(/*visible=*/false);
  EXPECT_EQ(0, finish_count);
  EXPECT_FALSE(page_action_view()->IsAnimatingOut());

  UpdateModelVisibility(/*visible=*/true);
  StepVisibilityAnimation(1.0);
  UpdateModelVisibility(/*visible=*/false);
  EXPECT_TRUE(page_action_view()->IsAnimatingOut());
  EXPECT_EQ(0, finish_count);

  StepVisibilityAnimation(1.0);
  EXPECT_FALSE(page_action_view()->IsAnimatingOut());
  EXPECT_EQ(1, finish_count);

  UpdateModelVisibility(/*visible=*/false);
  EXPECT_EQ(1, finish_count);

  UpdateModelVisibility(/*visible=*/true);
  StepVisibilityAnimation(1.0);
  UpdateModelVisibility(/*visible=*/false, /*should_animate=*/false);
  EXPECT_FALSE(page_action_view()->IsAnimatingOut());
  EXPECT_EQ(2, finish_count);
}

TEST_F(PageActionViewWithControllerTest, VisibilityAnimatesOncePerShow) {
  base::test::ScopedFeatureList feature_list{
      features::kPageActionsElevatedToolbar};
  gfx::ScopedAnimationDurationScaleMode normal_duration(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  auto reduced_motion =
      gfx::AnimationTestApi::SetPrefersReducedMotionForTesting(false);

  AlwaysActiveTabInterface tab;
  auto controller = NewPageActionController(tab);
  action_item()->SetEnabled(true);
  action_item()->SetVisible(true);
  page_action_view()->OnNewActiveController(controller.get());

  const base::TimeDelta duration = base::Hours(1);
  page_action_view()->GetVisibilityAnimationForTesting().SetSlideDuration(
      duration);
  gfx::AnimationTestApi anim_api(
      &page_action_view()->GetVisibilityAnimationForTesting());
  auto finish_animation = [&]() {
    const base::TimeTicks now = base::TimeTicks::Now();
    anim_api.SetStartTime(now);
    anim_api.Step(now + duration);
  };

  controller->Show(kTestPageActionId);
  EXPECT_TRUE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());
  controller->OverrideText(kTestPageActionId, u"Updated");
  EXPECT_TRUE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());
  finish_animation();
  EXPECT_FALSE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());
  EXPECT_TRUE(page_action_view()->GetVisible());

  controller->OverrideText(kTestPageActionId, u"Updated again");
  EXPECT_FALSE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());
  controller->Show(kTestPageActionId);
  EXPECT_FALSE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());

  AlwaysActiveTabInterface tab2;
  auto controller2 = NewPageActionController(tab2);
  controller2->Show(kTestPageActionId);
  page_action_view()->OnNewActiveController(controller2.get());
  EXPECT_FALSE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());
  EXPECT_TRUE(page_action_view()->GetVisible());
  controller2->OverrideText(kTestPageActionId, u"Controller 2 updated");
  EXPECT_FALSE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());

  AlwaysActiveTabInterface tab3;
  auto controller3 = NewPageActionController(tab3);
  page_action_view()->OnNewActiveController(controller3.get());
  EXPECT_FALSE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());
  EXPECT_FALSE(page_action_view()->GetVisible());
  page_action_view()->OnNewActiveController(controller.get());
  EXPECT_FALSE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());
  EXPECT_TRUE(page_action_view()->GetVisible());

  controller->Hide(kTestPageActionId);
  EXPECT_TRUE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());
  finish_animation();
  EXPECT_FALSE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());
  EXPECT_FALSE(page_action_view()->GetVisible());

  controller->Show(kTestPageActionId);
  EXPECT_TRUE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());

  page_action_view()->OnNewActiveController(nullptr);
  EXPECT_FALSE(
      page_action_view()->GetVisibilityAnimationForTesting().is_animating());
  EXPECT_FALSE(page_action_view()->GetVisible());
}

TEST_F(PageActionViewTest, AnchoredMessageChipClickDestroyingViewDoesNotUaf) {
  base::MockCallback<base::RepeatingCallback<void(PageActionTrigger)>>
      click_callback;
  base::MockCallback<base::RepeatingClosure> close_callback;
  page_action_view()->SetClickCallback(click_callback.Get());
  page_action_view()->SetAnchoredMessageCloseCallback(close_callback.Get());

  AnchoredMessageBubbleView* bubble = ShowTestAnchoredMessage();
  ASSERT_TRUE(bubble);
  views::Button* chip_button =
      views::ElementTrackerViews::GetInstance()
          ->GetFirstMatchingViewAs<views::Button>(
              AnchoredMessageBubbleView::kAnchoredMessageChipId,
              views::ElementTrackerViews::GetContextForView(bubble));
  ASSERT_TRUE(chip_button);

  views::ViewTracker view_tracker(page_action_view());
  int invoke_count = 0;
  action_item()->SetInvokeActionCallback(base::BindLambdaForTesting(
      [this, &invoke_count](actions::ActionItem*,
                            actions::ActionInvocationContext) {
        ++invoke_count;
        DestroyPageActionView();
      }));

  EXPECT_CALL(click_callback, Run(PageActionTrigger::kMouse)).Times(1);
  EXPECT_CALL(close_callback, Run()).Times(1);

  views::test::ButtonTestApi(chip_button).NotifyClick(ui::test::TestEvent());

  EXPECT_EQ(invoke_count, 1);
  EXPECT_EQ(view_tracker.view(), nullptr);
  action_item()->SetInvokeActionCallback(base::DoNothing());
}

TEST_F(PageActionViewTest,
       AnchoredMessageChipClickRunsOriginalCloseCallbackWhenRebound) {
  base::MockCallback<base::RepeatingCallback<void(PageActionTrigger)>>
      click_callback;
  base::MockCallback<base::RepeatingClosure> original_close_callback;
  base::MockCallback<base::RepeatingClosure> new_close_callback;
  page_action_view()->SetClickCallback(click_callback.Get());
  page_action_view()->SetAnchoredMessageCloseCallback(
      original_close_callback.Get());

  AnchoredMessageBubbleView* bubble = ShowTestAnchoredMessage();
  ASSERT_TRUE(bubble);
  views::Button* chip_button =
      views::ElementTrackerViews::GetInstance()
          ->GetFirstMatchingViewAs<views::Button>(
              AnchoredMessageBubbleView::kAnchoredMessageChipId,
              views::ElementTrackerViews::GetContextForView(bubble));
  ASSERT_TRUE(chip_button);

  action_item()->SetInvokeActionCallback(base::BindLambdaForTesting(
      [this, &new_close_callback](actions::ActionItem*,
                                  actions::ActionInvocationContext) {
        page_action_view()->SetAnchoredMessageCloseCallback(
            new_close_callback.Get());
      }));

  EXPECT_CALL(click_callback, Run(PageActionTrigger::kMouse)).Times(1);
  EXPECT_CALL(original_close_callback, Run()).Times(1);
  EXPECT_CALL(new_close_callback, Run()).Times(0);

  views::test::ButtonTestApi(chip_button).NotifyClick(ui::test::TestEvent());

  action_item()->SetInvokeActionCallback(base::DoNothing());
  page_action_view()->SetClickCallback(base::DoNothing());
  page_action_view()->SetAnchoredMessageCloseCallback(base::DoNothing());
}

TEST_F(PageActionViewWithControllerTest, ChipSlideSnapsOnControllerSwitch) {
  base::test::ScopedFeatureList feature_list{
      features::kPageActionsElevatedToolbar};
  gfx::ScopedAnimationDurationScaleMode normal_duration(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  action_item()->SetEnabled(true);
  action_item()->SetVisible(true);
  action_item()->SetText(u"Chip");

  AlwaysActiveTabInterface tab1;
  auto controller1 = NewPageActionController(tab1);
  controller1->Show(kTestPageActionId);
  controller1->ShowSuggestionChip(kTestPageActionId, {.should_animate = true});

  AlwaysActiveTabInterface tab2;
  auto controller2 = NewPageActionController(tab2);
  controller2->Show(kTestPageActionId);

  page_action_view()->OnNewActiveController(controller1.get());
  EXPECT_FALSE(page_action_view()->is_animating_label());
  EXPECT_TRUE(page_action_view()->IsChipVisible());

  page_action_view()->OnNewActiveController(controller2.get());
  EXPECT_FALSE(page_action_view()->is_animating_label());
  EXPECT_FALSE(page_action_view()->IsChipVisible());
}

TEST_F(PageActionViewWithControllerTest,
       ChipSlideAnimatesOnControllerSwitchWhenElevatedToolbarDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kPageActionsElevatedToolbar);
  gfx::ScopedAnimationDurationScaleMode normal_duration(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  action_item()->SetEnabled(true);
  action_item()->SetVisible(true);
  action_item()->SetText(u"Chip");

  AlwaysActiveTabInterface tab1;
  auto controller1 = NewPageActionController(tab1);
  controller1->Show(kTestPageActionId);
  controller1->ShowSuggestionChip(kTestPageActionId, {.should_animate = true});

  AlwaysActiveTabInterface tab2;
  auto controller2 = NewPageActionController(tab2);
  controller2->Show(kTestPageActionId);

  page_action_view()->OnNewActiveController(controller1.get());
  EXPECT_TRUE(page_action_view()->is_animating_label());
  EXPECT_TRUE(page_action_view()->GetSlideAnimationForTesting().IsShowing());

  page_action_view()->GetSlideAnimationForTesting().End();
  ASSERT_FALSE(page_action_view()->is_animating_label());
  ASSERT_TRUE(page_action_view()->IsChipVisible());

  page_action_view()->OnNewActiveController(controller2.get());
  EXPECT_TRUE(page_action_view()->is_animating_label());
  EXPECT_TRUE(page_action_view()->GetSlideAnimationForTesting().IsClosing());
}

TEST_F(PageActionViewWithControllerTest, ChipSlideSnapsOnTabSwitch) {
  base::test::ScopedFeatureList feature_list{
      features::kPageActionsElevatedToolbar};
  gfx::ScopedAnimationDurationScaleMode normal_duration(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  action_item()->SetEnabled(true);
  action_item()->SetVisible(true);
  action_item()->SetText(u"Chip");

  FakeTabInterface tab1(/*testing_profile=*/nullptr);
  tab1.Activate();
  auto controller1 = NewPageActionController(tab1);
  page_action_view()->OnNewActiveController(controller1.get());
  controller1->Show(kTestPageActionId);
  controller1->ShowSuggestionChip(kTestPageActionId, {.should_animate = true});
  ASSERT_TRUE(page_action_view()->is_animating_label());

  FakeTabInterface tab2(/*testing_profile=*/nullptr);
  auto controller2 = NewPageActionController(tab2);
  controller2->Show(kTestPageActionId);
  controller2->ShowSuggestionChip(kTestPageActionId, {.should_animate = true});

  FakeTabInterface tab3(/*testing_profile=*/nullptr);
  auto controller3 = NewPageActionController(tab3);
  controller3->Show(kTestPageActionId);

  tab1.Deactivate();
  page_action_view()->OnNewActiveController(controller2.get());
  tab2.Activate();
  EXPECT_TRUE(page_action_view()->GetVisible());
  EXPECT_TRUE(page_action_view()->IsChipVisible());
  EXPECT_FALSE(page_action_view()->is_animating_label());

  tab2.Deactivate();
  page_action_view()->OnNewActiveController(controller3.get());
  tab3.Activate();
  EXPECT_TRUE(page_action_view()->GetVisible());
  EXPECT_FALSE(page_action_view()->IsChipVisible());
  EXPECT_FALSE(page_action_view()->is_animating_label());

  tab3.Deactivate();
  page_action_view()->OnNewActiveController(controller1.get());
  tab1.Activate();
  EXPECT_TRUE(page_action_view()->GetVisible());
  EXPECT_TRUE(page_action_view()->IsChipVisible());
  EXPECT_FALSE(page_action_view()->is_animating_label());

  controller1->HideSuggestionChip(kTestPageActionId);
  EXPECT_TRUE(page_action_view()->is_animating_label());
  EXPECT_TRUE(page_action_view()->GetSlideAnimationForTesting().IsClosing());

  page_action_view()->GetSlideAnimationForTesting().End();
  ASSERT_FALSE(page_action_view()->is_animating_label());
  ASSERT_FALSE(page_action_view()->IsChipVisible());

  controller1->ShowSuggestionChip(kTestPageActionId, {.should_animate = true});
  EXPECT_TRUE(page_action_view()->IsChipVisible());
  EXPECT_TRUE(page_action_view()->is_animating_label());
  EXPECT_TRUE(page_action_view()->GetSlideAnimationForTesting().IsShowing());
}

}  // namespace
}  // namespace page_actions
