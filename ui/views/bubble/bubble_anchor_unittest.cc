// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/bubble/bubble_anchor.h"

#include <memory>
#include <string>

#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_test_util.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget_utils.h"

namespace views {

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kButtonElementId);

class BubbleAnchorTest : public ViewsTestBase {
 public:
  void SetUp() override {
    ViewsTestBase::SetUp();
    widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    widget_->Show();

    button_ = widget_->SetContentsView(std::make_unique<views::LabelButton>(
        views::Button::PressedCallback(), std::u16string()));
    button_->SetProperty(views::kElementIdentifierKey, kButtonElementId);
    button_->SetVisible(true);
  }

  void TearDown() override {
    button_ = nullptr;
    widget_.reset();
    ViewsTestBase::TearDown();
  }

 protected:
  std::unique_ptr<views::Widget> widget_;
  raw_ptr<views::LabelButton> button_ = nullptr;
};

TEST_F(BubbleAnchorTest, Default) {
  BubbleAnchor anchor;
  EXPECT_TRUE(anchor.IsNull());
  EXPECT_EQ(nullptr, anchor.GetIfView());
  EXPECT_EQ(nullptr, anchor.GetIfElement());
}

TEST_F(BubbleAnchorTest, View) {
  BubbleAnchor anchor(button_);
  EXPECT_FALSE(anchor.IsNull());
  EXPECT_EQ(button_, anchor.GetIfView());
  EXPECT_EQ(nullptr, anchor.GetIfElement());
}

TEST_F(BubbleAnchorTest, NullView) {
  views::View* null_view = nullptr;
  BubbleAnchor anchor(null_view);
  EXPECT_TRUE(anchor.IsNull());
  EXPECT_EQ(nullptr, anchor.GetIfView());
  EXPECT_EQ(nullptr, anchor.GetIfElement());
}

TEST_F(BubbleAnchorTest, TrackedElement) {
  ui::TrackedElement* button_element =
      views::ElementTrackerViews::GetInstance()->GetElementForView(button_);
  ASSERT_TRUE(button_element);
  BubbleAnchor anchor(button_element);
  EXPECT_FALSE(anchor.IsNull());
  EXPECT_EQ(nullptr, anchor.GetIfView());
  EXPECT_EQ(button_element, anchor.GetIfElement());
}

TEST_F(BubbleAnchorTest, NullTrackedElement) {
  ui::TrackedElement* null_element = nullptr;
  BubbleAnchor anchor(null_element);
  EXPECT_TRUE(anchor.IsNull());
  EXPECT_EQ(nullptr, anchor.GetIfView());
  EXPECT_EQ(nullptr, anchor.GetIfElement());
}

TEST_F(BubbleAnchorTest, IsSameAnchor) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOtherButtonElementId);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTestElementId1);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTestElementId2);

  auto other_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  other_widget->Show();
  views::LabelButton* other_button =
      other_widget->SetContentsView(std::make_unique<views::LabelButton>(
          views::Button::PressedCallback(), std::u16string()));
  other_button->SetProperty(views::kElementIdentifierKey,
                            kOtherButtonElementId);
  other_button->SetVisible(true);

  ui::TrackedElement* button_element =
      views::ElementTrackerViews::GetInstance()->GetElementForView(button_);
  ASSERT_TRUE(button_element);
  ui::TrackedElement* other_button_element =
      views::ElementTrackerViews::GetInstance()->GetElementForView(
          other_button);
  ASSERT_TRUE(other_button_element);

  ui::ElementContext context =
      views::ElementTrackerViews::GetContextForWidget(widget_.get());
  ui::test::TestElement test_element1(kTestElementId1, context);
  ui::test::TestElement test_element2(kTestElementId2, context);

  BubbleAnchor null_anchor;
  BubbleAnchor view_anchor(button_);
  BubbleAnchor other_view_anchor(other_button);
  BubbleAnchor views_element_anchor(button_element);
  BubbleAnchor other_views_element_anchor(other_button_element);
  BubbleAnchor test_element_anchor1(&test_element1);
  BubbleAnchor test_element_anchor2(&test_element2);

  // Null comparisons.
  EXPECT_TRUE(null_anchor.IsSameAnchor(BubbleAnchor()));
  EXPECT_FALSE(null_anchor.IsSameAnchor(view_anchor));
  EXPECT_FALSE(view_anchor.IsSameAnchor(null_anchor));
  EXPECT_FALSE(null_anchor.IsSameAnchor(views_element_anchor));
  EXPECT_FALSE(views_element_anchor.IsSameAnchor(null_anchor));
  EXPECT_FALSE(null_anchor.IsSameAnchor(test_element_anchor1));
  EXPECT_FALSE(test_element_anchor1.IsSameAnchor(null_anchor));

  // View and TrackedElementViews equivalence.
  EXPECT_TRUE(view_anchor.IsSameAnchor(BubbleAnchor(button_)));
  EXPECT_TRUE(view_anchor.IsSameAnchor(views_element_anchor));
  EXPECT_TRUE(views_element_anchor.IsSameAnchor(view_anchor));
  EXPECT_TRUE(views_element_anchor.IsSameAnchor(BubbleAnchor(button_element)));

  EXPECT_FALSE(view_anchor.IsSameAnchor(other_view_anchor));
  EXPECT_FALSE(view_anchor.IsSameAnchor(other_views_element_anchor));
  EXPECT_FALSE(other_views_element_anchor.IsSameAnchor(view_anchor));
  EXPECT_FALSE(views_element_anchor.IsSameAnchor(other_views_element_anchor));

  // Non-Views TrackedElement comparisons.
  EXPECT_TRUE(test_element_anchor1.IsSameAnchor(BubbleAnchor(&test_element1)));
  EXPECT_FALSE(test_element_anchor1.IsSameAnchor(test_element_anchor2));
  EXPECT_FALSE(test_element_anchor1.IsSameAnchor(view_anchor));
  EXPECT_FALSE(view_anchor.IsSameAnchor(test_element_anchor1));
  EXPECT_FALSE(test_element_anchor1.IsSameAnchor(views_element_anchor));
  EXPECT_FALSE(views_element_anchor.IsSameAnchor(test_element_anchor1));
}

}  // namespace views
