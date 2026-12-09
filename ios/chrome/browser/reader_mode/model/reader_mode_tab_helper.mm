// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/reader_mode/model/reader_mode_tab_helper.h"

#import "base/command_line.h"
#import "base/functional/callback_helpers.h"
#import "base/ios/block_types.h"
#import "base/strings/sys_string_conversions.h"
#import "base/time/time.h"
#import "components/infobars/core/infobar.h"
#import "components/infobars/core/infobar_manager.h"
#import "components/language/core/browser/language_model_manager.h"
#import "components/language/ios/browser/ios_language_detection_tab_helper.h"
#import "components/translate/core/browser/translate_download_manager.h"
#import "components/translate/core/browser/translate_infobar_delegate.h"
#import "components/translate/core/browser/translate_manager.h"
#import "components/translate/core/browser/translate_prefs.h"
#import "components/web_distiller/core/eligibility/reader_mode_eligibility.h"
#import "ios/chrome/browser/flags/chrome_switches.h"
#import "ios/chrome/browser/infobars/model/infobar_ios.h"
#import "ios/chrome/browser/infobars/model/infobar_manager_impl.h"
#import "ios/chrome/browser/infobars/model/overlays/infobar_overlay_request_inserter.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/language/model/language_model_manager_factory.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_content_tab_helper.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_distiller_page.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_distiller_viewer.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_infobar_delegate.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_metrics_helper.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_scroll_anchor_java_script_feature.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/reader_mode_commands.h"
#import "ios/chrome/browser/snapshots/model/snapshot_source_tab_helper.h"
#import "ios/chrome/browser/snapshots/model/snapshot_tab_helper.h"
#import "ios/chrome/browser/translate/model/chrome_ios_translate_client.h"
#import "ios/chrome/browser/web/model/web_view_proxy/web_view_proxy_tab_helper.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "net/base/apple/url_conversions.h"
#import "net/http/http_request_headers.h"

namespace {

base::TimeDelta ReaderModeDistillationTimeout() {
  return base::CommandLine::ForCurrentProcess()->HasSwitch(
             switches::kForceReaderModeDistillationTimeout)
             ? base::Seconds(0)
             : kReaderModeDistillationTimeout;
}

bool IsTranslateEnabled(ChromeIOSTranslateClient* translate_client) {
  return translate_client && translate_client->GetTranslateManager()
                                 ->GetLanguageState()
                                 ->IsPageTranslated();
}

// Returns the source language setting for the page in scope for
// `translate_client`.
std::string GetSourceLanguageCode(ChromeIOSTranslateClient* translate_client) {
  return translate::TranslateDownloadManager::GetLanguageCode(
      translate_client->GetTranslateManager()
          ->GetLanguageState()
          ->source_language());
}

// Returns the target language setting for `translate_client`.
std::string GetTargetLanguageCode(ChromeIOSTranslateClient* translate_client,
                                  web::WebState* web_state) {
  std::unique_ptr<translate::TranslatePrefs> translate_prefs =
      translate_client->GetTranslatePrefs();
  language::LanguageModel* language_model =
      LanguageModelManagerFactory::GetForProfile(
          ProfileIOS::FromBrowserState(web_state->GetBrowserState()))
          ->GetPrimaryModel();
  return translate_client->GetTranslateManager()->GetTargetLanguageForDisplay(
      translate_prefs.get(), language_model);
}

// Removes the translate infobar from the list of tracked infobars to ensure
// that this is not reused when closing Reading Mode web state.
void RemoveTranslateInfobarIfExists(web::WebState* web_state) {
  infobars::InfoBarManager* infobar_manager =
      InfoBarManagerImpl::FromWebState(web_state);
  if (!infobar_manager) {
    return;
  }

  infobars::InfoBar* old_infobar = NULL;
  translate::TranslateInfoBarDelegate* old_delegate = NULL;
  for (infobars::InfoBar* infobar : infobar_manager->infobars()) {
    old_infobar = infobar;
    old_delegate = old_infobar->delegate()->AsTranslateInfoBarDelegate();
    if (old_delegate) {
      break;
    }
  }
  if (old_delegate) {
    infobar_manager->RemoveInfoBar(old_infobar);
  }
  InfobarOverlayRequestInserter::FromWebState(web_state)
      ->SuppressNextInfobarOfType(InfobarType::kInfobarTypeTranslate);
  // Ensure that the translate badge is present if the original page is
  // translatable.
  language::IOSLanguageDetectionTabHelper::FromWebState(web_state)
      ->StartLanguageDetection();
}

// Returns true if there was an automated translation.
bool IsAutomaticTranslationType(translate::TranslationType type) {
  return type == translate::TranslationType::kAutomaticTranslationByHref ||
         type == translate::TranslationType::kAutomaticTranslationByLink ||
         type == translate::TranslationType::kAutomaticTranslationByPref ||
         type == translate::TranslationType::
                     kAutomaticTranslationToPredefinedTarget ||
         type == translate::TranslationType::kForcedTranslationByCommandline;
}

// Returns the state of the translation for the specified client.
ReaderModeTranslationState GenerateTranslationState(
    ChromeIOSTranslateClient* translate_client,
    web::WebState* web_state) {
  ReaderModeTranslationState translation_state;
  translation_state.is_page_translated = IsTranslateEnabled(translate_client);
  if (translation_state.is_page_translated) {
    translation_state.source_code = GetSourceLanguageCode(translate_client);
    translation_state.target_code =
        GetTargetLanguageCode(translate_client, web_state);
    translation_state.is_automated_translation =
        IsAutomaticTranslationType(translate_client->GetTranslateManager()
                                       ->GetLanguageState()
                                       ->translation_type());
  }
  return translation_state;
}

}  // namespace

