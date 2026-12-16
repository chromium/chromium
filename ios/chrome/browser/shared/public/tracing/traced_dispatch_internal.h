// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_PUBLIC_TRACING_TRACED_DISPATCH_INTERNAL_H_
#define IOS_CHROME_BROWSER_SHARED_PUBLIC_TRACING_TRACED_DISPATCH_INTERNAL_H_

#import <dispatch/dispatch.h>
#import <stdint.h>

// Internal C++ entry points used only by `TracedDispatchBridge` to bridge
// Swift compile-time `StaticString` caller metadata without exposing C++
// Perfetto headers to Swift.
//
// `function_name` and `file_name` may be `nullptr`; when non-null they must
// point to NUL-terminated UTF-8 strings with static storage duration (for
// example, from Swift `StaticString.utf8Start`).

// Sentinel flow ID indicating that no `"PostGCDTask"` flow was emitted.
inline constexpr uint64_t kTracedDispatchNoFlowId = 0;

// Returns true if the `"toplevel"` Perfetto trace category is enabled.
bool IsTracedDispatchEnabled();

// Wraps `block` so executing it on `queue` records `"RunGCDTask"` (and emits
// `"PostGCDTask"` immediately when `"toplevel.flow"` is enabled). Assumes the
// caller already checked `IsTracedDispatchEnabled()` (safe if tracing stops
// concurrently, since `TRACE_EVENT` becomes a no-op).
dispatch_block_t TracedDispatchWrapBlockAssumingTracingEnabled(
    const uint8_t* function_name,
    const uint8_t* file_name,
    int line_number,
    dispatch_queue_t queue,
    dispatch_block_t block);

// Emits `"PostGCDTask"` when `"toplevel.flow"` is enabled and returns the
// non-zero flow ID, or `kTracedDispatchNoFlowId` (0) when flow tracing is
// disabled.
uint64_t TracedDispatchMaybeEmitPostFlow();

// Executes `block` inside a `"RunGCDTask"` slice annotated with `queue`,
// optional non-zero `flow_id` (`kTracedDispatchNoFlowId` for none), and caller
// source location.
void TracedDispatchRunBlockWithSourceLocation(const uint8_t* function_name,
                                              const uint8_t* file_name,
                                              int line_number,
                                              dispatch_queue_t queue,
                                              uint64_t flow_id,
                                              DISPATCH_NOESCAPE dispatch_block_t
                                                  block);

#endif  // IOS_CHROME_BROWSER_SHARED_PUBLIC_TRACING_TRACED_DISPATCH_INTERNAL_H_
