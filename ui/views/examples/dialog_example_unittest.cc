// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/dialog_example.h"

#include <memory>
#include <string>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/test/bind.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/point.h"
#include "ui/views/controls/button/checkbox.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/combobox/combobox.h"
#include "ui/views/controls/tabbed_pane/tabbed_pane.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/examples/example_base.h"
#include "ui/views/examples/example_descriptor.h"
#include "ui/views/examples/examples_window.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/window/dialog_delegate.h"

namespace views::examples {

namespace {

// An example to select instead of DialogExample, which destroys it.
class OtherExample : public ExampleBase {
 public:
  OtherExample() = default;

  // ExampleBase:
  void CreateExampleView(View* container) override {}
};

// A way to show a dialog in DialogExample: the mode (the index in the mode
// combobox) and the state of the Bubble and Persistent checkboxes.
struct DialogMode {
  const char* name;
  size_t mode_index;
  bool bubble;
  bool persistent;
};

// Indices in DialogExample's mode combobox.
constexpr size_t kModeless = static_cast<size_t>(ui::mojom::ModalType::kNone);
constexpr size_t kWindowModal =
    static_cast<size_t>(ui::mojom::ModalType::kWindow);
constexpr size_t kChildModal =
    static_cast<size_t>(ui::mojom::ModalType::kChild);
constexpr size_t kFakeModeless =
    static_cast<size_t>(ui::mojom::ModalType::kSystem) + 1;

}  // namespace

// Shows the examples window with DialogExample selected, so that the example
// is created and destroyed like in the app.
class DialogExampleTest : public ViewsTestBase {
 public:
  void SetUp() override {
    ViewsTestBase::SetUp();
    ExampleDescriptorVector examples;
    examples.push_back(MakeExampleDescriptor<DialogExample>(
        "Dialog",
        base::BindLambdaForTesting([this]() -> std::unique_ptr<ExampleBase> {
          auto example = std::make_unique<DialogExample>();
          example_ = example.get();
          return example;
        })));
    examples.push_back(MakeExampleDescriptor<OtherExample>("Other Example"));
    ShowExamplesWindow(base::DoNothing(), std::move(examples), GetContext(),
                       /*under_test=*/true);
    ASSERT_TRUE(GetExamplesWidget());
    // Tabs are sorted by name, so DialogExample is selected.
    ASSERT_TRUE(example_);
  }

  void TearDown() override {
    // The examples window is a singleton; close it so that later tests don't
    // just reactivate it.
    CloseExamplesWindow();
    ViewsTestBase::TearDown();
  }

 protected:
  // Destroys the example by selecting another one.
  void SelectOtherExample() {
    example_ = nullptr;
    GetTabbedPane()->SelectTabAt(1, /*animate=*/false);
  }

  // Closes the examples window, which also destroys the example.
  void CloseExamplesWindow() {
    example_ = nullptr;
    if (Widget* widget = GetExamplesWidget()) {
      widget->CloseNow();
    }
  }

  void SetMode(const DialogMode& mode) {
    example_->mode_->SetSelectedIndex(mode.mode_index);
    example_->bubble_->SetChecked(mode.bubble);
    example_->persistent_bubble_->SetChecked(mode.persistent);
  }

  // Presses the Show button and returns the widget of the new dialog.
  base::WeakPtr<Widget> PressShow() {
    test::ButtonTestApi(example_->show_)
        .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                    gfx::Point(), ui::EventTimeForNow(), 0, 0));
    return example_->dialog_widget_;
  }

  // Sets the title in the example, as if the user typed it.
  void SetTitle(const std::u16string& title) {
    example_->title_->SetText(title);
    example_->ContentsChanged(example_->title_, title);
  }

  DialogDelegate* GetOpenDialog() { return example_->GetOpenDialog(); }

 private:
  TabbedPane* GetTabbedPane() {
    // Widget::GetContentsView() returns the NonClientView for a window with a
    // frame, so use the delegate's contents view.
    View* contents_view =
        GetExamplesWidget()->widget_delegate()->GetContentsView();
    for (View* child : contents_view->children()) {
      if (auto* tabbed_pane = AsViewClass<TabbedPane>(child)) {
        return tabbed_pane;
      }
    }
    return nullptr;
  }

  // The example while it exists. Reset before the example is destroyed.
  raw_ptr<DialogExample> example_ = nullptr;
};

// Tests for each way of showing a dialog in which the examples window isn't
// blocked by the dialog on at least one platform, so that Show can be pressed
// again while a dialog is open.
class DialogExampleModeTest : public DialogExampleTest,
                              public testing::WithParamInterface<DialogMode> {};

// Pressing Show again closes the previous dialog, so that only one dialog is
// open at a time and the example always updates the open one.
TEST_P(DialogExampleModeTest, ShowTwiceKeepsOneDialog) {
  SetMode(GetParam());
  base::WeakPtr<Widget> first = PressShow();
  ASSERT_TRUE(first);

  base::WeakPtr<Widget> second = PressShow();
  EXPECT_FALSE(first);
  ASSERT_TRUE(second);
  EXPECT_FALSE(second->IsClosed());

  SetTitle(u"New title");
  EXPECT_EQ(u"New title", second->widget_delegate()->GetWindowTitle());
}

// The dialog is closed when the example is destroyed because another example
// is selected.
TEST_P(DialogExampleModeTest, SelectingOtherExampleClosesDialog) {
  SetMode(GetParam());
  base::WeakPtr<Widget> dialog = PressShow();
  ASSERT_TRUE(dialog);

  SelectOtherExample();
  EXPECT_FALSE(dialog);
}

// The dialog is closed when the examples window is closed, including a dialog
// that isn't owned by the window ("Fake Modeless").
TEST_P(DialogExampleModeTest, ClosingWindowClosesDialog) {
  SetMode(GetParam());
  base::WeakPtr<Widget> dialog = PressShow();
  ASSERT_TRUE(dialog);

  CloseExamplesWindow();
  EXPECT_FALSE(dialog);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    DialogExampleModeTest,
    testing::Values(DialogMode{"Modeless", kModeless, /*bubble=*/false,
                               /*persistent=*/false},
                    DialogMode{"ModelessPersistentBubble", kModeless,
                               /*bubble=*/true,
                               /*persistent=*/true},
                    DialogMode{"ChildModalPersistentBubble", kChildModal,
                               /*bubble=*/true,
                               /*persistent=*/true},
                    DialogMode{"WindowModal", kWindowModal, /*bubble=*/false,
                               /*persistent=*/false},
                    DialogMode{"FakeModeless", kFakeModeless, /*bubble=*/false,
                               /*persistent=*/false}),
    [](const testing::TestParamInfo<DialogMode>& info) {
      return std::string(info.param.name);
    });

// Showing a new dialog right after accepting the previous one, which is still
// closing, works.
TEST_F(DialogExampleTest, ShowAfterAccept) {
  SetMode({"Modeless", kModeless, /*bubble=*/false, /*persistent=*/false});
  base::WeakPtr<Widget> first = PressShow();
  ASSERT_TRUE(first);

  // Accepting closes the dialog asynchronously.
  GetOpenDialog()->AcceptDialog();
  EXPECT_FALSE(GetOpenDialog());

  base::WeakPtr<Widget> second = PressShow();
  EXPECT_FALSE(first);
  ASSERT_TRUE(second);
  EXPECT_TRUE(GetOpenDialog());
}

}  // namespace views::examples