ReaderModeTabHelper::ReaderModeTabHelper(web::WebState* web_state,
                                         DistillerService* distiller_service)
    : web_state_(web_state),
      distiller_service_(distiller_service),
      metrics_helper_(web_state, distiller_service->GetDistilledPagePrefs()),
      eligibility_decider_(web_state, &metrics_helper_) {
  CHECK(web_state_);
  web_state_observation_.Observe(web_state_);
}

ReaderModeTabHelper::~ReaderModeTabHelper() {
  DeactivateReader(
      ReaderModeDeactivationReason::kHostTabDestructionDeactivated);
  for (auto& observer : observers_) {
    observer.ReaderModeTabHelperDestroyed(this, reader_mode_web_state_.get());
  }
}

void ReaderModeTabHelper::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void ReaderModeTabHelper::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

bool ReaderModeTabHelper::IsActive() const {
  return active_;
}

void ReaderModeTabHelper::ActivateReader(ReaderModeAccessPoint access_point) {
  if (active_) {
    return;
  }
  // It is not expected to activate reader mode for a page that is not
  // eligible.
  if (!CurrentPageIsEligibleForReaderMode()) {
    RecordDistillationFailure();
    return;
  }
  active_ = true;
  ++activation_generation_;

  // If Reader mode is being activated, lazily create the secondary WebState
  // where the content will be rendered and start distillation.
  CreateReaderModeContent(access_point);
}

void ReaderModeTabHelper::DeactivateReader(
    ReaderModeDeactivationReason reason) {
  if (!active_) {
    return;
  }
  active_ = false;
  // If Reader mode is being deactivated, keep the secondary WebState but make
  // the content unavailable and ensure the Reader mode UI is dismissed.
  DestroyReaderModeContent(reason);
}

web::WebState* ReaderModeTabHelper::GetReaderModeWebState() {
  if (!reader_mode_web_state_content_loaded_) {
    return nullptr;
  }
  return reader_mode_web_state_.get();
}

web::WebState* ReaderModeTabHelper::GetReaderModeWebStateForPurge(
    base::PassKey<ReaderModeBrowserAgent>) {
  return reader_mode_web_state_.get();
}

bool ReaderModeTabHelper::CurrentPageIsEligibleForReaderMode() const {
  return eligibility_decider_.CurrentPageIsEligibleForReaderMode();
}

bool ReaderModeTabHelper::CurrentPageIsDistillable() const {
  return eligibility_decider_.CurrentPageIsDistillable();
}

bool ReaderModeTabHelper::CurrentPageDistillationAlreadyFailed() const {
  return distillation_already_failed_;
}

