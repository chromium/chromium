// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/controls/menu/menu_config.h"

#include "ui/gfx/font_list.h"
#include "ui/ozone/public/ozone_platform.h"

namespace views {

void MenuConfig::InitPlatform() {
  // Use the system UI font (e.g. the GTK font) as is, like native menus do.
  // The default STYLE_BODY_3 size adds a delta to it, which makes menus larger
  // than native ones on desktops whose default font is already large.
  context_menu_font_list = font_list = gfx::FontList();
  use_bubble_border = true;
}

}  // namespace views
