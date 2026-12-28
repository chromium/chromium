// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/controls/menu/menu_item_view.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/actions/actions.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/menu_model.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/base/themed_vector_icon.h"
#include "ui/base/ui_base_features.h"
#include "ui/compositor/canvas_painter.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/range/range.h"
#include "ui/gfx/skia_util.h"
#include "ui/gfx/text_utils.h"
#include "ui/strings/grit/ui_strings.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/actions/action_view_controller.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/menu/menu_config.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/menu/menu_separator.h"
#include "ui/views/controls/menu/submenu_view.h"
#include "ui/views/controls/menu/test_menu_item_view.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/style/platform_style.h"
#include "ui/views/test/menu_test_utils.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/vector_icons.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_test_api.h"
#include "ui/views/view_utils.h"

namespace views {

using MenuItemViewUnitTest = ViewsTestBase;

TEST_F(MenuItemViewUnitTest, AddAndRemoveChildren) {
  views::TestMenuItemView root_menu;

  auto* item = root_menu.AppendMenuItem(0);

  views::SubmenuView* submenu = root_menu.GetSubmenu();
  ASSERT_TRUE(submenu);
  const auto menu_items = submenu->GetMenuItems();
  ASSERT_EQ(1u, menu_items.size());
  EXPECT_EQ(item, menu_items.front());

  root_menu.RemoveMenuItem(item);

  EXPECT_TRUE(submenu->GetMenuItems().empty());
}

#if BUILDFLAG(IS_LINUX)
// Menus use the system UI font size, like native menus, instead of growing it.
TEST_F(MenuItemViewUnitTest, MenuFontMatchesSystemFont) {
  const MenuConfig config;
  EXPECT_EQ(gfx::FontList().GetFontSize(), config.font_list.GetFontSize());
  EXPECT_EQ(gfx::FontList().GetFontSize(),
            config.context_menu_font_list.GetFontSize());
}
#endif

using MenuItemViewDeathTest = MenuItemViewUnitTest;

// Only the root item may hold the controller; other items reach it through
// GetMenuController().
TEST_F(MenuItemViewDeathTest, SetControllerOnNonRootItem) {
  views::TestMenuItemView root_menu;
  MenuItemView* item = root_menu.AppendMenuItem(0);
  EXPECT_CHECK_DEATH(item->SetController(nullptr));
}

// Cancel() acts on the root's controller, so it must be called on the root.
TEST_F(MenuItemViewDeathTest, CancelOnNonRootItem) {
  views::TestMenuItemView root_menu;
  MenuItemView* item = root_menu.AppendMenuItem(0);
  EXPECT_CHECK_DEATH(item->Cancel());
}

TEST_F(MenuItemViewUnitTest, AppendMenuItemSeparator) {
  views::TestMenuItemView root_menu;
  auto* item1 = root_menu.AppendMenuItem(1, u"Item 1");
  auto* separator =
      root_menu.AppendSeparator(ui::MenuSeparatorType::MENU_ITEM_SEPARATOR);
  separator->SetColorId(ui::kColorMenuBackground);
  auto* item2 = root_menu.AppendMenuItem(2, u"Item 2");

  ASSERT_NE(separator, nullptr);
  EXPECT_EQ(separator->GetType(), ui::MenuSeparatorType::MENU_ITEM_SEPARATOR);
  EXPECT_EQ(separator->GetColorId(), ui::kColorMenuBackground);

  auto* submenu = root_menu.GetSubmenu();
  ASSERT_NE(submenu, nullptr);
  EXPECT_EQ(submenu->children().size(), 3u);
  EXPECT_EQ(submenu->children()[0], item1);
  EXPECT_EQ(submenu->children()[1], separator);
  EXPECT_EQ(submenu->children()[2], item2);

  // Separators should not be counted in GetMenuItems().
  EXPECT_EQ(submenu->GetMenuItems().size(), 2u);
  EXPECT_EQ(submenu->GetMenuItems()[0], item1);
  EXPECT_EQ(submenu->GetMenuItems()[1], item2);
}

TEST_F(MenuItemViewUnitTest, HighlightRanges) {
  views::TestMenuItemView root_menu;
  MenuItemView* item = root_menu.AppendMenuItem(1, u"New Tab");
  EXPECT_TRUE(item->highlight_ranges().empty());

  ViewTestApi(item).ClearNeedsPaint();
  item->SetHighlightRanges({gfx::Range(0, 3)});
  EXPECT_EQ(item->highlight_ranges(), std::vector({gfx::Range(0, 3)}));
  EXPECT_TRUE(ViewTestApi(item).needs_paint());

  // Invalid, empty, reversed, and out-of-bounds ranges are filtered out before
  // checking whether the effective ranges changed.
  ViewTestApi(item).ClearNeedsPaint();
  item->SetHighlightRanges({gfx::Range::InvalidRange(), gfx::Range(0, 3),
                            gfx::Range(3, 0), gfx::Range(2, 2),
                            gfx::Range(4, 8), gfx::Range(7, 10)});
  EXPECT_EQ(item->highlight_ranges(), std::vector({gfx::Range(0, 3)}));
  EXPECT_FALSE(ViewTestApi(item).needs_paint());

  // Passing only out-of-bounds ranges clears active highlights.
  ViewTestApi(item).ClearNeedsPaint();
  item->SetHighlightRanges({gfx::Range(4, 8), gfx::Range(7, 10)});
  EXPECT_TRUE(item->highlight_ranges().empty());
  EXPECT_TRUE(ViewTestApi(item).needs_paint());

  // Calling SetTitle with the same title preserves highlight_ranges, while a
  // different title clears them.
  item->SetHighlightRanges({gfx::Range(0, 3), gfx::Range(5, 7)});
  item->SetTitle(u"New Tab");
  EXPECT_EQ(item->highlight_ranges(),
            std::vector({gfx::Range(0, 3), gfx::Range(5, 7)}));
  item->SetTitle(u"Close Tab");
  EXPECT_TRUE(item->highlight_ranges().empty());

  // Clearing active ranges with `{}` schedules a paint.
  item->SetHighlightRanges({gfx::Range(0, 5)});
  ViewTestApi(item).ClearNeedsPaint();
  item->SetHighlightRanges({});
  EXPECT_TRUE(item->highlight_ranges().empty());
  EXPECT_TRUE(ViewTestApi(item).needs_paint());
}

namespace {

// A simple View class that will match its height to the available width.
class SquareView : public views::View {
  METADATA_HEADER(SquareView, views::View)

 public:
  SquareView() = default;
  ~SquareView() override = default;

 private:
  gfx::Size CalculatePreferredSize(
      const SizeBounds& available_size) const override {
    int width = available_size.width().value_or(1);
    return gfx::Size(width, width);
  }
};

BEGIN_METADATA(SquareView)
END_METADATA

}  // namespace

TEST_F(MenuItemViewUnitTest, TestMenuItemViewWithFlexibleWidthChild) {
  views::TestMenuItemView root_menu;

  // Append a normal MenuItemView.
  views::MenuItemView* label_view = root_menu.AppendMenuItem(1, u"item 1");

  // Append a second MenuItemView that has a child SquareView.
  views::MenuItemView* flexible_view = root_menu.AppendMenuItem(2);
  flexible_view->AddChildView(std::make_unique<SquareView>());
  // Set margins to 0 so that we know width should match height.
  flexible_view->set_vertical_margin(0);

  views::SubmenuView* submenu = root_menu.GetSubmenu();

  // The first item should be the label view.
  ASSERT_EQ(label_view, submenu->GetMenuItemAt(0));
  gfx::Size label_size = label_view->GetPreferredSize({});

  // The second item should be the flexible view.
  ASSERT_EQ(flexible_view, submenu->GetMenuItemAt(1));
  gfx::Size flexible_size = flexible_view->GetPreferredSize({});

  EXPECT_EQ(1, flexible_size.width());

  // ...but it should use whatever space is available to make a square.
  int flex_height = flexible_view->GetHeightForWidth(label_size.width());
  EXPECT_EQ(label_size.width(), flex_height);

  // The submenu should be tall enough to allow for both menu items at the
  // given width. (It may be taller if there is padding between/around the
  // items.)
  EXPECT_GE(submenu->GetPreferredSize({}).height(),
            label_size.height() + flex_height);
}

// Tests that a menu item with hidden children should contain the "(empty)" menu
// item to display.
TEST_F(MenuItemViewUnitTest, TestEmptyWhenAllItemsAreHidden) {
  views::TestMenuItemView root_menu;
  views::MenuItemView* item1 = root_menu.AppendMenuItem(1, u"item 1");
  views::MenuItemView* item2 = root_menu.AppendMenuItem(2, u"item 2");

  // Set menu items to hidden.
  item1->SetVisible(false);
  item2->SetVisible(false);

  SubmenuView* submenu = root_menu.GetSubmenu();
  ASSERT_TRUE(submenu);

  EXPECT_EQ(2u, submenu->children().size());

  // Adds any empty menu items to the menu, if needed.
  root_menu.UpdateEmptyMenusAndMetrics();

  // Because all of the submenu's children are hidden, an empty menu item should
  // have been added.
  ASSERT_EQ(3u, submenu->children().size());
  const auto* empty_item =
      AsViewClass<EmptyMenuMenuItem>(submenu->children().front());
  ASSERT_TRUE(empty_item);
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_APP_MENU_EMPTY_SUBMENU),
            empty_item->title());
}

TEST_F(MenuItemViewUnitTest, UseMnemonicOnPlatform) {
  views::TestMenuItemView root_menu;
  views::MenuItemView* item1 = root_menu.AppendMenuItem(1, u"&Item 1");
  views::MenuItemView* item2 = root_menu.AppendMenuItem(2, u"I&tem 2");

  root_menu.set_has_mnemonics(true);

  if (MenuConfig::instance().use_mnemonics) {
    EXPECT_EQ('i', item1->GetMnemonic());
    EXPECT_EQ('t', item2->GetMnemonic());
  } else {
    EXPECT_EQ(0, item1->GetMnemonic());
    EXPECT_EQ(0, item2->GetMnemonic());
  }
}

namespace {

// Returns the SHOW_PREFIX / HIDE_PREFIX of the flags used to draw
// the item's title. 0 means that '&' is drawn as is.
int GetMnemonicPrefixFlags(const MenuItemView* item) {
  return TestMenuItemView::GetDrawStringFlagsFor(item) &
         (gfx::Canvas::SHOW_PREFIX | gfx::Canvas::HIDE_PREFIX);
}

}  // namespace

// A menu asked to show its mnemonics (when opened with the keyboard) underlines
// them.
TEST_F(MenuItemViewUnitTest, ShowsMnemonicsWhenRequested) {
  views::TestMenuItemView root_menu;
  views::MenuItemView* submenu_item = root_menu.AppendSubMenu(1, u"&Submenu");
  views::MenuItemView* nested_item =
      submenu_item->AppendMenuItem(2, u"&Nested");
  views::MenuItemView* literal_item = root_menu.AppendMenuItem(3, u"A&B");
  literal_item->SetMayHaveMnemonics(false);

  root_menu.PrepareForRun(/*has_mnemonics=*/true, /*show_mnemonics=*/true);

  // Every item reports the root menu item's state.
  EXPECT_TRUE(root_menu.ShouldShowMnemonics());
  EXPECT_TRUE(submenu_item->ShouldShowMnemonics());
  EXPECT_TRUE(nested_item->ShouldShowMnemonics());

  // Titles underline their mnemonic, unless the item can't have one.
  EXPECT_EQ(gfx::Canvas::SHOW_PREFIX, GetMnemonicPrefixFlags(nested_item));
  EXPECT_EQ(0, GetMnemonicPrefixFlags(literal_item));
}

// A menu not asked to show its mnemonics (when opened with the mouse)
// hides them.
TEST_F(MenuItemViewUnitTest, HidesMnemonicsWhenNotRequested) {
  // Windows can be set to always underline mnemonics ("Underline access
  // keys"), which this test can't override.
  if (MenuConfig::instance().show_mnemonics) {
    GTEST_SKIP() << "The OS is set to always show mnemonics";
  }

  views::TestMenuItemView root_menu;
  views::MenuItemView* item = root_menu.AppendMenuItem(1, u"&Item");

  root_menu.PrepareForRun(/*has_mnemonics=*/true, /*show_mnemonics=*/false);

  EXPECT_FALSE(root_menu.ShouldShowMnemonics());
  EXPECT_FALSE(item->ShouldShowMnemonics());
  EXPECT_EQ(gfx::Canvas::HIDE_PREFIX, GetMnemonicPrefixFlags(item));
}

