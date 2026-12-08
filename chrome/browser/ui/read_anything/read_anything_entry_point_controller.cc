// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/read_anything/read_anything_entry_point_controller.h"

#include <string_view>
#include <type_traits>
#include <utility>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/metrics/histogram_functions.h"
#include "base/types/pass_key.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/reader_mode/tab_utils.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/page_action/page_action_controller.h"
#include "chrome/browser/ui/page_action/page_action_triggers.h"
#include "chrome/browser/ui/read_anything/read_anything_controller.h"
#include "chrome/browser/ui/read_anything/read_anything_enums.h"
#include "chrome/browser/ui/read_anything/read_anything_prefs.h"
#include "chrome/browser/ui/side_panel/side_panel_action_callback.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/optimization_guide/core/hints/optimization_guide_decision.h"
#include "components/optimization_guide/core/optimization_guide_util.h"
#include "components/optimization_guide/proto/hints.pb.h"
#include "components/prefs/pref_filter.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_switches.h"
#include "pdf/buildflags.h"
#include "ui/accessibility/accessibility_features.h"

#if BUILDFLAG(ENABLE_PDF)
#include <cstdint>
#include <vector>

#include "base/callback_list.h"
#include "base/strings/string_util.h"
#include "components/pdf/browser/pdf_document_helper.h"
#include "components/pdf/common/constants.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "pdf/mojom/pdf.mojom.h"
#endif  // BUILDFLAG(ENABLE_PDF)

