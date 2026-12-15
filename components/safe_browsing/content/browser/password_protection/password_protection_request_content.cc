// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/safe_browsing/content/browser/password_protection/password_protection_request_content.h"

#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "components/safe_browsing/content/browser/client_side_detection/client_side_detection_feature_cache.h"
#include "components/safe_browsing/content/browser/password_protection/password_protection_commit_deferring_condition.h"
#include "components/safe_browsing/content/browser/password_protection/password_protection_service.h"
#include "components/safe_browsing/content/browser/web_ui/web_ui_content_info_singleton.h"
#include "components/safe_browsing/core/browser/password_protection/request_canceler.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/safe_browsing/core/common/proto/csd.pb.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/web_contents.h"
#include "url/gurl.h"

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
#include "components/safe_browsing/core/common/visual_utils.h"
#include "components/zoom/zoom_controller.h"
#include "content/public/browser/render_widget_host_view.h"
#include "mojo/public/cpp/base/proto_wrapper.h"
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)

#if BUILDFLAG(IS_ANDROID)
#include "ui/android/view_android.h"
#endif

namespace safe_browsing {

namespace {

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
void ExtractVisualFeaturesAndReplyOnUIThread(
    const SkBitmap& bitmap,
    base::OnceCallback<void(std::unique_ptr<VisualFeatures>)>
        ui_thread_callback) {
  std::unique_ptr<VisualFeatures> visual_features =
      visual_utils::ExtractVisualFeatures(bitmap);
  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE, base::BindOnce(std::move(ui_thread_callback),
                                std::move(visual_features)));
}
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)

void LogCSDCacheContainsDebuggingMetadata(
    LoginReputationClientRequest::DebuggingMetadata* debugging_metadata) {
  base::UmaHistogramBoolean(
      "PasswordProtection.CSDCacheContainsDebuggingMetadata",
      debugging_metadata != nullptr);
}

}  // namespace

// static
scoped_refptr<PasswordProtectionRequest>
PasswordProtectionRequestContent::CreateForTesting(
    content::WebContents* web_contents,
    const GURL& main_frame_url,
    const GURL& password_form_action,
    const GURL& password_form_frame_url,
    const std::string& mime_type,
    const std::string& username,
    PasswordType password_type,
    const std::vector<password_manager::MatchingReusedCredential>&
        matching_reused_credentials,
    LoginReputationClientRequest::TriggerType type,
    bool password_field_exists,
    PasswordProtectionServiceBase* pps,
    int request_timeout_in_ms,
    std::optional<OtpPhishingVerdictCallback> otp_phishing_verdict_callback) {
  scoped_refptr<PasswordProtectionRequest> request(
      base::MakeRefCounted<PasswordProtectionRequestContent>(
          web_contents, main_frame_url, password_form_action,
          password_form_frame_url, mime_type, username, password_type,
          matching_reused_credentials, type, password_field_exists, pps,
          request_timeout_in_ms, std::move(otp_phishing_verdict_callback)));
  static_cast<PasswordProtectionRequestContent*>(request.get())
      ->prevent_initiating_url_loader_for_testing_ = true;
  return request;
}

PasswordProtectionRequestContent::PasswordProtectionRequestContent(
    content::WebContents* web_contents,
    const GURL& main_frame_url,
    const GURL& password_form_action,
    const GURL& password_form_frame_url,
    const std::string& mime_type,
    const std::string& username,
    PasswordType password_type,
    const std::vector<password_manager::MatchingReusedCredential>&
        matching_reused_credentials,
    LoginReputationClientRequest::TriggerType type,
    bool password_field_exists,
    PasswordProtectionServiceBase* pps,
    int request_timeout_in_ms,
    std::optional<OtpPhishingVerdictCallback> otp_phishing_verdict_callback)
    : PasswordProtectionRequest(content::GetUIThreadTaskRunner({}),
                                content::GetIOThreadTaskRunner({}),
                                main_frame_url,
                                password_form_action,
                                password_form_frame_url,
                                mime_type,
                                username,
                                password_type,
                                matching_reused_credentials,
                                type,
                                password_field_exists,
                                pps,
                                request_timeout_in_ms,
                                std::move(otp_phishing_verdict_callback)),
      web_contents_(web_contents) {
  request_canceler_ = RequestCanceler::CreateRequestCanceler(
      weak_factory_.GetWeakPtr(), web_contents);
}

PasswordProtectionRequestContent::~PasswordProtectionRequestContent() = default;

