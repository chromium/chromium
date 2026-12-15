// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/glic_hotkey.h"

#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"

namespace glic {
namespace {

TEST(GlicHotkeyTest, LongFormShortcutText) {
  EXPECT_EQ(u"", GetLongFormShortcutText(ui::Accelerator()));
  EXPECT_EQ(u"Ctrl+G", GetLongFormShortcutText(
                           ui::Accelerator(ui::VKEY_G, ui::EF_CONTROL_DOWN)));
#if BUILDFLAG(IS_MAC)
  EXPECT_EQ(u"Ctrl+Alt+Shift+Command+G",
            GetLongFormShortcutText(ui::Accelerator(
                ui::VKEY_G, ui::EF_CONTROL_DOWN | ui::EF_ALT_DOWN |
                                ui::EF_SHIFT_DOWN | ui::EF_COMMAND_DOWN)));
#endif
}

}  // namespace
}  // namespace glic
