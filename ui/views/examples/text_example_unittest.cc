// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/text_example.h"

#include <memory>

#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/canvas.h"
#include "ui/views/controls/button/checkbox.h"
#include "ui/views/controls/combobox/combobox.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/combobox_test_api.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace views::examples {

class TextExampleTest : public ViewsTestBase {
 public:
  void SetUp() override {
    ViewsTestBase::SetUp();
    widget_ = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
    View* container = widget_->SetContentsView(std::make_unique<View>());
    example_ = std::make_unique<TextExample>();
    example_->CreateExampleView(container);
  }

  void TearDown() override {
    example_.reset();
    widget_.reset();
    ViewsTestBase::TearDown();
  }

 protected:
  // Selects "Elide" (index 0) or "No Elide" (index 1), as the user would.
  void SelectEliding(int index) {
    test::ComboboxTestApi(example_->eliding_cb_for_testing())
        .PerformActionAt(index);
  }

  void ClickMultiline() {
    test::ButtonTestApi(example_->multiline_checkbox_for_testing())
        .NotifyDefaultMouseClick();
  }

  int GetTextFlags() const { return example_->GetTextFlagsForTesting(); }

 private:
  std::unique_ptr<Widget> widget_;
  std::unique_ptr<TextExample> example_;
};

// "No Elide" draws the text with `gfx::Canvas::NO_ELLIPSIS`, and "Elide" draws
// it without, keeping the other flags.
TEST_F(TextExampleTest, ElidingSetsNoEllipsis) {
  EXPECT_FALSE(GetTextFlags() & gfx::Canvas::NO_ELLIPSIS);
  ClickMultiline();
  ASSERT_TRUE(GetTextFlags() & gfx::Canvas::MULTI_LINE);

  SelectEliding(1);
  EXPECT_TRUE(GetTextFlags() & gfx::Canvas::NO_ELLIPSIS);
  EXPECT_TRUE(GetTextFlags() & gfx::Canvas::MULTI_LINE);

  SelectEliding(0);
  EXPECT_FALSE(GetTextFlags() & gfx::Canvas::NO_ELLIPSIS);
  EXPECT_TRUE(GetTextFlags() & gfx::Canvas::MULTI_LINE);
}

}  // namespace views::examples
