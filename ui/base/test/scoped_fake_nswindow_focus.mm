// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ui/base/test/scoped_fake_nswindow_focus.h"

#import <Cocoa/Cocoa.h>

#import "base/apple/foundation_util.h"
#import "base/apple/scoped_objc_class_swizzler.h"

using base::apple::ScopedObjCClassSwizzler;

namespace {

NSWindow* g_fake_focused_window = nil;
base::apple::ScopedObjCClassSwizzler* g_order_out_swizzler = nullptr;
base::apple::ScopedObjCClassSwizzler* g_close_swizzler = nullptr;

void SetFocus(NSWindow* window) {
  g_fake_focused_window = window;
  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSWindowDidBecomeMainNotification
                    object:g_fake_focused_window];
  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSWindowDidBecomeKeyNotification
                    object:g_fake_focused_window];
}

void ClearFocus() {
  NSWindow* window = g_fake_focused_window;
  g_fake_focused_window = nil;

  // Some observers of these notifications (e.g. NSRemoteView) expect a
  // non-nil window, and throw an exception otherwise. When the window's
  // nil, just skip posting the notification.
  if (window == nil) {
    return;
  }

  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSWindowDidResignKeyNotification
                    object:window];

  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSWindowDidResignMainNotification
                    object:window];
}

}  // namespace

// Donates testing implementations of NSWindow methods.
@interface FakeNSWindowFocusDonor : NSObject
@end

@implementation FakeNSWindowFocusDonor

- (BOOL)isKeyWindow {
  NSWindow* selfAsWindow = base::apple::ObjCCastStrict<NSWindow>(self);
  return selfAsWindow == g_fake_focused_window;
}

- (BOOL)isMainWindow {
  NSWindow* selfAsWindow = base::apple::ObjCCastStrict<NSWindow>(self);
  return selfAsWindow == g_fake_focused_window;
}

- (void)makeKeyWindow {
  NSWindow* selfAsWindow = base::apple::ObjCCastStrict<NSWindow>(self);
  if (selfAsWindow == g_fake_focused_window ||
      ![selfAsWindow canBecomeKeyWindow])
    return;

  ClearFocus();
  SetFocus(selfAsWindow);
}

- (void)makeMainWindow {
  [self makeKeyWindow];
}

- (void)orderOut:(id)sender {
  NSWindow* selfAsWindow = base::apple::ObjCCastStrict<NSWindow>(self);
  const bool was_focused = selfAsWindow == g_fake_focused_window;
  // Grab the parent first, since ordering out a child window detaches it.
  NSWindow* parent = selfAsWindow.parentWindow;
  if (was_focused) {
    ClearFocus();
  }
  g_order_out_swizzler->InvokeOriginal<void, id>(self, _cmd, sender);

  // AppKit makes the window behind the key window key when the key window is
  // ordered out. For child windows (e.g. tab-modal dialogs), that's usually the
  // parent window, so emulate that.
  if (was_focused && !g_fake_focused_window && parent.visible &&
      parent.canBecomeKeyWindow) {
    SetFocus(parent);
  }
}

- (void)close {
  NSWindow* selfAsWindow = base::apple::ObjCCastStrict<NSWindow>(self);
  const bool was_focused = selfAsWindow == g_fake_focused_window;
  // Child windows are detached from their parent during -close, so grab
  // the parent first.
  NSWindow* parent = selfAsWindow.parentWindow;
  if (was_focused) {
    ClearFocus();
  }
  g_close_swizzler->InvokeOriginal<void>(self, _cmd);

  if (was_focused && !g_fake_focused_window && parent.visible &&
      parent.canBecomeKeyWindow) {
    SetFocus(parent);
  }
}

- (void)resignKeyWindow {
}

- (void)resignMainWindow {
}

@end

// Donates testing implementations of NSApplication methods.
@interface FakeNSApplicationFocusDonor : NSObject
@end

@implementation FakeNSApplicationFocusDonor

- (NSWindow*)keyWindow {
  return g_fake_focused_window;
}

- (NSWindow*)mainWindow {
  return g_fake_focused_window;
}

@end

namespace ui::test {

ScopedFakeNSWindowFocus::ScopedFakeNSWindowFocus()
    : is_main_swizzler_(
          new ScopedObjCClassSwizzler([NSWindow class],
                                      [FakeNSWindowFocusDonor class],
                                      @selector(isMainWindow))),
      make_main_swizzler_(
          new ScopedObjCClassSwizzler([NSWindow class],
                                      [FakeNSWindowFocusDonor class],
                                      @selector(makeMainWindow))),
      resign_main_swizzler_(
          new ScopedObjCClassSwizzler([NSWindow class],
                                      [FakeNSWindowFocusDonor class],
                                      @selector(resignMainWindow))),
      is_key_swizzler_(
          new ScopedObjCClassSwizzler([NSWindow class],
                                      [FakeNSWindowFocusDonor class],
                                      @selector(isKeyWindow))),
      make_key_swizzler_(
          new ScopedObjCClassSwizzler([NSWindow class],
                                      [FakeNSWindowFocusDonor class],
                                      @selector(makeKeyWindow))),
      resign_key_swizzler_(
          new ScopedObjCClassSwizzler([NSWindow class],
                                      [FakeNSWindowFocusDonor class],
                                      @selector(resignKeyWindow))),
      order_out_swizzler_(
          new ScopedObjCClassSwizzler([NSWindow class],
                                      [FakeNSWindowFocusDonor class],
                                      @selector(orderOut:))),
      close_swizzler_(
          new ScopedObjCClassSwizzler([NSWindow class],
                                      [FakeNSWindowFocusDonor class],
                                      @selector(close))),
      app_key_window_swizzler_(
          new ScopedObjCClassSwizzler([NSApplication class],
                                      [FakeNSApplicationFocusDonor class],
                                      @selector(keyWindow))),
      app_main_window_swizzler_(
          new ScopedObjCClassSwizzler([NSApplication class],
                                      [FakeNSApplicationFocusDonor class],
                                      @selector(mainWindow))) {
  g_order_out_swizzler = order_out_swizzler_.get();
  g_close_swizzler = close_swizzler_.get();
}

ScopedFakeNSWindowFocus::~ScopedFakeNSWindowFocus() {
  ClearFocus();
  g_order_out_swizzler = nullptr;
  g_close_swizzler = nullptr;
}

}  // namespace ui::test
