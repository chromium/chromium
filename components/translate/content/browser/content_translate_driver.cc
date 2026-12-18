// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/translate/content/browser/content_translate_driver.h"

#include "pdf/buildflags.h"
#if BUILDFLAG(ENABLE_PDF)
#include "components/translate/content/browser/pdf_translation_coordinator.h"
#endif

#include <memory>
#include <string>
#include <utility>

#include "base/barrier_callback.h"
#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/i18n/tag_converters.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/notreached.h"
#include "base/observer_list.h"
#include "base/strings/utf_string_conversions.h"
#include "base/supports_user_data.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/google/core/common/google_util.h"
#include "components/language/core/browser/url_language_histogram.h"
#include "components/translate/content/browser/content_record_page_language.h"
#include "components/translate/core/browser/language_state.h"
#include "components/translate/core/browser/translate_client.h"
#include "components/translate/core/browser/translate_download_manager.h"
#include "components/translate/core/browser/translate_manager.h"
#include "components/translate/core/browser/translate_metrics_logger.h"
#include "components/translate/core/browser/translate_prefs.h"
#include "components/translate/core/common/translate_constants.h"
#include "components/translate/core/common/translate_features.h"
#include "components/translate/core/common/translate_metrics.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_details.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "content/public/common/url_constants.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "ui/accessibility/accessibility_features.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace translate {

BASE_FEATURE(kTranslateValidateRegisterPageFrame,
             base::FEATURE_ENABLED_BY_DEFAULT);

using ::base::i18n::GetKnownLanguageTag;
using ::base::i18n::GetLanguageTagFromString;
using ::base::i18n::LanguageTag;

namespace {

// The maximum number of attempts we'll do to see if the page has finished
// loading before giving up the translation
const int kMaxTranslateLoadCheckAttempts = 20;

bool IsReadingModeSidePanel(const GURL& url) {
  return url.SchemeIs(content::kChromeUIUntrustedScheme) &&
         url.host() == kReadingModeSidePanelHost;
}

#if !BUILDFLAG(IS_ANDROID)
bool IsReadingModeSidePanelOrigin(const url::Origin& origin) {
  return origin.scheme() == content::kChromeUIUntrustedScheme &&
         origin.host() == kReadingModeSidePanelHost;
}
#endif

bool IsValidRegisterPageSender(content::WebContents* driver_web_contents,
                               content::RenderFrameHost* sender_rfh,
                               const GURL& reported_url) {
  if (!driver_web_contents || !sender_rfh || !sender_rfh->IsActive() ||
      !sender_rfh->IsInPrimaryMainFrame()) {
    return false;
  }

  if (sender_rfh == driver_web_contents->GetPrimaryMainFrame()) {
    return !IsReadingModeSidePanel(reported_url);
  }

#if !BUILDFLAG(IS_ANDROID)
  // On desktop, Reading Mode's WebUI runs in a separate WebContents whose
  // ContentTranslateDriver receiver is bound onto the host tab's driver.
  return !sender_rfh->IsErrorDocument() &&
         IsReadingModeSidePanelOrigin(sender_rfh->GetLastCommittedOrigin()) &&
         IsReadingModeSidePanel(reported_url);
#else
  return false;
#endif
}

class ContentTranslateDriverUserData : public base::SupportsUserData::Data {
 public:
  explicit ContentTranslateDriverUserData(base::WeakPtr<ContentTranslateDriver> driver) : driver_(driver) {}
  ContentTranslateDriver* driver() const { return driver_.get(); }
 private:
  const base::WeakPtr<ContentTranslateDriver> driver_;
};

const void* const kContentTranslateDriverUserDataKey = &kContentTranslateDriverUserDataKey;

}  // namespace

// static
ContentTranslateDriver* ContentTranslateDriver::FromWebContents(content::WebContents* web_contents) {
  if (!web_contents)
    return nullptr;
  auto* data = static_cast<ContentTranslateDriverUserData*>(
      web_contents->GetUserData(kContentTranslateDriverUserDataKey));
  return data ? data->driver() : nullptr;
}

