// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/examples_window.h"

#include <algorithm>
#include <memory>
#include <set>
#include <string>
#include <utility>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/base_i18n_switches.h"
#include "base/i18n/rtl.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/actions/actions.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/native_theme/native_theme.h"
#include "ui/views/controls/button/checkbox.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/tabbed_pane/tabbed_pane.h"
#include "ui/views/examples/actions_example.h"
#include "ui/views/examples/create_examples.h"
#include "ui/views/examples/example_base.h"
#include "ui/views/examples/example_descriptor.h"
#include "ui/views/examples/examples_action_id.h"
#include "ui/views/examples/examples_window_internal.h"
#include "ui/views/examples/grit/views_examples_resources.h"
#include "ui/views/examples/label_example.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/window/dialog_delegate.h"

namespace views::examples::internal {

TEST(ExamplesWindowTest, InitialWindowSizeLandscape) {
  // Height is 60% of the work area height, width keeps a 4:3 ratio.
  EXPECT_EQ(gfx::Size(825, 619),
            GetInitialWindowSize(gfx::Rect(0, 0, 1920, 1032)));
  EXPECT_EQ(gfx::Size(1280, 960),
            GetInitialWindowSize(gfx::Rect(0, 0, 2560, 1600)));
}

TEST(ExamplesWindowTest, InitialWindowSizeUltraWide) {
  EXPECT_EQ(gfx::Size(1120, 840),
            GetInitialWindowSize(gfx::Rect(0, 0, 3440, 1400)));
}

TEST(ExamplesWindowTest, InitialWindowSizePortrait) {
  // Width is 60% of the work area width, height keeps a 4:3 ratio.
  EXPECT_EQ(gfx::Size(1296, 972),
            GetInitialWindowSize(gfx::Rect(0, 0, 2160, 3840)));
}

TEST(ExamplesWindowTest, InitialWindowSizeSquareIsTreatedAsPortrait) {
  EXPECT_EQ(gfx::Size(900, 675),
            GetInitialWindowSize(gfx::Rect(0, 0, 1500, 1500)));
}

TEST(ExamplesWindowTest, InitialWindowSizeIsNeverSmallerThanMinimum) {
  // Landscape: 60% of 700 = 420 high, 560 wide.
  EXPECT_EQ(kMinimumInitialSize,
            GetInitialWindowSize(gfx::Rect(0, 0, 1024, 700)));
  // Portrait: 60% of 1080 = 648 wide, 486 high.
  EXPECT_EQ(kMinimumInitialSize,
            GetInitialWindowSize(gfx::Rect(0, 0, 1080, 1872)));
}

TEST(ExamplesWindowTest, InitialWindowSizeIgnoresWorkAreaOrigin) {
  EXPECT_EQ(GetInitialWindowSize(gfx::Rect(0, 0, 1920, 1032)),
            GetInitialWindowSize(gfx::Rect(1920, 48, 1920, 1032)));
}

TEST(ExamplesWindowTest, BuildRestartCommandLineEnablesRTL) {
  base::CommandLine current(
      base::FilePath(FILE_PATH_LITERAL("views_examples")));
  current.AppendSwitchASCII("enable-examples", "Button,Label");

  const base::FilePath exe_path(
      FILE_PATH_LITERAL("/path/to/out/views_examples"));
  const base::CommandLine restarted =
      BuildRestartCommandLine(current, exe_path, /*enable_rtl=*/true);

  EXPECT_EQ(exe_path, restarted.GetProgram());
  EXPECT_EQ("Button,Label", restarted.GetSwitchValueASCII("enable-examples"));
  EXPECT_EQ(switches::kForceDirectionRTL,
            restarted.GetSwitchValueASCII(switches::kForceUIDirection));
}

TEST(ExamplesWindowTest, BuildRestartCommandLineReplacesExistingDirection) {
  base::CommandLine current(
      base::FilePath(FILE_PATH_LITERAL("/path/to/views_examples")));
  current.AppendSwitchASCII(switches::kForceUIDirection,
                            switches::kForceDirectionRTL);

  const base::CommandLine restarted =
      BuildRestartCommandLine(current, base::FilePath(), /*enable_rtl=*/false);

  EXPECT_EQ(current.GetProgram(), restarted.GetProgram());
  EXPECT_EQ(switches::kForceDirectionLTR,
            restarted.GetSwitchValueASCII(switches::kForceUIDirection));
}

}  // namespace views::examples::internal

namespace views::examples {

using ExampleDescriptorsTest = ViewsTestBase;

// A minimal example for tests.
class TestExample : public ExampleBase {
 public:
  TestExample() = default;

