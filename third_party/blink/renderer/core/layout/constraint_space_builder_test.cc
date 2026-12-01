// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/layout/constraint_space_builder.h"

#include "third_party/blink/renderer/core/layout/table/table_constraint_space_data.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"

namespace blink {
namespace {

using ConstraintSpaceBuilderTest = RenderingTest;

// Asserts that indefinite inline length becomes initial containing
// block width for horizontal-tb inside vertical document.
TEST(ConstraintSpaceBuilderTest, AvailableSizeFromHorizontalICB) {
  test::TaskEnvironment task_environment;
  PhysicalSize icb_size{kIndefiniteSize, LayoutUnit(51)};

  ConstraintSpaceBuilder horizontal_builder(
      WritingMode::kHorizontalTb,
      {WritingMode::kHorizontalTb, TextDirection::kLtr},
      /* is_new_fc */ true);
  LogicalSize fixed_size{LayoutUnit(100), LayoutUnit(200)};
  LogicalSize indefinite_size{kIndefiniteSize, kIndefiniteSize};

  horizontal_builder.SetOrthogonalFallbackInlineSize(icb_size.height);
  horizontal_builder.SetAvailableSize(fixed_size);
  horizontal_builder.SetPercentageResolutionSize(fixed_size);

  ConstraintSpaceBuilder vertical_builder(
      horizontal_builder.ToConstraintSpace(),
      {WritingMode::kVerticalLr, TextDirection::kLtr},
      /* is_new_fc */ true);

  vertical_builder.SetOrthogonalFallbackInlineSize(icb_size.height);
  vertical_builder.SetAvailableSize(indefinite_size);
  vertical_builder.SetPercentageResolutionSize(indefinite_size);

  ConstraintSpace space = vertical_builder.ToConstraintSpace();

  EXPECT_EQ(space.AvailableSize().inline_size, icb_size.height);
  EXPECT_EQ(space.PercentageResolutionInlineSize(), icb_size.height);
}

// Asserts that indefinite inline length becomes initial containing
// block height for vertical-lr inside horizontal document.
TEST(ConstraintSpaceBuilderTest, AvailableSizeFromVerticalICB) {
  test::TaskEnvironment task_environment;
  PhysicalSize icb_size{LayoutUnit(51), kIndefiniteSize};

  ConstraintSpaceBuilder horizontal_builder(
      WritingMode::kVerticalLr, {WritingMode::kVerticalLr, TextDirection::kLtr},
      /* is_new_fc */ true);
  LogicalSize fixed_size{LayoutUnit(100), LayoutUnit(200)};
  LogicalSize indefinite_size{kIndefiniteSize, kIndefiniteSize};

  horizontal_builder.SetOrthogonalFallbackInlineSize(icb_size.width);
  horizontal_builder.SetAvailableSize(fixed_size);
  horizontal_builder.SetPercentageResolutionSize(fixed_size);

  ConstraintSpaceBuilder vertical_builder(
      horizontal_builder.ToConstraintSpace(),
      {WritingMode::kHorizontalTb, TextDirection::kLtr},
      /* is_new_fc */ true);

  vertical_builder.SetOrthogonalFallbackInlineSize(icb_size.width);
  vertical_builder.SetAvailableSize(indefinite_size);
  vertical_builder.SetPercentageResolutionSize(indefinite_size);

  ConstraintSpace space = vertical_builder.ToConstraintSpace();

  EXPECT_EQ(space.AvailableSize().inline_size, icb_size.width);
  EXPECT_EQ(space.PercentageResolutionInlineSize(), icb_size.width);
}

scoped_refptr<TableConstraintSpaceData> CreateSingleRowTableData() {
  auto data = base::MakeRefCounted<TableConstraintSpaceData>();
  data->is_table_block_size_specified = false;
  data->has_collapsed_borders = false;
  data->rows.emplace_back(LayoutUnit(10), 0, 1, std::nullopt, false);
  data->cells.emplace_back(BoxStrut(), kIndefiniteSize, 0, false, false);
  return data;
}

TEST(ConstraintSpaceBuilderTest, ReplaceTableRowDataWhenInactive) {
  test::TaskEnvironment task_environment;
  scoped_refptr<TableConstraintSpaceData> data1 = CreateSingleRowTableData();
  scoped_refptr<TableConstraintSpaceData> data2 = CreateSingleRowTableData();

  ConstraintSpaceBuilder builder(
      WritingMode::kHorizontalTb,
      {WritingMode::kHorizontalTb, TextDirection::kLtr},
      /* is_new_fc */ true);
  builder.SetTableRowData(data1.get(), 0);
  ConstraintSpace space = builder.ToConstraintSpace();

  EXPECT_FALSE(data1->HasActiveLayout());
  {
    TableConstraintSpaceData::ActiveLayoutScope outer_scope(space.TableData());
    EXPECT_TRUE(data1->HasActiveLayout());
    {
      TableConstraintSpaceData::ActiveLayoutScope inner_scope(
          space.TableData());
      EXPECT_TRUE(data1->HasActiveLayout());
      // Replacing with the same TableConstraintSpaceData is a no-op.
      space.ReplaceTableRowData(*data1, 0);
      EXPECT_EQ(space.TableData(), data1.get());
    }
    EXPECT_TRUE(data1->HasActiveLayout());
  }
  EXPECT_FALSE(data1->HasActiveLayout());

  space.ReplaceTableRowData(*data2, 0);
  EXPECT_EQ(space.TableData(), data2.get());
}

TEST(ConstraintSpaceBuilderTest, ReplaceTableRowDataCrashesWhenActive) {
  test::TaskEnvironment task_environment;
  scoped_refptr<TableConstraintSpaceData> data1 = CreateSingleRowTableData();
  scoped_refptr<TableConstraintSpaceData> data2 = CreateSingleRowTableData();

  ConstraintSpaceBuilder builder(
      WritingMode::kHorizontalTb,
      {WritingMode::kHorizontalTb, TextDirection::kLtr},
      /* is_new_fc */ true);
  builder.SetTableRowData(data1.get(), 0);
  ConstraintSpace space = builder.ToConstraintSpace();

  TableConstraintSpaceData::ActiveLayoutScope scope(space.TableData());
  EXPECT_DEATH_IF_SUPPORTED(space.ReplaceTableRowData(*data2, 0), "");
}

}  // namespace

}  // namespace blink
