// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/on_device_model/public/cpp/capabilities_mojom_traits.h"

namespace mojo {

// static
bool StructTraits<on_device_model::mojom::CapabilitiesDataView,
                  on_device_model::Capabilities>::
    Read(on_device_model::mojom::CapabilitiesDataView data,
         on_device_model::Capabilities* out) {
  out->Clear();

  if (data.image_input()) {
    out->Put(on_device_model::CapabilityFlags::kImageInput);
  }
  if (data.audio_input()) {
    out->Put(on_device_model::CapabilityFlags::kAudioInput);
  }
  if (data.thinking()) {
    out->Put(on_device_model::CapabilityFlags::kThinking);
  }
  return true;
}

}  // namespace mojo