ContentTranslateDriver::ContentTranslateDriver(
    content::WebContents& web_contents,
    language::UrlLanguageHistogram* url_language_histogram)
    : content::WebContentsObserver(&web_contents),
      translate_manager_(nullptr),
      is_otr_context_(web_contents.GetBrowserContext()->IsOffTheRecord()),
      max_reload_check_attempts_(kMaxTranslateLoadCheckAttempts),
      last_registered_page_id_(ukm::kInvalidSourceId),
      active_page_seq_no_(0),
      next_page_seq_no_(0),
      language_histogram_(url_language_histogram) {
  web_contents.SetUserData(
      kContentTranslateDriverUserDataKey,
      std::make_unique<ContentTranslateDriverUserData>(
          weak_pointer_factory_.GetWeakPtr()));
}

ContentTranslateDriver::~ContentTranslateDriver() {
  // Reset `translate_manager_` first as a safeguard to ensure the raw pointer
  // is cleared before dismantling user data and observer state during
  // destruction.
  translate_manager_ = nullptr;

  if (web_contents()) {
    web_contents()->RemoveUserData(kContentTranslateDriverUserDataKey);
  }
  // Clear any remaining observers to avoid the CHECK in ObserverList's
  // destructor. This can happen if the WebContents is destroyed before
  // observers have a chance to unregister (e.g., Java-side cleanup callbacks
  // may not fire in time during WebContents destruction).
  // See https://crbug.com/474819145.
  translation_observers_.Clear();
}

void ContentTranslateDriver::AddTranslationObserver(
    TranslationObserver* observer) {
  translation_observers_.AddObserver(observer);
}

void ContentTranslateDriver::RemoveTranslationObserver(
    TranslationObserver* observer) {
  translation_observers_.RemoveObserver(observer);
}

void ContentTranslateDriver::InitiateTranslation(const std::string& page_lang,
                                                 int attempt) {
  if (translate_manager_->GetLanguageState()->translation_pending())
    return;

  // During a reload we need web content to be available before the
  // translate script is executed. Otherwise we will run the translate script on
  // an empty DOM which will fail. Therefore we wait a bit to see if the page
  // has finished.
  if (web_contents()->IsLoading() && attempt < max_reload_check_attempts_) {
    int backoff = attempt * kMaxTranslateLoadCheckAttempts;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&ContentTranslateDriver::InitiateTranslation,
                       weak_pointer_factory_.GetWeakPtr(), page_lang,
                       attempt + 1),
        base::Milliseconds(backoff));
    return;
  }

  translate_manager_->InitiateTranslation(
      translate::TranslateDownloadManager::GetLanguageCode(page_lang));
}

// TranslateDriver methods

bool ContentTranslateDriver::IsLinkNavigation() {
  return ui::PageTransitionCoreTypeIs(web_contents()
                                          ->GetController()
                                          .GetLastCommittedEntry()
                                          ->GetTransitionType(),
                                      ui::PAGE_TRANSITION_LINK);
}

void ContentTranslateDriver::PrepareToTranslatePage(
    int page_seq_no,
    std::string_view original_source_lang,
    std::string_view target_lang,
    bool triggered_from_menu) {
  if (!IsPdfTranslation()) {
    return;
  }
  // A PDF is translated in Reading Mode once it shows the PDF's content, so
  // the translation may never start or finish. Time it out from when it's
  // requested, so that the user isn't left waiting for it indefinitely.
  // Starting the timer again for a new translation restarts the timeout.
  timed_pdf_translation_ = TimedPdfTranslation{
      std::string(original_source_lang), std::string(target_lang)};
  MaybeStartPdfTranslationTimer();
}

void ContentTranslateDriver::MaybeStartPdfTranslationTimer() {
  if (!timed_pdf_translation_ ||
      web_contents()->GetVisibility() == content::Visibility::HIDDEN) {
    return;
  }
  pdf_translation_timeout_timer_.Start(
      FROM_HERE, kPdfTranslationTimeout,
      base::BindOnce(&ContentTranslateDriver::OnPdfTranslationTimeout,
                     weak_pointer_factory_.GetWeakPtr()));
}

void ContentTranslateDriver::StopPdfTranslationTimer() {
  timed_pdf_translation_.reset();
  pdf_translation_timeout_timer_.Stop();
}

