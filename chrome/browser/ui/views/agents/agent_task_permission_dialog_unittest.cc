// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_task_permission_dialog.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/agents/agent_task_permission_request.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/tab_interface.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_id.h"
#include "ui/color/color_variant.h"
#include "ui/compositor/canvas_painter.h"
#include "ui/compositor/layer.h"
#include "ui/events/test/test_event.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/accessibility/accessibility_paint_checks.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/controls/button/checkbox.h"
#include "ui/views/controls/combobox/combobox.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/paint_info.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace agents {
namespace {

using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Not;
using ::testing::UnorderedElementsAre;

constexpr int32_t kWriteTabId = 1;
constexpr int32_t kReadTabId = 2;

AgentTaskPermissionRequest CreateRequest() {
  AgentTaskPermissionRequest request;
  request.agent_title = u"Test Agent";
  request.task_title = u"Book a flight";
  request.task_description = u"Find a Friday morning flight to Munich.";
  AgentTaskPermissionTab write_tab;
  write_tab.handle = tabs::TabHandle(kWriteTabId);
  write_tab.title = u"Flight search";
  write_tab.origin =
      url::Origin::Create(GURL("https://airline.example/search"));
  request.write_tabs.push_back(std::move(write_tab));

  AgentTaskPermissionTab read_tab;
  read_tab.handle = tabs::TabHandle(kReadTabId);
  read_tab.title = u"Calendar";
  read_tab.origin = url::Origin::Create(GURL("https://calendar.example/"));
  request.read_tabs.push_back(std::move(read_tab));

  request.allowed_origins.push_back(
      url::Origin::Create(GURL("https://hotel.example/")));
  return request;
}

template <typename T>
void CollectViewsOfType(views::View* view, std::vector<T*>& out) {
  if (auto* typed = views::AsViewClass<T>(view)) {
    out.push_back(typed);
  }
  for (views::View* child : view->children()) {
    CollectViewsOfType(child, out);
  }
}

void CollectLabelTexts(const views::View* view,
                       std::vector<std::u16string>& texts) {
  if (const auto* label = views::AsViewClass<views::Label>(view)) {
    texts.emplace_back(label->GetText());
  }
  for (const views::View* child : view->children()) {
    CollectLabelTexts(child, texts);
  }
}

// Paints each visible paint root (the widget root and drawable layer-backed
// views) so paint-time accessibility and subpixel-rendering checks run across
// the entire dialog, returning the number of non-empty labels painted.
int PaintViewTree(views::View* view,
                  bool is_paint_root = true,
                  bool parent_painted = false) {
  // Skip hidden subtrees to match real compositor paint walks.
  if (!view->GetVisible()) {
    return 0;
  }
  // Treat each layer as its own paint root because PaintChildren skips layers.
  const bool is_layer_root = view->layer() != nullptr;
  bool painted = parent_painted;
  if (is_paint_root || is_layer_root) {
    // Match OnPaintLayer by using the layer's bounds for layer-backed roots.
    const gfx::Size size = is_layer_root ? view->layer()->size() : view->size();
    // Skip empty or non-drawn layers (such as LAYER_NOT_DRAWN viewports).
    painted = !size.IsEmpty() &&
              (!is_layer_root || view->layer()->ShouldSchedulePaint());
    if (painted) {
      // Rasterize into a scratch bitmap so Label::PaintText runs in full.
      SkBitmap bitmap;
      ui::CanvasPainter painter(&bitmap, size, /*device_scale_factor=*/1.0f,
                                SK_ColorTRANSPARENT, /*is_pixel_canvas=*/false);
      // Use the root PaintInfo entry point to trigger paint-time view DCHECKs.
      view->Paint(
          views::PaintInfo::CreateRootPaintInfo(painter.context(), size));
    }
  }
  int painted_labels = 0;
  // Count painted non-empty labels so the test cannot pass on an empty layout.
  if (painted) {
    if (const auto* label = views::AsViewClass<views::Label>(view);
        label && !label->GetText().empty() &&
        !label->GetContentsBounds().IsEmpty()) {
      ++painted_labels;
    }
  }
  // Recurse through all children so nested layers (e.g., scroll viewports) run.
  for (views::View* child : view->children()) {
    painted_labels += PaintViewTree(child, /*is_paint_root=*/false, painted);
  }
  return painted_labels;
}

// Finds the innermost enclosing ScrollView so the tab-list card's scroller is
// distinguished from BubbleDialogModelHost's outer ScrollView.
views::ScrollView* FindEnclosingScrollView(views::View* view) {
  for (views::View* current = view->parent(); current;
       current = current->parent()) {
    if (auto* scroll_view = views::AsViewClass<views::ScrollView>(current)) {
      return scroll_view;
    }
  }
  return nullptr;
}

class AgentTaskPermissionDialogTest : public ChromeViewsTestBase {
 protected:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    parent_widget_ =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                         views::Widget::InitParams::TYPE_WINDOW);
    parent_widget_->Show();
  }

  void TearDown() override {
    parent_widget_.reset();
    ChromeViewsTestBase::TearDown();
  }

  // Shows the dialog for `request` as a window-modal child of
  // `parent_widget_`. Results are appended to `results_`.
  void ShowDialog(AgentTaskPermissionRequest request) {
    auto host = views::BubbleDialogModelHost::CreateModal(
        CreateAgentTaskPermissionDialogModel(
            std::move(request),
            base::BindOnce(&AgentTaskPermissionDialogTest::OnDecision,
                           base::Unretained(this))),
        ui::mojom::ModalType::kWindow);
    dialog_delegate_ = host.get();
    dialog_widget_ = views::DialogDelegate::CreateDialogWidget(
        std::move(host), GetContext(), parent_widget_->GetNativeView());
    dialog_widget_->Show();
  }

  void AcceptDialogAndWait() {
    views::test::WidgetDestroyedWaiter waiter(dialog_widget_);
    views::DialogDelegate* delegate = std::exchange(dialog_delegate_, nullptr);
    dialog_widget_ = nullptr;
    delegate->AcceptDialog();
    waiter.Wait();
  }

  void CancelDialogAndWait() {
    views::test::WidgetDestroyedWaiter waiter(dialog_widget_);
    views::DialogDelegate* delegate = std::exchange(dialog_delegate_, nullptr);
    dialog_widget_ = nullptr;
    delegate->CancelDialog();
    waiter.Wait();
  }

  void CloseWithReasonAndWait(views::Widget::ClosedReason reason) {
    views::test::WidgetDestroyedWaiter waiter(dialog_widget_);
    views::Widget* widget = std::exchange(dialog_widget_, nullptr);
    dialog_delegate_ = nullptr;
    widget->CloseWithReason(reason);
    waiter.Wait();
  }

  void CloseDialogNow() {
    views::Widget* widget = std::exchange(dialog_widget_, nullptr);
    dialog_delegate_ = nullptr;
    if (widget) {
      widget->CloseNow();
    }
  }

  std::vector<std::u16string> GetDialogLabelTexts() const {
    std::vector<std::u16string> texts;
    CollectLabelTexts(dialog_widget_->GetRootView(), texts);
    return texts;
  }

  std::string GetAllDialogText() const {
    return base::UTF16ToUTF8(base::JoinString(GetDialogLabelTexts(), u"\n"));
  }

  std::vector<views::Checkbox*> GetTabCheckboxes() const {
    std::vector<views::Checkbox*> checkboxes;
    CollectViewsOfType(dialog_widget_->GetRootView(), checkboxes);
    return checkboxes;
  }

  std::vector<views::Combobox*> GetTabComboboxes() const {
    std::vector<views::Combobox*> comboboxes;
    CollectViewsOfType(dialog_widget_->GetRootView(), comboboxes);
    return comboboxes;
  }

  void OnDecision(AgentTaskPermissionResult result) {
    results_.push_back(std::move(result));
  }

  std::unique_ptr<views::Widget> parent_widget_;
  raw_ptr<views::Widget> dialog_widget_ = nullptr;
  raw_ptr<views::BubbleDialogModelHost> dialog_delegate_ = nullptr;
  std::vector<AgentTaskPermissionResult> results_;
};

