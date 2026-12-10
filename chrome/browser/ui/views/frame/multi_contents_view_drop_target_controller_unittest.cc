// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/frame/multi_contents_view_drop_target_controller.h"

#include <memory>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/i18n/rtl.h"
#include "base/i18n/test/scoped_rtl_for_testing.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/views/frame/multi_contents_drop_target_view.h"
#include "chrome/browser/ui/views/tabs/dragging/drag_session_data.h"
#include "chrome/browser/ui/views/tabs/dragging/test/mock_tab_drag_context.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/common/drop_data.h"
#include "extensions/buildflags/buildflags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/clipboard/clipboard_url_info.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/compositor/layer_tree_owner.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/views/view_class_properties.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

using DropSide = MultiContentsDropTargetView::DropSide;
using ::base::i18n::ScopedRTLForTesting;

constexpr gfx::Size kMultiContentsViewSize(500, 500);
constexpr gfx::Point kDragPointForLeftDropTargetShow(
    1,
    kMultiContentsViewSize.height() * 0.5);
constexpr gfx::Point kDragPointForRightDropTargetShow(
    kMultiContentsViewSize.width() - 1,
    kMultiContentsViewSize.height() * 0.5);
constexpr gfx::Point kDragPointForBottomDropTargetShow(
    kMultiContentsViewSize.width() * 0.5,
    kMultiContentsViewSize.height());
constexpr gfx::Point kDragPointForLeftNudgeShow(
    kMultiContentsViewSize.width() * 0.39,
    kMultiContentsViewSize.height() * 0.5);
constexpr gfx::Point kDragPointForRightNudgeShow(
    kMultiContentsViewSize.width() * 0.61,
    kMultiContentsViewSize.height() * 0.5);
constexpr gfx::Point kDragPointForBottomNudgeShow(
    kMultiContentsViewSize.width() * 0.5,
    kMultiContentsViewSize.height() * 0.61);
constexpr gfx::Point kDragPointForLeftNudgeHide(
    kMultiContentsViewSize.width() * 0.41,
    kMultiContentsViewSize.height() * 0.5);
constexpr gfx::Point kDragPointForRightNudgeHide(
    kMultiContentsViewSize.width() * 0.59,
    kMultiContentsViewSize.height() * 0.5);
constexpr gfx::Point kDragPointForBottomNudgeHide(
    kMultiContentsViewSize.width() * 0.5,
    kMultiContentsViewSize.height() * 0.59);
constexpr gfx::Point kDragPointForHiddenTargets(250, 250);

constexpr base::TimeDelta kHideDropTargetDelay = base::Milliseconds(100);
constexpr base::TimeDelta kDropTargetAnimationDuration =
    base::Milliseconds(450);
constexpr base::TimeDelta kShowNudgeDelay = base::Milliseconds(1000);

constexpr char kNudgeUsedUserActionName[] = "Tabs.SplitView.NudgeUsed";
constexpr char kNudgeShownUserActionName[] = "Tabs.SplitView.NudgeShown";

content::DropData ValidUrlDropData() {
  content::DropData valid_url_data;
  valid_url_data.url_infos = {
      ui::ClipboardUrlInfo(GURL("https://mail.google.com"), u"")};
  return valid_url_data;
}

class MockDropDelegate
    : public MultiContentsViewDropTargetController::DropDelegate {
 public:
  MOCK_METHOD(bool,
              HandleLinkDrop,
              (DropSide, const ui::DropTargetEvent&),
              (override));
  MOCK_METHOD(void,
              HandleTabDrop,
              (DropSide, TabDragTarget::DragController&),
              (override));
  MOCK_METHOD(void, OnDragEntered, (const ui::DropTargetEvent& event));
};

class MockTabDragController : public TabDragTarget::DragController {
 public:
  MOCK_METHOD(std::unique_ptr<tabs::TabModel>,
              DetachTabAtForInsertion,
              (int drag_idx),
              (override));
  MOCK_METHOD(const DragSessionData&, GetSessionData, (), (const, override));
  MOCK_METHOD(const TabDragContext*, GetAttachedContext, (), (const, override));
};

class MultiContentsViewDropTargetControllerTest : public ChromeViewsTestBase {
 public:
  MultiContentsViewDropTargetControllerTest() = default;
  ~MultiContentsViewDropTargetControllerTest() override = default;

  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    prefers_reduced_motion_reset_ =
        gfx::AnimationTestApi::SetPrefersReducedMotionForTesting(false);
    SetAnimationModeForTesting(
        gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
    scoped_rtl_.emplace(false);
    multi_contents_view_ = std::make_unique<views::View>();
    drop_target_view_ = multi_contents_view_->AddChildView(
        std::make_unique<MultiContentsDropTargetView>());
    drop_target_view_->SetVisible(false);
    prefs_ = std::make_unique<TestingPrefServiceSimple>();
    prefs_->registry()->RegisterIntegerPref(
        prefs::kSplitViewDragAndDropNudgeShownCount, 0);
    prefs_->registry()->RegisterIntegerPref(
        prefs::kSplitViewDragAndDropNudgeUsedCount, 0);
    controller_ = std::make_unique<MultiContentsViewDropTargetController>(
        *drop_target_view_, drop_delegate_, prefs(), nullptr);
    multi_contents_view_->SetSize(kMultiContentsViewSize);

    session_data_.tab_drag_data_ = {
        TabDragData(&tab_drag_context_, &tab_view_),
    };
    session_data_.tab_drag_data_[0].attached_view = &tab_view_;
    EXPECT_CALL(mock_tab_drag_controller_, GetSessionData)
        .WillRepeatedly(testing::ReturnRef(session_data_));
  }

  void TearDown() override {
    controller_.reset();
    drop_target_view_ = nullptr;
    multi_contents_view_ = nullptr;
    animation_mode_reset_.reset();
    prefers_reduced_motion_reset_.reset();
    scoped_rtl_.reset();
    ChromeViewsTestBase::TearDown();
  }

  void ResetController() { controller_.reset(); }

  void SetAnimationModeForTesting(
      gfx::Animation::RichAnimationRenderMode mode) {
    animation_mode_reset_.reset();
    animation_mode_reset_ =
        gfx::AnimationTestApi::SetRichAnimationRenderMode(mode);
  }

  MultiContentsViewDropTargetController& controller() { return *controller_; }
  MultiContentsDropTargetView& drop_target_view() { return *drop_target_view_; }
  PrefService* prefs() { return prefs_.get(); }

  // Fast forwards by an arbitrary time to ensure timed events are executed.
  void FastForward(base::TimeDelta amount) {
    task_environment()->FastForwardBy(amount);
  }

  void DragURLTo(const gfx::Point& point) {
    controller().OnWebContentsDragUpdate(ValidUrlDropData(), point, false);
  }

  void DragTabTo(const gfx::Point& point) {
    controller().OnTabDragUpdated(mock_tab_drag_controller_, point);
  }

