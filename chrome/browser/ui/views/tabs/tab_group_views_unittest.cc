// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/tab_group_views.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/i18n/rtl.h"
#include "base/i18n/test/scoped_rtl_for_testing.h"
#include "base/test/metrics/user_action_tester.h"
#include "build/build_config.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/tabs/tab_group_data.h"
#include "chrome/browser/ui/views/tabs/common/horizontal_tab_style_views.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_style.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_unfocus_button.h"
#include "chrome/browser/ui/views/tabs/fake_base_tab_strip_controller.h"
#include "chrome/browser/ui/views/tabs/fake_tab_slot_controller.h"
#include "chrome/browser/ui/views/tabs/shared/tab_strip_types.h"
#include "chrome/browser/ui/views/tabs/tab_group_header.h"
#include "chrome/browser/ui/views/tabs/tab_group_highlight.h"
#include "chrome/browser/ui/views/tabs/tab_group_underline.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_group.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_variant.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/rrect_f.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/focus/focus_search.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/vector_icons.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

class TabGroupViewsTest : public ChromeViewsTestBase {
 public:
  TabGroupViewsTest() = default;
  TabGroupViewsTest(const TabGroupViewsTest&) = delete;
  TabGroupViewsTest& operator=(const TabGroupViewsTest&) = delete;
  ~TabGroupViewsTest() override = default;

  void SetUp() override {
    ChromeViewsTestBase::SetUp();

    widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    tab_container_ = widget_->SetContentsView(std::make_unique<views::View>());
    tab_container_->SetBounds(0, 0, 1000, 100);
    drag_context_ =
        tab_container_->AddChildView(std::make_unique<views::View>());
    drag_context_->SetBounds(0, 0, 1000, 100);

    tab_strip_controller_ = std::make_unique<FakeBaseTabStripController>();
    tab_slot_controller_ =
        std::make_unique<FakeTabSlotController>(tab_strip_controller_.get());
    group_views_ = std::make_unique<TabGroupViews>(
        tab_container_.get(), drag_context_.get(),
        *(tab_slot_controller_.get()), id_);
  }

  void TearDown() override {
    drag_context_ = nullptr;
    tab_container_ = nullptr;

    widget_->Close();

    group_views_.reset();
    widget_.reset();
    tab_slot_controller_.reset();
    tab_strip_controller_.reset();

    ChromeViewsTestBase::TearDown();
  }

 protected:
  void SetGroupTitle(std::u16string title) {
    tab_strip_controller_->SetVisualDataForGroup(
        id_, tab_groups::TabGroupVisualData(
                 std::move(title), tab_groups::TabGroupColorId::kGrey, false));
    group_views_->OnGroupVisualsChanged();
  }

  views::View* title_chip() {
    return group_views_->header()->title_chip_for_testing();
  }

  views::View* title_label() { return title_chip()->children()[0]; }

  int CenteredTitleX() {
    return (title_chip()->width() - title_label()->width()) / 2;
  }

  std::unique_ptr<views::Widget> widget_;
  raw_ptr<views::View> tab_container_;
  raw_ptr<views::View> drag_context_;
  std::unique_ptr<FakeBaseTabStripController> tab_strip_controller_;
  std::unique_ptr<FakeTabSlotController> tab_slot_controller_;
  tab_groups::TabGroupId id_ = tab_groups::TabGroupId::GenerateNew();
  std::unique_ptr<TabGroupViews> group_views_;
};

TEST_F(TabGroupViewsTest, GroupViewsCreated) {
  EXPECT_NE(nullptr, group_views_->header());
  EXPECT_NE(nullptr, group_views_->underline());
  EXPECT_NE(nullptr, group_views_->drag_underline());
  EXPECT_NE(nullptr, group_views_->highlight());

  EXPECT_EQ(tab_container_.get(), group_views_->header()->parent());
  EXPECT_EQ(tab_container_.get(), group_views_->underline()->parent());
  EXPECT_EQ(drag_context_.get(), group_views_->drag_underline()->parent());
  EXPECT_EQ(drag_context_.get(), group_views_->highlight()->parent());
}

TEST_F(TabGroupViewsTest, HeaderInitialAccessibilityProperties) {
  TabGroupHeader* header = group_views_->header();
  for (views::View* view :
       {static_cast<views::View*>(header), header->title_chip_for_testing()}) {
    ui::AXNodeData node_data;
    view->GetViewAccessibility().GetAccessibleNodeData(&node_data);
    EXPECT_TRUE(node_data.HasState(ax::mojom::State::kEditable));
    EXPECT_EQ(node_data.role, ax::mojom::Role::kTabList);
    EXPECT_TRUE(node_data.HasState(ax::mojom::State::kExpanded));
    EXPECT_FALSE(node_data.HasState(ax::mojom::State::kCollapsed));
  }
}

TEST_F(TabGroupViewsTest, HeaderTitleIsCentered) {
  SetGroupTitle(u"a");

  EXPECT_EQ(CenteredTitleX(), title_label()->x());
}

