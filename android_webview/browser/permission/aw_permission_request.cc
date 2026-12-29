// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/permission/aw_permission_request.h"

#include <string>
#include <utility>

#include "android_webview/browser/permission/aw_permission_request_delegate.h"
#include "base/android/jni_string.h"
#include "base/memory/ptr_util.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "android_webview/browser_jni_headers/AwPermissionRequest_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::ScopedJavaLocalRef;

namespace android_webview {

// static
jni_zero::ScopedJavaLocalRef<JAwPermissionRequest> AwPermissionRequest::Create(
    std::unique_ptr<AwPermissionRequestDelegate> delegate,
    base::WeakPtr<AwPermissionRequest>* weak_ptr) {
  JNIEnv* env = AttachCurrentThread();
  auto permission_request =
      base::WrapUnique(new AwPermissionRequest(std::move(delegate)));
  *weak_ptr = permission_request->weak_factory_.GetWeakPtr();
  std::string origin = permission_request->GetOrigin().spec();
  int64_t resources = permission_request->GetResources();
  AwPermissionRequest* raw_request = permission_request.get();
  ScopedJavaLocalRef<JAwPermissionRequest> java_peer =
      AwPermissionRequestJni::create(
          env, jni_zero::MakeUnique(std::move(permission_request)), origin,
          resources);
  raw_request->java_ref_ =
      jni_zero::ScopedJavaGlobalWeakRef<JAwPermissionRequest>(env, java_peer);
  return java_peer;
}

AwPermissionRequest::AwPermissionRequest(
    std::unique_ptr<AwPermissionRequestDelegate> delegate)
    : delegate_(std::move(delegate)), processed_(false) {
  DCHECK(delegate_.get());
}

AwPermissionRequest::~AwPermissionRequest() {
  OnAcceptInternal(false);
}

void AwPermissionRequest::OnAccept(bool accept) {
  OnAcceptInternal(accept);
}

void AwPermissionRequest::OnAcceptInternal(bool accept) {
  if (!processed_) {
    delegate_->NotifyRequestResult(accept);
    processed_ = true;
  }
}

void AwPermissionRequest::DeleteThis() {
  ScopedJavaLocalRef<JAwPermissionRequest> j_request = GetJavaObject();
  if (!j_request)
    return;
  j_request->destroyNative(AttachCurrentThread());
}

ScopedJavaLocalRef<JAwPermissionRequest> AwPermissionRequest::GetJavaObject() {
  return java_ref_.get(AttachCurrentThread());
}

const GURL& AwPermissionRequest::GetOrigin() {
  return delegate_->GetOrigin();
}

int64_t AwPermissionRequest::GetResources() {
  return delegate_->GetResources();
}

void AwPermissionRequest::CancelAndDelete() {
  processed_ = true;
  DeleteThis();
}

}  // namespace android_webview

DEFINE_JNI(AwPermissionRequest)