void ContentTranslateDriver::OnTranslateEnabledChanged() {
  for (auto& observer : translation_observers_)
    observer.OnTranslateEnabledChanged(web_contents());
}

void ContentTranslateDriver::OnIsPageTranslatedChanged() {
  for (auto& observer : translation_observers_)
    observer.OnIsPageTranslatedChanged(web_contents());
}

std::vector<mojom::TranslateAgent*> ContentTranslateDriver::GetTranslateAgents(
    int page_seq_no) {
  std::vector<mojom::TranslateAgent*> agents;
  std::map<int, PageAgents>::const_iterator it =
      translate_agents_.find(page_seq_no);
  if (it == translate_agents_.end()) {
    return agents;  // This page has navigated away.
  }

  if (!(GetContentsMimeType() == kPdfMimeType) &&
      it->second.main_agent.is_bound()) {
    agents.push_back(it->second.main_agent.get());
  }
#if !BUILDFLAG(IS_ANDROID)
  if (it->second.side_panel_agent.is_bound() &&
      (IsPdfTranslation() ||
       (translate_manager_ && translate_manager_->translate_client() &&
        translate_manager_->translate_client()->IsReadingModeOpen() &&
        features::IsReadAnythingTranslationEnabled()))) {
    agents.push_back(it->second.side_panel_agent.get());
  }
#endif
  return agents;
}

void ContentTranslateDriver::TranslatePage(int page_seq_no,
                                           std::string_view translate_script,
                                           std::string_view source_lang,
                                           std::string_view target_lang) {
  std::vector<mojom::TranslateAgent*> agents = GetTranslateAgents(page_seq_no);
  if (agents.empty()) {
    return;
  }
  PageAgents& page_agents = translate_agents_[page_seq_no];

  // Use a BarrierCallback to aggregate results from all agents and call
  // OnAllPagesTranslated once all agents have finished translating.
  auto barrier_callback = base::BarrierCallback<TranslationResult>(
      agents.size(),
      base::BindOnce(&ContentTranslateDriver::OnAllPagesTranslated,
                     weak_pointer_factory_.GetWeakPtr()));

  for (mojom::TranslateAgent* agent : agents) {
    // The main agent may not be bound, e.g. if only Reading Mode's agent is.
    (page_agents.main_agent.is_bound() && agent == page_agents.main_agent.get()
         ? page_agents.main_agent_translated
         : page_agents.side_panel_agent_translated) = true;

    // Create a callback for each agent from the barrier callback.
    auto single_agent_callback = base::BindOnce(
        [](base::RepeatingCallback<void(TranslationResult)> barrier,
           bool cancelled, const std::string& source_lang,
           const std::string& translated_lang, TranslateErrors error_type) {
          barrier.Run(
              TranslationResult{cancelled,
                                GetLanguageTagFromString(source_lang)
                                    .value_or(GetKnownLanguageTag("und")),
                                GetLanguageTagFromString(translated_lang)
                                    .value_or(GetKnownLanguageTag("und")),
                                error_type});
        },
        barrier_callback);

    // TODO(b/527985575): Migrate TranslateFrame to use LanguageTag.
    agent->TranslateFrame(
        std::string(translate_script), std::string(source_lang),
        std::string(target_lang),
        mojo::WrapCallbackWithDefaultInvokeIfNotRun(
            std::move(single_agent_callback),
            /*cancelled=*/true, std::string(source_lang),
            std::string(target_lang), TranslateErrors::TRANSLATION_ERROR));
  }
}

void ContentTranslateDriver::RevertTranslation(int page_seq_no) {
  // Reverting also stops a translation that's in progress (see
  // TranslateManager::CancelPendingTranslation()), so it can't time out.
  StopPdfTranslationTimer();
  std::map<int, PageAgents>::iterator it = translate_agents_.find(page_seq_no);
  if (it == translate_agents_.end())
    return;  // This page has navigated away.

  // Untranslated agents lack the injected translate script (NOTREACHED).
  if (it->second.main_agent.is_bound() &&
      std::exchange(it->second.main_agent_translated, false)) {
    it->second.main_agent->RevertTranslation();
  }

  RevertSidePanelTranslationIfNeeded(it->second);
}

