// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_DOWNLOAD_NETWORK_ANDROID_NETWORK_STATUS_LISTENER_ANDROID_H_
#define COMPONENTS_DOWNLOAD_NETWORK_ANDROID_NETWORK_STATUS_LISTENER_ANDROID_H_

#include "components/download/network/jni_headers/NetworkStatusListenerAndroid_shared_jni.h"
#include "components/download/network/network_status_listener.h"
#include "third_party/jni_zero/jni_zero.h"

namespace download {

// Android implementation of NetworkStatusListener.
// Backed by a Java class that can notify network change even when the app is
// in the background.
// The default implementation with net::NetworkChangeNotifier will NOT
// immediately notify changes when the app is in the background.
class NetworkStatusListenerAndroid : public NetworkStatusListener {
 public:
  NetworkStatusListenerAndroid();

  NetworkStatusListenerAndroid(const NetworkStatusListenerAndroid&) = delete;
  NetworkStatusListenerAndroid& operator=(const NetworkStatusListenerAndroid&) =
      delete;

  ~NetworkStatusListenerAndroid() override;

  // NetworkStatusListener implementation.
  void Start(NetworkStatusListener::Observer* observer) override;
  void Stop() override;
  net::NetworkChangeNotifier::ConnectionType GetConnectionType() override;

  void OnNetworkStatusReady(int32_t connectionType);

  void NotifyNetworkChange(int32_t connectionType);

 private:
  // The Java side object owned by this class.
  jni_zero::ScopedJavaGlobalRef<JNetworkStatusListenerAndroid> java_obj_;
};

}  // namespace download

#endif  // COMPONENTS_DOWNLOAD_NETWORK_ANDROID_NETWORK_STATUS_LISTENER_ANDROID_H_
