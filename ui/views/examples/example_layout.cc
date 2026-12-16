// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/example_layout.h"

#include "ui/gfx/geometry/insets.h"
#include "ui/views/layout/box_layout.h"

namespace views::examples {

Builder<BoxLayoutView> CreateExampleLayout() {
  return Builder<BoxLayoutView>()
      .SetOrientation(BoxLayout::Orientation::kVertical)
      .SetInsideBorderInsets(gfx::Insets(kExampleMargin))
      .SetMainAxisAlignment(BoxLayout::MainAxisAlignment::kStart)
      .SetCrossAxisAlignment(BoxLayout::CrossAxisAlignment::kStart);
}

Builder<BoxLayoutView> CreateFillingExampleLayout() {
  return CreateExampleLayout().SetCrossAxisAlignment(
      BoxLayout::CrossAxisAlignment::kStretch);
}

}  // namespace views::examples
