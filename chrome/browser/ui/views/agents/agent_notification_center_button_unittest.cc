// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/views/agents/agent_conversation_summary.h"
#include "chrome/browser/ui/views/agents/agent_notification_center_button_base.h"
#include "chrome/browser/ui/views/agents/agent_notification_center_toolbar_button.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/vector_icons/vector_icons.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_variant.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/text_constants.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/throbber.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/layout_types.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

namespace agents {
namespace {

// Reads the protected running state of a Throbber's animation timer.
class ThrobberRunningState : public views::Throbber {
 public:
  static bool Get(const views::Throbber& throbber) {
    return (throbber.*&ThrobberRunningState::IsRunning)();
  }
};

class AgentNotificationCenterButtonTest : public ChromeViewsTestBase {
 protected:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    button_ = widget_->SetContentsView(
        std::make_unique<AgentNotificationCenterToolbarButton>(
            base::BindRepeating(&AgentNotificationCenterButtonTest::OnPressed,
                                base::Unretained(this)),
            base::BindRepeating(
                &AgentNotificationCenterButtonTest::OnPressStarted,
                base::Unretained(this))));
    widget_->Show();
  }

  void TearDown() override {
    button_ = nullptr;
    widget_.reset();
    ChromeViewsTestBase::TearDown();
  }

  void OnPressed() {
    ++pressed_count_;
    events_.push_back("pressed");
  }

  void OnPressStarted() {
    ++press_started_count_;
    events_.push_back("press_started");
  }

  views::Throbber* GetSpinner() {
    for (views::View* child : button_->children()) {
      if (auto* spinner = views::AsViewClass<views::Throbber>(child)) {
        return spinner;
      }
    }
    return nullptr;
  }

  ui::VectorIconModel GetStatusVectorIcon() {
    return button_->GetImageModel(views::Button::STATE_NORMAL)->GetVectorIcon();
  }

  std::unique_ptr<AgentNotificationCenterToolbarButton> DetachButton() {
    std::unique_ptr<AgentNotificationCenterToolbarButton> button =
        widget_->GetRootView()->RemoveChildViewT(button_.get());
    button_ = nullptr;
    return button;
  }