// A menu without mnemonics never shows them, even if asked to. Its titles
// draw '&' as is.
TEST_F(MenuItemViewUnitTest, IgnoresMnemonicsWhenMenuHasNone) {
  views::TestMenuItemView root_menu;
  views::MenuItemView* item = root_menu.AppendMenuItem(1, u"A&B");

  root_menu.PrepareForRun(/*has_mnemonics=*/false, /*show_mnemonics=*/true);

  EXPECT_FALSE(root_menu.ShouldShowMnemonics());
  EXPECT_FALSE(item->ShouldShowMnemonics());
  EXPECT_EQ(0, GetMnemonicPrefixFlags(item));
}

// "&&" shows a literal "&", so it isn't a mnemonic marker. A single "&" after
// it still is.
TEST_F(MenuItemViewUnitTest, EscapedAmpersandIsNotMnemonic) {
  views::TestMenuItemView root_menu;
  views::MenuItemView* item1 = root_menu.AppendMenuItem(1, u"AT&&T");
  views::MenuItemView* item2 = root_menu.AppendMenuItem(2, u"Q&&&A");

  root_menu.set_has_mnemonics(true);

  EXPECT_EQ(0, item1->GetMnemonic());
  if (MenuConfig::instance().use_mnemonics) {
    EXPECT_EQ('a', item2->GetMnemonic());
  } else {
    EXPECT_EQ(0, item2->GetMnemonic());
  }
}

TEST_F(MenuItemViewUnitTest, NotifiesSelectedChanged) {
  views::TestMenuItemView root_menu;

  // Append a MenuItemView.
  views::MenuItemView* menu_item_view = root_menu.AppendMenuItem(1, u"item");

  // Verify initial selected state.
  bool is_selected = menu_item_view->IsSelected();
  EXPECT_FALSE(is_selected);

  // Subscribe to be notified of changes to selected state.
  auto subscription =
      menu_item_view->AddSelectedChangedCallback(base::BindLambdaForTesting(
          [&]() { is_selected = menu_item_view->IsSelected(); }));

  // Verify we are notified when the MenuItemView becomes selected.
  menu_item_view->SetSelected(true);
  EXPECT_TRUE(is_selected);

  // Verify we are notified when the MenuItemView becomes deselected.
  menu_item_view->SetSelected(false);
  EXPECT_FALSE(is_selected);
}

TEST_F(MenuItemViewUnitTest, AccessibleKeyShortcutsTest) {
  views::TestMenuItemView root_menu;

  views::MenuItemView* item1 = root_menu.AppendMenuItem(1, u"&Item 1");
  views::MenuItemView* item2 = root_menu.AppendMenuItem(2, u"It&em 2");
  views::MenuItemView* item3 = root_menu.AppendSubMenu(1, u"Su&menu 1");
  SubmenuView* submenu = item3->GetSubmenu();

  ui::AXNodeData data1, data2, data3, data4;

  if (MenuConfig::instance().use_mnemonics) {
    item1->GetViewAccessibility().GetAccessibleNodeData(&data1);
    item2->GetViewAccessibility().GetAccessibleNodeData(&data2);
    item3->GetViewAccessibility().GetAccessibleNodeData(&data3);
    submenu->GetViewAccessibility().GetAccessibleNodeData(&data4);
    EXPECT_FALSE(
        data1.HasStringAttribute(ax::mojom::StringAttribute::kKeyShortcuts));
    EXPECT_FALSE(
        data2.HasStringAttribute(ax::mojom::StringAttribute::kKeyShortcuts));
    EXPECT_FALSE(
        data3.HasStringAttribute(ax::mojom::StringAttribute::kKeyShortcuts));
    EXPECT_FALSE(
        data4.HasStringAttribute(ax::mojom::StringAttribute::kKeyShortcuts));

    root_menu.set_has_mnemonics(true);
    data1 = ui::AXNodeData();
    data2 = ui::AXNodeData();
    data3 = ui::AXNodeData();
    data4 = ui::AXNodeData();
    item1->GetViewAccessibility().GetAccessibleNodeData(&data1);
    item2->GetViewAccessibility().GetAccessibleNodeData(&data2);
    item3->GetViewAccessibility().GetAccessibleNodeData(&data3);
    submenu->GetViewAccessibility().GetAccessibleNodeData(&data4);
    EXPECT_EQ("i", data1.GetStringAttribute(
                       ax::mojom::StringAttribute::kKeyShortcuts));
    EXPECT_EQ("e", data2.GetStringAttribute(
                       ax::mojom::StringAttribute::kKeyShortcuts));
    EXPECT_EQ("m", data3.GetStringAttribute(
                       ax::mojom::StringAttribute::kKeyShortcuts));
    EXPECT_EQ("m", data4.GetStringAttribute(
                       ax::mojom::StringAttribute::kKeyShortcuts));

    item1->SetMayHaveMnemonics(false);
    data1 = ui::AXNodeData();
    item1->GetViewAccessibility().GetAccessibleNodeData(&data1);
    EXPECT_FALSE(
        data1.HasStringAttribute(ax::mojom::StringAttribute::kKeyShortcuts));

    root_menu.set_has_mnemonics(false);
    item1->SetMayHaveMnemonics(true);
    data1 = ui::AXNodeData();
    data2 = ui::AXNodeData();
    data3 = ui::AXNodeData();
    data4 = ui::AXNodeData();
    item1->GetViewAccessibility().GetAccessibleNodeData(&data1);
    item2->GetViewAccessibility().GetAccessibleNodeData(&data2);
    item3->GetViewAccessibility().GetAccessibleNodeData(&data3);
    submenu->GetViewAccessibility().GetAccessibleNodeData(&data4);
    EXPECT_FALSE(
        data1.HasStringAttribute(ax::mojom::StringAttribute::kKeyShortcuts));
    EXPECT_FALSE(
        data2.HasStringAttribute(ax::mojom::StringAttribute::kKeyShortcuts));
    EXPECT_FALSE(
        data3.HasStringAttribute(ax::mojom::StringAttribute::kKeyShortcuts));
    EXPECT_FALSE(
        data4.HasStringAttribute(ax::mojom::StringAttribute::kKeyShortcuts));
  } else {
    item1->GetViewAccessibility().GetAccessibleNodeData(&data1);
    item2->GetViewAccessibility().GetAccessibleNodeData(&data2);
    item3->GetViewAccessibility().GetAccessibleNodeData(&data3);
    submenu->GetViewAccessibility().GetAccessibleNodeData(&data4);
    EXPECT_FALSE(
        data1.HasStringAttribute(ax::mojom::StringAttribute::kKeyShortcuts));
    EXPECT_FALSE(
        data2.HasStringAttribute(ax::mojom::StringAttribute::kKeyShortcuts));
    EXPECT_FALSE(
        data3.HasStringAttribute(ax::mojom::StringAttribute::kKeyShortcuts));
    EXPECT_FALSE(
        data4.HasStringAttribute(ax::mojom::StringAttribute::kKeyShortcuts));

    root_menu.set_has_mnemonics(true);
    data1 = ui::AXNodeData();
    data2 = ui::AXNodeData();
    item1->GetViewAccessibility().GetAccessibleNodeData(&data1);
    item2->GetViewAccessibility().GetAccessibleNodeData(&data2);
    item3->GetViewAccessibility().GetAccessibleNodeData(&data3);
    submenu->GetViewAccessibility().GetAccessibleNodeData(&data4);
    EXPECT_FALSE(
        data1.HasStringAttribute(ax::mojom::StringAttribute::kKeyShortcuts));
    EXPECT_FALSE(
        data2.HasStringAttribute(ax::mojom::StringAttribute::kKeyShortcuts));
    EXPECT_FALSE(
        data3.HasStringAttribute(ax::mojom::StringAttribute::kKeyShortcuts));
    EXPECT_FALSE(
        data4.HasStringAttribute(ax::mojom::StringAttribute::kKeyShortcuts));
  }
}

TEST_F(MenuItemViewUnitTest, AccessibleProperties) {
  views::TestMenuItemView root_menu;
  views::MenuItemView* item1 = root_menu.AppendMenuItemImpl(
      0, u"checkbox", ui::ImageModel(), MenuItemView::Type::kCheckbox);
  views::MenuItemView* item2 = root_menu.AppendMenuItemImpl(
      1, u"radio", ui::ImageModel(), MenuItemView::Type::kRadio);
  views::MenuItemView* item3 = root_menu.AppendMenuItemImpl(
      2, u"title", ui::ImageModel(), MenuItemView::Type::kTitle);
  views::MenuItemView* item4 = root_menu.AppendMenuItemImpl(
      3, u"highlighted", ui::ImageModel(), MenuItemView::Type::kHighlighted);
  ui::AXNodeData data1, data2, data3, data4;

  item1->GetViewAccessibility().GetAccessibleNodeData(&data1);
  EXPECT_EQ(data1.role, ax::mojom::Role::kMenuItemCheckBox);

  item2->GetViewAccessibility().GetAccessibleNodeData(&data2);
  EXPECT_EQ(data2.role, ax::mojom::Role::kMenuItemRadio);

  item3->GetViewAccessibility().GetAccessibleNodeData(&data3);
  EXPECT_EQ(data3.role, ax::mojom::Role::kMenuItem);

  item4->GetViewAccessibility().GetAccessibleNodeData(&data4);
  EXPECT_EQ(data4.role, ax::mojom::Role::kMenuItem);
}

class TouchableMenuItemViewTest : public ViewsTestBase {
 public:
  TouchableMenuItemViewTest() = default;
  ~TouchableMenuItemViewTest() override = default;

  void SetUp() override {
    ViewsTestBase::SetUp();
    widget_ = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
    widget_->Show();

    menu_delegate_ = std::make_unique<test::TestMenuDelegate>();
    auto menu_item_view_owning =
        std::make_unique<TestMenuItemView>(menu_delegate_.get());
    menu_item_view_ = menu_item_view_owning.get();
    menu_runner_ = std::make_unique<MenuRunner>(
        std::move(menu_item_view_owning), MenuRunner::USE_ASH_SYS_UI_LAYOUT);
    menu_runner_->RunMenuAt(widget_.get(), nullptr, gfx::Rect(),
                            MenuAnchorPosition::kTopLeft,
                            ui::mojom::MenuSourceType::kKeyboard);
  }

  void TearDown() override {
    widget_->CloseNow();
    ViewsTestBase::TearDown();
  }

  gfx::Size AppendItemAndGetSize(int i, const std::u16string& title) {
    return menu_item_view_->AppendMenuItem(i, title)->GetPreferredSize({});
  }

 private:
  std::unique_ptr<test::TestMenuDelegate> menu_delegate_;
  std::unique_ptr<MenuRunner> menu_runner_;
  std::unique_ptr<Widget> widget_;

  // Owned by MenuRunner.
  raw_ptr<TestMenuItemView> menu_item_view_ = nullptr;
};

// Test that touchable menu items are sized to fit the menu item titles within
// the allowed minimum and maximum width.
TEST_F(TouchableMenuItemViewTest, MinAndMaxWidth) {
  const int min_menu_width = MenuConfig::instance().touchable_menu_min_width;
  const int max_menu_width = MenuConfig::instance().touchable_menu_max_width;

  // Test a title shorter than the minimum width.
  gfx::Size item1_size = AppendItemAndGetSize(1, u"Item1 Short title");
  EXPECT_EQ(item1_size.width(), min_menu_width);

  // Test a title which is between the min and max allowed widths.
  gfx::Size item2_size =
      AppendItemAndGetSize(2, u"Item2 bigger than min less than max");
  EXPECT_GE(item2_size.width(), min_menu_width);
  EXPECT_LE(item2_size.width(), max_menu_width);

  // Test a title which is longer than the max touchable menu width.
  gfx::Size item3_size =
      AppendItemAndGetSize(3,
                           u"Item3 Title that is longer than the maximum "
                           u"allowed context menu width");
  EXPECT_EQ(item3_size.width(), max_menu_width);
}

class MenuItemViewLayoutTest : public ViewsTestBase {
 public:
  MenuItemViewLayoutTest() = default;
  ~MenuItemViewLayoutTest() override = default;

 protected:
  MenuItemView* test_item() { return test_item_; }
  TestMenuItemView* root_menu() { return root_menu_.get(); }

