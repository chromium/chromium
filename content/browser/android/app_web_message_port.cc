// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/android/app_web_message_port.h"

#include <memory>

#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/task/single_thread_task_runner.h"
#include "content/public/browser/android/message_payload.h"
#include "content/public/browser/android/message_port_helper.h"
#include "content/public/browser/browser_thread.h"
#include "mojo/public/cpp/bindings/message.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "third_party/blink/public/common/messaging/message_port_channel.h"
#include "third_party/blink/public/common/messaging/message_port_descriptor.h"
#include "third_party/blink/public/common/messaging/string_message_codec.h"
#include "third_party/blink/public/common/messaging/transferable_message.h"
#include "third_party/blink/public/common/messaging/transferable_message_mojom_traits.h"
#include "third_party/blink/public/common/messaging/web_message_port.h"
#include "third_party/blink/public/mojom/blob/blob.mojom.h"
#include "third_party/blink/public/mojom/messaging/transferable_message.mojom.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "content/public/android/content_jni_headers/AppWebMessagePort_jni.h"

namespace content::android {

jni_zero::ScopedJavaLocalRef<JArray<JMessagePort>> CreateJavaMessagePort(
    std::vector<blink::MessagePortDescriptor> descriptors) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  std::vector<jni_zero::ScopedJavaLocalRef<JMessagePort>> j_descriptors;
  j_descriptors.reserve(descriptors.size());
  for (auto& descriptor : descriptors) {
    // JNI mirror types have a flat hierarchy, and `AppWebMessagePort`
    // implements `MessagePort`.
    j_descriptors.push_back(
        AppWebMessagePort::Create(std::move(descriptor)).As<JMessagePort>());
  }

  JNIEnv* env = jni_zero::AttachCurrentThread();
  // Keep the runtime element class as AppWebMessagePort (which implements
  // MessagePort) because JNI_AppWebMessagePort_CreatePair returns
  // AppWebMessagePort[] to Java.
  return jni_zero::NewArray(
      env, j_descriptors,
      org_chromium_content_browser_AppWebMessagePort_clazz(env));
}

std::vector<blink::MessagePortDescriptor> ReleaseJavaMessagePort(
    JNIEnv* env,
    jni_zero::JavaRef<JArray<JMessagePort>> jports) {
  return AppWebMessagePort::Release(env, jports);
}

// static
jni_zero::ScopedJavaLocalRef<JAppWebMessagePort> AppWebMessagePort::Create(
    blink::MessagePortDescriptor&& descriptor) {
  auto app_web_message_port =
      base::WrapUnique(new AppWebMessagePort(std::move(descriptor)));
  JNIEnv* env = jni_zero::AttachCurrentThread();
  auto* app_web_messge_port_ptr = app_web_message_port.get();
  auto j_obj = AppWebMessagePortJni::New(
      env, reinterpret_cast<intptr_t>(app_web_message_port.release()));
  app_web_messge_port_ptr->j_obj_ =
      jni_zero::ScopedJavaGlobalWeakRef<JAppWebMessagePort>(env, j_obj);
  return j_obj;
}

// static
std::vector<blink::MessagePortDescriptor> AppWebMessagePort::Release(
    JNIEnv* env,
    jni_zero::JavaRef<JArray<JMessagePort>> jports) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  std::vector<blink::MessagePortDescriptor> ports;
  if (!jports.is_null()) {
    for (auto jport : jports.CreateView(env)) {
      // AppWebMessagePort is the concrete MessagePort implementation.
      int64_t port_ptr = jport.As<JAppWebMessagePort>()->getNativeObj(env);
      // Ports are heap allocated native objects. Since we are taking ownership
      // of the object from the Java code we are responsible for cleaning it up.
      std::unique_ptr<AppWebMessagePort> port =
          base::WrapUnique(reinterpret_cast<AppWebMessagePort*>(port_ptr));
      ports.emplace_back(port->PassPort());
    }
  }
  return ports;
}

AppWebMessagePort::AppWebMessagePort(blink::MessagePortDescriptor&& descriptor)
    : runner_(base::SingleThreadTaskRunner::GetCurrentDefault()),
      descriptor_(std::move(descriptor)) {
  // AppWebMessagePort can only be created on main thread.
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);

  connector_ = std::make_unique<mojo::Connector>(
      descriptor_.TakeHandleToEntangleWithEmbedder(),
      mojo::Connector::SINGLE_THREADED_SEND);
  connector_->set_connection_error_handler(
      base::BindOnce(&AppWebMessagePort::OnPipeError, base::Unretained(this)));
}

AppWebMessagePort::~AppWebMessagePort() {
  CHECK(runner_->BelongsToCurrentThread(), base::NotFatalUntil::M159);
  GiveDisentangledHandleIfNeeded();
  JNIEnv* env = jni_zero::AttachCurrentThread();
  GetJavaObj(env)->nativeDestroyed(env);
}

