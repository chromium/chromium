// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/data_controls/model/pasteboard_observer.h"

#import <UIKit/UIKit.h>

#import <optional>
#import <utility>

#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "components/open_from_clipboard/clipboard_async_wrapper_ios.h"

@implementation PasteboardObserver {
  base::RepeatingCallback<void(UIPasteboard*)> _callback;
  // Last observed pasteboard `changeCount`, used to detect external changes
  // while the app is inactive.
  std::optional<NSInteger> _cachedChangeCount;
  // Last pasteboard `changeCount` for which `_callback` was invoked, kept
  // separate from `_cachedChangeCount` so an initial baseline read during an
  // app lifecycle transition cannot suppress a
  // `UIPasteboardChangedNotification` callback for the same change count.
  std::optional<NSInteger> _lastNotifiedChangeCount;
}

- (instancetype)initWithCallback:
    (base::RepeatingCallback<void(UIPasteboard*)>)callback {
  self = [super init];
  if (self) {
    _callback = std::move(callback);

    [[NSNotificationCenter defaultCenter]
        addObserver:self
           selector:@selector(pasteboardChanged:)
               name:UIPasteboardChangedNotification
             object:nil];
    // Monitor when the app goes to and from the background to detect changes in
    // the pasteboard outside of the app.
    [[NSNotificationCenter defaultCenter]
        addObserver:self
           selector:@selector(didBecomeActive:)
               name:UIApplicationDidBecomeActiveNotification
             object:nil];

    [[NSNotificationCenter defaultCenter]
        addObserver:self
           selector:@selector(willResignActive:)
               name:UIApplicationWillResignActiveNotification
             object:nil];
  }
  return self;
}

- (void)dealloc {
  [[NSNotificationCenter defaultCenter] removeObserver:self];
}

- (void)stopObserving {
  [[NSNotificationCenter defaultCenter] removeObserver:self];
  _callback.Reset();
}

#pragma mark - Private (Notification Callbacks)

- (void)pasteboardChanged:(NSNotification*)notification {
  __weak __typeof(self) weakSelf = self;
  GetGeneralPasteboard(base::BindOnce(^(UIPasteboard* pasteboard) {
    [weakSelf handlePasteboardChanged:pasteboard];
  }));
}

- (void)didBecomeActive:(NSNotification*)notification {
  // Check for pasteboard updates outside of the app.
  [self checkPasteboardOnAppLifecycleChange];
}

- (void)willResignActive:(NSNotification*)notification {
  // Record the pasteboard change count before the app becomes inactive to
  // detect updates outside of the app.
  [self checkPasteboardOnAppLifecycleChange];
}

#pragma mark - Private

// Fetches the general pasteboard asynchronously for an app lifecycle
// transition (`didBecomeActive:` or `willResignActive:`).
- (void)checkPasteboardOnAppLifecycleChange {
  __weak __typeof(self) weakSelf = self;
  GetGeneralPasteboard(base::BindOnce(^(UIPasteboard* pasteboard) {
    [weakSelf handleAppLifecycleChangeWithPasteboard:pasteboard];
  }));
}

// Invokes `_callback` for an observed `UIPasteboardChangedNotification` unless
// `_callback` has already been notified for the current `changeCount`.
- (void)handlePasteboardChanged:(UIPasteboard*)pasteboard {
  if (!_callback) {
    return;
  }
  NSInteger changeCount = pasteboard.changeCount;
  if (_lastNotifiedChangeCount == changeCount) {
    return;
  }
  [self notifyCallbackWithPasteboard:pasteboard changeCount:changeCount];
}

// Records the initial `changeCount` baseline on an app lifecycle transition, or
// invokes `_callback` if a baseline was already recorded and the pasteboard
// changed since then.
- (void)handleAppLifecycleChangeWithPasteboard:(UIPasteboard*)pasteboard {
  if (!_callback) {
    return;
  }
  NSInteger changeCount = pasteboard.changeCount;
  if (_cachedChangeCount.has_value() && _cachedChangeCount != changeCount) {
    [self notifyCallbackWithPasteboard:pasteboard changeCount:changeCount];
    return;
  }
  _cachedChangeCount = changeCount;
}

// Records `changeCount` as both cached and notified, then invokes `_callback`.
- (void)notifyCallbackWithPasteboard:(UIPasteboard*)pasteboard
                         changeCount:(NSInteger)changeCount {
  _cachedChangeCount = changeCount;
  _lastNotifiedChangeCount = changeCount;
  // Copy the callback so calling `stopObserving` re-entrantly from inside
  // `Run()` does not destroy the callback state while it is executing.
  base::RepeatingCallback<void(UIPasteboard*)> callback = _callback;
  callback.Run(pasteboard);
}

@end