void ReaderModeTabHelper::RecordDistillationFailure() {
  distillation_already_failed_ = true;
  for (auto& observer : observers_) {
    observer.ReaderModeDistillationFailed(this);
  }
}

void ReaderModeTabHelper::FetchLastCommittedUrlDistillabilityResult(
    base::OnceCallback<void(std::optional<bool>)> callback) {
  eligibility_decider_.FetchLastCommittedUrlDistillabilityResult(
      std::move(callback));
}

void ReaderModeTabHelper::SetReaderModeHandler(
    id<ReaderModeCommands> reader_mode_handler) {
  reader_mode_handler_ = reader_mode_handler;
}

id<ReaderModeCommands> ReaderModeTabHelper::GetReaderModeHandler() const {
  return reader_mode_handler_;
}

void ReaderModeTabHelper::PageLoaded(
    web::WebState* web_state,
    web::PageLoadCompletionStatus load_completion_status) {
  CHECK_EQ(web_state, web_state_);
  if (load_completion_status == web::PageLoadCompletionStatus::SUCCESS) {
    eligibility_decider_.StartDecision(web_state_->GetLastCommittedURL());
    distillation_already_failed_ = false;
  }
}

void ReaderModeTabHelper::DidFinishNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  // PageLoaded may not be called for fragment navigations or
  // pushState/replaceState. Do not reset eligibility state pre-emptively.
  // Also ignore uncommitted navigations since the active document did not
  // change.
  if (!navigation_context->HasCommitted() ||
      navigation_context->IsSameDocument()) {
    return;
  }

  eligibility_decider_.ResetDecision(navigation_context->GetUrl());
  DeactivateReader(ReaderModeDeactivationReason::kNavigationDeactivated);
  distillation_already_failed_ = false;
  eligibility_decider_.SetLastCommittedUrl(web_state->GetLastCommittedURL());
}

void ReaderModeTabHelper::WebStateDestroyed(web::WebState* web_state) {
  CHECK_EQ(web_state_, web_state);
  DeactivateReader(
      ReaderModeDeactivationReason::kHostTabDestructionDeactivated);
  web_state_observation_.Reset();
  web_state_ = nullptr;
}