namespace {

constexpr int kMaxChipIgnoredCount = 3;
constexpr const char* kDenyList[] = {
    "mail.google.com",
    "whatsapp.com",
    "chatgpt.com",
    "docs.google.com",
    "docs.sandbox.google.com",
    "calendar.google.com",
    "drive.google.com",
    "meet.google.com",
    "instagram.com",
    "tiktok.com",
    "youtube.com",
    "photos.google.com",
};
constexpr std::string_view kOmniboxDecisionHistogram =
    "Accessibility.ReadAnything.OmniboxChipDecision";

int GetOmniboxChipIgnoredCount(PrefService* prefs) {
  return prefs->GetInteger(
      prefs::kAccessibilityReadAnythingOmniboxChipIgnoredCount);
}

bool ShouldShowOmniboxChip(BrowserWindowInterface* bwi) {
  return GetOmniboxChipIgnoredCount(bwi->GetProfile()->GetPrefs()) <
         kMaxChipIgnoredCount;
}

bool IsTriggeredByOmnibox(const actions::ActionInvocationContext& context) {
  std::underlying_type_t<page_actions::PageActionTrigger> page_action_trigger =
      context.GetProperty(page_actions::kPageActionTriggerKey);
  return (page_action_trigger != page_actions::kInvalidPageActionTrigger) &&
         features::IsReadAnythingOmniboxChipEnabled();
}

void LogDecision(ReadAnythingOmniboxChipDecision decision) {
  base::UmaHistogramEnumeration(kOmniboxDecisionHistogram, decision);
}

// Marks the omnibox promo as used when Reading Mode opens, so it doesn't keep
// coming back.
void NotifyPageActionPromoUsed(BrowserWindowInterface* bwi,
                               ReadAnythingOpenTrigger open_trigger) {
  if (!features::IsReadAnythingOmniboxChipEnabled()) {
    return;
  }
  auto* user_ed = BrowserUserEducationInterface::From(bwi);
  if (!user_ed) {
    return;
  }

  switch (open_trigger) {
    // The user already found the omnibox entry point.
    case ReadAnythingOpenTrigger::kOmniboxChip:
      break;
    // These only reopen or move Reading Mode that was already open.
    case ReadAnythingOpenTrigger::kTabSwitch:
    case ReadAnythingOpenTrigger::kReadAnythingTogglePresentationButton:
      return;
    // Only close a showing promo as used, so it still shows the first time.
    // Otherwise, opening Reading Mode aborts the promo, which lets it show
    // again.
    case ReadAnythingOpenTrigger::kAppMenu:
    case ReadAnythingOpenTrigger::kReadAnythingContextMenu:
    case ReadAnythingOpenTrigger::kReadAnythingNavigationThrottle:
    case ReadAnythingOpenTrigger::kPinnedSidePanelEntryToolbarButton:
    case ReadAnythingOpenTrigger::kKeyboardShortcut:
    case ReadAnythingOpenTrigger::kListenToThisPageContextMenu:
    case ReadAnythingOpenTrigger::kPdfTranslation:
    case ReadAnythingOpenTrigger::kUnknown:
      if (!user_ed->IsFeaturePromoActive(
              feature_engagement::kIPHReadingModePageActionLabelFeature)) {
        return;
      }
      break;
  }

  user_ed->NotifyFeaturePromoFeatureUsed(
      feature_engagement::kIPHReadingModePageActionLabelFeature,
      FeaturePromoFeatureUsedAction::kClosePromoIfPresent);
}

#if BUILDFLAG(ENABLE_PDF)
size_t g_min_pdf_text_length_for_omnibox = 1100;
constexpr float kMaxNonAlphaFraction = 0.33;
constexpr int32_t kFirstPdfPageIndex = 0;
constexpr int32_t kFallbackPdfPageIndex = 1;

bool IsMostlyAlphaChars(const std::u16string& text) {
  if (text.empty()) {
    return false;
  }

  size_t non_alpha_chars =
      std::ranges::count_if(text, [](char16_t c) {
        // Check specifically for certain non-alphabetic characters rather than
        // for alphabetic characters. IsAsciiAlpha is only true for certain
        // scripts, so this avoids excluding other languages.
        return base::IsAsciiPunctuation(c) || base::IsAsciiDigit(c) ||
               base::IsWhitespace(c) || base::IsUnicodeControl(c);
      });

  return (static_cast<float>(non_alpha_chars) / text.size()) <
         kMaxNonAlphaFraction;
}

ReadAnythingOmniboxChipDecision EvaluatePdfPageText(
    const std::u16string& text) {
  // Show the omnibox on PDFs above a certain length, with a high percentage of
  // alphabetic characters. In this case, it is likely going to distill well in
  // Reading mode.
  if (text.size() <= g_min_pdf_text_length_for_omnibox) {
    return ReadAnythingOmniboxChipDecision::kHideShortPdf;
  }
  if (!IsMostlyAlphaChars(text)) {
    return ReadAnythingOmniboxChipDecision::kHideLowAlphabeticPdf;
  }
  return ReadAnythingOmniboxChipDecision::kShowPdf;
}

pdf::PDFDocumentHelper* GetPdfDocumentHelper(
    const content::WeakDocumentPtr& pdf_document) {
  content::RenderFrameHost* rfh = pdf_document.AsRenderFrameHostIfValid();
  return rfh ? pdf::PDFDocumentHelper::GetForCurrentDocument(rfh) : nullptr;
}

void OnFallbackPdfPageTextReceived(
    base::OnceCallback<void(bool)> result_callback,
    const std::u16string& text) {
  if (result_callback.IsCancelled()) {
    return;
  }

  ReadAnythingOmniboxChipDecision decision = EvaluatePdfPageText(text);
  std::move(result_callback)
      .Run(decision == ReadAnythingOmniboxChipDecision::kShowPdf);
  LogDecision(decision);
}

void OnPdfPageCountReceived(content::WeakDocumentPtr pdf_document,
                            base::OnceCallback<void(bool)> result_callback,
                            pdf::mojom::PdfListener::GetPdfBytesStatus status,
                            const std::vector<uint8_t>& bytes,
                            uint32_t page_count) {
  if (result_callback.IsCancelled()) {
    return;
  }

  // 1-page PDFs have no page to fall back to.
  if (page_count <= kFallbackPdfPageIndex) {
    std::move(result_callback).Run(false);
    LogDecision(ReadAnythingOmniboxChipDecision::kHideShortPdf);
    return;
  }

  pdf::PDFDocumentHelper* pdf_helper = GetPdfDocumentHelper(pdf_document);
  if (!pdf_helper) {
    std::move(result_callback).Run(false);
    return;
  }
  pdf_helper->GetPageText(kFallbackPdfPageIndex,
                          base::BindOnce(&OnFallbackPdfPageTextReceived,
                                         std::move(result_callback)));
}

void OnFirstPdfPageTextReceived(content::WeakDocumentPtr pdf_document,
                                base::OnceCallback<void(bool)> result_callback,
                                const std::u16string& text) {
  if (result_callback.IsCancelled()) {
    return;
  }

  ReadAnythingOmniboxChipDecision decision = EvaluatePdfPageText(text);
  // Page 0 can be a sparse cover/title page, so fall back to page 1 when it
  // doesn't have enough text.
  if (decision == ReadAnythingOmniboxChipDecision::kHideShortPdf) {
    pdf::PDFDocumentHelper* pdf_helper = GetPdfDocumentHelper(pdf_document);
    if (!pdf_helper) {
      std::move(result_callback).Run(false);
      return;
    }
    // Fetch zero PDF bytes to just get the page count, so the fallback never
    // asks for a page that doesn't exist.
    pdf_helper->GetPdfBytes(
        /*size_limit=*/0,
        base::BindOnce(&OnPdfPageCountReceived, std::move(pdf_document),
                       std::move(result_callback)));
    return;
  }

  std::move(result_callback)
      .Run(decision == ReadAnythingOmniboxChipDecision::kShowPdf);
  LogDecision(decision);
}

void OnPdfDocumentLoadComplete(content::WeakDocumentPtr pdf_document,
                               base::OnceCallback<void(bool)> result_callback) {
  if (result_callback.IsCancelled()) {
    return;
  }

  pdf::PDFDocumentHelper* pdf_helper = GetPdfDocumentHelper(pdf_document);
  if (!pdf_helper) {
    std::move(result_callback).Run(false);
    return;
  }

  // Use page 0 (and page 1 as a fallback) to estimate if this could be a
  // distillable PDF.
  pdf_helper->GetPageText(
      kFirstPdfPageIndex,
      base::BindOnce(&OnFirstPdfPageTextReceived, std::move(pdf_document),
                     std::move(result_callback)));
}

void RunPdfDistillableHeuristicWithHelper(
    pdf::PDFDocumentHelper* pdf_helper,
    base::OnceCallback<void(bool)> result_callback) {
  CHECK(pdf_helper);
  pdf_helper->RegisterForDocumentLoadComplete(
      base::BindOnce(&OnPdfDocumentLoadComplete,
                     pdf_helper->render_frame_host().GetWeakDocumentPtr(),
                     std::move(result_callback)));
}

// Holds a `PDFDocumentHelper::RegisterForCreate()` subscription while waiting
// for the PDF plugin subframe to spin up, and cancels it if the tab navigates
// away or closes first.
class PdfDocumentHelperWaiter
    : public content::WebContentsUserData<PdfDocumentHelperWaiter>,
      public content::WebContentsObserver {
 public:
  ~PdfDocumentHelperWaiter() override = default;

  static void Wait(content::WebContents& contents,
                   base::OnceCallback<void(bool)> result_callback) {
    GetOrCreateForWebContents(&contents)->callbacks_.push_back(
        std::move(result_callback));
  }

  // content::WebContentsObserver:
  void PrimaryPageChanged(content::Page& page) override {
    web_contents()->RemoveUserData(UserDataKey());
  }

 private:
  friend class content::WebContentsUserData<PdfDocumentHelperWaiter>;

  explicit PdfDocumentHelperWaiter(content::WebContents* contents)
      : content::WebContentsUserData<PdfDocumentHelperWaiter>(*contents),
        content::WebContentsObserver(contents) {
    subscription_ = pdf::PDFDocumentHelper::RegisterForCreate(
        *contents, base::BindOnce(&PdfDocumentHelperWaiter::OnHelperCreated,
                                  base::Unretained(this)));
  }

  void OnHelperCreated() {
    base::WeakPtr<content::WebContents> contents_weak =
        web_contents()->GetWeakPtr();
    auto callbacks = std::move(callbacks_);
    // RemoveUserData deletes `this` and cancels `subscription_`.
    web_contents()->RemoveUserData(UserDataKey());

    for (auto& callback : callbacks) {
      if (callback.IsCancelled()) {
        continue;
      }
      content::WebContents* contents = contents_weak.get();
      auto* pdf_helper =
          contents ? pdf::PDFDocumentHelper::MaybeGetForFullPagePdf(*contents)
                   : nullptr;
      if (pdf_helper) {
        RunPdfDistillableHeuristicWithHelper(pdf_helper, std::move(callback));
      } else {
        std::move(callback).Run(false);
      }
    }
  }

  std::vector<base::OnceCallback<void(bool)>> callbacks_;
  base::CallbackListSubscription subscription_;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

WEB_CONTENTS_USER_DATA_KEY_IMPL(PdfDocumentHelperWaiter);
#endif

bool IsFullPagePdf(content::WebContents& contents) {
#if BUILDFLAG(ENABLE_PDF)
  return contents.GetContentsMimeType() == pdf::kPDFMimeType;
#else
  return false;
#endif
}

void RunPdfDistillableHeuristic(
    content::WebContents& contents,
    base::OnceCallback<void(bool)> result_callback) {
#if BUILDFLAG(ENABLE_PDF)
  if (auto* pdf_helper =
          pdf::PDFDocumentHelper::MaybeGetForFullPagePdf(contents)) {
    RunPdfDistillableHeuristicWithHelper(pdf_helper,
                                         std::move(result_callback));
    return;
  }
  PdfDocumentHelperWaiter::Wait(contents, std::move(result_callback));
#else
  std::move(result_callback).Run(false);
#endif
}

void OnReadabilityDecision(base::OnceCallback<void(bool)> result_callback,
                           bool should_show) {
  std::move(result_callback).Run(should_show);
  ReadAnythingOmniboxChipDecision decision =
      should_show ? ReadAnythingOmniboxChipDecision::kShowArticle
                  : ReadAnythingOmniboxChipDecision::kHideReadability;
  LogDecision(decision);
}

void RunReadabilityHeuristic(content::WebContents* contents,
                             base::OnceCallback<void(bool)> result_callback) {
  CHECK(contents);
  reader_mode::RunHeuristicsOnWebContents(
      contents,
      base::BindOnce(&OnReadabilityDecision, std::move(result_callback)));
}

void OnOptimizationGuideDecision(
    base::WeakPtr<content::WebContents> contents_weak,
    base::OnceCallback<void(bool)> result_callback,
    optimization_guide::OptimizationGuideDecision decision,
    const optimization_guide::OptimizationMetadata& metadata) {
  content::WebContents* contents = contents_weak.get();
  if (!contents) {
    std::move(result_callback).Run(false);
    return;
  }

  // Avoid running Readability if the tab navigated to a PDF while waiting.
  if (IsFullPagePdf(*contents)) {
    RunPdfDistillableHeuristic(*contents, std::move(result_callback));
    return;
  }

  switch (decision) {
    case optimization_guide::OptimizationGuideDecision::kFalse:
      std::move(result_callback).Run(false);
      LogDecision(ReadAnythingOmniboxChipDecision::kHideOptimizationGuide);
      break;
    case optimization_guide::OptimizationGuideDecision::kUnknown:
      // Hide without running Readability unless Optimization Guide explicitly
      // says the page is eligible. `kUnknown` mostly happens when a host hint
      // is on disk rather than in memory, which never allows
      // `READER_MODE_ELIGIBLE`.
      std::move(result_callback).Run(false);
      LogDecision(
          ReadAnythingOmniboxChipDecision::kHideOptimizationGuideUnknown);
      break;
    case optimization_guide::OptimizationGuideDecision::kTrue:
      RunReadabilityHeuristic(contents, std::move(result_callback));
      break;
  }
}

void RunOptimizationGuide(
    OptimizationGuideKeyedService* optimization_guide_decider,
    BrowserWindowInterface* bwi,
    base::OnceCallback<void(bool)> result_callback) {
  CHECK(optimization_guide_decider);
  CHECK(bwi);

  tabs::TabInterface* tab = bwi->GetActiveTabInterface();
  if (!tab || !tab->GetContents()) {
    std::move(result_callback).Run(false);
    return;
  }

  optimization_guide_decider->CanApplyOptimization(
      tab->GetContents()->GetLastCommittedURL(),
      optimization_guide::proto::READER_MODE_ELIGIBLE,
      base::BindOnce(&OnOptimizationGuideDecision,
                     tab->GetContents()->GetWeakPtr(),
                     std::move(result_callback)));
}

static int check_count_;

}  // namespace

namespace read_anything {

base::AutoReset<size_t>
ReadAnythingEntryPointController::SetMinPdfTextLengthForTesting(size_t length) {
  return {&g_min_pdf_text_length_for_omnibox, length};
}

// static
void ReadAnythingEntryPointController::InvokePageAction(
    BrowserWindowInterface* bwi,
    const actions::ActionInvocationContext& context) {
  if (!bwi) {
    return;
  }
  std::underlying_type_t<SidePanelOpenTrigger> side_panel_trigger =
      context.GetProperty(kSidePanelOpenTriggerKey);

  ReadAnythingOpenTrigger open_trigger;
  if (IsTriggeredByOmnibox(context)) {
    open_trigger = ReadAnythingOpenTrigger::kOmniboxChip;
    // Reset the ignored count for the omnibox entrypoint because it was used.
    bwi->GetProfile()->GetPrefs()->SetInteger(
        prefs::kAccessibilityReadAnythingOmniboxChipIgnoredCount, 0);
  } else {
    open_trigger = SidePanelToReadAnythingOpenTrigger(
        static_cast<SidePanelOpenTrigger>(side_panel_trigger));
    if (open_trigger == ReadAnythingOpenTrigger::kUnknown) {
      return;
    }
  }

  ToggleUI(bwi, open_trigger);
}

// static
void ReadAnythingEntryPointController::ShowUI(
    BrowserWindowInterface* bwi,
    ReadAnythingOpenTrigger open_trigger,
    Presentation presentation) {
  if (!bwi) {
    return;
  }
  if (!IsUIShowing(bwi)) {
    base::UmaHistogramEnumeration("Accessibility.ReadAnything.ShowTriggered",
                                  open_trigger);
  }

  if (tabs::TabInterface* tab = bwi->GetActiveTabInterface()) {
    auto* controller = ReadAnythingController::From(tab);
    CHECK(controller);
    NotifyPageActionPromoUsed(bwi, open_trigger);
    switch (presentation) {
      case Presentation::kPreferred:
        controller->ShowInPreferredUI(
            base::PassKey<ReadAnythingEntryPointController>(), open_trigger);
        break;
      case Presentation::kSidePanel:
        controller->ShowInSidePanel(
            base::PassKey<ReadAnythingEntryPointController>(), open_trigger);
        break;
    }
  }
}

// static
void ReadAnythingEntryPointController::CloseUI(BrowserWindowInterface* bwi,
                                               ReadAnythingCloseReason reason) {
  if (!bwi) {
    return;
  }
  if (tabs::TabInterface* tab = bwi->GetActiveTabInterface()) {
    auto* controller = ReadAnythingController::From(tab);
    CHECK(controller);
    controller->CloseUI(base::PassKey<ReadAnythingEntryPointController>(),
                        reason);
  }
}

// static
void ReadAnythingEntryPointController::ToggleUI(
    BrowserWindowInterface* bwi,
    ReadAnythingOpenTrigger open_trigger) {
  if (!bwi) {
    return;
  }

  const bool is_opening = !IsUIShowing(bwi);
  if (is_opening) {
    base::UmaHistogramEnumeration("Accessibility.ReadAnything.ShowTriggered",
                                  open_trigger);
  }

  if (tabs::TabInterface* tab = bwi->GetActiveTabInterface()) {
    auto* controller = ReadAnythingController::From(tab);
    CHECK(controller);
    if (is_opening) {
      NotifyPageActionPromoUsed(bwi, open_trigger);
    }
    // Tell user education the keyboard shortcut was used, whether it opens or
    // closes Reading Mode.
    if (open_trigger == ReadAnythingOpenTrigger::kKeyboardShortcut) {
      if (auto* user_ed = BrowserUserEducationInterface::From(bwi)) {
        user_ed->NotifyFeaturePromoFeatureUsed(
            feature_engagement::kIPHReadingModeKeyboardShortcutFeature,
            FeaturePromoFeatureUsedAction::kClosePromoIfPresent);
      }
    }
    controller->ToggleUI(base::PassKey<ReadAnythingEntryPointController>(),
                         open_trigger);
  }
}

// static
bool ReadAnythingEntryPointController::IsUIShowing(
    BrowserWindowInterface* bwi) {
  if (!bwi) {
    return false;
  }

  auto* controller = ReadAnythingController::From(bwi->GetActiveTabInterface());
  if (!controller) {
    return false;
  }
  auto owner = controller->GetWebUiOwner();
  return owner == ReadAnythingController::WebUiOwner::kImmersiveOverlay ||
         owner == ReadAnythingController::WebUiOwner::kSidePanel;
}

// static
void ReadAnythingEntryPointController::UpdatePageActionVisibility(
    bool should_show_page_action,
    tabs::TabInterface* tab,
    base::OnceCallback<void(user_education::FeaturePromoResult promo_result)>
        show_promo_callback) {
  if (!features::IsReadAnythingOmniboxChipEnabled() || !tab) {
    return;
  }

  BrowserWindowInterface* bwi = tab->GetBrowserWindowInterface();
  if (!bwi) {
    return;
  }

  if (!tab->IsActivated()) {
    DUMP_WILL_BE_CHECK(!should_show_page_action)
        << "should_show_page_action should not be set for inactive tabs.";
  }

  page_actions::PageActionController* page_action_controller =
      page_actions::PageActionController::From(tab);
  // The action isn't registered when the window has no location bar, e.g. in
  // unit tests.
  if (!page_action_controller ||
      !page_action_controller->ActionExists(kActionSidePanelShowReadAnything)) {
    return;
  }
  auto* const user_ed = BrowserUserEducationInterface::From(bwi);

  // No need to show the button if reading mode is already open.
  if (should_show_page_action && !IsUIShowing(bwi)) {
    page_action_controller->Show(kActionSidePanelShowReadAnything);
    if (ShouldShowOmniboxChip(bwi)) {
      page_action_controller->ShowSuggestionChip(
          kActionSidePanelShowReadAnything);
    }
    if (show_promo_callback) {
      user_education::FeaturePromoParams params(
          feature_engagement::kIPHReadingModePageActionLabelFeature);
      params.show_promo_result_callback = std::move(show_promo_callback);
      user_ed->MaybeShowFeaturePromo(std::move(params));
    }
    return;
  }

  // We are hiding or not showing omnibox chip. If this tab is currently
  // active, we should abort any active feature promo for this action.
  // We skip this for background tabs because feature promo is a window-level
  // operation and could accidentally interrupt a promo for the active tab.
  if (tab->IsActivated()) {
    user_ed->AbortFeaturePromo(
        feature_engagement::kIPHReadingModePageActionLabelFeature);
  }
  page_action_controller->Hide(kActionSidePanelShowReadAnything);
}

// static
bool ReadAnythingEntryPointController::CheckIfShouldSuggestReadingModeNaive(
    BrowserWindowInterface* bwi) {
  CHECK(features::IsReadAnythingOmniboxChipEnabled());
  CHECK(bwi);

  // Don't show the omnibox entrypoint if automation is enabled, such as
  // during automated testing.
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kEnableAutomation)) {
    return false;
  }