  // ExampleBase:
  void CreateExampleView(View* container) override {}
};

// Every example has a non-empty, unique title.
TEST_F(ExampleDescriptorsTest, TitlesAreUnique) {
  std::set<std::string> titles;
  for (const ExampleDescriptor& descriptor : CreateExampleDescriptors()) {
    const std::string title = descriptor.title.Get();
    EXPECT_FALSE(title.empty());
    EXPECT_TRUE(titles.insert(title).second)
        << "Duplicate example title: " << title;
  }
}

// MakeExampleDescriptor() accepts the message ID of the title.
TEST_F(ExampleDescriptorsTest, MakeExampleDescriptorUsesMessageId) {
  const ExampleDescriptor descriptor =
      MakeExampleDescriptor<LabelExample>(IDS_LABEL_SELECT_LABEL);
  EXPECT_EQ(l10n_util::GetStringUTF8(IDS_LABEL_SELECT_LABEL),
            descriptor.title.Get());
}

// MakeExampleDescriptor() accepts the title itself.
TEST_F(ExampleDescriptorsTest, MakeExampleDescriptorUsesString) {
  const ExampleDescriptor descriptor =
      MakeExampleDescriptor<TestExample>("Test Example");
  EXPECT_EQ("Test Example", descriptor.title.Get());
}

// MakeExampleDescriptor() uses the given factory instead of the default one.
TEST_F(ExampleDescriptorsTest, MakeExampleDescriptorUsesCustomFactory) {
  int calls = 0;
  const ExampleDescriptor descriptor = MakeExampleDescriptor<TestExample>(
      "Test Example",
      base::BindLambdaForTesting([&]() -> std::unique_ptr<ExampleBase> {
        ++calls;
        return std::make_unique<TestExample>();
      }));
  EXPECT_TRUE(descriptor.create_fn.Run());
  EXPECT_EQ(1, calls);
}

// Examples must be able to be created again after being destroyed (e.g. to
// reset them).
TEST_F(ExampleDescriptorsTest, ExamplesCanBeCreatedAgain) {
  for (const ExampleDescriptor& descriptor : CreateExampleDescriptors()) {
    SCOPED_TRACE(descriptor.title.Get());
    std::unique_ptr<ExampleBase> example = descriptor.create_fn.Run();
    ASSERT_TRUE(example);
    // Never keep two instances of the same example alive at once.
    example.reset();
    example = descriptor.create_fn.Run();
    ASSERT_TRUE(example);
  }
}

namespace {

// Returns how many actions with `action_id` are registered in the global
// ActionManager.
int CountActions(actions::ActionId action_id) {
  actions::ActionItemVector items;
  actions::ActionManager::Get().GetActions(items, nullptr);
  return std::ranges::count_if(items, [action_id](actions::ActionItem* item) {
    return item->GetActionId() == action_id;
  });
}

}  // namespace

// ActionsExample removes its actions from the global ActionManager when it's
// destroyed, so re-creating it doesn't duplicate them. Checks an action from
// each of the example's two root action trees.
TEST_F(ExampleDescriptorsTest, ActionsExampleRemovesItsActions) {
  for (int i = 0; i < 2; ++i) {
    SCOPED_TRACE(i);
    auto example = std::make_unique<ActionsExample>();
    EXPECT_EQ(1, CountActions(kActionTest1));
    EXPECT_EQ(1, CountActions(kActionCreateControl));
  }
  EXPECT_EQ(0, CountActions(kActionTest1));
  EXPECT_EQ(0, CountActions(kActionCreateControl));
}

class ExamplesWindowLazyLoadTest : public ViewsTestBase {
 public:
  void SetUp() override {
    ViewsTestBase::SetUp();
    // The test environment uses zero-duration animations, but some examples
    // (e.g. AnimationExample) start repeating animations, which aren't
    // supported with a zero duration.
    normal_duration_mode_ =
        std::make_unique<gfx::ScopedAnimationDurationScaleMode>(
            gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  }

  void TearDown() override {
    // The examples window is a singleton; close it so that later tests don't
    // just reactivate it.
    if (Widget* widget = GetExamplesWidget()) {
      widget->CloseNow();
    }
    normal_duration_mode_.reset();
    ViewsTestBase::TearDown();
  }

 protected:
  void ShowWindow(ExampleDescriptorVector examples) {
    ShowExamplesWindow(base::DoNothing(), std::move(examples), GetContext(),
                       /*under_test=*/true);
    ASSERT_TRUE(GetExamplesWidget());
  }

  // Returns the first direct child of the window's contents view of type `T`.
  template <typename T>
  T* GetContentsChild() {
    // Widget::GetContentsView() returns the NonClientView for a window with a
    // frame, so use the delegate's contents view.
    View* contents_view =
        GetExamplesWidget()->widget_delegate()->GetContentsView();
    for (View* child : contents_view->children()) {
      if (auto* view = AsViewClass<T>(child)) {
        return view;
      }
    }
    return nullptr;
  }

  TabbedPane* GetTabbedPane() { return GetContentsChild<TabbedPane>(); }

  // The status area at the bottom of the window.
  Label* GetStatusLabel() { return GetContentsChild<Label>(); }

  Checkbox* FindCheckbox(const std::u16string& label) {
    return FindCheckboxInTree(
        GetExamplesWidget()->widget_delegate()->GetContentsView(), label);
  }

  void ClickCheckbox(Checkbox* checkbox) {
    views::test::ButtonTestApi(checkbox).NotifyClick(ui::MouseEvent(
        ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
        base::TimeTicks(), ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON));
  }

  // Returns whether the example in tab `index` has been created. The tab
  // contents only have a child while the example is realized.
  bool IsRealized(size_t index) {
    return !GetTabbedPane()->GetTabContents(index)->children().empty();
  }

 private:
  static Checkbox* FindCheckboxInTree(View* root, const std::u16string& label) {
    if (auto* checkbox = AsViewClass<Checkbox>(root);
        checkbox && checkbox->GetText() == label) {
      return checkbox;
    }
    for (View* child : root->children()) {
      if (Checkbox* found = FindCheckboxInTree(child, label)) {
        return found;
      }
    }
    return nullptr;
  }

  std::unique_ptr<gfx::ScopedAnimationDurationScaleMode> normal_duration_mode_;
};

// Only the selected example exists: it is created when its tab is selected and
// destroyed when another tab is selected.
TEST_F(ExamplesWindowLazyLoadTest, OnlySelectedExampleExists) {
  ASSERT_NO_FATAL_FAILURE(ShowWindow(CreateExampleDescriptors()));
  TabbedPane* tabbed_pane = GetTabbedPane();
  ASSERT_TRUE(tabbed_pane);
  const size_t tab_count = tabbed_pane->GetTabCount();
  ASSERT_GT(tab_count, 2u);
  ASSERT_EQ(0u, tabbed_pane->GetSelectedTabIndex());

  auto expect_only_realized = [&](size_t selected) {
    for (size_t i = 0; i < tab_count; ++i) {
      EXPECT_EQ(i == selected, IsRealized(i))
          << "Tab " << i << ", selected " << selected;
    }
    // The tab contents hold exactly one container with the example.
    EXPECT_EQ(1u, tabbed_pane->GetTabContents(selected)->children().size());
  };
  expect_only_realized(0);

  // Selecting another tab destroys the previous example and creates the new
  // one; selecting the first tab again re-creates its example. A couple of
  // tabs is enough; creating every example's views is covered by
  // EveryExampleCanBeSelected.
  tabbed_pane->SelectTabAt(2, /*animate=*/false);
  expect_only_realized(2);
  tabbed_pane->SelectTabAt(0, /*animate=*/false);
  expect_only_realized(0);
}

// Every example can create its views, i.e. CreateExampleView() succeeds, and
// lay them out.
TEST_F(ExamplesWindowLazyLoadTest, EveryExampleCanBeSelected) {
  ASSERT_NO_FATAL_FAILURE(ShowWindow(CreateExampleDescriptors()));
  TabbedPane* tabbed_pane = GetTabbedPane();
  ASSERT_TRUE(tabbed_pane);
  for (size_t i = 0; i < tabbed_pane->GetTabCount(); ++i) {
    SCOPED_TRACE(base::UTF16ToUTF8(tabbed_pane->GetTabAt(i)->GetTitleText()));
    tabbed_pane->SelectTabAt(i, /*animate=*/false);
    EXPECT_TRUE(IsRealized(i));
    GetExamplesWidget()->LayoutRootViewIfNecessary();
  }
}

TEST_F(ExamplesWindowLazyLoadTest, EmptyExampleList) {
  ASSERT_NO_FATAL_FAILURE(ShowWindow(ExampleDescriptorVector()));
  TabbedPane* tabbed_pane = GetTabbedPane();
  ASSERT_TRUE(tabbed_pane);
  EXPECT_EQ(0u, tabbed_pane->GetTabCount());
}

// ActionsExample can be unselected and selected again. Unselecting it destroys
// the example, which removes its actions, before its views (e.g. the combobox
// that lists the actions).
TEST_F(ExamplesWindowLazyLoadTest, ActionsExampleCanBeSelectedAgain) {
  ExampleDescriptorVector examples;
  examples.push_back(MakeExampleDescriptor<ActionsExample>("Actions"));
  examples.push_back(MakeExampleDescriptor<TestExample>("Test Example"));
  ASSERT_NO_FATAL_FAILURE(ShowWindow(std::move(examples)));
  TabbedPane* tabbed_pane = GetTabbedPane();
  ASSERT_TRUE(tabbed_pane);
  // Tabs are sorted by name, so ActionsExample is selected.
  ASSERT_EQ(u"Actions", tabbed_pane->GetTabAt(0)->GetTitleText());
  ASSERT_EQ(0u, tabbed_pane->GetSelectedTabIndex());
  EXPECT_EQ(1, CountActions(kActionTest1));
  EXPECT_EQ(1, CountActions(kActionCreateControl));

  tabbed_pane->SelectTabAt(1, /*animate=*/false);
  EXPECT_FALSE(IsRealized(0));
  EXPECT_EQ(0, CountActions(kActionTest1));
  EXPECT_EQ(0, CountActions(kActionCreateControl));

  tabbed_pane->SelectTabAt(0, /*animate=*/false);
  EXPECT_TRUE(IsRealized(0));
  EXPECT_EQ(1, CountActions(kActionTest1));
  EXPECT_EQ(1, CountActions(kActionCreateControl));
}

// Widgets opened by an example (e.g. dialogs) are closed when another example
// is selected, so that they don't outlive the example.
TEST_F(ExamplesWindowLazyLoadTest,
       OwnedWidgetsAreClosedWhenExampleIsUnselected) {
  ExampleDescriptorVector examples;
  examples.push_back(MakeExampleDescriptor<TestExample>("Test Example"));
  examples.push_back(MakeExampleDescriptor<TestExample>("Second Test Example"));
  ASSERT_NO_FATAL_FAILURE(ShowWindow(std::move(examples)));
  TabbedPane* tabbed_pane = GetTabbedPane();
  ASSERT_TRUE(tabbed_pane);
  ASSERT_EQ(0u, tabbed_pane->GetSelectedTabIndex());

  // A widget opened by the selected example, owned by the examples window.
  Widget::InitParams params = CreateParamsForTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_POPUP);
  params.parent = GetExamplesWidget()->GetNativeView();
  params.bounds = gfx::Rect(0, 0, 100, 100);
  std::unique_ptr<Widget> owned_widget = CreateTestWidget(std::move(params));
  owned_widget->Show();
  ASSERT_FALSE(owned_widget->IsClosed());

