// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/no_destructor.h"
#include "third_party/blink/renderer/core/css/style_color.h"
#include "third_party/blink/renderer/core/css_value_keywords.h"
#include "third_party/blink/renderer/core/layout/layout_theme_default.h"

namespace blink {
namespace {

class LayoutThemeWin final : public LayoutThemeDefault {
 public:
  static scoped_refptr<LayoutTheme> Create() {
    return base::AdoptRef(new LayoutThemeWin());
  }

  Color SystemColor(CSSValueID css_value_id,
                    const ColorThemeInfo& theme_info) const override {
    if (theme_info.in_forced_colors) {
      // Windows high contrast only provides a single pair of colors to use for
      // Highlight and Selected background/foreground, so we map the Selected
      // ones to the Highlight values (which are already mapped to the OS values
      // in high contrast).
      if (css_value_id == CSSValueID::kSelecteditem) {
        css_value_id = CSSValueID::kHighlight;
      } else if (css_value_id == CSSValueID::kSelecteditemtext) {
        css_value_id = CSSValueID::kHighlighttext;
      }
    }
    return LayoutTheme::SystemColor(css_value_id, theme_info);
  }
};

}  // namespace

LayoutTheme& LayoutTheme::NativeTheme() {
  static const base::NoDestructor<scoped_refptr<LayoutTheme>> layout_theme(
      LayoutThemeWin::Create());
  return **layout_theme;
}

}  // namespace blink