TEST_F(AgentTaskPermissionDialogTest, AllowButtonAllowsExactlyOnce) {
  ShowDialog(CreateRequest());

  AcceptDialogAndWait();

  ASSERT_EQ(1u, results_.size());
  EXPECT_EQ(AgentTaskPermissionDecision::kAllowed, results_[0].decision);
  EXPECT_THAT(results_[0].allowed_write_tabs,
              ElementsAre(tabs::TabHandle(kWriteTabId)));
  EXPECT_THAT(results_[0].allowed_read_tabs,
              ElementsAre(tabs::TabHandle(kReadTabId)));
}

TEST_F(AgentTaskPermissionDialogTest, DenyButtonDeniesExactlyOnce) {
  ShowDialog(CreateRequest());

  CancelDialogAndWait();

  ASSERT_EQ(1u, results_.size());
  EXPECT_EQ(AgentTaskPermissionDecision::kDenied, results_[0].decision);
  EXPECT_THAT(results_[0].allowed_write_tabs, IsEmpty());
  EXPECT_THAT(results_[0].allowed_read_tabs, IsEmpty());
}

TEST_F(AgentTaskPermissionDialogTest, CloseButtonDismisses) {
  ShowDialog(CreateRequest());

  CloseWithReasonAndWait(views::Widget::ClosedReason::kCloseButtonClicked);

  ASSERT_EQ(1u, results_.size());
  EXPECT_EQ(AgentTaskPermissionDecision::kDismissed, results_[0].decision);
  EXPECT_THAT(results_[0].allowed_write_tabs, IsEmpty());
  EXPECT_THAT(results_[0].allowed_read_tabs, IsEmpty());
}

