// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/ax_example.h"

#include "base/functional/bind.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/examples/example_layout.h"
#include "ui/views/examples/examples_color_id.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view.h"

namespace views::examples {

AxExample::AxExample() = default;

AxExample::~AxExample() = default;

void AxExample::CreateExampleView(View* container) {
  auto announce_text = [](AxExample* example) {
    example->announce_button_->GetViewAccessibility().AnnounceText(
        u"Button pressed.");
  };

  Builder<View>(container)
      .SetBackground(CreateSolidBackground(
          ExamplesColorIds::kColorAccessibilityExampleBackground))
      .AddChild(CreateExampleLayout().AddChild(
          Builder<MdTextButton>()
              .CopyAddressTo(&announce_button_)
              .SetText(u"AnnounceText")
              .SetCallback(
                  base::BindRepeating(announce_text, base::Unretained(this)))))
      .BuildChildren();
}

}  // namespace views::examples