TEST_F(TabGroupViewsTest, HeaderTitleChipHasOutsetClipPath) {
  SetGroupTitle(u"Title");

  const SkPath& clip_path = title_chip()->clip_path();
  EXPECT_FALSE(clip_path.isEmpty());

  gfx::Rect expected_clip_bounds = title_chip()->GetLocalBounds();
  expected_clip_bounds.Outset(1);
  EXPECT_EQ(gfx::SkRectToRectF(clip_path.getBounds()),
            gfx::RectF(expected_clip_bounds));
}

// The visual centering offset for color-emoji titles only applies on macOS
// (Apple Color Emoji has asymmetric side bearings). The tests below verify
// that offset is applied. They are macOS-only because shaping color emoji
// requires a color-emoji font with PNG-encoded glyphs, which is not available
// in the unit_tests environment on Linux/Windows (the Skia PNG decoder is not
// registered there, causing GetStringSize to crash).
#if BUILDFLAG(IS_MAC)
TEST_F(TabGroupViewsTest, SingleEmojiHeaderTitleIsVisuallyCentered) {
  // Emoji-presentation codepoint (U+1F60A SMILING FACE WITH SMILING EYES).
  SetGroupTitle(u"\U0001F60A");
  EXPECT_EQ(CenteredTitleX() + 1, title_label()->x());
}

TEST_F(TabGroupViewsTest, SingleEmojiHeaderTitleIsVisuallyCenteredInRtl) {
  base::i18n::ScopedRTLForTesting scoped_rtl(true);

  SetGroupTitle(u"\U0001F60A");
  EXPECT_EQ(CenteredTitleX() - 1, title_label()->x());
}

// Skin-tone modifier sequence: thumbs-up + medium skin tone. Two codepoints,
// one grapheme.
TEST_F(TabGroupViewsTest, SkinToneEmojiHeaderTitleIsVisuallyCentered) {
  SetGroupTitle(u"\U0001F44D\U0001F3FD");
  EXPECT_EQ(CenteredTitleX() + 1, title_label()->x());
}

// ZWJ sequence: family (man, woman, girl, boy joined with U+200D). Multiple
// codepoints, one grapheme.
TEST_F(TabGroupViewsTest, ZwjEmojiHeaderTitleIsVisuallyCentered) {
  SetGroupTitle(u"\U0001F468\u200D\U0001F469\u200D\U0001F467\u200D\U0001F466");
  EXPECT_EQ(CenteredTitleX() + 1, title_label()->x());
}

// Regional indicator pair forming the U.S. flag. Two codepoints, one
// grapheme.
TEST_F(TabGroupViewsTest, FlagEmojiHeaderTitleIsVisuallyCentered) {
  SetGroupTitle(u"\U0001F1FA\U0001F1F8");
  EXPECT_EQ(CenteredTitleX() + 1, title_label()->x());
}

// Text-default codepoint with Variation Selector-16 (U+263A + U+FE0F).
// Use conservative behavior here and do not apply the emoji offset.
TEST_F(TabGroupViewsTest, EmojiVariationSelectorTitleIsCentered) {
  SetGroupTitle(u"\u263A\uFE0F");
  EXPECT_EQ(CenteredTitleX(), title_label()->x());
}

// Regression: some text-default symbols followed by VS-16 (e.g. diamond suit)
// can still render with text-like metrics in this UI context, so applying the
// emoji offset makes them appear visually right-biased.
TEST_F(TabGroupViewsTest, TextLikeVs16SymbolTitleIsCentered) {
  SetGroupTitle(u"\u2666\uFE0F");
  EXPECT_EQ(CenteredTitleX(), title_label()->x());
}

// Multiple emoji should not receive the single-grapheme visual offset.
TEST_F(TabGroupViewsTest, MultiEmojiHeaderTitleIsCentered) {
  SetGroupTitle(u"\U0001F60A\U0001F60A");
  EXPECT_EQ(CenteredTitleX(), title_label()->x());
}
#endif  // BUILDFLAG(IS_MAC)

// Underline should actually underline the group.
TEST_F(TabGroupViewsTest, UnderlineBoundsNoDrag) {
  TabGroupHeader* header = group_views_->header();
  Tab* tab_1 = tab_container_->AddChildView(
      std::make_unique<Tab>(tabs::TabHandle(1), tab_slot_controller_.get()));
  tab_1->SetGroup(id_);
  Tab* tab_2 = tab_container_->AddChildView(
      std::make_unique<Tab>(tabs::TabHandle(2), tab_slot_controller_.get()));
  tab_2->SetGroup(id_);

  header->SetBounds(0, 0, 100, 0);
  tab_1->SetBounds(50, 0, 100, 0);
  tab_2->SetBounds(100, 0, 100, 0);

  group_views_->UpdateBounds();

  EXPECT_TRUE(group_views_->underline()->GetVisible());
  const gfx::Rect underline_bounds = group_views_->underline()->bounds();

  // Underline should begin within the header.
  EXPECT_GT(underline_bounds.x(), header->bounds().x());
  EXPECT_LT(underline_bounds.x(), header->bounds().right());

  // Underline should end within the last tab.
  EXPECT_GT(underline_bounds.right(), tab_2->bounds().x());
  EXPECT_LT(underline_bounds.right(), tab_2->bounds().right());

  EXPECT_FALSE(group_views_->drag_underline()->GetVisible());
}

