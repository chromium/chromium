// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/interaction/tracked_element_android.h"

#include <string>
#include <string_view>

#include "base/check.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/interaction/element_tracker_android.h"
#include "ui/gfx/geometry/rect.h"

namespace ui {

DEFINE_SAFE_CAST_TARGET(TrackedElementAndroid)

TrackedElementAndroid::TrackedElementAndroid(
    ElementIdentifier identifier,
    ElementContext context,
    std::string_view secondary_identifier)
    : TrackedElement(identifier, context), secondary_id_(secondary_identifier) {
  CHECK(!secondary_id_.empty());
}

TrackedElementAndroid::~TrackedElementAndroid() {
  if (visible_) {
    SetVisible(false);
  }
}

gfx::Rect TrackedElementAndroid::GetScreenBounds() const {
  return ElementTrackerAndroid::GetInstance()->GetScreenBounds(identifier(),
                                                               secondary_id_);
}

std::string TrackedElementAndroid::GetSecondaryIdentifier() const {
  return secondary_id_;
}

void TrackedElementAndroid::SetVisible(bool visible) {
  if (visible == visible_) {
    return;
  }

  visible_ = visible;
  if (visible_) {
    ElementTracker::GetFrameworkDelegate()->NotifyElementShown(this);
  } else {
    ElementTracker::GetFrameworkDelegate()->NotifyElementHidden(this);
  }
}

}  // namespace ui
