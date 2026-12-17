// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_EXAMPLES_EXAMPLE_LAYOUT_H_
#define UI_VIEWS_EXAMPLES_EXAMPLE_LAYOUT_H_

#include "ui/views/examples/views_examples_export.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/metadata/view_factory.h"

// Helpers that give all examples a consistent look. An example builds its
// views under one of the roots below, e.g.:
//
//   void FooExample::CreateExampleView(View* container) {
//     Builder<View>(container)
//         .AddChild(CreateExampleLayout().AddChildren(...))
//         .BuildChildren();
//   }
//
// The examples window gives `container` a fill layout, so the root takes up
// the whole example area. An example that needs a different layout (e.g.
// FlexLayout) adds it as a child of the root.

namespace views::examples {

// Margin between the edges of the example area and its content.
inline constexpr int kExampleMargin = 10;

// Returns the standard root for an example: a vertical BoxLayoutView with
// `kExampleMargin` insets, whose content starts at the top-left corner and
// keeps its preferred width. There is no spacing between children; each
// example sets the spacing that suits it, e.g.
// `.SetBetweenChildSpacing(LayoutProvider::Get()->GetDistanceMetric(
//     DISTANCE_RELATED_CONTROL_VERTICAL))`.
VIEWS_EXAMPLES_EXPORT Builder<BoxLayoutView> CreateExampleLayout();

// Same as CreateExampleLayout(), but children are stretched to the full width.
// Use it for examples whose main content should fill the example area (e.g.
// tables, trees or scroll views). To make a child fill the remaining height,
// set kBoxLayoutFlexKey on it.
VIEWS_EXAMPLES_EXPORT Builder<BoxLayoutView> CreateFillingExampleLayout();

}  // namespace views::examples

#endif  // UI_VIEWS_EXAMPLES_EXAMPLE_LAYOUT_H_