  void DropLink(DropSide side) {
    ASSERT_TRUE(drop_target_view().GetVisible());
    const GURL url("https://www.google.com");
    ui::OSExchangeData drop_data;
    drop_data.SetURL(url, u"Google");
    const ui::DropTargetEvent drop_event(
        drop_data, gfx::PointF(), gfx::PointF(), ui::DragDropTypes::DRAG_LINK);
    EXPECT_CALL(drop_delegate(), HandleLinkDrop(side, testing::_))
        .WillOnce(testing::Return(true));
    views::View::DropCallback callback =
        controller().GetDropCallback(drop_event);
    ui::mojom::DragOperation output_op = ui::mojom::DragOperation::kNone;
    std::unique_ptr<ui::LayerTreeOwner> drag_image;
    std::move(callback).Run(drop_event, output_op, std::move(drag_image));
  }

  // Returns a point that will show the regular drop target and nudge.
  gfx::Point DragPointForDropTargetShow(DropSide side, bool rtl) {
    switch (side) {
      case DropSide::START:
        return rtl ? kDragPointForRightDropTargetShow
                   : kDragPointForLeftDropTargetShow;
      case DropSide::END:
        return rtl ? kDragPointForLeftDropTargetShow
                   : kDragPointForRightDropTargetShow;
      case DropSide::BOTTOM:
        return kDragPointForBottomDropTargetShow;
      default:
        NOTREACHED();
    }
  }

  // Tests that moving between nudge trigger zones properly hides and reopens
  // the nudge on the correct side. Bottom side should still show a full drop
  // target.
  void TestMoveBetweenNudgeZones(bool rtl) {
    scoped_rtl_.emplace(rtl);

    // Drag to the start of the screen should show the nudge on the start side.
    DragURLTo(DragPointForDropTargetShow(DropSide::START, rtl));
    EXPECT_FALSE(drop_target_view().GetVisible());
    FastForward(kShowNudgeDelay);
    EXPECT_TRUE(drop_target_view().GetVisible());
    EXPECT_EQ(drop_target_view().side().value(), DropSide::START);
    EXPECT_EQ(drop_target_view().state().value(),
              MultiContentsDropTargetView::DropTargetState::kNudge);

    FastForward(kDropTargetAnimationDuration);
    EXPECT_FALSE(drop_target_view().animation_for_testing().is_animating());

    // Drag to the end of the screen should show the nudge on the end side.
    DragURLTo(DragPointForDropTargetShow(DropSide::END, rtl));
    EXPECT_TRUE(drop_target_view().IsClosing());
    FastForward(kDropTargetAnimationDuration);
    EXPECT_FALSE(drop_target_view().GetVisible());
    FastForward(kShowNudgeDelay - kDropTargetAnimationDuration);
    EXPECT_TRUE(drop_target_view().GetVisible());
    EXPECT_EQ(drop_target_view().side().value(), DropSide::END);
    EXPECT_EQ(drop_target_view().state().value(),
              MultiContentsDropTargetView::DropTargetState::kNudge);
  }

  // Tests that dragging a link between drop targets properly hides and reopens
  // the drop targets on the correct side.
  void TestMoveLinkBetweenDropTargets(bool rtl) {
    scoped_rtl_.emplace(rtl);
    prefs()->SetInteger(prefs::kSplitViewDragAndDropNudgeUsedCount,
                        MultiContentsViewDropTargetController::kNudgeUsedLimit);

    // Drag to the start of the screen should show the drop target on the start
    // side.
    DragURLTo(DragPointForDropTargetShow(DropSide::START, rtl));
    EXPECT_FALSE(drop_target_view().GetVisible());
    FastForward(MultiContentsViewDropTargetController::kShowDropTargetDelay);
    EXPECT_TRUE(drop_target_view().GetVisible());
    EXPECT_EQ(drop_target_view().side().value(), DropSide::START);
    EXPECT_EQ(drop_target_view().state().value(),
              MultiContentsDropTargetView::DropTargetState::kFull);

    FastForward(kDropTargetAnimationDuration);
    EXPECT_FALSE(drop_target_view().animation_for_testing().is_animating());

    // Drag to the end of the screen should show the drop target on the end
    // side.
    DragURLTo(DragPointForDropTargetShow(DropSide::END, rtl));
    EXPECT_TRUE(drop_target_view().IsClosing());
    FastForward(kDropTargetAnimationDuration);
    EXPECT_FALSE(drop_target_view().GetVisible());
    FastForward(MultiContentsViewDropTargetController::kShowDropTargetDelay -
                kDropTargetAnimationDuration);
    EXPECT_TRUE(drop_target_view().GetVisible());
    EXPECT_EQ(drop_target_view().side().value(), DropSide::END);
    EXPECT_EQ(drop_target_view().state().value(),
              MultiContentsDropTargetView::DropTargetState::kFull);
  }

  // Tests that dragging a tab between drop targets properly hides and reopens
  // the drop targets on the correct side.
  void TestMoveTabBetweenDropTargets(bool rtl) {
    scoped_rtl_.emplace(rtl);

    // Drag to the start of the screen should show the drop target on the start
    // side.
    DragTabTo(DragPointForDropTargetShow(DropSide::START, rtl));
    EXPECT_FALSE(drop_target_view().GetVisible());
    FastForward(MultiContentsViewDropTargetController::kShowDropTargetDelay);
    EXPECT_TRUE(drop_target_view().GetVisible());
    EXPECT_EQ(drop_target_view().side().value(), DropSide::START);
    EXPECT_EQ(drop_target_view().state().value(),
              MultiContentsDropTargetView::DropTargetState::kFull);

    FastForward(kDropTargetAnimationDuration);
    EXPECT_FALSE(drop_target_view().animation_for_testing().is_animating());

    // Dragging near the bottom edge of the screen should show the drop target
    // on the bottom side.
    DragTabTo(DragPointForDropTargetShow(DropSide::BOTTOM, rtl));
    EXPECT_TRUE(drop_target_view().IsClosing());
    FastForward(kDropTargetAnimationDuration);
    EXPECT_FALSE(drop_target_view().GetVisible());
    FastForward(MultiContentsViewDropTargetController::kShowDropTargetDelay -
                kDropTargetAnimationDuration);
    EXPECT_TRUE(drop_target_view().GetVisible());
    EXPECT_EQ(drop_target_view().side().value(), DropSide::BOTTOM);
    EXPECT_EQ(drop_target_view().state().value(),
              MultiContentsDropTargetView::DropTargetState::kFull);

    FastForward(kDropTargetAnimationDuration);
    EXPECT_FALSE(drop_target_view().animation_for_testing().is_animating());

    // Drag to the end of the screen should show the drop target on the end
    // side.
    DragTabTo(DragPointForDropTargetShow(DropSide::END, rtl));
    EXPECT_TRUE(drop_target_view().IsClosing());
    FastForward(kDropTargetAnimationDuration);
    EXPECT_FALSE(drop_target_view().GetVisible());
    FastForward(MultiContentsViewDropTargetController::kShowDropTargetDelay -
                kDropTargetAnimationDuration);
    EXPECT_TRUE(drop_target_view().GetVisible());
    EXPECT_EQ(drop_target_view().side().value(), DropSide::END);
    EXPECT_EQ(drop_target_view().state().value(),
              MultiContentsDropTargetView::DropTargetState::kFull);
  }

  MockDropDelegate& drop_delegate() { return drop_delegate_; }

