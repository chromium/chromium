// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_BASE_COCOA_DRAG_COORDINATOR_H_
#define UI_BASE_COCOA_DRAG_COORDINATOR_H_

#include <cstdint>
#include <optional>
#include <utility>

#include "base/component_export.h"

@class NSView;

// The macOS drag system is missing API features; this set of functions provides
// them.
//
// Drag tracking
// -------------
// Is a drag in progress? What view is responsible for the drag in progress?
//
// There are situations in which it would be bad to allow a drag to be
// initiated. These are often not accounted for by AppKit, which assumes a
// reasonable and non-adversarial usage of its APIs.
//
// IsDragSessionInitiationAllowed() allows the prevention of the initiation of a
// drag session while:
//   - a drag session is already in progress
//   - a menu tracking session is already in progress
//
// macOS 15+ does prevent the first, but it does not prevent the second. Given
// that these are security concerns, take this into our own hands.
//
// Drag cancellation
// -----------------
// If view becomes an invalid drag source, CancelDragSessionInProgressForView()
// will cancel a drag in progress from that view while not affecting other
// drags.
//
// References
// ----------
// See https://crbug.com/553160293, https://crbug.com/553163770, and
// https://crbug.com/553163820 for the concerns with concurrent drag sessions.

namespace ui {

// Returns whether a drag session may be initiated.
COMPONENT_EXPORT(UI_BASE)
bool IsDragSessionInitiationAllowed();

// Sets the state of whether a drag session is in progress. `responsible_view`
// is the NSView responsible (in a philosophical sense) for the current drag, or
// nil if a drag is ending.
COMPONENT_EXPORT(UI_BASE)
void SetDragSessionInProgress(NSView* responsible_view);

// Cancels the current drag if the `owning_view` or any subview is responsible
// for it.
COMPONENT_EXPORT(UI_BASE)
void CancelDragSessionInProgressForView(NSView* owning_view);

// Records an unconsumed left mouse press on `target_view` for one subsequent
// drag initiation in an ancestor view; `nil` clears state. Main run loop only.
COMPONENT_EXPORT(UI_BASE)
void RecordLeftMousePressForDrag(NSView* target_view);

// Clears any recorded left mouse press so it cannot start a drag. Main run
// loop only.
COMPONENT_EXPORT(UI_BASE)
void ClearLeftMousePressForDrag();

// Clears the recorded left mouse press if its target is `view` or a descendant
// of `view`. Passing `nil` is a no-op. Main run loop only.
COMPONENT_EXPORT(UI_BASE)
void ClearLeftMousePressForDragForView(NSView* view);

// Returns true and clears the recorded press if the left button is down, OS
// down/up counters match, and the target is a non-hidden descendant of (or
// equal to) `view` in its original visible, non-miniaturized window. Does not
// check pointer location; callers must validate drag location separately.
// Clears any stale or invalid press; passing `nil` or an unrelated `view`
// returns false without clearing a valid press. Main run loop only.
COMPONENT_EXPORT(UI_BASE)
bool ConsumeLeftMousePressForDrag(NSView* view);

// Overrides `NSEvent.pressedMouseButtons` in tests (`std::nullopt` restores
// AppKit). Main run loop only.
COMPONENT_EXPORT(UI_BASE)
void SetPressedMouseButtonsForTesting(std::optional<uint32_t> buttons);

// Overrides CoreGraphics `{left_down_count, left_up_count}` session counters in
// tests (`std::nullopt` restores CoreGraphics). Main run loop only.
COMPONENT_EXPORT(UI_BASE)
void SetMouseEventCountersForTesting(
    std::optional<std::pair<uint32_t, uint32_t>> counters);

}  // namespace ui

#endif  // UI_BASE_COCOA_DRAG_COORDINATOR_H_