// Underline should not be visible with chrome refresh flag when only header is
// visible.
TEST_F(TabGroupViewsTest, UnderlineBoundsWhenTabsAreNotVisible) {
  TabGroupHeader* header = group_views_->header();
  Tab* tab_1 = tab_container_->AddChildView(
      std::make_unique<Tab>(tabs::TabHandle(1), tab_slot_controller_.get()));
  tab_1->SetGroup(id_);
  Tab* tab_2 = tab_container_->AddChildView(
      std::make_unique<Tab>(tabs::TabHandle(2), tab_slot_controller_.get()));
  tab_2->SetGroup(id_);

  header->SetBounds(0, 0, 100, 0);
  tab_1->SetBounds(50, 0, 100, 0);
  tab_2->SetBounds(100, 0, 100, 0);

  tab_1->SetVisible(false);
  tab_2->SetVisible(false);
  group_views_->UpdateBounds();

  EXPECT_FALSE(group_views_->underline()->GetVisible());
  EXPECT_GT(group_views_->underline()->width(), 0);
}

// Drag_underline should underline the group when the group is being dragged,
// and the highlight should highlight it.
TEST_F(TabGroupViewsTest, UnderlineBoundsHeaderDrag) {
  TabGroupHeader* header = group_views_->header();
  drag_context_->AddChildViewRaw(header);
  Tab* tab_1 = drag_context_->AddChildView(
      std::make_unique<Tab>(tabs::TabHandle(1), tab_slot_controller_.get()));
  tab_1->SetGroup(id_);
  Tab* tab_2 = drag_context_->AddChildView(
      std::make_unique<Tab>(tabs::TabHandle(2), tab_slot_controller_.get()));
  tab_2->SetGroup(id_);

  header->SetBounds(0, 0, 100, 0);
  tab_1->SetBounds(50, 0, 100, 0);
  tab_2->SetBounds(100, 0, 100, 0);
  group_views_->highlight()->SetVisible(true);

  group_views_->UpdateBounds();

  // The underline and the drag underline should match exactly.
  EXPECT_TRUE(group_views_->underline()->GetVisible());
  EXPECT_EQ(group_views_->underline()->bounds(),
            group_views_->drag_underline()->bounds());

  EXPECT_TRUE(group_views_->drag_underline()->GetVisible());
  const gfx::Rect drag_underline_bounds =
      group_views_->drag_underline()->bounds();

  // Drag underline should begin within the header.
  EXPECT_GT(drag_underline_bounds.x(), header->bounds().x());
  EXPECT_LT(drag_underline_bounds.x(), header->bounds().right());

  // Drag underline should end within the last tab.
  EXPECT_GT(drag_underline_bounds.right(), tab_2->bounds().x());
  EXPECT_LT(drag_underline_bounds.right(), tab_2->bounds().right());

  // Highlight should span the dragged views exactly.
  EXPECT_EQ(group_views_->highlight()->bounds().x(), header->bounds().x());
  EXPECT_EQ(group_views_->highlight()->bounds().right(),
            tab_2->bounds().right());
}