  int pressed_count_ = 0;
  int press_started_count_ = 0;
  std::vector<std::string> events_;
  std::unique_ptr<views::Widget> widget_;
  raw_ptr<AgentNotificationCenterToolbarButton> button_ = nullptr;
};

TEST_F(AgentNotificationCenterButtonTest, NeedsHumanInputTakesPriority) {
  button_->UpdateFromSummary({.needs_human_input_count = 1,
                              .unseen_failed_count = 1,
                              .unseen_finished_count = 1,
                              .ongoing_count = 1});

  EXPECT_EQ(u"Needs you", button_->GetText());
}

TEST_F(AgentNotificationCenterButtonTest,
       FailedTakesPriorityOverFinishedAndWorking) {
  button_->UpdateFromSummary({.unseen_failed_count = 1,
                              .unseen_finished_count = 1,
                              .ongoing_count = 1});

  EXPECT_EQ(u"Something went wrong", button_->GetText());
}

TEST_F(AgentNotificationCenterButtonTest, FinishedTakesPriorityOverWorking) {
  button_->UpdateFromSummary({.unseen_finished_count = 1, .ongoing_count = 1});

  EXPECT_EQ(u"1 done", button_->GetText());
}

TEST_F(AgentNotificationCenterButtonTest,
       UpdatingUnseenFinishedCountUpdatesLabel) {
  button_->UpdateFromSummary({.unseen_finished_count = 2});

  button_->UpdateFromSummary({.unseen_finished_count = 1});

  EXPECT_EQ(u"1 done", button_->GetText());
}

TEST_F(AgentNotificationCenterButtonTest, WorkingShowsOngoingCount) {
  button_->UpdateFromSummary({.ongoing_count = 3});

  EXPECT_EQ(u"3 working", button_->GetText());
}

TEST_F(AgentNotificationCenterButtonTest, UpdatingOngoingCountUpdatesLabel) {
  button_->UpdateFromSummary({.ongoing_count = 1});

  button_->UpdateFromSummary({.ongoing_count = 3});

  EXPECT_EQ(u"3 working", button_->GetText());
}

TEST_F(AgentNotificationCenterButtonTest, SetsDisplayState) {
  button_->UpdateFromSummary({.unseen_failed_count = 2});

  EXPECT_EQ(Agent::Status::kFailed, button_->GetDisplayState());
}

TEST_F(AgentNotificationCenterButtonTest, SetsTooltipToLabel) {
  button_->UpdateFromSummary({.unseen_finished_count = 1});

  EXPECT_EQ(u"1 done", button_->GetTooltipText());
}

TEST_F(AgentNotificationCenterButtonTest, SetsAccessibleNameToLabel) {
  button_->UpdateFromSummary({.unseen_finished_count = 1});

  EXPECT_EQ(u"1 done", button_->GetViewAccessibility().GetCachedName());
}

TEST_F(AgentNotificationCenterButtonTest, EmptySummaryClearsAccessibleName) {
  button_->UpdateFromSummary({.unseen_finished_count = 1});
  ASSERT_EQ(u"1 done", button_->GetViewAccessibility().GetCachedName());

  button_->UpdateFromSummary({});

  EXPECT_EQ(u"", button_->GetViewAccessibility().GetCachedName());
}

TEST_F(AgentNotificationCenterButtonTest, ShowsStatusIcon) {
  button_->UpdateFromSummary({.needs_human_input_count = 1});

  EXPECT_FALSE(button_->GetImage(views::Button::STATE_NORMAL).isNull());
}

TEST_F(AgentNotificationCenterButtonTest, NeedsHumanInputShowsErrorIcon) {
  button_->UpdateFromSummary({.needs_human_input_count = 1});

  EXPECT_EQ(&vector_icons::kErrorIcon, GetStatusVectorIcon().vector_icon());
}

TEST_F(AgentNotificationCenterButtonTest, FailedShowsErrorIcon) {
  button_->UpdateFromSummary({.unseen_failed_count = 1});

  EXPECT_EQ(&vector_icons::kErrorIcon, GetStatusVectorIcon().vector_icon());
}

TEST_F(AgentNotificationCenterButtonTest, FinishedShowsCheckCircleIcon) {
  button_->UpdateFromSummary({.unseen_finished_count = 1});

  EXPECT_EQ(&vector_icons::kCheckCircleIcon,
            GetStatusVectorIcon().vector_icon());
}

TEST_F(AgentNotificationCenterButtonTest, StatusIconUsesToolbarIconColor) {
  button_->UpdateFromSummary({.needs_human_input_count = 1});

  EXPECT_EQ(ui::ColorVariant(kColorToolbarButtonIcon),
            GetStatusVectorIcon().color());
}

TEST_F(AgentNotificationCenterButtonTest, SpinnerUsesToolbarIconColor) {
  button_->UpdateFromSummary({.ongoing_count = 1});

  ASSERT_TRUE(GetSpinner());
  EXPECT_EQ(kColorToolbarButtonIcon, GetSpinner()->GetColorId());
}

TEST_F(AgentNotificationCenterButtonTest, UsesGlicButtonBackground) {
  EXPECT_EQ(kColorToolbarGlicButtonBackgroundDefault,
            button_->GetDefaultBackgroundColorId());
}

TEST_F(AgentNotificationCenterButtonTest, EmptySummaryClearsText) {
  button_->UpdateFromSummary({.needs_human_input_count = 1});
  ASSERT_EQ(u"Needs you", button_->GetText());

  button_->UpdateFromSummary({});

  EXPECT_EQ(u"", button_->GetText());
}

TEST_F(AgentNotificationCenterButtonTest, EmptySummaryClearsIcon) {
  button_->UpdateFromSummary({.needs_human_input_count = 1});
  ASSERT_FALSE(button_->GetImage(views::Button::STATE_NORMAL).isNull());

  button_->UpdateFromSummary({});

  EXPECT_TRUE(button_->GetImage(views::Button::STATE_NORMAL).isNull());
}

TEST_F(AgentNotificationCenterButtonTest, WorkingShowsSpinner) {
  button_->UpdateFromSummary({.ongoing_count = 1});

  ASSERT_TRUE(GetSpinner());
  EXPECT_TRUE(GetSpinner()->GetVisible());
}

TEST_F(AgentNotificationCenterButtonTest, LeavingWorkingHidesSpinner) {
  button_->UpdateFromSummary({.ongoing_count = 1});

  button_->UpdateFromSummary({.unseen_finished_count = 1});

  ASSERT_TRUE(GetSpinner());
  EXPECT_FALSE(GetSpinner()->GetVisible());
}

TEST_F(AgentNotificationCenterButtonTest, WorkingStartsSpinnerAnimation) {
  button_->UpdateFromSummary({.ongoing_count = 1});

  ASSERT_TRUE(GetSpinner());
  EXPECT_TRUE(ThrobberRunningState::Get(*GetSpinner()));
}

TEST_F(AgentNotificationCenterButtonTest, LeavingWorkingStopsSpinnerAnimation) {
  button_->UpdateFromSummary({.ongoing_count = 1});

  button_->UpdateFromSummary({.unseen_finished_count = 1});

  ASSERT_TRUE(GetSpinner());
  EXPECT_FALSE(ThrobberRunningState::Get(*GetSpinner()));
}

TEST_F(AgentNotificationCenterButtonTest, HidingButtonStopsSpinnerAnimation) {
  button_->UpdateFromSummary({.ongoing_count = 1});

  button_->SetVisible(false);

  ASSERT_TRUE(GetSpinner());
  EXPECT_FALSE(ThrobberRunningState::Get(*GetSpinner()));
}

TEST_F(AgentNotificationCenterButtonTest,
       ShowingButtonRestartsSpinnerAnimation) {
  button_->UpdateFromSummary({.ongoing_count = 1});
  button_->SetVisible(false);

  button_->SetVisible(true);

  ASSERT_TRUE(GetSpinner());
  EXPECT_TRUE(ThrobberRunningState::Get(*GetSpinner()));
}

TEST_F(AgentNotificationCenterButtonTest,
       RemovingButtonFromWidgetStopsSpinnerAnimation) {
  button_->UpdateFromSummary({.ongoing_count = 1});
  views::Throbber* spinner = GetSpinner();
  ASSERT_TRUE(spinner);

  std::unique_ptr<AgentNotificationCenterToolbarButton> button = DetachButton();

  EXPECT_FALSE(ThrobberRunningState::Get(*spinner));
}

TEST_F(AgentNotificationCenterButtonTest,
       AddingButtonToWidgetRestartsSpinnerAnimation) {
  button_->UpdateFromSummary({.ongoing_count = 1});
  std::unique_ptr<AgentNotificationCenterToolbarButton> button = DetachButton();

  button_ = widget_->GetRootView()->AddChildView(std::move(button));

  ASSERT_TRUE(GetSpinner());
  EXPECT_TRUE(ThrobberRunningState::Get(*GetSpinner()));
}

TEST_F(AgentNotificationCenterButtonTest, SpinnerMatchesIconCircleSize) {
  button_->UpdateFromSummary({.ongoing_count = 1});

  widget_->LayoutRootViewIfNecessary();

  ASSERT_TRUE(GetSpinner());
  EXPECT_EQ(gfx::Size(16, 16), GetSpinner()->size());
}

TEST_F(AgentNotificationCenterButtonTest,
       UpdatingStatusKeepsBoxLayoutPreferredSizeInSync) {
  views::View* container =
      widget_->GetRootView()->AddChildView(std::make_unique<views::View>());
  container->SetLayoutManager(std::make_unique<views::BoxLayout>());
  AgentNotificationCenterToolbarButton* button = container->AddChildView(
      std::make_unique<AgentNotificationCenterToolbarButton>(
          views::Button::PressedCallback(), base::DoNothing()));
  button->UpdateFromSummary({.needs_human_input_count = 1});

  container->SizeToPreferredSize();
  views::test::RunScheduledLayout(container);

  EXPECT_EQ(container->GetPreferredSize(views::SizeBounds(500, 34)),
            container->GetPreferredSize());
}

TEST_F(AgentNotificationCenterButtonTest, PlacesIconBeforeLabel) {
  EXPECT_EQ(gfx::ALIGN_LEFT, button_->GetHorizontalAlignment());
}

TEST_F(AgentNotificationCenterButtonTest, ClickRunsPressedCallback) {
  views::test::ButtonTestApi(button_).NotifyClick(
      ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
                     base::TimeTicks::Now(), ui::EF_LEFT_MOUSE_BUTTON,
                     ui::EF_LEFT_MOUSE_BUTTON));