// JNI
void AppWebMessagePort::PostMessage(
    JNIEnv* env,
    jni_zero::JavaRef<JMessagePayload> j_message_payload,
    jni_zero::JavaRef<JArray<JMessagePort>> j_ports) {
  CHECK(runner_->BelongsToCurrentThread(), base::NotFatalUntil::M159);
  CHECK(descriptor_.IsValid(), base::NotFatalUntil::M159);
  CHECK(connector_, base::NotFatalUntil::M159);
  if (connector_->encountered_error()) {
    LOG(ERROR)
        << "Failed to send message to renderer, connector encountered error.";
    return;
  }
  blink::TransferableMessage transferable_message =
      blink::EncodeWebMessagePayload(
          ConvertToWebMessagePayloadFromJava(j_message_payload));
  transferable_message.ports =
      blink::MessagePortChannel::CreateFromHandles(Release(env, j_ports));
  // As the message is posted from an Android app and not from another renderer,
  // set the agent cluster ID to the embedder's, and nullify its task state ID.
  transferable_message.sender_agent_cluster_id =
      blink::WebMessagePort::GetEmbedderAgentClusterID();
  transferable_message.task_state_id = std::nullopt;

  mojo::Message mojo_message =
      blink::mojom::TransferableMessage::SerializeAsMessage(
          &transferable_message);
  bool send_result = connector_->Accept(&mojo_message);
  CHECK(send_result, base::NotFatalUntil::M159);
}

void AppWebMessagePort::SetShouldReceiveMessages(JNIEnv* env,
                                                 bool should_receive_message) {
  CHECK(runner_->BelongsToCurrentThread(), base::NotFatalUntil::M159);
  CHECK(connector_, base::NotFatalUntil::M159);
  if (!should_receive_message) {
    connector_->set_incoming_receiver(nullptr);
    j_strong_obj_.Reset();
  } else {
    connector_->set_incoming_receiver(this);
    if (!connector_errored_) {
      j_strong_obj_ = j_obj_.get(env);
    }
    if (!is_watching_) {
      is_watching_ = true;
      connector_->StartReceiving(runner_);
    }
  }
}

void AppWebMessagePort::CloseAndDestroy() {
  CHECK(runner_->BelongsToCurrentThread(), base::NotFatalUntil::M159);
  CHECK(connector_, base::NotFatalUntil::M159);
  delete this;
}

// mojo::MessageReceiver:
bool AppWebMessagePort::Accept(mojo::Message* message) {
  CHECK(runner_->BelongsToCurrentThread(), base::NotFatalUntil::M159);
  blink::TransferableMessage transferable_message;
  if (!blink::mojom::TransferableMessage::DeserializeFromMessage(
          std::move(*message), &transferable_message)) {
    // Decode mojo message failed.
    return false;
  }
  auto ports = std::move(transferable_message.ports);
  // Intentionally do not forward `transferable_message.sender_origin` to Java:
  // `CloneableMessage::sender_origin` is an untrusted, renderer-populated hint
  // and must not be exposed to embedders as an authoritative origin.
  auto optional_payload =
      blink::DecodeToWebMessagePayload(std::move(transferable_message));
  if (!optional_payload) {
    // Unsupported or invalid payload.
    return true;
  }
  const auto& payload = optional_payload.value();

  auto j_ports =
      CreateJavaMessagePort(blink::MessagePortChannel::ReleaseHandles(ports));
  jni_zero::ScopedJavaLocalRef<JMessagePayload> j_message =
      ConvertWebMessagePayloadToJava(payload);
  CHECK(j_message, base::NotFatalUntil::M159);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  GetJavaObj(env)->onMessage(env, j_message, j_ports);
  return true;
}

blink::MessagePortDescriptor AppWebMessagePort::PassPort() {
  CHECK(runner_->BelongsToCurrentThread(), base::NotFatalUntil::M159);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  GetJavaObj(env)->setTransferred(env);
  GiveDisentangledHandleIfNeeded();
  return std::move(descriptor_);
}

void AppWebMessagePort::OnPipeError() {
  CHECK(runner_->BelongsToCurrentThread(), base::NotFatalUntil::M159);
  connector_errored_ = true;
  j_strong_obj_.Reset();
}

void AppWebMessagePort::GiveDisentangledHandleIfNeeded() {
  CHECK(runner_->BelongsToCurrentThread(), base::NotFatalUntil::M159);
  if (!connector_ || !descriptor_.IsValid()) {
    return;
  }
  if (connector_errored_) {
    // Return an empty message pipe.
    descriptor_.GiveDisentangledHandle(mojo::ScopedMessagePipeHandle());
  } else {
    descriptor_.GiveDisentangledHandle(connector_->PassMessagePipe());
  }
  connector_.reset();
}

static jni_zero::ScopedJavaLocalRef<JArray<JAppWebMessagePort>>
JNI_AppWebMessagePort_CreatePair() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  blink::MessagePortDescriptorPair port_pair;
  std::vector<blink::MessagePortDescriptor> descriptors;
  descriptors.emplace_back(port_pair.TakePort0());
  descriptors.emplace_back(port_pair.TakePort1());
  // CreateJavaMessagePort() allocates the array with runtime element class
  // AppWebMessagePort.
  return CreateJavaMessagePort(std::move(descriptors))
      .As<JArray<JAppWebMessagePort>>();
}

}  // namespace content::android

DEFINE_JNI(AppWebMessagePort)
