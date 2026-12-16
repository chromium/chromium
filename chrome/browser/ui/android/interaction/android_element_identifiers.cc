// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/interaction/android_element_identifiers.h"

#include <array>

#include "chrome/browser/ui/browser_element_identifiers.h"
#include "ui/base/interaction/element_identifier.h"

namespace internal {

namespace {

// TODO(https://crbug.com/596942429): Create a single file which gets
// processed to create both Java-side and C++-side tokens for this list, so
// these don't need to be declared in two places.

// LINT.IfChange(ElementIdentifiers)
constexpr auto kKnownElementIds = std::to_array<ui::ElementIdentifier>(
    {kBrowserViewElementId, kLocationBarElementId,
     kToolbarAppMenuButtonElementId, kToolbarBackButtonElementId,
     kToolbarForwardButtonElementId, kToolbarHomeButtonElementId});
// LINT.ThenChange(//chrome/browser/ui/android/interaction/java/src/org/chromium/chrome/browser/ui/interaction/ElementIdentifiers.java:ElementIdentifiers)

// LINT.IfChange(ElementCustomEvents)
constexpr auto kKnownEvents =
    std::to_array<ui::CustomElementEventType>({kBrowserThemeChangedEventId});
// LINT.ThenChange(//chrome/browser/ui/android/interaction/java/src/org/chromium/chrome/browser/ui/interaction/ElementCustomEvents.java:ElementCustomEvents)

}  // namespace

void RegisterKnownAndroidElementIdentifiersAndEvents() {
  for (const auto id : kKnownElementIds) {
    id.GetName();
  }
  for (const auto event : kKnownEvents) {
    event.GetName();
  }
}

}  // namespace internal
