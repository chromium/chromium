// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/cocoa/drag_coordinator.h"

#import <AppKit/AppKit.h>
#include <CoreGraphics/CoreGraphics.h>

#include <cstdint>
#include <optional>
#include <utility>

#include "base/check_op.h"
#include "base/no_destructor.h"

namespace ui {

namespace {

// AppKit observers and local event monitor active only while a press is held.
struct LeftMousePressMonitors {
  // Registered `NSNotificationCenter` observer tokens.
  NSArray* __strong notification_observers;

  // Registered `NSEvent` local monitor token (its handler clears the press on
  // subsequent press, release, or hover events), or `nil` when inactive.
  id __strong local_event_monitor;
};

// View responsible for the drag session currently in progress, or `nil` when no
// drag is active.
NSView* __weak gDragSessionInProgressResponsibleView;

// View that received the active left mouse press, or `nil` once cleared.
NSView* __weak gLeftMousePressTargetView;

// Window containing `gLeftMousePressTargetView` when the press was recorded.
NSWindow* __weak gLeftMousePressWindow;

// Session-wide left-down and left-up counts when the press was recorded.
std::pair<uint32_t, uint32_t> gRecordedEventCounters;

// Test-only override for `NSEvent.pressedMouseButtons`.
std::optional<uint32_t> gPressedMouseButtonsOverrideForTesting;

// Test-only override for CoreGraphics left mouse down/up event counters.
std::optional<std::pair<uint32_t, uint32_t>> gEventCountersOverrideForTesting;

LeftMousePressMonitors& Monitors() {
  static base::NoDestructor<LeftMousePressMonitors> monitors;
  return *monitors;
}

std::pair<uint32_t, uint32_t> CurrentEventCounters() {
  if (gEventCountersOverrideForTesting) {
    return *gEventCountersOverrideForTesting;
  }
  return {CGEventSourceCounterForEventType(
              kCGEventSourceStateCombinedSessionState, kCGEventLeftMouseDown),
          CGEventSourceCounterForEventType(
              kCGEventSourceStateCombinedSessionState, kCGEventLeftMouseUp)};
}

void RemoveMonitors() {
  LeftMousePressMonitors& m = Monitors();
  for (id observer in m.notification_observers) {
    [NSNotificationCenter.defaultCenter removeObserver:observer];
  }
  m.notification_observers = nil;
  if (m.local_event_monitor) {
    [NSEvent removeMonitor:m.local_event_monitor];
    m.local_event_monitor = nil;
  }
}

void InstallMonitorsIfNeeded() {
  LeftMousePressMonitors& m = Monitors();
  if (m.local_event_monitor) {
    return;
  }
  auto add_observer = [](NSNotificationName name) {
    return [NSNotificationCenter.defaultCenter
        addObserverForName:name
                    object:nil
                     queue:nil
                usingBlock:^(NSNotification*) {
                  ClearLeftMousePressForDrag();
                }];
  };
  m.notification_observers = @[
    add_observer(NSMenuDidBeginTrackingNotification),
    add_observer(NSApplicationDidResignActiveNotification),
  ];
  m.local_event_monitor =
      [NSEvent addLocalMonitorForEventsMatchingMask:(NSEventMaskLeftMouseDown |
                                                     NSEventMaskLeftMouseUp |
                                                     NSEventMaskMouseMoved)
                                            handler:^NSEvent*(NSEvent* event) {
                                              ClearLeftMousePressForDrag();
                                              return event;
                                            }];
}

}  // namespace

bool IsDragSessionInitiationAllowed() {
  CHECK_EQ(NSRunLoop.currentRunLoop, NSRunLoop.mainRunLoop);
  return !gDragSessionInProgressResponsibleView &&
         NSRunLoop.currentRunLoop.currentMode != NSEventTrackingRunLoopMode;
}

void SetDragSessionInProgress(NSView* responsible_view) {
  if (responsible_view) {
    CHECK_EQ(gDragSessionInProgressResponsibleView, nil);
  }
  gDragSessionInProgressResponsibleView = responsible_view;
}

void CancelDragSessionInProgressForView(NSView* owning_view) {
  if (!gDragSessionInProgressResponsibleView) {
    return;
  }
  // FYI, it is not clear from the docs, but -isDescendantOf: returns YES for
  // the query of a view being a descendent of itself.
  if ([gDragSessionInProgressResponsibleView isDescendantOf:owning_view]) {
    // There is no API to cancel a drag on the Mac.
    //
    // From the mists of time through macOS 14, AppKit called into CoreDrag from
    // all over the place. Starting with macOS 15, it started funneling direct
    // CoreDrag calls through the centralized _NSDragManager wrapper class as
    // class methods (+cancelDrag, +isDragging, +hideDragWindow,
    // +showDragWindow, etc).
    //
    // Chromium must support earlier than that OS, and (in any case) SPI usage
    // should be avoided when possible. Investigation reveals that
    // -[NSApplication(NSApplicationAccessibility) accessibilityPerformAction:]
    // (on OS X 10.10 and later) handles exactly one action: an unexported
    // constant NSAccessibilityCancelDragAction (aka @"AXCancelDragOperation")
    // to cancel a drag. This is deprecated accessibility API, but there doesn't
    // seem to be a way to get at this via non-deprecated API.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    [NSApp accessibilityPerformAction:@"AXCancelDragOperation"];
#pragma clang diagnostic pop
  }
}

void RecordLeftMousePressForDrag(NSView* target_view) {
  CHECK_EQ(NSRunLoop.currentRunLoop, NSRunLoop.mainRunLoop);
  if (!target_view) {
    ClearLeftMousePressForDrag();
    return;
  }
  gLeftMousePressTargetView = target_view;
  gLeftMousePressWindow = target_view.window;
  gRecordedEventCounters = CurrentEventCounters();
  InstallMonitorsIfNeeded();
}

void ClearLeftMousePressForDrag() {
  CHECK_EQ(NSRunLoop.currentRunLoop, NSRunLoop.mainRunLoop);
  gLeftMousePressTargetView = nil;
  gLeftMousePressWindow = nil;
  gRecordedEventCounters = {};
  RemoveMonitors();
}

void ClearLeftMousePressForDragForView(NSView* view) {
  CHECK_EQ(NSRunLoop.currentRunLoop, NSRunLoop.mainRunLoop);
  if (view && (!gLeftMousePressTargetView ||
               [gLeftMousePressTargetView isDescendantOf:view])) {
    ClearLeftMousePressForDrag();
  }
}

bool ConsumeLeftMousePressForDrag(NSView* view) {
  CHECK_EQ(NSRunLoop.currentRunLoop, NSRunLoop.mainRunLoop);
  static constexpr NSUInteger kLeftMouseButtonMask = NSUInteger{1} << 0;
  const NSUInteger buttons =
      gPressedMouseButtonsOverrideForTesting
          ? NSUInteger{*gPressedMouseButtonsOverrideForTesting}
          : NSEvent.pressedMouseButtons;
  if ((buttons & kLeftMouseButtonMask) == 0 ||
      CurrentEventCounters() != gRecordedEventCounters) {
    ClearLeftMousePressForDrag();
    return false;
  }
  NSView* target = gLeftMousePressTargetView;
  NSWindow* window = target.window;
  if (!target || !window || window != gLeftMousePressWindow ||
      [target isHiddenOrHasHiddenAncestor] || !window.visible ||
      window.miniaturized) {
    ClearLeftMousePressForDrag();
    return false;
  }
  if (!view || ![target isDescendantOf:view]) {
    return false;
  }
  ClearLeftMousePressForDrag();
  return true;
}

void SetPressedMouseButtonsForTesting(std::optional<uint32_t> buttons) {
  CHECK_EQ(NSRunLoop.currentRunLoop, NSRunLoop.mainRunLoop);
  gPressedMouseButtonsOverrideForTesting = buttons;
}

void SetMouseEventCountersForTesting(
    std::optional<std::pair<uint32_t, uint32_t>> counters) {
  CHECK_EQ(NSRunLoop.currentRunLoop, NSRunLoop.mainRunLoop);
  gEventCountersOverrideForTesting = counters;
}

}  // namespace ui