void PasswordProtectionRequestContent::Cancel(bool timed_out) {
  DCHECK(content::BrowserThread::CurrentlyOn(content::BrowserThread::UI));
  scoped_refptr<PasswordProtectionRequestContent> self(this);
  // If request is canceled because `password_protection_service_` is shutting
  // down or `web_contents_` is destroyed, ignore all these deferred
  // navigations and clear `web_contents_`.
  if (!timed_out) {
    deferred_navigations_.clear();
    web_contents_ = nullptr;
  }
  PasswordProtectionRequest::Cancel(timed_out);
}

void PasswordProtectionRequestContent::ResumeDeferredNavigations() {
  scoped_refptr<PasswordProtectionRequestContent> self(this);
  while (!deferred_navigations_.empty()) {
    // ResumeNavigation may destroy the condition (removing it from
    // deferred_navigations_) or synchronously close the WebContents (clearing
    // deferred_navigations_), so erase before invoking ResumeNavigation().
    auto itr = deferred_navigations_.begin();
    PasswordProtectionCommitDeferringCondition* condition = *itr;
    deferred_navigations_.erase(itr);
    condition->ResumeNavigation();
  }
}

base::WeakPtr<PasswordProtectionRequest>
PasswordProtectionRequestContent::AsWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

void PasswordProtectionRequestContent::MaybeLogPasswordReuseLookupEvent(
    RequestOutcome outcome,
    const LoginReputationClientResponse* response) {
  PasswordProtectionService* service =
      static_cast<PasswordProtectionService*>(password_protection_service());
  service->MaybeLogPasswordReuseLookupEvent(web_contents_, outcome,
                                            password_type(), response);
}

void PasswordProtectionRequestContent::MaybeAddPingToWebUI(
    const std::string& oauth_token) {
  web_ui_token_ = WebUIContentInfoSingleton::GetInstance()->AddToPGPings(
      *request_proto_, oauth_token);
}

void PasswordProtectionRequestContent::MaybeAddResponseToWebUI(
    const LoginReputationClientResponse& response) {
  WebUIContentInfoSingleton::GetInstance()->AddToPGResponses(web_ui_token_,
                                                             response);
}

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
bool PasswordProtectionRequestContent::IsClientSideDetectionEnabled() {
  return true;
}

bool PasswordProtectionRequestContent::IsVisualFeaturesEnabled() {
  return true;
}

void PasswordProtectionRequestContent::AddDebuggingMetadata() {
  if (is_finished() || !password_protection_service()) {
    return;
  }
  // We first include the debugging metadata in the request_proto_ before
  // checking if visual features can be added.
  ClientSideDetectionFeatureCache* feature_cache_map =
      web_contents_
          ? ClientSideDetectionFeatureCache::FromWebContents(web_contents_)
          : nullptr;
  if (feature_cache_map &&
      password_protection_service()->IsExtendedReporting() &&
      trigger_type() == LoginReputationClientRequest::PASSWORD_REUSE_EVENT) {
    LoginReputationClientRequest::DebuggingMetadata* debugging_metadata =
        feature_cache_map->GetDebuggingMetadataForURL(main_frame_url());

    LogCSDCacheContainsDebuggingMetadata(debugging_metadata);
    if (debugging_metadata) {
      request_proto_->mutable_csd_debugging_metadata()->Swap(
          debugging_metadata);
      feature_cache_map->RemoveDebuggingMetadataForURL(main_frame_url());

      // We expect the debugging metadata size to be non-zero in most cases
      // because we'd expect that at least the Preclassification checks
      // would have ran if the tab has loaded the page.

      base::UmaHistogramCounts100(
          "PasswordProtection.CSDCacheDebuggingMetadataSizeAtHit",
          feature_cache_map->GetTotalDebuggingMetadataMapEntriesSize());
    }
  }

  if (IsVisualFeaturesEnabled()) {
    MaybeCollectVisualFeatures();
  } else {
    SendRequest();
  }
}