bool ContentTranslateDriver::IsIncognito() const {
  return is_otr_context_;
}

const std::string& ContentTranslateDriver::GetContentsMimeType() {
  return web_contents()->GetContentsMimeType();
}

const GURL& ContentTranslateDriver::GetLastCommittedURL() const {
  return last_committed_url_;
}

const GURL& ContentTranslateDriver::GetVisibleURL() {
  return web_contents()->GetVisibleURL();
}

ukm::SourceId ContentTranslateDriver::GetUkmSourceId() {
  return web_contents()->GetPrimaryMainFrame()->GetPageUkmSourceId();
}

bool ContentTranslateDriver::HasCurrentPage() const {
  // TODO(crbug.com/40432764): This method previously checked for the existence
  // of GetLastCommittedEntry(), which always exists now. Check if this is true
  // for other implementations and consider removing this method.
  return true;
}

void ContentTranslateDriver::InitiateTranslationIfReload(
    content::NavigationHandle* navigation_handle) {
  // Check whether this is a reload: When doing a page reload, the
  // TranslateLanguageDetermined IPC is not sent so the translation needs to be
  // explicitly initiated.

  // If the navigation happened while offline don't show the translate
  // bar since there will be nothing to translate.
  int response_code =
      navigation_handle->GetResponseHeaders()
          ? navigation_handle->GetResponseHeaders()->response_code()
          : 0;
  if (response_code == 0 || response_code == net::HTTP_INTERNAL_SERVER_ERROR)
    return;

  if (!navigation_handle->IsInMainFrame() &&
      translate_manager_->GetLanguageState()->translation_declined()) {
    // Some sites (such as Google map) may trigger sub-frame navigations
    // when the user interacts with the page.  We don't want to show a new
    // infobar if the user already dismissed one in that case.
    return;
  }

  // If not a reload, return.
  if (navigation_handle->GetReloadType() == content::ReloadType::NONE)
    return;

  if (navigation_handle->GetPageTransition() &
      ui::PAGE_TRANSITION_FORWARD_BACK) {
    // Workaround for http://crbug.com/653051: back navigation sometimes have
    // the reload core type. Once http://crbug.com/669008 got resolved, we
    // could revisit here for a thorough solution.
    //
    // This means that the new translation won't be started when the page
    // is restored from back-forward cache, which is the right thing to do.
    // TODO(crbug.com/40097545): Ensure that it stays disabled for
    // back-forward navigations even when bug above is fixed.
    return;
  }

  if (!translate_manager_->GetLanguageState()
           ->page_level_translation_criteria_met()) {
    return;
  }

  // Note that we delay it as the ordering of the processing of this callback
  // by WebContentsObservers is undefined and might result in the current
  // infobars being removed. Since the translation initiation process might add
  // an infobar, it must be done after that.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&ContentTranslateDriver::InitiateTranslation,
                     weak_pointer_factory_.GetWeakPtr(),
                     translate_manager_->GetLanguageState()->source_language(),
                     0));
}

bool ContentTranslateDriver::IsPdfTranslation() {
  return GetContentsMimeType() == kPdfMimeType &&
         base::FeatureList::IsEnabled(translate::kEnableTranslatePdf);
}

void ContentTranslateDriver::MaybeTriggerPendingPdfTranslation() {
  if (!IsPdfTranslation()) {
    return;
  }
  std::optional<LanguageTag> pdf_source_lang =
      translate_manager_->GetLanguageState()->pending_source_language();
  std::optional<LanguageTag> pdf_target_lang =
      translate_manager_->GetLanguageState()->pending_target_language();
  if (!pdf_source_lang.has_value() || !pdf_target_lang.has_value()) {
    return;
  }

  if (translate_manager_->translate_client() &&
      !translate_manager_->translate_client()
           ->GetTranslatePrefs()
           ->IsTranslateAllowedByPolicy()) {
    translate_manager_->CancelPendingTranslation();
    translate_manager_->translate_client()->RevertPdfTranslation();
    return;
  }

  auto it = translate_agents_.find(active_page_seq_no_);
  if (it == translate_agents_.end() ||
      !it->second.side_panel_agent.is_bound()) {
    return;
  }

  TranslatePage(active_page_seq_no_,
                TranslateDownloadManager::GetInstance()->script()->data(),
                pdf_source_lang->tag_string(), pdf_target_lang->tag_string());

  translate_manager_->GetLanguageState()->ClearPendingTranslationLanguages();
}