void ReaderModeTabHelper::ReaderModeContentDidLoadData(
    ReaderModeContentTabHelper* reader_mode_content_tab_helper) {
  if (!active_ || !web_state_ || web_state_->IsBeingDestroyed()) {
    return;
  }
  CHECK(reader_mode_web_state_);
  CHECK_EQ(
      reader_mode_content_tab_helper,
      ReaderModeContentTabHelper::FromWebState(reader_mode_web_state_.get()));
  if (!pending_content_load_) {
    return;
  }
  const GURL& loaded_url = reader_mode_web_state_->GetLastCommittedURL();
  const GURL& host_url = web_state_->GetLastCommittedURL();
  if (!loaded_url.is_valid() || !host_url.is_valid() ||
      !loaded_url.EqualsIgnoringRef(host_url)) {
    // The host URL changed (e.g. via a same-document navigation) while content
    // was loading; deactivate rather than leaving `active_` stuck true or
    // presenting mismatched content.
    DeactivateReader(ReaderModeDeactivationReason::kNavigationDeactivated);
    return;
  }

  pending_content_load_ = false;

  // The blur overlay will be removed on Reading Mode animation completion,
  // remove the precautionary timeout.
  reader_mode_blur_timer_.Stop();
  metrics_helper_.RecordDataLoadCompleted();

  // Create the Reader Mode infobar.
  infobars::InfoBarManager* info_bar_manager =
      InfoBarManagerImpl::FromWebState(web_state_);
  if (info_bar_manager) {
    std::unique_ptr<ReaderModeInfobarDelegate> delegate =
        std::make_unique<ReaderModeInfobarDelegate>();
    auto reader_mode_infobar = std::make_unique<InfoBarIOS>(
        InfobarType::kInfobarTypeReaderMode, std::move(delegate),
        /* skip_banner= */ true);
    reader_mode_infobar->set_accepted(true);
    info_bar_manager->AddInfoBar(std::move(reader_mode_infobar));
  }

  reader_mode_web_state_content_loaded_ = true;
  for (auto& observer : observers_) {
    observer.ReaderModeWebStateDidLoadContent(this,
                                              reader_mode_web_state_.get());
  }

  // Ensure that any infobars created outside Reading Mode state are removed
  // prior to creating new ones attached to the Reader mode web page.
  RemoveTranslateInfobarIfExists(web_state_.get());

  // Apply translation to the page if it was applied on the original page.
  InfobarOverlayRequestInserter* infobar_overlay_request_inserter =
      InfobarOverlayRequestInserter::FromWebState(web_state_.get());
  if (infobar_overlay_request_inserter) {
    infobar_overlay_request_inserter->SuppressNextInfobarOfType(
        InfobarType::kInfobarTypeTranslate);
  }

  if (source_translation_state_.is_page_translated) {
    reader_mode_content_tab_helper->ActivateTranslateOnPage(
        source_translation_state_.source_code,
        source_translation_state_.target_code);
  } else {
    language::IOSLanguageDetectionTabHelper::FromWebState(
        reader_mode_web_state_.get())
        ->StartLanguageDetection();
  }

  WebViewProxyTabHelper* tab_helper =
      WebViewProxyTabHelper::FromWebState(web_state_);
  if (tab_helper) {
    id<CRWWebViewProxy> reader_mode_web_view_proxy =
        reader_mode_web_state_->GetWebViewProxy();
    // Ensure the web view ignores the obscured insets, as the Reader mode web
    // view is instead constrained to the content area.
    reader_mode_web_view_proxy.ignoreObscuredInsets = YES;
    tab_helper->SetOverridingWebViewProxy(reader_mode_web_view_proxy);
  }
  metrics_helper_.RecordReaderShown();

  SnapshotSourceTabHelper::FromWebState(web_state_)
      ->SetOverridingSourceWebState(reader_mode_web_state_.get());
  // Generic snapshot image generation on side-swipe has a long tail latency.
  // Force update the snapshot storage to ensure that the latest snapshot is
  // presented before a transition.
  SnapshotTabHelper* snapshot_tab_helper =
      SnapshotTabHelper::FromWebState(web_state_);
  if (snapshot_tab_helper) {
    snapshot_tab_helper->UpdateSnapshotWithCallback(nil);
  }

  // If a scroll anchor was found in the original page, scroll to it.
  if (!scroll_anchor_script_.empty() && distiller_viewer_) {
    distiller_viewer_->SendJavaScript(scroll_anchor_script_);
  }
}

void ReaderModeTabHelper::ReaderModeContentDidFailLoad(
    ReaderModeContentTabHelper* reader_mode_content_tab_helper) {
  if (!active_ || !web_state_ || web_state_->IsBeingDestroyed()) {
    return;
  }
  CHECK(reader_mode_web_state_);
  CHECK_EQ(
      reader_mode_content_tab_helper,
      ReaderModeContentTabHelper::FromWebState(reader_mode_web_state_.get()));
  if (!pending_content_load_) {
    return;
  }

  pending_content_load_ = false;
  RecordDistillationFailure();
  DeactivateReader(
      ReaderModeDeactivationReason::kDistillationFailureDeactivated);
}

void ReaderModeTabHelper::ReaderModeContentDidCancelRequest(
    ReaderModeContentTabHelper* reader_mode_content_tab_helper,
    NSURLRequest* request,
    web::WebStatePolicyDecider::RequestInfo request_info) {
  if (!active_ || !web_state_->IsVisible() || !request_info.is_user_initiated) {
    return;
  }
  // When the Reader mode content cancels a request to navigate, load the
  // requested URL in the host WebState instead.
  web::NavigationManager::WebLoadParams params(net::GURLWithNSURL(request.URL));
  NSString* referrer_value =
      [request valueForHTTPHeaderField:base::SysUTF8ToNSString(
                                           net::HttpRequestHeaders::kReferer)];
  if (referrer_value) {
    NSURL* referrer_url = [NSURL URLWithString:referrer_value];
    params.referrer.url = net::GURLWithNSURL(referrer_url);
    params.referrer.policy = web::ReferrerPolicyStrictOriginWhenCrossOrigin;
  }
  params.transition_type = request_info.transition_type;
  params.is_renderer_initiated = true;
  web_state_->GetNavigationManager()->LoadURLWithParams(params);
}

