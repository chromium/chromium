// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_CONTROLS_BUTTON_LABEL_BUTTON_BORDER_H_
#define UI_VIEWS_CONTROLS_BUTTON_LABEL_BUTTON_BORDER_H_

#include "ui/gfx/geometry/insets.h"
#include "ui/views/border.h"
#include "ui/views/views_export.h"

namespace views {

// An empty Border with customizable insets used by a LabelButton.
class VIEWS_EXPORT LabelButtonBorder : public Border {
 public:
  LabelButtonBorder();

  LabelButtonBorder(const LabelButtonBorder&) = delete;
  LabelButtonBorder& operator=(const LabelButtonBorder&) = delete;

  ~LabelButtonBorder() override;

  void set_insets(const gfx::Insets& insets) { insets_ = insets; }

  // Overridden from Border:
  void Paint(const View& view, gfx::Canvas* canvas) override;
  gfx::Insets GetInsets() const override;
  gfx::Size GetMinimumSize() const override;

 private:
  gfx::Insets insets_;
};

}  // namespace views

#endif  // UI_VIEWS_CONTROLS_BUTTON_LABEL_BUTTON_BORDER_H_