void ContentTranslateDriver::MaybeRetranslatePdf() {
  if (!IsPdfTranslation()) {
    return;
  }
  LanguageState* language_state = translate_manager_->GetLanguageState();
  // A translation that hasn't started yet translates the content drawn by the
  // time it starts. See MaybeTriggerPendingPdfTranslation().
  if (language_state->pending_source_language().has_value()) {
    return;
  }
  // A translation that's running may not translate the content drawn since it
  // started. Translate again once it finishes.
  if (language_state->translation_pending()) {
    should_retranslate_pdf_ = true;
    return;
  }
  if (!language_state->IsPageTranslated()) {
    return;
  }
  if (translate_manager_->translate_client() &&
      !translate_manager_->translate_client()
           ->GetTranslatePrefs()
           ->IsTranslateAllowedByPolicy()) {
    translate_manager_->RevertTranslation();
    return;
  }
  auto it = translate_agents_.find(active_page_seq_no_);
  if (it == translate_agents_.end() ||
      !it->second.side_panel_agent.is_bound()) {
    return;
  }

  // The translate script ignores a translation to the language it already
  // translated to, so revert first so that it translates the redrawn content.
  RevertSidePanelTranslationIfNeeded(it->second);
  translate_manager_->TranslatePage(language_state->source_language(),
                                    language_state->current_language(),
                                    /*triggered_from_menu=*/false);
}

// content::WebContentsObserver methods
void ContentTranslateDriver::OnVisibilityChanged(
    content::Visibility visibility) {
  // Reading Mode doesn't distill a PDF while its tab is in the background, so
  // the PDF's translation can't progress then. Don't time it out while hidden,
  // and restart the full timeout once the tab is shown again, as Reading Mode
  // resumes distilling it.
  if (visibility == content::Visibility::HIDDEN) {
    pdf_translation_timeout_timer_.Stop();
  } else if (!pdf_translation_timeout_timer_.IsRunning()) {
    MaybeStartPdfTranslationTimer();
  }
}

void ContentTranslateDriver::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->HasCommitted()) {
    return;
  }

  // Continue to process the navigation only if it is for the primary main
  // frame. It is safe to do so because:
  // - A non-primary page should not reset `this`'s language state since the
  // state is set for the primary page. It will be allowed to update the state
  // after it becomes the primary page (at that time, this function will be
  // invoked again, and the page will update the state).
  // - This class does not need to handle subframe navigations. Employing this
  // class means the flag of kTranslateSubFrames is disabled, i.e., subframe
  // translation is not supported. Besides it, subframes cannot change language
  // state.
  if (!navigation_handle->IsInPrimaryMainFrame()) {
    return;
  }

  // Store the main frame committed URL.
  last_committed_url_ = web_contents()->GetLastCommittedURL();

  InitiateTranslationIfReload(navigation_handle);

  // Let the LanguageState clear its state.
  const bool reload =
      navigation_handle->GetReloadType() != content::ReloadType::NONE ||
      navigation_handle->IsSameDocument();

  const std::optional<url::Origin>& initiator_origin =
      navigation_handle->GetInitiatorOrigin();

  bool navigation_from_google =
      initiator_origin.has_value() &&
      (google_util::IsGoogleDomainUrl(initiator_origin->GetURL(),
                                      google_util::DISALLOW_SUBDOMAIN,
                                      google_util::ALLOW_NON_STANDARD_PORTS));

  translate_manager_->GetLanguageState()->DidNavigate(
      navigation_handle->IsSameDocument(),
      navigation_handle->IsInPrimaryMainFrame(), reload,
      navigation_handle->GetHrefTranslate(), navigation_from_google);

  if (!navigation_handle->IsSameDocument()) {
    // The Reading Mode side panel WebContents does not navigate with the main
    // page. Revert any active translation in the persistent side panel agent so
    // its injected Translate library does not remain in a stale translated
    // state for the new document.
    auto it = translate_agents_.find(active_page_seq_no_);
    if (it != translate_agents_.end()) {
      RevertSidePanelTranslationIfNeeded(it->second);
    }
  }
}