base::WeakPtr<ReaderModeTabHelper> ReaderModeTabHelper::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void ReaderModeTabHelper::HandleReaderModeHeuristicResult(
    web_distiller::ReaderModeEligibility result) {
  eligibility_decider_.HandleReaderModeHeuristicResult(result);
}

void ReaderModeTabHelper::SetScrollAnchorScript(std::string script) {
  scroll_anchor_script_ = std::move(script);
}

void ReaderModeTabHelper::PageDistillationCompleted(
    ReaderModeAccessPoint access_point,
    uint64_t activation_generation,
    const GURL& page_url,
    const std::string& html,
    const std::string& title,
    const std::string& csp_nonce) {
  if (!active_ || activation_generation != activation_generation_) {
    return;
  }

  // Cancel the distillation timeout request if page distillation completes.
  reader_mode_distillation_timer_.Stop();

  // If ExecuteJavaScript completion is run after WebState is destroyed, do
  // not continue metrics collection.
  if (!web_state_ || web_state_->IsBeingDestroyed()) {
    return;
  }

  if (!page_url.is_valid() ||
      !page_url.EqualsIgnoringRef(web_state_->GetLastCommittedURL())) {
    DeactivateReader(ReaderModeDeactivationReason::kNavigationDeactivated);
    return;
  }

  bool is_distillable_page = !html.empty();
  metrics_helper_.RecordReaderDistillerCompleted(
      access_point, is_distillable_page
                        ? ReaderModeDistillerResult::kPageIsDistillable
                        : ReaderModeDistillerResult::kPageIsNotDistillable);

  if (is_distillable_page) {
    // Load the Reader mode content in the Reader mode content WebState.
    NSData* content_data = [NSData dataWithBytes:html.data()
                                          length:html.length()];
    metrics_helper_.RecordDataLoadTriggered();
    pending_content_load_ = true;
    ReaderModeContentTabHelper::FromWebState(reader_mode_web_state_.get())
        ->LoadContent(page_url, content_data);
  } else {
    RecordDistillationFailure();
    // If the page could not be distilled, deactivate Reader mode in this tab.
    DeactivateReader(
        ReaderModeDeactivationReason::kDistillationFailureDeactivated);
  }
}

void ReaderModeTabHelper::CreateReaderModeContent(
    ReaderModeAccessPoint access_point) {
  bool is_incognito = web_state_->GetBrowserState()->IsOffTheRecord();
  metrics_helper_.RecordReaderDistillerTriggered(access_point, is_incognito);

  if (!reader_mode_web_state_) {
    web::WebState::CreateParams create_params = web::WebState::CreateParams(
        ProfileIOS::FromBrowserState(web_state_->GetBrowserState()));
    reader_mode_web_state_ = web::WebState::Create(create_params);
    reader_mode_web_state_->SetWebUsageEnabled(true);
    ReaderModeContentTabHelper::CreateForWebState(reader_mode_web_state_.get());
    ReaderModeContentTabHelper* content_tab_helper =
        ReaderModeContentTabHelper::FromWebState(reader_mode_web_state_.get());
    content_tab_helper->SetDelegate(this);
    content_tab_helper->AttachSupportedTabHelpers(web_state_.get());
  }

  // Prepare the scroll anchor before any translation changes are reverted so
  // that the anchor element and progress match the layout currently visible to
  // the user.
  web::WebFramesManager* web_frames_manager =
      ReaderModeScrollAnchorJavaScriptFeature::GetInstance()
          ->GetWebFramesManager(web_state_);
  if (web_frames_manager) {
    web::WebFrame* main_frame = web_frames_manager->GetMainWebFrame();
    if (main_frame) {
      ReaderModeScrollAnchorJavaScriptFeature::GetInstance()
          ->PrepareScrollAnchor(main_frame);
    }
  }

  // Apply a blurring effect to the original web page as part of the translation
  // settings experiment.
  if (reader_mode_handler_) {
    [reader_mode_handler_ showReaderModeBlurOverlay:
                              base::CallbackToBlock(base::BindOnce(
                                  &ReaderModeTabHelper::CompleteDistillation,
                                  weak_ptr_factory_.GetWeakPtr(), access_point,
                                  activation_generation_))];
    // If Reading Mode distillation has not completed by the expected timeout,
    // remove the blur overlay to avoid blocking the app UI.
    reader_mode_blur_timer_.Start(
        FROM_HERE, ReaderModeDistillationTimeout(),
        base::BindOnce(&ReaderModeTabHelper::HideBlurOverlay,
                       weak_ptr_factory_.GetWeakPtr()));
  } else {
    CompleteDistillation(access_point, activation_generation_);
  }
}