 private:
  MockDropDelegate drop_delegate_;
  MockTabDragController mock_tab_drag_controller_;
  DragSessionData session_data_;
  views::View tab_view_;
  MockTabDragContext tab_drag_context_;
  std::unique_ptr<MultiContentsViewDropTargetController> controller_;
  std::unique_ptr<views::View> multi_contents_view_;
  raw_ptr<MultiContentsDropTargetView> drop_target_view_;
  std::unique_ptr<TestingPrefServiceSimple> prefs_;
  gfx::AnimationTestApi::PrefersReducedMotionResetter
      prefers_reduced_motion_reset_;
  std::optional<gfx::AnimationTestApi::RenderModeResetter>
      animation_mode_reset_;
  std::optional<base::i18n::ScopedRTLForTesting> scoped_rtl_;
};

struct DropSideRTL {
  DropSide side;
  bool rtl;
};

class MultiContentsViewDropTargetControllerParamTest
    : public MultiContentsViewDropTargetControllerTest,
      public testing::WithParamInterface<DropSideRTL> {
 public:
  void SetUp() override {
    MultiContentsViewDropTargetControllerTest::SetUp();
    scoped_rtl_.emplace(GetParam().rtl);
  }

  void DropLink() {
    MultiContentsViewDropTargetControllerTest::DropLink(GetParam().side);
  }

  gfx::Point DragPointForDropTargetShow(DropSideRTL param = GetParam()) {
    auto [side, rtl] = param;
    return MultiContentsViewDropTargetControllerTest::
        DragPointForDropTargetShow(side, rtl);
  }

  // Returns a point just inside the range for showing the nudge.
  gfx::Point DragPointForNudgeShow(DropSideRTL param = GetParam()) {
    auto [side, rtl] = param;
    switch (side) {
      case DropSide::START:
        return rtl ? kDragPointForRightNudgeShow : kDragPointForLeftNudgeShow;
      case DropSide::END:
        return rtl ? kDragPointForLeftNudgeShow : kDragPointForRightNudgeShow;
      case DropSide::BOTTOM:
        return kDragPointForBottomNudgeShow;
      default:
        NOTREACHED();
    }
  }

  // Returns a point past the range for showing the nudge.
  gfx::Point DragPointForNudgeHide(DropSideRTL param = GetParam()) {
    auto [side, rtl] = param;
    switch (side) {
      case DropSide::START:
        return rtl ? kDragPointForRightNudgeHide : kDragPointForLeftNudgeHide;
      case DropSide::END:
        return rtl ? kDragPointForLeftNudgeHide : kDragPointForRightNudgeHide;
      case DropSide::BOTTOM:
        return kDragPointForBottomNudgeHide;
      default:
        NOTREACHED();
    }
  }

  // Tests that the nudge is shown a limited amount of times. If start_new_drag
  // is true, starts a new drag after each nudge, otherwise just drags the link
  // back to the center of the screen.
  void TestNudgeShownLimit(bool start_new_drag) {
    auto reset_nudge = [&]() {
      if (start_new_drag) {
        controller().OnWebContentsDragEnded();
      } else {
        DragURLTo(kDragPointForHiddenTargets);
      }
    };

    base::UserActionTester user_action_tester;
    ASSERT_EQ(0, user_action_tester.GetActionCount(kNudgeShownUserActionName));
    ASSERT_EQ(0,
              prefs()->GetInteger(prefs::kSplitViewDragAndDropNudgeShownCount));

    // Show the nudge the first kNudgeShownLimit times.
    for (int expected_count = 1;
         expected_count <=
         MultiContentsViewDropTargetController::kNudgeShownLimit;
         ++expected_count) {
      DragURLTo(DragPointForDropTargetShow());
      FastForward(kShowNudgeDelay);
      EXPECT_TRUE(drop_target_view().GetVisible());
      EXPECT_EQ(drop_target_view().state().value(),
                MultiContentsDropTargetView::DropTargetState::kNudge);
      EXPECT_EQ(expected_count,
                user_action_tester.GetActionCount(kNudgeShownUserActionName));

      reset_nudge();
      FastForward(kHideDropTargetDelay + kDropTargetAnimationDuration);
      EXPECT_FALSE(drop_target_view().GetVisible());
      EXPECT_EQ(
          expected_count,
          prefs()->GetInteger(prefs::kSplitViewDragAndDropNudgeShownCount));
    }

    // Afterwards, the nudge should not be shown.
    DragURLTo(DragPointForDropTargetShow());
    FastForward(MultiContentsViewDropTargetController::kShowDropTargetDelay);
    EXPECT_TRUE(drop_target_view().GetVisible());
    EXPECT_EQ(drop_target_view().state().value(),
              MultiContentsDropTargetView::DropTargetState::kFull);
    EXPECT_EQ(MultiContentsViewDropTargetController::kNudgeShownLimit,
              user_action_tester.GetActionCount(kNudgeShownUserActionName));

    reset_nudge();
    FastForward(kHideDropTargetDelay + kDropTargetAnimationDuration);
    EXPECT_FALSE(drop_target_view().GetVisible());
    EXPECT_EQ(MultiContentsViewDropTargetController::kNudgeShownLimit,
              prefs()->GetInteger(prefs::kSplitViewDragAndDropNudgeShownCount));
  }

  std::optional<ScopedRTLForTesting> scoped_rtl_;
};

INSTANTIATE_TEST_SUITE_P(DropSideRTL,
                         MultiContentsViewDropTargetControllerParamTest,
                         testing::Values(DropSideRTL{DropSide::START, false},
                                         DropSideRTL{DropSide::START, true},
                                         DropSideRTL{DropSide::END, false},
                                         DropSideRTL{DropSide::END, true},
                                         DropSideRTL{DropSide::BOTTOM, false}));

// Tests that the drop target is hidden when the active tab changes.
TEST_P(MultiContentsViewDropTargetControllerParamTest,
       HidesTargetWhenActiveTabChanges) {
  // Show the drop target first.
  DragTabTo(DragPointForDropTargetShow());
  FastForward(MultiContentsViewDropTargetController::kShowDropTargetDelay);
  EXPECT_TRUE(drop_target_view().GetVisible());

  TestTabStripModelDelegate delegate;
  TabStripModel tab_strip_model(&delegate, nullptr);

  TabStripSelectionChange selection;
  selection.new_state.SetActiveTab(tabs::TabHandle(1));

  controller().OnTabStripModelChanged(
      &tab_strip_model,
      TabStripModelChange(TabStripModelChange::SelectionOnly()), selection);
  FastForward(kDropTargetAnimationDuration);

  // The drop target should be hidden.
  EXPECT_FALSE(drop_target_view().GetVisible());
}

// Tests that the drop target is hidden when dragging more than one tab.
TEST_P(MultiContentsViewDropTargetControllerParamTest,
       OnTabDragUpdated_HidesTargetWhenDraggingMultipleTabs) {
  MockTabDragController mock_tab_drag_controller;
  DragSessionData session_data;
  views::View tab1;
  views::View tab2;
  MockTabDragContext tab_drag_context;
  session_data.tab_drag_data_ = {
      TabDragData(&tab_drag_context, &tab1),
      TabDragData(&tab_drag_context, &tab2),
  };
  session_data.tab_drag_data_[0].attached_view = &tab1;
  session_data.tab_drag_data_[1].attached_view = &tab2;

  // Simulate showing the drop target first.
  DragTabTo(DragPointForDropTargetShow());
  FastForward(MultiContentsViewDropTargetController::kShowDropTargetDelay);
  EXPECT_TRUE(drop_target_view().GetVisible());

  // Dragging multiple tabs should immediately hide it.
  EXPECT_CALL(mock_tab_drag_controller, GetSessionData)
      .WillRepeatedly(testing::ReturnRef(session_data));
  controller().OnTabDragUpdated(mock_tab_drag_controller,
                                DragPointForDropTargetShow());
  FastForward(kHideDropTargetDelay + kDropTargetAnimationDuration);
  EXPECT_FALSE(drop_target_view().GetVisible());
}