void ContentTranslateDriver::OnPageAway(int page_seq_no) {
  std::map<int, PageAgents>::iterator it = translate_agents_.find(page_seq_no);
  if (it == translate_agents_.end()) {
    return;
  }
  it->second.main_agent.reset();
  it->second.main_agent_translated = false;
  if (!it->second.side_panel_agent.is_bound()) {
    translate_agents_.erase(it);
  }
}

void ContentTranslateDriver::OnSidePanelAway(int page_seq_no) {
  std::map<int, PageAgents>::iterator it = translate_agents_.find(page_seq_no);
  if (it == translate_agents_.end()) {
    return;
  }
  it->second.side_panel_agent.reset();
  it->second.side_panel_agent_translated = false;
  if (!it->second.main_agent.is_bound()) {
    translate_agents_.erase(it);
  }
}

ContentTranslateDriver::MojoReceiver::MojoReceiver(
    translate::ContentTranslateDriver& driver)
    : driver_(driver) {}

ContentTranslateDriver::MojoReceiver::~MojoReceiver() = default;

void ContentTranslateDriver::MojoReceiver::AddReceiver(
    mojo::PendingReceiver<translate::mojom::ContentTranslateDriver> receiver,
    content::GlobalRenderFrameHostId render_frame_host_id) {
  receivers_.Add(this, std::move(receiver), render_frame_host_id);
}

void ContentTranslateDriver::MojoReceiver::RegisterPage(
    mojo::PendingRemote<translate::mojom::TranslateAgent> translate_agent,
    const translate::LanguageDetectionDetails& details,
    bool page_level_translation_criteria_met) {
  if (!driver_->web_contents()) {
    return;
  }

  content::RenderFrameHost* const sender_rfh =
      content::RenderFrameHost::FromID(receivers_.current_context());
  if (!IsValidRegisterPageSender(driver_->web_contents(), sender_rfh,
                                 details.url) &&
      base::FeatureList::IsEnabled(kTranslateValidateRegisterPageFrame)) {
    return;
  }

  driver_->RegisterPage(std::move(translate_agent), details,
                        page_level_translation_criteria_met);
}

void ContentTranslateDriver::AddReceiver(
    mojo::PendingReceiver<translate::mojom::ContentTranslateDriver> receiver,
    content::RenderFrameHost* render_frame_host) {
  mojo_receiver_.AddReceiver(std::move(receiver),
                             render_frame_host
                                 ? render_frame_host->GetGlobalId()
                                 : content::GlobalRenderFrameHostId());
}

