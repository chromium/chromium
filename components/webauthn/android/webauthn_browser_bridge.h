// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_WEBAUTHN_ANDROID_WEBAUTHN_BROWSER_BRIDGE_H_
#define COMPONENTS_WEBAUTHN_ANDROID_WEBAUTHN_BROWSER_BRIDGE_H_

#include <cstdint>
#include <string>
#include <vector>

#include "base/functional/callback_forward.h"
#include "components/webauthn/android/jni_headers/WebauthnBrowserBridge_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class RenderFrameHost;
}  // namespace content

namespace device {
class DiscoverableCredentialMetadata;
}  // namespace device

namespace webauthn {

class WebauthnBrowserBridge {
 public:
  WebauthnBrowserBridge();

  WebauthnBrowserBridge(const WebauthnBrowserBridge&) = delete;
  WebauthnBrowserBridge& operator=(const WebauthnBrowserBridge&) = delete;

  ~WebauthnBrowserBridge();

  void OnCredentialsDetailsListReceived(
      std::vector<device::DiscoverableCredentialMetadata>&& credentials,
      content::RenderFrameHost* render_frame_host,
      int32_t mediation_type,
      jni_zero::JavaRef<JCallback<JWebauthnBrowserBridge_SelectedCredential>>
          jcredential_callback,
      jni_zero::JavaRef<JRunnable> jhybrid_callback,
      jni_zero::JavaRef<JCallback<JInteger>> jnon_credential_callback) const;

  void CleanupRequest(content::RenderFrameHost* render_frame_host) const;

  void CleanupCredManRequest(content::RenderFrameHost* render_frame_host) const;

  void OnCredManConditionalRequestPending(
      content::RenderFrameHost* render_frame_host,
      bool has_results,
      base::RepeatingCallback<void(bool)>&& full_request_callback);

  void OnCredManUiClosed(content::RenderFrameHost* render_frame_host,
                         bool success);

  void OnPasswordCredentialReceived(content::RenderFrameHost* render_frame_host,
                                    std::u16string&& username,
                                    std::u16string&& password);
};

}  // namespace webauthn

#endif  // COMPONENTS_WEBAUTHN_ANDROID_WEBAUTHN_BROWSER_BRIDGE_H_
