// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_BREAKOUT_BOX_FRAME_QUEUE_UNDERLYING_SOURCE_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_BREAKOUT_BOX_FRAME_QUEUE_UNDERLYING_SOURCE_H_

#include <optional>

#include "base/feature_list.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "media/base/audio_buffer.h"
#include "media/base/video_frame.h"
#include "third_party/blink/public/common/performance/time_clamper.h"
#include "third_party/blink/renderer/core/streams/underlying_source_base.h"
#include "third_party/blink/renderer/modules/breakout_box/frame_queue.h"
#include "third_party/blink/renderer/modules/modules_export.h"
#include "third_party/blink/renderer/platform/heap/cross_thread_handle.h"
#include "third_party/blink/renderer/platform/wtf/deque.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

namespace blink {

MODULES_EXPORT BASE_DECLARE_FEATURE(kBreakoutBoxInsertVideoCaptureTimestamp);

// Kill switch for clamping VideoFrame capture and reference times with the
// dedicated media TimeClamper instead of a per-source TimeClamper.
MODULES_EXPORT BASE_DECLARE_FEATURE(
    kBreakoutBoxFrameQueueDedicatedMediaTimestampClamper);

template <typename NativeFrameType>
class FrameQueueUnderlyingSource : public UnderlyingSourceBase {
 public:
  using TransferFramesCB = CrossThreadFunction<void(NativeFrameType)>;

  // Initializes a new FrameQueueUnderlyingSource with a new internal circular
  // queue that can hold up to |queue_size| elements. If a nonempty |device_id|
  // is given, it will be used as a key to monitor open frames.
  FrameQueueUnderlyingSource(ScriptState*,
                             wtf_size_t queue_size,
                             std::string device_id,
                             wtf_size_t frame_pool_size,
                             std::optional<base::ThreadType> thread_type);
  FrameQueueUnderlyingSource(ScriptState*,
                             wtf_size_t queue_size,
                             std::optional<base::ThreadType> thread_type);
  ~FrameQueueUnderlyingSource() override = default;

  FrameQueueUnderlyingSource(const FrameQueueUnderlyingSource&) = delete;
  FrameQueueUnderlyingSource& operator=(const FrameQueueUnderlyingSource&) =
      delete;

  // UnderlyingSourceBase
  ScriptPromise<IDLUndefined> Pull(ScriptState*, ExceptionState&) override;
  ScriptPromise<IDLUndefined> Start(ScriptState*) override;
  ScriptPromise<IDLUndefined> Cancel(ScriptState*,
                                     ScriptValue reason,
                                     ExceptionState&) override;

  // ExecutionLifecycleObserver
  void ContextDestroyed() override;

  wtf_size_t MaxQueueSize() const;

  // Clears all internal state and closes the UnderlyingSource's Controller.
  // Must be called on |realm_task_runner_|.
  virtual void Close();

  bool IsClosed() { return is_closed_; }

  // Start or stop the delivery of frames via QueueFrame().
  // Must be called on |realm_task_runner_|.
  virtual bool StartFrameDelivery() = 0;
  virtual void StopFrameDelivery() = 0;
  virtual void UpdateRealmInfo(base::TimeTicks time_origin,
                               bool is_cross_origin_isolated) {}

  // Delivers a new frame to this source.
  void QueueFrame(NativeFrameType);

  int NumPendingPullsForTesting() const;
  double DesiredSizeForTesting() const;
  uint64_t TotalFrames() const;
  uint64_t DiscardedFrames() const;
  uint64_t DiscardedAndQueuedFrames() const;

  void Trace(Visitor*) const override;

  std::optional<base::ThreadType> GetRealmThreadTypeLeasedForTesting() const {
    if (realm_thread_type_lease_) {
      return realm_thread_type_lease_->thread_type();
    }
    return std::nullopt;
  }

  void SetRealmIsBoostableContextForTesting(bool is_boostable) {
    realm_is_boostable_context_ = is_boostable;
  }