  void PerformLayout() {
    root_menu_->UpdateEmptyMenusAndMetrics();

    // SubmenuView does not lay out its children unless it is contained in a
    // view, so make a simple container for it.
    SubmenuView* submenu = root_menu_->GetSubmenu();

    submenu_parent_ = std::make_unique<View>();
    submenu_parent_->AddChildView(submenu);
    submenu_parent_->SetPosition(gfx::Point(0, 0));
    submenu_parent_->SetSize(submenu->GetPreferredSize({}));
  }

  void SetUp() override {
    ViewsTestBase::SetUp();
    root_menu_ = std::make_unique<TestMenuItemView>();
    test_item_ = root_menu_->AppendMenuItem(1);
  }

 private:
  std::unique_ptr<View> submenu_parent_;
  std::unique_ptr<TestMenuItemView> root_menu_;
  raw_ptr<MenuItemView> test_item_ = nullptr;
};

// Tests that MenuItemView takes into account the child's margins and preferred
// size when laying out in container mode.
TEST_F(MenuItemViewLayoutTest, ContainerLayoutRespectsMarginsAndPreferredSize) {
  // We make our menu item a simple container for our view.
  View* child_view = test_item()->AddChildView(std::make_unique<View>());

  // We want to check that MenuItemView::Layout() respects the child's preferred
  // size and margins.
  const gfx::Size child_size(200, 50);
  const auto child_margins = gfx::Insets::VH(5, 10);
  child_view->SetPreferredSize(child_size);
  child_view->SetProperty(kMarginsKey, child_margins);

  PerformLayout();

  // Get |child_view|'s bounds and check that they align with |child_view|'s
  // margins and preferred size.
  const gfx::Rect child_bounds = child_view->bounds();
  const gfx::Insets actual_margins =
      test_item()->GetContentsBounds().InsetsFrom(child_bounds);
  EXPECT_GE(actual_margins.left(), child_margins.left());
  EXPECT_GE(actual_margins.right(), child_margins.right());
  EXPECT_GE(actual_margins.top(), child_margins.top());
  EXPECT_GE(actual_margins.bottom(), child_margins.bottom());
  EXPECT_EQ(child_bounds.width(), child_size.width());
  EXPECT_EQ(child_bounds.height(), child_size.height());
}

// Tests that MenuItemView takes into account both its border and child margins
// when laying out in container mode.
TEST_F(MenuItemViewLayoutTest, ContainerLayoutRespectsBorderAndMargins) {
  test_item()->set_vertical_margin(0);
  View* child_view = test_item()->AddChildView(std::make_unique<View>());

  const gfx::Insets border_insets = gfx::Insets::TLBR(4, 8, 6, 12);
  test_item()->SetBorder(views::CreateEmptyBorder(border_insets));

  const gfx::Size child_size(200, 50);
  const auto child_margins = gfx::Insets::VH(5, 10);
  child_view->SetPreferredSize(child_size);
  child_view->SetProperty(kMarginsKey, child_margins);

  PerformLayout();

  // In container mode, child view bounds are positioned within
  // GetContentsBounds(), which accounts for the border insets.
  const gfx::Rect child_bounds = child_view->bounds();
  const gfx::Insets actual_margins =
      test_item()->GetContentsBounds().InsetsFrom(child_bounds);
  EXPECT_GE(actual_margins.left(), child_margins.left());
  EXPECT_GE(actual_margins.right(), child_margins.right());
  EXPECT_GE(actual_margins.top(), child_margins.top());
  EXPECT_GE(actual_margins.bottom(), child_margins.bottom());
  EXPECT_EQ(child_bounds.width(),
            test_item()->GetContentsBounds().width() - child_margins.width());
  EXPECT_EQ(child_bounds.height(),
            test_item()->GetContentsBounds().height() - child_margins.height());

  // Check that the total offset from the MenuItemView bounds includes both
  // the border insets and the child margins.
  const gfx::Insets total_insets =
      test_item()->GetLocalBounds().InsetsFrom(child_bounds);
  EXPECT_EQ(total_insets.left(), border_insets.left() + child_margins.left());
  EXPECT_EQ(total_insets.right(),
            border_insets.right() + child_margins.right());
  EXPECT_EQ(total_insets.top(), border_insets.top() + child_margins.top());
  EXPECT_EQ(total_insets.bottom(),
            border_insets.bottom() + child_margins.bottom());

  // Also verify GetContentStart and GetTrailingPadding reflect the border.
  EXPECT_EQ(border_insets.left(), test_item()->GetContentStart());
  EXPECT_EQ(border_insets.right(), test_item()->GetTrailingPadding());
}

// Tests that CalculateProposedLayout accurately computes child bounds for a
// container MenuItemView with a border.
TEST_F(MenuItemViewLayoutTest, ContainerCalculateProposedLayoutWithBorder) {
  const gfx::Insets border_insets = gfx::Insets::TLBR(3, 7, 5, 11);
  test_item()->SetBorder(views::CreateEmptyBorder(border_insets));
  test_item()->set_vertical_margin(0);

  View* child_view = test_item()->AddChildView(std::make_unique<View>());
  const gfx::Insets child_margins = gfx::Insets::TLBR(2, 4, 6, 8);
  child_view->SetProperty(kMarginsKey, child_margins);

  const gfx::Size test_size(200, 60);
  test_item()->SetSize(test_size);

  views::ProposedLayout layout =
      test_item()->CalculateProposedLayout(views::SizeBounds(test_size));
  EXPECT_EQ(test_size, layout.host_size);

  const auto child_layout = std::ranges::find(layout.child_layouts, child_view,
                                              &views::ChildLayout::child_view);
  ASSERT_NE(child_layout, layout.child_layouts.end());

  const gfx::Rect expected_bounds(
      border_insets.left() + child_margins.left(),
      border_insets.top() + child_margins.top(),
      test_size.width() - border_insets.width() - child_margins.width(),
      test_size.height() - border_insets.height() - child_margins.height());
  EXPECT_EQ(expected_bounds, child_layout->bounds);
}

// Tests that a border on the root menu item correctly updates SubmenuView
// metrics and propagates to the layout of submenu items (arrow, checkbox icon,
// and trailing child views).
TEST_F(MenuItemViewLayoutTest, RootMenuBorderAffectsSubmenuMetricsAndLayout) {
  const gfx::Insets border_insets = gfx::Insets::TLBR(2, 16, 2, 20);
  root_menu()->SetBorder(views::CreateEmptyBorder(border_insets));

  EXPECT_EQ(border_insets.left(), root_menu()->GetContentStart());
  const MenuConfig& config = MenuConfig::instance();
  EXPECT_EQ(border_insets.right(), root_menu()->GetTrailingPadding());

  // Append a submenu item with an arrow.
  MenuItemView* submenu_item = root_menu()->AppendSubMenu(2, u"Submenu");
  submenu_item->AppendMenuItem(3, u"Submenu Item");

  // Append a checkbox item.
  MenuItemView* check_item = root_menu()->AppendMenuItemImpl(
      4, u"Checkbox", ui::ImageModel(), MenuItemView::Type::kCheckbox);

  // Append an item with a trailing child view.
  MenuItemView* item_with_child =
      root_menu()->AppendMenuItem(5, u"Item with child");
  const gfx::Size child_size(30, 20);
  View* trailing_child =
      item_with_child->AddChildView(std::make_unique<View>());
  trailing_child->SetPreferredSize(child_size);

  PerformLayout();

  SubmenuView* submenu = root_menu()->GetSubmenu();
  ASSERT_TRUE(submenu);

  // Submenu metrics should reflect the root menu's border.
  EXPECT_EQ(border_insets.left(), submenu->content_start());
  EXPECT_EQ(border_insets.right(), submenu->trailing_padding());

  // 1. Verify submenu arrow layout in `submenu_item`.
  ImageView* arrow_view =
      TestMenuItemView::submenu_arrow_image_view(submenu_item);
  ASSERT_TRUE(arrow_view);
  const int expected_right_border = submenu->trailing_padding() -
                                    config.item_horizontal_padding +
                                    config.arrow_to_edge_padding;
  const int expected_arrow_x =
      submenu_item->width() - expected_right_border - config.arrow_size;
  EXPECT_EQ(expected_arrow_x, arrow_view->x());

  // 2. Verify check icon layout in `check_item`.
  ImageView* check_icon = TestMenuItemView::radio_check_image_view(check_item);
  ASSERT_TRUE(check_icon);
  EXPECT_EQ(submenu->content_start(), check_icon->x());

  // 3. Verify trailing child view layout in `item_with_child`.
  // By default, children_use_full_width is false, so it should align with
  // trailing_padding.
  EXPECT_EQ(item_with_child->width() - submenu->trailing_padding(),
            trailing_child->bounds().right());

  // When children_use_full_width is true, it should align to the edge of the
  // item.
  item_with_child->set_children_use_full_width(true);
  item_with_child->InvalidateLayout();
  item_with_child->DeprecatedLayoutImmediately();
  EXPECT_EQ(item_with_child->width(), trailing_child->bounds().right());
}

// Tests that a MenuItemView of type kTitle with a custom border correctly
// uses the border's left inset for content start and positioning.
TEST_F(MenuItemViewLayoutTest, TitleItemWithBorder) {
  MenuItemView* title_item = root_menu()->AppendTitle(u"Header Title");

  const gfx::Insets border_insets = gfx::Insets::TLBR(6, 24, 6, 28);
  title_item->SetBorder(views::CreateEmptyBorder(border_insets));

  EXPECT_EQ(border_insets.left(), title_item->GetContentStart());
  const MenuConfig& config = MenuConfig::instance();
  EXPECT_EQ(border_insets.right(), title_item->GetTrailingPadding());

  PerformLayout();

  // Verify that an item without a border uses the default content start.
  MenuItemView* title_without_border =
      root_menu()->AppendTitle(u"No Border Title");
  EXPECT_EQ(title_without_border->GetItemHorizontalBorder() +
                config.item_horizontal_padding,
            title_without_border->GetContentStart());
}

// Tests that background padding is added to the item's height, and that the
// content keeps its place in the row, which starts below the top padding.
TEST_F(MenuItemViewLayoutTest, BackgroundPaddingSurroundsRow) {
  MenuItemView* item = root_menu()->AppendSubMenu(2, u"Submenu");
  item->AppendMenuItem(3, u"Submenu Item");
  MenuItemView* padded_item = root_menu()->AppendSubMenu(4, u"Submenu");
  padded_item->AppendMenuItem(5, u"Submenu Item");
  MenuItemView::MenuItemBackground background(ui::kColorMenuBackground,
                                              /*corner_radius=*/0);
  background.top_padding = 6;
  background.bottom_padding = 4;
  padded_item->SetMenuItemBackground(background);

  PerformLayout();

  EXPECT_EQ(item->height() + 10, padded_item->height());
  ImageView* arrow = TestMenuItemView::submenu_arrow_image_view(item);
  ImageView* padded_arrow =
      TestMenuItemView::submenu_arrow_image_view(padded_item);
  ASSERT_TRUE(arrow);
  ASSERT_TRUE(padded_arrow);
  EXPECT_EQ(arrow->y() + 6, padded_arrow->y());
}

// Tests that a container item lays out its child in the row, inside the
// background's padding.
TEST_F(MenuItemViewLayoutTest, ContainerLayoutRespectsBackgroundPadding) {
  test_item()->set_vertical_margin(0);
  View* child_view = test_item()->AddChildView(std::make_unique<View>());
  child_view->SetPreferredSize(gfx::Size(200, 50));
  MenuItemView::MenuItemBackground background(ui::kColorMenuBackground,
                                              /*corner_radius=*/0);
  background.top_padding = 6;
  background.bottom_padding = 4;
  test_item()->SetMenuItemBackground(background);

  PerformLayout();

  EXPECT_EQ(gfx::Insets::TLBR(6, 0, 4, 0),
            test_item()->GetLocalBounds().InsetsFrom(child_view->bounds()));
}

TEST_F(MenuItemViewLayoutTest, SecondaryTitleHeight) {
  test_item()->SetTitle(u"Primary");

  MenuItemView* two_line = root_menu()->AppendMenuItem(2, u"Primary");
  two_line->SetSecondaryTitle(u"Secondary");
  two_line->set_secondary_title_vertical_spacing(2);

  PerformLayout();

  const int font_h = MenuConfig::instance().font_list.GetHeight();
  EXPECT_EQ(font_h, test_item()->GetLabelTextHeight());
  EXPECT_EQ(font_h * 2 + 2, two_line->GetLabelTextHeight());
}

