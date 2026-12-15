// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_PUBLIC_RENDERER_KEY_SYSTEM_SUPPORT_CLIENT_H_
#define CONTENT_PUBLIC_RENDERER_KEY_SYSTEM_SUPPORT_CLIENT_H_

#include <string>

#include "content/common/content_export.h"

namespace content {

// Client interface for a per-document key system support connection between the
// renderer and browser. Keeps the connection alive until destroyed, and lets
// the owner request capabilities for a queried key system.
class CONTENT_EXPORT KeySystemSupportClient {
 public:
  KeySystemSupportClient(const KeySystemSupportClient&) = delete;
  KeySystemSupportClient& operator=(const KeySystemSupportClient&) = delete;
  virtual ~KeySystemSupportClient() = default;

  // Requests capabilities for `key_system` from the browser on the observed
  // connection so that lazy capability checks can start.
  virtual void RequestKeySystemCapabilities(const std::string& key_system) = 0;

 protected:
  KeySystemSupportClient() = default;
};

}  // namespace content

#endif  // CONTENT_PUBLIC_RENDERER_KEY_SYSTEM_SUPPORT_CLIENT_H_
