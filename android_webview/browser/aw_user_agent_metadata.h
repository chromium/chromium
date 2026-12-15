// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ANDROID_WEBVIEW_BROWSER_AW_USER_AGENT_METADATA_H_
#define ANDROID_WEBVIEW_BROWSER_AW_USER_AGENT_METADATA_H_

#include "android_webview/browser_jni_headers/AwUserAgentMetadata_shared_jni.h"
#include "third_party/blink/public/common/user_agent/user_agent_metadata.h"
#include "third_party/jni_zero/jni_zero.h"

namespace android_webview {

blink::UserAgentMetadata FromJavaAwUserAgentMetadata(
    JNIEnv* env,
    jni_zero::JavaRef<JAwUserAgentMetadata> java_ua_metadata);

jni_zero::ScopedJavaLocalRef<JAwUserAgentMetadata> ToJavaAwUserAgentMetadata(
    JNIEnv* env,
    const blink::UserAgentMetadata& ua_meta_data);

}  // namespace android_webview

#endif  // ANDROID_WEBVIEW_BROWSER_AW_USER_AGENT_METADATA_H_
