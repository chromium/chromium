// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_PUBLIC_RENDERER_KEY_SYSTEM_SUPPORT_H_
#define CONTENT_PUBLIC_RENDERER_KEY_SYSTEM_SUPPORT_H_

#include <memory>
#include <string>

#include "base/containers/flat_map.h"
#include "base/functional/callback.h"
#include "content/common/content_export.h"
#include "content/public/renderer/render_frame.h"
#include "media/base/key_system_capability.h"

namespace content {

class KeySystemSupportClient;

using KeySystemCapabilities =
    base::flat_map<std::string, media::KeySystemCapability>;
using KeySystemSupportCB = base::RepeatingCallback<void(KeySystemCapabilities)>;

// Observes key system support updates for `render_frame`'s current document.
// Must be called at most once per document. The callback `cb` will be called
// with the current key system support, then called every time the key system
// support changes. If the connection to the browser closes, `cb` is called one
// last time with pending capabilities reported as unsupported. `cb` is invoked
// on `render_frame`'s main thread and is guaranteed not to be called after the
// returned `KeySystemSupportClient` is destroyed.
CONTENT_EXPORT std::unique_ptr<KeySystemSupportClient>
ObserveKeySystemSupportUpdate(RenderFrame* render_frame, KeySystemSupportCB cb);

}  // namespace content

#endif  // CONTENT_PUBLIC_RENDERER_KEY_SYSTEM_SUPPORT_H_