// Tests that the drop target is hidden when dragging a group.
TEST_P(MultiContentsViewDropTargetControllerParamTest,
       OnTabDragUpdated_HidesTargetWhenDraggingGroup) {
  MockTabDragController mock_tab_drag_controller;
  DragSessionData session_data;
  views::View tab1;
  MockTabDragContext tab_drag_context;
  session_data.tab_drag_data_ = {
      TabDragData(&tab_drag_context, &tab1),
  };
  session_data.tab_drag_data_[0].attached_view = &tab1;
  session_data.dragging_groups.insert(tab_groups::TabGroupId::GenerateNew());

  // Simulate showing the drop target first.
  DragTabTo(DragPointForDropTargetShow());
  FastForward(MultiContentsViewDropTargetController::kShowDropTargetDelay);
  EXPECT_TRUE(drop_target_view().GetVisible());

  // Dragging the group tabs should immediately hide it.
  EXPECT_CALL(mock_tab_drag_controller, GetSessionData)
      .WillRepeatedly(testing::ReturnRef(session_data));
  controller().OnTabDragUpdated(mock_tab_drag_controller,
                                DragPointForDropTargetShow());
  FastForward(kHideDropTargetDelay + kDropTargetAnimationDuration);
  EXPECT_FALSE(drop_target_view().GetVisible());
}

// Tests that the drag updated event is handled correctly for a single tab.
TEST_P(MultiContentsViewDropTargetControllerParamTest,
       OnTabDragUpdated_ShowsAndHidesTargetWhenDraggingSingleTab) {
  MockTabDragController mock_tab_drag_controller;
  DragSessionData session_data;
  views::View tab1;
  MockTabDragContext tab_drag_context;
  session_data.tab_drag_data_ = {
      TabDragData(&tab_drag_context, &tab1),
  };
  session_data.tab_drag_data_[0].attached_view = &tab1;
  EXPECT_CALL(mock_tab_drag_controller, GetSessionData)
      .WillRepeatedly(testing::ReturnRef(session_data));

  controller().OnTabDragUpdated(mock_tab_drag_controller,
                                DragPointForDropTargetShow());
  FastForward(MultiContentsViewDropTargetController::kShowDropTargetDelay);
  EXPECT_TRUE(drop_target_view().GetVisible());
  EXPECT_EQ(drop_target_view().side().value(), GetParam().side);

  // Move the drag back to the center to hide the drop target.
  controller().OnTabDragUpdated(mock_tab_drag_controller,
                                kDragPointForHiddenTargets);
  FastForward(kHideDropTargetDelay + kDropTargetAnimationDuration);
  EXPECT_FALSE(drop_target_view().GetVisible());
}

// Tests that the drop target is hidden when the drag exits the view.
TEST_P(MultiContentsViewDropTargetControllerParamTest, OnTabDragExited) {
  // First, show the drop target.
  DragTabTo(DragPointForDropTargetShow());
  FastForward(MultiContentsViewDropTargetController::kShowDropTargetDelay);
  EXPECT_TRUE(drop_target_view().GetVisible());

  // Exiting the drag should hide it.
  controller().OnTabDragExited(gfx::Point());
  FastForward(kHideDropTargetDelay + kDropTargetAnimationDuration);
  EXPECT_FALSE(drop_target_view().GetVisible());
}

// Tests that the drop target is hidden when the drag ends.
TEST_P(MultiContentsViewDropTargetControllerParamTest, OnTabDragEnded) {
  // First, show the drop target.
  DragTabTo(DragPointForDropTargetShow());
  FastForward(MultiContentsViewDropTargetController::kShowDropTargetDelay);
  EXPECT_TRUE(drop_target_view().GetVisible());

  // Ending the drag should hide it.
  controller().OnTabDragEnded();
  FastForward(kHideDropTargetDelay + kDropTargetAnimationDuration);
  EXPECT_FALSE(drop_target_view().GetVisible());
}

// Tests that the drop target timer is cancelled when a tab drag is not in the
// "drop area".
TEST_P(MultiContentsViewDropTargetControllerParamTest,
       OnTabDragUpdated_HideDropTargetOnOutOfBounds) {
  MockTabDragController mock_tab_drag_controller;
  DragSessionData session_data;
  views::View tab1;
  MockTabDragContext tab_drag_context;
  session_data.tab_drag_data_ = {
      TabDragData(&tab_drag_context, &tab1),
  };
  session_data.tab_drag_data_[0].attached_view = &tab1;
  EXPECT_CALL(mock_tab_drag_controller, GetSessionData)
      .WillRepeatedly(testing::ReturnRef(session_data));

  controller().OnTabDragUpdated(mock_tab_drag_controller,
                                DragPointForDropTargetShow());
  FastForward(MultiContentsViewDropTargetController::kShowDropTargetDelay);
  EXPECT_TRUE(drop_target_view().GetVisible());

  controller().OnTabDragUpdated(mock_tab_drag_controller,
                                kDragPointForHiddenTargets);
  FastForward(kHideDropTargetDelay + kDropTargetAnimationDuration);
  EXPECT_FALSE(drop_target_view().GetVisible());
}

// Tests that CanDropTab returns true only when the drop target is visible.
TEST_P(MultiContentsViewDropTargetControllerParamTest, CanDropTab) {
  // Target is initially not visible.
  EXPECT_FALSE(controller().CanDropTab());

  // Show the drop target by simulating a tab drag.
  DragTabTo(DragPointForDropTargetShow());
  FastForward(MultiContentsViewDropTargetController::kShowDropTargetDelay);
  EXPECT_TRUE(drop_target_view().GetVisible());

  // Now, CanDropTab should be true.
  EXPECT_TRUE(controller().CanDropTab());
}

// Tests that the destruction callback is fired when the controller is
// destroyed.
TEST_F(MultiContentsViewDropTargetControllerTest, RegisterWillDestroyCallback) {
  bool callback_fired = false;
  auto subscription = controller().RegisterWillDestroyCallback(
      base::BindOnce([](bool* fired) { *fired = true; }, &callback_fired));
  EXPECT_FALSE(callback_fired);

  // Resetting the controller unique_ptr will destroy it.
  ResetController();
  EXPECT_TRUE(callback_fired);
}