  // Disable the omnibox on app windows, as these windows don't usually have
  // omnibox support.
  if (bwi->GetType() == BrowserWindowInterface::Type::TYPE_APP ||
      bwi->GetType() == BrowserWindowInterface::Type::TYPE_APP_POPUP) {
    LogDecision(ReadAnythingOmniboxChipDecision::kHideAppWindow);
    return false;
  }

  // Only allow HTTP(S) URLs and full-page local PDFs. Non-PDF local files are
  // not supported by Readability, and local file paths must never be sent to
  // Optimization Guide.
  tabs::TabInterface* tab = bwi->GetActiveTabInterface();
  if (!tab || !tab->GetContents()) {
    return false;
  }
  content::WebContents* contents = tab->GetContents();
  const GURL& url = contents->GetLastCommittedURL();
  const bool is_local_pdf = url.SchemeIsFile() && IsFullPagePdf(*contents);
  if (!url.SchemeIsHTTPOrHTTPS() && !is_local_pdf) {
    LogDecision(ReadAnythingOmniboxChipDecision::kHideNonHttp);
    return false;
  }

  // Don't show the omnibox entrypoint for sites that don't distill well.
  for (const char* domain : kDenyList) {
    if (url.DomainIs(domain)) {
      LogDecision(ReadAnythingOmniboxChipDecision::kHideDenyList);
      return false;
    }
  }

