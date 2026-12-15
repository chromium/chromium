// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_BASE_INTERACTION_ELEMENT_TRACKER_ANDROID_TEST_PROXY_H_
#define UI_BASE_INTERACTION_ELEMENT_TRACKER_ANDROID_TEST_PROXY_H_

#include <map>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker_android.h"
#include "ui/gfx/geometry/rect.h"

namespace ui::test {

// Provides a test proxy that forwards delegate calls to the tracker.
class ElementTrackerAndroidTestProxy
    : public internal::ElementTrackerAndroidProxy,
      public internal::ElementTrackerAndroidProxy::Delegate {
 public:
  ElementTrackerAndroidTestProxy();
  ~ElementTrackerAndroidTestProxy() override;

  // Delegate:
  void OnElementRegistered(ui::ElementIdentifier native_identifier,
                           std::string_view secondary_identifier,
                           ui::ElementContext context,
                           bool initially_visible) override;
  void OnElementUnregistered(ui::ElementIdentifier native_identifier,
                             std::string_view secondary_identifier) override;
  void OnElementVisibilityChanged(ui::ElementIdentifier native_identifier,
                                  std::string_view secondary_identifier,
                                  bool visible) override;
  void OnElementActivated(ui::ElementIdentifier native_identifier,
                          std::string_view secondary_identifier) override;
  void OnCustomEvent(ui::ElementIdentifier native_identifier,
                     std::string_view secondary_identifier,
                     ui::CustomElementEventType event) override;

  // internal::ElementTrackerAndroidProxy:
  gfx::Rect GetScreenBounds(
      ui::ElementIdentifier native_identifier,
      std::string_view secondary_identifier) const override;
  ui::ElementContext GetDefaultContextForTesting() const override;
  [[nodiscard]] base::ScopedClosureRunner ForceElementVisibilityForTesting(
      ui::ElementIdentifier id) override;
  bool ClickElementForTesting(ui::ElementIdentifier native_identifier,
                              std::string_view secondary_identifier) override;

  // Sets a value to be returned by `GetScreenBounds()`. If no value is set, an
  // empty rectangle is returned.
  void set_screen_bounds(ui::ElementIdentifier native_identifier,
                         std::string secondary_identifier,
                         const gfx::Rect& screen_bounds) {
    screen_bounds_[std::make_pair(native_identifier, secondary_identifier)] =
        screen_bounds;
  }

  void set_default_context(ui::ElementContext default_context) {
    default_context_ = default_context;
  }

 private:
  using Key = std::pair<ui::ElementIdentifier, std::string>;
  std::map<Key, gfx::Rect> screen_bounds_;
  ui::ElementContext default_context_;
};

}  // namespace ui::test

#endif  // UI_BASE_INTERACTION_ELEMENT_TRACKER_ANDROID_TEST_PROXY_H_