TEST_P(MultiContentsViewDropTargetControllerParamTest, ShowAndHideNudge) {
  if (GetParam().side == DropSide::BOTTOM) {
    // Nudge state only shows on the left/right sides.
    GTEST_SKIP();
  }

  // Drag to the start of the screen should show the nudge on the start side.
  DragURLTo(DragPointForDropTargetShow());
  EXPECT_FALSE(drop_target_view().GetVisible());
  FastForward(kShowNudgeDelay);
  EXPECT_TRUE(drop_target_view().GetVisible());
  EXPECT_EQ(drop_target_view().side().value(), GetParam().side);
  EXPECT_EQ(drop_target_view().state().value(),
            MultiContentsDropTargetView::DropTargetState::kNudge);

  FastForward(kDropTargetAnimationDuration);

  // Dragging within 40% of the edge should not hide the target.
  DragURLTo(DragPointForNudgeShow());
  EXPECT_FALSE(drop_target_view().IsClosing());
  EXPECT_TRUE(drop_target_view().GetVisible());
  EXPECT_EQ(drop_target_view().side().value(), GetParam().side);
  EXPECT_EQ(drop_target_view().state().value(),
            MultiContentsDropTargetView::DropTargetState::kNudge);

  // Dragging past 40% of the edge should hide the target.
  DragURLTo(DragPointForNudgeHide());
  EXPECT_TRUE(drop_target_view().IsClosing());
  FastForward(kDropTargetAnimationDuration);
  EXPECT_FALSE(drop_target_view().GetVisible());
}

// Tests that there is a strip at the bottom of the web contents that doesn't
// trigger the drop target nudge, so that we still allow for autoscrolling when
// dragging a link.
TEST_F(MultiContentsViewDropTargetControllerTest, LinkDragScrolling) {
  DragURLTo(gfx::Point(kMultiContentsViewSize.width() * 0.5,
                       kMultiContentsViewSize.height() - 1));
  FastForward(MultiContentsViewDropTargetController::kShowDropTargetDelay);
  EXPECT_FALSE(drop_target_view().GetVisible());
}

// Tests that the bottom drop target is enabled for tab dragging.
TEST_F(MultiContentsViewDropTargetControllerTest, BottomDropTargetTab) {
  DragTabTo(DragPointForDropTargetShow(DropSide::BOTTOM, false));
  FastForward(MultiContentsViewDropTargetController::kShowDropTargetDelay);
  EXPECT_TRUE(drop_target_view().GetVisible());
}

// Tests that link dragging does not show a bottom drop target.
TEST_F(MultiContentsViewDropTargetControllerTest, BottomDropTargetLink) {
  DragURLTo(DragPointForDropTargetShow(DropSide::BOTTOM, false));
  FastForward(MultiContentsViewDropTargetController::kShowDropTargetDelay);
  EXPECT_FALSE(drop_target_view().GetVisible());
}

TEST_F(MultiContentsViewDropTargetControllerTest, MoveBetweenNudgeZones) {
  TestMoveBetweenNudgeZones(false);
}

TEST_F(MultiContentsViewDropTargetControllerTest, MoveBetweenNudgeZonesRTL) {
  TestMoveBetweenNudgeZones(true);
}

TEST_F(MultiContentsViewDropTargetControllerTest, MoveLinkBetweenDropTargets) {
  TestMoveLinkBetweenDropTargets(false);
}

TEST_F(MultiContentsViewDropTargetControllerTest,
       MoveLinkBetweenDropTargetsRTL) {
  TestMoveLinkBetweenDropTargets(true);
}

TEST_F(MultiContentsViewDropTargetControllerTest, MoveTabBetweenDropTargets) {
  TestMoveTabBetweenDropTargets(false);
}

TEST_F(MultiContentsViewDropTargetControllerTest,
       MoveTabBetweenDropTargetsRTL) {
  TestMoveTabBetweenDropTargets(true);
}

// Tests that the nudge is shown a limited amount of times.
TEST_P(MultiContentsViewDropTargetControllerParamTest, NudgeShownLimit) {
  if (GetParam().side == DropSide::BOTTOM) {
    // Nudge state only shows on the left/right sides.
    GTEST_SKIP();
  }

  TestNudgeShownLimit(true);
}

// Tests that multiple nudges within the same drag count independently towards
// the limit.
TEST_P(MultiContentsViewDropTargetControllerParamTest,
       NudgeShownLimitSingleDrag) {
  if (GetParam().side == DropSide::BOTTOM) {
    // Nudge state only shows on the left/right sides.
    GTEST_SKIP();
  }

  TestNudgeShownLimit(false);
}

// Tests that if the nudge is no longer shown after using the drop zone a
// certain number of times.
TEST_P(MultiContentsViewDropTargetControllerParamTest, NudgeUsedLimit) {
  if (GetParam().side == DropSide::BOTTOM) {
    // Nudge state only shows on the left/right sides.
    GTEST_SKIP();
  }

  base::UserActionTester user_action_tester;
  ASSERT_EQ(0, user_action_tester.GetActionCount(kNudgeUsedUserActionName));
  ASSERT_EQ(0, prefs()->GetInteger(prefs::kSplitViewDragAndDropNudgeUsedCount));

  // The first kNudgeUsedLimit drags should show the nudge.
  for (int expected_count = 1;
       expected_count <= MultiContentsViewDropTargetController::kNudgeUsedLimit;
       ++expected_count) {
    DragURLTo(DragPointForDropTargetShow());
    FastForward(kShowNudgeDelay);
    EXPECT_TRUE(drop_target_view().GetVisible());
    EXPECT_EQ(drop_target_view().state().value(),
              MultiContentsDropTargetView::DropTargetState::kNudge);

    const ui::DropTargetEvent event(ui::OSExchangeData(), gfx::PointF(),
                                    gfx::PointF(),
                                    ui::DragDropTypes::DRAG_LINK);
    controller().OnDragEntered(event);
    EXPECT_EQ(drop_target_view().state().value(),
              MultiContentsDropTargetView::DropTargetState::kNudgeToFull);

    DropLink();
    FastForward(kHideDropTargetDelay + kDropTargetAnimationDuration);
    EXPECT_FALSE(drop_target_view().GetVisible());
    EXPECT_EQ(expected_count,
              user_action_tester.GetActionCount(kNudgeUsedUserActionName));
    EXPECT_EQ(expected_count,
              prefs()->GetInteger(prefs::kSplitViewDragAndDropNudgeUsedCount));
  }

  // Afterwards, the nudge should not be shown during a drag.
  DragURLTo(DragPointForDropTargetShow());
  FastForward(MultiContentsViewDropTargetController::kShowDropTargetDelay);
  EXPECT_TRUE(drop_target_view().GetVisible());
  EXPECT_EQ(drop_target_view().state().value(),
            MultiContentsDropTargetView::DropTargetState::kFull);

  const ui::DropTargetEvent event(ui::OSExchangeData(), gfx::PointF(),
                                  gfx::PointF(), ui::DragDropTypes::DRAG_LINK);
  controller().OnDragEntered(event);
  EXPECT_EQ(drop_target_view().state().value(),
            MultiContentsDropTargetView::DropTargetState::kFull);

  DropLink();
  FastForward(kHideDropTargetDelay + kDropTargetAnimationDuration);
  EXPECT_FALSE(drop_target_view().GetVisible());
  EXPECT_EQ(MultiContentsViewDropTargetController::kNudgeUsedLimit,
            user_action_tester.GetActionCount(kNudgeUsedUserActionName));
  EXPECT_EQ(MultiContentsViewDropTargetController::kNudgeUsedLimit,
            prefs()->GetInteger(prefs::kSplitViewDragAndDropNudgeUsedCount));
}

