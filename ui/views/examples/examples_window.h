// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_EXAMPLES_EXAMPLES_WINDOW_H_
#define UI_VIEWS_EXAMPLES_EXAMPLES_WINDOW_H_

#include <string_view>

#include "base/functional/callback_forward.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/examples/create_examples.h"
#include "ui/views/examples/example_descriptor.h"
#include "ui/views/examples/views_examples_export.h"

namespace views {
class Widget;

namespace examples {

inline constexpr char kExamplesWidgetName[] = "ExamplesWidget";

VIEWS_EXAMPLES_EXPORT bool CheckCommandLineUsage();

// Returns the current widget.
VIEWS_EXAMPLES_EXPORT Widget* GetExamplesWidget();

// Shows a window with the views examples in it. `examples` describes the
// examples to show; each example is only created when its tab is first
// selected. |window_context| is used to determine where the window should be
// created (see |Widget::InitParams::context| for details).
// The initial window size depends on the size of the display, unless
// `under_test` is true, in which case a fixed size is used so that screenshots
// are deterministic.
VIEWS_EXAMPLES_EXPORT void ShowExamplesWindow(
    base::OnceClosure on_close,
    ExampleDescriptorVector examples = CreateExampleDescriptors(),
    gfx::NativeWindow window_context = gfx::NativeWindow(),
    bool under_test = false);

// Prints `status` in the status area, at the bottom of the window.
VIEWS_EXAMPLES_EXPORT void PrintStatus(std::string_view status);

}  // namespace examples
}  // namespace views

#endif  // UI_VIEWS_EXAMPLES_EXAMPLES_WINDOW_H_
