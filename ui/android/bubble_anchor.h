// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_ANDROID_BUBBLE_ANCHOR_H_
#define UI_ANDROID_BUBBLE_ANCHOR_H_

#include <optional>

#include "ui/android/ui_android_export.h"
#include "ui/gfx/geometry/rect.h"

namespace ui {

// Semantic anchor slots resolved lazily on the Java side by the embedder's
// BubbleAnchor.Resolver. Using semantic slots lets cross-platform C++ features
// anchor bubbles to browser UI elements without round-tripping Android View
// references through JNI.
//
// Note: Once ui::ElementTracker / ui::ElementIdentifier is widely adopted for
// browser UI elements on Android, this enum may be replaced by or bridged to
// ElementTracker.
//
// GENERATED_JAVA_ENUM_PACKAGE: org.chromium.ui.bubble
enum class BubbleAnchorSlot {
  // Fallback anchor at the top center of the browser viewport.
  kTopCenter = 0,
  // Omnibox security / page-info status icon.
  kLocationBarStatusIcon = 1,
  // Browser overflow (3-dot) menu button.
  kMenuButton = 2,
  // Toolbar share / adaptive action button.
  kShareButton = 3,
  // Bookmark star / toolbar button.
  kBookmarkButton = 4,
};

// An anchor a bubble should attach to from C++ code.
// Features can supply either a semantic browser-UI slot or an explicit
// rectangle in DP relative to the top-left of the window (for web-content /
// DOM-triggered bubbles).
class UI_ANDROID_EXPORT BubbleAnchor {
 public:
  static BubbleAnchor FromSlot(BubbleAnchorSlot slot);
  static BubbleAnchor FromWindowRectDp(const gfx::Rect& rect_dp);

  BubbleAnchor(const BubbleAnchor&);
  BubbleAnchor& operator=(const BubbleAnchor&);
  ~BubbleAnchor();

  BubbleAnchorSlot slot() const { return slot_; }

  const std::optional<gfx::Rect>& window_rect_dp() const {
    return window_rect_dp_;
  }

 private:
  BubbleAnchor(BubbleAnchorSlot slot, std::optional<gfx::Rect> window_rect_dp);

  BubbleAnchorSlot slot_;
  std::optional<gfx::Rect> window_rect_dp_;
};

}  // namespace ui

#endif  // UI_ANDROID_BUBBLE_ANCHOR_H_