// Underline and drag_underline should align with one another correctly when
// dragging a tab within a group.
TEST_F(TabGroupViewsTest, UnderlineBoundsDragTabInGroup) {
  TabGroupHeader* header = group_views_->header();
  Tab* other_tab = tab_container_->AddChildView(
      std::make_unique<Tab>(tabs::TabHandle(1), tab_slot_controller_.get()));
  other_tab->SetGroup(id_);
  Tab* dragged_tab = drag_context_->AddChildView(
      std::make_unique<Tab>(tabs::TabHandle(2), tab_slot_controller_.get()));
  dragged_tab->SetGroup(id_);

  header->SetBounds(0, 0, 100, 0);
  other_tab->SetBounds(50, 0, 100, 0);
  dragged_tab->SetBounds(100, 0, 100, 0);
  group_views_->highlight()->SetVisible(true);

  /////////////// Case 1: `dragged_tab` is right of `other_tab`. ///////////////
  {
    group_views_->UpdateBounds();

    EXPECT_TRUE(group_views_->underline()->GetVisible());
    const gfx::Rect underline_bounds = group_views_->underline()->bounds();

    // Underline should begin within the header.
    EXPECT_GT(underline_bounds.x(), header->bounds().x());
    EXPECT_LT(underline_bounds.x(), header->bounds().right());

    // Underline should end within the last tab.
    EXPECT_GT(underline_bounds.right(), dragged_tab->bounds().x());
    EXPECT_LT(underline_bounds.right(), dragged_tab->bounds().right());

    EXPECT_TRUE(group_views_->drag_underline()->GetVisible());
    const gfx::Rect drag_underline_bounds =
        group_views_->drag_underline()->bounds();

    // Drag underline should begin right at the beginning of the dragged tab.
    EXPECT_EQ(drag_underline_bounds.x(), dragged_tab->x());

    // Drag underline end should match the other underline's.
    EXPECT_EQ(drag_underline_bounds.right(), underline_bounds.right());
  }

  //// Case 2: `dragged_tab` is a bit left of and overlapping `other_tab`. /////
  {
    dragged_tab->SetBounds(45, 0, 100, 0);
    group_views_->UpdateBounds();

    EXPECT_TRUE(group_views_->underline()->GetVisible());
    const gfx::Rect underline_bounds = group_views_->underline()->bounds();

    // Underline should begin within the header.
    EXPECT_GT(underline_bounds.x(), header->bounds().x());
    EXPECT_LT(underline_bounds.x(), header->bounds().right());

    // Underline should end within the last tab, now `other_tab`.
    EXPECT_GT(underline_bounds.right(), other_tab->bounds().x());
    EXPECT_LT(underline_bounds.right(), other_tab->bounds().right());

    EXPECT_TRUE(group_views_->drag_underline()->GetVisible());
    const gfx::Rect drag_underline_bounds =
        group_views_->drag_underline()->bounds();

    // Drag underline should begin right at the beginning of the dragged tab.
    EXPECT_EQ(drag_underline_bounds.x(), dragged_tab->x());

    // Drag underline end should match the other underline's. Note that this is
    // different from the case above because the drag underline must be extended
    // from its natural end to meet the other underline.
    EXPECT_EQ(drag_underline_bounds.right(), underline_bounds.right());
  }

  ///// Case 3: `dragged_tab` is a bit right of and overlapping `header`. //////
  {
    dragged_tab->SetBounds(5, 0, 100, 0);
    group_views_->UpdateBounds();

    EXPECT_TRUE(group_views_->underline()->GetVisible());
    const gfx::Rect underline_bounds = group_views_->underline()->bounds();

    // Underline should begin within the header.
    EXPECT_GT(underline_bounds.x(), header->bounds().x());
    EXPECT_LT(underline_bounds.x(), header->bounds().right());

    // Underline should end within the last tab, now `other_tab`.
    EXPECT_GT(underline_bounds.right(), other_tab->bounds().x());
    EXPECT_LT(underline_bounds.right(), other_tab->bounds().right());

    EXPECT_TRUE(group_views_->drag_underline()->GetVisible());
    const gfx::Rect drag_underline_bounds =
        group_views_->drag_underline()->bounds();

    // Drag underline begin should match the other underline's. Unlike case 4,
    // the drag underline must be extended to match the underline.
    EXPECT_EQ(drag_underline_bounds.x(), underline_bounds.x());

    // Drag underline end should match the dragged tab's end.
    EXPECT_EQ(drag_underline_bounds.right(), dragged_tab->bounds().right());
  }

  ///////////////// Case 4: `dragged_tab` is left of `header`. /////////////////
  {
    dragged_tab->SetBounds(-50, 0, 100, 0);
    group_views_->UpdateBounds();

    EXPECT_TRUE(group_views_->underline()->GetVisible());
    const gfx::Rect underline_bounds = group_views_->underline()->bounds();

    // Underline should begin within `dragged_tab`, now that it's leftmost.
    EXPECT_GT(underline_bounds.x(), dragged_tab->bounds().x());
    EXPECT_LT(underline_bounds.x(), dragged_tab->bounds().right());

    // Underline should end within the last tab, now `other_tab`.
    EXPECT_GT(underline_bounds.right(), other_tab->bounds().x());
    EXPECT_LT(underline_bounds.right(), other_tab->bounds().right());

    EXPECT_TRUE(group_views_->drag_underline()->GetVisible());
    const gfx::Rect drag_underline_bounds =
        group_views_->drag_underline()->bounds();

    // Drag underline begin should match the other underline's. Unlike case 3,
    // this is the drag underline's natural start point.
    EXPECT_EQ(drag_underline_bounds.x(), underline_bounds.x());

    // Drag underline end should match the dragged tab's end.
    EXPECT_EQ(drag_underline_bounds.right(), dragged_tab->bounds().right());
  }
}

TEST_F(TabGroupViewsTest, UnderlineHiddenInFocusMode) {
  Tab* tab = tab_container_->AddChildView(
      std::make_unique<Tab>(tabs::TabHandle(1), tab_slot_controller_.get()));
  tab->SetGroup(id_);
  tab->SetBounds(100, 0, 100, 50);
  group_views_->UpdateBounds();

  EXPECT_TRUE(group_views_->underline()->GetVisible());

  // Focus the group and verify underline becomes hidden.
  tab_strip_controller_->SetFocusedGroupForTesting(id_);
  group_views_->UpdateBounds();
  EXPECT_FALSE(group_views_->underline()->GetVisible());

  // Unfocus the group and verify underline becomes visible again.
  tab_strip_controller_->ExitFocusMode();
  group_views_->UpdateBounds();
  EXPECT_TRUE(group_views_->underline()->GetVisible());

  // Focus a different group and verify this group's underline is also hidden.
  tab_groups::TabGroupId other_group = tab_groups::TabGroupId::GenerateNew();
  tab_strip_controller_->SetFocusedGroupForTesting(other_group);
  group_views_->UpdateBounds();
  EXPECT_FALSE(group_views_->underline()->GetVisible());

  // Unfocus the group and verify underline becomes visible again.
  tab_strip_controller_->ExitFocusMode();
  group_views_->UpdateBounds();
  EXPECT_TRUE(group_views_->underline()->GetVisible());
}

