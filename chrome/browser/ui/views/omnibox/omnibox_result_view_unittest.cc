// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/omnibox_result_view.h"

#include <memory>

#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_theme.h"
#include "chrome/browser/ui/views/omnibox/omnibox_header_view.h"
#include "chrome/browser/ui/views/omnibox/omnibox_match_cell_view.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_view_views.h"
#include "chrome/browser/ui/views/omnibox/omnibox_row_view.h"
#include "chrome/browser/ui/views/omnibox/omnibox_text_view.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/omnibox/browser/test_omnibox_client.h"
#include "components/search_engines/template_url_service.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/omnibox_proto/types.pb.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/display/test/test_screen.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/event_utils.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/widget/widget.h"

#if defined(USE_AURA)
#include "ui/aura/env.h"
#endif

namespace {

// An arbitrary index for the result view under test. Used to test the selection
// state. There are 6 results total so the index should be in the range 0-5.
static constexpr size_t kTestResultViewIndex = 4;

class TestOmniboxPopupViewViews : public OmniboxPopupViewViews {
 public:
  explicit TestOmniboxPopupViewViews(OmniboxController* controller)
      : OmniboxPopupViewViews(/*omnibox_view=*/nullptr,
                              controller,
                              /*location_bar_view=*/nullptr),
        selection_(
            OmniboxPopupSelection(0,
                                  OmniboxPopupSelection::LineState::kNormal)) {}

  TestOmniboxPopupViewViews(const TestOmniboxPopupViewViews&) = delete;
  TestOmniboxPopupViewViews& operator=(const TestOmniboxPopupViewViews&) =
      delete;

  void SetSelectedIndex(size_t index) override { selection_.line = index; }

  size_t GetSelectedIndex() const override { return selection_.line; }

  OmniboxPopupSelection GetSelection() const override { return selection_; }

 private:
  OmniboxPopupSelection selection_;
};

}  // namespace

class OmniboxResultViewTest : public ChromeViewsTestBase {
 public:
  void SetUp() override {
#if !defined(USE_AURA)
    test_screen_ = std::make_unique<display::test::TestScreen>();
    display::Screen::SetScreenInstance(test_screen_.get());
#endif
    ChromeViewsTestBase::SetUp();

    // Create a widget and assign bounds to support calls to HitTestPoint.
    widget_ =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);

    omnibox_controller_ = std::make_unique<OmniboxController>(
        std::make_unique<TestOmniboxClient>());
    popup_view_ =
        std::make_unique<TestOmniboxPopupViewViews>(omnibox_controller_.get());
    result_view_ =
        new OmniboxResultView(popup_view_.get(), kTestResultViewIndex);

    views::View* root_view = widget_->GetRootView();
    root_view->SetBoundsRect(gfx::Rect(0, 0, 500, 500));
    result_view_->SetBoundsRect(gfx::Rect(0, 0, 100, 100));
    root_view->AddChildViewRaw(result_view_.get());

    // Start by not hovering over the result view.
    FakeMouseEvent(ui::EventType::kMouseMoved, 0, 200, 200);
  }

  void TearDown() override {
    result_view_ = nullptr;
    widget_.reset();
    ChromeViewsTestBase::TearDown();
    display::Screen::SetScreenInstance(nullptr);
    test_screen_.reset();
  }

  // Also sets the fake screen's mouse cursor to 0, 0.
  ui::MouseEvent FakeMouseEvent(ui::EventType type, int flags) {
    return FakeMouseEvent(type, flags, 0, 0);
  }

  // Also sets the fake screen's mouse cursor to |x|, |y|.
  ui::MouseEvent FakeMouseEvent(ui::EventType type,
                                int flags,
                                float x,
                                float y) {
#if !defined(USE_AURA)
    test_screen_->set_cursor_screen_point(gfx::Point(x, y));
#else
    aura::Env::GetInstance()->SetLastMouseLocation(gfx::Point(x, y));
#endif
    return ui::MouseEvent(type, gfx::Point(x, y), gfx::Point(),
                          ui::EventTimeForNow(), flags, 0);
  }

  OmniboxController* omnibox_controller() { return omnibox_controller_.get(); }
  OmniboxEditModel* edit_model() { return omnibox_controller_->edit_model(); }
  OmniboxPopupViewViews* popup_view() { return popup_view_.get(); }
  OmniboxResultView* result_view() { return result_view_; }

 private:
  std::unique_ptr<OmniboxController> omnibox_controller_;
  std::unique_ptr<TestOmniboxPopupViewViews> popup_view_;
  std::unique_ptr<views::Widget> widget_;
  raw_ptr<OmniboxResultView> result_view_ = nullptr;

  std::unique_ptr<display::test::TestScreen> test_screen_;
};

