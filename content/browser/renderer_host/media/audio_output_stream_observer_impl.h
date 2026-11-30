// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_RENDERER_HOST_MEDIA_AUDIO_OUTPUT_STREAM_OBSERVER_IMPL_H_
#define CONTENT_BROWSER_RENDERER_HOST_MEDIA_AUDIO_OUTPUT_STREAM_OBSERVER_IMPL_H_

#include "base/sequence_checker.h"
#include "content/common/content_export.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/common/child_process_id.h"
#include "media/mojo/mojom/audio_output_stream.mojom.h"

namespace content {

class CONTENT_EXPORT AudioOutputStreamObserverImpl
    : public media::mojom::AudioOutputStreamObserver {
 public:
  AudioOutputStreamObserverImpl(ChildProcessId render_process_id,
                                int render_frame_id,
                                int stream_id);

  AudioOutputStreamObserverImpl(const AudioOutputStreamObserverImpl&) = delete;
  AudioOutputStreamObserverImpl& operator=(
      const AudioOutputStreamObserverImpl&) = delete;

  ~AudioOutputStreamObserverImpl() override;

  // media::mojom::AudioOutputStreamObserver implementation
  void DidStartPlaying() override;
  void DidStopPlaying() override;
  void DidChangeAudibleState(bool is_audible) override;

  // Transfers stream monitoring to a new frame in the same renderer process.
  void Reparent(int new_render_frame_id);

 private:
  GlobalRenderFrameHostId render_frame_host_id_;
  const int stream_id_;
  bool did_start_playing_ = false;
  bool is_audible_ = false;

  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace content

#endif  // CONTENT_BROWSER_RENDERER_HOST_MEDIA_AUDIO_OUTPUT_STREAM_OBSERVER_IMPL_H_
