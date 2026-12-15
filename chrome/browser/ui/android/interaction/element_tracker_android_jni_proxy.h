// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_INTERACTION_ELEMENT_TRACKER_ANDROID_JNI_PROXY_H_
#define CHROME_BROWSER_UI_ANDROID_INTERACTION_ELEMENT_TRACKER_ANDROID_JNI_PROXY_H_

#include <string_view>

#include "base/functional/callback_helpers.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker_android.h"
#include "ui/gfx/geometry/rect.h"

namespace base {
template <typename T>
class NoDestructor;
}

// Provides an entry point for JNI methods for `ui::ElementTrackerAndroid`.
class ElementTrackerAndroidJniProxy
    : public ui::internal::ElementTrackerAndroidProxy {
 public:
  // ui::internal::ElementTrackerAndroidProxy:
  gfx::Rect GetScreenBounds(
      ui::ElementIdentifier native_identifier,
      std::string_view secondary_identifier) const override;
  ui::ElementContext GetDefaultContextForTesting() const override;
  [[nodiscard]] base::ScopedClosureRunner ForceElementVisibilityForTesting(
      ui::ElementIdentifier id) override;
  bool ClickElementForTesting(ui::ElementIdentifier native_identifier,
                              std::string_view secondary_identifier) override;

  // Returns a default context for elements; in this implementation, there is
  // only one context for elements regardless of activity.
  ui::ElementContext GetContext() const;

 private:
  friend class base::NoDestructor<ElementTrackerAndroidJniProxy>;

  ElementTrackerAndroidJniProxy();
  ~ElementTrackerAndroidJniProxy() override;
};

#endif  // CHROME_BROWSER_UI_ANDROID_INTERACTION_ELEMENT_TRACKER_ANDROID_JNI_PROXY_H_