  bool HasTransferredSourceForTesting() const {
    base::AutoLock locker(lock_);
    return transferred_source_handle_.has_value();
  }

  // Due to a potential race condition between the transferred source's heap
  // being destroyed and the Close() method being called, we need to explicitly
  // clear |transferred_source_handle_| when its context is being destroyed.
  void ClearTransferredSource();

 protected:
  // Initializes a new FrameQueueUnderlyingSource whose |frame_queue_|
  // references the same internal circular queue as |other_source|.
  FrameQueueUnderlyingSource(
      ScriptState*,
      FrameQueueUnderlyingSource<NativeFrameType>* other_source);
  FrameQueueUnderlyingSource(ScriptState*,
                             scoped_refptr<FrameQueue<NativeFrameType>> queue,
                             std::string device_id,
                             wtf_size_t frame_pool_size,
                             std::optional<base::ThreadType> thread_type);

  // Returns a reference-counted pointer to the internal queue. To avoid race
  // conditions, callers should store the result in a local variable, check it
  // for null, and use the local variable for the duration of the function.
  // Repeatedly calling Queue() is unsafe because the internal queue could be
  // cleared concurrently by another thread between calls.
  scoped_refptr<FrameQueue<NativeFrameType>> Queue() const {
    base::AutoLock locker(lock_);
    return frame_queue_;
  }
  const std::string& DeviceId() const { return device_id_; }
  wtf_size_t FramePoolSize() const { return frame_pool_size_; }
  std::optional<base::ThreadType> ThreadType() const { return thread_type_; }

  scoped_refptr<base::SequencedTaskRunner> GetRealmRunner() {
    return realm_task_runner_;
  }

  // Sets |transferred_source| as the new target for frames arriving via
  // QueueFrame(). |transferred_source| will pull frames from the same circular
  // queue. If this source is already closed, closes |transferred_source|
  // instead. Must be called on |realm_task_runner_|.
  void TransferSource(
      scoped_refptr<base::SequencedTaskRunner> transferred_runner,
      CrossThreadHandle<FrameQueueUnderlyingSource<NativeFrameType>>
          transferred_source,
      base::TimeTicks time_origin = base::TimeTicks(),
      bool is_cross_origin_isolated = false);

  bool MustUseMonitor() const;

 private:
  // Must be called on |realm_task_runner_|.
  void CloseController();

  // Posts a DeliverFrame() task for each pending pull. Must be called on
  // |realm_task_runner_|.
  void MaybeSendFrameFromQueueToStream();

  // Pops and enqueues one frame if the read that caused its pull is still
  // waiting; otherwise resets the stale pending pulls and leaves the frame
  // queued. Must be called on |realm_task_runner_|.
  void DeliverFrame();

  base::Lock& GetMonitorLock();

  void MaybeMonitorPopFrameId(media::VideoFrame::ID frame_id);
  void MonitorPopFrameLocked(const NativeFrameType& media_frame)
      EXCLUSIVE_LOCKS_REQUIRED(GetMonitorLock());
  void MonitorPushFrameLocked(const NativeFrameType& media_frame)
      EXCLUSIVE_LOCKS_REQUIRED(GetMonitorLock());

  enum class NewFrameAction { kPush, kReplace, kDrop };
  NewFrameAction AnalyzeNewFrameLocked(
      const NativeFrameType& media_frame,
      const std::optional<NativeFrameType>& old_frame);

  // Creates a JS frame (VideoFrame or AudioData) backed by |media_frame|.
  // Must be called on |realm_task_runner_|.
  ScriptWrappable* MakeBlinkFrame(NativeFrameType media_frame);

  bool is_closed_ = false;

  // Main task runner for the window or worker context this source runs on.
  const scoped_refptr<base::SequencedTaskRunner> realm_task_runner_;