TEST_F(TabGroupViewsTest, FocusOrder) {
  TabGroupHeader* header = group_views_->header();
  TabGroupUnfocusButton* unfocus_button = header->unfocus_chip_for_testing();
  views::View* chip = header->title_chip_for_testing();
  ASSERT_NE(nullptr, unfocus_button);
  ASSERT_NE(nullptr, chip);
  EXPECT_NE(nullptr, views::FocusRing::Get(chip));

  Tab* tab = tab_container_->AddChildView(
      std::make_unique<Tab>(tabs::TabHandle(1), tab_slot_controller_.get()));
  tab->SetGroup(id_);
  tab->SetBounds(100, 0, 100, 50);

  views::FocusSearch focus_search(tab_container_.get(), /*cycle=*/false,
                                  /*accessibility_mode=*/true);
  views::FocusTraversable* dummy_focus_traversable = nullptr;
  views::View* dummy_focus_traversable_view = nullptr;

  // When not in focus mode, the unfocus button is hidden so traversal goes
  // directly from the title chip to the tab.
  EXPECT_FALSE(unfocus_button->GetVisible());
  views::View* first_focused = focus_search.FindNextFocusableView(
      tab_container_.get(), views::FocusSearch::SearchDirection::kForwards,
      views::FocusSearch::TraversalDirection::kDown,
      views::FocusSearch::StartingViewPolicy::kSkipStartingView,
      views::FocusSearch::AnchoredDialogPolicy::kCanGoIntoAnchoredDialog,
      &dummy_focus_traversable, &dummy_focus_traversable_view);
  EXPECT_EQ(chip, first_focused);

  views::View* second_focused = focus_search.FindNextFocusableView(
      chip, views::FocusSearch::SearchDirection::kForwards,
      views::FocusSearch::TraversalDirection::kDown,
      views::FocusSearch::StartingViewPolicy::kSkipStartingView,
      views::FocusSearch::AnchoredDialogPolicy::kCanGoIntoAnchoredDialog,
      &dummy_focus_traversable, &dummy_focus_traversable_view);
  EXPECT_EQ(tab, second_focused);

  // Reverse traversal from tab goes back to the title chip and skips the
  // hidden unfocus button.
  views::View* prev_from_tab = focus_search.FindNextFocusableView(
      tab, views::FocusSearch::SearchDirection::kBackwards,
      views::FocusSearch::TraversalDirection::kDown,
      views::FocusSearch::StartingViewPolicy::kSkipStartingView,
      views::FocusSearch::AnchoredDialogPolicy::kCanGoIntoAnchoredDialog,
      &dummy_focus_traversable, &dummy_focus_traversable_view);
  EXPECT_EQ(chip, prev_from_tab);

  views::View* prev_from_chip = focus_search.FindNextFocusableView(
      chip, views::FocusSearch::SearchDirection::kBackwards,
      views::FocusSearch::TraversalDirection::kDown,
      views::FocusSearch::StartingViewPolicy::kSkipStartingView,
      views::FocusSearch::AnchoredDialogPolicy::kCanGoIntoAnchoredDialog,
      &dummy_focus_traversable, &dummy_focus_traversable_view);
  EXPECT_EQ(nullptr, prev_from_chip);
}

