// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_EXAMPLES_THEME_TRACKING_CHECKBOX_H_
#define UI_VIEWS_EXAMPLES_THEME_TRACKING_CHECKBOX_H_

#include <string>

#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/controls/button/checkbox.h"

namespace views::examples {

class ThemeTrackingCheckbox : public views::Checkbox {
  METADATA_HEADER(ThemeTrackingCheckbox, views::Checkbox)

 public:
  explicit ThemeTrackingCheckbox(const std::u16string& label);
  ThemeTrackingCheckbox(const ThemeTrackingCheckbox&) = delete;
  ThemeTrackingCheckbox& operator=(const ThemeTrackingCheckbox&) = delete;
  ~ThemeTrackingCheckbox() override;

  // views::Checkbox:
  void OnThemeChanged() override;

 private:
  void ButtonPressed();
};

}  // namespace views::examples

#endif  // UI_VIEWS_EXAMPLES_THEME_TRACKING_CHECKBOX_H_