TEST_F(OmniboxResultViewTest, MousePressedWithLeftButtonSelectsThisResult) {
  EXPECT_NE(OmniboxPartState::SELECTED, result_view()->GetThemeState());
  EXPECT_NE(popup_view()->GetSelectedIndex(), kTestResultViewIndex);

  // Right button press should not select.
  result_view()->OnMousePressed(
      FakeMouseEvent(ui::EventType::kMousePressed, ui::EF_RIGHT_MOUSE_BUTTON));
  EXPECT_NE(OmniboxPartState::SELECTED, result_view()->GetThemeState());
  EXPECT_NE(popup_view()->GetSelectedIndex(), kTestResultViewIndex);

  // Middle button press should not select.
  result_view()->OnMousePressed(
      FakeMouseEvent(ui::EventType::kMousePressed, ui::EF_MIDDLE_MOUSE_BUTTON));
  EXPECT_NE(OmniboxPartState::SELECTED, result_view()->GetThemeState());
  EXPECT_NE(popup_view()->GetSelectedIndex(), kTestResultViewIndex);

  // Multi-button press should not select.
  result_view()->OnMousePressed(
      FakeMouseEvent(ui::EventType::kMousePressed,
                     ui::EF_LEFT_MOUSE_BUTTON | ui::EF_RIGHT_MOUSE_BUTTON));
  EXPECT_NE(OmniboxPartState::SELECTED, result_view()->GetThemeState());
  EXPECT_NE(popup_view()->GetSelectedIndex(), kTestResultViewIndex);

  // Left button press should select.
  result_view()->OnMousePressed(
      FakeMouseEvent(ui::EventType::kMousePressed, ui::EF_LEFT_MOUSE_BUTTON));
  EXPECT_EQ(OmniboxPartState::SELECTED, result_view()->GetThemeState());
  EXPECT_EQ(popup_view()->GetSelectedIndex(), kTestResultViewIndex);
}

TEST_F(OmniboxResultViewTest, MouseDragWithLeftButtonSelectsThisResult) {
  EXPECT_NE(OmniboxPartState::SELECTED, result_view()->GetThemeState());
  EXPECT_NE(popup_view()->GetSelectedIndex(), kTestResultViewIndex);

  // Right button drag should not select.
  result_view()->OnMouseDragged(
      FakeMouseEvent(ui::EventType::kMouseDragged, ui::EF_RIGHT_MOUSE_BUTTON));
  EXPECT_NE(OmniboxPartState::SELECTED, result_view()->GetThemeState());
  EXPECT_NE(popup_view()->GetSelectedIndex(), kTestResultViewIndex);

  // Middle button drag should not select.
  result_view()->OnMouseDragged(
      FakeMouseEvent(ui::EventType::kMouseDragged, ui::EF_MIDDLE_MOUSE_BUTTON));
  EXPECT_NE(OmniboxPartState::SELECTED, result_view()->GetThemeState());
  EXPECT_NE(popup_view()->GetSelectedIndex(), kTestResultViewIndex);

  // Multi-button drag should not select.
  result_view()->OnMouseDragged(
      FakeMouseEvent(ui::EventType::kMouseDragged,
                     ui::EF_LEFT_MOUSE_BUTTON | ui::EF_RIGHT_MOUSE_BUTTON));
  EXPECT_NE(OmniboxPartState::SELECTED, result_view()->GetThemeState());
  EXPECT_NE(popup_view()->GetSelectedIndex(), kTestResultViewIndex);

  // Left button drag should select.
  result_view()->OnMouseDragged(
      FakeMouseEvent(ui::EventType::kMouseDragged, ui::EF_LEFT_MOUSE_BUTTON));
  EXPECT_EQ(OmniboxPartState::SELECTED, result_view()->GetThemeState());
  EXPECT_EQ(popup_view()->GetSelectedIndex(), kTestResultViewIndex);
}

TEST_F(OmniboxResultViewTest, MouseDragWithNonLeftButtonSetsHoveredState) {
  EXPECT_NE(OmniboxPartState::HOVERED, result_view()->GetThemeState());

  // Right button drag should put the view in the HOVERED state.
  result_view()->OnMouseDragged(FakeMouseEvent(
      ui::EventType::kMouseDragged, ui::EF_RIGHT_MOUSE_BUTTON, 50, 50));
  EXPECT_EQ(OmniboxPartState::HOVERED, result_view()->GetThemeState());

  // Left button drag should take the view out of the HOVERED state.
  result_view()->OnMouseDragged(FakeMouseEvent(
      ui::EventType::kMouseDragged, ui::EF_LEFT_MOUSE_BUTTON, 200, 200));
  EXPECT_NE(OmniboxPartState::HOVERED, result_view()->GetThemeState());
}

