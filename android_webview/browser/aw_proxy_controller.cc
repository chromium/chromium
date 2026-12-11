// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstddef>
#include <string>
#include <vector>

#include "android_webview/browser/network_service/aw_proxy_config_monitor.h"
#include "base/android/jni_android.h"
#include "base/android/jni_string.h"
#include "base/android/scoped_java_ref.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/task/current_thread.h"
#include "content/public/browser/browser_thread.h"
#include "net/proxy_resolution/proxy_config_service_android.h"
#include "third_party/jni_zero/default_conversions.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "android_webview/browser_jni_headers/AwProxyController_jni.h"

using base::android::AttachCurrentThread;
using base::android::HasException;
using base::android::JavaRef;
using base::android::ScopedJavaGlobalRef;
using content::BrowserThread;

namespace android_webview {

namespace {

void ProxyOverrideChanged(JavaRef<JRunnable> listener,
                          JavaRef<JExecutor> executor) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  if (!listener) {
    return;
  }
  JNIEnv* env = AttachCurrentThread();
  AwProxyControllerJni::proxyOverrideChanged(env, listener, executor);
  if (HasException(env)) {
    // Tell the chromium message loop to not perform any tasks after the current
    // one - we want to make sure we return to Java cleanly without first making
    // any new JNI calls.
    base::CurrentUIThread::Get()->Abort();
  }
}

}  // namespace

static std::string JNI_AwProxyController_SetProxyOverride(
    const std::vector<std::string>& url_schemes,
    const std::vector<std::string>& proxy_urls,
    const std::vector<std::string>& bypass_rules,
    JavaRef<JRunnable> listener,
    JavaRef<JExecutor> executor,
    const bool reverse_bypass) {
  std::vector<net::ProxyConfigServiceAndroid::ProxyOverrideRule> proxy_rules;
  DCHECK_EQ(url_schemes.size(), proxy_urls.size());
  proxy_rules.reserve(url_schemes.size());
  for (size_t i = 0; i < url_schemes.size(); ++i) {
    proxy_rules.emplace_back(url_schemes[i], proxy_urls[i]);
  }
  return AwProxyConfigMonitor::GetInstance()->SetProxyOverride(
      proxy_rules, bypass_rules, reverse_bypass,
      base::BindOnce(&ProxyOverrideChanged,
                     ScopedJavaGlobalRef<JRunnable>(listener),
                     ScopedJavaGlobalRef<JExecutor>(executor)));
}

static void JNI_AwProxyController_ClearProxyOverride(
    JavaRef<JRunnable> listener,
    JavaRef<JExecutor> executor) {
  AwProxyConfigMonitor::GetInstance()->ClearProxyOverride(base::BindOnce(
      &ProxyOverrideChanged, ScopedJavaGlobalRef<JRunnable>(listener),
      ScopedJavaGlobalRef<JExecutor>(executor)));
}

}  // namespace android_webview

DEFINE_JNI(AwProxyController)