void ContentTranslateDriver::RegisterPage(
    mojo::PendingRemote<translate::mojom::TranslateAgent> translate_agent,
    const translate::LanguageDetectionDetails& details,
    const bool page_level_translation_criteria_met) {
  if (!web_contents()) {
    return;
  }

  int page_seq_no = UpdatePageSequenceNumber();
  if (IsReadingModeSidePanel(details.url)) {
    BindSidePanelTranslateAgent(page_seq_no, std::move(translate_agent));
    return;
  }

  // If we have a language histogram (i.e. we're not in incognito), update it
  // with the detected language of every page visited.
  if (language_histogram_ && details.is_model_reliable) {
    language_histogram_->OnPageVisited(details.model_detected_language);
  }

  BindMainTranslateAgent(page_seq_no, std::move(translate_agent));

  translate_manager_->GetLanguageState()->LanguageDetermined(
      details.adopted_language, page_level_translation_criteria_met,
      GetLanguageTagFromString(details.html_root_language));

  if (IsPdfTranslation()) {
#if BUILDFLAG(ENABLE_PDF)
    content::RenderFrameHost* rfh = web_contents()->GetPrimaryMainFrame();
    auto* coordinator =
        PDFTranslationCoordinator::GetOrCreateForCurrentDocument(rfh);
    coordinator->RunIfPdfIsTranslatable(base::BindOnce(
        &TranslateManager::InitiateTranslation,
        translate_manager_->GetWeakPtr(), details.adopted_language));
#endif
  } else {
    translate_manager_->InitiateTranslation(details.adopted_language);
  }

  // Save the page language on the navigation entry so it can be synced.
  // Cross-RenderFrameHost races (such as frames in pending deletion or
  // back-forward cache) are filtered in `MojoReceiver::RegisterPage()`.
  // TODO(crbug.com/40779913): Associate the renderer-browser Mojo connection
  // with a specific document/content::Page to also distinguish same-RFH
  // cross-document navigations.
  auto* const entry = web_contents()->GetController().GetLastCommittedEntry();
  SetPageLanguageInNavigation(details.adopted_language, entry);
  for (LanguageDetectionObserver& observer : language_detection_observers()) {
    observer.OnLanguageDetermined(details);
  }

  translate_manager_->GetActiveTranslateMetricsLogger()
      ->LogHTMLDocumentLanguage(details.html_root_language);
  translate_manager_->GetActiveTranslateMetricsLogger()->LogHTMLContentLanguage(
      details.content_language);
  translate_manager_->GetActiveTranslateMetricsLogger()->LogDetectedLanguage(
      details.model_detected_language);
  translate_manager_->GetActiveTranslateMetricsLogger()
      ->LogDetectionReliabilityScore(details.model_reliability_score);
  translate_manager_->GetActiveTranslateMetricsLogger()->LogWasContentEmpty(
      details.contents.length() > 0);
}

void ContentTranslateDriver::OnAllPagesTranslated(
    const std::vector<TranslationResult>& results) {
  if (results.empty()) {
    return;
  }

  bool any_cancelled = false;
  TranslateErrors first_error = TranslateErrors::NONE;
  LanguageTag source_lang = results.front().source_lang;
  LanguageTag translated_lang = results.front().translated_lang;

  for (const TranslationResult& result : results) {
    if (result.cancelled) {
      any_cancelled = true;
    }
    if (result.error_type != TranslateErrors::NONE &&
        first_error == TranslateErrors::NONE) {
      first_error = result.error_type;
    }
    if (source_lang == GetKnownLanguageTag("und")) {
      source_lang = result.source_lang;
    }
    if (translated_lang == GetKnownLanguageTag("und")) {
      translated_lang = result.translated_lang;
    }
  }

  OnPageTranslated(
      any_cancelled, std::string(source_lang.tag_string()),
      std::string(translated_lang.tag_string()),
      first_error);
}
void ContentTranslateDriver::OnPageTranslated(
    bool cancelled,
    const std::string& source_lang,
    const std::string& translated_lang,
    TranslateErrors error_type) {
  // The translation is over, whatever the result.
  StopPdfTranslationTimer();
  if (cancelled) {
    should_retranslate_pdf_ = false;
    // Informs the |TranslateMetricsLogger| that the translation was cancelled.
    translate_manager_->GetActiveTranslateMetricsLogger()
        ->LogTranslationFinished(false, error_type);
    return;
  }

  translate_manager_->PageTranslated(source_lang, translated_lang, error_type);
  for (auto& observer : translation_observers_)
    observer.OnPageTranslated(source_lang, translated_lang, error_type);

  // Reading Mode may have drawn a PDF's content again while it was being
  // translated.
  if (std::exchange(should_retranslate_pdf_, false) &&
      error_type == TranslateErrors::NONE) {
    MaybeRetranslatePdf();
  }
}

