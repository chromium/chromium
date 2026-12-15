// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/interaction/element_tracker_android_test_proxy.h"

#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/containers/map_util.h"
#include "base/functional/callback_helpers.h"

namespace ui::test {

ElementTrackerAndroidTestProxy::ElementTrackerAndroidTestProxy() = default;
ElementTrackerAndroidTestProxy::~ElementTrackerAndroidTestProxy() = default;

void ElementTrackerAndroidTestProxy::OnElementRegistered(
    ui::ElementIdentifier native_identifier,
    std::string_view secondary_identifier,
    ui::ElementContext context,
    bool initially_visible) {
  CHECK(delegate());
  delegate()->OnElementRegistered(native_identifier, secondary_identifier,
                                  context, initially_visible);
}

void ElementTrackerAndroidTestProxy::OnElementUnregistered(
    ui::ElementIdentifier native_identifier,
    std::string_view secondary_identifier) {
  CHECK(delegate());
  delegate()->OnElementUnregistered(native_identifier, secondary_identifier);
}

void ElementTrackerAndroidTestProxy::OnElementVisibilityChanged(
    ui::ElementIdentifier native_identifier,
    std::string_view secondary_identifier,
    bool visible) {
  CHECK(delegate());
  delegate()->OnElementVisibilityChanged(native_identifier,
                                         secondary_identifier, visible);
}

void ElementTrackerAndroidTestProxy::OnElementActivated(
    ui::ElementIdentifier native_identifier,
    std::string_view secondary_identifier) {
  CHECK(delegate());
  delegate()->OnElementActivated(native_identifier, secondary_identifier);
}

void ElementTrackerAndroidTestProxy::OnCustomEvent(
    ui::ElementIdentifier native_identifier,
    std::string_view secondary_identifier,
    ui::CustomElementEventType event) {
  CHECK(delegate());
  delegate()->OnCustomEvent(native_identifier, secondary_identifier, event);
}

// internal::ElementTrackerAndroidProxy:
gfx::Rect ElementTrackerAndroidTestProxy::GetScreenBounds(
    ui::ElementIdentifier native_identifier,
    std::string_view secondary_identifier) const {
  const gfx::Rect* const found = base::FindOrNull(
      screen_bounds_,
      std::make_pair(native_identifier, std::string(secondary_identifier)));
  return found ? *found : gfx::Rect();
}

ui::ElementContext ElementTrackerAndroidTestProxy::GetDefaultContextForTesting()
    const {
  return default_context_;
}

base::ScopedClosureRunner
ElementTrackerAndroidTestProxy::ForceElementVisibilityForTesting(
    ui::ElementIdentifier id) {
  return base::ScopedClosureRunner();
}

bool ElementTrackerAndroidTestProxy::ClickElementForTesting(
    ui::ElementIdentifier native_identifier,
    std::string_view secondary_identifier) {
  return false;
}

}  // namespace ui::test