TEST_F(OmniboxResultViewTest, MouseDragOutOfViewCancelsHoverState) {
  EXPECT_NE(OmniboxPartState::HOVERED, result_view()->GetThemeState());

  // Right button drag in the view should put the view in the HOVERED state.
  result_view()->OnMouseDragged(FakeMouseEvent(
      ui::EventType::kMouseDragged, ui::EF_RIGHT_MOUSE_BUTTON, 50, 50));
  EXPECT_EQ(OmniboxPartState::HOVERED, result_view()->GetThemeState());

  // Right button drag outside of the view should revert the HOVERED state.
  result_view()->OnMouseDragged(FakeMouseEvent(
      ui::EventType::kMouseDragged, ui::EF_RIGHT_MOUSE_BUTTON, 200, 200));
  EXPECT_NE(OmniboxPartState::HOVERED, result_view()->GetThemeState());
}

TEST_F(OmniboxResultViewTest, MouseEnterAndExitSetsHoveredState) {
  EXPECT_NE(OmniboxPartState::HOVERED, result_view()->GetThemeState());

  // The mouse entering the view should put the view in the HOVERED state.
  result_view()->OnMouseMoved(
      FakeMouseEvent(ui::EventType::kMouseMoved, 0, 50, 50));
  EXPECT_EQ(OmniboxPartState::HOVERED, result_view()->GetThemeState());

  // Continuing to move over the view should not change the state.
  result_view()->OnMouseMoved(
      FakeMouseEvent(ui::EventType::kMouseMoved, 0, 50, 50));
  EXPECT_EQ(OmniboxPartState::HOVERED, result_view()->GetThemeState());

  // But exiting should revert the HOVERED state.
  result_view()->OnMouseExited(
      FakeMouseEvent(ui::EventType::kMouseMoved, 0, 200, 200));
  EXPECT_NE(OmniboxPartState::HOVERED, result_view()->GetThemeState());
}

TEST_F(OmniboxResultViewTest, MouseEnterAndExitSetsHoveredAccessibleState) {
  ui::AXNodeData node_data;
  result_view()->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  EXPECT_FALSE(result_view()->GetViewAccessibility().GetIsHovered());
  EXPECT_FALSE(node_data.HasState(ax::mojom::State::kHovered));

  // The mouse entering the view should put the view in the HOVERED state.
  result_view()->OnMouseEntered(
      FakeMouseEvent(ui::EventType::kMouseMoved, 0, 50, 50));
  node_data = ui::AXNodeData();
  result_view()->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  EXPECT_TRUE(result_view()->GetViewAccessibility().GetIsHovered());
  EXPECT_TRUE(node_data.HasState(ax::mojom::State::kHovered));

  // Continuing to move over the view should not change the state.
  result_view()->OnMouseMoved(
      FakeMouseEvent(ui::EventType::kMouseMoved, 0, 50, 50));
  node_data = ui::AXNodeData();
  result_view()->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  EXPECT_TRUE(result_view()->GetViewAccessibility().GetIsHovered());
  EXPECT_TRUE(node_data.HasState(ax::mojom::State::kHovered));

  // But exiting should revert the HOVERED state.
  result_view()->OnMouseExited(
      FakeMouseEvent(ui::EventType::kMouseMoved, 0, 200, 200));
  node_data = ui::AXNodeData();
  result_view()->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  EXPECT_FALSE(result_view()->GetViewAccessibility().GetIsHovered());
  EXPECT_FALSE(node_data.HasState(ax::mojom::State::kHovered));
}

TEST_F(OmniboxResultViewTest, AccessibleProperties) {
  // Check accessibility of result.
  std::u16string match_url = u"https://google.com";
  AutocompleteMatch match(nullptr, 500, false,
                          omnibox::AutocompleteMatchType::kHistoryTitle);
  match.contents = match_url;
  match.contents_class.emplace_back(0, ACMatchClassification::URL);
  match.destination_url = GURL(match_url);
  match.description = u"Google";
  match.allowed_to_be_default_match = true;
  result_view()->SetMatch(match);
  ui::AXNodeData result_node_data;
  result_view()->GetViewAccessibility().GetAccessibleNodeData(
      &result_node_data);
  EXPECT_EQ(result_node_data.role, ax::mojom::Role::kListBoxOption);
  EXPECT_EQ(result_node_data.GetDefaultActionVerb(),
            ax::mojom::DefaultActionVerb::kOpen);
  EXPECT_EQ(
      result_node_data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet),
      int{kTestResultViewIndex} + 1);

  int result_size = static_cast<int>(
      omnibox_controller()->autocomplete_controller()->result().size());
  EXPECT_EQ(result_size, result_node_data.GetIntAttribute(
                             ax::mojom::IntAttribute::kSetSize));

  // Check accessibility of list box.
  ui::AXNodeData popup_node_data;
  popup_view()->GetViewAccessibility().GetAccessibleNodeData(&popup_node_data);
  EXPECT_EQ(popup_node_data.role, ax::mojom::Role::kListBox);
  EXPECT_FALSE(popup_node_data.HasState(ax::mojom::State::kExpanded));
  EXPECT_TRUE(popup_node_data.HasState(ax::mojom::State::kCollapsed));
  EXPECT_TRUE(popup_node_data.HasState(ax::mojom::State::kInvisible));
  EXPECT_FALSE(
      popup_node_data.HasIntAttribute(ax::mojom::IntAttribute::kPopupForId));
}