TEST_P(MultiContentsViewDropTargetControllerParamTest, NudgeToFull) {
  if (GetParam().side == DropSide::BOTTOM) {
    // Nudge state only shows on the left/right sides.
    GTEST_SKIP();
  }

  // Drag to the start of the screen should show the nudge on the start side.
  DragURLTo(DragPointForDropTargetShow());
  FastForward(kShowNudgeDelay);
  EXPECT_TRUE(drop_target_view().GetVisible());
  EXPECT_EQ(drop_target_view().state().value(),
            MultiContentsDropTargetView::DropTargetState::kNudge);

  // Fire the drag entered event to expand the nudge.
  const ui::DropTargetEvent event(ui::OSExchangeData(), gfx::PointF(),
                                  gfx::PointF(), ui::DragDropTypes::DRAG_LINK);
  controller().OnDragEntered(event);
  EXPECT_TRUE(drop_target_view().GetVisible());
  EXPECT_EQ(drop_target_view().state().value(),
            MultiContentsDropTargetView::DropTargetState::kNudgeToFull);
}

TEST_P(MultiContentsViewDropTargetControllerParamTest, NudgeToFullToHidden) {
  if (GetParam().side == DropSide::BOTTOM) {
    // Nudge state only shows on the left/right sides.
    GTEST_SKIP();
  }

  // Drag to the start of the screen should show the nudge on the start side.
  DragURLTo(DragPointForDropTargetShow());
  FastForward(kShowNudgeDelay);
  EXPECT_TRUE(drop_target_view().GetVisible());

  // Fire the drag entered event to expand the nudge.
  const ui::DropTargetEvent event(ui::OSExchangeData(), gfx::PointF(),
                                  gfx::PointF(), ui::DragDropTypes::DRAG_LINK);
  controller().OnDragEntered(event);
  EXPECT_TRUE(drop_target_view().GetVisible());
  EXPECT_EQ(drop_target_view().state().value(),
            MultiContentsDropTargetView::DropTargetState::kNudgeToFull);

  // Exiting the drag should not hide the expanded nudge.
  controller().OnDragExited();
  EXPECT_TRUE(drop_target_view().GetVisible());
  EXPECT_FALSE(drop_target_view().IsClosing());

  // Dragging to within 40% of screen should not hide it.
  DragURLTo(gfx::Point(kMultiContentsViewSize.width() * 0.39f,
                       kMultiContentsViewSize.height()));
  EXPECT_TRUE(drop_target_view().GetVisible());
  EXPECT_FALSE(drop_target_view().IsClosing());
}

TEST_P(MultiContentsViewDropTargetControllerParamTest, HandleTabDrop) {
  MockTabDragController mock_tab_drag_controller;
  DragSessionData session_data;
  views::View tab1;
  MockTabDragContext tab_drag_context;

  // Show the drop target on the END side by simulating a single tab drag.
  session_data.tab_drag_data_ = {
      TabDragData(&tab_drag_context, &tab1),
  };
  session_data.tab_drag_data_[0].attached_view = &tab1;

  EXPECT_CALL(mock_tab_drag_controller, GetSessionData)
      .WillRepeatedly(testing::ReturnRef(session_data));

  controller().OnTabDragUpdated(mock_tab_drag_controller,
                                DragPointForDropTargetShow());
  FastForward(MultiContentsViewDropTargetController::kShowDropTargetDelay);
  EXPECT_TRUE(drop_target_view().GetVisible());
  ASSERT_EQ(drop_target_view().side().value(), GetParam().side);

  // Expect the delegate's HandleTabDrop to be called with the correct side.
  EXPECT_CALL(drop_delegate(), HandleTabDrop(GetParam().side, testing::_));
  controller().HandleTabDrop(mock_tab_drag_controller);
}

TEST_F(MultiContentsViewDropTargetControllerTest, DragDelegateMethods) {
  // GetDropFormats
  int formats = 0;
  std::set<ui::ClipboardFormatType> format_types;
  EXPECT_TRUE(controller().GetDropFormats(&formats, &format_types));
  EXPECT_EQ(ui::OSExchangeData::URL, formats);

  // CanDrop
  ui::OSExchangeData data;
  data.SetURL(GURL("https://www.google.com"), u"Google");
  EXPECT_TRUE(controller().CanDrop(data));
  ui::OSExchangeData non_url_data;
  non_url_data.SetString(u"Some random string");
  EXPECT_FALSE(controller().CanDrop(non_url_data));
  ui::OSExchangeData empty_url_data;
  EXPECT_FALSE(controller().CanDrop(empty_url_data));

  // OnDragUpdated
  const ui::DropTargetEvent event(ui::OSExchangeData(), gfx::PointF(),
                                  gfx::PointF(), ui::DragDropTypes::DRAG_LINK);
  EXPECT_EQ(ui::DragDropTypes::DRAG_LINK, controller().OnDragUpdated(event));

  // OnDragExited
  drop_target_view().animation_for_testing().SetSlideDuration(base::Seconds(0));
  drop_target_view().Show(DropSide::START,
                          MultiContentsDropTargetView::DropTargetState::kFull,
                          MultiContentsDropTargetView::DragType::kLink);
  ASSERT_TRUE(drop_target_view().GetVisible());
  controller().OnDragExited();
  EXPECT_FALSE(drop_target_view().GetVisible());
  EXPECT_EQ(drop_target_view().animation_for_testing().GetCurrentValue(), 0);

  // OnDragDone
  drop_target_view().Show(DropSide::START,
                          MultiContentsDropTargetView::DropTargetState::kFull,
                          MultiContentsDropTargetView::DragType::kLink);
  ASSERT_TRUE(drop_target_view().GetVisible());
  controller().OnDragDone();
  EXPECT_FALSE(drop_target_view().GetVisible());
  EXPECT_EQ(drop_target_view().animation_for_testing().GetCurrentValue(), 0);

  // GetDropCallback and DoDrop
  drop_target_view().Show(DropSide::START,
                          MultiContentsDropTargetView::DropTargetState::kFull,
                          MultiContentsDropTargetView::DragType::kLink);
  DropLink(DropSide::START);
  EXPECT_FALSE(drop_target_view().GetVisible());
}

TEST_F(MultiContentsViewDropTargetControllerTest,
       CanDrop_RejectsDisallowedAndTaintedUrls) {
  const url::Origin web_origin =
      url::Origin::Create(GURL("https://example.com"));

  // Untainted URLs allow HTTP(S), explicit file://, extensions, and
  // navigational chrome:// links, while renderer-tainted drags only allow
  // HTTP(S).
  static constexpr struct {
    const char* url;
    bool renderer_tainted;
    bool expected;
  } kCases[] = {
      {"https://www.google.com", true, true},
      {"file:///tmp/bookmark.html", false, true},
      {"file:///tmp/bookmark.html", true, false},
      {"chrome://settings/", false, true},
      {"chrome://settings/", true, false},
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
      {"chrome-extension://abcdefghijklmnop/page.html", false, true},
      {"chrome-extension://abcdefghijklmnop/page.html", true, false},
#endif
      {"chrome://restart/", false, false},
      {"chrome://quit/", false, false},
      {"filesystem:https://example.com/temporary/a.html", false, false},
      {"javascript:alert(1)", false, false},
  };

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(testing::Message()
                 << test_case.url << " tainted=" << test_case.renderer_tainted);
    ui::OSExchangeData data;
    data.SetURL(GURL(test_case.url), u"Link");
    if (test_case.renderer_tainted) {
      data.MarkRendererTaintedFromOrigin(web_origin);
    }
    EXPECT_EQ(test_case.expected, controller().CanDrop(data));
  }

  // OS file drops should not synthesize droppable URLs.
  ui::OSExchangeData filename_data;
  filename_data.SetFilename(
      base::FilePath(FILE_PATH_LITERAL("/tmp/test.html")));
  EXPECT_FALSE(controller().CanDrop(filename_data));
}