// The dialog must fail closed when its browser window goes away while the
// prompt is still showing.
TEST_F(AgentTaskPermissionDialogTest, ClosingParentWindowDismisses) {
  ShowDialog(CreateRequest());
  views::test::WidgetDestroyedWaiter waiter(dialog_widget_);
  dialog_widget_ = nullptr;
  dialog_delegate_ = nullptr;
  EXPECT_THAT(results_, IsEmpty());

  parent_widget_.reset();
  waiter.Wait();

  ASSERT_EQ(1u, results_.size());
  EXPECT_EQ(AgentTaskPermissionDecision::kDismissed, results_[0].decision);
  EXPECT_THAT(results_[0].allowed_write_tabs, IsEmpty());
  EXPECT_THAT(results_[0].allowed_read_tabs, IsEmpty());
}

TEST_F(AgentTaskPermissionDialogTest, DefaultButtonIsDeny) {
  ShowDialog(CreateRequest());

  EXPECT_EQ(dialog_delegate_->GetDefaultDialogButton(),
            static_cast<int>(ui::mojom::DialogButton::kCancel));
  EXPECT_FALSE(dialog_delegate_->ShouldAllowKeyEventsDuringInputProtection());

  CloseDialogNow();
}

TEST_F(AgentTaskPermissionDialogTest, ShowsStructuredTabsAndSites) {
  ShowDialog(CreateRequest());

  const std::string all_text = GetAllDialogText();
  EXPECT_THAT(all_text, HasSubstr("Your open tabs"));
  EXPECT_THAT(all_text, HasSubstr("Book a flight"));
  EXPECT_THAT(all_text, HasSubstr("Flight search"));
  EXPECT_THAT(all_text, HasSubstr("airline.example"));
  EXPECT_THAT(all_text, HasSubstr("Calendar"));
  EXPECT_THAT(all_text, HasSubstr("calendar.example"));
  EXPECT_THAT(all_text, HasSubstr("2 tabs selected"));
  EXPECT_THAT(all_text, HasSubstr("Read only & Read & write"));
  EXPECT_THAT(all_text, HasSubstr("https://hotel.example"));

  CloseDialogNow();
}

