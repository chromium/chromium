// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRANSLATE_CONTENT_BROWSER_CONTENT_TRANSLATE_DRIVER_H_
#define COMPONENTS_TRANSLATE_CONTENT_BROWSER_CONTENT_TRANSLATE_DRIVER_H_

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/feature_list.h"
#include "base/gtest_prod_util.h"
#include "base/i18n/language_tag.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/scoped_observation_traits.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "components/translate/content/common/translate.mojom.h"
#include "components/translate/core/browser/translate_driver.h"
#include "components/translate/core/common/translate_errors.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/web_contents_observer.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/metrics/public/cpp/ukm_source_id.h"

namespace content {
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace language {
class UrlLanguageHistogram;
}  // namespace language

namespace translate {

BASE_DECLARE_FEATURE(kTranslateValidateRegisterPageFrame);

struct LanguageDetectionDetails;
class TranslateManager;

// Content implementation of TranslateDriver.
class ContentTranslateDriver : public TranslateDriver,
                               public content::WebContentsObserver {
 public:
  class TranslationObserver : public base::CheckedObserver {
   public:
    // Handles when the value of IsPageTranslated is changed.
    virtual void OnIsPageTranslatedChanged(content::WebContents* source) {}

    // Handles when the value of translate_enabled is changed.
    virtual void OnTranslateEnabledChanged(content::WebContents* source) {}

    // Called when the page has been translated.
    virtual void OnPageTranslated(std::string_view source_lang,
                                  std::string_view translated_lang,
                                  translate::TranslateErrors error_type) {}
  };

  // How long a PDF translation can take, from when it's requested until it
  // finishes, before it's stopped and reported as having timed out. This
  // includes waiting for Reading Mode to show the PDF's content, since PDFs are
  // translated in Reading Mode. Time while the contents are hidden doesn't
  // count, and showing them again restarts the timeout, since Reading Mode
  // pauses while hidden. This is generous since it scales with the size of the
  // PDF, and is only meant to catch translations that are stuck.
  // TODO(b/592213302): Measure how long PDF translations take and adjust this
  // as needed.
  static constexpr base::TimeDelta kPdfTranslationTimeout = base::Seconds(60);

  ContentTranslateDriver(
      content::WebContents& web_contents,
      language::UrlLanguageHistogram* url_language_histogram);

  ContentTranslateDriver(const ContentTranslateDriver&) = delete;
  ContentTranslateDriver& operator=(const ContentTranslateDriver&) = delete;

  ~ContentTranslateDriver() override;

  // Adds or removes observers.
  void AddTranslationObserver(TranslationObserver* observer);
  void RemoveTranslationObserver(TranslationObserver* observer);

  // Number of attempts before waiting for a page to be fully reloaded.
  void set_translate_max_reload_attempts(int attempts) {
    max_reload_check_attempts_ = attempts;
  }

  // Sets the TranslateManager associated with this driver.
  void set_translate_manager(TranslateManager* manager) {
    translate_manager_ = manager;
  }

  TranslateManager* translate_manager() { return translate_manager_; }

  static ContentTranslateDriver* FromWebContents(
      content::WebContents* web_contents);

  // Initiates translation once the page is finished loading.
  void InitiateTranslation(const std::string& page_lang, int attempt);

  // TranslateDriver methods.
  void OnIsPageTranslatedChanged() override;
  void OnTranslateEnabledChanged() override;
  bool IsLinkNavigation() override;
  void PrepareToTranslatePage(int page_seq_no,
                              std::string_view original_source_lang,
                              std::string_view target_lang,
                              bool triggered_from_menu) override;
  void TranslatePage(int page_seq_no,
                     std::string_view translate_script,
                     std::string_view source_lang,
                     std::string_view target_lang) override;
  void RevertTranslation(int page_seq_no) override;
  bool IsIncognito() const override;
  const std::string& GetContentsMimeType() override;
  const GURL& GetLastCommittedURL() const override;
  const GURL& GetVisibleURL() override;
  ukm::SourceId GetUkmSourceId() override;
  bool HasCurrentPage() const override;

  // content::WebContentsObserver implementation.
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void OnVisibilityChanged(content::Visibility visibility) override;

  void OnPageTranslated(bool cancelled,
                        const std::string& source_lang,
                        const std::string& translated_lang,
                        TranslateErrors error_type);

  // Binds `receiver` attributed to `render_frame_host` so incoming Mojo calls
  // can validate that the sending frame remains an active primary main frame
  // associated with this driver.
  void AddReceiver(
      mojo::PendingReceiver<translate::mojom::ContentTranslateDriver> receiver,
      content::RenderFrameHost* render_frame_host);

  // Called when a page has been loaded and can be potentially translated.
  // Renderer Mojo IPCs enter through `MojoReceiver` (which validates the
  // sending frame's lifecycle and identity before forwarding here); browser
  // tests may also invoke this method directly.
  void RegisterPage(
      mojo::PendingRemote<translate::mojom::TranslateAgent> translate_agent,
      const translate::LanguageDetectionDetails& details,
      bool page_level_translation_criteria_met);
  // Called to trigger translation for a PDF if it has a pending translation.
  void MaybeTriggerPendingPdfTranslation();
  // Re-translates Reading Mode's PDF content to the page's current target
  // language via TranslateManager::TranslatePage() (reverting the Reading Mode
  // agent first so the translate script does not ignore a same-language
  // request). If a translation is already running, defers re-translation until
  // it finishes. No-op if the page is not a translated PDF or has a pending
  // translation waiting to start.
  void MaybeRetranslatePdf();

 private:
  class MojoReceiver final : public translate::mojom::ContentTranslateDriver {
   public:
    explicit MojoReceiver(translate::ContentTranslateDriver& driver);
    MojoReceiver(const MojoReceiver&) = delete;
    MojoReceiver& operator=(const MojoReceiver&) = delete;
    ~MojoReceiver() override;

    void AddReceiver(mojo::PendingReceiver<
                         translate::mojom::ContentTranslateDriver> receiver,
                     content::GlobalRenderFrameHostId render_frame_host_id);

    // translate::mojom::ContentTranslateDriver:
    void RegisterPage(
        mojo::PendingRemote<translate::mojom::TranslateAgent> translate_agent,
        const translate::LanguageDetectionDetails& details,
        bool page_level_translation_criteria_met) override;

   private:
    const raw_ref<translate::ContentTranslateDriver> driver_;
    mojo::ReceiverSet<translate::mojom::ContentTranslateDriver,
                      content::GlobalRenderFrameHostId>
        receivers_;
  };

  struct TranslationResult {
    bool cancelled;
    base::i18n::LanguageTag source_lang;
    base::i18n::LanguageTag translated_lang;
    TranslateErrors error_type;
  };

  // mojo::Remote<TranslateAgent> is the connection between this driver and a
  // TranslateAgent (which are per RenderFrame). Each TranslateAgent has a
  // |binding_| member, representing the other end of this pipe.
  struct PageAgents {
    mojo::Remote<mojom::TranslateAgent> main_agent;
    mojo::Remote<mojom::TranslateAgent> side_panel_agent;
    bool main_agent_translated = false;
    bool side_panel_agent_translated = false;
  };

  void OnAllPagesTranslated(const std::vector<TranslationResult>& results);

  // Starts timing the PDF translation in `timed_pdf_translation_`, if the
  // contents are visible. Starting it again restarts the full timeout.
  void MaybeStartPdfTranslationTimer();
  // Stops timing the PDF translation, e.g. because it finished.
  void StopPdfTranslationTimer();

  // Called when a PDF translation hasn't finished within
  // kPdfTranslationTimeout. Stops and reverts it, and reports it as failed.
  void OnPdfTranslationTimeout();

  void OnPageAway(int page_seq_no);
  void OnSidePanelAway(int page_seq_no);
  bool IsPdfTranslation();

  int UpdatePageSequenceNumber();
  void BindSidePanelTranslateAgent(
      int page_seq_no,
      mojo::PendingRemote<mojom::TranslateAgent> translate_agent);
  void BindMainTranslateAgent(
      int page_seq_no,
      mojo::PendingRemote<mojom::TranslateAgent> translate_agent);

  // Reverts any active translation in `agents.side_panel_agent` and clears
  // `agents.side_panel_agent_translated` if the agent is bound and translated.
  void RevertSidePanelTranslationIfNeeded(PageAgents& agents);

  void InitiateTranslationIfReload(
      content::NavigationHandle* navigation_handle);

  // Returns the relevant TranslateAgents for the given page sequence number.
  // For PDF translations, only the side panel agent will be returned. For
  // html translations with reading mode open, both main and side panel agents
  // will be returned.
  std::vector<mojom::TranslateAgent*> GetTranslateAgents(int page_seq_no);

  raw_ptr<TranslateManager> translate_manager_ = nullptr;

  base::ObserverList<TranslationObserver, true> translation_observers_;

  // Whether the associated browser context is off the record.
  bool is_otr_context_;

  // The last committed URL of the primary main frame of the contents.
  GURL last_committed_url_;

  // Max number of attempts before checking if a page has been reloaded.
  int max_reload_check_attempts_;

  ukm::SourceId last_registered_page_id_;
  int active_page_seq_no_;

  // Records mojo connections with all current alive pages.
  int next_page_seq_no_;
  std::map<int, PageAgents> translate_agents_;

  // Histogram to be notified about detected language of every page visited. Not
  // owned here.
  const raw_ptr<language::UrlLanguageHistogram> language_histogram_;

  // ContentTranslateDriver is a singleton per web contents but multiple render
  // frames may be contained in a single web contents. `mojo_receiver_` holds
  // the frame-attributed receivers for TranslateAgents.
  MojoReceiver mojo_receiver_{*this};

  // The source and target languages of the PDF translation that's being
  // timed, while it's running.
  struct TimedPdfTranslation {
    std::string source_lang;
    std::string target_lang;
  };
  std::optional<TimedPdfTranslation> timed_pdf_translation_;
  // Limits how long a PDF translation can take. PDFs are translated in Reading
  // Mode, so the translation may never start or finish, e.g. if Reading Mode
  // never shows the PDF's content. Only runs while the contents are visible,
  // since Reading Mode doesn't distill the PDF while its tab is in the
  // background.
  base::OneShotTimer pdf_translation_timeout_timer_;

  // Whether MaybeRetranslatePdf() was called while a translation was running,
  // so the content drawn since it started may not be translated.
  bool should_retranslate_pdf_ = false;

  base::WeakPtrFactory<ContentTranslateDriver> weak_pointer_factory_{this};
};

}  // namespace translate

namespace base {

template <>
struct ScopedObservationTraits<
    translate::ContentTranslateDriver,
    translate::ContentTranslateDriver::TranslationObserver> {
  static void AddObserver(
      translate::ContentTranslateDriver* source,
      translate::ContentTranslateDriver::TranslationObserver* observer) {
    source->AddTranslationObserver(observer);
  }
  static void RemoveObserver(
      translate::ContentTranslateDriver* source,
      translate::ContentTranslateDriver::TranslationObserver* observer) {
    source->RemoveTranslationObserver(observer);
  }
};

}  // namespace base

#endif  // COMPONENTS_TRANSLATE_CONTENT_BROWSER_CONTENT_TRANSLATE_DRIVER_H_
