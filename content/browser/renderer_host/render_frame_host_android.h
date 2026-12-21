// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_RENDERER_HOST_RENDER_FRAME_HOST_ANDROID_H_
#define CONTENT_BROWSER_RENDERER_HOST_RENDER_FRAME_HOST_ANDROID_H_

#include <jni.h>

#include <optional>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/supports_user_data.h"
#include "base/unguessable_token.h"
#include "content/public/android/content_jni_headers/RenderFrameHostImpl_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

class GURL;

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

  jni_zero::ScopedJavaLocalRef<JRenderFrameHost> GetMainFrame(JNIEnv* env);

  bool IsOutermostMainFrame(JNIEnv* env) const;

  void GetCanonicalUrlForSharing(
      base::OnceCallback<void(const std::optional<GURL>&)> callback) const;

  std::vector<jni_zero::ScopedJavaLocalRef<JRenderFrameHost>>
  GetAllRenderFrameHosts(JNIEnv* env) const;

  bool IsFeatureEnabled(JNIEnv* env, int32_t feature) const;

  base::UnguessableToken GetAndroidOverlayRoutingToken(JNIEnv* env) const;

  void NotifyUserActivation(JNIEnv* env);

  bool ConsumeTransientUserActivation(JNIEnv* env);

  void NotifyWebAuthnAssertionRequestSucceeded(JNIEnv* env);

  bool IsCloseWatcherActive(JNIEnv* env) const;

  bool SignalCloseWatcherIfActive(JNIEnv* env) const;

  bool IsRenderFrameLive(JNIEnv* env) const;

  void GetInterfaceToRendererFrame(JNIEnv* env,
                                   jni_zero::JavaRef<jstring> interface_name,
                                   int64_t message_pipe_handle) const;

  void TerminateRendererDueToBadMessage(JNIEnv* env, int32_t reason) const;

  bool IsProcessBlocked(JNIEnv* env) const;

  void PerformGetAssertionWebAuthSecurityChecks(
      JNIEnv* env,
      jni_zero::JavaRef<jstring>,
      jni_zero::JavaRef<JOrigin>,
      bool is_payment_credential_get_assertion,
      jni_zero::JavaRef<JOrigin> remote_desktop_client_override_origin,
      jni_zero::JavaRef<jstring> app_id,
      jni_zero::JavaRef<
          JCallback<JRenderFrameHost_WebAuthSecurityChecksResults>> callback)
      const;

  void PerformMakeCredentialWebAuthSecurityChecks(
      JNIEnv* env,
      jni_zero::JavaRef<jstring>,
      jni_zero::JavaRef<JOrigin>,
      bool is_payment_credential_creation,
      jni_zero::JavaRef<JOrigin> remote_desktop_client_override_origin,
      jni_zero::JavaRef<jstring> app_id,
      jni_zero::JavaRef<
          JCallback<JRenderFrameHost_WebAuthSecurityChecksResults>> callback)
      const;

  void PerformReportWebAuthSecurityChecks(
      JNIEnv* env,
      jni_zero::JavaRef<jstring>,
      jni_zero::JavaRef<JOrigin>,
      jni_zero::JavaRef<
          JCallback<JRenderFrameHost_WebAuthSecurityChecksResults>> callback)
      const;

  int32_t GetLifecycleState(JNIEnv* env) const;

  void InsertVisualStateCallback(base::OnceCallback<void(bool)> callback);

  void ExecuteJavaScriptInIsolatedWorld(
      JNIEnv* env,
      jni_zero::JavaRef<jstring> jstring,
      int32_t jworldId,
      jni_zero::JavaRef<JJavaScriptCallback> jcallback);

  bool HasHitTestDataForTesting(JNIEnv* env);

  void ViewSource(JNIEnv* env);

  RenderFrameHostImpl* render_frame_host() const { return render_frame_host_; }

  bool IsCrossOriginIsolated(JNIEnv* env) const;

 private:
  const raw_ptr<RenderFrameHostImpl> render_frame_host_;
  jni_zero::ScopedJavaGlobalWeakRef obj_;
};

}  // namespace content

#endif  // CONTENT_BROWSER_RENDERER_HOST_RENDER_FRAME_HOST_ANDROID_H_
