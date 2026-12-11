// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_BASE_INTERACTION_TRACKED_ELEMENT_ANDROID_H_
#define UI_BASE_INTERACTION_TRACKED_ELEMENT_ANDROID_H_

#include <string>
#include <string_view>

#include "base/component_export.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/interaction/safe_castable.h"
#include "ui/gfx/geometry/rect.h"

namespace ui {

class ElementTrackerAndroid;

// Represents a UI element implemented in Java on an Android-based platform.
class COMPONENT_EXPORT(UI_BASE_INTERACTION) TrackedElementAndroid
    : public TrackedElement {
 public:
  DECLARE_SAFE_CAST_TARGET()

  ~TrackedElementAndroid() override;

  // TrackedElement:
  gfx::Rect GetScreenBounds() const override;
  std::string GetSecondaryIdentifier() const override;

  // TODO(https://crbug.com/595605845): maybe figure out how to return a
  // NativeView.

  // Is the element visible? It is possible for these elements to be present but
  // not visible, to avoid object churn. Non-visible elements will still not be
  // available via `ElementTracker`, but may be retrieved by some methods in
  // `ElementTrackerAndroid`.
  bool visible() const { return visible_; }

 private:
  friend class ElementTrackerAndroid;

  TrackedElementAndroid(ElementIdentifier identifier,
                        ElementContext context,
                        std::string_view secondary_identifier);

  // Sets visibility, possibly causing a "shown" or "hidden" event.
  void SetVisible(bool visible);

  const std::string secondary_id_;
  bool visible_ = false;
};

}  // namespace ui

#endif  // UI_BASE_INTERACTION_TRACKED_ELEMENT_ANDROID_H_
