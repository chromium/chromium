// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/public/tracing/traced_dispatch_bridge.h"

#import "ios/chrome/browser/shared/public/tracing/traced_dispatch_internal.h"

@implementation TracedDispatchBridge

+ (BOOL)isTracingEnabled {
  return IsTracedDispatchEnabled();
}

+ (dispatch_block_t)wrapBlockAssumingTracingEnabled:(dispatch_block_t)block
                                            onQueue:(dispatch_queue_t)queue
                                       functionName:(const uint8_t*)functionName
                                           fileName:(const uint8_t*)fileName
                                         lineNumber:(int)lineNumber {
  return TracedDispatchWrapBlockAssumingTracingEnabled(
      functionName, fileName, lineNumber, queue, block);
}

+ (uint64_t)maybeEmitPostFlow {
  return TracedDispatchMaybeEmitPostFlow();
}

+ (void)runTracedBlockOnQueue:(dispatch_queue_t)queue
                       flowID:(uint64_t)flowID
                 functionName:(const uint8_t*)functionName
                     fileName:(const uint8_t*)fileName
                   lineNumber:(int)lineNumber
                        block:(void(NS_NOESCAPE ^)(void))block {
  TracedDispatchRunBlockWithSourceLocation(functionName, fileName, lineNumber,
                                           queue, flowID, block);
}

@end
