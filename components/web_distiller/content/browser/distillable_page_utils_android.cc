// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/web_distiller/content/browser/distillable_page_utils.h"

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/task/single_thread_task_runner.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_user_data.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/web_distiller/content/browser/android/jni_headers/DistillablePageUtils_jni.h"

using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

namespace web_distiller::android {

namespace {

class JniDistillabilityObserverWrapper
    : public DistillabilityObserver,
      public content::WebContentsUserData<JniDistillabilityObserverWrapper> {
 public:
  ~JniDistillabilityObserverWrapper() override = default;

  JniDistillabilityObserverWrapper(const JniDistillabilityObserverWrapper&) =
      delete;
  JniDistillabilityObserverWrapper& operator=(
      const JniDistillabilityObserverWrapper&) = delete;

  void SetDelegate(
      JNIEnv* env,
      JavaRef<JDistillablePageUtils_PageDistillableDelegate> delegate) {
    delegate_ = jni_zero::ScopedJavaGlobalWeakRef<
        JDistillablePageUtils_PageDistillableDelegate>(env, delegate);
  }

  void OnResult(const DistillabilityResult& result) override {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    ScopedJavaLocalRef<JDistillablePageUtils_PageDistillableDelegate> delegate =
        delegate_.get(env);
    if (!delegate) {
      return;
    }
    DistillablePageUtilsJni::callOnIsPageDistillableUpdate(
        env, delegate, result.url, result.is_distillable, result.is_last,
        result.is_long_article, result.is_mobile_friendly);
  }

 private:
  explicit JniDistillabilityObserverWrapper(content::WebContents* contents)
      : content::WebContentsUserData<JniDistillabilityObserverWrapper>(
            *contents) {}
  friend class content::WebContentsUserData<JniDistillabilityObserverWrapper>;

  jni_zero::ScopedJavaGlobalWeakRef<
      JDistillablePageUtils_PageDistillableDelegate>
      delegate_;
  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

}  // namespace

static void JNI_DistillablePageUtils_SetDelegate(
    JNIEnv* env,
    content::WebContents* web_contents,
    JavaRef<JDistillablePageUtils_PageDistillableDelegate> callback) {
  if (!web_contents) {
    return;
  }

  // If for some reason the WebContents is reused, this will also reuse the same
  // instance of the observer, but with a possibly different callback.
  JniDistillabilityObserverWrapper::CreateForWebContents(web_contents);
  auto* observer =
      JniDistillabilityObserverWrapper::FromWebContents(web_contents);
  observer->SetDelegate(env, callback);

  AddObserver(web_contents, observer);
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(JniDistillabilityObserverWrapper);

}  // namespace web_distiller::android

DEFINE_JNI(DistillablePageUtils)
