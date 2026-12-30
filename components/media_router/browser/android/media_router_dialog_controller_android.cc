// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/media_router/browser/android/media_router_dialog_controller_android.h"

#include <string>
#include <vector>

#include "base/android/jni_string.h"
#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "components/media_router/browser/android/media_router_android.h"
#include "components/media_router/browser/media_router.h"
#include "components/media_router/browser/media_router_factory.h"
#include "components/media_router/browser/media_router_metrics.h"
#include "components/media_router/browser/presentation/start_presentation_context.h"
#include "components/media_router/common/media_source.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/presentation_request.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "third_party/blink/public/mojom/presentation/presentation.mojom.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/media_router/browser/android/jni_headers/BrowserMediaRouterDialogController_jni.h"

using content::WebContents;

namespace media_router {

void MediaRouterDialogControllerAndroid::OnSinkSelected(
    const std::string& source_id,
    const std::string& sink_id) {
  auto start_presentation_context = std::move(start_presentation_context_);
  if (!start_presentation_context) {
    return;
  }

  const auto& presentation_request =
      start_presentation_context->presentation_request();

#ifndef NDEBUG
  // Verify that there was a request containing the source id the sink was
  // selected for.
  std::vector<MediaSource> sources;
  for (const auto& url : presentation_request.presentation_urls) {
    sources.push_back(MediaSource::ForPresentationUrl(url));
  }
  bool is_source_from_request = false;
  for (const auto& source : sources) {
    if (source.id() == source_id) {
      is_source_from_request = true;
      break;
    }
  }
  DCHECK(is_source_from_request);
#endif  // NDEBUG

  content::BrowserContext* browser_context = initiator()->GetBrowserContext();
  MediaRouter* router =
      MediaRouterFactory::GetApiForBrowserContext(browser_context);
  router->CreateRoute(
      source_id, sink_id, presentation_request.frame_origin, initiator(),
      base::BindOnce(&StartPresentationContext::HandleRouteResponse,
                     std::move(start_presentation_context)),
      base::TimeDelta());
  MediaRouterMetrics::RecordMediaRouterAndroidDialogAction(
      MediaRouterAndroidDialogAction::kStartRoute);
}

void MediaRouterDialogControllerAndroid::OnRouteClosed(
    const std::string& media_route_id) {
  MediaRouter* router = MediaRouterFactory::GetApiForBrowserContext(
      initiator()->GetBrowserContext());

  router->TerminateRoute(media_route_id);

  CancelPresentationRequest();
  MediaRouterMetrics::RecordMediaRouterAndroidDialogAction(
      MediaRouterAndroidDialogAction::kTerminateRoute);
}

void MediaRouterDialogControllerAndroid::OnDialogCancelled() {
  CancelPresentationRequest();
}

void MediaRouterDialogControllerAndroid::OnMediaSourceNotSupported() {
  auto request = std::move(start_presentation_context_);
  if (!request) {
    return;
  }

  request->InvokeErrorCallback(blink::mojom::PresentationError(
      blink::mojom::PresentationErrorType::NO_AVAILABLE_SCREENS,
      "No screens found."));
}

void MediaRouterDialogControllerAndroid::CancelPresentationRequest() {
  auto request = std::move(start_presentation_context_);
  if (!request) {
    return;
  }

  request->InvokeErrorCallback(blink::mojom::PresentationError(
      blink::mojom::PresentationErrorType::PRESENTATION_REQUEST_CANCELLED,
      "Dialog closed."));
}

MediaRouterDialogControllerAndroid::MediaRouterDialogControllerAndroid(
    WebContents* web_contents)
    : content::WebContentsUserData<MediaRouterDialogControllerAndroid>(
          *web_contents),
      MediaRouterDialogController(web_contents) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_dialog_controller_.Reset(BrowserMediaRouterDialogControllerJni::create(
      env, jni_zero::MakeRaw(this), web_contents));
}

MediaRouterDialogControllerAndroid::~MediaRouterDialogControllerAndroid() {
  if (java_dialog_controller_) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    java_dialog_controller_->onNativeDestroyed(env);
  }
}

void MediaRouterDialogControllerAndroid::CreateMediaRouterDialog(
    MediaRouterDialogActivationLocation activation_location) {
  JNIEnv* env = jni_zero::AttachCurrentThread();

  std::vector<MediaSource> sources;
  for (const auto& url :
       start_presentation_context_->presentation_request().presentation_urls) {
    sources.push_back(MediaSource::ForPresentationUrl(url));
  }

  // If it's a single route with the same source, show the controller dialog
  // instead of the device picker.
  // TODO(avayvod): maybe this logic should be in
  // ControllerPresentationServiceDelegateImpl: if the route exists for the same
  // frame and tab, show the route controller dialog, if not, show the device
  // picker.
  MediaRouterAndroid* router = static_cast<MediaRouterAndroid*>(
      MediaRouterFactory::GetApiForBrowserContext(
          initiator()->GetBrowserContext()));
  for (const auto& source : sources) {
    const MediaSource::Id& source_id = source.id();
    const MediaRoute* matching_route = router->FindRouteBySource(source_id);
    if (!matching_route) {
      continue;
    }

    java_dialog_controller_->openRouteControllerDialog(
        env, source_id, matching_route->media_route_id());
    MediaRouterMetrics::RecordMediaRouterAndroidDialogType(
        MediaRouterAndroidDialogType::kRouteController);
    return;
  }

  java_dialog_controller_->openRouteChooserDialog(
      env, base::ToVector(sources, &MediaSource::id));
  MediaRouterMetrics::RecordMediaRouterAndroidDialogType(
      MediaRouterAndroidDialogType::kRouteChooser);
}

void MediaRouterDialogControllerAndroid::CloseMediaRouterDialog() {
  JNIEnv* env = jni_zero::AttachCurrentThread();

  java_dialog_controller_->closeDialog(env);
}

bool MediaRouterDialogControllerAndroid::IsShowingMediaRouterDialog() const {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return java_dialog_controller_->isShowingDialog(env);
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(MediaRouterDialogControllerAndroid);

}  // namespace media_router

DEFINE_JNI(BrowserMediaRouterDialogController)
