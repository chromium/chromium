// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/base/audio_renderer_sink.h"

namespace media {

bool AudioRendererSink::PrefersStreamChannelLayout() {
  return false;
}

}  // namespace media
