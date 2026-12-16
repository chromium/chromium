// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/public/tracing/traced_dispatch.h"

#import <stdint.h>

#import "base/check.h"
#import "base/trace_event/interned_args_helper.h"
#import "base/trace_event/trace_event.h"
#import "base/trace_event/trace_id_helper.h"
#import "ios/chrome/browser/shared/public/tracing/traced_dispatch_internal.h"
#import "third_party/perfetto/protos/perfetto/trace/track_event/task_execution.pbzero.h"

namespace {

using base::trace_event::InternedSourceLocation;
using base::trace_event::TraceSourceLocation;

// Converts static UTF-8 pointers bridged from Swift `StaticString.utf8Start`
// into a `TraceSourceLocation`.
TraceSourceLocation MakeSourceLocation(const uint8_t* function_name,
                                       const uint8_t* file_name,
                                       int line_number) {
  return TraceSourceLocation(reinterpret_cast<const char*>(function_name),
                             reinterpret_cast<const char*>(file_name),
                             line_number);
}

// Emits a `"PostGCDTask"` flow-start event when `"toplevel.flow"` is enabled
// and returns a non-zero flow ID, or `kTracedDispatchNoFlowId` (0) if flow
// tracing is disabled. Matches `TaskAnnotator::WillQueueTask` by attaching
// `TaskExecution` only on execution (`"RunGCDTask"`), not on post.
uint64_t MaybeEmitPostFlow() {
  if (!TRACE_EVENT_CATEGORY_ENABLED("toplevel.flow")) {
    return kTracedDispatchNoFlowId;
  }

  uint64_t flow_id = kTracedDispatchNoFlowId;
  do {
    flow_id = base::trace_event::GetNextGlobalTraceId();
  } while (flow_id == kTracedDispatchNoFlowId);

  TRACE_EVENT_INSTANT("toplevel.flow", "PostGCDTask",
                      perfetto::Flow::ProcessScoped(flow_id));
  return flow_id;
}

// Executes `block` inside a `"RunGCDTask"` slice annotated with `location`,
// optional non-zero `flow_id`, and `queue`'s label (when debug annotations are
// not filtered).
void RunTracedBlock(const TraceSourceLocation& location,
                    uint64_t flow_id,
                    dispatch_queue_t queue,
                    DISPATCH_NOESCAPE dispatch_block_t block) {
  TRACE_EVENT("toplevel", "RunGCDTask", [&](perfetto::EventContext ctx) {
    ctx.event()->set_task_execution()->set_posted_from_iid(
        InternedSourceLocation::Get(&ctx, location));
    if (!ctx.ShouldFilterDebugAnnotations()) {
      if (const char* label = dispatch_queue_get_label(queue);
          label && label[0] != '\0') {
        ctx.AddDebugAnnotation("queue_label", label);
      }
    }
    if (flow_id != kTracedDispatchNoFlowId) {
      perfetto::TerminatingFlow::ProcessScoped(flow_id)(ctx);
    }
  });
  block();
}

// Wraps `block` assuming the caller already verified `IsTracedDispatchEnabled`.
// `location` is taken by value so the returned ObjC block copies it safely off
// the caller's stack.
dispatch_block_t WrapBlockAssumingTracingEnabled(TraceSourceLocation location,
                                                 dispatch_queue_t queue,
                                                 dispatch_block_t block) {
  CHECK(queue);
  CHECK(block);
  const uint64_t flow_id = MaybeEmitPostFlow();
  return ^{
    RunTracedBlock(location, flow_id, queue, block);
  };
}

}  // namespace

void TracedDispatchAsync(const base::Location& from_here,
                         dispatch_queue_t queue,
                         dispatch_block_t block) {
  CHECK(queue);
  CHECK(block);
  if (!IsTracedDispatchEnabled()) [[likely]] {
    dispatch_async(queue, block);
    return;
  }
  dispatch_async(queue, WrapBlockAssumingTracingEnabled(
                            TraceSourceLocation(from_here), queue, block));
}

void TracedDispatchAfter(const base::Location& from_here,
                         dispatch_time_t when,
                         dispatch_queue_t queue,
                         dispatch_block_t block) {
  CHECK(queue);
  CHECK(block);
  if (!IsTracedDispatchEnabled()) [[likely]] {
    dispatch_after(when, queue, block);
    return;
  }
  dispatch_after(when, queue,
                 WrapBlockAssumingTracingEnabled(TraceSourceLocation(from_here),
                                                 queue, block));
}

void TracedDispatchSync(const base::Location& from_here,
                        dispatch_queue_t queue,
                        DISPATCH_NOESCAPE dispatch_block_t block) {
  CHECK(queue);
  CHECK(block);
  if (!IsTracedDispatchEnabled()) [[likely]] {
    dispatch_sync(queue, block);
    return;
  }

  const TraceSourceLocation location(from_here);
  const uint64_t flow_id = MaybeEmitPostFlow();
  dispatch_sync(queue, ^{
    RunTracedBlock(location, flow_id, queue, block);
  });
}

// Internal helpers declared in traced_dispatch_internal.h (used by
// TracedDispatchBridge for Swift interop):

bool IsTracedDispatchEnabled() {
  return TRACE_EVENT_CATEGORY_ENABLED("toplevel");
}

dispatch_block_t TracedDispatchWrapBlockAssumingTracingEnabled(
    const uint8_t* function_name,
    const uint8_t* file_name,
    int line_number,
    dispatch_queue_t queue,
    dispatch_block_t block) {
  return WrapBlockAssumingTracingEnabled(
      MakeSourceLocation(function_name, file_name, line_number), queue, block);
}

uint64_t TracedDispatchMaybeEmitPostFlow() {
  return MaybeEmitPostFlow();
}

void TracedDispatchRunBlockWithSourceLocation(const uint8_t* function_name,
                                              const uint8_t* file_name,
                                              int line_number,
                                              dispatch_queue_t queue,
                                              uint64_t flow_id,
                                              DISPATCH_NOESCAPE dispatch_block_t
                                                  block) {
  CHECK(queue);
  CHECK(block);
  RunTracedBlock(MakeSourceLocation(function_name, file_name, line_number),
                 flow_id, queue, block);
}