TEST_F(TabGroupViewsTest, FocusOrderInFocusMode) {
  TabGroupHeader* header = group_views_->header();
  TabGroupUnfocusButton* unfocus_button = header->unfocus_chip_for_testing();
  views::View* chip = header->title_chip_for_testing();
  ASSERT_NE(nullptr, unfocus_button);
  ASSERT_NE(nullptr, chip);

  // Verify child order in TabGroupHeader matches visual order for screen
  // readers and keyboard focus traversal.
  ASSERT_GE(header->children().size(), 2u);
  EXPECT_EQ(unfocus_button, header->children()[0]);
  EXPECT_EQ(chip, header->children()[1]);

  Tab* tab = tab_container_->AddChildView(
      std::make_unique<Tab>(tabs::TabHandle(1), tab_slot_controller_.get()));
  tab->SetGroup(id_);
  tab->SetBounds(100, 0, 100, 50);

  views::FocusSearch focus_search(tab_container_.get(), /*cycle=*/false,
                                  /*accessibility_mode=*/true);
  views::FocusTraversable* dummy_focus_traversable = nullptr;
  views::View* dummy_focus_traversable_view = nullptr;

  // Focus the group so the unfocus button becomes visible.
  tab_strip_controller_->SetFocusedGroupForTesting(id_);
  group_views_->OnGroupVisualsChanged();
  group_views_->UpdateBounds();
  EXPECT_TRUE(unfocus_button->GetVisible());
  ASSERT_FALSE(unfocus_button->GetLocalBounds().IsEmpty());
  EXPECT_NE(nullptr, views::FocusRing::Get(unfocus_button));
  const std::optional<gfx::RRectF> unfocus_rrect =
      views::HighlightPathGenerator::GetRoundRectForView(unfocus_button);
  ASSERT_TRUE(unfocus_rrect.has_value());
  EXPECT_EQ(*unfocus_rrect,
            gfx::RRectF(gfx::RectF(unfocus_button->GetLocalBounds()),
                        TabGroupStyle::GetUnfocusButtonCornerRadii(
                            TabStripOrientation::kHorizontal, 1.0f)));

  // Forward traversal: unfocus button -> title chip -> tab.
  views::View* first_focused = focus_search.FindNextFocusableView(
      tab_container_.get(), views::FocusSearch::SearchDirection::kForwards,
      views::FocusSearch::TraversalDirection::kDown,
      views::FocusSearch::StartingViewPolicy::kSkipStartingView,
      views::FocusSearch::AnchoredDialogPolicy::kCanGoIntoAnchoredDialog,
      &dummy_focus_traversable, &dummy_focus_traversable_view);
  EXPECT_EQ(unfocus_button, first_focused);

  views::View* second_focused = focus_search.FindNextFocusableView(
      unfocus_button, views::FocusSearch::SearchDirection::kForwards,
      views::FocusSearch::TraversalDirection::kDown,
      views::FocusSearch::StartingViewPolicy::kSkipStartingView,
      views::FocusSearch::AnchoredDialogPolicy::kCanGoIntoAnchoredDialog,
      &dummy_focus_traversable, &dummy_focus_traversable_view);
  EXPECT_EQ(chip, second_focused);

  views::View* third_focused = focus_search.FindNextFocusableView(
      chip, views::FocusSearch::SearchDirection::kForwards,
      views::FocusSearch::TraversalDirection::kDown,
      views::FocusSearch::StartingViewPolicy::kSkipStartingView,
      views::FocusSearch::AnchoredDialogPolicy::kCanGoIntoAnchoredDialog,
      &dummy_focus_traversable, &dummy_focus_traversable_view);
  EXPECT_EQ(tab, third_focused);

  // Reverse traversal from tab: title chip -> unfocus button.
  views::View* prev_from_tab = focus_search.FindNextFocusableView(
      tab, views::FocusSearch::SearchDirection::kBackwards,
      views::FocusSearch::TraversalDirection::kDown,
      views::FocusSearch::StartingViewPolicy::kSkipStartingView,
      views::FocusSearch::AnchoredDialogPolicy::kCanGoIntoAnchoredDialog,
      &dummy_focus_traversable, &dummy_focus_traversable_view);
  EXPECT_EQ(chip, prev_from_tab);

  views::View* prev_from_chip = focus_search.FindNextFocusableView(
      chip, views::FocusSearch::SearchDirection::kBackwards,
      views::FocusSearch::TraversalDirection::kDown,
      views::FocusSearch::StartingViewPolicy::kSkipStartingView,
      views::FocusSearch::AnchoredDialogPolicy::kCanGoIntoAnchoredDialog,
      &dummy_focus_traversable, &dummy_focus_traversable_view);
  EXPECT_EQ(unfocus_button, prev_from_chip);
}

TEST_F(TabGroupViewsTest, AnchorBoundsInFocusMode) {
  SetGroupTitle(u"Focused Group");
  TabGroupHeader* header = group_views_->header();
  TabGroupUnfocusButton* unfocus_button = header->unfocus_chip_for_testing();
  views::View* chip = header->title_chip_for_testing();
  ASSERT_NE(nullptr, unfocus_button);
  ASSERT_NE(nullptr, chip);

  header->SetBounds(10, 0, 200, 34);
  tab_strip_controller_->SetFocusedGroupForTesting(id_);
  group_views_->OnGroupVisualsChanged();
  group_views_->UpdateBounds();
  ASSERT_TRUE(unfocus_button->GetVisible());

  const gfx::Rect anchor_bounds = header->GetAnchorBoundsInScreen();
  const gfx::Rect chip_screen_bounds = chip->GetBoundsInScreen();
  const gfx::Rect header_screen_bounds = header->GetBoundsInScreen();

  EXPECT_EQ(anchor_bounds.x(), chip_screen_bounds.x());
  EXPECT_EQ(anchor_bounds.width(), chip_screen_bounds.width());
  EXPECT_GT(anchor_bounds.x(), unfocus_button->GetBoundsInScreen().right());
  EXPECT_EQ(anchor_bounds.y(), header_screen_bounds.y());
  EXPECT_EQ(anchor_bounds.height(), header_screen_bounds.height());
}

TEST_F(TabGroupViewsTest, UnfocusButtonClickExitsFocusMode) {
  base::UserActionTester user_action_tester;
  TabGroupHeader* header = group_views_->header();
  TabGroupUnfocusButton* unfocus_button = header->unfocus_chip_for_testing();
  ASSERT_NE(nullptr, unfocus_button);

  tab_strip_controller_->SetFocusedGroupForTesting(id_);
  group_views_->OnGroupVisualsChanged();
  group_views_->UpdateBounds();
  ASSERT_EQ(id_, tab_strip_controller_->GetFocusedGroup());
  ASSERT_TRUE(unfocus_button->GetVisible());

  views::test::ButtonTestApi(unfocus_button)
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), ui::EventTimeForNow(), 0, 0));

  EXPECT_EQ(std::nullopt, tab_strip_controller_->GetFocusedGroup());
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "TabGroups_TabGroupHeader_UnfocusGroupButton"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "TabGroups_TabGroupHeader_UnfocusNonGroupTabsButton"));
}