TEST_F(AgentTaskPermissionDialogTest,
       UncheckingTabExcludesItAndUpdatesSummary) {
  ShowDialog(CreateRequest());

  std::vector<views::Checkbox*> checkboxes = GetTabCheckboxes();
  std::vector<views::Combobox*> comboboxes = GetTabComboboxes();
  ASSERT_EQ(2u, checkboxes.size());
  ASSERT_EQ(2u, comboboxes.size());

  // Uncheck the first (write) tab.
  views::test::ButtonTestApi(checkboxes[0]).NotifyClick(ui::test::TestEvent());
  EXPECT_FALSE(checkboxes[0]->GetChecked());
  EXPECT_FALSE(comboboxes[0]->GetEnabled());
  EXPECT_TRUE(comboboxes[1]->GetEnabled());
  EXPECT_THAT(GetAllDialogText(), HasSubstr("1 tab selected"));
  EXPECT_THAT(GetAllDialogText(), HasSubstr("Read only"));
  EXPECT_THAT(GetAllDialogText(), Not(HasSubstr("Read only & Read & write")));

  AcceptDialogAndWait();

  ASSERT_EQ(1u, results_.size());
  EXPECT_EQ(AgentTaskPermissionDecision::kAllowed, results_[0].decision);
  EXPECT_THAT(results_[0].allowed_write_tabs, IsEmpty());
  EXPECT_THAT(results_[0].allowed_read_tabs,
              ElementsAre(tabs::TabHandle(kReadTabId)));
}

TEST_F(AgentTaskPermissionDialogTest,
       ChangingAccessLevelMovesTabBetweenReadAndWrite) {
  ShowDialog(CreateRequest());

  std::vector<views::Combobox*> comboboxes = GetTabComboboxes();
  ASSERT_EQ(2u, comboboxes.size());
  EXPECT_EQ(1u, comboboxes[0]->GetSelectedIndex());
  EXPECT_EQ(0u, comboboxes[1]->GetSelectedIndex());

  // Downgrade the write tab to Read only (index 0).
  comboboxes[0]->SetSelectedRow(0u);
  EXPECT_THAT(GetAllDialogText(),
              HasSubstr("2 tabs selected \xC2\xB7 Read only"));

  AcceptDialogAndWait();

  ASSERT_EQ(1u, results_.size());
  EXPECT_EQ(AgentTaskPermissionDecision::kAllowed, results_[0].decision);
  EXPECT_THAT(results_[0].allowed_write_tabs, IsEmpty());
  EXPECT_THAT(results_[0].allowed_read_tabs,
              UnorderedElementsAre(tabs::TabHandle(kWriteTabId),
                                   tabs::TabHandle(kReadTabId)));
}

TEST_F(AgentTaskPermissionDialogTest, UncheckingAllTabsShowsEmptySummary) {
  ShowDialog(CreateRequest());

  std::vector<views::Checkbox*> checkboxes = GetTabCheckboxes();
  ASSERT_EQ(2u, checkboxes.size());
  views::test::ButtonTestApi(checkboxes[0]).NotifyClick(ui::test::TestEvent());
  views::test::ButtonTestApi(checkboxes[1]).NotifyClick(ui::test::TestEvent());
  EXPECT_THAT(GetAllDialogText(), HasSubstr("No tabs selected"));

  AcceptDialogAndWait();

  ASSERT_EQ(1u, results_.size());
  EXPECT_EQ(AgentTaskPermissionDecision::kAllowed, results_[0].decision);
  EXPECT_THAT(results_[0].allowed_write_tabs, IsEmpty());
  EXPECT_THAT(results_[0].allowed_read_tabs, IsEmpty());
}

// Agent-supplied text is untrusted, so it is truncated to keep the rest of the
// prompt visible.
TEST_F(AgentTaskPermissionDialogTest, TruncatesLongAgentText) {
  AgentTaskPermissionRequest request = CreateRequest();
  const std::u16string long_title(kMaxTaskTitleLength * 10, u'a');
  const std::u16string long_description(kMaxTaskDescriptionLength * 10, u'b');
  request.task_title = long_title;
  request.task_description = long_description;
  request.write_tabs[0].title = u"Line 1\n\nLine 2";
  ShowDialog(std::move(request));

  const std::vector<std::u16string> texts = GetDialogLabelTexts();
  const std::string all_text =
      base::UTF16ToUTF8(base::JoinString(texts, u"\n"));
  EXPECT_THAT(all_text, Not(HasSubstr(base::UTF16ToUTF8(long_title))));
  EXPECT_THAT(all_text, Not(HasSubstr(base::UTF16ToUTF8(long_description))));
  EXPECT_THAT(all_text, HasSubstr("Line 1 Line 2"));
  for (const std::u16string& text : texts) {
    EXPECT_LE(text.size(), kMaxTaskTitleLength + kMaxTaskDescriptionLength + 1)
        << text;
  }

  CloseDialogNow();
}

