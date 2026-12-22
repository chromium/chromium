// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/js_java_interaction/aw_web_message_host_factory.h"

#include <string>

#include "android_webview/browser/js_java_interaction/js_reply_proxy.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "components/js_injection/browser/js_communication_host.h"
#include "components/js_injection/browser/web_message.h"
#include "components/js_injection/browser/web_message_host.h"
#include "components/origin_matcher/origin_matcher.h"
#include "content/public/browser/android/message_payload.h"
#include "content/public/browser/android/message_port_helper.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "android_webview/browser_jni_headers/WebMessageListenerHolder_jni.h"
#include "android_webview/browser_jni_headers/WebMessageListenerInfo_jni.h"

namespace android_webview {
namespace {

// Calls through to WebMessageListenerInfo.
class AwWebMessageHost : public js_injection::WebMessageHost {
 public:
  AwWebMessageHost(
      js_injection::WebMessageReplyProxy* reply_proxy,
      const jni_zero::ScopedJavaGlobalRef<JWebMessageListenerHolder>& listener,
      const std::string& top_level_origin_string,
      const std::string& origin_string,
      bool is_main_frame)
      : reply_proxy_(reply_proxy),
        listener_(listener),
        top_level_origin_string_(top_level_origin_string),
        origin_string_(origin_string),
        is_main_frame_(is_main_frame) {}

  ~AwWebMessageHost() override = default;

  // js_injection::WebMessageHost:
  void OnPostMessage(
      std::unique_ptr<js_injection::WebMessage> message) override {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    // We do manual conversion here to explicitly pass ownership which is
    // not done automatically by the default JniZero converter.
    jni_zero::ScopedJavaLocalRef<JArray<JMessagePort>> jports =
        content::android::CreateJavaMessagePort(std::move(message->ports));
    listener_->onPostMessage(env, message->message, top_level_origin_string_,
                             origin_string_, is_main_frame_, jports,
                             reply_proxy_.GetJavaPeer());
  }

 private:
  JsReplyProxy reply_proxy_;
  jni_zero::ScopedJavaGlobalRef<JWebMessageListenerHolder> listener_;
  const std::string top_level_origin_string_;
  const std::string origin_string_;
  const bool is_main_frame_;
};

}  // namespace

AwWebMessageHostFactory::AwWebMessageHostFactory(
    jni_zero::JavaRef<JWebMessageListenerHolder> listener)
    : listener_(listener) {}

AwWebMessageHostFactory::~AwWebMessageHostFactory() = default;

// static
std::vector<jni_zero::ScopedJavaLocalRef<JWebMessageListenerInfo>>
AwWebMessageHostFactory::GetWebMessageListenerInfo(
    js_injection::JsCommunicationHost* host,
    JNIEnv* env) {
  auto factories = host->GetWebMessageHostFactories();
  std::vector<jni_zero::ScopedJavaLocalRef<JWebMessageListenerInfo>> ret;

  for (size_t i = 0; i < factories.size(); ++i) {
    const auto& factory = factories[i];
    const std::vector<std::string> rules =
        factory.allowed_origin_rules.Serialize();
    ret.push_back(WebMessageListenerInfoJni::create(
        env, factory.js_name, rules, factory.world_id,
        static_cast<AwWebMessageHostFactory*>(factory.factory)->listener_));
  }
  return ret;
}

base::WeakPtr<js_injection::WebMessageHostFactory>
AwWebMessageHostFactory::GetWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

std::unique_ptr<js_injection::WebMessageHost>
AwWebMessageHostFactory::CreateHost(const std::string& top_level_origin_string,
                                    const std::string& origin_string,
                                    bool is_main_frame,
                                    js_injection::WebMessageReplyProxy* proxy) {
  return std::make_unique<AwWebMessageHost>(
      proxy, listener_, top_level_origin_string, origin_string, is_main_frame);
}

}  // namespace android_webview

DEFINE_JNI(WebMessageListenerHolder)
DEFINE_JNI(WebMessageListenerInfo)