TEST_F(OmniboxResultViewTest, StarterPackMatch) {
  AutocompleteMatch match(nullptr, 1350, false,
                          omnibox::AutocompleteMatchType::kStarterPack);
  result_view()->SetMatch(match);
  // No assertions necessary; just exercising code paths for starter pack match.
}

TEST_F(OmniboxResultViewTest, FeaturedEnterpriseSearchMatch) {
  AutocompleteMatch match(
      nullptr, 1350, false,
      omnibox::AutocompleteMatchType::kFeaturedEnterpriseSearch);
  result_view()->SetMatch(match);
  // No assertions necessary; just exercising code paths for featured Enterprise
  // search match.
}

TEST_F(OmniboxResultViewTest, AgentExtensionMatch) {
  auto* client =
      static_cast<TestOmniboxClient*>(omnibox_controller()->client());
  TemplateURLService* turl_service = client->GetTemplateURLService();
  turl_service->Load();

  const base::Time install_time = base::Time::FromSecondsSinceUnixEpoch(100);
  turl_service->RegisterExtensionControlledTURL(
      "ext_agent", "Agent Ext", "@agent",
      "chrome-extension://ext_agent/?q={searchTerms}", install_time,
      /*unscoped_mode_allowed=*/false);
  turl_service->RegisterExtensionControlledTURL(
      "ext_plain", "Plain Ext", "@plain",
      "chrome-extension://ext_plain/?q={searchTerms}", install_time,
      /*unscoped_mode_allowed=*/false);

  ON_CALL(*client, GetExtensionIcon(testing::_))
      .WillByDefault(
          testing::Return(gfx::test::CreateImage(16, 16, SK_ColorYELLOW)));

  AutocompleteMatch agent_match(
      nullptr, 1350, false,
      omnibox::AutocompleteMatchType::kFeaturedAgentExtensionSearch);
  agent_match.keyword = u"@agent";
  result_view()->SetMatch(agent_match);
  EXPECT_EQ(result_view()
                ->suggestion_view_for_testing()
                ->icon()
                ->GetImageModel()
                .Size(),
            gfx::Size(28, 28));

  AutocompleteMatch plain_match(
      nullptr, 1350, false, omnibox::AutocompleteMatchType::kSearchOtherEngine);
  plain_match.from_keyword = true;
  plain_match.keyword = u"@plain";
  result_view()->SetMatch(plain_match);
  EXPECT_EQ(result_view()
                ->suggestion_view_for_testing()
                ->icon()
                ->GetImageModel()
                .Size(),
            gfx::Size(16, 16));
}

TEST_F(OmniboxResultViewTest, ContextualSecondaryText) {
  OmniboxMatchCellView* suggestion_view = result_view()->suggestion_view_;
  OmniboxTextView* description_view = suggestion_view->description();

  // 1. Test subtype-based identification.
  {
    AutocompleteMatch match;
    match.subtypes.insert(omnibox::SuggestSubtype::SUBTYPE_CONTEXTUAL_SEARCH);
    match.description = u"secondary text";
    result_view()->SetMatch(match);

    // Initially not hovered or selected, so description should be hidden.
    EXPECT_FALSE(description_view->GetVisible());

    // Hovering should show the description.
    result_view()->OnMouseEntered(
        FakeMouseEvent(ui::EventType::kMouseEntered, 0));
    EXPECT_TRUE(description_view->GetVisible());

    // Un-hovering should hide it again.
    result_view()->OnMouseExited(
        FakeMouseEvent(ui::EventType::kMouseMoved, 0, 200, 200));
    EXPECT_FALSE(description_view->GetVisible());
  }

  // 2. Test reusability (contextual -> normal).
  {
    AutocompleteMatch normal_match;
    normal_match.description = u"normal description";
    // Reuse the view that was previously contextual.
    result_view()->SetMatch(normal_match);

    // Normal suggestions should always show their description.
    EXPECT_TRUE(description_view->GetVisible());
  }
}
