// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/example_layout.h"

#include <memory>

#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/test/views_test_base.h"

namespace views::examples {

using ExampleLayoutTest = ViewsTestBase;

TEST_F(ExampleLayoutTest, CreateExampleLayout) {
  std::unique_ptr<BoxLayoutView> layout = CreateExampleLayout().Build();

  EXPECT_EQ(BoxLayout::Orientation::kVertical, layout->GetOrientation());
  EXPECT_EQ(gfx::Insets(kExampleMargin), layout->GetInsideBorderInsets());
  EXPECT_EQ(BoxLayout::MainAxisAlignment::kStart,
            layout->GetMainAxisAlignment());
  EXPECT_EQ(BoxLayout::CrossAxisAlignment::kStart,
            layout->GetCrossAxisAlignment());
}

TEST_F(ExampleLayoutTest, CreateFillingExampleLayout) {
  std::unique_ptr<BoxLayoutView> layout = CreateFillingExampleLayout().Build();

  EXPECT_EQ(BoxLayout::Orientation::kVertical, layout->GetOrientation());
  EXPECT_EQ(gfx::Insets(kExampleMargin), layout->GetInsideBorderInsets());
  EXPECT_EQ(BoxLayout::MainAxisAlignment::kStart,
            layout->GetMainAxisAlignment());
  EXPECT_EQ(BoxLayout::CrossAxisAlignment::kStretch,
            layout->GetCrossAxisAlignment());
}

}  // namespace views::examples