  return true;
}

// static
void ReadAnythingEntryPointController::RegisterForSuggestReadingMode(
    Profile* profile) {
  if (auto* optimization_guide_decider =
          OptimizationGuideKeyedServiceFactory::GetForProfile(profile)) {
    optimization_guide_decider->RegisterOptimizationTypes(
        {optimization_guide::proto::READER_MODE_ELIGIBLE});
  }
}

// static
void ReadAnythingEntryPointController::CheckIfShouldSuggestReadingMode(
    BrowserWindowInterface* bwi,
    base::OnceCallback<void(bool)> result_callback) {
  if (!features::IsReadAnythingOmniboxChipEnabled() || !bwi ||
      !CheckIfShouldSuggestReadingModeNaive(bwi)) {
    std::move(result_callback).Run(false);
    return;
  }

  check_count_++;

  // If this page is a PDF, then other heuristics will always return false.
  // But since PDFs are distilled via Screen2x, use a custom heuristic to
  // determine if the PDF will distill well with RM.
  tabs::TabInterface* tab = bwi->GetActiveTabInterface();
  if (!tab || !tab->GetContents()) {
    std::move(result_callback).Run(false);
    return;
  }
  content::WebContents* contents = tab->GetContents();
  if (IsFullPagePdf(*contents)) {
    RunPdfDistillableHeuristic(*contents, std::move(result_callback));
    return;
  }
  CHECK(contents->GetLastCommittedURL().SchemeIsHTTPOrHTTPS());

  auto* optimization_guide_decider =
      OptimizationGuideKeyedServiceFactory::GetForProfile(bwi->GetProfile());
  // If there is no optimization guide, cut straight to using Readability
  // instead, which would be used anyway after receiving the decision from the
  // optimization guide. This should only happen if the optimization guide flag
  // is explicitly disabled (it's enabled by default) or for a select few types
  // of internal profiles on ChromeOS.
  if (!optimization_guide_decider) {
    RunReadabilityHeuristic(contents, std::move(result_callback));
    return;
  }

  // The optimization guide uses the lattice article score and other info to
  // determine Reading mode eligibility.
  RunOptimizationGuide(optimization_guide_decider, bwi,
                       std::move(result_callback));
}

// static
void ReadAnythingEntryPointController::OnPageActionIgnored(
    BrowserWindowInterface* bwi) {
  if (!features::IsReadAnythingOmniboxChipEnabled() || !bwi) {
    return;
  }

  PrefService* prefs = bwi->GetProfile()->GetPrefs();
  prefs->SetInteger(prefs::kAccessibilityReadAnythingOmniboxChipIgnoredCount,
                    GetOmniboxChipIgnoredCount(prefs) + 1);
  if (!ShouldShowOmniboxChip(bwi)) {
    tabs::TabInterface* tab = bwi->GetActiveTabInterface();
    page_actions::PageActionController* page_action_controller =
        tab ? page_actions::PageActionController::From(tab) : nullptr;
    if (page_action_controller) {
      page_action_controller->HideSuggestionChip(
          kActionSidePanelShowReadAnything);
    }
  }
}

// static
int ReadAnythingEntryPointController::CheckCountForTesting() {
  return check_count_;
}

// static
void ReadAnythingEntryPointController::ResetCheckCountForTesting() {
  check_count_ = 0;
}

}  // namespace read_anything