void ReaderModeTabHelper::DestroyReaderModeContent(
    ReaderModeDeactivationReason reason) {
  ++activation_generation_;
  pending_content_load_ = false;
  metrics_helper_.Flush(reason);

  WebViewProxyTabHelper* tab_helper =
      WebViewProxyTabHelper::FromWebState(web_state_);
  if (tab_helper) {
    tab_helper->SetOverridingWebViewProxy(nil);
  }
  for (auto& observer : observers_) {
    observer.ReaderModeWebStateWillBecomeUnavailable(
        this, reader_mode_web_state_.get(), reason);
  }
  reader_mode_web_state_content_loaded_ = false;

  // Cancel any ongoing distillation task and content load.
  reader_mode_distillation_timer_.Stop();
  distiller_viewer_.reset();
  CHECK(reader_mode_web_state_);
  ReaderModeContentTabHelper::FromWebState(reader_mode_web_state_.get())
      ->CancelLoad();

  // Remove blur effect on the web page if available.
  reader_mode_blur_timer_.Stop();
  [reader_mode_handler_ hideReaderModeBlurOverlay];

  // Remove the Reader Mode infobar if it exists.
  infobars::InfoBarManager* infobar_manager =
      InfoBarManagerImpl::FromWebState(web_state_);
  if (infobar_manager) {
    for (infobars::InfoBar* infobar : infobar_manager->infobars()) {
      if (infobar->delegate()->GetIdentifier() ==
          infobars::InfoBarDelegate::READER_MODE_INFOBAR_DELEGATE_IOS) {
        infobar_manager->RemoveInfoBar(infobar);
        break;
      }
    }
  }

  // Ensure that any infobars created in Reading Mode state are removed prior
  // to creating new ones attached to the original web page.
  RemoveTranslateInfobarIfExists(web_state_.get());

  switch (reason) {
    case ReaderModeDeactivationReason::kNavigationDeactivated: {
      // Do not apply Reading Mode translation to user navigations. In the case
      // where the navigation URL is the same as the Reading Mode URL this will
      // reset the translation to the default state.
      break;
    }
    case ReaderModeDeactivationReason::kUserDeactivated: {
      // Display translation badge if a translation was applied before or
      // during Reading Mode activation.
      ChromeIOSTranslateClient* translate_client =
          ChromeIOSTranslateClient::FromWebState(web_state_.get());
      ApplyLanguageSettingsFromClient(translate_client);
      break;
    }
    case ReaderModeDeactivationReason::kDistillationFailureDeactivated: {
      // Keep the settings the same as the original page.
      ApplyLanguageSettingsFromSource();
      break;
    }
    case ReaderModeDeactivationReason::kHostTabDestructionDeactivated: {
      break;
    }
  }
  ChromeIOSTranslateClient* content_translate_client =
      ChromeIOSTranslateClient::FromWebState(reader_mode_web_state_.get());
  metrics_helper_.RecordTranslationState(
      source_translation_state_,
      GenerateTranslationState(content_translate_client,
                               reader_mode_web_state_.get()));
  source_translation_state_ = {};

  SnapshotSourceTabHelper::FromWebState(web_state_)
      ->SetOverridingSourceWebState(nullptr);
  // Update the snapshot with the original web page.
  SnapshotTabHelper* snapshot_tab_helper =
      SnapshotTabHelper::FromWebState(web_state_);
  if (snapshot_tab_helper) {
    snapshot_tab_helper->UpdateSnapshotWithCallback(nil);
  }
}

