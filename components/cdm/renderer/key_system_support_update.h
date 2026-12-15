// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CDM_RENDERER_KEY_SYSTEM_SUPPORT_UPDATE_H_
#define COMPONENTS_CDM_RENDERER_KEY_SYSTEM_SUPPORT_UPDATE_H_

#include <memory>

#include "content/public/renderer/render_frame.h"
#include "media/base/key_system_info.h"

namespace content {
class KeySystemSupportClient;
}

namespace cdm {

// Get the list of supported key systems. `can_persist_data` specifies whether
// any data can be persisted by Chrome or by MediaDrm (e.g. should be false in
// incognito mode). `cb` is called with the list of available key systems, and
// may be called multiple times if the list changes (e.g. a new key system
// becomes available).
std::unique_ptr<content::KeySystemSupportClient> GetSupportedKeySystemsUpdates(
    content::RenderFrame* render_frame,
    bool can_persist_data,
    media::GetSupportedKeySystemsCB cb);

}  // namespace cdm

#endif  // COMPONENTS_CDM_RENDERER_KEY_SYSTEM_SUPPORT_UPDATE_H_