// Icons and check marks align vertically with the primary title rather than
// the center of the full row.
TEST_F(MenuItemViewLayoutTest, IconAlignedWithPrimaryTitle) {
  constexpr int kIconSize = 16;
  const ui::ImageModel icon = ui::ImageModel::FromVectorIcon(
      kCheckSmallIcon, ui::kColorMenuIcon, kIconSize);

  MenuItemView* two_line = root_menu()->AppendMenuItemImpl(
      2, u"Primary", icon, MenuItemView::Type::kCheckbox);
  two_line->SetSecondaryTitle(u"Secondary");

  MenuItemView* asymmetric = root_menu()->AppendMenuItemImpl(
      3, u"Primary", icon, MenuItemView::Type::kCheckbox);
  asymmetric->set_top_margin(12);
  asymmetric->set_bottom_margin(2);

  PerformLayout();

  const int font_h = MenuConfig::instance().font_list.GetHeight();
  const int aligned_y = two_line->GetTopMargin() + (font_h - kIconSize) / 2;
  EXPECT_LT(aligned_y, (two_line->height() - kIconSize) / 2);
  EXPECT_EQ(aligned_y, two_line->icon_view()->y());
  EXPECT_EQ(aligned_y, TestMenuItemView::radio_check_image_view(two_line)->y());

  // When the row is taller than its text, the text block is centered in the
  // extra height and the icon follows the primary title.
  constexpr int kExtraHeight = 20;
  two_line->SetSize(
      gfx::Size(two_line->width(), two_line->height() + kExtraHeight));
  EXPECT_EQ(aligned_y + kExtraHeight / 2, two_line->icon_view()->y());
  EXPECT_EQ(aligned_y + kExtraHeight / 2,
            TestMenuItemView::radio_check_image_view(two_line)->y());

  // A single-line item with asymmetric margins still aligns with its title
  // rather than the row center.
  const int asymmetric_available_h = asymmetric->height() -
                                     asymmetric->GetTopMargin() -
                                     asymmetric->GetBottomMargin();
  const int asymmetric_y = asymmetric->GetTopMargin() +
                           (asymmetric_available_h - font_h) / 2 +
                           (font_h - kIconSize) / 2;
  EXPECT_NE((asymmetric->height() - kIconSize) / 2, asymmetric_y);
  EXPECT_EQ(asymmetric_y, asymmetric->icon_view()->y());
  EXPECT_EQ(asymmetric_y,
            TestMenuItemView::radio_check_image_view(asymmetric)->y());
}

TEST_F(MenuItemViewLayoutTest, SecondaryTitleExpandsWidthWithoutDoubleBadge) {
  const std::u16string title = u"Short";
  const std::u16string short_secondary = u"S";
  const std::u16string long_secondary =
      u"A secondary label that is much wider than the primary title";
  MenuItemView* plain = root_menu()->AppendMenuItem(2, title);
  MenuItemView* with_badge = root_menu()->AppendMenuItem(3, title);
  with_badge->set_new_badge_type(ui::NewBadgeType::kNew);
  MenuItemView* with_short_secondary_and_badge =
      root_menu()->AppendMenuItem(4, title);
  with_short_secondary_and_badge->SetSecondaryTitle(short_secondary);
  with_short_secondary_and_badge->set_new_badge_type(ui::NewBadgeType::kNew);
  MenuItemView* with_secondary = root_menu()->AppendMenuItem(5, title);
  with_secondary->SetSecondaryTitle(long_secondary);
  MenuItemView* with_secondary_and_badge =
      root_menu()->AppendMenuItem(6, title);
  with_secondary_and_badge->SetSecondaryTitle(long_secondary);
  with_secondary_and_badge->set_new_badge_type(ui::NewBadgeType::kNew);

  PerformLayout();

  const gfx::FontList& font_list = MenuConfig::instance().font_list;
  const int expected_delta = gfx::GetStringWidth(long_secondary, font_list) -
                             gfx::GetStringWidth(title, font_list);
  EXPECT_GT(expected_delta, 0);
  EXPECT_EQ(with_secondary->GetDimensions().standard_width -
                plain->GetDimensions().standard_width,
            expected_delta);
  EXPECT_EQ(with_secondary_and_badge->GetDimensions().standard_width,
            with_secondary->GetDimensions().standard_width);

  // When title + badge is wider than the secondary title, neither width is
  // dropped.
  EXPECT_LT(gfx::GetStringWidth(short_secondary, font_list),
            gfx::GetStringWidth(title, font_list));
  EXPECT_GT(with_badge->GetDimensions().standard_width,
            plain->GetDimensions().standard_width);
  EXPECT_EQ(with_short_secondary_and_badge->GetDimensions().standard_width,
            with_badge->GetDimensions().standard_width);
}

TEST_F(MenuItemViewLayoutTest, EmptyTitleLabelAddsPaddingBeforeChildren) {
  // Two non-icon children prevent IsContainer() from returning early when the
  // title is empty.
  auto add_children = [](MenuItemView* item) {
    item->AddChildView(std::make_unique<View>())
        ->SetPreferredSize(gfx::Size(10, 10));
    item->AddChildView(std::make_unique<View>())
        ->SetPreferredSize(gfx::Size(10, 10));
  };

  MenuItemView* empty_with_children = root_menu()->AppendMenuItem(2, u"");
  add_children(empty_with_children);
  MenuItemView* secondary_only = root_menu()->AppendMenuItem(3, u"");
  secondary_only->SetSecondaryTitle(u"Secondary");
  MenuItemView* secondary_with_children = root_menu()->AppendMenuItem(4, u"");
  secondary_with_children->SetSecondaryTitle(u"Secondary");
  add_children(secondary_with_children);
  MenuItemView* badge_only = root_menu()->AppendMenuItem(5, u"");
  badge_only->set_new_badge_type(ui::NewBadgeType::kNew);
  MenuItemView* badge_with_children = root_menu()->AppendMenuItem(6, u"");
  badge_with_children->set_new_badge_type(ui::NewBadgeType::kNew);
  add_children(badge_with_children);

  PerformLayout();

  const int related_spacing = LayoutProvider::Get()->GetDistanceMetric(
      DISTANCE_RELATED_LABEL_HORIZONTAL);
  ASSERT_GT(related_spacing, 0);
  ASSERT_GT(empty_with_children->GetDimensions().children_width, 0);
  EXPECT_EQ(empty_with_children->GetDimensions().standard_width,
            test_item()->GetDimensions().standard_width);
  EXPECT_EQ(secondary_with_children->GetDimensions().standard_width,
            secondary_only->GetDimensions().standard_width + related_spacing);
  EXPECT_EQ(badge_with_children->GetDimensions().standard_width,
            badge_only->GetDimensions().standard_width + related_spacing);
}

TEST_F(MenuItemViewLayoutTest, SecondaryTitleSetsAccessibleDescription) {
  MenuItemView* item = root_menu()->AppendMenuItem(2, u"Title");
  item->GetViewAccessibility().SetDescription(u"Existing");
  item->SetSecondaryTitle(u"");
  EXPECT_EQ(item->GetViewAccessibility().GetCachedDescription(), u"Existing");

  item->SetSecondaryTitle(u"Subtitle");
  EXPECT_EQ(item->GetViewAccessibility().GetCachedDescription(), u"Subtitle");

  item->SetSecondaryTitle(u"");
  EXPECT_TRUE(item->GetViewAccessibility().GetCachedDescription().empty());
}

// An item's icon-to-label spacing moves only that item's label.
TEST_F(MenuItemViewLayoutTest, IconLabelSpacingAppliesToOneItem) {
  constexpr int kIconSize = 16;
  constexpr int kExtraSpacing = 8;
  const ui::ImageModel icon = ui::ImageModel::FromVectorIcon(
      kCheckSmallIcon, ui::kColorMenuIcon, kIconSize);
  test_item()->SetTitle(u"Title");
  test_item()->SetIcon(icon);

  const int default_spacing = MenuConfig::instance().icon_label_spacing;
  MenuItemView* wide = root_menu()->AppendMenuItem(2, u"Title", icon);
  wide->SetIconLabelSpacing(default_spacing + kExtraSpacing);

  MenuItemView* checkbox_default = root_menu()->AppendMenuItemImpl(
      3, u"Title", icon, MenuItemView::Type::kCheckbox);
  MenuItemView* checkbox_wide = root_menu()->AppendMenuItemImpl(
      4, u"Title", icon, MenuItemView::Type::kCheckbox);
  checkbox_wide->SetIconLabelSpacing(default_spacing + kExtraSpacing);
  MenuItemView* checkbox_zero = root_menu()->AppendMenuItemImpl(
      5, u"Title", icon, MenuItemView::Type::kCheckbox);
  checkbox_zero->SetIconLabelSpacing(0);

  PerformLayout();

  // The label is part of the item's width, so a later label start makes the
  // item that much wider.
  EXPECT_EQ(test_item()->GetDimensions().standard_width + kExtraSpacing,
            wide->GetDimensions().standard_width);
  // The label start shared by the menu's other items does not move.
  const int shared_label_start =
      root_menu()->GetContentStart() + kIconSize + default_spacing;
  EXPECT_EQ(shared_label_start,
            root_menu()->GetSubmenu()->GetLabelStartFor(*test_item()));

  // On a checkbox item that also has an icon, the icon stays at the shared
  // label start and the spacing adjusts the gap between the icon and the text.
  EXPECT_EQ(shared_label_start, checkbox_default->icon_view()->x());
  EXPECT_EQ(shared_label_start, checkbox_wide->icon_view()->x());
  EXPECT_EQ(shared_label_start, checkbox_zero->icon_view()->x());
  EXPECT_EQ(checkbox_default->GetDimensions().standard_width + kExtraSpacing,
            checkbox_wide->GetDimensions().standard_width);
  EXPECT_EQ(checkbox_default->GetDimensions().standard_width - default_spacing,
            checkbox_zero->GetDimensions().standard_width);
}

TEST_F(MenuItemViewLayoutTest, IconLabelSpacingWithIconsInLabel) {
  base::AutoReset<bool> icons_in_label(
      &const_cast<MenuConfig&>(MenuConfig::instance()).icons_in_label, true);
  constexpr int kIconSize = 16;
  constexpr int kExtraSpacing = 8;
  const int default_spacing = MenuConfig::instance().icon_label_spacing;

  // With only checkbox items and no icons, the icon area width is 0 under
  // `icons_in_label`, while the label start still includes the check column
  // and default spacing.
  test_item()->SetTitle(u"Title");
  MenuItemView* check_default = root_menu()->AppendMenuItemImpl(
      2, u"Title", ui::ImageModel(), MenuItemView::Type::kCheckbox);
  MenuItemView* check_wide = root_menu()->AppendMenuItemImpl(
      3, u"Title", ui::ImageModel(), MenuItemView::Type::kCheckbox);
  check_wide->SetIconLabelSpacing(default_spacing + kExtraSpacing);

  PerformLayout();

  EXPECT_EQ(0, root_menu()->GetSubmenu()->GetIconAreaWidthFor(*check_default));
  EXPECT_EQ(check_default->GetDimensions().standard_width + kExtraSpacing,
            check_wide->GetDimensions().standard_width);

  // When items have icons in the label area, the per-item spacing adjusts the
  // gap between the icon and the label.
  const ui::ImageModel icon = ui::ImageModel::FromVectorIcon(
      kCheckSmallIcon, ui::kColorMenuIcon, kIconSize);
  TestMenuItemView menu_with_icons;
  MenuItemView* icon_default =
      menu_with_icons.AppendMenuItem(1, u"Title", icon);
  MenuItemView* icon_wide = menu_with_icons.AppendMenuItem(2, u"Title", icon);
  icon_wide->SetIconLabelSpacing(default_spacing + kExtraSpacing);
  menu_with_icons.UpdateEmptyMenusAndMetrics();

  EXPECT_EQ(icon_default->GetDimensions().standard_width + kExtraSpacing,
            icon_wide->GetDimensions().standard_width);
}