void ContentTranslateDriver::OnPdfTranslationTimeout() {
  CHECK(timed_pdf_translation_);
  const TimedPdfTranslation translation = *std::exchange(
      timed_pdf_translation_, std::nullopt);
  LanguageState* language_state = translate_manager_->GetLanguageState();
  // The translation may have ended without the timer being stopped, e.g. if
  // the user navigated away.
  if (!language_state->translation_pending()) {
    return;
  }
  // Stop the translation, whether it hasn't started yet or is in progress, and
  // restore the original content.
  translate_manager_->CancelPendingTranslation();
  // Report the translation as failed, so that the translate UI shows the error
  // and observers, such as Reading Mode, stop waiting for it. This is reported
  // before the page is marked untranslated below, so that observers can tell a
  // failed translation from one the user reverted.
  OnPageTranslated(/*cancelled=*/false, translation.source_lang,
                   translation.target_lang,
                   TranslateErrors::TRANSLATION_TIMEOUT);
  // When the PDF was already translated, e.g. when it was being translated
  // again, cancelling also reverted the previous translation, so update the
  // language state to match.
  if (language_state->IsPageTranslated()) {
    language_state->SetCurrentLanguage(language_state->source_language());
  }
  // Like any reverted PDF translation, close Reading Mode if it was opened for
  // the translation.
  translate_manager_->translate_client()->RevertPdfTranslation();
}

int ContentTranslateDriver::UpdatePageSequenceNumber() {
  ukm::SourceId page_id =
      web_contents()->GetPrimaryMainFrame()->GetPageUkmSourceId();
  if (active_page_seq_no_ == 0 || page_id != last_registered_page_id_) {
    last_registered_page_id_ = page_id;
    int old_page_seq_no = active_page_seq_no_;
    active_page_seq_no_ = ++next_page_seq_no_;
    translate_manager_->set_current_seq_no(active_page_seq_no_);

    if (old_page_seq_no != 0) {
      std::map<int, PageAgents>::iterator it =
          translate_agents_.find(old_page_seq_no);
      if (it != translate_agents_.end() &&
          it->second.side_panel_agent.is_bound()) {
        PageAgents& new_agents = translate_agents_[active_page_seq_no_];
        new_agents.side_panel_agent = std::move(it->second.side_panel_agent);
        new_agents.side_panel_agent_translated =
            std::exchange(it->second.side_panel_agent_translated, false);
        new_agents.side_panel_agent.set_disconnect_handler(
            base::BindOnce(&ContentTranslateDriver::OnSidePanelAway,
                           base::Unretained(this), active_page_seq_no_));
        if (!it->second.main_agent.is_bound()) {
          translate_agents_.erase(it);
        }
      }
    }
  }
  return active_page_seq_no_;
}

void ContentTranslateDriver::BindSidePanelTranslateAgent(
    int page_seq_no,
    mojo::PendingRemote<mojom::TranslateAgent> translate_agent) {
  auto& agents = translate_agents_[page_seq_no];
  agents.side_panel_agent.reset();
  agents.side_panel_agent_translated = false;
  agents.side_panel_agent.Bind(std::move(translate_agent));
  // Use a specific disconnect handler that doesn't erase the whole entry.
  // base::Unretained(this) is safe here because `side_panel_agent` is owned
  // by `translate_agents_`, which is owned by `this`. The callback is
  // destroyed when the remote is destroyed, guaranteeing `this` outlives it.
  agents.side_panel_agent.set_disconnect_handler(
      base::BindOnce(&ContentTranslateDriver::OnSidePanelAway,
                     base::Unretained(this), page_seq_no));
}

void ContentTranslateDriver::BindMainTranslateAgent(
    int page_seq_no,
    mojo::PendingRemote<mojom::TranslateAgent> translate_agent) {
  auto& agents = translate_agents_[page_seq_no];
  agents.main_agent.reset();
  agents.main_agent_translated = false;
  agents.main_agent.Bind(std::move(translate_agent));
  // base::Unretained(this) is safe here because `main_agent` is owned by
  // `translate_agents_`, which is owned by `this`. The callback is destroyed
  // when the remote is destroyed, guaranteeing `this` outlives it.
  agents.main_agent.set_disconnect_handler(
      base::BindOnce(&ContentTranslateDriver::OnPageAway,
                     base::Unretained(this), page_seq_no));
}

void ContentTranslateDriver::RevertSidePanelTranslationIfNeeded(
    PageAgents& agents) {
  // Untranslated agents lack the injected translate script (NOTREACHED).
  if (agents.side_panel_agent.is_bound() &&
      std::exchange(agents.side_panel_agent_translated, false)) {
    agents.side_panel_agent->RevertTranslation();
  }
}
}  // namespace translate
