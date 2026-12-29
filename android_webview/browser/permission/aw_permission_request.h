// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ANDROID_WEBVIEW_BROWSER_PERMISSION_AW_PERMISSION_REQUEST_H_
#define ANDROID_WEBVIEW_BROWSER_PERMISSION_AW_PERMISSION_REQUEST_H_

#include <stdint.h>

#include "android_webview/browser_jni_headers/AwPermissionRequest_shared_jni.h"
#include "base/memory/weak_ptr.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"

namespace android_webview {

class AwPermissionRequestDelegate;

// This class wraps a permission request, it works with PermissionRequestHandler
// and its Java peer to represent the request to AwContentsClient.
// The specific permission request should implement the
// AwPermissionRequestDelegate interface, See MediaPermissionRequest.
// This object is owned by the java peer.
//
// Lifetime: Temporary
class AwPermissionRequest {
 public:
  // GENERATED_JAVA_ENUM_PACKAGE: org.chromium.android_webview.permission
  enum Resource {
    Geolocation = 1 << 0,
    VideoCapture = 1 << 1,
    AudioCapture = 1 << 2,
    ProtectedMediaId = 1 << 3,
    MIDISysex = 1 << 4,
  };

  // Take the ownership of |delegate|. Returns the native pointer in
  // |weak_ptr|, which is owned by the returned java peer.
  static jni_zero::ScopedJavaLocalRef<JAwPermissionRequest> Create(
      std::unique_ptr<AwPermissionRequestDelegate> delegate,
      base::WeakPtr<AwPermissionRequest>* weak_ptr);

  AwPermissionRequest(const AwPermissionRequest&) = delete;
  AwPermissionRequest& operator=(const AwPermissionRequest&) = delete;

  ~AwPermissionRequest();

  // Return the Java peer. Must be null-checked.
  jni_zero::ScopedJavaLocalRef<JAwPermissionRequest> GetJavaObject();

  // Invoked by Java peer when request is processed, |granted| indicates the
  // request was granted or not.
  void OnAccept(bool granted);

  // Return the origin which initiated the request.
  const GURL& GetOrigin();

  // Return the resources origin requested.
  int64_t GetResources();

  // Cancel this request. Guarantee that
  // AwPermissionRequestDelegate::NotifyRequestResult will not be called after
  // this call. This also deletes this object, so weak pointers are invalidated
  // and raw pointers become dangling pointers.
  void CancelAndDelete();

 private:
  friend class TestPermissionRequestHandlerClient;

  explicit AwPermissionRequest(
      std::unique_ptr<AwPermissionRequestDelegate> delegate);

  void OnAcceptInternal(bool accept);
  void DeleteThis();

  std::unique_ptr<AwPermissionRequestDelegate> delegate_;
  jni_zero::ScopedJavaGlobalWeakRef<JAwPermissionRequest> java_ref_;

  bool processed_;
  base::WeakPtrFactory<AwPermissionRequest> weak_factory_{this};
};

}  // namespace android_webview

#endif  // ANDROID_WEBVIEW_BROWSER_PERMISSION_AW_PERMISSION_REQUEST_H_