TEST_F(TabGroupViewsTest, UnfocusButtonClickOnEphemeralGroupRecordsAction) {
  base::UserActionTester user_action_tester;
  TabGroupHeader* header = group_views_->header();
  TabGroupUnfocusButton* unfocus_button = header->unfocus_chip_for_testing();
  ASSERT_NE(nullptr, unfocus_button);

  TabGroup* const tab_group = tab_strip_controller_->GetTabGroup(id_);
  ASSERT_NE(nullptr, tab_group);
  tab_group->SetIsEphemeral(true);

  tab_strip_controller_->SetFocusedGroupForTesting(id_);
  group_views_->OnGroupVisualsChanged();
  group_views_->UpdateBounds();
  ASSERT_EQ(id_, tab_strip_controller_->GetFocusedGroup());
  ASSERT_TRUE(unfocus_button->GetVisible());

  views::test::ButtonTestApi(unfocus_button)
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), ui::EventTimeForNow(), 0, 0));

  EXPECT_EQ(std::nullopt, tab_strip_controller_->GetFocusedGroup());
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "TabGroups_TabGroupHeader_UnfocusNonGroupTabsButton"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "TabGroups_TabGroupHeader_UnfocusGroupButton"));
}

TEST_F(TabGroupViewsTest, CollapsedHeaderTrailingSeparatorVisibility) {
  TabGroupHeader* header = group_views_->header();
  Tab* tab = tab_container_->AddChildView(
      std::make_unique<Tab>(tabs::TabHandle(1), tab_slot_controller_.get()));
  tab->SetGroup(id_);

  header->SetBounds(0, 0, 100, 41);
  tab->SetBounds(50, 0, 100, 41);

  // When the group is expanded, its header does not show a trailing separator.
  EXPECT_EQ(header->GetSeparatorOpacitiesForTesting().left, 0.0f);
  EXPECT_EQ(header->GetSeparatorOpacitiesForTesting().right, 0.0f);

  // When the group is collapsed, its header shows a trailing separator.
  tab_strip_controller_->SetVisualDataForGroup(
      id_, tab_groups::TabGroupVisualData(
               u"Group 1", tab_groups::TabGroupColorId::kGrey, true));
  tab->SetVisible(false);
  group_views_->OnGroupVisualsChanged();
  group_views_->UpdateBounds();

  EXPECT_EQ(header->GetSeparatorOpacitiesForTesting().left, 0.0f);
  EXPECT_EQ(header->GetSeparatorOpacitiesForTesting().right, 1.0f);

  // Verify painting actually draws the separator at the expected bounds.
  gfx::Canvas canvas(header->size(), 1.0f, false);
  header->OnPaint(&canvas);
  const gfx::RectF separator_bounds =
      HorizontalTabStyleViews::GetSeparatorBounds(header->bounds(), 1.0f,
                                                  /*stroke_thickness=*/0)
          .trailing;
  EXPECT_NE(canvas.GetBitmap().getColor(separator_bounds.CenterPoint().x(),
                                        separator_bounds.CenterPoint().y()),
            SK_ColorTRANSPARENT);

  // When focus mode is active, the trailing separator is hidden.
  tab_strip_controller_->SetFocusedGroupForTesting(id_);
  EXPECT_EQ(header->GetSeparatorOpacitiesForTesting().right, 0.0f);
}

TEST_F(TabGroupViewsTest, AgentIconShownInTitledAndUntitledHeader) {
  TabGroupHeader* header = group_views_->header();
  const views::ImageView* icon = header->sync_icon_for_testing();
  ASSERT_NE(nullptr, icon);

  SetGroupTitle(u"Agent");
  const int width_without_icon = title_chip()->width();
  EXPECT_FALSE(icon->GetVisible());

  SkBitmap bitmap;
  bitmap.allocN32Pixels(24, 24);
  bitmap.eraseColor(SK_ColorBLUE);
  const ui::ImageModel agent_icon =
      ui::ImageModel::FromImageSkia(gfx::ImageSkia::CreateFrom1xBitmap(bitmap));

  tabs::TabGroupData data;
  data.agent_icon = agent_icon;
  header->ApplyTabGroupDataForTesting(data);

  EXPECT_TRUE(icon->GetVisible());
  EXPECT_EQ(gfx::Size(16, 16), icon->GetImageBounds().size());
  EXPECT_GT(title_chip()->width(), width_without_icon);
  EXPECT_LT(icon->bounds().right(), title_label()->x());

  // Untitled group headers center the agent icon inside the chip.
  SetGroupTitle(u"");
  EXPECT_TRUE(icon->GetVisible());
  EXPECT_EQ(title_chip()->GetLocalBounds().CenterPoint(),
            icon->bounds().CenterPoint());

  // Vector icons (such as the agent placeholder icon) are recolored for
  // contrast against the header chip.
  SetGroupTitle(u"Agent");
  data.agent_icon =
      ui::ImageModel::FromVectorIcon(views::kCloseIcon, ui::kColorIcon);
  header->ApplyTabGroupDataForTesting(data);
  EXPECT_TRUE(icon->GetVisible());
  EXPECT_TRUE(icon->GetImageModel().IsVectorIcon());
  EXPECT_EQ(gfx::Size(16, 16), icon->GetImageModel().Size());
  auto* label = views::AsViewClass<views::Label>(title_label());
  ASSERT_NE(nullptr, label);
  const ui::ColorProvider* cp = header->GetColorProvider();
  ASSERT_NE(nullptr, cp);
  EXPECT_NE(ui::ColorVariant(ui::kColorIcon),
            icon->GetImageModel().GetVectorIcon().color());
  EXPECT_EQ(label->GetEnabledColor(),
            icon->GetImageModel().GetVectorIcon().color().ResolveToSkColor(cp));

  // Ephemeral Focus Mode groups omit the agent icon even when set in data.
  TabGroup* const tab_group = tab_strip_controller_->GetTabGroup(id_);
  ASSERT_NE(nullptr, tab_group);
  tab_group->SetIsEphemeral(true);
  group_views_->OnGroupVisualsChanged();
  EXPECT_FALSE(icon->GetVisible());
  tab_group->SetIsEphemeral(false);
  group_views_->OnGroupVisualsChanged();
  EXPECT_TRUE(icon->GetVisible());

  // Clearing the agent icon hides the header icon and restores chip width.
  data.agent_icon = ui::ImageModel();
  header->ApplyTabGroupDataForTesting(data);
  EXPECT_FALSE(icon->GetVisible());
  EXPECT_EQ(width_without_icon, title_chip()->width());
}