TEST_F(MultiContentsViewDropTargetControllerTest,
       OnWebContentsDragUpdate_FiltersDisallowedAndTaintedUrls) {
  // Exceed the nudge limit so link drags check the drop timer directly.
  prefs()->SetInteger(prefs::kSplitViewDragAndDropNudgeShownCount,
                      MultiContentsViewDropTargetController::kNudgeShownLimit);

  static constexpr struct {
    const char* url;
    bool did_originate_from_renderer;
    bool expected_timer_running;
  } kCases[] = {
      {"chrome://settings/", false, true},
      {"chrome://settings/", true, false},
      {"https://www.google.com", true, true},
      {"filesystem:https://example.com/temporary/a.html", false, false},
      {"", false, false},
  };

  const gfx::Point drag_point =
      DragPointForDropTargetShow(DropSide::START, false);
  for (const auto& test_case : kCases) {
    SCOPED_TRACE(testing::Message() << test_case.url << " tainted="
                                    << test_case.did_originate_from_renderer);
    content::DropData drop_data;
    drop_data.url_infos = {ui::ClipboardUrlInfo(GURL(test_case.url), u"")};
    drop_data.did_originate_from_renderer =
        test_case.did_originate_from_renderer;
    controller().OnWebContentsDragUpdate(drop_data, drag_point, false);
    EXPECT_EQ(test_case.expected_timer_running,
              controller().IsDropTimerRunningForTesting());
    controller().ResetDropTarget();
  }

  // Invalid or disallowed leading entries fall through to a later valid URL.
  content::DropData multi_url_data;
  multi_url_data.url_infos = {
      ui::ClipboardUrlInfo(GURL("javascript:alert(1)"), u""),
      ui::ClipboardUrlInfo(GURL("https://www.google.com"), u"Google")};
  controller().OnWebContentsDragUpdate(multi_url_data, drag_point, false);
  EXPECT_TRUE(controller().IsDropTimerRunningForTesting());
}

TEST_F(MultiContentsViewDropTargetControllerTest,
       DoDrop_DoesNotMarkLinkOrUseNudgeWhenDelegateRejects) {
  base::UserActionTester user_action_tester;
  drop_target_view().Show(
      DropSide::START,
      MultiContentsDropTargetView::DropTargetState::kNudgeToFull,
      MultiContentsDropTargetView::DragType::kLink);
  ui::OSExchangeData drop_data;
  drop_data.SetURL(GURL("https://www.google.com"), u"Google");
  const ui::DropTargetEvent drop_event(drop_data, gfx::PointF(), gfx::PointF(),
                                       ui::DragDropTypes::DRAG_LINK);

  EXPECT_CALL(drop_delegate(), HandleLinkDrop(DropSide::START, testing::_))
      .WillOnce(testing::Return(false));
  views::View::DropCallback callback = controller().GetDropCallback(drop_event);
  ui::mojom::DragOperation output_op = ui::mojom::DragOperation::kNone;
  std::move(callback).Run(drop_event, output_op, nullptr);

  EXPECT_EQ(ui::mojom::DragOperation::kNone, output_op);
  EXPECT_FALSE(drop_target_view().GetVisible());
  EXPECT_EQ(0, user_action_tester.GetActionCount(kNudgeUsedUserActionName));
  EXPECT_EQ(0, prefs()->GetInteger(prefs::kSplitViewDragAndDropNudgeUsedCount));
}

TEST_F(MultiContentsViewDropTargetControllerTest,
       DoDrop_IgnoresDropWhenTargetHidden) {
  drop_target_view().Show(DropSide::START,
                          MultiContentsDropTargetView::DropTargetState::kFull,
                          MultiContentsDropTargetView::DragType::kLink);
  ui::OSExchangeData drop_data;
  drop_data.SetURL(GURL("https://www.google.com"), u"Google");
  const ui::DropTargetEvent drop_event(drop_data, gfx::PointF(), gfx::PointF(),
                                       ui::DragDropTypes::DRAG_LINK);
  views::View::DropCallback callback = controller().GetDropCallback(drop_event);

  // Simulate the view hiding before the async drop callback executes.
  drop_target_view().SetVisible(false);
  ASSERT_FALSE(drop_target_view().side().has_value());

  EXPECT_CALL(drop_delegate(), HandleLinkDrop(testing::_, testing::_)).Times(0);
  ui::mojom::DragOperation output_op = ui::mojom::DragOperation::kNone;
  std::move(callback).Run(drop_event, output_op, nullptr);

  EXPECT_EQ(ui::mojom::DragOperation::kNone, output_op);
}

