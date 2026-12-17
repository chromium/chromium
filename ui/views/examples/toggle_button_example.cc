// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/toggle_button_example.h"

#include "base/functional/bind.h"
#include "base/strings/stringprintf.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/views/controls/button/toggle_button.h"
#include "ui/views/examples/example_layout.h"
#include "ui/views/examples/examples_window.h"
#include "ui/views/examples/grit/views_examples_resources.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view.h"

namespace views::examples {

namespace {

// Returns a builder for a toggle button that prints how many times `*count`
// has been incremented by pressing it.
Builder<ToggleButton> CreateToggleButton(int number,
                                         int* count,
                                         int accessible_name_id) {
  return Builder<ToggleButton>()
      .SetCallback(base::BindRepeating(
          [](int number, int* count) {
            PrintStatus(base::StringPrintf("Pressed %d! count: %d", number,
                                           ++(*count)));
          },
          number, count))
      .SetAccessibleName(l10n_util::GetStringUTF16(accessible_name_id));
}

}  // namespace

ToggleButtonExample::ToggleButtonExample() = default;

ToggleButtonExample::~ToggleButtonExample() = default;

void ToggleButtonExample::CreateExampleView(View* container) {
  Builder<View>(container)
      .SetUseDefaultFillLayout(true)
      .AddChild(
          CreateExampleLayout()
              .SetBetweenChildSpacing(LayoutProvider::Get()->GetDistanceMetric(
                  DISTANCE_RELATED_CONTROL_VERTICAL))
              .AddChildren(
                  CreateToggleButton(1, &count_1_, IDS_TOGGLE_BUTTON_NAME_1),
                  CreateToggleButton(2, &count_2_, IDS_TOGGLE_BUTTON_NAME_2)
                      .SetIsOn(true),
                  CreateToggleButton(3, &count_2_, IDS_TOGGLE_BUTTON_NAME_3)
                      .SetEnabled(false)))
      .BuildChildren();
}

}  // namespace views::examples