TEST_F(TabGroupViewsTest, AgentGroupUsesBlueGradientBackground) {
  TabGroupHeader* header = group_views_->header();
  SetGroupTitle(u"Q4 Launch");

  SkBitmap icon_bitmap;
  icon_bitmap.allocN32Pixels(16, 16);
  icon_bitmap.eraseColor(SK_ColorBLACK);
  tabs::TabGroupData data;
  data.agent_icon = ui::ImageModel::FromImageSkia(
      gfx::ImageSkia::CreateFrom1xBitmap(icon_bitmap));
  header->ApplyTabGroupDataForTesting(data);

  ASSERT_NE(nullptr, title_chip()->background());
  const ui::ColorProvider* cp = header->GetColorProvider();
  ASSERT_NE(nullptr, cp);
  const SkColor start_color =
      cp->GetColor(kColorTabGroupAgentHeaderBackgroundGradientStart);
  const SkColor end_color =
      cp->GetColor(kColorTabGroupAgentHeaderBackgroundGradientEnd);
  auto* label = views::AsViewClass<views::Label>(title_label());
  ASSERT_NE(nullptr, label);
  EXPECT_EQ(cp->GetColor(kColorTabGroupAgentHeaderForeground),
            label->GetEnabledColor());

  {
    gfx::Canvas canvas(title_chip()->size(), 1.0f, /*is_opaque=*/false);
    title_chip()->background()->Paint(&canvas, title_chip());
    const SkBitmap bitmap = canvas.GetBitmap();
    EXPECT_EQ(start_color, bitmap.getColor(8, 3));
    EXPECT_EQ(end_color, bitmap.getColor(title_chip()->width() - 8,
                                         title_chip()->height() - 3));
  }

  // Untitled agent group chips also render with the blue gradient.
  SetGroupTitle(u"");
  ASSERT_NE(nullptr, title_chip()->background());
  {
    gfx::Canvas canvas(title_chip()->size(), 1.0f, /*is_opaque=*/false);
    title_chip()->background()->Paint(&canvas, title_chip());
    const SkBitmap bitmap = canvas.GetBitmap();
    EXPECT_EQ(start_color, bitmap.getColor(4, 1));
    EXPECT_EQ(end_color, bitmap.getColor(title_chip()->width() - 5,
                                         title_chip()->height() - 2));
  }

  // Focus mode unfocus chip matches the agent group's blue palette.
  SetGroupTitle(u"Q4 Launch");
  tab_strip_controller_->SetFocusedGroupForTesting(id_);
  group_views_->OnGroupVisualsChanged();
  TabGroupUnfocusButton* unfocus_button = header->unfocus_chip_for_testing();
  ASSERT_NE(nullptr, unfocus_button);
  ASSERT_TRUE(unfocus_button->GetVisible());
  ASSERT_NE(nullptr, unfocus_button->background());
  EXPECT_EQ(start_color,
            unfocus_button->background()->color().ResolveToSkColor(cp));

  // Clearing the agent icon restores solid backgrounds on both the title chip
  // and the unfocus chip.
  data.agent_icon = ui::ImageModel();
  header->ApplyTabGroupDataForTesting(data);
  {
    gfx::Canvas canvas(title_chip()->size(), 1.0f, /*is_opaque=*/false);
    title_chip()->background()->Paint(&canvas, title_chip());
    const SkBitmap bitmap = canvas.GetBitmap();
    EXPECT_EQ(
        bitmap.getColor(8, 3),
        bitmap.getColor(title_chip()->width() - 8, title_chip()->height() - 3));
    EXPECT_NE(start_color, bitmap.getColor(8, 3));
  }
  EXPECT_NE(start_color,
            unfocus_button->background()->color().ResolveToSkColor(cp));
}
