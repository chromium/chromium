// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_PUBLIC_TRACING_TRACED_DISPATCH_BRIDGE_H_
#define IOS_CHROME_BROWSER_SHARED_PUBLIC_TRACING_TRACED_DISPATCH_BRIDGE_H_

#import <Foundation/Foundation.h>
#import <dispatch/dispatch.h>
#import <stdint.h>

// Objective-C bridge for `traced_dispatch` imported privately by Swift via
// `traced_dispatch_bridge.modulemap`. In all methods below, `functionName` and
// `fileName` may be NULL; when non-NULL, they must point to NUL-terminated
// UTF-8 strings with static storage duration (for example, from Swift
// `StaticString.utf8Start`).
@interface TracedDispatchBridge : NSObject

// Returns YES if the `"toplevel"` Perfetto trace category is currently enabled.
+ (BOOL)isTracingEnabled;

// Wraps `block` so executing it on `queue` emits `"RunGCDTask"` (and emits
// `"PostGCDTask"` immediately when `"toplevel.flow"` is enabled). Callers
// should gate on `+isTracingEnabled` first to avoid extra allocations when
// tracing is off; safe if tracing stops concurrently.
+ (dispatch_block_t)wrapBlockAssumingTracingEnabled:(dispatch_block_t)block
                                            onQueue:(dispatch_queue_t)queue
                                       functionName:(const uint8_t*)functionName
                                           fileName:(const uint8_t*)fileName
                                         lineNumber:(int)lineNumber;

// Emits `"PostGCDTask"` on the calling thread when `"toplevel.flow"` is
// enabled and returns the non-zero flow ID. Returns 0 when flow tracing is
// disabled.
+ (uint64_t)maybeEmitPostFlow;

// Executes `block` inside a `"RunGCDTask"` slice annotated with `queue`,
// optional non-zero `flowID` (0 for none), and caller source location.
+ (void)runTracedBlockOnQueue:(dispatch_queue_t)queue
                       flowID:(uint64_t)flowID
                 functionName:(const uint8_t*)functionName
                     fileName:(const uint8_t*)fileName
                   lineNumber:(int)lineNumber
                        block:(void(NS_NOESCAPE ^)(void))block;

- (instancetype)init NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_SHARED_PUBLIC_TRACING_TRACED_DISPATCH_BRIDGE_H_