// Pinned items have their own icon column, so changing the other items'
// icons does not move them.
TEST_F(MenuItemViewLayoutTest, PinnedItemsHaveOwnIconColumn) {
  constexpr int kIconSize = 16;
  constexpr int kWideIconSize = 24;
  const ui::ImageModel icon = ui::ImageModel::FromVectorIcon(
      kCheckSmallIcon, ui::kColorMenuIcon, kIconSize);
  test_item()->SetTitle(u"Title");
  test_item()->SetIcon(icon);
  test_item()->SetIsPinned(true);
  MenuItemView* const normal = root_menu()->AppendMenuItem(2, u"Title", icon);
  MenuItemView* const wide = root_menu()->AppendMenuItem(
      3, u"Title",
      ui::ImageModel::FromVectorIcon(kCheckSmallIcon, ui::kColorMenuIcon,
                                     kWideIconSize));
  PerformLayout();

  // The pinned item's column only has its own icon; the other items' column
  // is as wide as the wide icon.
  SubmenuView* const submenu = root_menu()->GetSubmenu();
  const int pinned_label_start = root_menu()->GetContentStart() + kIconSize +
                                 MenuConfig::instance().icon_label_spacing;
  EXPECT_EQ(pinned_label_start, submenu->GetLabelStartFor(*test_item()));
  EXPECT_EQ(pinned_label_start + (kWideIconSize - kIconSize),
            submenu->GetLabelStartFor(*normal));
  EXPECT_EQ(root_menu()->GetContentStart(), test_item()->icon_view()->x());
  const int pinned_width = test_item()->GetDimensions().standard_width;

  // Removing the wide icon narrows the other items' column, not the pinned
  // item's.
  root_menu()->RemoveMenuItem(wide);
  root_menu()->ChildrenChanged();
  root_menu()->UpdateEmptyMenusAndMetrics();
  EXPECT_EQ(pinned_label_start, submenu->GetLabelStartFor(*normal));
  EXPECT_EQ(pinned_label_start, submenu->GetLabelStartFor(*test_item()));
  test_item()->SetTitle(u"Title");  // Invalidates the cached dimensions.
  EXPECT_EQ(pinned_width, test_item()->GetDimensions().standard_width);
}

// A check or radio item among the scrollable items reserves the check region
// in their icon column only, not in the pinned items' column.
TEST_F(MenuItemViewLayoutTest, PinnedItemsDoNotReserveScrollableCheckRegion) {
  test_item()->SetTitle(u"Title");
  test_item()->SetIsPinned(true);
  MenuItemView* const checkbox = root_menu()->AppendMenuItemImpl(
      2, u"Title", ui::ImageModel(), MenuItemView::Type::kCheckbox);
  PerformLayout();

  SubmenuView* const submenu = root_menu()->GetSubmenu();
  const int content_start = root_menu()->GetContentStart();
  EXPECT_EQ(content_start, submenu->GetLabelStartFor(*test_item()));
  EXPECT_EQ(content_start + kMenuCheckSize +
                MenuConfig::instance().icon_label_spacing,
            submenu->GetLabelStartFor(*checkbox));
}

class MenuItemViewPaintUnitTest : public ViewsTestBase {
 public:
  MenuItemViewPaintUnitTest() = default;

  MenuItemViewPaintUnitTest(const MenuItemViewPaintUnitTest&) = delete;
  MenuItemViewPaintUnitTest& operator=(const MenuItemViewPaintUnitTest&) =
      delete;

  ~MenuItemViewPaintUnitTest() override = default;

  MenuItemView* menu_item_view() { return menu_item_view_; }
  MenuRunner* menu_runner() { return menu_runner_.get(); }
  Widget* widget() { return widget_.get(); }

  // ViewsTestBase implementation.
  void SetUp() override {
    ViewsTestBase::SetUp();
    menu_delegate_ = CreateMenuDelegate();
    auto menu_item_view_owning =
        std::make_unique<MenuItemView>(menu_delegate_.get());
    menu_item_view_ = menu_item_view_owning.get();

    widget_ = std::make_unique<Widget>();
    Widget::InitParams params = CreateParams(
        Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_POPUP);
    widget_->Init(std::move(params));
    widget_->Show();

    menu_runner_ =
        std::make_unique<MenuRunner>(std::move(menu_item_view_owning), 0);
  }

  void TearDown() override {
    menu_item_view_ = nullptr;
    widget_->CloseNow();
    ViewsTestBase::TearDown();
  }

  test::TestMenuDelegate* GetDelegate() { return menu_delegate_.get(); }

  ax::mojom::CheckedState GetCheckedStatus(int command,
                                           views::MenuItemView::Type type) {
    if (type == views::MenuItemView::Type::kRadio ||
        type == views::MenuItemView::Type::kCheckbox) {
      bool is_checked = GetDelegate() && GetDelegate()->IsItemChecked(command);
      return is_checked ? ax::mojom::CheckedState::kTrue
                        : ax::mojom::CheckedState::kFalse;
    } else {
      return ax::mojom::CheckedState::kNone;
    }
  }

 protected:
  virtual std::unique_ptr<test::TestMenuDelegate> CreateMenuDelegate() {
    return std::make_unique<test::TestMenuDelegate>();
  }

 private:
  // Owned by MenuRunner.
  raw_ptr<MenuItemView> menu_item_view_ = nullptr;

  std::unique_ptr<test::TestMenuDelegate> menu_delegate_;
  std::unique_ptr<MenuRunner> menu_runner_;
  std::unique_ptr<Widget> widget_;
};

// Provides assertion coverage for painting, secondary label, minor text and
// icons.
TEST_F(MenuItemViewPaintUnitTest, MinorTextAndIconAssertionCoverage) {
  auto AddItem = [this](auto label, auto secondary_label, auto minor_label,
                        auto minor_icon) {
    menu_item_view()->AddMenuItemAt(0, 1000, label, secondary_label,
                                    minor_label, minor_icon, ui::ImageModel(),
                                    views::MenuItemView::Type::kNormal,
                                    ui::NORMAL_SEPARATOR);
  };
  AddItem(u"No secondary label, no minor content", std::u16string(),
          std::u16string(), ui::ImageModel());
  AddItem(u"No secondary label, minor text only", std::u16string(),
          u"minor text", ui::ImageModel());
  AddItem(u"No secondary label, minor icon only", std::u16string(),
          std::u16string(),
          ui::ImageModel::FromVectorIcon(features::IsRoundedIconsEnabled()
                                             ? kCheckIcon
                                             : views::kMenuCheckOldIcon));
  AddItem(u"No secondary label, minor text and icon", std::u16string(),
          u"minor text",
          ui::ImageModel::FromVectorIcon(features::IsRoundedIconsEnabled()
                                             ? kCheckIcon
                                             : views::kMenuCheckOldIcon));
  AddItem(u"Secondary label, no minor content", u"secondary label",
          std::u16string(), ui::ImageModel());
  AddItem(u"Secondary label, minor text only", u"secondary label",
          u"minor text", ui::ImageModel());
  AddItem(u"Secondary label, minor icon only", u"secondary label",
          std::u16string(),
          ui::ImageModel::FromVectorIcon(features::IsRoundedIconsEnabled()
                                             ? kCheckIcon
                                             : views::kMenuCheckOldIcon));
  AddItem(u"Secondary label, minor text and icon", u"secondary label",
          u"minor text",
          ui::ImageModel::FromVectorIcon(features::IsRoundedIconsEnabled()
                                             ? kCheckIcon
                                             : views::kMenuCheckOldIcon));

  menu_runner()->RunMenuAt(widget(), nullptr, gfx::Rect(),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kKeyboard);

  SkBitmap bitmap;
  gfx::Size size = menu_item_view()->GetMirroredBounds().size();
  ui::CanvasPainter canvas_painter(&bitmap, size, 1.f, SK_ColorTRANSPARENT,
                                   false);
  menu_item_view()->GetSubmenu()->Paint(
      PaintInfo::CreateRootPaintInfo(canvas_painter.context(), size));
}

// Provides assertion coverage for painting with custom colors.
// icons.
TEST_F(MenuItemViewPaintUnitTest, CustomColorAssertionCoverage) {
  auto AddItem = [this](auto label, auto submenu_background_color,
                        auto foreground_color, auto selected_color) {
    menu_item_view()->AddMenuItemAt(
        0, 1000, label, std::u16string(), std::u16string(), ui::ImageModel(),
        ui::ImageModel(), views::MenuItemView::Type::kNormal,
        ui::NORMAL_SEPARATOR, submenu_background_color, foreground_color,
        selected_color);
  };
  ui::ColorId background_color = ui::kColorComboboxBackground;
  ui::ColorId foreground_color = ui::kColorDropdownForeground;
  ui::ColorId selected_color = ui::kColorMenuItemForegroundHighlighted;
  AddItem(u"No custom colors", std::nullopt, std::nullopt, std::nullopt);
  AddItem(u"No selected color", background_color, foreground_color,
          std::nullopt);
  AddItem(u"No foreground color", background_color, std::nullopt,
          selected_color);
  AddItem(u"No background color", std::nullopt, foreground_color,
          selected_color);
  AddItem(u"No background or foreground", std::nullopt, std::nullopt,
          selected_color);
  AddItem(u"No background or selected", std::nullopt, foreground_color,
          std::nullopt);
  AddItem(u"No foreground or selected", background_color, std::nullopt,
          std::nullopt);
  AddItem(u"All colors", background_color, foreground_color, selected_color);

  menu_runner()->RunMenuAt(widget(), nullptr, gfx::Rect(),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kKeyboard);

  SkBitmap bitmap;
  gfx::Size size = menu_item_view()->GetMirroredBounds().size();
  ui::CanvasPainter canvas_painter(&bitmap, size, 1.f, SK_ColorTRANSPARENT,
                                   false);
  menu_item_view()->GetSubmenu()->Paint(
      PaintInfo::CreateRootPaintInfo(canvas_painter.context(), size));
}

// Makes sure no internal DCHECK assertions or crashes are triggered when
// painting a menu containing a MENU_ITEM_SEPARATOR.
TEST_F(MenuItemViewPaintUnitTest, MenuItemSeparatorAssertionCoverage) {
  menu_item_view()->AppendMenuItem(1, u"Item 1");
  auto* separator = menu_item_view()->AppendSeparator(
      ui::MenuSeparatorType::MENU_ITEM_SEPARATOR);
  separator->SetColorId(ui::kColorMenuBackground);
  menu_item_view()->AppendMenuItem(2, u"Item 2");

  menu_runner()->RunMenuAt(widget(), nullptr, gfx::Rect(),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kKeyboard);

  SkBitmap bitmap;
  gfx::Size size = menu_item_view()->GetMirroredBounds().size();
  ui::CanvasPainter canvas_painter(&bitmap, size, 1.f, SK_ColorTRANSPARENT,
                                   false);
  menu_item_view()->GetSubmenu()->Paint(
      PaintInfo::CreateRootPaintInfo(canvas_painter.context(), size));
}

// Verifies a call to MenuItemView::OnPaint() doesn't trigger a call to
// MenuItemView::submenu_arrow_image_view_::SchedulePaint(). This is a
// regression test for https://crbug.com/1245854.
TEST_F(MenuItemViewPaintUnitTest, DontSchedulePaintFromOnPaint) {
  MenuItemView* submenu_item =
      menu_item_view()->AppendSubMenu(1, u"My Submenu");
  submenu_item->AppendMenuItem(1, u"submenu item 1");

  menu_runner()->RunMenuAt(widget(), nullptr, gfx::Rect(),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kKeyboard);

  ImageView* submenu_arrow_image_view =
      TestMenuItemView::submenu_arrow_image_view(submenu_item);
  ASSERT_TRUE(submenu_arrow_image_view);
  ViewTestApi(submenu_arrow_image_view).ClearNeedsPaint();

  // Paint again. As no state has changed since the last paint, this should not
  // call SchedulePaint() on the `submenu_arrow_image_view`
  gfx::Canvas canvas(submenu_item->size(), 1.f, false /* opaque */);
  submenu_item->OnPaint(&canvas);
  EXPECT_FALSE(ViewTestApi(submenu_arrow_image_view).needs_paint());
}

