// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/label_example.h"

#include <memory>

#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/text_constants.h"
#include "ui/views/controls/button/checkbox.h"
#include "ui/views/controls/combobox/combobox.h"
#include "ui/views/controls/label.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/combobox_test_api.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace views::examples {

class LabelExampleTest : public ViewsTestBase {
 public:
  void SetUp() override {
    ViewsTestBase::SetUp();
    widget_ = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
    View* container = widget_->SetContentsView(std::make_unique<View>());
    example_ = std::make_unique<LabelExample>();
    example_->CreateExampleView(container);
  }

  void TearDown() override {
    // Destroy the example first; it unregisters itself from views owned by
    // the widget.
    example_.reset();
    widget_.reset();
    ViewsTestBase::TearDown();
  }

 protected:
  // Selects `elide_behavior` in the "Elide Behavior" combobox, as the user
  // would. The combobox items are in gfx::ElideBehavior order.
  void SelectElideBehavior(gfx::ElideBehavior elide_behavior) {
    test::ComboboxTestApi(example_->elide_behavior_)
        .PerformActionAt(static_cast<int>(elide_behavior));
    ASSERT_EQ(elide_behavior, custom_label()->GetElideBehavior());
  }

  // Clicks `checkbox`, as the user would.
  void Click(Checkbox* checkbox) {
    test::ButtonTestApi(checkbox).NotifyDefaultMouseClick();
  }

  Checkbox* multiline() { return example_->multiline_; }
  Checkbox* selectable() { return example_->selectable_; }
  Label* custom_label() { return example_->custom_label_; }

 private:
  std::unique_ptr<Widget> widget_;
  std::unique_ptr<LabelExample> example_;
};

// Both checkboxes are usable with the initial "No Elide" behavior.
TEST_F(LabelExampleTest, InitialState) {
  EXPECT_EQ(gfx::NO_ELIDE, custom_label()->GetElideBehavior());
  EXPECT_TRUE(multiline()->GetEnabled());
  EXPECT_FALSE(multiline()->GetChecked());
  EXPECT_TRUE(selectable()->GetEnabled());
  EXPECT_FALSE(selectable()->GetChecked());
}

struct ElideBehaviorTestCase {
  gfx::ElideBehavior elide_behavior;
  bool multiline_allowed;
  bool selection_allowed;
};

constexpr ElideBehaviorTestCase kElideBehaviorTestCases[] = {
    {gfx::NO_ELIDE, true, true},     {gfx::TRUNCATE, false, true},
    {gfx::ELIDE_HEAD, false, false}, {gfx::ELIDE_MIDDLE, false, false},
    {gfx::ELIDE_TAIL, true, true},   {gfx::ELIDE_EMAIL, false, false},
    {gfx::FADE_TAIL, false, true},
};

// Multiline labels only support "No Elide" and "Elide Tail". Selecting any
// other elide behavior unchecks and disables the "Multiline" checkbox, and
// turns off multiline on the label.
TEST_F(LabelExampleTest, MultilineOnlyAllowedForNoElideAndElideTail) {
  for (const auto& test_case : kElideBehaviorTestCases) {
    SCOPED_TRACE(testing::Message()
                 << "elide_behavior=" << test_case.elide_behavior);
    // Start each case from "No Elide" with multiline turned on.
    SelectElideBehavior(gfx::NO_ELIDE);
    if (!multiline()->GetChecked()) {
      Click(multiline());
    }
    ASSERT_TRUE(custom_label()->GetMultiLine());

    SelectElideBehavior(test_case.elide_behavior);
    EXPECT_EQ(test_case.multiline_allowed, multiline()->GetEnabled());
    EXPECT_EQ(test_case.multiline_allowed, multiline()->GetChecked());
    EXPECT_EQ(test_case.multiline_allowed, custom_label()->GetMultiLine());
  }
}

// Selection is broken for elide behaviors that remove text from the beginning
// or middle of the string (crbug.com/1085014). Selecting one of them unchecks
// and disables the "Selectable" checkbox, and turns off selection on the
// label.
TEST_F(LabelExampleTest, SelectionNotAllowedForHeadMiddleAndEmailEliding) {
  for (const auto& test_case : kElideBehaviorTestCases) {
    SCOPED_TRACE(testing::Message()
                 << "elide_behavior=" << test_case.elide_behavior);
    // Start each case from "No Elide" with selection turned on.
    SelectElideBehavior(gfx::NO_ELIDE);
    if (!selectable()->GetChecked()) {
      Click(selectable());
    }
    ASSERT_TRUE(custom_label()->GetSelectable());

    SelectElideBehavior(test_case.elide_behavior);
    EXPECT_EQ(test_case.selection_allowed, selectable()->GetEnabled());
    EXPECT_EQ(test_case.selection_allowed, selectable()->GetChecked());
    EXPECT_EQ(test_case.selection_allowed, custom_label()->GetSelectable());
  }
}

// Switching back to an elide behavior that supports multiline and selection
// re-enables the checkboxes, but leaves them unchecked.
TEST_F(LabelExampleTest, CheckboxesReenabledAfterSwitchingBack) {
  Click(multiline());
  Click(selectable());
  SelectElideBehavior(gfx::ELIDE_MIDDLE);
  ASSERT_FALSE(multiline()->GetEnabled());
  ASSERT_FALSE(selectable()->GetEnabled());

  SelectElideBehavior(gfx::NO_ELIDE);
  EXPECT_TRUE(multiline()->GetEnabled());
  EXPECT_FALSE(multiline()->GetChecked());
  EXPECT_FALSE(custom_label()->GetMultiLine());
  EXPECT_TRUE(selectable()->GetEnabled());
  EXPECT_FALSE(selectable()->GetChecked());
  EXPECT_FALSE(custom_label()->GetSelectable());

  // The re-enabled checkboxes work again.
  Click(multiline());
  EXPECT_TRUE(custom_label()->GetMultiLine());
  Click(selectable());
  EXPECT_TRUE(custom_label()->GetSelectable());
}

}  // namespace views::examples
