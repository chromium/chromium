// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/theme_tracking_checkbox.h"

#include <string>

#include "base/functional/bind.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/native_theme/native_theme.h"

namespace views::examples {

ThemeTrackingCheckbox::ThemeTrackingCheckbox(const std::u16string& label)
    : Checkbox(label,
               base::BindRepeating(&ThemeTrackingCheckbox::ButtonPressed,
                                   base::Unretained(this))) {}

ThemeTrackingCheckbox::~ThemeTrackingCheckbox() = default;

void ThemeTrackingCheckbox::OnThemeChanged() {
  views::Checkbox::OnThemeChanged();
  SetChecked(GetNativeTheme()->preferred_color_scheme() ==
             ui::NativeTheme::PreferredColorScheme::kDark);
}

void ThemeTrackingCheckbox::ButtonPressed() {
  GetNativeTheme()->set_preferred_color_scheme(
      GetChecked() ? ui::NativeTheme::PreferredColorScheme::kDark
                   : ui::NativeTheme::PreferredColorScheme::kLight);
  GetNativeTheme()->NotifyOnNativeThemeUpdated();
}

BEGIN_METADATA(ThemeTrackingCheckbox)
END_METADATA

}  // namespace views::examples
