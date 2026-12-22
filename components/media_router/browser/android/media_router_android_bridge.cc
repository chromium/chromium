// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/media_router/browser/android/media_router_android_bridge.h"

#include "base/android/jni_string.h"
#include "components/media_router/browser/android/flinging_controller_bridge.h"
#include "components/media_router/browser/android/media_router_android.h"
#include "content/public/browser/web_contents.h"
#include "media/base/media_controller.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/media_router/browser/android/jni_headers/BrowserMediaRouter_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::ScopedJavaLocalRef;

namespace media_router {

MediaRouterAndroidBridge::MediaRouterAndroidBridge(MediaRouterAndroid* router)
    : native_media_router_(router) {
  JNIEnv* env = AttachCurrentThread();
  java_media_router_.Reset(
      BrowserMediaRouterJni::create(env, reinterpret_cast<int64_t>(this)));
}

MediaRouterAndroidBridge::~MediaRouterAndroidBridge() {
  JNIEnv* env = AttachCurrentThread();
  // When |this| is destroyed, there might still pending runnables on the Java
  // side, that are keeping the Java object alive. These runnables might try to
  // call back to the native side when executed. We need to signal to the Java
  // counterpart that it can't call back into native anymore.
  java_media_router_->teardown(env);
}

void MediaRouterAndroidBridge::CreateRoute(const MediaSource::Id& source_id,
                                           const MediaSink::Id& sink_id,
                                           const std::string& presentation_id,
                                           const url::Origin& origin,
                                           content::WebContents* web_contents,
                                           int route_request_id) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContents> java_web_contents;
  if (web_contents) {
    java_web_contents = web_contents->GetJavaWebContents();
  }

  java_media_router_->createRoute(env, source_id, sink_id, presentation_id,
                                  origin.GetURL().spec(), java_web_contents,
                                  route_request_id);
}

void MediaRouterAndroidBridge::JoinRoute(const MediaSource::Id& source_id,
                                         const std::string& presentation_id,
                                         const url::Origin& origin,
                                         content::WebContents* web_contents,
                                         int route_request_id) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContents> java_web_contents;
  if (web_contents) {
    java_web_contents = web_contents->GetJavaWebContents();
  }

  java_media_router_->joinRoute(env, source_id, presentation_id,
                                origin.GetURL().spec(), java_web_contents,
                                route_request_id);
}

void MediaRouterAndroidBridge::TerminateRoute(const MediaRoute::Id& route_id) {
  JNIEnv* env = AttachCurrentThread();
  java_media_router_->closeRoute(env, route_id);
}

void MediaRouterAndroidBridge::SendRouteMessage(const MediaRoute::Id& route_id,
                                                const std::string& message) {
  JNIEnv* env = AttachCurrentThread();
  java_media_router_->sendStringMessage(env, route_id, message);
}

void MediaRouterAndroidBridge::DetachRoute(const MediaRoute::Id& route_id) {
  JNIEnv* env = AttachCurrentThread();
  java_media_router_->detachRoute(env, route_id);
}

bool MediaRouterAndroidBridge::StartObservingMediaSinks(
    const MediaSource::Id& source_id,
    const url::Origin& origin) {
  JNIEnv* env = AttachCurrentThread();
  return java_media_router_->startObservingMediaSinks(env, source_id,
                                                      origin.GetURL().spec());
}

void MediaRouterAndroidBridge::StopObservingMediaSinks(
    const MediaSource::Id& source_id) {
  JNIEnv* env = AttachCurrentThread();
  java_media_router_->stopObservingMediaSinks(env, source_id);
}

std::unique_ptr<media::FlingingController>
MediaRouterAndroidBridge::GetFlingingController(
    const MediaRoute::Id& route_id) {
  JNIEnv* env = AttachCurrentThread();

  ScopedJavaLocalRef<JFlingingControllerBridge> flinging_controller =
      java_media_router_->getFlingingControllerBridge(env, route_id);

  if (flinging_controller.is_null()) {
    return nullptr;
  }

  return std::make_unique<FlingingControllerBridge>(flinging_controller);
}

void MediaRouterAndroidBridge::OnSinksReceived(JNIEnv* env,
                                               const std::string& source_urn,
                                               int32_t count) {
  std::vector<MediaSink> sinks_converted;
  sinks_converted.reserve(count);
  for (int i = 0; i < count; ++i) {
    sinks_converted.push_back(MediaSink(
        java_media_router_->getSinkUrn(env, source_urn, i),
        java_media_router_->getSinkName(env, source_urn, i),
        SinkIconType::GENERIC, mojom::MediaRouteProviderId::ANDROID_CAF));
  }
  native_media_router_->OnSinksReceived(source_urn, sinks_converted);
}

void MediaRouterAndroidBridge::OnRouteCreated(const std::string& media_route_id,
                                              const std::string& sink_id,
                                              int32_t route_request_id,
                                              bool is_local) {
  native_media_router_->OnRouteCreated(media_route_id, sink_id,
                                       route_request_id, is_local);
}

void MediaRouterAndroidBridge::OnRouteMediaSourceUpdated(
    const std::string& media_route_id,
    const std::string& media_source_id) {
  native_media_router_->OnRouteMediaSourceUpdated(media_route_id,
                                                  media_source_id);
}

void MediaRouterAndroidBridge::OnCreateRouteRequestError(
    const std::string& error_text,
    int32_t route_request_id) {
  native_media_router_->OnCreateRouteRequestError(error_text, route_request_id);
}

void MediaRouterAndroidBridge::OnJoinRouteRequestError(
    const std::string& error_text,
    int32_t route_request_id) {
  native_media_router_->OnJoinRouteRequestError(error_text, route_request_id);
}

void MediaRouterAndroidBridge::OnRouteTerminated(
    const std::string& media_route_id) {
  native_media_router_->OnRouteTerminated(media_route_id);
}

void MediaRouterAndroidBridge::OnRouteClosed(
    const std::string& media_route_id,
    const std::optional<std::string>& error) {
  native_media_router_->OnRouteClosed(media_route_id, error);
}

void MediaRouterAndroidBridge::OnMessage(const std::string& media_route_id,
                                         const std::string& message) {
  native_media_router_->OnMessage(media_route_id, message);
}

}  // namespace media_router

DEFINE_JNI(BrowserMediaRouter)