TEST_F(MenuItemViewPaintUnitTest, HighlightRangesPaintCoverage) {
  MenuItemView* item = menu_item_view()->AppendMenuItem(1, u"New Tab");
  // Add a wider sibling so bolding doesn't elide the second word in `item`.
  menu_item_view()->AppendMenuItem(2, u"New Tab Wider Sibling");

  menu_runner()->RunMenuAt(widget(), nullptr, gfx::Rect(),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kKeyboard);

  auto paint = [item]() {
    gfx::Canvas canvas(item->size(), 1.f, /*is_opaque=*/false);
    item->OnPaint(&canvas);
    return canvas.GetBitmap();
  };

  const SkBitmap unhighlighted = paint();

  item->SetHighlightRanges({gfx::Range(0, 3)});
  const SkBitmap single_highlighted = paint();
  EXPECT_FALSE(gfx::BitmapsAreEqual(unhighlighted, single_highlighted));

  // Multiple disjoint ranges bold each range regardless of order.
  item->SetHighlightRanges({gfx::Range(0, 3), gfx::Range(5, 7)});
  const SkBitmap multi_highlighted = paint();
  EXPECT_FALSE(gfx::BitmapsAreEqual(unhighlighted, multi_highlighted));
  EXPECT_FALSE(gfx::BitmapsAreEqual(single_highlighted, multi_highlighted));

  item->SetHighlightRanges({gfx::Range(5, 7), gfx::Range(0, 3)});
  EXPECT_TRUE(gfx::BitmapsAreEqual(multi_highlighted, paint()));

  item->SetHighlightRanges({});
  EXPECT_TRUE(gfx::BitmapsAreEqual(unhighlighted, paint()));
}

// Tests that the selection highlight doesn't cover the background's padding,
// and is clipped to the background's rounded corner next to the padding.
TEST_F(MenuItemViewPaintUnitTest, HighlightSkipsBackgroundPadding) {
  constexpr int kPadding = 6;
  MenuItemView* item = menu_item_view()->AppendMenuItem(1);
  MenuItemView::MenuItemBackground background(
      ui::kColorMenuBackground, /*top_radius=*/12, /*bottom_radius=*/0,
      /*horizontal_margin=*/0);
  background.top_padding = kPadding;
  item->SetMenuItemBackground(background);
  item->SetSelectedColorId(ui::kColorMenuItemBackgroundSelected);

  menu_runner()->RunMenuAt(widget(), nullptr, gfx::Rect(),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kKeyboard);

  auto paint = [item](bool selected) {
    item->SetSelected(selected);
    gfx::Canvas canvas(item->size(), 1.f, /*is_opaque=*/false);
    item->OnPaint(&canvas);
    return canvas.GetBitmap();
  };
  const SkBitmap unselected = paint(false);
  const SkBitmap selected = paint(true);
  auto is_highlighted = [&](int x, int y) {
    return unselected.getColor(x, y) != selected.getColor(x, y);
  };

  // The padding isn't highlighted, but the row below it is.
  const int center_x = item->width() / 2;
  EXPECT_FALSE(is_highlighted(center_x, kPadding / 2));
  EXPECT_TRUE(is_highlighted(center_x, (kPadding + item->height()) / 2));

  // At the top of the row, the highlight follows the background's curve: the
  // corner pixel is outside the curve, and a pixel just inside is highlighted.
  EXPECT_FALSE(is_highlighted(0, kPadding));
  EXPECT_TRUE(is_highlighted(2, kPadding));
}

// Tests that a drag image of a menu item has the menu background, as nothing
// else paints one behind it. Without it, the text alone may be unreadable over
// the content below the drag (e.g. light text in dark mode over a light page).
TEST_F(MenuItemViewPaintUnitTest, PaintForDragPaintsMenuBackground) {
  MenuItemView* item = menu_item_view()->AppendMenuItem(1, u"Item");

  menu_runner()->RunMenuAt(widget(), nullptr, gfx::Rect(),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kKeyboard);

  const SkColor background =
      item->GetColorProvider()->GetColor(ui::kColorMenuBackground);
  ASSERT_EQ(SkColorGetA(background), SK_AlphaOPAQUE);

  gfx::Canvas canvas(item->size(), 1.f, /*is_opaque=*/false);
  TestMenuItemView::PaintForDragForTesting(item, &canvas);
  EXPECT_EQ(background, canvas.GetBitmap().getColor(0, 0));
}

TEST_F(MenuItemViewPaintUnitTest, SelectionIconColors) {
  MenuItemView* item_with_default_color =
      menu_item_view()->AppendMenuItem(1, u"item 1");
  item_with_default_color->SetIcon(ui::ImageModel::FromVectorIcon(
      features::IsRoundedIconsEnabled() ? kCheckSmallIcon
                                        : views::kMenuCheckOldIcon,
      ui::kColorMenuIcon));

  MenuItemView* item_with_colored_icon =
      menu_item_view()->AppendMenuItem(2, u"item 2");
  const SkColor custom_color2 = SK_ColorRED;
  item_with_colored_icon->SetIcon(ui::ImageModel::FromVectorIcon(
      features::IsRoundedIconsEnabled() ? kCheckSmallIcon
                                        : views::kMenuCheckOldIcon,
      custom_color2));

  menu_runner()->RunMenuAt(widget(), nullptr, gfx::Rect(),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kKeyboard);
  const ui::ColorProvider* color_provider =
      item_with_default_color->GetColorProvider();

  // Standard icon should change color when selected
  item_with_default_color->SetForcedVisualSelection(false);
  ui::ColorVariant unselected_color1 = item_with_default_color->icon_view()
                                           ->GetImageModel()
                                           .GetVectorIcon()
                                           .color();
  EXPECT_EQ(color_provider->GetColor(ui::kColorMenuIcon),
            unselected_color1.ResolveToSkColor(color_provider));

  item_with_default_color->SetForcedVisualSelection(true);
  ui::ColorVariant selected_color1 = item_with_default_color->icon_view()
                                         ->GetImageModel()
                                         .GetVectorIcon()
                                         .color();
  const SkColor expected_selection_color = color_utils::DeriveDefaultIconColor(
      color_provider->GetColor(ui::kColorMenuItemForegroundSelected));
  EXPECT_EQ(expected_selection_color,
            selected_color1.ResolveToSkColor(color_provider));

  // Custom physical color persists on selection.
  item_with_colored_icon->SetForcedVisualSelection(false);
  EXPECT_EQ(ui::ColorVariant(custom_color2), item_with_colored_icon->icon_view()
                                                 ->GetImageModel()
                                                 .GetVectorIcon()
                                                 .color());
  item_with_colored_icon->SetForcedVisualSelection(true);
  EXPECT_EQ(ui::ColorVariant(custom_color2), item_with_colored_icon->icon_view()
                                                 ->GetImageModel()
                                                 .GetVectorIcon()
                                                 .color());
}

TEST_F(MenuItemViewPaintUnitTest,
       SetIconAppliesDisabledAndSelectedColorWhileShowing) {
  MenuItemView* disabled_item =
      menu_item_view()->AppendMenuItem(1, u"disabled");
  disabled_item->SetEnabled(false);

  MenuItemView* selected_item =
      menu_item_view()->AppendMenuItem(2, u"selected");

  menu_runner()->RunMenuAt(widget(), nullptr, gfx::Rect(),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kMouse);
  selected_item->SetForcedVisualSelection(true);

  const ui::ColorProvider* color_provider = disabled_item->GetColorProvider();
  const SkColor disabled_color =
      color_provider->GetColor(ui::kColorMenuIconDisabled);
  const SkColor selected_color = color_utils::DeriveDefaultIconColor(
      color_provider->GetColor(ui::kColorMenuItemForegroundSelected));
  const SkColor normal_color = color_provider->GetColor(ui::kColorMenuIcon);
  ASSERT_NE(disabled_color, normal_color);
  ASSERT_NE(selected_color, normal_color);

  const ui::ImageModel icon = ui::ImageModel::FromVectorIcon(
      features::IsRoundedIconsEnabled() ? kCheckSmallIcon
                                        : views::kMenuCheckOldIcon,
      ui::kColorMenuIcon);
  disabled_item->SetIcon(icon);
  selected_item->SetIcon(icon);

  ASSERT_TRUE(disabled_item->icon_view());
  EXPECT_EQ(disabled_item->icon_view()
                ->GetImageModel()
                .GetVectorIcon()
                .color()
                .ResolveToSkColor(color_provider),
            disabled_color);
  ASSERT_TRUE(selected_item->icon_view());
  EXPECT_EQ(selected_item->icon_view()
                ->GetImageModel()
                .GetVectorIcon()
                .color()
                .ResolveToSkColor(color_provider),
            selected_color);
}

TEST_F(MenuItemViewPaintUnitTest,
       SetEnabledUpdatesIconAndSubmenuArrowColorsWhileShowing) {
  MenuItemView* icon_item = menu_item_view()->AppendMenuItem(1, u"icon item");
  icon_item->SetIcon(ui::ImageModel::FromVectorIcon(
      features::IsRoundedIconsEnabled() ? kCheckSmallIcon
                                        : views::kMenuCheckOldIcon,
      ui::kColorMenuIcon));
  MenuItemView* submenu_item =
      menu_item_view()->AppendSubMenu(2, u"submenu item");

  menu_runner()->RunMenuAt(widget(), nullptr, gfx::Rect(),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kMouse);

  const ui::ColorProvider* color_provider = icon_item->GetColorProvider();
  const SkColor enabled_icon_color =
      color_provider->GetColor(ui::kColorMenuIcon);
  const SkColor disabled_icon_color =
      color_provider->GetColor(ui::kColorMenuIconDisabled);
  const SkColor enabled_arrow_color = color_utils::DeriveDefaultIconColor(
      color_provider->GetColor(ui::kColorMenuItemForeground));
  const SkColor disabled_arrow_color = color_utils::DeriveDefaultIconColor(
      color_provider->GetColor(ui::kColorMenuItemForegroundDisabled));
  ASSERT_NE(enabled_icon_color, disabled_icon_color);
  ASSERT_NE(enabled_arrow_color, disabled_arrow_color);

  ImageView* submenu_arrow =
      TestMenuItemView::submenu_arrow_image_view(submenu_item);
  ASSERT_TRUE(submenu_arrow);
  EXPECT_EQ(icon_item->icon_view()
                ->GetImageModel()
                .GetVectorIcon()
                .color()
                .ResolveToSkColor(color_provider),
            enabled_icon_color);
  EXPECT_EQ(
      submenu_arrow->GetImageModel().GetVectorIcon().color().ResolveToSkColor(
          color_provider),
      enabled_arrow_color);

  icon_item->SetEnabled(false);
  submenu_item->SetEnabled(false);
  EXPECT_EQ(icon_item->icon_view()
                ->GetImageModel()
                .GetVectorIcon()
                .color()
                .ResolveToSkColor(color_provider),
            disabled_icon_color);
  EXPECT_EQ(
      submenu_arrow->GetImageModel().GetVectorIcon().color().ResolveToSkColor(
          color_provider),
      disabled_arrow_color);

  icon_item->SetEnabled(true);
  submenu_item->SetEnabled(true);
  EXPECT_EQ(icon_item->icon_view()
                ->GetImageModel()
                .GetVectorIcon()
                .color()
                .ResolveToSkColor(color_provider),
            enabled_icon_color);
  EXPECT_EQ(
      submenu_arrow->GetImageModel().GetVectorIcon().color().ResolveToSkColor(
          color_provider),
      enabled_arrow_color);
}

