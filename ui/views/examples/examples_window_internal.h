// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_EXAMPLES_EXAMPLES_WINDOW_INTERNAL_H_
#define UI_VIEWS_EXAMPLES_EXAMPLES_WINDOW_INTERNAL_H_

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/examples/views_examples_export.h"

// Implementation details of the examples window. Not part of the public API;
// only for use by examples_window.cc and its unit tests.
namespace views::examples::internal {

// Minimum initial (outer) size of the examples window, with a 4:3 aspect
// ratio. Also used as the fixed window size when running under test.
inline constexpr gfx::Size kMinimumInitialSize(800, 600);

// Returns the initial (outer) window size. 60% of the work area height for
// landscape screen; 60% of the work area width for portrait screen. The other
// dimension keeps a 4:3 width:height ratio. Exported only so that it can be
// unit-tested.
VIEWS_EXAMPLES_EXPORT gfx::Size GetInitialWindowSize(
    const gfx::Rect& work_area);

// Builds the command line used to relaunch views_examples with the requested
// UI direction, preserving all other switches from `current_command_line`.
VIEWS_EXAMPLES_EXPORT base::CommandLine BuildRestartCommandLine(
    const base::CommandLine& current_command_line,
    const base::FilePath& executable_path,
    bool enable_rtl);

}  // namespace views::examples::internal

#endif  // UI_VIEWS_EXAMPLES_EXAMPLES_WINDOW_INTERNAL_H_
