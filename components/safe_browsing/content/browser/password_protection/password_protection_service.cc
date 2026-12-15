// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/safe_browsing/content/browser/password_protection/password_protection_service.h"

#include <stddef.h>

#include <memory>
#include <string>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/rand_util.h"
#include "base/strings/escape.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/password_manager/core/browser/password_reuse_detector.h"
#include "components/safe_browsing/content/browser/password_protection/password_protection_commit_deferring_condition.h"
#include "components/safe_browsing/content/browser/password_protection/password_protection_request_content.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "components/safe_browsing/core/common/utils.h"
#include "components/zoom/zoom_controller.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "google_apis/google_api_keys.h"
#include "net/base/url_util.h"
#include "third_party/blink/public/common/page/page_zoom.h"

using content::WebContents;
using password_manager::metrics_util::PasswordType;

namespace safe_browsing {

PasswordProtectionService::PasswordProtectionService(
    const scoped_refptr<SafeBrowsingDatabaseManager>& database_manager,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    history::HistoryService* history_service,
    PrefService* pref_service,
    std::unique_ptr<SafeBrowsingTokenFetcher> token_fetcher,
    bool is_off_the_record,
    signin::IdentityManager* identity_manager,
    bool try_token_fetch,
    SafeBrowsingMetricsCollector* metrics_collector)
    : PasswordProtectionServiceBase(database_manager,
                                    url_loader_factory,
                                    history_service,
                                    pref_service,
                                    std::move(token_fetcher),
                                    is_off_the_record,
                                    identity_manager,
                                    try_token_fetch,
                                    metrics_collector) {}

PasswordProtectionService::~PasswordProtectionService() = default;

PasswordReuseInfo::PasswordReuseInfo() = default;

PasswordReuseInfo::PasswordReuseInfo(const PasswordReuseInfo& other) = default;

PasswordReuseInfo::~PasswordReuseInfo() = default;

#if defined(ON_FOCUS_PING_ENABLED)
void PasswordProtectionService::MaybeStartPasswordFieldOnFocusRequest(
    WebContents* web_contents,
    const GURL& main_frame_url,
    const GURL& password_form_action,
    const GURL& password_form_frame_url) {
  DCHECK(content::BrowserThread::CurrentlyOn(content::BrowserThread::UI));
  LoginReputationClientRequest::TriggerType trigger_type =
      LoginReputationClientRequest::UNFAMILIAR_LOGIN_PAGE;
  ReusedPasswordAccountType reused_password_account_type =
      GetPasswordProtectionReusedPasswordAccountType(
          PasswordType::PASSWORD_TYPE_UNKNOWN,
          /*username=*/"");
  if (CanSendPing(trigger_type, main_frame_url, reused_password_account_type)) {
    if (base::RandDouble() < kCsdProactivePasswordProtectionSampleRate.Get()) {
      MaybeTriggerClientSideDetectionScan(web_contents);
      return;
    }
    StartRequest(web_contents, main_frame_url, password_form_action,
                 password_form_frame_url, /* username */ "",
                 PasswordType::PASSWORD_TYPE_UNKNOWN,
                 {}, /* matching_reused_credentials: not used for this type */
                 LoginReputationClientRequest::UNFAMILIAR_LOGIN_PAGE, true);
  } else {
    RequestOutcome reason = GetPingNotSentReason(trigger_type, main_frame_url,
                                                 reused_password_account_type);
    LogNoPingingReason(trigger_type, reason, reused_password_account_type);
  }
}
#endif

void PasswordProtectionService::MaybeStartProtectedPasswordEntryRequest(
    WebContents* web_contents,
    const GURL& main_frame_url,
    const std::string& username,
    PasswordType password_type,
    const std::vector<password_manager::MatchingReusedCredential>&
        matching_reused_credentials,
    bool password_field_exists) {
  DCHECK(content::BrowserThread::CurrentlyOn(content::BrowserThread::UI));
  LoginReputationClientRequest::TriggerType trigger_type =
      LoginReputationClientRequest::PASSWORD_REUSE_EVENT;
  ReusedPasswordAccountType reused_password_account_type =
      GetPasswordProtectionReusedPasswordAccountType(password_type, username);
  bool can_show_interstitial =
      CanShowInterstitial(reused_password_account_type, main_frame_url);
  base::WeakPtr<PasswordProtectionService> weak_this =
      can_show_interstitial ? weak_ptr_factory_.GetWeakPtr() : nullptr;
  base::WeakPtr<WebContents> weak_web_contents =
      (can_show_interstitial && web_contents) ? web_contents->GetWeakPtr()
                                              : nullptr;
  if (IsSupportedPasswordTypeForPinging(password_type)) {
    if (CanSendPing(LoginReputationClientRequest::PASSWORD_REUSE_EVENT,
                    main_frame_url, reused_password_account_type)) {
      saved_passwords_matching_reused_credentials_ =
          matching_reused_credentials;
      StartRequest(web_contents, main_frame_url, GURL(), GURL(), username,
                   password_type, matching_reused_credentials,
                   LoginReputationClientRequest::PASSWORD_REUSE_EVENT,
                   password_field_exists);
    } else {
      RequestOutcome reason = GetPingNotSentReason(
          trigger_type, main_frame_url, reused_password_account_type);
      LogNoPingingReason(trigger_type, reason, reused_password_account_type);

      if (reason == RequestOutcome::PASSWORD_ALERT_MODE) {
        LoginReputationClientRequest::Frame temp_frame;
        FillReferrerChain(main_frame_url, SessionID::InvalidValue(),
                          &temp_frame);
        MaybeReportPasswordReuseDetected(
            main_frame_url, username, password_type, /*is_phishing_url=*/false,
            can_show_interstitial, temp_frame.referrer_chain());
      }
      if (reused_password_account_type.is_account_syncing())
        MaybeLogPasswordReuseLookupEvent(web_contents, reason, password_type,
                                         nullptr);
    }
  }

  // StartRequest() may synchronously finish from cache and destroy
  // `web_contents` (and `this` in an off-the-record profile) while exiting
  // fullscreen.
  if (can_show_interstitial && weak_this && weak_web_contents) {
    LogPasswordAlertModeOutcome(RequestOutcome::SUCCEEDED,
                                reused_password_account_type);
    username_for_last_shown_warning_ = username;
    reused_password_account_type_for_last_shown_warning_ =
        reused_password_account_type;
    ShowInterstitial(weak_web_contents.get(), reused_password_account_type);
  }
}

void PasswordProtectionService::MaybeStartOtpPhishingRequest(
    content::WebContents* web_contents,
    const GURL& main_frame_url,
    PasswordProtectionRequest::OtpPhishingVerdictCallback callback) {
  if (!web_contents || web_contents->IsBeingDestroyed() ||
      !database_manager()->IsDatabaseReady()) {
    std::move(callback).Run(OtpPhishingVerdict::kCheckFailed);
    return;
  }
  database_manager()->CheckUrlForHighConfidenceAllowlist(
      main_frame_url,
      base::BindOnce(&PasswordProtectionService::
                         OnOtpHighConfidenceAllowlistCheckCompleted,
                     weak_ptr_factory_.GetWeakPtr(), web_contents->GetWeakPtr(),
                     main_frame_url, std::move(callback)));
}

void PasswordProtectionService::OnOtpHighConfidenceAllowlistCheckCompleted(
    base::WeakPtr<content::WebContents> web_contents,
    const GURL& main_frame_url,
    PasswordProtectionRequest::OtpPhishingVerdictCallback callback,
    bool did_match_allowlist,
    std::optional<
        SafeBrowsingDatabaseManager::HighConfidenceAllowlistCheckLoggingDetails>
        logging_details) {
  if (did_match_allowlist) {
    std::move(callback).Run(OtpPhishingVerdict::kNotPhishing);
    return;
  }
  if (!web_contents || web_contents->IsBeingDestroyed()) {
    std::move(callback).Run(OtpPhishingVerdict::kCheckFailed);
    return;
  }

  ReusedPasswordAccountType reused_password_account_type =
      GetPasswordProtectionReusedPasswordAccountType(
          PasswordType::PASSWORD_TYPE_UNKNOWN,
          /*username=*/"");

  if (!CanSendPing(
          LoginReputationClientRequest::ONE_TIME_PASSWORD_FIELD_DETECTED,
          main_frame_url, reused_password_account_type)) {
    LogNoPingingReason(
        LoginReputationClientRequest::ONE_TIME_PASSWORD_FIELD_DETECTED,
        GetPingNotSentReason(
            LoginReputationClientRequest::ONE_TIME_PASSWORD_FIELD_DETECTED,
            main_frame_url, reused_password_account_type),
        reused_password_account_type);
    // If ping is not sent, we should run the callback immediately.
    std::move(callback).Run(OtpPhishingVerdict::kNotPhishing);
    return;
  }

  // OTP detection is not tied to a specific password field.
  scoped_refptr<PasswordProtectionRequest> request(
      base::MakeRefCounted<PasswordProtectionRequestContent>(
          web_contents.get(), main_frame_url, /*password_form_action=*/GURL(),
          /*password_form_frame_url=*/GURL(),
          web_contents->GetContentsMimeType(), /*username=*/"",
          PasswordType::PASSWORD_TYPE_UNKNOWN,
          /*matching_reused_credentials=*/
          std::vector<password_manager::MatchingReusedCredential>(),
          LoginReputationClientRequest::ONE_TIME_PASSWORD_FIELD_DETECTED,
          /*password_field_exists=*/false, this, GetRequestTimeoutInMS(),
          std::move(callback)));
  StartRequestInternal(std::move(request));
}

void PasswordProtectionService::StartRequest(
    WebContents* web_contents,
    const GURL& main_frame_url,
    const GURL& password_form_action,
    const GURL& password_form_frame_url,
    const std::string& username,
    PasswordType password_type,
    const std::vector<password_manager::MatchingReusedCredential>&
        matching_reused_credentials,
    LoginReputationClientRequest::TriggerType trigger_type,
    bool password_field_exists,
    std::optional<PasswordProtectionRequest::OtpPhishingVerdictCallback>
        otp_phishing_verdict_callback) {
  scoped_refptr<PasswordProtectionRequest> request(
      base::MakeRefCounted<PasswordProtectionRequestContent>(
          web_contents, main_frame_url, password_form_action,
          password_form_frame_url, web_contents->GetContentsMimeType(),
          username, password_type, matching_reused_credentials, trigger_type,
          password_field_exists, this, GetRequestTimeoutInMS(),
          std::move(otp_phishing_verdict_callback)));
  StartRequestInternal(std::move(request));
}

void PasswordProtectionService::StartRequestForTesting(
    WebContents* web_contents,
    const GURL& main_frame_url,
    const GURL& password_form_action,
    const GURL& password_form_frame_url,
    const std::string& username,
    PasswordType password_type,
    const std::vector<password_manager::MatchingReusedCredential>&
        matching_reused_credentials,
    LoginReputationClientRequest::TriggerType trigger_type,
    bool password_field_exists,
    std::optional<PasswordProtectionRequest::OtpPhishingVerdictCallback>
        otp_phishing_verdict_callback) {
  scoped_refptr<PasswordProtectionRequest> request =
      PasswordProtectionRequestContent::CreateForTesting(
          web_contents, main_frame_url, password_form_action,
          password_form_frame_url, web_contents->GetContentsMimeType(),
          username, password_type, matching_reused_credentials, trigger_type,
          password_field_exists, this, GetRequestTimeoutInMS(),
          std::move(otp_phishing_verdict_callback));

  StartRequestInternal(std::move(request));
}

void PasswordProtectionService::StartRequestInternal(
    scoped_refptr<PasswordProtectionRequest> request) {
  DCHECK(content::BrowserThread::CurrentlyOn(content::BrowserThread::UI));
  pending_requests_.insert(request);
  request->Start();
}

std::unique_ptr<PasswordProtectionCommitDeferringCondition>
PasswordProtectionService::MaybeCreateCommitDeferringCondition(
    content::NavigationHandle& navigation_handle) {
  // Don't defer navigations that the user started themselves. This won't
  // matter if the dialog is showing, since it's modal, but if a password reuse
  // ping is in progress we shouldn't block the user from navigating.
  if (!navigation_handle.IsRendererInitiated())
    return nullptr;

  // The goal of the deferral is to ensure the correct URL is in the omnibox
  // while the warning modal is showing. Only the primary main frame affects
  // the omnibox.
  if (!navigation_handle.IsInPrimaryMainFrame())
    return nullptr;

  content::WebContents* web_contents = navigation_handle.GetWebContents();
  if (!web_contents) {
    return nullptr;
  }
  for (const scoped_refptr<PasswordProtectionRequest>& request :
       warning_requests_) {
    PasswordProtectionRequestContent* request_content =
        static_cast<PasswordProtectionRequestContent*>(request.get());
    if (request_content->web_contents() == web_contents) {
      return std::make_unique<PasswordProtectionCommitDeferringCondition>(
          navigation_handle, *request_content);
    }
  }

  for (const scoped_refptr<PasswordProtectionRequest>& request :
       pending_requests_) {
    PasswordProtectionRequestContent* request_content =
        static_cast<PasswordProtectionRequestContent*>(request.get());
    if (request_content->web_contents() == web_contents &&
        request->trigger_type() ==
            safe_browsing::LoginReputationClientRequest::PASSWORD_REUSE_EVENT &&
        IsSupportedPasswordTypeForModalWarning(
            GetPasswordProtectionReusedPasswordAccountType(
                request->password_type(), username_for_last_shown_warning()))) {
      return std::make_unique<PasswordProtectionCommitDeferringCondition>(
          navigation_handle, *request_content);
    }
  }
  return nullptr;
}

void PasswordProtectionService::RemoveWarningRequestsByWebContents(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return;
  }
  std::vector<scoped_refptr<PasswordProtectionRequestContent>>
      requests_to_resume;
  for (auto it = warning_requests_.begin(); it != warning_requests_.end();) {
    PasswordProtectionRequestContent* request_content =
        static_cast<PasswordProtectionRequestContent*>(it->get());
    if (request_content->web_contents() == web_contents) {
      request_content->set_is_modal_warning_showing(false);
      requests_to_resume.emplace_back(request_content);
      it = warning_requests_.erase(it);
    } else {
      ++it;
    }
  }
  for (const auto& request_content : requests_to_resume) {
    request_content->ResumeDeferredNavigations();
  }
}

bool PasswordProtectionService::IsModalWarningShowingInWebContents(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return false;
  }
  for (const auto& request : warning_requests_) {
    PasswordProtectionRequestContent* request_content =
        static_cast<PasswordProtectionRequestContent*>(request.get());
    if (request_content->web_contents() == web_contents)
      return true;
  }
  return false;
}

void PasswordProtectionService::ResumeDeferredNavigationsIfNeeded(
    PasswordProtectionRequest* request) {
  if (request->is_modal_warning_showing())
    return;

  PasswordProtectionRequestContent* request_content =
      static_cast<PasswordProtectionRequestContent*>(request);
  request_content->ResumeDeferredNavigations();
}

void PasswordProtectionService::MaybeTriggerClientSideDetectionScan(
    content::WebContents* web_contents) {}

}  // namespace safe_browsing