void ReaderModeTabHelper::CancelDistillation() {
  metrics_helper_.RecordReaderDistillerTimedOut();
  RecordDistillationFailure();
  DeactivateReader(
      ReaderModeDeactivationReason::kDistillationFailureDeactivated);
}

void ReaderModeTabHelper::ApplyLanguageSettingsFromClient(
    ChromeIOSTranslateClient* translate_client) {
  ChromeIOSTranslateClient* content_translate_client =
      ChromeIOSTranslateClient::FromWebState(reader_mode_web_state_.get());
  if (IsTranslateEnabled(content_translate_client)) {
    // Suppresses the translate infobar that would be displayed following the
    // translation of the page.
    InfobarOverlayRequestInserter::FromWebState(web_state_.get())
        ->SuppressNextInfobarOfType(InfobarType::kInfobarTypeTranslate);

    // Ensure the language settings are updated with the latest version from
    // Reading Mode.
    const std::string source_code =
        GetSourceLanguageCode(content_translate_client);
    const std::string target_code = GetTargetLanguageCode(
        content_translate_client, reader_mode_web_state_.get());

    translate::TranslateManager* translate_manager =
        translate_client->GetTranslateManager();
    translate_manager->ShowTranslateUI(source_code, target_code,
                                       /*auto_translate=*/true,
                                       /*triggered_from_menu=*/true);
  }
}

void ReaderModeTabHelper::ApplyLanguageSettingsFromSource() {
  ChromeIOSTranslateClient* translate_client =
      ChromeIOSTranslateClient::FromWebState(web_state_.get());
  if (source_translation_state_.is_page_translated) {
    // Suppresses the translate infobar that would be displayed following the
    // translation of the page.
    InfobarOverlayRequestInserter::FromWebState(web_state_.get())
        ->SuppressNextInfobarOfType(InfobarType::kInfobarTypeTranslate);

    translate::TranslateManager* translate_manager =
        translate_client->GetTranslateManager();
    translate_manager->ShowTranslateUI(source_translation_state_.source_code,
                                       source_translation_state_.target_code,
                                       /*auto_translate=*/true,
                                       /*triggered_from_menu=*/true);
  }
}

void ReaderModeTabHelper::HideBlurOverlay() {
  [reader_mode_handler_ hideReaderModeBlurOverlay];
}

void ReaderModeTabHelper::CompleteDistillation(
    ReaderModeAccessPoint access_point,
    uint64_t activation_generation) {
  if (!active_ || !web_state_ || web_state_->IsBeingDestroyed() ||
      activation_generation != activation_generation_) {
    return;
  }

  ChromeIOSTranslateClient* translate_client =
      ChromeIOSTranslateClient::FromWebState(web_state_.get());
  source_translation_state_ =
      GenerateTranslationState(translate_client, web_state_.get());
  if (source_translation_state_.is_page_translated) {
    translate_client->GetTranslateManager()->RevertTranslation();
  }

  // Find the scroll anchor after any translation changes have been reverted so
  // that the anchor text matches the distilled content.
  web::WebFramesManager* web_frames_manager =
      ReaderModeScrollAnchorJavaScriptFeature::GetInstance()
          ->GetWebFramesManager(web_state_);
  if (web_frames_manager) {
    web::WebFrame* main_frame = web_frames_manager->GetMainWebFrame();
    if (main_frame) {
      ReaderModeScrollAnchorJavaScriptFeature::GetInstance()->FindScrollAnchor(
          main_frame);
    }
  }

  std::unique_ptr<ReaderModeDistillerPage> distiller_page =
      std::make_unique<ReaderModeDistillerPage>(web_state_);
  distiller_viewer_ = std::make_unique<ReaderModeDistillerViewer>(
      reader_mode_web_state_.get(), distiller_service_,
      std::move(distiller_page), web_state_->GetLastCommittedURL(),
      base::BindOnce(&ReaderModeTabHelper::PageDistillationCompleted,
                     weak_ptr_factory_.GetWeakPtr(), access_point,
                     activation_generation));

  reader_mode_distillation_timer_.Start(
      FROM_HERE, ReaderModeDistillationTimeout(),
      base::BindOnce(&ReaderModeTabHelper::CancelDistillation,
                     weak_ptr_factory_.GetWeakPtr()));
}