bool PasswordProtectionRequestContent::ShouldCollectVisualFeatures() {
  if (is_finished() || !password_protection_service() || !web_contents_) {
    return false;
  }
  // TODO(crbug.com/40926113): Unify this with the code to populate
  // content_area_width and content_area_height on desktop.
#if BUILDFLAG(IS_ANDROID)
  if (password_protection_service()->IsExtendedReporting() &&
      !password_protection_service()->IsIncognito()) {
    content::RenderWidgetHostView* view =
        web_contents_ ? web_contents_->GetRenderWidgetHostView() : nullptr;
    if (view && view->GetNativeView()) {
      gfx::SizeF content_area_size = view->GetNativeView()->viewport_size();
      request_proto_->set_content_area_height(content_area_size.height());
      request_proto_->set_content_area_width(content_area_size.width());
    }
  }
#endif

  visual_utils::CanExtractVisualFeaturesResult
      can_extract_visual_features_result =
#if BUILDFLAG(IS_ANDROID)
          visual_utils::CanExtractVisualFeatures(
              password_protection_service()->IsExtendedReporting(),
              password_protection_service()->IsIncognito(),
              gfx::Size(request_proto_->content_area_width(),
                        request_proto_->content_area_height()));
#else
          visual_utils::CanExtractVisualFeatures(
              password_protection_service()->IsExtendedReporting(),
              password_protection_service()->IsIncognito(),
              gfx::Size(request_proto_->content_area_width(),
                        request_proto_->content_area_height()),
              zoom::ZoomController::GetZoomLevelForWebContents(web_contents_));
#endif

  base::UmaHistogramEnumeration("PasswordProtection.VisualFeaturesClearReason",
                                can_extract_visual_features_result);

  // Once the DOM features are collected, either collect visual features, or go
  // straight to sending the ping.
  bool trigger_type_supports_visual_features =
      trigger_type() == LoginReputationClientRequest::UNFAMILIAR_LOGIN_PAGE ||
      trigger_type() == LoginReputationClientRequest::PASSWORD_REUSE_EVENT ||
      trigger_type() ==
          LoginReputationClientRequest::ONE_TIME_PASSWORD_FIELD_DETECTED;

  return trigger_type_supports_visual_features &&
         can_extract_visual_features_result ==
             visual_utils::CanExtractVisualFeaturesResult::
                 kCanExtractVisualFeatures;
}

void PasswordProtectionRequestContent::MaybeCollectVisualFeatures() {
  if (ShouldCollectVisualFeatures()) {
    CollectVisualFeatures();
  } else {
    SendRequest();
  }
}

void PasswordProtectionRequestContent::CollectVisualFeatures() {
  content::RenderWidgetHostView* view =
      web_contents_ ? web_contents_->GetRenderWidgetHostView() : nullptr;

  if (!view) {
    SendRequest();
    return;
  }

  visual_feature_start_time_ = base::TimeTicks::Now();

  view->CopyFromSurface(
      gfx::Rect(), gfx::Size(), base::TimeDelta(),
      base::BindOnce(&PasswordProtectionRequestContent::OnScreenshotTaken,
                     weak_factory_.GetWeakPtr()));
}

void PasswordProtectionRequestContent::OnScreenshotTaken(
    const content::CopyFromSurfaceResult& result) {
  if (is_finished() || !password_protection_service()) {
    return;
  }
  // TODO(crbug.com/466199824): Update callsite to handle error case.
  const SkBitmap& bitmap = result.has_value() ? result->bitmap : SkBitmap();
  // Do the feature extraction on a worker thread, to avoid blocking the UI.
  auto ui_thread_callback = base::BindOnce(
      &PasswordProtectionRequestContent::OnVisualFeatureCollectionDone,
      weak_factory_.GetWeakPtr());
  base::ThreadPool::PostTask(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
       base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
      base::BindOnce(&ExtractVisualFeaturesAndReplyOnUIThread, bitmap,
                     std::move(ui_thread_callback)));
}

void PasswordProtectionRequestContent::OnVisualFeatureCollectionDone(
    std::unique_ptr<VisualFeatures> visual_features) {
  DCHECK(content::BrowserThread::CurrentlyOn(content::BrowserThread::UI));
  if (is_finished() || !password_protection_service()) {
    return;
  }

  request_proto_->mutable_visual_features()->Swap(visual_features.get());

  base::UmaHistogramMediumTimes(
      "PasswordProtection.VisualFeatureExtractionDuration",
      base::TimeTicks::Now() - visual_feature_start_time_);

  SendRequest();
}
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)

#if BUILDFLAG(IS_ANDROID)
void PasswordProtectionRequestContent::SetReferringAppInfo() {
  PasswordProtectionService* service =
      static_cast<PasswordProtectionService*>(password_protection_service());
  ReferringAppInfo referring_app_info =
      service->GetReferringAppInfo(web_contents_);
  UMA_HISTOGRAM_ENUMERATION("PasswordProtection.RequestReferringAppSource",
                            referring_app_info.referring_app_source(),
                            ReferringAppInfo::ReferringAppSource_MAX + 1);
  *request_proto_->mutable_referring_app_info() = std::move(referring_app_info);
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace safe_browsing
