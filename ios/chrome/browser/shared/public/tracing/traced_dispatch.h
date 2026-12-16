// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_PUBLIC_TRACING_TRACED_DISPATCH_H_
#define IOS_CHROME_BROWSER_SHARED_PUBLIC_TRACING_TRACED_DISPATCH_H_

#import <dispatch/dispatch.h>

#include "base/location.h"  // IWYU pragma: export

// Perfetto-traced wrappers around Grand Central Dispatch (GCD) primitives.
//
// Prefer `base::SequencedTaskRunner` and `base::ThreadPool` over GCD in
// Chromium code so tasks use Chromium's scheduler and are traced automatically.
// Use these helpers only when GCD is required (for example, before the Chromium
// message loop starts, when an Apple API requires a `dispatch_queue_t`, or from
// Swift via
// `//ios/chrome/browser/shared/public/tracing:traced_dispatch_swift`).
//
// When the `"toplevel"` trace category is disabled, these forward directly to
// the underlying `dispatch_*` functions with no extra block allocation. When
// enabled, they emit a `"RunGCDTask"` slice with `posted_from` source location
// metadata (`TaskExecution.posted_from_iid`) and, when `"toplevel.flow"` is
// enabled, link `"PostGCDTask"` to `"RunGCDTask"` with a `perfetto::Flow`.

// `block` must be a plain block, not created via `dispatch_block_create*`
// with barrier or QoS flags: when tracing is enabled, `block` is invoked inside
// an outer wrapper block, so submission-time block flags would not apply to the
// enqueued block. Add explicit barrier/QoS helpers if ObjC++ callers need them.

// Dispatches `block` asynchronously on `queue` with Perfetto tracing.
void TracedDispatchAsync(const base::Location& from_here,
                         dispatch_queue_t queue,
                         dispatch_block_t block);

// Dispatches `block` on `queue` after `when` with Perfetto tracing.
void TracedDispatchAfter(const base::Location& from_here,
                         dispatch_time_t when,
                         dispatch_queue_t queue,
                         dispatch_block_t block);

// Dispatches `block` synchronously on `queue` with Perfetto tracing.
void TracedDispatchSync(const base::Location& from_here,
                        dispatch_queue_t queue,
                        DISPATCH_NOESCAPE dispatch_block_t block);

#endif  // IOS_CHROME_BROWSER_SHARED_PUBLIC_TRACING_TRACED_DISPATCH_H_
