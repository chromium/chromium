// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/browser/android/browser_context_handle.h"

#include "content/public/browser/browser_context.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "content/public/android/content_jni_headers/BrowserContextHandleImpl_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;

namespace content {

// static
BrowserContext* BrowserContextFromJavaHandle(
    JavaRef<JBrowserContextHandle> jhandle) {
  if (!jhandle)
    return nullptr;

  return reinterpret_cast<BrowserContext*>(
      Java_BrowserContextHandleImpl_getNativeBrowserContextPointer(
          AttachCurrentThread(), jhandle));
}

}  // namespace content

DEFINE_JNI(BrowserContextHandleImpl)