// Untitled tabs still need a visible and accessible name for row controls.
TEST_F(AgentTaskPermissionDialogTest, EmptyTabTitleFallsBackToOriginOrDefault) {
  AgentTaskPermissionRequest request = CreateRequest();
  // Exercise an empty title on a tab with a displayable origin.
  request.write_tabs[0].title.clear();
  // Exercise a whitespace-only title that collapses to empty without an origin.
  request.read_tabs[0].title = u"  \n\t ";
  // Clear the origin to verify the opaque-origin fallback string.
  request.read_tabs[0].origin = url::Origin();
  ShowDialog(std::move(request));

  // Verify focusable row controls pass the paint-time accessibility DCHECKs.
  views::RunAccessibilityPaintChecks(dialog_widget_);

  const std::vector<views::Checkbox*> checkboxes = GetTabCheckboxes();
  const std::vector<views::Combobox*> comboboxes = GetTabComboboxes();
  ASSERT_EQ(2u, checkboxes.size());
  ASSERT_EQ(2u, comboboxes.size());

  const std::u16string untitled =
      l10n_util::GetStringUTF16(IDS_DEFAULT_TAB_TITLE);
  // Check that the checkbox and combobox reuse the formatted origin.
  EXPECT_EQ(u"airline.example",
            checkboxes[0]->GetViewAccessibility().GetCachedName());
  EXPECT_THAT(
      base::UTF16ToUTF8(comboboxes[0]->GetViewAccessibility().GetCachedName()),
      HasSubstr("airline.example"));
  // Check that the opaque-origin row falls back to the localized default title.
  EXPECT_EQ(untitled, checkboxes[1]->GetViewAccessibility().GetCachedName());
  EXPECT_THAT(
      base::UTF16ToUTF8(comboboxes[1]->GetViewAccessibility().GetCachedName()),
      HasSubstr(base::UTF16ToUTF8(untitled)));

  const std::vector<std::u16string> texts = GetDialogLabelTexts();
  // Ensure the reused origin is not duplicated on a second label line.
  EXPECT_EQ(1, std::ranges::count(texts, u"airline.example"));
  // Ensure the default title is rendered visibly for the opaque-origin row.
  EXPECT_EQ(1, std::ranges::count(texts, untitled));

  CloseDialogNow();
}

