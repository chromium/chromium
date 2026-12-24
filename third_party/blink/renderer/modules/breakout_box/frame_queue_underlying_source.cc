// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/breakout_box/frame_queue_underlying_source.h"

#include <algorithm>
#include <optional>

#include "base/feature_list.h"
#include "base/task/bind_post_task.h"
#include "base/task/single_thread_task_runner.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "media/base/video_frame_metadata.h"
#include "third_party/blink/public/common/performance/time_clamper.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_throw_dom_exception.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/streams/readable_stream_default_controller_with_script_scope.h"
#include "third_party/blink/renderer/modules/mediastream/media_timestamp_clamper.h"
#include "third_party/blink/renderer/modules/webcodecs/audio_data.h"
#include "third_party/blink/renderer/modules/webcodecs/video_frame.h"
#include "third_party/blink/renderer/modules/webcodecs/video_frame_monitor.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_wrappable.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/webrtc/api/frame_transformer_interface.h"

namespace blink {

BASE_FEATURE(kBreakoutBoxPreferCaptureTimestampInVideoFrames,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kBreakoutBoxInsertVideoCaptureTimestamp,
             base::FEATURE_DISABLED_BY_DEFAULT);

// VideoFrame capture and reference times can be page-controlled, so they use
// the dedicated media clamper, shared by all sources, like media timestamps
// elsewhere.
BASE_FEATURE(kBreakoutBoxFrameQueueDedicatedMediaTimestampClamper,
             base::FEATURE_ENABLED_BY_DEFAULT);

namespace {

media::VideoFrame::ID GetFrameId(
    const scoped_refptr<media::VideoFrame>& video_frame) {
  return video_frame->unique_id();
}

media::VideoFrame::ID GetFrameId(const scoped_refptr<media::AudioBuffer>&) {
  NOTREACHED();
}
}  // namespace

template <typename NativeFrameType>
FrameQueueUnderlyingSource<NativeFrameType>::FrameQueueUnderlyingSource(
    ScriptState* script_state,
    wtf_size_t max_queue_size,
    std::string device_id,
    wtf_size_t frame_pool_size,
    std::optional<base::ThreadType> thread_type)
    : FrameQueueUnderlyingSource(
          script_state,
          base::MakeRefCounted<FrameQueue<NativeFrameType>>(max_queue_size),
          std::move(device_id),
          frame_pool_size,
          thread_type) {}

template <typename NativeFrameType>
FrameQueueUnderlyingSource<NativeFrameType>::FrameQueueUnderlyingSource(
    ScriptState* script_state,
    wtf_size_t max_queue_size,
    std::optional<base::ThreadType> thread_type)
    : FrameQueueUnderlyingSource(script_state,
                                 max_queue_size,
                                 std::string(),
                                 /*frame_pool_size=*/0,
                                 thread_type) {}

template <typename NativeFrameType>
FrameQueueUnderlyingSource<NativeFrameType>::FrameQueueUnderlyingSource(
    ScriptState* script_state,
    scoped_refptr<FrameQueue<NativeFrameType>> queue,
    std::string device_id,
    wtf_size_t frame_pool_size,
    std::optional<base::ThreadType> thread_type)
    : UnderlyingSourceBase(script_state),
      realm_task_runner_(ExecutionContext::From(script_state)
                             ->GetTaskRunner(TaskType::kInternalMediaRealTime)),
      frame_queue_(std::move(queue)),
      device_id_(std::move(device_id)),
      frame_pool_size_(frame_pool_size),
      thread_type_(thread_type),
      realm_is_boostable_context_(
          ExecutionContext::From(script_state)->IsDedicatedWorkerGlobalScope()),
      self_handle_(MakeCrossThreadWeakHandle(this)) {
  DCHECK(device_id_.empty() || frame_pool_size_ > 0);
  auto q = Queue();
  if (q) {
    base::AutoLock locker(q->GetLock());
    initial_total_frames_ = q->TotalFramesLocked();
    initial_discarded_frames_ = q->DiscardedFramesLocked();
  }
}

template <typename NativeFrameType>
FrameQueueUnderlyingSource<NativeFrameType>::FrameQueueUnderlyingSource(
    ScriptState* script_state,
    FrameQueueUnderlyingSource<NativeFrameType>* other_source)
    : FrameQueueUnderlyingSource(script_state,
                                 other_source->Queue(),
                                 other_source->device_id_,
                                 other_source->frame_pool_size_,
                                 other_source->thread_type_) {}

template <typename NativeFrameType>
ScriptPromise<IDLUndefined> FrameQueueUnderlyingSource<NativeFrameType>::Pull(
    ScriptState* script_state,
    ExceptionState&) {
  DCHECK(realm_task_runner_->RunsTasksInCurrentSequence());
  auto frame_queue = Queue();
  if (!frame_queue)
    return ToResolvedUndefinedPromise(script_state);

  frame_queue->IncrementPendingPulls();

  if (!frame_queue->IsEmpty()) {
    // Enqueuing the frame in the stream controller synchronously can lead to a
    // state where the JS code issuing and handling the read requests keeps
    // executing and prevents other tasks from executing. To avoid this, enqueue
    // the frame on another task. See https://crbug.com/1216445#c1
    realm_task_runner_->PostTask(
        FROM_HERE,
        blink::BindOnce(&FrameQueueUnderlyingSource<
                            NativeFrameType>::MaybeSendFrameFromQueueToStream,
                        WrapPersistent(this)));
  }
  return ToResolvedUndefinedPromise(script_state);
}

template <typename NativeFrameType>
ScriptPromise<IDLUndefined> FrameQueueUnderlyingSource<NativeFrameType>::Start(
    ScriptState* script_state) {
  DCHECK(realm_task_runner_->RunsTasksInCurrentSequence());
  bool queue_closed = false;
  if (auto frame_queue = Queue()) {
    base::AutoLock locker(frame_queue->GetLock());
    queue_closed = frame_queue->IsClosedLocked();
  }
  if (is_closed_) {
    // This was intended to be closed before Start() was called.
    CloseController();
  } else if (queue_closed) {
    // The source consuming the queue closed before this one started, e.g. the
    // host was closed while its stream was being transferred. Nothing will
    // deliver frames or close this source later, so close it now instead of
    // leaving the stream open forever.
    Close();
  } else {
    if (!StartFrameDelivery()) {
      // There is only one way in which this can fail for now. Perhaps
      // implementations should return their own failure messages.
      V8ThrowDOMException::Throw(script_state->GetIsolate(),
                                 DOMExceptionCode::kInvalidStateError,
                                 "Invalid track");
      return EmptyPromise();
    }
  }

  return ToResolvedUndefinedPromise(script_state);
}

template <typename NativeFrameType>
ScriptPromise<IDLUndefined> FrameQueueUnderlyingSource<NativeFrameType>::Cancel(
    ScriptState* script_state,
    ScriptValue reason,
    ExceptionState&) {
  DCHECK(realm_task_runner_->RunsTasksInCurrentSequence());
  Close();
  return ToResolvedUndefinedPromise(script_state);
}

template <typename NativeFrameType>
void FrameQueueUnderlyingSource<NativeFrameType>::ContextDestroyed() {
  DCHECK(realm_task_runner_->RunsTasksInCurrentSequence());
  Close();
  UnderlyingSourceBase::ContextDestroyed();
}

template <typename NativeFrameType>
wtf_size_t FrameQueueUnderlyingSource<NativeFrameType>::MaxQueueSize() const {
  auto queue = Queue();
  return queue ? queue->MaxSize() : 0;
}

template <typename NativeFrameType>
void FrameQueueUnderlyingSource<NativeFrameType>::Close() {
  DCHECK(realm_task_runner_->RunsTasksInCurrentSequence());
  if (is_closed_)
    return;

  is_closed_ = true;
  realm_thread_type_lease_ = std::nullopt;
  if (GetExecutionContext()) {
    StopFrameDelivery();
    CloseController();
  }
  scoped_refptr<base::SequencedTaskRunner> transferred_runner;
  std::optional<CrossThreadHandle<FrameQueueUnderlyingSource<NativeFrameType>>>
      transferred_source_handle;
  {
    base::AutoLock locker(lock_);
    transferred_runner = std::move(transferred_runner_);
    if (transferred_source_handle_) {
      transferred_source_handle.emplace(std::move(*transferred_source_handle_));
      transferred_source_handle_.reset();
    }
  }
  if (transferred_source_handle && transferred_runner) {
    PostCrossThreadTask(
        *transferred_runner, FROM_HERE,
        CrossThreadBindOnce(&FrameQueueUnderlyingSource<NativeFrameType>::Close,
                            MakeUnwrappingCrossThreadHandle(
                                std::move(*transferred_source_handle))));
  }
  scoped_refptr<FrameQueue<NativeFrameType>> frame_queue;
  Deque<NativeFrameType> frames_to_destroy;
  {
    base::AutoLock locker(lock_);
    // Taking |frame_queue_| releases our reference to the queue once
    // |frame_queue| goes out of scope. If this was the last reference (i.e.,
    // not transferred), it will destroy the queue and any remaining frames in
    // it.
    frame_queue = std::move(frame_queue_);
    if (frame_queue) {
      base::AutoLock queue_locker(frame_queue->GetLock());
      if (!transferred_source_handle) {
        // Close the queue under the same lock as the discard below, so that no
        // frame can be pushed after it.
        frame_queue->CloseLocked();
        // This source is the active consumer of the queue, so its pending
        // pulls are no longer relevant. If the source was transferred, the
        // pending pulls belong to the transferred source, which will reset
        // them when it processes the Close() task posted above.
        frame_queue->ResetPendingPullsLocked();
        frame_queue->IncrementDiscardedFramesLocked(frame_queue->SizeLocked());
        if (MustUseMonitor()) {
          base::AutoLock monitor_locker(GetMonitorLock());
          while (!frame_queue->IsEmptyLocked()) {
            std::optional<NativeFrameType> popped_frame =
                frame_queue->PopLocked();
            MonitorPopFrameLocked(popped_frame.value());
            frames_to_destroy.push_back(std::move(popped_frame.value()));
          }
        } else {
          while (!frame_queue->IsEmptyLocked()) {
            std::optional<NativeFrameType> popped_frame =
                frame_queue->PopLocked();
            frames_to_destroy.push_back(std::move(popped_frame.value()));
          }
        }
      }
      closed_total_frames_ =
          frame_queue->TotalFramesLocked() - initial_total_frames_;
      closed_discarded_frames_ =
          frame_queue->DiscardedFramesLocked() - initial_discarded_frames_;
      if (transferred_source_handle) {
        // These frames will be discarded by the transferred source when it
        // processes the Close() task, so we must account for them now before
        // we release our reference to the shared queue.
        closed_discarded_frames_ += frame_queue->SizeLocked();
      }
    }
  }

  // frames_to_destroy goes out of scope here: Popped frames are destroyed (if
  // any were popped).
  // frame_queue goes out of scope here: The queue and remaining frames are
  // destroyed if this was the last reference.
}

template <typename NativeFrameType>
void FrameQueueUnderlyingSource<NativeFrameType>::QueueFrame(
    NativeFrameType media_frame) {
  scoped_refptr<FrameQueue<NativeFrameType>> frame_queue;
  scoped_refptr<base::SequencedTaskRunner> transferred_runner;
  std::optional<CrossThreadHandle<FrameQueueUnderlyingSource<NativeFrameType>>>
      transferred_source_handle;
  {
    base::AutoLock locker(lock_);
    frame_queue = frame_queue_;
    if (!frame_queue) {
      closed_total_frames_++;
      closed_discarded_frames_++;
      return;
    }

    // Push `media_frame` under `lock_`, before checking for pending pulls.
    // Holding `lock_` keeps this source's `Close()` from draining the queue
    // between getting `frame_queue` and the push. A transferred consumer's
    // `Close()` doesn't hold `lock_`. It marks the queue closed while draining
    // it under the queue lock, so the closed check below drops any frame that
    // arrives after that drain.
    {
      // Hold the queue lock only for the closed check and the push; copying
      // the transferred source handle below takes a process-wide lock.
      base::AutoLock queue_locker(frame_queue->GetLock());
      if (frame_queue->IsClosedLocked()) {
        frame_queue->IncrementTotalFramesLocked();
        frame_queue->IncrementDiscardedFramesLocked();
        return;
      }
      if (MustUseMonitor()) {
        base::AutoLock monitor_locker(GetMonitorLock());
        std::optional<NativeFrameType> oldest_frame = frame_queue->PeekLocked();
        NewFrameAction action =
            AnalyzeNewFrameLocked(media_frame, oldest_frame);
        switch (action) {
          case NewFrameAction::kPush: {
            MonitorPushFrameLocked(media_frame);
            std::optional<NativeFrameType> replaced_frame =
                frame_queue->PushLocked(std::move(media_frame));
            if (replaced_frame.has_value()) {
              MonitorPopFrameLocked(replaced_frame.value());
            }
            break;
          }
          case NewFrameAction::kReplace: {
            MonitorPushFrameLocked(media_frame);
            if (oldest_frame.has_value()) {
              MonitorPopFrameLocked(oldest_frame.value());
            }

            // Explicitly pop the old frame and push the new one since the
            // `frame_pool_size_` limit has been reached and it may be smaller
            // than the maximum size of `frame_queue`.
            if (frame_queue->PopLocked().has_value()) {
              frame_queue->IncrementDiscardedFramesLocked();
            }
            // Pushing should be safe without drop since we just popped a frame.
            frame_queue->PushLocked(std::move(media_frame));
            break;
          }
          case NewFrameAction::kDrop:
            // Drop `media_frame` by returning without doing anything with it.
            frame_queue->IncrementTotalFramesLocked();
            frame_queue->IncrementDiscardedFramesLocked();
            return;
        }
      } else {
        frame_queue->PushLocked(std::move(media_frame));
      }
    }

    if (transferred_source_handle_ && transferred_runner_) {
      transferred_runner = transferred_runner_;
      transferred_source_handle.emplace(*transferred_source_handle_);
    }
  }

  // The pending pulls live in the shared queue, so this is correct whether the
  // consumer is this source or a transferred source on another thread.
  // No wake-up is lost: this function pushes before checking for pending
  // pulls, and `Pull()` increments the pending pulls before checking whether
  // the queue is empty. Since the queue's lock serializes these steps, at
  // least one of `Pull()` and `QueueFrame()` posts
  // `MaybeSendFrameFromQueueToStream()`.
  if (!frame_queue->HasPendingPulls()) {
    return;
  }

  // Wake up whichever source is currently consuming the queue.
  if (transferred_source_handle) {
    PostCrossThreadTask(
        *transferred_runner, FROM_HERE,
        CrossThreadBindOnce(
            &FrameQueueUnderlyingSource<
                NativeFrameType>::MaybeSendFrameFromQueueToStream,
            MakeUnwrappingCrossThreadHandle(
                std::move(*transferred_source_handle))));
  } else {
    // Use the pre-initialized weak |self_handle_| because CrossThreadHandle
    // cannot be constructed off the creation thread and a strong member handle
    // would prevent |this| from being garbage-collected.
    PostCrossThreadTask(
        *realm_task_runner_, FROM_HERE,
        CrossThreadBindOnce(
            &FrameQueueUnderlyingSource<
                NativeFrameType>::MaybeSendFrameFromQueueToStream,
            MakeUnwrappingCrossThreadWeakHandle(self_handle_)));
  }
}

template <typename NativeFrameType>
void FrameQueueUnderlyingSource<NativeFrameType>::Trace(
    Visitor* visitor) const {
  UnderlyingSourceBase::Trace(visitor);
}

template <typename NativeFrameType>
int FrameQueueUnderlyingSource<NativeFrameType>::NumPendingPullsForTesting()
    const {
  auto frame_queue = Queue();
  return frame_queue ? frame_queue->NumPendingPulls() : 0;
}

template <typename NativeFrameType>
double FrameQueueUnderlyingSource<NativeFrameType>::DesiredSizeForTesting()
    const {
  DCHECK(realm_task_runner_->RunsTasksInCurrentSequence());
  return Controller()->DesiredSize();
}

template <typename NativeFrameType>
void FrameQueueUnderlyingSource<NativeFrameType>::TransferSource(
    scoped_refptr<base::SequencedTaskRunner> transferred_runner,
    CrossThreadHandle<FrameQueueUnderlyingSource<NativeFrameType>>
        transferred_source,
    base::TimeTicks time_origin,
    bool is_cross_origin_isolated) {
  DCHECK(realm_task_runner_->RunsTasksInCurrentSequence());
  if (is_closed_) {
    // This source closed before it knew about the transferred source, so its
    // Close() could not close that source, and nothing else will.
    PostCrossThreadTask(
        *transferred_runner, FROM_HERE,
        CrossThreadBindOnce(
            &FrameQueueUnderlyingSource<NativeFrameType>::Close,
            MakeUnwrappingCrossThreadHandle(std::move(transferred_source))));
    return;
  }
  UpdateRealmInfo(time_origin, is_cross_origin_isolated);
  {
    base::AutoLock locker(lock_);
    if (!transferred_source_cleared_) {
      DCHECK(!transferred_source_handle_);
      transferred_runner_ = std::move(transferred_runner);
      transferred_source_handle_.emplace(std::move(transferred_source));
      // |frame_queue_|, including its pending-pull count, is shared with the
      // transferred source. Any pulls pending at this point were issued by
      // this source's stream, which CloseController() closes below, so they
      // will never be fulfilled. Reset the count so they are not attributed
      // to the transferred source; otherwise it would be sent frames for
      // reads it never issued, possibly before its stream has started.
      //
      // This cannot discard a pull issued by the transferred source: the
      // destination stream first reads the cross-realm stream piped from this
      // source's stream, and only starts pulling the transferred source after
      // that stream closes, which requires the CloseController() call below.
      if (frame_queue_) {
        frame_queue_->ResetPendingPulls();
      }
    }
  }
  CloseController();
}

template <typename NativeFrameType>
void FrameQueueUnderlyingSource<NativeFrameType>::ClearTransferredSource() {
  DCHECK(realm_task_runner_->RunsTasksInCurrentSequence());
  base::AutoLock locker(lock_);
  transferred_source_cleared_ = true;
  transferred_source_handle_.reset();
  transferred_runner_ = nullptr;
  auto frame_queue = std::move(frame_queue_);
  if (frame_queue) {
    base::AutoLock queue_locker(frame_queue->GetLock());
    closed_total_frames_ =
        frame_queue->TotalFramesLocked() - initial_total_frames_;
    closed_discarded_frames_ = frame_queue->DiscardedFramesLocked() -
                               initial_discarded_frames_ +
                               frame_queue->SizeLocked();
  }
}

template <typename NativeFrameType>
void FrameQueueUnderlyingSource<NativeFrameType>::CloseController() {
  DCHECK(realm_task_runner_->RunsTasksInCurrentSequence());
  // This can be called during stream construction while Controller() is still
  // false.
  if (Controller())
    Controller()->Close();
}

template <typename NativeFrameType>
void FrameQueueUnderlyingSource<
    NativeFrameType>::MaybeSendFrameFromQueueToStream() {
  DCHECK(realm_task_runner_->RunsTasksInCurrentSequence());
  scoped_refptr<FrameQueue<NativeFrameType>> frame_queue;
  {
    base::AutoLock locker(lock_);
    // Once this source has been transferred, the pending pulls in the shared
    // queue belong to the transferred source. A wake-up task posted before the
    // transfer must not consume them, nor pop frames into our closed
    // controller.
    if (transferred_source_handle_ || transferred_source_cleared_) {
      return;
    }
    frame_queue = frame_queue_;
  }
  if (!frame_queue) {
    return;
  }

  if (!frame_queue->HasPendingPulls() || frame_queue->IsEmpty()) {
    return;
  }

  // Post one DeliverFrame() task per pending pull, without popping here: a
  // frame popped for a read that was rejected in the meantime (e.g. by
  // reader.releaseLock()) would be enqueued with no read waiting, and
  // cancelling would then drop it from the stream's internal queue without
  // close(). See DeliverFrame().
  //
  // It has been observed that if the time between JS read() operations
  // is longer than the time between new frames, other tasks get delayed
  // and the page freezes. Delivering in a separate task avoids this problem.
  // See https://crbug.com/1490501
  //
  // A task delivers at most one frame, so post no more tasks than the number
  // of queued frames. Under-posting is safe: a task that finds the queue
  // empty leaves the pending pull in place, and the next QueueFrame() posts
  // a delivery task for it.
  const int num_tasks = std::min(frame_queue->NumPendingPulls(),
                                 static_cast<int>(frame_queue->Size()));
  for (int i = 0; i < num_tasks; ++i) {
    realm_task_runner_->PostTask(
        FROM_HERE,
        blink::BindOnce(
            &FrameQueueUnderlyingSource<NativeFrameType>::DeliverFrame,
            WrapPersistent(this)));
  }
}

template <typename NativeFrameType>
void FrameQueueUnderlyingSource<NativeFrameType>::DeliverFrame() {
  DCHECK(realm_task_runner_->RunsTasksInCurrentSequence());
  scoped_refptr<FrameQueue<NativeFrameType>> frame_queue;
  {
    base::AutoLock locker(lock_);
    // Once this source has been transferred, the pending pulls in the shared
    // queue belong to the transferred source. A delivery task posted before
    // the transfer must not consume them, nor pop frames into our closed
    // controller.
    if (transferred_source_handle_ || transferred_source_cleared_) {
      return;
    }
    frame_queue = frame_queue_;
  }
  if (!frame_queue) {
    return;
  }

  // Pop only if the read that caused this pull is still waiting: the stream
  // has no buffer (HWM 0), so a frame enqueued without a waiting read would
  // be dropped without close() if the stream is cancelled.
  if (!Controller() || !GetExecutionContext() ||
      GetExecutionContext()->IsContextDestroyed() ||
      !Controller()->CanCloseOrEnqueue() ||
      Controller()->GetNumReadRequests() == 0) {
    // The pending pull can never be fulfilled; clear it so wake-ups are not
    // posted against it.
    frame_queue->ResetPendingPulls();
    return;
  }

  std::optional<NativeFrameType> media_frame = frame_queue->Pop();
  if (!media_frame.has_value()) {
    // A read is waiting but the queue is empty. Keep the pending pull so the
    // next QueueFrame() posts another delivery task.
    return;
  }

  if (realm_is_boostable_context_ && !realm_thread_type_lease_.has_value() &&
      thread_type_.has_value()) {
    realm_thread_type_lease_.emplace(thread_type_.value());
  }

  media::VideoFrame::ID frame_id = MustUseMonitor()
                                       ? GetFrameId(media_frame.value())
                                       : media::VideoFrame::ID();
  // Update the monitor after creating the Blink VideoFrame to avoid
  // temporarily removing the frame from the monitor.
  ScriptWrappable* blink_frame = MakeBlinkFrame(std::move(media_frame.value()));
  MaybeMonitorPopFrameId(frame_id);
  frame_queue->DecrementPendingPulls();
  Controller()->Enqueue(blink_frame);
}

template <typename NativeFrameType>
bool FrameQueueUnderlyingSource<NativeFrameType>::MustUseMonitor() const {
  return !device_id_.empty();
}

template <typename NativeFrameType>
base::Lock& FrameQueueUnderlyingSource<NativeFrameType>::GetMonitorLock() {
  DCHECK(MustUseMonitor());
  return VideoFrameMonitor::Instance().GetLock();
}

template <typename NativeFrameType>
void FrameQueueUnderlyingSource<NativeFrameType>::MaybeMonitorPopFrameId(
    media::VideoFrame::ID frame_id) {
  if (!MustUseMonitor())
    return;
  VideoFrameMonitor::Instance().OnCloseFrame(device_id_, frame_id);
}

template <typename NativeFrameType>
void FrameQueueUnderlyingSource<NativeFrameType>::MonitorPopFrameLocked(
    const NativeFrameType& media_frame) {
  DCHECK(MustUseMonitor());
  media::VideoFrame::ID frame_id = GetFrameId(media_frame);
  // Note: This is GetMonitorLock(), which is required, but the static checker
  // doesn't figure it out.
  VideoFrameMonitor::Instance().GetLock().AssertAcquired();
  VideoFrameMonitor::Instance().OnCloseFrameLocked(device_id_, frame_id);
}

template <typename NativeFrameType>
void FrameQueueUnderlyingSource<NativeFrameType>::MonitorPushFrameLocked(
    const NativeFrameType& media_frame) {
  DCHECK(MustUseMonitor());
  media::VideoFrame::ID frame_id = GetFrameId(media_frame);
  VideoFrameMonitor::Instance().GetLock().AssertAcquired();
  VideoFrameMonitor::Instance().OnOpenFrameLocked(device_id_, frame_id);
}

template <typename NativeFrameType>
typename FrameQueueUnderlyingSource<NativeFrameType>::NewFrameAction
FrameQueueUnderlyingSource<NativeFrameType>::AnalyzeNewFrameLocked(
    const NativeFrameType& new_frame,
    const std::optional<NativeFrameType>& oldest_frame) {
  DCHECK(MustUseMonitor());
  std::optional<media::VideoFrame::ID> oldest_frame_id;
  if (oldest_frame.has_value())
    oldest_frame_id = GetFrameId(oldest_frame.value());

  VideoFrameMonitor& monitor = VideoFrameMonitor::Instance();
  monitor.GetLock().AssertAcquired();
  wtf_size_t num_total_frames = monitor.NumFramesLocked(device_id_);
  if (num_total_frames < frame_pool_size_) {
    // The limit is not reached yet.
    return NewFrameAction::kPush;
  }

  media::VideoFrame::ID new_frame_id = GetFrameId(new_frame);
  if (monitor.NumRefsLocked(device_id_, new_frame_id) > 0) {
    // The new frame is already in another queue or exposed to JS, so adding
    // it to the queue would not count against the limit.
    return NewFrameAction::kPush;
  }

  if (!oldest_frame_id.has_value()) {
    // The limit has been reached and there is nothing that can be replaced.
    return NewFrameAction::kDrop;
  }

  if (monitor.NumRefsLocked(device_id_, oldest_frame_id.value()) == 1) {
    // The frame pool size limit has been reached. However, we can safely
    // replace the oldest frame in our queue, since it is not referenced
    // elsewhere.
    return NewFrameAction::kReplace;
  }

  return NewFrameAction::kDrop;
}

template <>
ScriptWrappable*
FrameQueueUnderlyingSource<scoped_refptr<media::VideoFrame>>::MakeBlinkFrame(
    scoped_refptr<media::VideoFrame> media_frame) {
  DCHECK(realm_task_runner_->RunsTasksInCurrentSequence());
  if (base::FeatureList::IsEnabled(kBreakoutBoxInsertVideoCaptureTimestamp)) {
    if (!first_frame_ticks_) {
      first_frame_ticks_ = base::TimeTicks::Now() - media_frame->timestamp();
    }

    if (!media_frame->metadata().capture_begin_time &&
        !media_frame->metadata().reference_time) {
      media_frame->metadata().capture_begin_time =
          *first_frame_ticks_ + media_frame->timestamp();
      media_frame->metadata().reference_time =
          *first_frame_ticks_ + media_frame->timestamp();
    }
  }
  TRACE_EVENT(
      "media", "FrameQueueUnderlyingSource::MakeBlinkFrame", "ts",
      media_frame->timestamp(), "rt",
      media_frame->metadata().reference_time.value_or(base::TimeTicks()), "cbt",
      media_frame->metadata().capture_begin_time.value_or(base::TimeTicks()));

  // Timestamps emitted to the page must have a clamped resolution.
  auto* ec = GetExecutionContext();
  auto timestamp = media_frame->timestamp();
  if (base::FeatureList::IsEnabled(
          kBreakoutBoxPreferCaptureTimestampInVideoFrames)) {
    const media::VideoFrameMetadata& metadata = media_frame->metadata();
    const std::optional<base::TimeTicks> frame_time =
        metadata.capture_begin_time ? metadata.capture_begin_time
                                    : metadata.reference_time;
    if (frame_time) {
      const base::TimeDelta time = *frame_time - base::TimeTicks();
      if (base::FeatureList::IsEnabled(
              kBreakoutBoxFrameQueueDedicatedMediaTimestampClamper)) {
        timestamp = ClampMediaTimeResolutionAsTimeDelta(
            time, ec->CrossOriginIsolatedCapability());
      } else {
        timestamp = time_clamper_.ClampTimeResolution(
            time, ec->CrossOriginIsolatedCapability());
      }
    }
  }

  return MakeGarbageCollected<VideoFrame>(std::move(media_frame), ec,
                                          device_id_,
                                          /*sk_image=*/nullptr, timestamp);
}

template <>
ScriptWrappable*
FrameQueueUnderlyingSource<scoped_refptr<media::AudioBuffer>>::MakeBlinkFrame(
    scoped_refptr<media::AudioBuffer> media_frame) {
  DCHECK(realm_task_runner_->RunsTasksInCurrentSequence());
  return MakeGarbageCollected<AudioData>(std::move(media_frame));
}

template <>
bool FrameQueueUnderlyingSource<
    scoped_refptr<media::AudioBuffer>>::MustUseMonitor() const {
  return false;
}

template <typename NativeFrameType>
uint64_t FrameQueueUnderlyingSource<NativeFrameType>::TotalFrames() const {
  base::AutoLock locker(lock_);
  if (frame_queue_) {
    return frame_queue_->TotalFrames() - initial_total_frames_;
  }
  return closed_total_frames_;
}

template <typename NativeFrameType>
uint64_t FrameQueueUnderlyingSource<NativeFrameType>::DiscardedFrames() const {
  base::AutoLock locker(lock_);
  if (frame_queue_) {
    return frame_queue_->DiscardedFrames() - initial_discarded_frames_;
  }
  return closed_discarded_frames_;
}

template <typename NativeFrameType>
uint64_t FrameQueueUnderlyingSource<NativeFrameType>::DiscardedAndQueuedFrames()
    const {
  base::AutoLock locker(lock_);
  if (frame_queue_) {
    base::AutoLock queue_locker(frame_queue_->GetLock());
    return frame_queue_->DiscardedFramesLocked() - initial_discarded_frames_ +
           frame_queue_->SizeLocked();
  }
  return closed_discarded_frames_;
}

template class MODULES_TEMPLATE_EXPORT
    FrameQueueUnderlyingSource<scoped_refptr<media::AudioBuffer>>;
template class MODULES_TEMPLATE_EXPORT
    FrameQueueUnderlyingSource<scoped_refptr<media::VideoFrame>>;

}  // namespace blink