  EXPECT_EQ(1, pressed_count_);
}

TEST_F(AgentNotificationCenterButtonTest, MousePressRunsPressStartedCallback) {
  button_->OnMousePressed(
      ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
                     base::TimeTicks::Now(), ui::EF_LEFT_MOUSE_BUTTON,
                     ui::EF_LEFT_MOUSE_BUTTON));

  EXPECT_EQ(1, press_started_count_);
}

TEST_F(AgentNotificationCenterButtonTest, TapDownRunsPressStartedCallback) {
  ui::GestureEvent event(
      0, 0, 0, base::TimeTicks::Now(),
      ui::GestureEventDetails(ui::EventType::kGestureTapDown));

  button_->OnGestureEvent(&event);

  EXPECT_EQ(1, press_started_count_);
}

TEST_F(AgentNotificationCenterButtonTest,
       OtherGestureDoesNotRunPressStartedCallback) {
  ui::GestureEvent event(
      0, 0, 0, base::TimeTicks::Now(),
      ui::GestureEventDetails(ui::EventType::kGestureTapCancel));

  button_->OnGestureEvent(&event);

  EXPECT_EQ(0, press_started_count_);
}

TEST_F(AgentNotificationCenterButtonTest, PressStartedRunsBeforePressed) {
  const gfx::Point point = button_->GetLocalBounds().CenterPoint();
  button_->OnMousePressed(ui::MouseEvent(
      ui::EventType::kMousePressed, point, point, base::TimeTicks::Now(),
      ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON));

  button_->OnMouseReleased(ui::MouseEvent(
      ui::EventType::kMouseReleased, point, point, base::TimeTicks::Now(),
      ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON));

  EXPECT_EQ((std::vector<std::string>{"press_started", "pressed"}), events_);
}

}  // namespace
}  // namespace agents