// Tests to ensure that selection based state is not updated if a menu item or
// an anscestor item has been scheduled for deletion. This guards against
// removed but not-yet-deleted MenuItemViews using stale model data to update
// state.
TEST_F(MenuItemViewPaintUnitTest,
       SelectionBasedStateNotUpdatedWhenScheduledForDeletion) {
  MenuItemView* submenu_item =
      menu_item_view()->AppendSubMenu(1, u"submenu_item");
  MenuItemView* submenu_child =
      submenu_item->AppendMenuItem(1, u"submenu_child");

  menu_runner()->RunMenuAt(widget(), nullptr, gfx::Rect(),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kKeyboard);

  // Show both the root and nested menus.
  SubmenuView* submenu = submenu_item->GetSubmenu();
  MenuHost::InitParams params;
  params.parent = widget();
  params.bounds = submenu_item->bounds();
  submenu->ShowAt(params);

  // The selected bit and selection based state should both update for all menu
  // items while they and their anscestors remain part of the menu.
  EXPECT_EQ(submenu_item->IsSelected(),
            views::PlatformStyle::kAutoSelectFirstMenuItemFromKeyboard);
  EXPECT_EQ(submenu_item->last_paint_as_selected_for_testing(),
            views::PlatformStyle::kAutoSelectFirstMenuItemFromKeyboard);

  submenu_item->SetSelected(true);
  EXPECT_TRUE(submenu_item->IsSelected());
  EXPECT_TRUE(submenu_item->last_paint_as_selected_for_testing());
  submenu_item->SetSelected(false);
  EXPECT_FALSE(submenu_item->IsSelected());
  EXPECT_FALSE(submenu_item->last_paint_as_selected_for_testing());

  EXPECT_FALSE(submenu_child->IsSelected());
  EXPECT_FALSE(submenu_child->last_paint_as_selected_for_testing());
  submenu_child->SetSelected(true);
  EXPECT_TRUE(submenu_child->IsSelected());
  EXPECT_TRUE(submenu_child->last_paint_as_selected_for_testing());
  submenu_child->SetSelected(false);
  EXPECT_FALSE(submenu_child->IsSelected());
  EXPECT_FALSE(submenu_child->last_paint_as_selected_for_testing());

  // Remove the child items from the root.
  menu_item_view()->RemoveAllMenuItems();

  // The selected bit should still update but selection based state, proxied by
  // `last_paint_as_selected_`, should remain unchanged.
  submenu_item->SetSelected(true);
  EXPECT_TRUE(submenu_item->IsSelected());
  EXPECT_FALSE(submenu_item->last_paint_as_selected_for_testing());
  submenu_item->SetSelected(false);
  EXPECT_FALSE(submenu_item->IsSelected());
  EXPECT_FALSE(submenu_item->last_paint_as_selected_for_testing());

  submenu_child->SetSelected(true);
  EXPECT_TRUE(submenu_child->IsSelected());
  EXPECT_FALSE(submenu_child->last_paint_as_selected_for_testing());
  submenu_child->SetSelected(false);
  EXPECT_FALSE(submenu_child->IsSelected());
  EXPECT_FALSE(submenu_child->last_paint_as_selected_for_testing());
}

TEST_F(MenuItemViewPaintUnitTest, SelectionBasedStateUpdatedWhenIconChanges) {
  MenuItemView* child_menu_item =
      menu_item_view()->AppendMenuItem(1, u"menu item");

  menu_runner()->RunMenuAt(widget(), nullptr, gfx::Rect(),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kKeyboard);

  EXPECT_EQ(child_menu_item->last_paint_as_selected_for_testing(),
            views::PlatformStyle::kAutoSelectFirstMenuItemFromKeyboard);

  child_menu_item->SetSelected(true);
  EXPECT_TRUE(child_menu_item->IsSelected());
  EXPECT_TRUE(child_menu_item->last_paint_as_selected_for_testing());

  child_menu_item->SetIconView(std::make_unique<ImageView>());
  EXPECT_TRUE(child_menu_item->IsSelected());
  EXPECT_TRUE(child_menu_item->last_paint_as_selected_for_testing());
}

TEST_F(MenuItemViewPaintUnitTest, SelectionBasedStateUpdatedDuringDragAndDrop) {
  MenuItemView* submenu_item =
      menu_item_view()->AppendSubMenu(1, u"submenu_item");
  MenuItemView* submenu_child1 =
      submenu_item->AppendMenuItem(1, u"submenu_child");
  MenuItemView* submenu_child2 =
      submenu_item->AppendMenuItem(1, u"submenu_child");

  menu_runner()->RunMenuAt(widget(), nullptr, gfx::Rect(),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kKeyboard);

  // Show both the root and nested menus.
  SubmenuView* submenu = submenu_item->GetSubmenu();
  MenuHost::InitParams params;
  params.parent = widget();
  params.bounds = submenu_item->bounds();
  submenu->ShowAt(params);

  EXPECT_FALSE(submenu_child1->last_paint_as_selected_for_testing());
  submenu_child1->SetSelected(true);
  EXPECT_TRUE(submenu_child1->IsSelected());
  EXPECT_TRUE(submenu_child1->last_paint_as_selected_for_testing());

  // Setting the drop item to `submenu_child2` should force `submenu_child1` to
  // no longer draw as selected.
  submenu->SetDropMenuItem(submenu_child2, MenuDelegate::DropPosition::kOn);
  EXPECT_FALSE(submenu_child1->last_paint_as_selected_for_testing());
  EXPECT_FALSE(submenu_child2->last_paint_as_selected_for_testing());

  // Clearing the drop item returns `submenu_child1` to drawing as selected.
  submenu->SetDropMenuItem(nullptr, MenuDelegate::DropPosition::kOn);
  EXPECT_TRUE(submenu_child1->last_paint_as_selected_for_testing());
  EXPECT_FALSE(submenu_child2->last_paint_as_selected_for_testing());
}

TEST_F(MenuItemViewPaintUnitTest, AccessibleCheckedStateChange) {
  int command = 1000;
  auto type = views::MenuItemView::Type::kNormal;
  ui::AXNodeData data;

  auto AddItem = [this](auto command_, auto type_) {
    menu_item_view()->AddMenuItemAt(
        0, command_, u"No custom colors", std::u16string(), std::u16string(),
        ui::ImageModel(), ui::ImageModel(), type_, ui::NORMAL_SEPARATOR,
        std::nullopt, std::nullopt, std::nullopt);
  };

  type = views::MenuItemView::Type::kRadio;
  AddItem(command, type);
  menu_item_view()
      ->GetMenuItemByID(command)
      ->GetViewAccessibility()
      .GetAccessibleNodeData(&data);
  EXPECT_EQ(data.GetCheckedState(), GetCheckedStatus(command, type));
  EXPECT_EQ(data.GetCheckedState(), ax::mojom::CheckedState::kFalse);

  data = ui::AXNodeData();
  type = views::MenuItemView::Type::kCheckbox;
  AddItem(command, type);
  menu_item_view()
      ->GetMenuItemByID(command)
      ->GetViewAccessibility()
      .GetAccessibleNodeData(&data);
  EXPECT_EQ(data.GetCheckedState(), GetCheckedStatus(command, type));
  EXPECT_EQ(data.GetCheckedState(), ax::mojom::CheckedState::kFalse);

  data = ui::AXNodeData();
  type = views::MenuItemView::Type::kNormal;
  AddItem(command, type);
  menu_item_view()
      ->GetMenuItemByID(command)
      ->GetViewAccessibility()
      .GetAccessibleNodeData(&data);
  EXPECT_EQ(data.GetCheckedState(), GetCheckedStatus(command, type));
  EXPECT_EQ(data.GetCheckedState(), ax::mojom::CheckedState::kNone);

  data = ui::AXNodeData();
  type = views::MenuItemView::Type::kSubMenu;
  AddItem(command, type);
  menu_item_view()
      ->GetMenuItemByID(command)
      ->GetSubmenu()
      ->GetViewAccessibility()
      .GetAccessibleNodeData(&data);
  EXPECT_EQ(data.GetCheckedState(), GetCheckedStatus(command, type));
  EXPECT_EQ(data.GetCheckedState(), ax::mojom::CheckedState::kNone);
}

TEST_F(MenuItemViewPaintUnitTest, VisualCheckedStateChange) {
  int command = 1000;

  // Add a checkbox item.
  menu_item_view()->AddMenuItemAt(
      0, command, u"Checkbox", std::u16string(), std::u16string(),
      ui::ImageModel(), ui::ImageModel(), MenuItemView::Type::kCheckbox,
      ui::NORMAL_SEPARATOR, std::nullopt, std::nullopt, std::nullopt);

  MenuItemView* item = menu_item_view()->GetMenuItemByID(command);
  ASSERT_TRUE(item);

  ImageView* check_icon = TestMenuItemView::radio_check_image_view(item);
  ASSERT_TRUE(check_icon);

  // Initial state should be unchecked.
  EXPECT_FALSE(check_icon->GetVisible());

  // Set checked in delegate.
  GetDelegate()->SetItemChecked(command, true);

  // Call RefreshCheckmarkState to update view.
  item->RefreshCheckmarkState();

  // Now it should be visible.
  EXPECT_TRUE(check_icon->GetVisible());

  // Set unchecked in delegate.
  GetDelegate()->SetItemChecked(command, false);

  // Update again.
  item->RefreshCheckmarkState();

  // Should be hidden again.
  EXPECT_FALSE(check_icon->GetVisible());
}

TEST_F(MenuItemViewPaintUnitTest, AccessibleHasPopup) {
  int command = 1000;
  auto type = views::MenuItemView::Type::kNormal;
  ui::AXNodeData data1, data2;

  auto AddItem = [this](auto command_, auto type_) {
    menu_item_view()->AddMenuItemAt(
        0, command_, u"No custom colors", std::u16string(), std::u16string(),
        ui::ImageModel(), ui::ImageModel(), type_, ui::NORMAL_SEPARATOR,
        std::nullopt, std::nullopt, std::nullopt);
  };

  type = views::MenuItemView::Type::kCheckbox;
  AddItem(command, type);
  menu_item_view()
      ->GetMenuItemByID(command)
      ->GetViewAccessibility()
      .GetAccessibleNodeData(&data1);
  EXPECT_FALSE(data1.HasIntAttribute(ax::mojom::IntAttribute::kHasPopup));

  data1 = ui::AXNodeData();
  type = views::MenuItemView::Type::kSubMenu;
  AddItem(command, type);
  menu_item_view()
      ->GetMenuItemByID(command)
      ->GetViewAccessibility()
      .GetAccessibleNodeData(&data1);
  EXPECT_EQ(data1.GetHasPopup(), ax::mojom::HasPopup::kMenu);

  menu_item_view()
      ->GetMenuItemByID(command)
      ->GetSubmenu()
      ->GetViewAccessibility()
      .GetAccessibleNodeData(&data2);
  EXPECT_EQ(data2.GetHasPopup(), ax::mojom::HasPopup::kMenu);
}

// Sets up a custom MenuDelegate that expects functions aren't called. See
// DontAskForFontsWhenAddingSubmenu.
class MenuItemViewAccessTest : public MenuItemViewPaintUnitTest {
 public:
 protected:
  std::unique_ptr<test::TestMenuDelegate> CreateMenuDelegate() override {
    return std::make_unique<DisallowMenuDelegate>();
  }

 private:
  class DisallowMenuDelegate : public test::TestMenuDelegate {
   public:
    std::optional<SkColor> GetLabelColor(int command_id) const override {
      EXPECT_NE(1, command_id);
      return std::nullopt;
    }
  };
};

// Verifies AppendSubMenu() doesn't trigger calls to the delegate with the
// command being supplied. The delegate can be called after AppendSubMenu(),
// but not before.
TEST_F(MenuItemViewAccessTest, DontAskForFontsWhenAddingSubmenu) {
  menu_item_view()->AppendSubMenu(1, u"My Submenu");
}

using MenuItemViewA11yTest = MenuItemViewPaintUnitTest;

// A MenuItemView that has a submenu should open the submenu on kExpand and
// close the submenu on kCollapse.
TEST_F(MenuItemViewA11yTest, HandlesExpandCollapseActions) {
  MenuItemView* menu_item = menu_item_view()->AppendMenuItem(1, u"Menu Item");
  // On some platforms, the submenu is automatically opened when it's on the
  // first item. To avoid this, add it to a second item.
  MenuItemView* submenu = menu_item_view()->AppendSubMenu(2, u"SubMenu");
  menu_runner()->RunMenuAt(widget(), nullptr, gfx::Rect(),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kKeyboard);

  // Pre-conditions: An expandable submenu item.
  ASSERT_FALSE(menu_item->HasSubmenu());
  ASSERT_FALSE(menu_item->SubmenuIsShowing());
  ASSERT_TRUE(submenu->HasSubmenu());
  ASSERT_FALSE(submenu->SubmenuIsShowing());

  // Send an expand action to the menu item.
  ui::AXActionData expand_action_data;
  expand_action_data.action = ax::mojom::Action::kExpand;
  EXPECT_TRUE(submenu->HandleAccessibleAction(expand_action_data));
  EXPECT_TRUE(submenu->SubmenuIsShowing());

  // Send a collapse action to the menu item.
  ui::AXActionData collapse_action_data;
  collapse_action_data.action = ax::mojom::Action::kCollapse;
  EXPECT_TRUE(submenu->HandleAccessibleAction(collapse_action_data));
  EXPECT_FALSE(submenu->SubmenuIsShowing());
}

