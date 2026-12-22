// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/download/network/android/network_status_listener_android.h"

#include "base/trace_event/trace_event.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/download/network/jni_headers/NetworkStatusListenerAndroid_jni.h"

namespace download {

NetworkStatusListenerAndroid::NetworkStatusListenerAndroid() = default;

NetworkStatusListenerAndroid::~NetworkStatusListenerAndroid() = default;

void NetworkStatusListenerAndroid::OnNetworkStatusReady(
    int32_t connectionType) {
  DCHECK(observer_);
  using ConnectionType = net::NetworkChangeNotifier::ConnectionType;
  ConnectionType connection_type = static_cast<ConnectionType>(connectionType);
  observer_->OnNetworkStatusReady(connection_type);
}

void NetworkStatusListenerAndroid::NotifyNetworkChange(int32_t connectionType) {
  DCHECK(observer_);
  using ConnectionType = net::NetworkChangeNotifier::ConnectionType;
  ConnectionType connection_type = static_cast<ConnectionType>(connectionType);
  observer_->OnNetworkChanged(connection_type);
}

void NetworkStatusListenerAndroid::Start(
    NetworkStatusListener::Observer* observer) {
  TRACE_EVENT0("download_service", "NetworkStatusListenerAndroid.Start");

  NetworkStatusListener::Start(observer);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_obj_.Reset(env, NetworkStatusListenerAndroidJni::create(
                           env, reinterpret_cast<intptr_t>(this)));
}

void NetworkStatusListenerAndroid::Stop() {
  NetworkStatusListener::Stop();
  java_obj_->clearNativePtr(jni_zero::AttachCurrentThread());
}

net::NetworkChangeNotifier::ConnectionType
NetworkStatusListenerAndroid::GetConnectionType() {
  int connection_type =
      java_obj_->getCurrentConnectionType(jni_zero::AttachCurrentThread());
  return static_cast<net::NetworkChangeNotifier::ConnectionType>(
      connection_type);
}

}  // namespace download

DEFINE_JNI(NetworkStatusListenerAndroid)