TEST_P(MultiContentsViewDropTargetControllerParamTest,
       ShowsFullDropTargetWhenAnimationsDisabled) {
  SetAnimationModeForTesting(
      gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
  ASSERT_FALSE(drop_target_view().ShouldShowAnimation());
  ASSERT_FALSE(drop_target_view().GetVisible());

  // Drag to the start of the screen.
  DragTabTo(DragPointForDropTargetShow());
  FastForward(MultiContentsViewDropTargetController::kShowDropTargetDelay);

  EXPECT_TRUE(drop_target_view().GetVisible());
  EXPECT_EQ(drop_target_view().state().value(),
            MultiContentsDropTargetView::DropTargetState::kFull);
}

TEST_P(MultiContentsViewDropTargetControllerParamTest,
       FullToNudgeTransitionNotAllowed) {
  if (GetParam().side == DropSide::BOTTOM) {
    // Nudge state only shows on the left/right sides.
    GTEST_SKIP();
  }

  // Drag to the start of the screen should show the nudge on the start side.
  DragURLTo(DragPointForDropTargetShow());
  FastForward(kShowNudgeDelay);
  EXPECT_TRUE(drop_target_view().GetVisible());
  EXPECT_EQ(drop_target_view().state().value(),
            MultiContentsDropTargetView::DropTargetState::kNudge);

  // Fire the drag entered event to expand the nudge.
  const ui::DropTargetEvent event(ui::OSExchangeData(), gfx::PointF(),
                                  gfx::PointF(), ui::DragDropTypes::DRAG_LINK);
  controller().OnDragEntered(event);
  EXPECT_TRUE(drop_target_view().GetVisible());
  EXPECT_EQ(drop_target_view().state().value(),
            MultiContentsDropTargetView::DropTargetState::kNudgeToFull);

  // Dragging to the nudge area should not transition back to nudge.
  DragURLTo(DragPointForDropTargetShow());
  FastForward(MultiContentsViewDropTargetController::kShowDropTargetDelay);
  EXPECT_TRUE(drop_target_view().GetVisible());
  EXPECT_EQ(drop_target_view().state().value(),
            MultiContentsDropTargetView::DropTargetState::kNudgeToFull);
}

// Tests that the drag type is correctly set to `DragType::kLink` when
// dragging a link.
TEST_P(MultiContentsViewDropTargetControllerParamTest,
       OnWebContentsDragUpdate_SetsDragTypeToLink) {
  if (GetParam().side == DropSide::BOTTOM) {
    // Link drag should not show bottom drop target.
    GTEST_SKIP();
  }

  DragURLTo(DragPointForDropTargetShow());
  FastForward(kShowNudgeDelay);
  EXPECT_TRUE(drop_target_view().GetVisible());
  ASSERT_TRUE(drop_target_view().drag_type().has_value());
  EXPECT_EQ(drop_target_view().drag_type().value(),
            MultiContentsDropTargetView::DragType::kLink);
}

// Tests that the drag type is correctly set to `DragType::kTab` when
// dragging a tab.
TEST_P(MultiContentsViewDropTargetControllerParamTest,
       OnTabDragUpdated_SetsDragTypeToTab) {
  MockTabDragController mock_tab_drag_controller;
  DragSessionData session_data;
  views::View tab1;
  MockTabDragContext tab_drag_context;
  session_data.tab_drag_data_ = {
      TabDragData(&tab_drag_context, &tab1),
  };
  session_data.tab_drag_data_[0].attached_view = &tab1;
  EXPECT_CALL(mock_tab_drag_controller, GetSessionData)
      .WillRepeatedly(testing::ReturnRef(session_data));

  controller().OnTabDragUpdated(mock_tab_drag_controller,
                                DragPointForDropTargetShow());
  FastForward(MultiContentsViewDropTargetController::kShowDropTargetDelay);
  EXPECT_TRUE(drop_target_view().GetVisible());
  ASSERT_TRUE(drop_target_view().drag_type().has_value());
  EXPECT_EQ(drop_target_view().drag_type().value(),
            MultiContentsDropTargetView::DragType::kTab);
}

TEST_F(MultiContentsViewDropTargetControllerTest,
       MovementExceedingThresholdResetsTimer) {
  DragTabTo(gfx::Point(1, 250));
  FastForward(base::Milliseconds(500));
  EXPECT_FALSE(drop_target_view().GetVisible());

  // Move mouse more than the distance threshold.
  DragTabTo(gfx::Point(1, 250 +
                              MultiContentsViewDropTargetController::
                                  kShowDropTargetDistanceThreshold +
                              1));

  // Should have restarted the show timer.
  FastForward(MultiContentsViewDropTargetController::kShowDropTargetDelay -
              base::Milliseconds(1));
  EXPECT_FALSE(drop_target_view().GetVisible());
  FastForward(base::Milliseconds(1));
  EXPECT_TRUE(drop_target_view().GetVisible());
}

TEST_F(MultiContentsViewDropTargetControllerTest,
       MovementWithinThresholdDoesNotResetTimer) {
  DragTabTo(gfx::Point(1, 250));
  const base::TimeDelta elapsed = base::Milliseconds(500);
  FastForward(elapsed);
  EXPECT_FALSE(drop_target_view().GetVisible());

  // Move mouse within the distance threshold.
  DragTabTo(gfx::Point(1, 250 + MultiContentsViewDropTargetController::
                                    kShowDropTargetDistanceThreshold));

  // Should NOT have restarted the show timer.
  const base::TimeDelta remaining =
      MultiContentsViewDropTargetController::kShowDropTargetDelay - elapsed;
  FastForward(remaining - base::Milliseconds(1));
  EXPECT_FALSE(drop_target_view().GetVisible());
  FastForward(base::Milliseconds(1));
  EXPECT_TRUE(drop_target_view().GetVisible());
}

TEST_F(MultiContentsViewDropTargetControllerTest,
       ResetDropTargetCancelsTimersAndHidesImmediately) {
  // Cancels a pending tab drop target timer.
  DragTabTo(kDragPointForLeftDropTargetShow);
  ASSERT_TRUE(controller().IsDropTimerRunningForTesting());
  controller().ResetDropTarget();
  EXPECT_FALSE(controller().IsDropTimerRunningForTesting());
  FastForward(MultiContentsViewDropTargetController::kShowDropTargetDelay);
  EXPECT_FALSE(drop_target_view().GetVisible());

  // Cancels a pending link nudge timer.
  DragURLTo(kDragPointForLeftNudgeShow);
  controller().ResetDropTarget();
  FastForward(kShowNudgeDelay);
  EXPECT_FALSE(drop_target_view().GetVisible());

  // Immediately hides an opening drop target view without animating.
  DragURLTo(kDragPointForLeftNudgeShow);
  FastForward(kShowNudgeDelay);
  ASSERT_TRUE(drop_target_view().GetVisible());
  ASSERT_TRUE(drop_target_view().animation_for_testing().is_animating());

  controller().ResetDropTarget();
  EXPECT_FALSE(drop_target_view().GetVisible());
  EXPECT_FALSE(drop_target_view().animation_for_testing().is_animating());

  // Immediately snaps a closing drop target view to hidden.
  DragURLTo(kDragPointForLeftNudgeShow);
  FastForward(kShowNudgeDelay + kDropTargetAnimationDuration);
  ASSERT_TRUE(drop_target_view().GetVisible());
  controller().OnWebContentsDragEnded();
  ASSERT_TRUE(drop_target_view().IsClosing());

  controller().ResetDropTarget();
  EXPECT_FALSE(drop_target_view().GetVisible());
  EXPECT_FALSE(drop_target_view().animation_for_testing().is_animating());

  // Cancels a pending hide timer.
  drop_target_view().Show(DropSide::START,
                          MultiContentsDropTargetView::DropTargetState::kNudge,
                          MultiContentsDropTargetView::DragType::kLink);
  controller().OnWebContentsDragExit();
  controller().ResetDropTarget();
  drop_target_view().Show(DropSide::START,
                          MultiContentsDropTargetView::DropTargetState::kNudge,
                          MultiContentsDropTargetView::DragType::kLink);
  FastForward(kHideDropTargetDelay + kDropTargetAnimationDuration);
  EXPECT_TRUE(drop_target_view().GetVisible());
}

TEST_F(MultiContentsViewDropTargetControllerTest, DoDropAfterResetIsIgnored) {
  drop_target_view().Show(DropSide::START,
                          MultiContentsDropTargetView::DropTargetState::kFull,
                          MultiContentsDropTargetView::DragType::kLink);
  ui::OSExchangeData drop_data;
  drop_data.SetURL(GURL("https://www.google.com"), u"Google");
  const ui::DropTargetEvent drop_event(drop_data, gfx::PointF(), gfx::PointF(),
                                       ui::DragDropTypes::DRAG_LINK);
  views::View::DropCallback callback = controller().GetDropCallback(drop_event);

  controller().ResetDropTarget();

  EXPECT_CALL(drop_delegate(), HandleLinkDrop).Times(0);
  ui::mojom::DragOperation output_op = ui::mojom::DragOperation::kLink;
  std::unique_ptr<ui::LayerTreeOwner> drag_image;
  std::move(callback).Run(drop_event, output_op, std::move(drag_image));
  EXPECT_EQ(output_op, ui::mojom::DragOperation::kNone);
}

}  // namespace