TEST_F(MenuItemViewA11yTest, AccessibleDefaultActionVerbs) {
  MenuItemView* normal = menu_item_view()->AppendMenuItem(1, u"Normal");
  MenuItemView* submenu = menu_item_view()->AppendSubMenu(2, u"Submenu");
  MenuItemView* title = menu_item_view()->AppendTitle(u"Title");

  ui::AXNodeData data;
  normal->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.GetDefaultActionVerb(), ax::mojom::DefaultActionVerb::kSelect);

  data = ui::AXNodeData();
  submenu->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.GetDefaultActionVerb(), ax::mojom::DefaultActionVerb::kOpen);

  data = ui::AXNodeData();
  title->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.GetDefaultActionVerb(), ax::mojom::DefaultActionVerb::kNone);

  normal->SetEnabled(false);
  data = ui::AXNodeData();
  normal->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.GetDefaultActionVerb(), ax::mojom::DefaultActionVerb::kNone);

  normal->SetEnabled(true);
  data = ui::AXNodeData();
  normal->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.GetDefaultActionVerb(), ax::mojom::DefaultActionVerb::kSelect);
}

TEST_F(MenuItemViewA11yTest, DefaultActionOpensSubmenu) {
  menu_item_view()->AppendMenuItem(1, u"Menu Item");
  MenuItemView* submenu = menu_item_view()->AppendSubMenu(2, u"SubMenu");
  menu_runner()->RunMenuAt(widget(), nullptr, gfx::Rect(),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kKeyboard);
  ASSERT_FALSE(submenu->SubmenuIsShowing());

  ui::AXActionData action_data;
  action_data.action = ax::mojom::Action::kDoDefault;
  EXPECT_TRUE(submenu->HandleAccessibleAction(action_data));
  EXPECT_TRUE(submenu->SubmenuIsShowing());
}

TEST_F(MenuItemViewA11yTest, AccessibleSelectedTest) {
  MenuItemView* item = menu_item_view();
  ui::AXNodeData data;
  item->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_TRUE(data.HasBoolAttribute(ax::mojom::BoolAttribute::kSelected));

  item->SetSelected(true);
  data = ui::AXNodeData();
  item->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_TRUE(data.GetBoolAttribute(ax::mojom::BoolAttribute::kSelected));

  item->SetSelected(false);
  data = ui::AXNodeData();
  item->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_FALSE(data.GetBoolAttribute(ax::mojom::BoolAttribute::kSelected));

  item->SetSelected(true);
  item->SetEnabled(false);
  data = ui::AXNodeData();
  item->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_FALSE(data.GetBoolAttribute(ax::mojom::BoolAttribute::kSelected));

  item->SetEnabled(true);
  item->SetVisible(false);
  data = ui::AXNodeData();
  item->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_FALSE(data.GetBoolAttribute(ax::mojom::BoolAttribute::kSelected));

  item->SetVisible(true);
  data = ui::AXNodeData();
  item->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_TRUE(data.GetBoolAttribute(ax::mojom::BoolAttribute::kSelected));
}

TEST_F(MenuItemViewA11yTest, AccessibleExpandedCollapsedState) {
  MenuItemView* non_submenu =
      menu_item_view()->AppendMenuItem(1, u"Item, not a submenu");
  MenuItemView* submenu = menu_item_view()->AppendSubMenu(1, u"Submenu");

  menu_runner()->RunMenuAt(widget(), nullptr, gfx::Rect(),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kKeyboard);

  // The non-submenu item should not have an expanded/collapsed state.
  ui::AXNodeData data;
  non_submenu->GetViewAccessibility().GetAccessibleNodeData(&data);

  EXPECT_FALSE(data.HasState(ax::mojom::State::kExpanded));
  EXPECT_FALSE(data.HasState(ax::mojom::State::kCollapsed));
  EXPECT_EQ(data.GetHasPopup(), ax::mojom::HasPopup::kNone);

  // The submenu item should have a collapsed state.
  data = ui::AXNodeData();
  submenu->GetViewAccessibility().GetAccessibleNodeData(&data);

  EXPECT_FALSE(data.HasState(ax::mojom::State::kExpanded));
  EXPECT_TRUE(data.HasState(ax::mojom::State::kCollapsed));
  EXPECT_EQ(data.GetHasPopup(), ax::mojom::HasPopup::kMenu);

  // The submenu item should have an expanded state after expanding.
  ui::AXActionData expand_action_data;
  expand_action_data.action = ax::mojom::Action::kExpand;
  submenu->HandleAccessibleAction(expand_action_data);

  data = ui::AXNodeData();
  submenu->GetViewAccessibility().GetAccessibleNodeData(&data);

  EXPECT_TRUE(data.HasState(ax::mojom::State::kExpanded));
  EXPECT_FALSE(data.HasState(ax::mojom::State::kCollapsed));
  EXPECT_EQ(data.GetHasPopup(), ax::mojom::HasPopup::kMenu);
}

TEST_F(MenuItemViewA11yTest, TooltipText) {
  const int id = 1000;
  const auto type = views::MenuItemView::Type::kNormal;
  const int index = 0;

  menu_item_view()->AddMenuItemAt(index, id, u"Custom", std::u16string(),
                                  std::u16string(), ui::ImageModel(),
                                  ui::ImageModel(), type, ui::NORMAL_SEPARATOR,
                                  std::nullopt, std::nullopt, std::nullopt);

  menu_item_view()->SetTooltip(u"Tooltip", id);
  EXPECT_EQ(menu_item_view()->GetMenuItemByID(id)->GetTooltipText(),
            u"Tooltip");
  EXPECT_EQ(menu_item_view()->GetMenuItemByID(id)->GetRenderedTooltipText(
                gfx::Point()),
            u"Tooltip");
}

TEST_F(MenuItemViewA11yTest, TooltipTextAccessibility) {
  const int id = 1000;
  const auto type = views::MenuItemView::Type::kNormal;
  const int index = 0;

  menu_item_view()->AddMenuItemAt(index, id, u"Custom", std::u16string(),
                                  std::u16string(), ui::ImageModel(),
                                  ui::ImageModel(), type, ui::NORMAL_SEPARATOR,
                                  std::nullopt, std::nullopt, std::nullopt);
  ui::AXNodeData data;

  menu_item_view()->SetTooltip(u"Tooltip", id);
  menu_item_view()
      ->GetMenuItemByID(id)
      ->GetViewAccessibility()
      .GetAccessibleNodeData(&data);
  EXPECT_EQ(menu_item_view()->GetMenuItemByID(id)->GetTooltipText(),
            u"Tooltip");
  // When no description is explicitly set, the tooltip should be used.
  EXPECT_EQ(data.GetString16Attribute(ax::mojom::StringAttribute::kDescription),
            u"Tooltip");
}

TEST_F(MenuItemViewA11yTest, ActionViewInterfaceTest) {
  MenuItemView* item = menu_item_view();
  std::unique_ptr<actions::ActionItem> action_item =
      actions::ActionItem::Builder()
          .SetText(u"Test Action Text")
          .SetEnabled(false)
          .SetVisible(false)
          .Build();

  item->GetActionViewInterface()->ActionItemChangedImpl(action_item.get());

  EXPECT_EQ(item->title(), u"Test Action Text");
  EXPECT_FALSE(item->GetEnabled());
  EXPECT_FALSE(item->GetVisible());
}

TEST_F(MenuItemViewA11yTest,
       AccessibleNamePreservesAmpersandsWhenMnemonicsDisabled) {
  MenuItemView* item_with_minor = menu_item_view()->AppendMenuItem(1, u"R&D");
  item_with_minor->SetMinorText(u"minor");
  item_with_minor->SetMayHaveMnemonics(false);
  EXPECT_TRUE(item_with_minor->GetViewAccessibility().GetCachedName().empty());

  MenuItemView* toggled_item = menu_item_view()->AppendMenuItem(2, u"Q&A");

  MenuItemView* double_amp_item = menu_item_view()->AppendMenuItem(3, u"AT&&T");
  double_amp_item->SetMayHaveMnemonics(false);

  MenuItemView* custom_name_item = menu_item_view()->AppendMenuItem(4, u"A&B");
  custom_name_item->GetViewAccessibility().SetName(u"Custom");
  custom_name_item->SetMayHaveMnemonics(false);

  menu_runner()->RunMenuAt(widget(), nullptr, gfx::Rect(),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kKeyboard);

  EXPECT_EQ(item_with_minor->GetViewAccessibility().GetCachedName(),
            u"R&D minor");
  EXPECT_EQ(double_amp_item->GetViewAccessibility().GetCachedName(), u"AT&&T");
  EXPECT_EQ(custom_name_item->GetViewAccessibility().GetCachedName(),
            u"Custom");

  // Disabling mnemonics after the accessible name is already cached refreshes
  // it to preserve literal '&'.
  EXPECT_EQ(toggled_item->GetViewAccessibility().GetCachedName(), u"QA");
  toggled_item->SetMayHaveMnemonics(false);
  EXPECT_EQ(toggled_item->GetViewAccessibility().GetCachedName(), u"Q&A");
}

TEST_F(MenuItemViewA11yTest, AccessibleNameStripsMnemonicsByDefault) {
  MenuItemView* mnemonic_item =
      menu_item_view()->AppendMenuItem(1, u"&Settings");
  mnemonic_item->SetMinorText(u"minor");
  MenuItemView* escaped_amp_item =
      menu_item_view()->AppendMenuItem(2, u"AT&&T");

  menu_runner()->RunMenuAt(widget(), nullptr, gfx::Rect(),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kKeyboard);

  EXPECT_EQ(mnemonic_item->GetViewAccessibility().GetCachedName(),
            u"Settings minor");
  EXPECT_EQ(escaped_amp_item->GetViewAccessibility().GetCachedName(), u"AT&T");
}

// An item bound to an ActionItem shows the action's text with its mnemonic
// marker, so the mnemonic works. The accessible name doesn't contain the
// marker.
TEST_F(MenuItemViewUnitTest, TitleIsActionItemTextWithMnemonic) {
  views::TestMenuItemView root_menu;
  MenuItemView* item = root_menu.AppendMenuItem(1);
  root_menu.set_has_mnemonics(true);
  std::unique_ptr<actions::ActionItem> action_item =
      actions::ActionItem::Builder().SetText(u"Settin&gs").Build();
  ActionViewController action_view_controller;
  action_view_controller.CreateActionViewRelationship(
      item, action_item->GetAsWeakPtr());

  EXPECT_EQ(item->title(), u"Settin&gs");
  if (MenuConfig::instance().use_mnemonics) {
    EXPECT_EQ('g', item->GetMnemonic());
  } else {
    EXPECT_EQ(0, item->GetMnemonic());
  }
  EXPECT_EQ(MenuItemView::GetAccessibleNameForMenuItem(
                item->title(), std::u16string(), std::nullopt),
            u"Settings");
}

// "&&" in an ActionItem's text shows a literal "&" and isn't used as a
// mnemonic.
TEST_F(MenuItemViewUnitTest, ActionItemTextWithAmpersandHasNoMnemonic) {
  views::TestMenuItemView root_menu;
  MenuItemView* item = root_menu.AppendMenuItem(1);
  root_menu.set_has_mnemonics(true);
  std::unique_ptr<actions::ActionItem> action_item =
      actions::ActionItem::Builder().SetText(u"AT&&T").Build();
  ActionViewController action_view_controller;
  action_view_controller.CreateActionViewRelationship(
      item, action_item->GetAsWeakPtr());

  EXPECT_EQ(item->title(), u"AT&&T");
  EXPECT_EQ(0, item->GetMnemonic());
  EXPECT_EQ(MenuItemView::GetAccessibleNameForMenuItem(
                item->title(), std::u16string(), std::nullopt),
            u"AT&T");
}

// The title keeps the mnemonic marker when the ActionItem changes.
TEST_F(MenuItemViewUnitTest, TitleKeepsMnemonicWhenActionItemChanges) {
  views::TestMenuItemView root_menu;
  MenuItemView* item = root_menu.AppendMenuItem(1);
  std::unique_ptr<actions::ActionItem> action_item =
      actions::ActionItem::Builder().SetText(u"Settin&gs").Build();
  ActionViewController action_view_controller;
  action_view_controller.CreateActionViewRelationship(
      item, action_item->GetAsWeakPtr());

  action_item->SetEnabled(false);

  EXPECT_FALSE(item->GetEnabled());
  EXPECT_EQ(item->title(), u"Settin&gs");

  action_item->SetText(u"&Options");

  EXPECT_EQ(item->title(), u"&Options");
}

}  // namespace views