// A full paint pass must succeed without subpixel-rendering or accessibility
// DCHECKs, while keeping the tab list opaque and clipped inside the card.
TEST_F(AgentTaskPermissionDialogTest, PaintsDialogAndClipsOpaqueTabList) {
  AgentTaskPermissionRequest request = CreateRequest();
  // Add an untitled tab with a displayable origin to cover fallback labels.
  AgentTaskPermissionTab untitled_tab;
  untitled_tab.handle = tabs::TabHandle(3);
  untitled_tab.origin = url::Origin::Create(GURL("https://loading.example/"));
  request.read_tabs.push_back(std::move(untitled_tab));
  // Add an untitled tab with an opaque origin to cover the default title path.
  AgentTaskPermissionTab opaque_tab;
  opaque_tab.handle = tabs::TabHandle(4);
  request.read_tabs.push_back(std::move(opaque_tab));
  // Add extra tabs so the scroll view overflows and paints its scrollbar.
  for (int32_t id = 5; id <= 8; ++id) {
    AgentTaskPermissionTab extra_tab;
    extra_tab.handle = tabs::TabHandle(id);
    extra_tab.title = u"Extra tab " + base::NumberToString16(id);
    extra_tab.origin = url::Origin::Create(
        GURL("https://tab" + base::NumberToString(id) + ".example/"));
    request.read_tabs.push_back(std::move(extra_tab));
  }
  ShowDialog(std::move(request));
  // Complete layout so every layer and label has non-empty paint bounds.
  dialog_widget_->LayoutRootViewIfNecessary();

  // Paint the root view and every descendant layer to hit paint-time checks.
  EXPECT_GT(PaintViewTree(dialog_widget_->GetRootView()), 0);

  const std::vector<views::Checkbox*> checkboxes = GetTabCheckboxes();
  ASSERT_FALSE(checkboxes.empty());
  views::ScrollView* tab_scroll_view = FindEnclosingScrollView(checkboxes[0]);
  ASSERT_NE(nullptr, tab_scroll_view);
  // Ensure the overflow setup actually made the vertical scrollbar visible.
  EXPECT_TRUE(tab_scroll_view->vertical_scroll_bar()->GetVisible());
  // Confirm the scroll view paints an opaque card surface instead of nullopt.
  EXPECT_EQ(std::optional<ui::ColorVariant>(ui::kColorSysSurface),
            tab_scroll_view->GetBackgroundColor());
  // Confirm the scroll view clips its square background inside the 1 px border
  // of the 12 px rounded card without turning its own layer transparent.
  ASSERT_NE(nullptr, tab_scroll_view->layer());
  EXPECT_TRUE(tab_scroll_view->layer()->fills_bounds_opaquely());
  EXPECT_EQ(gfx::RoundedCornersF(11),
            tab_scroll_view->layer()->rounded_corner_radii());

  // Confirm row labels keep subpixel rendering enabled over the opaque surface.
  std::vector<views::Label*> row_labels;
  CollectViewsOfType(tab_scroll_view, row_labels);
  ASSERT_FALSE(row_labels.empty());
  for (const views::Label* label : row_labels) {
    EXPECT_TRUE(label->GetSubpixelRenderingEnabled());
  }

  // Scroll down and repaint so top and bottom overflow indicators are covered.
  tab_scroll_view->ScrollToOffset(gfx::PointF(0.0f, 20.0f));
  EXPECT_GT(PaintViewTree(dialog_widget_->GetRootView()), 0);

  CloseDialogNow();
}

// Covers the layer-scrolling path enabled by default on other platforms.
class AgentTaskPermissionDialogLayerScrollTest
    : public AgentTaskPermissionDialogTest {
 protected:
  AgentTaskPermissionDialogLayerScrollTest() {
    // Enable before SetUp() and ShowDialog() create widgets and ScrollViews.
    scoped_feature_list_.InitAndEnableFeature(
        features::kUiCompositorScrollWithLayers);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(AgentTaskPermissionDialogLayerScrollTest,
       PaintsDialogWithOpaqueContentsLayer) {
  ShowDialog(CreateRequest());
  // Complete layout so the scroll contents layer gets non-empty paint bounds.
  dialog_widget_->LayoutRootViewIfNecessary();

  // Paint every drawable layer, including the separate scroll contents layer.
  EXPECT_GT(PaintViewTree(dialog_widget_->GetRootView()), 0);

  const std::vector<views::Checkbox*> checkboxes = GetTabCheckboxes();
  ASSERT_FALSE(checkboxes.empty());
  views::ScrollView* tab_scroll_view = FindEnclosingScrollView(checkboxes[0]);
  ASSERT_NE(nullptr, tab_scroll_view);
  // Ensure the scroll view still clips inside the card's rounded border.
  ASSERT_NE(nullptr, tab_scroll_view->layer());
  EXPECT_EQ(gfx::RoundedCornersF(11),
            tab_scroll_view->layer()->rounded_corner_radii());
  // Ensure the layer-scrolled contents surface is marked opaque for labels.
  ASSERT_NE(nullptr, tab_scroll_view->contents()->layer());
  EXPECT_TRUE(tab_scroll_view->contents()->layer()->fills_bounds_opaquely());

  CloseDialogNow();
}

}  // namespace
}  // namespace agents
