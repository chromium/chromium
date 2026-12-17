// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/progress_bar_example.h"

#include <algorithm>

#include "base/functional/bind.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/progress_bar.h"
#include "ui/views/examples/example_layout.h"
#include "ui/views/examples/grit/views_examples_resources.h"
#include "ui/views/layout/table_layout.h"
#include "ui/views/layout/table_layout_view.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view.h"

using l10n_util::GetStringUTF16;

namespace views::examples {

ProgressBarExample::ProgressBarExample() = default;

ProgressBarExample::~ProgressBarExample() = default;

void ProgressBarExample::CreateExampleView(View* container) {
  Builder<View>(container)
      .SetUseDefaultFillLayout(true)
      .AddChild(CreateFillingExampleLayout().AddChild(
          Builder<TableLayoutView>()
              .AddColumn(LayoutAlignment::kEnd, LayoutAlignment::kCenter,
                         TableLayout::kFixedSize,
                         TableLayout::ColumnSize::kUsePreferred, 0, 0)
              .AddPaddingColumn(TableLayout::kFixedSize, 8)
              .AddColumn(LayoutAlignment::kStretch, LayoutAlignment::kCenter,
                         1.0f, TableLayout::ColumnSize::kFixed, 200, 0)
              .AddPaddingColumn(TableLayout::kFixedSize, 8)
              .AddColumn(LayoutAlignment::kStart, LayoutAlignment::kCenter,
                         TableLayout::kFixedSize,
                         TableLayout::ColumnSize::kUsePreferred, 0, 0)
              .AddRows(1, TableLayout::kFixedSize, 0)
              .AddPaddingRow(TableLayout::kFixedSize, 10)
              .AddRows(1, TableLayout::kFixedSize, 0)
              .AddPaddingRow(TableLayout::kFixedSize, 10)
              .AddRows(1, TableLayout::kFixedSize, 0)
              .AddChildren(
                  // Row 1: a progress bar controlled by the buttons.
                  Builder<MdTextButton>().SetText(u"-").SetCallback(
                      base::BindRepeating(&ProgressBarExample::ButtonPressed,
                                          base::Unretained(this), -0.1)),
                  Builder<ProgressBar>().CopyAddressTo(&progress_bar_),
                  Builder<MdTextButton>().SetText(u"+").SetCallback(
                      base::BindRepeating(&ProgressBarExample::ButtonPressed,
                                          base::Unretained(this), 0.1)),
                  // Row 2: an indeterminate progress bar.
                  Builder<Label>().SetText(
                      GetStringUTF16(IDS_PROGRESS_LOADER_LABEL)),
                  Builder<ProgressBar>().SetValue(-1), Builder<View>(),
                  // Row 3: a thin indeterminate progress bar.
                  Builder<Label>().SetText(
                      GetStringUTF16(IDS_PROGRESS_LOADER_SHORT_LABEL)),
                  Builder<ProgressBar>().SetValue(-1).SetPreferredHeight(2))))
      .BuildChildren();
}

void ProgressBarExample::ButtonPressed(double step) {
  current_percent_ = std::clamp(current_percent_ + step, 0.0, 1.0);
  progress_bar_->SetValue(current_percent_);
}

}  // namespace views::examples
