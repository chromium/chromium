// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_PUBLIC_BROWSER_ANDROID_MESSAGE_PORT_HELPER_H_
#define CONTENT_PUBLIC_BROWSER_ANDROID_MESSAGE_PORT_HELPER_H_

#include <vector>

#include "content/common/content_export.h"
#include "content/public/android/content_public_browser_jni/MessagePort_shared_jni.h"
#include "third_party/blink/public/common/messaging/message_port_descriptor.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content::android {

// Helper function for converting between arrays of
// `blink::MessagePortDescriptors` (the way message ports are passed around in
// C++) and Java arrays of MessagePorts (the way they are passed around
// in Java).

// Take the ownership of `MessagePortDescriptor`s, and create a java array of
// `org.chromium.content_public.browser.MessagePort` to wrap them.
CONTENT_EXPORT jni_zero::ScopedJavaLocalRef<JArray<JMessagePort>>
    CreateJavaMessagePort(std::vector<blink::MessagePortDescriptor>);

// The reverse: unwrap a java array of
// `org.chromium.content_public.browser.MessagePort`, taking ownership of the
// descriptors underneath and destroying the java wrappers. A null array yields
// an empty vector.
//
// Embedders that deliver messages over their own channel, rather than through
// `MessagePortProvider`, need this to move the ports across; everything inside
// content should be going through `MessagePortProvider` instead.
//
// Must be called on the UI thread.
CONTENT_EXPORT std::vector<blink::MessagePortDescriptor> ReleaseJavaMessagePort(
    JNIEnv* env,
    jni_zero::JavaRef<JArray<JMessagePort>> jports);

}  // namespace content::android

#endif  // CONTENT_PUBLIC_BROWSER_ANDROID_MESSAGE_PORT_HELPER_H_
