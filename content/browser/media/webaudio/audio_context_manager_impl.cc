// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/media/webaudio/audio_context_manager_impl.h"

#include <utility>

#include "base/metrics/histogram_macros.h"
#include "base/time/default_tick_clock.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"

namespace content {

namespace {

// Maximum number of AudioContexts tracked per connection. Today each
// AudioContext binds its own pipe (1 context per pipe), so this cap matches
// the range of the "WebAudio.AudioContext.ConcurrentAudioContexts" histogram
// to keep bookkeeping bounded without constraining future per-frame reuse.
constexpr size_t kMaxTrackedAudioContexts = 100;

// Returns the time in milleseconds following these rules:
//  - if the time is below 10 seconds, return the raw value;
//  - otherwise, return the value rounded to the closes second.
constexpr int64_t GetBucketedTimeInMilliseconds(const base::TimeDelta& time) {
  if (time.InMilliseconds() < 10 * base::Time::kMillisecondsPerSecond) {
    return time.InMilliseconds();
  }
  return time.InSeconds() * base::Time::kMillisecondsPerSecond;
}

}  // namespace

void AudioContextManagerImpl::Create(
    RenderFrameHost* render_frame_host,
    mojo::PendingReceiver<blink::mojom::AudioContextManager> receiver) {
  CHECK(render_frame_host);

  // The object is bound to the lifetime of |render_frame_host| and the mojo
  // connection. See DocumentService for details.
  base::MakeSelfDeleting<AudioContextManagerImpl>(*render_frame_host,
                                                  std::move(receiver));
}

AudioContextManagerImpl& AudioContextManagerImpl::CreateForTesting(
    RenderFrameHost& render_frame_host,
    mojo::PendingReceiver<blink::mojom::AudioContextManager> receiver) {
  return *base::MakeSelfDeleting<AudioContextManagerImpl>(render_frame_host,
                                                          std::move(receiver));
}

AudioContextManagerImpl::AudioContextManagerImpl(
    RenderFrameHost& render_frame_host,
    mojo::PendingReceiver<blink::mojom::AudioContextManager> receiver,
    base::SelfDeletingPassKey key)
    : DocumentService(render_frame_host, std::move(receiver), key),
      clock_(base::DefaultTickClock::GetInstance()) {}

AudioContextManagerImpl::~AudioContextManagerImpl() {
  // Takes care pending "audible start" times.
  base::TimeTicks now = clock_->NowTicks();
  for (const auto& [_, audible_time] : pending_audible_durations_) {
    if (!audible_time.is_null()) {
      RecordAudibleTime(now - audible_time);
    }
  }
  pending_audible_durations_.clear();
  UMA_HISTOGRAM_EXACT_LINEAR("WebAudio.AudioContext.ConcurrentAudioContexts",
                             max_concurrent_audio_contexts_,
                             kMaxTrackedAudioContexts + 1);
}

void AudioContextManagerImpl::AudioContextAudiblePlaybackStarted(
    uint32_t audio_context_id) {
  // Reject audibility assertions for contexts that were not created by this
  // frame (or have already been closed).
  if (!concurrent_audio_context_ids_.contains(audio_context_id)) {
    return;
  }

  // Reject audibility assertions if the frame is inactive (e.g., in
  // BackForwardCache) or has no active audio output streams.
  auto& render_frame_host_impl =
      static_cast<RenderFrameHostImpl&>(render_frame_host());
  if (!render_frame_host_impl.IsActive() ||
      !render_frame_host_impl.HasMediaStreams(
          RenderFrameHostImpl::MediaStreamType::kPlayingAudioStream)) {
    return;
  }

  if (!pending_audible_durations_[audio_context_id].is_null()) {
    mojo::ReportBadMessage(
        "AudioContextAudiblePlaybackStarted() called more than once with the "
        "same audio_context_id");
    return;
  }

  // Keeps track of the start audible time for this context.
  pending_audible_durations_[audio_context_id] = clock_->NowTicks();

  render_frame_host_impl.AudioContextPlaybackStarted(audio_context_id);
}

void AudioContextManagerImpl::AudioContextAudiblePlaybackStopped(
    uint32_t audio_context_id) {
  auto it = pending_audible_durations_.find(audio_context_id);
  if (it == pending_audible_durations_.end() || it->second.is_null()) {
    return;
  }

  base::TimeTicks then = it->second;
  RecordAudibleTime(clock_->NowTicks() - then);

  // Resets the context slot because the context is not audible.
  it->second = base::TimeTicks();

  static_cast<RenderFrameHostImpl&>(render_frame_host())
      .AudioContextPlaybackStopped(audio_context_id);
}

void AudioContextManagerImpl::RecordAudibleTime(base::TimeDelta audible_time) {
  if (!audible_time.is_positive()) {
    return;
  }

  ukm::UkmRecorder* ukm_recorder = ukm::UkmRecorder::Get();
  CHECK(ukm_recorder, base::NotFatalUntil::M160);

  // AudioContextManagerImpl is created when the AudioContext starts running.
  // As the AudioContext is suspended during prerendering even if the autoplay
  // is permitted, it is ensured that the lifecycle state could not be
  // kPrerendering here. This assumption is needed to record UKMs below.
  CHECK(!render_frame_host().IsInLifecycleState(
      RenderFrameHost::LifecycleState::kPrerendering));

  // IsInPrimaryMainFrame() is false once a frame leaves kActive; checking
  // !GetParentOrOuterDocument() matches GetPageUkmSourceId() across freezes.
  ukm::builders::Media_WebAudio_AudioContext_AudibleTime(
      render_frame_host().GetPageUkmSourceId())
      .SetIsMainFrame(!render_frame_host().GetParentOrOuterDocument())
      .SetAudibleTime(GetBucketedTimeInMilliseconds(audible_time))
      .Record(ukm_recorder);
}

void AudioContextManagerImpl::AudioContextCreated(uint32_t audio_context_id) {
  if (concurrent_audio_context_ids_.size() >= kMaxTrackedAudioContexts) {
    return;
  }

  concurrent_audio_context_ids_.insert(audio_context_id);
  max_concurrent_audio_contexts_ = std::max(
      max_concurrent_audio_contexts_, concurrent_audio_context_ids_.size());
}

void AudioContextManagerImpl::AudioContextClosed(uint32_t audio_context_id) {
  concurrent_audio_context_ids_.erase(audio_context_id);
  auto it = pending_audible_durations_.find(audio_context_id);
  if (it != pending_audible_durations_.end()) {
    if (!it->second.is_null()) {
      RecordAudibleTime(clock_->NowTicks() - it->second);
      static_cast<RenderFrameHostImpl&>(render_frame_host())
          .AudioContextPlaybackStopped(audio_context_id);
    }
    pending_audible_durations_.erase(it);
  }
}

}  // namespace content
