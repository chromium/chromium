// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_PUBLIC_BROWSER_ANDROID_BROWSER_CONTEXT_HANDLE_H_
#define CONTENT_PUBLIC_BROWSER_ANDROID_BROWSER_CONTEXT_HANDLE_H_

#include "content/common/content_export.h"
#include "content/public/android/content_public_browser_jni/BrowserContextHandle_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {

class BrowserContext;

// Returns a pointer to the native BrowserContext wrapped by the given Java
// BrowserContextHandle reference.
CONTENT_EXPORT content::BrowserContext* BrowserContextFromJavaHandle(
    jni_zero::JavaRef<JBrowserContextHandle> jhandle);

}  // namespace content

#endif  // CONTENT_PUBLIC_BROWSER_ANDROID_BROWSER_CONTEXT_HANDLE_H_
