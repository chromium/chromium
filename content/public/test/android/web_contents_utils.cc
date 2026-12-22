// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <utility>

#include "base/android/callback_android.h"
#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_writer.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_impl.h"
#include "content/browser/web_contents/web_contents_android.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/public/browser/render_frame_metadata_provider.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/isolated_world_ids.h"
#include "content/public/common/result_codes.h"
#include "content/public/test/browser_test_utils.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "content/public/test/android/content_test_jni/WebContentsUtils_jni.h"

using base::android::ConvertJavaStringToUTF16;
using base::android::ConvertUTF8ToJavaString;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaGlobalRef;
using jni_zero::ScopedJavaLocalRef;

namespace content {

namespace {
void JavaScriptResultCallback(
    const ScopedJavaGlobalRef<JJavaScriptCallback>& callback,
    base::Value result) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  std::string json = base::WriteJson(result).value_or("");
  ScopedJavaLocalRef<jstring> j_json = ConvertUTF8ToJavaString(env, json);
  WebContentsUtilsJni::onEvaluateJavaScriptResult(env, j_json, callback);
}
}  // namespace

// Reports all frame submissions to the browser process, even those that do not
// impact Browser UI.
static void JNI_WebContentsUtils_ReportAllFrameSubmissions(
    JavaRef<JWebContents> jweb_contents,
    bool enabled) {
  WebContents* web_contents = WebContents::FromJavaWebContents(jweb_contents);
  RenderFrameMetadataProviderImpl* provider =
      RenderWidgetHostImpl::From(web_contents->GetRenderViewHost()->GetWidget())
          ->render_frame_metadata_provider();
  provider->ReportAllFrameSubmissionsForTesting(enabled);
}

static ScopedJavaLocalRef<JRenderFrameHost>
JNI_WebContentsUtils_GetFocusedFrame(JavaRef<JWebContents> jweb_contents) {
  WebContents* web_contents = WebContents::FromJavaWebContents(jweb_contents);
  return static_cast<RenderFrameHostImpl*>(web_contents->GetFocusedFrame())
      ->GetJavaRenderFrameHost();
}

static void JNI_WebContentsUtils_EvaluateJavaScriptWithUserGesture(
    JNIEnv* env,
    JavaRef<JWebContents> jweb_contents,
    JavaRef<jstring> script,
    JavaRef<JJavaScriptCallback> callback) {
  WebContentsImpl* web_contents = static_cast<WebContentsImpl*>(
      WebContents::FromJavaWebContents(jweb_contents));
  RenderViewHost* rvh = web_contents->GetRenderViewHost();
  DCHECK(rvh);

  if (!web_contents->GetWebContentsAndroid()
           ->InitializeRenderFrameForJavaScript()) {
    return;
  }

  if (!callback) {
    // No callback requested.
    web_contents->GetPrimaryMainFrame()
        ->ExecuteJavaScriptWithUserGestureForTests(
            ConvertJavaStringToUTF16(env, script), base::NullCallback(),
            ISOLATED_WORLD_ID_GLOBAL);
    return;
  }

  // Secure the Java callback in a scoped object and give ownership of it to the
  // base::OnceCallback below.
  ScopedJavaGlobalRef<JJavaScriptCallback> j_callback;
  j_callback.Reset(env, callback);

  web_contents->GetPrimaryMainFrame()->ExecuteJavaScriptWithUserGestureForTests(
      ConvertJavaStringToUTF16(env, script),
      base::BindOnce(&JavaScriptResultCallback, std::move(j_callback)),
      ISOLATED_WORLD_ID_GLOBAL);
}

static void JNI_WebContentsUtils_CrashTab(JavaRef<JWebContents> jweb_contents) {
  WebContentsImpl* web_contents = static_cast<WebContentsImpl*>(
      WebContents::FromJavaWebContents(jweb_contents));
  web_contents->GetPrimaryMainFrame()->GetProcess()->Shutdown(
      RESULT_CODE_KILLED);
}

static void JNI_WebContentsUtils_NotifyCopyableViewInWebContents(
    JavaRef<JWebContents> jweb_contents,
    JavaRef<JRunnable> done_callback) {
  WebContentsImpl* web_contents = static_cast<WebContentsImpl*>(
      WebContents::FromJavaWebContents(jweb_contents));

  NotifyCopyableViewInWebContents(
      web_contents,
      base::BindOnce(jni_zero::RunRunnable,
                     ScopedJavaGlobalRef<JRunnable>(done_callback)));
}

static void JNI_WebContentsUtils_NotifyReadyForInputInWebContents(
    JNIEnv* env,
    WebContents* web_contents,
    base::OnceClosure done_callback) {
  CHECK(web_contents);
  RenderWidgetHostImpl* rwhi = RenderWidgetHostImpl::From(
      web_contents->GetPrimaryMainFrame()->GetRenderWidgetHost());
  CHECK(rwhi);
  rwhi->SetReadyForInputCallbackForTesting(std::move(done_callback));
}

static void JNI_WebContentsUtils_SimulateEndOfPaintHolding(
    JavaRef<JWebContents> jweb_contents) {
  WebContents* web_contents = WebContents::FromJavaWebContents(jweb_contents);
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(web_contents);
}

}  // namespace content

DEFINE_JNI(WebContentsUtils)
