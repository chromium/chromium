// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_HOTL_HOTL_CONFIRMATION_ARGS_H_
#define CHROME_BROWSER_TTC_CORE_HOTL_HOTL_CONFIRMATION_ARGS_H_

#include "components/tabs/public/tab_interface.h"
#include "ui/gfx/geometry/rect.h"

namespace ttc {

// Target tab and element bounds for a Human-on-the-Loop (HOTL) confirmation.
struct HotlConfirmationArgs {
  bool operator==(const HotlConfirmationArgs&) const = default;

  tabs::TabHandle tab;
  // Target element bounds in DIPs, relative to the view showing the page.
  gfx::Rect target_bounds;
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_HOTL_HOTL_CONFIRMATION_ARGS_H_
