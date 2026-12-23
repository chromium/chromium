/*
 * Copyright (C) 2012, Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1.  Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
 * SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
 * CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH
 * DAMAGE.
 */

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_WEBAUDIO_OFFLINE_AUDIO_CONTEXT_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_WEBAUDIO_OFFLINE_AUDIO_CONTEXT_H_

#include <optional>

#include "base/synchronization/lock.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/modules/modules_export.h"
#include "third_party/blink/renderer/modules/webaudio/base_audio_context.h"
#include "third_party/blink/renderer/modules/webaudio/offline_audio_destination_node.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_deque.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/wtf/hash_map.h"
#include "third_party/blink/renderer/platform/wtf/hash_set.h"

namespace blink {
class AudioBuffer;
class ExceptionState;
class OfflineAudioContextOptions;
class OfflineAudioDestinationHandler;

class MODULES_EXPORT OfflineAudioContext final : public BaseAudioContext {
  DEFINE_WRAPPERTYPEINFO();

 public:
  static OfflineAudioContext* Create(ExecutionContext*,
                                     unsigned number_of_channels,
                                     unsigned number_of_frames,
                                     float sample_rate,
                                     ExceptionState&);

  static OfflineAudioContext* Create(ExecutionContext*,
                                     const OfflineAudioContextOptions*,
                                     ExceptionState&);

  OfflineAudioContext(LocalDOMWindow*,
                      unsigned number_of_channels,
                      std::optional<uint32_t> number_of_frames,
                      float sample_rate,
                      ExceptionState&,
                      uint32_t render_quantum_frames);

  ~OfflineAudioContext() override;

  void Trace(Visitor*) const override;

  OfflineAudioDestinationNode* destinationNode() const override;

  std::optional<uint32_t> length() const { return total_render_frames_; }

  ScriptPromise<AudioBuffer> startOfflineRendering(ScriptState*,
                                                   ExceptionState&);

  ScriptPromise<AudioBuffer> startOfflineRendering(
      ScriptState*,
      std::optional<uint32_t> chunk_size,
      ExceptionState&);

  ScriptPromise<IDLUndefined> suspendContext(ScriptState*,
                                             double,
                                             ExceptionState&);
  ScriptPromise<IDLUndefined> resumeContext(ScriptState*, ExceptionState&);
  ScriptPromise<IDLUndefined> closeContext(ScriptState*, ExceptionState&);

  void RejectPendingResolvers() override;

  bool IsContextCleared() const override;

  bool HasRealtimeConstraint() final { return false; }

  bool IsPullingAudioGraph() const final;

  DEFINE_ATTRIBUTE_EVENT_LISTENER(complete, kComplete)

  // Called by OfflineAudioDestinationHandler::NotifyComplete when rendering
  // finishes.
  void OnChunkRendered();

  // Called after the render sequence acknowledges an explicit close request.
  void OnRenderStopped();

  bool HandlePreRenderTasks(uint32_t frames_to_process,
                            const AudioIOPosition* output_position,
                            const AudioCallbackMetric* metric,
                            base::TimeDelta playout_delay,
                            const media::AudioGlitchInfo& glitch_info) final;
  void HandlePostRenderTasks() final;

  // Resolve a suspend scheduled at the specified frame. With this specified
  // frame as a unique key, the associated promise resolver can be retrieved
  // from the map (m_scheduledSuspends) and resolved.
  void ResolveSuspendOnMainThread(size_t);

  // OfflineAudioContext is not affected by Autoplay, so this MUST do nothing.
  void NotifySourceNodeStart() final {}

  // The HashMap with 'zero' key is needed because `CurrentSampleFrame()` can be
  // zero.
  using SuspendMap = HeapHashMap<size_t,
                                 Member<ScriptPromiseResolver<IDLUndefined>>,
                                 IntWithZeroKeyHashTraits<size_t>>;

  bool HasPendingActivity() const final;

 private:
  void DetachPendingResolvers() override;

  // Rejects promises associated with offline rendering without affecting
  // independent BaseAudioContext operations such as decodeAudioData().
  void RejectPendingRenderingResolvers();

  // Performs terminal context cleanup.
  void CloseInternal();

  // Fire completion event when the rendering is finished.
  void FireCompletionEvent(AudioBuffer* rendered_buffer);

  // Returns true if the finite render length has been committed and all
  // queued render targets have completed. Also return true if the context has
  // been closed.
  bool IsRenderComplete() const;

  // Fetch directly the destination handler.
  OfflineAudioDestinationHandler& DestinationHandler();

  // Check if the rendering needs to be suspended.
  bool ShouldSuspend();

  // Start rendering the next queued render target.
  void StartNextRender();

  // Calculate the effective buffer size for the next chunk to render based on
  // `chunk_size`, `total_render_frames_`, and `committed_frames_`. Returns
  // std::nullopt if the aligned chunk size cannot be represented by uint32_t.
  std::optional<uint32_t> CalculateEffectiveChunkSize(
      std::optional<uint32_t> chunk_size) const;

  // This map is to store the timing of scheduled suspends (frame) and the
  // associated promise resolver. This storage can only be modified by the
  // main thread and accessed by the audio thread with the graph lock.
  //
  // The map consists of key-value pairs of:
  // { size_t quantized_frame: ScriptPromiseResolverBase resolver }
  //
  // Note that `quantized_frame` is a unique key, since you can have only one
  // suspend scheduled for a certain frame. Accessing to this must be
  // protected by the offline context lock.
  SuspendMap scheduled_suspends_;

  base::Lock suspend_frames_lock_;
  // Holds copies of `quantized_frame` in `scheduled_suspends_` to ensure
  // a safe access from the audio thread.
  HashSet<size_t, IntWithZeroKeyHashTraits<size_t>> scheduled_suspend_frames_
      GUARDED_BY(suspend_frames_lock_);

  HeapDeque<Member<ScriptPromiseResolver<AudioBuffer>>>
      start_rendering_resolvers_;

  Member<ScriptPromiseResolver<IDLUndefined>> close_resolver_;

  // Queue of render targets corresponding to each queued startRendering call.
  // Directly represents the specification's [[rendered buffers]] internal
  // slot.
  HeapDeque<Member<AudioBuffer>> pending_render_targets_;

  // This flag is necessary to indicate the rendering has actually started or
  // running. Note that initial state of context is 'Suspended', which is the
  // same state when the context is suspended, so we cannot utilize it for this
  // purpose.
  bool is_rendering_started_ = false;

  // Total render sample length. A null value represents indefinite rendering.
  const std::optional<uint32_t> total_render_frames_;

  // Tracks the total frames committed to queued startRendering calls. Used to
  // clamp buffer sizes when multiple startRendering calls are made
  // synchronously before rendering begins. Directly represents the
  // specification's [[committed frames]] internal slot.
  uint32_t committed_frames_ = 0;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_WEBAUDIO_OFFLINE_AUDIO_CONTEXT_H_
