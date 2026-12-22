// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/android/page_proxy.h"

#include <optional>
#include <utility>

#include "base/android/callback_android.h"
#include "base/android/jni_string.h"
#include "base/functional/callback.h"
#include "content/browser/renderer_host/page_impl.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/public/browser/content_browser_client.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "content/public/android/content_jni_headers/PageImpl_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::ScopedJavaLocalRef;

namespace content {

PageProxy::PageProxy(PageImpl& cpp_page)
    : cpp_page_(cpp_page),
      java_peer_id_(PageImplJni::createAndGetPeerId(
          AttachCurrentThread(),
          jni_zero::MakeRaw(this),
          cpp_page_->GetMainDocument().lifecycle_state() ==
              RenderFrameHostLifecycleStateImpl::kPrerendering)) {}

PageProxy::~PageProxy() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JPageImpl> java_page =
      PageImplJni::getJavaObject(env, java_peer_id_);
  if (!java_page.is_null()) {
    java_page->destroy(env);
  }
  java_peer_id_ = 0;
}

void PageProxy::WillDeletePage(bool is_prerendering) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JPageImpl> java_page =
      PageImplJni::getJavaObject(env, java_peer_id_);
  if (!java_page.is_null()) {
    java_page->willDeletePage(env, is_prerendering);
  }
}

ScopedJavaLocalRef<JPage> PageProxy::GetJavaPage() const {
  JNIEnv* env = AttachCurrentThread();
  // JNI mirror types have a flat hierarchy, and `PageImpl` implements `Page`.
  return PageImplJni::getJavaObject(env, java_peer_id_).As<JPage>();
}

void PageProxy::GetCanonicalUrl(
    base::OnceCallback<void(const std::optional<GURL>&)> callback) const {
  cpp_page_->GetMainDocument().GetCanonicalUrl(
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(std::move(callback),
                                                  std::nullopt));
}

}  // namespace content

DEFINE_JNI(PageImpl)