  mutable base::Lock lock_;
  // |frame_queue_| is a reference to an internal circular queue prior to the
  // stream controller's queue. It allows dropping older frames in case frames
  // accumulate due to slow consumption. Frames are normally pushed on a
  // background task runner (for example, the IO thread) and popped on
  // |realm_task_runner_|. While `FrameQueue`'s own internal lock synchronizes
  // the shared queue's contents across sources and threads, `lock_` guards the
  // `frame_queue_` `scoped_refptr` itself against concurrent reads (e.g., in
  // `QueueFrame()`) and resets (in `Close()` and `ClearTransferredSource()`).
  scoped_refptr<FrameQueue<NativeFrameType>> frame_queue_ GUARDED_BY(lock_);
  // If the stream backed by this source is transferred to another in-process
  // realm (e.g., a Worker), |transferred_source_handle_| is the handle to the
  // source of the transferred stream. Wrapped in std::optional because
  // CrossThreadHandle is neither default-constructible nor assignable.
  std::optional<CrossThreadHandle<FrameQueueUnderlyingSource<NativeFrameType>>>
      transferred_source_handle_ GUARDED_BY(lock_);
  scoped_refptr<base::SequencedTaskRunner> transferred_runner_
      GUARDED_BY(lock_);
  bool transferred_source_cleared_ GUARDED_BY(lock_) = false;
  uint64_t initial_total_frames_ = 0;
  uint64_t initial_discarded_frames_ = 0;
  uint64_t closed_total_frames_ GUARDED_BY(lock_) = 0;
  uint64_t closed_discarded_frames_ GUARDED_BY(lock_) = 0;
  // When nonempty, |device_id_| is used to monitor all frames queued by this
  // source or exposed to JS via the stream connected to this source.
  // Frame monitoring applies only to video. Audio is never monitored.
  const std::string device_id_;
  // Maximum number of distinct frames allowed to be used by this source.
  // This limit applies only when |device_id_| is nonempty.
  const wtf_size_t frame_pool_size_ = 0;

  // If not null, `thread_type_` is used to initialize a
  // RaiseThreadTypeLease on forwarding frames.
  const std::optional<base::ThreadType> thread_type_;
  std::optional<base::PlatformThread::RaiseThreadTypeLease>
      realm_thread_type_lease_;
  bool realm_is_boostable_context_;
  // Initialized on the creation thread because CrossThreadWeakHandle must be
  // constructed on the thread that owns |this|, whereas the functions calling
  // it may run on a different thread. Held weakly to avoid a self-referencing
  // strong root that would prevent |this| from being garbage-collected.
  CrossThreadWeakHandle<FrameQueueUnderlyingSource<NativeFrameType>>
      self_handle_;

  std::optional<base::TimeTicks> first_frame_ticks_;
  TimeClamper time_clamper_;
};

template <>
ScriptWrappable* FrameQueueUnderlyingSource<scoped_refptr<media::VideoFrame>>::
    MakeBlinkFrame(scoped_refptr<media::VideoFrame>);

template <>
ScriptWrappable* FrameQueueUnderlyingSource<scoped_refptr<media::AudioBuffer>>::
    MakeBlinkFrame(scoped_refptr<media::AudioBuffer>);

template <>
bool FrameQueueUnderlyingSource<
    scoped_refptr<media::AudioBuffer>>::MustUseMonitor() const;

extern template class MODULES_EXTERN_TEMPLATE_EXPORT
    FrameQueueUnderlyingSource<scoped_refptr<media::VideoFrame>>;
extern template class MODULES_EXTERN_TEMPLATE_EXPORT
    FrameQueueUnderlyingSource<scoped_refptr<media::AudioBuffer>>;

using VideoFrameQueueUnderlyingSource =
    FrameQueueUnderlyingSource<scoped_refptr<media::VideoFrame>>;
using AudioDataQueueUnderlyingSource =
    FrameQueueUnderlyingSource<scoped_refptr<media::AudioBuffer>>;

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_BREAKOUT_BOX_FRAME_QUEUE_UNDERLYING_SOURCE_H_
