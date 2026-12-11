// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_WEBRTC_VOICE_ISOLATION_SPECTRAL_VOICE_ISOLATION_COMPONENT_H_
#define MEDIA_WEBRTC_VOICE_ISOLATION_SPECTRAL_VOICE_ISOLATION_COMPONENT_H_

#include "base/component_export.h"
#include "base/containers/span.h"
#include "media/webrtc/voice_isolation/voice_isolation_component.h"

namespace media {

// A voice isolation component that processes DFTs and also reports a speech
// mask: for each frequency bin, the fraction of the input magnitude that it
// estimates to be speech. Components that wrap it can use the mask to process
// content that the denoiser does not see, such as the band above 8 kHz when
// the denoiser runs at 16 kHz.
class COMPONENT_EXPORT(MEDIA_WEBRTC) SpectralVoiceIsolationComponent
    : public VoiceIsolationComponent {
 public:
  // Returns the speech mask of the last ProcessAudio() call for the first of
  // its input DFTs: one value in [0, 1] per frequency bin, from DC to Nyquist,
  // which is `dft_size / 2 + 1` values for DFTs of `dft_size` floats. All
  // values are 1 before the first call and after ClearBuffers(). The span has
  // a constant size and stays valid for the lifetime of the component;
  // ProcessAudio() and ClearBuffers() update the values that it points to.
  //
  // TODO(crbug.com/572657351): Estimate a speech mask for the second input DFT
  // as well.
  virtual base::span<const float> SpeechMask() const = 0;
};

}  // namespace media

#endif  // MEDIA_WEBRTC_VOICE_ISOLATION_SPECTRAL_VOICE_ISOLATION_COMPONENT_H_