  tabbed_pane->SelectTabAt(1, /*animate=*/false);
  EXPECT_TRUE(owned_widget->IsClosed());
}

namespace {

// An example that prints a status when it's destroyed, e.g. like an example
// that reports closing its dialog.
class StatusOnCloseExample : public ExampleBase {
 public:
  StatusOnCloseExample() = default;
  ~StatusOnCloseExample() override { PrintStatus("Closed"); }

  // ExampleBase:
  void CreateExampleView(View* container) override {}
};

}  // namespace

// A status printed while the previous example is destroyed (e.g. when its
// dialog is closed) doesn't remain after switching tabs.
TEST_F(ExamplesWindowLazyLoadTest, StatusIsClearedAfterSwitchingTabs) {
  ExampleDescriptorVector examples;
  examples.push_back(MakeExampleDescriptor<TestExample>("Test Example"));
  examples.push_back(
      MakeExampleDescriptor<StatusOnCloseExample>("Status On Close Example"));
  ASSERT_NO_FATAL_FAILURE(ShowWindow(std::move(examples)));
  TabbedPane* tabbed_pane = GetTabbedPane();
  ASSERT_TRUE(tabbed_pane);
  Label* status_label = GetStatusLabel();
  ASSERT_TRUE(status_label);
  // Tabs are sorted by name, so the status example is selected.
  ASSERT_EQ(u"Status On Close Example",
            tabbed_pane->GetTabAt(0)->GetTitleText());
  ASSERT_EQ(0u, tabbed_pane->GetSelectedTabIndex());

  // Switching away destroys the status example, which prints a status.
  tabbed_pane->SelectTabAt(1, /*animate=*/false);
  EXPECT_TRUE(status_label->GetText().empty());
}

// Showing a status doesn't change the size of the example area, so it doesn't
// lay out the example again.
TEST_F(ExamplesWindowLazyLoadTest, StatusDoesntResizeExample) {
  ExampleDescriptorVector examples;
  examples.push_back(MakeExampleDescriptor<TestExample>("Test Example"));
  ASSERT_NO_FATAL_FAILURE(ShowWindow(std::move(examples)));
  TabbedPane* tabbed_pane = GetTabbedPane();
  ASSERT_TRUE(tabbed_pane);
  GetExamplesWidget()->LayoutRootViewIfNecessary();
  const gfx::Rect example_bounds = tabbed_pane->GetTabContents(0)->bounds();
  ASSERT_FALSE(example_bounds.IsEmpty());
  EXPECT_GT(GetStatusLabel()->height(), 0);

  PrintStatus("Status");
  GetExamplesWidget()->LayoutRootViewIfNecessary();
  EXPECT_EQ(u"Status", GetStatusLabel()->GetText());
  EXPECT_EQ(example_bounds, tabbed_pane->GetTabContents(0)->bounds());
}

TEST_F(ExamplesWindowLazyLoadTest,
       DarkModeCheckboxTogglesPreferredColorScheme) {
  ASSERT_NO_FATAL_FAILURE(ShowWindow(ExampleDescriptorVector()));
  Checkbox* checkbox =
      FindCheckbox(l10n_util::GetStringUTF16(IDS_EXAMPLES_DARK_MODE_CHECKBOX));
  ASSERT_TRUE(checkbox);

  ui::NativeTheme* native_theme = checkbox->GetNativeTheme();
  ASSERT_TRUE(native_theme);
  const ui::NativeTheme::PreferredColorScheme initial_scheme =
      native_theme->preferred_color_scheme();
  base::ScopedClosureRunner restore_scheme(base::BindLambdaForTesting([&]() {
    native_theme->set_preferred_color_scheme(initial_scheme);
    native_theme->NotifyOnNativeThemeUpdated();
  }));

  const bool initially_dark =
      initial_scheme == ui::NativeTheme::PreferredColorScheme::kDark;
  EXPECT_EQ(initially_dark, checkbox->GetChecked());

  ClickCheckbox(checkbox);
  EXPECT_EQ(initially_dark ? ui::NativeTheme::PreferredColorScheme::kLight
                           : ui::NativeTheme::PreferredColorScheme::kDark,
            native_theme->preferred_color_scheme());

  ClickCheckbox(checkbox);
  EXPECT_EQ(initially_dark ? ui::NativeTheme::PreferredColorScheme::kDark
                           : ui::NativeTheme::PreferredColorScheme::kLight,
            native_theme->preferred_color_scheme());
}

TEST_F(ExamplesWindowLazyLoadTest,
       RTLCheckboxCancelAndCloseRevertCheckedState) {
  ASSERT_NO_FATAL_FAILURE(ShowWindow(ExampleDescriptorVector()));
  Checkbox* checkbox =
      FindCheckbox(l10n_util::GetStringUTF16(IDS_EXAMPLES_RTL_CHECKBOX));
  ASSERT_TRUE(checkbox);

  const bool initial_rtl = base::i18n::IsRTL();
  EXPECT_EQ(initial_rtl, checkbox->GetChecked());

  // Canceling the confirmation dialog reverts the checkbox state.
  ClickCheckbox(checkbox);
  EXPECT_NE(initial_rtl, checkbox->GetChecked());
  Widget::Widgets owned_widgets =
      Widget::GetAllOwnedWidgets(GetExamplesWidget()->GetNativeView());
  ASSERT_EQ(1u, owned_widgets.size());
  Widget* dialog_widget = *owned_widgets.begin();
  ASSERT_TRUE(dialog_widget->widget_delegate()->AsDialogDelegate());
  {
    views::test::WidgetDestroyedWaiter waiter(dialog_widget);
    dialog_widget->widget_delegate()->AsDialogDelegate()->CancelDialog();
    waiter.Wait();
  }
  EXPECT_EQ(initial_rtl, checkbox->GetChecked());

  // Closing the confirmation dialog also reverts the checkbox state.
  ClickCheckbox(checkbox);
  EXPECT_NE(initial_rtl, checkbox->GetChecked());
  owned_widgets =
      Widget::GetAllOwnedWidgets(GetExamplesWidget()->GetNativeView());
  ASSERT_EQ(1u, owned_widgets.size());
  dialog_widget = *owned_widgets.begin();
  {
    views::test::WidgetDestroyedWaiter waiter(dialog_widget);
    dialog_widget->CloseWithReason(Widget::ClosedReason::kCloseButtonClicked);
    waiter.Wait();
  }
  EXPECT_EQ(initial_rtl, checkbox->GetChecked());
}

}  // namespace views::examples
