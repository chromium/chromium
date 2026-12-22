// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_REMOTE_COCOA_APP_SHIM_VIEWS_NSWINDOW_DELEGATE_H_
#define COMPONENTS_REMOTE_COCOA_APP_SHIM_VIEWS_NSWINDOW_DELEGATE_H_

#import <Cocoa/Cocoa.h>

#include <optional>

#include "base/memory/raw_ptr.h"
#include "components/remote_cocoa/app_shim/remote_cocoa_app_shim_export.h"
#include "ui/gfx/geometry/size.h"

namespace remote_cocoa {
class NativeWidgetNSWindowBridge;
}  // namespace remote_cocoa

// Models the bitmask returned by AppKit's private SPI
// -[NSWindow liveResizeEdges], which identifies the active window edges during
// a user live-resize event.
typedef NS_OPTIONS(NSUInteger, NSWindowLiveResizeEdges) {
  NSWindowLiveResizeEdgesNone = 0,
  NSWindowLiveResizeEdgesLeft = 1 << 0,
  NSWindowLiveResizeEdgesBottom = 1 << 1,
  NSWindowLiveResizeEdgesRight = 1 << 2,
  NSWindowLiveResizeEdgesTop = 1 << 3,
  NSWindowLiveResizeEdgesHorizontal = NSWindowLiveResizeEdgesLeft |
                                      NSWindowLiveResizeEdgesRight,
  NSWindowLiveResizeEdgesVertical = NSWindowLiveResizeEdgesBottom |
                                    NSWindowLiveResizeEdgesTop,
  NSWindowLiveResizeEdgesAll = NSWindowLiveResizeEdgesHorizontal |
                               NSWindowLiveResizeEdgesVertical,
};

// The delegate set on the NSWindow when a
// remote_cocoa::NativeWidgetNSWindowBridge is initialized.
REMOTE_COCOA_APP_SHIM_EXPORT
@interface ViewsNSWindowDelegate : NSObject <NSWindowDelegate>

// If set, the cursor set in -[NSResponder updateCursor:] when the window is
// reached along the responder chain.
@property(retain, nonatomic) NSCursor* cursor;

// Initialize with the given |parent|.
- (instancetype)initWithBridgedNativeWidget:
    (remote_cocoa::NativeWidgetNSWindowBridge*)parent NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

// Notify that the window has been reordered in (or removed from) the window
// server's screen list. This is a substitute for -[NSWindowDelegate
// windowDidExpose:], which is only sent for nonretained windows (those without
// a backing store). |notification| is optional and can be set when redirecting
// a notification such as NSApplicationDidHideNotification.
- (void)onWindowOrderChanged:(NSNotification*)notification;

// Notify that the system colors changed.
- (void)onSystemColorsChanged:(NSNotification*)notification;

// Notify that a screen's active space changes.
// This subscribes to NSWorkspaceActiveSpaceDidChangeNotification.
- (void)onActiveSpaceChanged:(NSNotification*)notification;

// Set the aspect ratio of the window. Window resizes will be constrained in an
// attempt to maintain the aspect ratio. Passing `std::nullopt` resets the
// aspect ratio constraint.
//
// Cocoa provides this functionality via the [NSWindow aspectRatio] property,
// but its implementation prioritizes the aspect ratio over the minimum size:
// one of the dimensions can go below the minimum size if that's what it takes
// to maintain the aspect ratio. This is unacceptable for us.
- (void)setAspectRatio:(std::optional<float>)aspectRatio
        excludedMargin:(const gfx::Size&)excludedMargin;

@end

#endif  // COMPONENTS_REMOTE_COCOA_APP_SHIM_VIEWS_NSWINDOW_DELEGATE_H_
