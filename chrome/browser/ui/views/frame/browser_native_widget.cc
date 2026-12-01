// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/frame/browser_native_widget.h"

gfx::Insets BrowserNativeWidget::GetInvisibleFrameInsets(bool restored) const {
  return gfx::Insets();
}

void BrowserNativeWidget::FrameInsetsChanged() {}
