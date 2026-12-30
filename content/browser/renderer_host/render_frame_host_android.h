// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_RENDERER_HOST_RENDER_FRAME_HOST_ANDROID_H_
#define CONTENT_BROWSER_RENDERER_HOST_RENDER_FRAME_HOST_ANDROID_H_

#include <jni.h>

#include <optional>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/supports_user_data.h"
#include "base/unguessable_token.h"
#include "content/public/android/content_jni_headers/RenderFrameHostImpl_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

class GURL;

namespace url {
class Origin;
}

namespace content {

class RenderFrameHostImpl;

// Android wrapper around RenderFrameHost that provides safer passage from java
// and back to native and provides java with a means of communicating with its
// native counterpart.
class RenderFrameHostAndroid : public base::SupportsUserData::Data {
 public:
  RenderFrameHostAndroid(RenderFrameHostImpl* render_frame_host);

  RenderFrameHostAndroid(const RenderFrameHostAndroid&) = delete;
  RenderFrameHostAndroid& operator=(const RenderFrameHostAndroid&) = delete;

  ~RenderFrameHostAndroid() override;

  jni_zero::ScopedJavaLocalRef<JRenderFrameHostImpl> GetJavaObject();

  // Methods called from Java
  jni_zero::ScopedJavaLocalRef<JGURL> GetLastCommittedURL(JNIEnv* env) const;

  jni_zero::ScopedJavaLocalRef<JOrigin> GetLastCommittedOrigin(JNIEnv* env);

  jni_zero::ScopedJavaLocalRef<JRenderFrameHost> GetMainFrame();

  bool IsOutermostMainFrame() const;

  void GetCanonicalUrlForSharing(
      base::OnceCallback<void(const std::optional<GURL>&)> callback) const;

  std::vector<jni_zero::ScopedJavaLocalRef<JRenderFrameHost>>
  GetAllRenderFrameHosts() const;

  bool IsFeatureEnabled(int32_t feature) const;

  base::UnguessableToken GetAndroidOverlayRoutingToken() const;

  void NotifyUserActivation();

  bool ConsumeTransientUserActivation();

  void NotifyWebAuthnAssertionRequestSucceeded();

  bool IsCloseWatcherActive() const;

  bool SignalCloseWatcherIfActive() const;

  bool IsRenderFrameLive() const;

  void GetInterfaceToRendererFrame(const std::string& interface_name,
                                   int64_t message_pipe_handle) const;

  void TerminateRendererDueToBadMessage(int32_t reason) const;

  bool IsProcessBlocked() const;

  void PerformGetAssertionWebAuthSecurityChecks(
      const std::string& relying_party_id,
      const url::Origin& effective_origin,
      bool is_payment_credential_get_assertion,
      std::optional<url::Origin> remote_desktop_client_override_origin,
      std::optional<std::string> app_id,
      jni_zero::JavaRef<
          JCallback<JRenderFrameHost_WebAuthSecurityChecksResults>> callback)
      const;

  void PerformMakeCredentialWebAuthSecurityChecks(
      const std::string& relying_party_id,
      const url::Origin& effective_origin,
      bool is_payment_credential_creation,
      std::optional<url::Origin> remote_desktop_client_override_origin,
      std::optional<std::string> app_id,
      jni_zero::JavaRef<
          JCallback<JRenderFrameHost_WebAuthSecurityChecksResults>> callback)
      const;

  void PerformReportWebAuthSecurityChecks(
      const std::string& relying_party_id,
      const url::Origin& effective_origin,
      jni_zero::JavaRef<
          JCallback<JRenderFrameHost_WebAuthSecurityChecksResults>> callback)
      const;

  int32_t GetLifecycleState() const;

  void InsertVisualStateCallback(base::OnceCallback<void(bool)> callback);

  void ExecuteJavaScriptInIsolatedWorld(
      JNIEnv* env,
      const std::u16string& script,
      int32_t jworldId,
      jni_zero::JavaRef<JJavaScriptCallback> jcallback);

  bool HasHitTestDataForTesting();

  void ViewSource();

  RenderFrameHostImpl* render_frame_host() const { return render_frame_host_; }

  bool IsCrossOriginIsolated() const;

 private:
  const raw_ptr<RenderFrameHostImpl> render_frame_host_;
  jni_zero::ScopedJavaGlobalWeakRef<JRenderFrameHostImpl> obj_;
};

}  // namespace content

#endif  // CONTENT_BROWSER_RENDERER_HOST_RENDER_FRAME_HOST_ANDROID_H_
