// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/side_panel/read_anything/read_anything_untrusted_page_handler.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/command_line.h"
#include "base/containers/map_util.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/json/json_writer.h"
#include "base/metrics/histogram_functions.h"
#include "base/types/pass_key.h"
#include "base/values.h"
#include "chrome/browser/accessibility/phrase_segmentation/dependency_parser_model_loader.h"
#include "chrome/browser/accessibility/phrase_segmentation/dependency_parser_model_loader_factory.h"
#include "chrome/browser/feedback/public/feedback_source.h"
#include "chrome/browser/feedback/show_feedback_page.h"
#include "chrome/browser/language/language_model_manager_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/readaloud/read_aloud_service.h"
#include "chrome/browser/readaloud/read_aloud_service_factory.h"
#include "chrome/browser/reader_mode/reader_mode_service_factory.h"
#include "chrome/browser/screen_ai/main_content_extraction_service_handler.h"
#include "chrome/browser/screen_ai/main_content_extraction_service_handler_factory.h"
#include "chrome/browser/speech/extension_api/tts_engine_extension_api.h"
#include "chrome/browser/translate/chrome_translate_client.h"
#include "chrome/browser/ui/read_anything/read_anything_controller.h"
#include "chrome/browser/ui/read_anything/read_anything_enums.h"
#include "chrome/browser/ui/read_anything/read_anything_prefs.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "chrome/browser/ui/webui/side_panel/read_anything/read_anything_iph_controller.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "chrome/common/extensions/extension_constants.h"
#include "chrome/common/read_anything/read_anything.mojom-shared.h"
#include "chrome/common/read_anything/read_anything.mojom.h"
#include "chrome/common/read_anything/read_anything_util.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "components/language/core/browser/language_model.h"
#include "components/language/core/browser/language_model_manager.h"
#include "components/language/core/common/locale_util.h"
#include "components/language_detection/core/constants.h"
#include "components/pdf/browser/pdf_frame_util.h"
#include "components/pdf/common/constants.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/tabs/public/tab_interface.h"
#include "components/translate/content/browser/content_translate_driver.h"
#include "components/translate/core/browser/translate_manager.h"
#include "components/translate/core/common/translate_features.h"
#include "components/web_distiller/content/browser/distiller_javascript_utils.h"
#include "components/web_distiller/content/browser/distiller_page_web_contents.h"
#include "components/web_distiller/core/distiller_page.h"
#include "components/web_distiller/core/task_tracker.h"
#include "components/web_distiller/core/web_distiller_service.h"
#include "content/public/browser/browser_accessibility_state.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/scoped_accessibility_mode.h"
#include "content/public/browser/service_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/url_constants.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_registry.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "pdf/buildflags.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "services/network/public/cpp/header_util.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/accessibility/ax_node.h"
#include "ui/accessibility/ax_node_id_forward.h"
#include "ui/accessibility/ax_role_properties.h"
#include "ui/accessibility/ax_tree.h"
#include "ui/accessibility/ax_tree_update.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(ENABLE_PDF)
#include "components/pdf/browser/pdf_document_helper.h"
#include "components/pdf/common/pdf_util.h"
#include "extensions/browser/mime_handler/mime_handler_stream_manager.h"
#include "pdf/pdf_features.h"
#endif  // BUILDFLAG(ENABLE_PDF)

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/public/cpp/session/session_controller.h"
#include "extensions/browser/process_manager.h"
using ash::language_packs::LanguagePackManager;
#else
#include "chrome/browser/component_updater/wasm_tts_engine_component_installer.h"
#include "chrome/browser/extensions/component_loader.h"
#endif

using content::TtsController;
using read_anything::mojom::ErrorCode;
using read_anything::mojom::InstallationState;
using read_anything::mojom::ReadAnythingDistillationState;
using read_anything::mojom::ReadAnythingWebUiOwner;
using read_anything::mojom::UntrustedPage;
using read_anything::mojom::UntrustedPageHandler;
using read_anything::mojom::VoicePackInstallationState;

// A helper class that orchestrates Readability page distillation using the
// WebDistillerService.
//
// It triggers distillation via StartDistillation() and implements the
// web_distiller::ViewRequestDelegate interface to receive the results.
//
// It holds a web_distiller::ViewerHandle to manage the lifetime of the active
// distillation request. Resetting or replacing this handle cancels any
// outstanding request, ensuring that only one distillation request is active
// at any given time. Once distillation completes, it forwards the resulting
// article to the enclosing ReadAnythingUntrustedPageHandler.
class ReadAnythingUntrustedPageHandler::ReadabilityDistillerDelegate
    : public web_distiller::ViewRequestDelegate {
 public:
  explicit ReadabilityDistillerDelegate(
      ReadAnythingUntrustedPageHandler* handler)
      : handler_(handler) {}
  ~ReadabilityDistillerDelegate() override = default;

  void StartDistillation(web_distiller::WebDistillerService* service,
                         content::WebContents* contents) {
    start_time_ = base::TimeTicks::Now();
    // If existing distillation request, cancel it. This removes delegate as
    // observer of previous request and allow it to observe new request.
    viewer_handle_.reset();
    const GURL& url = contents->GetLastCommittedURL();
    viewer_handle_ = service->ViewUrlIgnoreCache(
        this,
        service->CreateDefaultDistillerPageWithHandle(
            std::make_unique<web_distiller::SourcePageHandleWebContents>(
                contents, /*owned=*/false)),
        url);
  }

  // Cancels an in-flight distillation request, if any. Resetting the handle
  // removes this delegate as an observer, so OnArticleReady() is not called.
  void CancelDistillation() {
    viewer_handle_.reset();
    // Cleared so it is never attributed to a later distillation.
    start_time_ = base::TimeTicks();
  }

  // web_distiller::ViewRequestDelegate:
  void OnArticleReady(
      const web_distiller::DistilledArticleProto* article_proto) override {
    CHECK(!start_time_.is_null());
    base::UmaHistogramMediumTimes(
        "Accessibility.ReadAnything.TimeFromStartDistillationToOnArticleReady",
        base::TimeTicks::Now() - start_time_);
    handler_->ProcessDistilledArticle(article_proto);
    viewer_handle_.reset();
  }

 private:
  raw_ptr<ReadAnythingUntrustedPageHandler> handler_;
  std::unique_ptr<web_distiller::ViewerHandle> viewer_handle_;
  base::TimeTicks start_time_;
};

namespace {

// Histogram bounds for Accessibility.ReadAnything.WordsDistilledAfterOmnibox.
constexpr int kMaxWordsDistilled = 25000;
constexpr int kWordsDistilledBuckets = 100;

// All AXMode flags of kAXModeWebContentsOnly are needed. |ui::AXMode::kHTML| is
// needed for retrieveing the `aria-expanded` attribute.
// |ui::AXMode::kExtendedProperties| is needed for HTML tag, and heading level
// information. |ui::AXMode::kInlineTextBoxes| is needed for complete screen2x
// output -- if excluded, some nodes from the tree will not be identified as
// content nodes.
// TODO(crbug.com/366000250): kHTML is a heavy-handed approach as it copies all
// HTML attributes into the accessibility tree. It should be removed ASAP.
constexpr ui::AXMode kReadAnythingAXMode =
    ui::kAXModeWebContentsOnly | ui::AXMode::kHTML;

// The amount of time reading mode should wait after getting the DidStopLoading
// callback before checking if the current page is a pdf. It's possible to
// receive the callback for the page before the pdf has finished loading, which
// results in the last committed origin being invalid.
constexpr int PDF_LOAD_DELAY_MS = 1000;

// Prefix definition for logging.
constexpr char kReadAnythingPrefix[] = "Read Anything";

// Category tag for feedback reports submitted from Reading Mode.
constexpr char kFeedbackCategoryTag[] = "reading_mode";

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// chrome://whats-new renders its content in a single https://www.google.com
// child frame (see the frame-src CSP in WhatsNewUI). Reading mode distills that
// frame directly.
constexpr char kWhatsNewEmbeddedContentOrigin[] = "https://www.google.com";
#endif

#if BUILDFLAG(IS_CHROMEOS)

InstallationState GetInstallationStateFromStatusCode(
    const PackResult::StatusCode status_code) {
  switch (status_code) {
    case PackResult::StatusCode::kNotInstalled:
      return InstallationState::kNotInstalled;
    case PackResult::StatusCode::kInProgress:
      return InstallationState::kInstalling;
    case PackResult::StatusCode::kInstalled:
      return InstallationState::kInstalled;
    case PackResult::StatusCode::kUnknown:
      return InstallationState::kUnknown;
  }
}

ErrorCode GetMojoErrorFromPackError(const PackResult::ErrorCode pack_error) {
  switch (pack_error) {
    case PackResult::ErrorCode::kNone:
      return ErrorCode::kNone;
    case PackResult::ErrorCode::kOther:
      return ErrorCode::kOther;
    case PackResult::ErrorCode::kWrongId:
      return ErrorCode::kWrongId;
    case PackResult::ErrorCode::kNeedReboot:
      return ErrorCode::kNeedReboot;
    case PackResult::ErrorCode::kAllocation:
      return ErrorCode::kAllocation;
  }
}

// Called when LanguagePackManager::GetPackState is complete.
void OnGetPackStateResponse(
    base::OnceCallback<void(read_anything::mojom::VoicePackInfoPtr)> callback,
    const PackResult& pack_result) {
  // Convert the LanguagePackManager's response object into a mojo object
  read_anything::mojom::VoicePackInfoPtr voicePackInfo =
      read_anything::mojom::VoicePackInfo::New();

  if (pack_result.operation_error == PackResult::ErrorCode::kNone) {
    voicePackInfo->pack_state =
        VoicePackInstallationState::NewInstallationState(
            GetInstallationStateFromStatusCode(pack_result.pack_state));
  } else {
    voicePackInfo->pack_state = VoicePackInstallationState::NewErrorCode(
        GetMojoErrorFromPackError(pack_result.operation_error));
  }
  voicePackInfo->language = pack_result.language_code;

  std::move(callback).Run(std::move(voicePackInfo));
}

#else
constexpr char kReadingModeName[] = "Reading mode";

InstallationState GetInstallationStateFromStatusCode(
    const content::LanguageInstallStatus status_code) {
  switch (status_code) {
    case content::LanguageInstallStatus::NOT_INSTALLED:
      return InstallationState::kNotInstalled;
    case content::LanguageInstallStatus::INSTALLING:
      return InstallationState::kInstalling;
    case content::LanguageInstallStatus::INSTALLED:
      return InstallationState::kInstalled;
    case content::LanguageInstallStatus::FAILED:
    case content::LanguageInstallStatus::UNKNOWN:
      return InstallationState::kUnknown;
  }
}

EngineInstallationState GetTtsEngineInstallationState(
    extensions::ExtensionRegistry* registry) {
  if (registry->enabled_extensions().Contains(
          extension_misc::kComponentUpdaterTTSEngineExtensionId)) {
    return EngineInstallationState::kEnabled;
  }
  if (registry->disabled_extensions().Contains(
          extension_misc::kComponentUpdaterTTSEngineExtensionId)) {
    return EngineInstallationState::kDisabled;
  }
  if (registry->terminated_extensions().Contains(
          extension_misc::kComponentUpdaterTTSEngineExtensionId)) {
    return EngineInstallationState::kTerminated;
  }
  if (registry->blocked_extensions().Contains(
          extension_misc::kComponentUpdaterTTSEngineExtensionId)) {
    return EngineInstallationState::kBlocked;
  }
  if (registry->ready_extensions().Contains(
          extension_misc::kComponentUpdaterTTSEngineExtensionId)) {
    return EngineInstallationState::kReady;
  }
  if (component_updater::WasmTtsEngineComponentInstallerPolicy::
          IsWasmTTSEngineDirectorySet()) {
    return EngineInstallationState::kInstalling;
  }
  return EngineInstallationState::kUnknown;
}
#endif

constexpr std::string_view kRendererLinkRequestHistogram =
    "Accessibility.ReadAnything.RendererRequestForLinkClick.Result";
constexpr std::string_view kRendererImageRequestHistogram =
    "Accessibility.ReadAnything.RendererRequestForImageDataDownload.Result";
constexpr std::string_view kRendererScrollRequestHistogram =
    "Accessibility.ReadAnything.RendererRequestForScrollToTargetNode.Result";
constexpr std::string_view kRendererSelectionRequestHistogram =
    "Accessibility.ReadAnything.RendererRequestForSelection.Result";
constexpr std::string_view kRendererCopyRequestHistogram =
    "Accessibility.ReadAnything.RendererRequestForCopy.Result";
constexpr std::string_view kRendererCollapseSelectionRequestHistogram =
    "Accessibility.ReadAnything.RendererRequestForCollapseSelection.Result";

// The contents MIME type is fixed when the main frame commits, so this reliably
// identifies full-page PDFs before their content frame exists.
bool IsFullPagePdf(content::WebContents* contents) {
  return contents && contents->GetContentsMimeType() == pdf::kPDFMimeType;
}

bool IsPdfContents(content::WebContents* contents, bool has_pdf_observer) {
  if (!contents) {
    return false;
  }
  // With OOPIF PDF, embedded PDFs also attach a `MimeHandlerStreamManager`, so
  // also check that the tab itself is a PDF.
  return chrome_pdf::features::IsOopifPdfEnabled()
             ? IsFullPagePdf(contents) &&
                   !!extensions::mime_handler::MimeHandlerStreamManager::
                        FromWebContents(contents)
             : has_pdf_observer;
}

// Returns the frame hosting the PDF's contents, or nullptr if `contents` is
// not displaying a PDF or the frame does not exist yet. This is the frame that
// `PdfAccessibilityTree` serializes the PDF's accessibility nodes into, so its
// tree is the one holding the PDF text.
//
// With OOPIF PDF the content frame is a child of the PDF extension host, which
// is itself a child of the primary main frame; without it, the extension frame
// is the primary main frame of the guest contents. Either way the content
// frame is the child of the embedder host. This mirrors the resolution used by
// printing (printing::GetRenderFrameHostToUse) and Mahi
// (mahi::GetPDFRenderFrameHost).
content::RenderFrameHost* FindPdfContentFrame(content::WebContents* contents) {
  content::RenderFrameHost* embedder_host =
      chrome_pdf::features::IsOopifPdfEnabled()
          ? pdf_frame_util::FindFullPagePdfExtensionHost(contents)
          : contents->GetPrimaryMainFrame();
  return embedder_host ? pdf_frame_util::FindPdfChildFrame(embedder_host)
                       : nullptr;
}

// Returns whether `rfh` is a subframe of the primary page that the primary main
// frame can already script, i.e. it is same-origin with it. Opaque main frame
// origins are excluded because opaque-origin frames cannot script each other.
// file:// main frame origins are excluded because all file:// URLs share one
// url::Origin even though Blink isolates local files from each other.
bool IsSameOriginSubframe(content::RenderFrameHost* rfh,
                          content::RenderFrameHost* main_frame) {
  const url::Origin& main_origin = main_frame->GetLastCommittedOrigin();
  return rfh->GetMainFrame() == main_frame && !main_origin.opaque() &&
         main_origin.scheme() != url::kFileScheme &&
         rfh->GetLastCommittedOrigin().IsSameOriginWith(main_origin);
}

// chrome://whats-new only exists on Windows, Mac and Linux.
bool IsWhatsNewEmbeddedContentFrame(content::RenderFrameHost* rfh,
                                    content::RenderFrameHost* main_frame) {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  return rfh->GetParent() == main_frame &&
         main_frame->GetLastCommittedOrigin().IsSameOriginWith(
             GURL(chrome::kChromeUIWhatsNewURL)) &&
         rfh->GetLastCommittedOrigin().IsSameOriginWith(
             GURL(kWhatsNewEmbeddedContentOrigin));
#else
  return false;
#endif
}

// Returns whether `node` is a link that Reading Mode may click. Requiring an
// HTTP(S) URL excludes non-anchor ARIA links (e.g. <div role="link">) and
// javascript: URLs, matching ReadAnythingAppController::GetUrl().
bool IsClickableLinkNode(const ui::AXNode& node) {
  return ui::IsLink(node.GetRole()) &&
         GURL(node.GetStringAttribute(ax::mojom::StringAttribute::kUrl))
             .SchemeIsHTTPOrHTTPS();
}

// Returns the tree ID of the focused frame of `contents`, or of its primary
// main frame if no frame has focus.
ui::AXTreeID GetFocusedFrameTreeId(content::WebContents* contents) {
  content::RenderFrameHost* frame = contents->GetFocusedFrame();
  if (!frame) {
    frame = contents->GetPrimaryMainFrame();
  }
  return frame->GetAXTreeID();
}

}  // namespace

ReadAnythingWebContentsObserver::ReadAnythingWebContentsObserver(
    base::SafeRef<ReadAnythingUntrustedPageHandler> page_handler,
    content::WebContents* web_contents,
    ui::AXMode accessibility_mode)
    : page_handler_(page_handler) {
  Observe(web_contents);

  if (!web_contents) {
    return;
  }

  // Enable accessibility for the top level render frame and all descendants.
  // This causes AXTreeSerializer to reset and send accessibility events of the
  // AXTree when it is re-serialized.

  // Force a reset if web accessibility is already enabled to ensure that new
  // observers of accessibility events get the full accessibility tree from
  // scratch.
  const bool need_reset =
      web_contents->GetAccessibilityMode().has_mode(ui::AXMode::kWebContents);

  scoped_accessibility_mode_ =
      content::BrowserAccessibilityState::GetInstance()
          ->CreateScopedModeForWebContents(web_contents, accessibility_mode);

  if (need_reset) {
    web_contents->ResetAccessibility();
  }

  DidUpdateAudioMutingState(web_contents->IsAudioMuted());
}

ReadAnythingWebContentsObserver::~ReadAnythingWebContentsObserver() = default;

void ReadAnythingWebContentsObserver::AccessibilityEventReceived(
    const ui::AXUpdatesAndEvents& details) {
  page_handler_->AccessibilityEventReceived(details);
}

void ReadAnythingWebContentsObserver::PrimaryPageChanged(content::Page& page) {
  page_handler_->PrimaryPageChanged();
}

void ReadAnythingWebContentsObserver::DidStopLoading() {
  page_handler_->DidStopLoading();
}

void ReadAnythingWebContentsObserver::DidUpdateAudioMutingState(bool muted) {
  page_handler_->DidUpdateAudioMutingState(muted);
}

void ReadAnythingWebContentsObserver::WebContentsDestroyed() {
  page_handler_->WebContentsDestroyed();
}

void ReadAnythingWebContentsObserver::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  page_handler_->DidFinishNavigation(navigation_handle);
}

void ReadAnythingWebContentsObserver::RenderFrameDeleted(
    content::RenderFrameHost* render_frame_host) {
  page_handler_->RenderFrameDeleted(render_frame_host);
}

void ReadAnythingUntrustedPageHandler::MaybeUpdateImmersivePinStatus() {
  CHECK(pinned_toolbar_);
  const bool is_pinned_in_toolbar =
      pinned_toolbar_->Contains(kActionSidePanelShowReadAnything);
  if (is_pinned_in_toolbar != immersive_read_anything_pin_state_) {
    immersive_read_anything_pin_state_ = is_pinned_in_toolbar;
    page_->OnPinStatusReceived(immersive_read_anything_pin_state_);
  }
}

void ReadAnythingUntrustedPageHandler::OnActionsChanged() {
  MaybeUpdateImmersivePinStatus();
}

ReadAnythingUntrustedPageHandler::ReadAnythingUntrustedPageHandler(
    mojo::PendingRemote<UntrustedPage> page,
    mojo::PendingReceiver<UntrustedPageHandler> receiver,
    content::WebUI* web_ui,
    bool use_screen_ai_service
#if BUILDFLAG(IS_CHROMEOS)
    ,
    std::unique_ptr<ChromeOsExtensionWrapper> extension_wrapper
#endif
    )
    : profile_(Profile::FromWebUI(web_ui)),
      web_ui_(web_ui),
      receiver_(this, std::move(receiver)),
      page_(std::move(page)),
      use_screen_ai_service_(use_screen_ai_service),
#if BUILDFLAG(IS_CHROMEOS)
      extension_wrapper_(std::move(extension_wrapper)),
#endif
      // Unretained is safe because `this` owns `translate_observer_`.
      translate_observer_(
          base::BindRepeating(
              &ReadAnythingUntrustedPageHandler::SetLanguageCode,
              base::Unretained(this)),
          base::BindRepeating(
              &ReadAnythingUntrustedPageHandler::SendTranslationState,
              base::Unretained(this)),
          base::BindRepeating(
              &ReadAnythingUntrustedPageHandler::SendTranslationFailed,
              base::Unretained(this))) {
  ax_action_handler_observer_.Observe(
      ui::AXActionHandlerRegistry::GetInstance());

#if !BUILDFLAG(IS_CHROMEOS)
  content::TtsController::GetInstance()->AddUpdateLanguageStatusDelegate(this);

  extensions::ExtensionRegistry::Get(profile_)->AddObserver(this);
#else
  extension_wrapper_->ActivateSpeechEngine(profile_);
#endif
  read_anything_controller_ =
      ReadAnythingControllerGlue::FromWebContents(web_ui_->GetWebContents())
          ->controller();
  CHECK(read_anything_controller_);
  read_anything_controller_->AddObserver(this);
  tab_ = read_anything_controller_->tab();
  iph_controller_ =
      std::make_unique<ReadAnythingIphController>(read_anything_controller_);
  pinned_toolbar_ = PinnedToolbarActionsModel::Get(Profile::FromWebUI(web_ui));
  pinned_toolbar_actions_observation_.Observe(pinned_toolbar_);
  MaybeUpdateImmersivePinStatus();

  tab_discard_subscription_ = tab_->RegisterWillDiscardContents(
      base::BindRepeating(&ReadAnythingUntrustedPageHandler::OnTabDiscarded,
                          weak_factory_.GetWeakPtr()));
  tab_detach_subscription_ = tab_->RegisterWillDetach(
      base::BindRepeating(&ReadAnythingUntrustedPageHandler::OnTabWillDetach,
                          weak_factory_.GetWeakPtr()));

  RestoreSettingsFromPrefs();

  // Get user's default language to check for compatible fonts.
  language::LanguageModel* language_model =
      LanguageModelManagerFactory::GetForBrowserContext(profile_)
          ->GetPrimaryModel();
  std::string prefs_lang = language_model->GetLanguages().front().lang_code;
  prefs_lang = language::ExtractBaseLanguage(prefs_lang);
  SetDefaultLanguageCode(prefs_lang);

  if (use_screen_ai_service_) {
    screen_ai::MainContentExtractionServiceHandlerFactory::GetForBrowserContext(
        profile_)
        ->GetServiceStateAsync(base::BindOnce(
            &ReadAnythingUntrustedPageHandler::OnScreenAIServiceInitialized,
            weak_factory_.GetWeakPtr()));
  }

  if (features::IsReadAnythingWithReadabilityEnabled()) {
    // Set the JavaScript world ID.
    if (!web_distiller::DistillerJavaScriptWorldIdIsSet()) {
      web_distiller::SetDistillerJavaScriptWorldId(
          ISOLATED_WORLD_ID_CHROME_INTERNAL);
    }

    distiller_delegate_ = std::make_unique<ReadabilityDistillerDelegate>(this);
  }

  // Enable accessibility for the top level render frame and all descendants.
  // This causes AXTreeSerializer to reset and send accessibility events of
  // the AXTree when it is re-serialized.
  main_observer_ = std::make_unique<ReadAnythingWebContentsObserver>(
      weak_factory_.GetSafeRef(), tab_->GetContents(), kReadAnythingAXMode);
  SetUpPdfObserver();
  OnActiveAXTreeIDChanged();

#if BUILDFLAG(IS_CHROMEOS)
  auto* session_controller = ash::SessionController::Get();
  if (session_controller) {
    session_controller->AddObserver(this);
  }
#endif
}

ReadAnythingUntrustedPageHandler::~ReadAnythingUntrustedPageHandler() {
  if (listen_to_this_page_playback_state_ !=
      ListenToThisPagePlaybackMetricState::kInactive) {
    RecordListenToThisPagePlaybackMetric(/*successful_playback=*/false);
  }
  OnReadAloudAudioStateChange(false);
#if !BUILDFLAG(IS_CHROMEOS)
  content::TtsController::GetInstance()->RemoveUpdateLanguageStatusDelegate(
      this);
  extensions::ExtensionRegistry::Get(profile_)->RemoveObserver(this);
#endif
  translate_observer_.Reset();
  main_observer_.reset();
  pdf_observer_.reset();
  LogTextStyle();

  if (read_anything_controller_) {
    read_anything_controller_->RemoveObserver(this);
  }

#if BUILDFLAG(IS_CHROMEOS)
  auto* session_controller = ash::SessionController::Get();
  if (session_controller) {
    session_controller->RemoveObserver(this);
  }
  extension_wrapper_->ReleaseSpeechEngine(profile_);
  extension_wrapper_.reset();
#endif
}

void ReadAnythingUntrustedPageHandler::PrimaryPageChanged() {
  if (listen_to_this_page_playback_state_ !=
      ListenToThisPagePlaybackMetricState::kInactive) {
    RecordListenToThisPagePlaybackMetric(/*successful_playback=*/false);
  }
  SetUpPdfObserver();
  OnActiveAXTreeIDChanged();
}

void ReadAnythingUntrustedPageHandler::DidStopLoading() {
  // It's possible for the value of GetLastCommittedOrigin to be invalid when
  // DidStopLoading is first received, but because of how rapidly the last
  // committed origin changes, reading mode would never receive the correct
  // callback from WebContentsObserver, even if it listened for
  // LastCommittedOrigin change events. Therefore, if the main page is not
  // recognized as a pdf after the page finishes loading, check again after
  // a small delay. This will allow PDFs to be more reliably distilled when
  // they're opened while reading mode is already opened.
  if (!CheckForPdfContentFrame()) {
    timer_.Start(
        FROM_HERE, base::Milliseconds(PDF_LOAD_DELAY_MS),
        base::BindOnce(
            base::IgnoreResult(
                &ReadAnythingUntrustedPageHandler::CheckForPdfContentFrame),
            base::Unretained(this)));
  }
}

bool ReadAnythingUntrustedPageHandler::CheckForPdfContentFrame() {
  // The PDF content frame may not exist yet when PrimaryPageChanged() runs.
  // If it has since appeared, notify the page of the PDF tree.
  if (!is_pdf_with_frame_) {
    SetUpPdfObserver();
    CheckIfActiveAXTreeChangedToPdf();
  }
  return is_pdf_with_frame_;
}

void ReadAnythingUntrustedPageHandler::DidUpdateAudioMutingState(bool muted) {
  page_->OnTabMuteStateChange(muted);
}

bool ReadAnythingUntrustedPageHandler::AreInnerContentsPdfContent(
    std::vector<content::WebContents*> inner_contents) {
#if BUILDFLAG(ENABLE_PDF)
  return inner_contents.size() == 1 &&
         IsPdfExtensionOrigin(inner_contents[0]
                                  ->GetPrimaryMainFrame()
                                  ->GetLastCommittedOrigin());
#else
  return false;
#endif
}

bool ReadAnythingUntrustedPageHandler::IsGoogleDocs(const GURL& url) const {
  return url.SchemeIsHTTPOrHTTPS() &&
         (url.DomainIs("docs.google.com") ||
          url.DomainIs("docs.sandbox.google.com")) &&
         url.GetPath().starts_with("/document");
}

void ReadAnythingUntrustedPageHandler::WebContentsDestroyed() {
  translate_observer_.Reset();
  audible_closure_.RunAndReset();
}

void ReadAnythingUntrustedPageHandler::AccessibilityEventReceived(
    const ui::AXUpdatesAndEvents& details) {
  // Only forward accessibility data for frames that Reading Mode distills.
  if (!IsObservingTree(details.ax_tree_id)) {
    DVLOG(2) << "Dropping accessibility event for tree " << details.ax_tree_id;
    return;
  }
  forwarded_tree_ids_.insert(details.ax_tree_id);
  UpdateObservedTree(details);
  page_->AccessibilityEventReceived(details.ax_tree_id, details.updates,
                                    details.events);
}

///////////////////////////////////////////////////////////////////////////////
// ui::AXActionHandlerObserver:
///////////////////////////////////////////////////////////////////////////////

void ReadAnythingUntrustedPageHandler::TreeRemoved(ui::AXTreeID ax_tree_id) {
  // The registry reports removals for every tree in the browser; only tell the
  // renderer about trees it was sent.
  if (forwarded_tree_ids_.erase(ax_tree_id)) {
    observed_trees_.erase(ax_tree_id);
    page_->OnAXTreeDestroyed(ax_tree_id);
  }
}

///////////////////////////////////////////////////////////////////////////////
// read_anything::mojom::UntrustedPageHandler:
///////////////////////////////////////////////////////////////////////////////

void ReadAnythingUntrustedPageHandler::GetDependencyParserModel(
    GetDependencyParserModelCallback callback) {
  if (!features::IsReadAnythingReadAloudPhraseHighlightingEnabled()) {
    std::move(callback).Run(base::File());
    return;
  }

  DependencyParserModelLoader* loader =
      DependencyParserModelLoaderFactory::GetForProfile(profile_);
  if (!loader) {
    std::move(callback).Run(base::File());
    return;
  }

  // If the model file is unavailable, request the dependency parser loader to
  // notify this instance when it becomes available. The two-step process is to
  // ensure that the model file and callback lifetimes are carefully managed, so
  // they are not freed without being handled on the appropriate thread,
  // particularly for the model file.
  // TODO(b/339037155): Investigate the feasibility of moving this logic into
  // the dependency parser model loader.
  if (!loader->IsModelAvailable()) {
    loader->NotifyOnModelFileAvailable(
        base::BindOnce(&ReadAnythingUntrustedPageHandler::
                           OnDependencyParserModelFileAvailabilityChanged,
                       weak_factory_.GetWeakPtr(), std::move(callback)));
    return;
  }

  OnDependencyParserModelFileAvailabilityChanged(std::move(callback), true);
}

#if !BUILDFLAG(IS_CHROMEOS)
void ReadAnythingUntrustedPageHandler::OnUpdateLanguageStatus(
    content::BrowserContext* browser_context,
    const std::string& language,
    content::LanguageInstallStatus install_status,
    const std::string& error) {
  // Language status is profile-dependent so only send the update if the status
  // is for this profile. Primary off-the-record profiles with regular parents
  // (such as Incognito or Enterprise Isolated Mode) download the language to
  // the main profile, so we need to always send the language updates for them.
  // Guest profiles don't have matching IDs, so if this profile is a guest and
  // the profile sending the language status is a guest, then we do send the
  // status update.
  Profile* statusProfile = Profile::FromBrowserContext(browser_context);
  const bool shouldSendGuestStatus =
      statusProfile->IsGuestSession() && profile_->IsGuestSession();
  if (!shouldSendGuestStatus &&
      !profile_->IsPrimaryOTRProfileWithRegularParent() &&
      statusProfile->UniqueToken() != profile_->UniqueToken()) {
    return;
  }
  auto voicePackInfo = read_anything::mojom::VoicePackInfo::New();
  voicePackInfo->language = language;
  voicePackInfo->pack_state = VoicePackInstallationState::NewInstallationState(
      GetInstallationStateFromStatusCode(install_status));
  OnGetVoicePackInfo(std::move(voicePackInfo));
}

void ReadAnythingUntrustedPageHandler::OnExtensionReady(
    content::BrowserContext* browser_context,
    const extensions::Extension* extension) {
  const auto& extensionId =
      extension_misc::kComponentUpdaterTTSEngineExtensionId;
  if (extension->id() != extensionId) {
    return;
  }
  VLOG(1) << "TTS component extension ready";
  page_->OnTtsEngineInstalled();
}

#else

// Called when LanguagePackManager::InstallPack is complete.
void ReadAnythingUntrustedPageHandler::OnInstallPackResponse(
    const PackResult& pack_result) {
  // Convert the LanguagePackManager's response object into a mojo object
  read_anything::mojom::VoicePackInfoPtr voicePackInfo =
      read_anything::mojom::VoicePackInfo::New();

  // TODO(crbug.com/40927698): Investigate the fact that VoicePackManager
  // doesn't return the expected pack_state. Even when a voice is unavailable
  // and not installed, it responds "INSTALLED" in the InstallVoicePackCallback.
  // So we probably need to rely on GetVoicePackInfo for the pack_state.
  if (pack_result.operation_error == PackResult::ErrorCode::kNone) {
    LanguageRequest request;
    request.language = pack_result.language_code;
    request.type = LanguageRequestType::kInfo;
    // Put this request at the front since it's a continuation of the current
    // request.
    queued_language_requests_.emplace_front(request);
    has_pending_language_request_ = false;
    SendNextLanguageRequest();
    return;
  }

  voicePackInfo->pack_state = VoicePackInstallationState::NewErrorCode(
      GetMojoErrorFromPackError(pack_result.operation_error));
  voicePackInfo->language = pack_result.language_code;
  OnGetVoicePackInfo(std::move(voicePackInfo));
}

void ReadAnythingUntrustedPageHandler::SendOrQueueLanguageRequest(
    LanguageRequest request) {
  queued_language_requests_.emplace_back(request);
  if (!has_pending_language_request_) {
    SendNextLanguageRequest();
  }
}

void ReadAnythingUntrustedPageHandler::SendNextLanguageRequest() {
  // If we're already waiting for a response for another language, do nothing.
  // The next language will be queued up once this one is complete.
  if (has_pending_language_request_ || queued_language_requests_.empty()) {
    return;
  }

  // Otherwise send the corresponding request for the next language in the
  // queue. The pending language will be cleared once we receive the response
  // in OnGetVoicePackInfo.
  has_pending_language_request_ = true;
  LanguageRequest request = queued_language_requests_.front();
  queued_language_requests_.pop_front();
  if (request.type == LanguageRequestType::kInfo) {
    extension_wrapper_->RequestLanguageInfo(
        request.language,
        base::BindOnce(
            &OnGetPackStateResponse,
            base::BindOnce(
                &ReadAnythingUntrustedPageHandler::OnGetVoicePackInfo,
                weak_factory_.GetWeakPtr())));
  } else if (request.type == LanguageRequestType::kInstall) {
    extension_wrapper_->RequestLanguageInstall(
        request.language,
        base::BindOnce(&ReadAnythingUntrustedPageHandler::OnInstallPackResponse,
                       weak_factory_.GetWeakPtr()));
  }
}
#endif

void ReadAnythingUntrustedPageHandler::OnDistillationStateChanged(
    read_anything::mojom::ReadAnythingDistillationState new_state) {
  // Distillation state transitions to kNotAttempted are only valid during
  // initialization (i.e. when the current state is kUndefined).
  if (distillation_state_ !=
          read_anything::mojom::ReadAnythingDistillationState::kUndefined &&
      new_state ==
          read_anything::mojom::ReadAnythingDistillationState::kNotAttempted) {
    mojo::ReportBadMessage("Invalid distillation state transition");
    return;
  }

  // Distillation state transitions to kUndefined are not valid, regardless of
  // what the current state is.
  if (new_state ==
      read_anything::mojom::ReadAnythingDistillationState::kUndefined) {
    mojo::ReportBadMessage("Invalid distillation state transition");
    return;
  }

  distillation_state_ = new_state;
  // Update IPH before ReadAnythingController, which moves Reading Mode from
  // immersive to the side panel when the page is empty.
  iph_controller_->OnDistillationStateChanged(new_state);
  CHECK(read_anything_controller_);
  read_anything_controller_->OnEmptyStateChanged(
      new_state == ReadAnythingDistillationState::kDistillationEmpty);

  // Translate only once the content is distilled, so that the translation
  // applies to the content shown in Reading Mode.
  if (new_state == read_anything::mojom::ReadAnythingDistillationState::
                       kDistillationWithContent) {
    if (translate::ContentTranslateDriver* driver = GetPdfTranslateDriver()) {
      // Re-translate newly distilled PDF content if the PDF is already
      // translated; no-op if a translation is waiting to start below.
      driver->MaybeRetranslatePdf();
    }
    MaybeTriggerPendingPdfTranslation();
  }
}

void ReadAnythingUntrustedPageHandler::OnGetVoicePackInfo(
    read_anything::mojom::VoicePackInfoPtr info) {
#if BUILDFLAG(IS_CHROMEOS)
  has_pending_language_request_ = false;
  if (!queued_language_requests_.empty()) {
    SendNextLanguageRequest();
  }
#endif
  page_->OnGetVoicePackInfo(std::move(info));
}

void ReadAnythingUntrustedPageHandler::GetVoicePackInfo(
    const std::string& language) {
#if BUILDFLAG(IS_CHROMEOS)
  LanguageRequest request;
  request.language = language;
  request.type = LanguageRequestType::kInfo;
  SendOrQueueLanguageRequest(request);
#else
  TtsController::GetInstance()->LanguageStatusRequest(
      profile_, language, kReadingModeName,
      static_cast<int>(tts_engine_events::TtsClientSource::CHROMEFEATURE));
#endif
}

void ReadAnythingUntrustedPageHandler::InstallVoicePack(
    const std::string& language) {
#if BUILDFLAG(IS_CHROMEOS)
  LanguageRequest request;
  request.language = language;
  request.type = LanguageRequestType::kInstall;
  SendOrQueueLanguageRequest(request);
#else
  TtsController::GetInstance()->InstallLanguageRequest(
      profile_, language, kReadingModeName,
      static_cast<int>(tts_engine_events::TtsClientSource::CHROMEFEATURE));
#endif
}

void ReadAnythingUntrustedPageHandler::UninstallVoice(
    const std::string& language) {
#if !BUILDFLAG(IS_CHROMEOS)
  TtsController::GetInstance()->UninstallLanguageRequest(
      profile_, language, kReadingModeName,
      static_cast<int>(tts_engine_events::TtsClientSource::CHROMEFEATURE),
      /*uninstall_immediately=*/false);
#endif
}

void ReadAnythingUntrustedPageHandler::OnCopy() {
  if (!HasTransientUserActivation()) {
    VLOG(1) << "OnCopy failed with no transient user activation";
    return;
  }

  content::WebContents* contents = tab_->GetContents();
  if (!contents || !CheckAndRecordRendererRequestAllowed(
                       GetFocusedFrameTreeId(contents),
                       kRendererCopyRequestHistogram, "copy")) {
    return;
  }
  contents->Copy();
}

content::WebContents* ReadAnythingUntrustedPageHandler::GetWebContents() const {
  // Target the PDF observer's WebContents if available instead of the outer
  // container frame.
  if (pdf_observer_ != nullptr) {
    return pdf_observer_->web_contents();
  }
  if (main_observer_ != nullptr) {
    return main_observer_->web_contents();
  }
  return nullptr;
}

bool ReadAnythingUntrustedPageHandler::IsObservingTree(
    const ui::AXTreeID& tree_id) const {
  content::RenderFrameHost* rfh =
      content::RenderFrameHost::FromAXTreeID(tree_id);
  if (!rfh) {
    return false;
  }

  content::WebContents* contents = GetWebContents();

  if (!contents) {
    return false;
  }

  if (!IsPdfContents(contents, !!pdf_observer_)) {
    // `contents` is the main observed contents here.
    content::RenderFrameHost* main_frame = contents->GetPrimaryMainFrame();
    return rfh == main_frame || IsSameOriginSubframe(rfh, main_frame) ||
           IsWhatsNewEmbeddedContentFrame(rfh, main_frame);
  }

  content::RenderFrameHost* pdf_rfh =
      chrome_pdf::features::IsOopifPdfEnabled()
          ? pdf_frame_util::FindFullPagePdfExtensionHost(contents)
          : pdf_frame_util::FindPdfChildFrame(contents->GetPrimaryMainFrame());
  if (!pdf_rfh) {
    return false;
  }
  if (rfh == pdf_rfh) {
    return true;
  }

  // For OOPIF PDFs, `pdf_rfh` is the extension host, while PDF content lives
  // in its child frame. Accept both so requests targeting either the extension
  // host or the content frame succeed.
  return chrome_pdf::features::IsOopifPdfEnabled() &&
         rfh == pdf_frame_util::FindPdfChildFrame(pdf_rfh);
}

bool ReadAnythingUntrustedPageHandler::AreActionsAllowedInTree(
    const ui::AXTreeID& tree_id) const {
  content::RenderFrameHost* rfh =
      content::RenderFrameHost::FromAXTreeID(tree_id);
  if (!rfh || rfh->IsErrorDocument()) {
    return false;
  }

  content::WebContents* contents = GetWebContents();
  return IsPdfContents(contents, !!pdf_observer_) ||
         rfh->GetLastCommittedURL().SchemeIsHTTPOrHTTPS();
}

bool ReadAnythingUntrustedPageHandler::CheckAndRecordRendererRequestAllowed(
    const ui::AXTreeID& tree_id,
    std::string_view histogram_name,
    std::string_view request_name,
    std::optional<ui::AXNodeID> link_node_id) const {
  if (!IsObservingTree(tree_id)) {
    base::UmaHistogramEnumeration(
        histogram_name, ReadAnythingRendererRequestResult::kNotObservedTree);
    VLOG(1) << "Received " << request_name << " request for tree_id " << tree_id
            << " which is not currently being observed";
    return false;
  }

  if (!AreActionsAllowedInTree(tree_id)) {
    base::UmaHistogramEnumeration(
        histogram_name,
        ReadAnythingRendererRequestResult::kDisallowedActionOnPageType);
    VLOG(1) << "Ignoring " << request_name
            << " request on non-HTTP/HTTPS frame";
    return false;
  }

  if (link_node_id.has_value() &&
      !IsAllowedLinkNode(tree_id, link_node_id.value())) {
    base::UmaHistogramEnumeration(
        histogram_name,
        ReadAnythingRendererRequestResult::kDisallowedActionOnNode);
    VLOG(1) << "Ignoring " << request_name << " request on disallowed node";
    return false;
  }

  base::UmaHistogramEnumeration(histogram_name,
                                ReadAnythingRendererRequestResult::kAllowed);
  return true;
}

void ReadAnythingUntrustedPageHandler::UpdateObservedTree(
    const ui::AXUpdatesAndEvents& details) {
  std::unique_ptr<ui::AXTree>& tree = observed_trees_[details.ax_tree_id];
  if (!tree) {
    tree = std::make_unique<ui::AXTree>();
  }
  for (const ui::AXTreeUpdate& update : details.updates) {
    if (!tree->Unserialize(update)) {
      // Link clicks in this tree are rejected until it is sent again in full.
      VLOG(1) << "Failed to apply accessibility update: " << tree->error();
      observed_trees_.erase(details.ax_tree_id);
      return;
    }
  }
}

bool ReadAnythingUntrustedPageHandler::IsAllowedLinkNode(
    const ui::AXTreeID& tree_id,
    ui::AXNodeID node_id) const {
  const std::unique_ptr<ui::AXTree>* tree =
      base::FindOrNull(observed_trees_, tree_id);
  if (!tree) {
    return false;
  }
  const ui::AXNode* node = (*tree)->GetFromId(node_id);
  return node && IsClickableLinkNode(*node);
}

void ReadAnythingUntrustedPageHandler::OnLineSpaceChange(
    read_anything::mojom::LineSpacing line_spacing) {
  profile_->GetPrefs()->SetInteger(prefs::kAccessibilityReadAnythingLineSpacing,
                                   std::to_underlying(line_spacing));
}

void ReadAnythingUntrustedPageHandler::OnLetterSpaceChange(
    read_anything::mojom::LetterSpacing letter_spacing) {
  profile_->GetPrefs()->SetInteger(
      prefs::kAccessibilityReadAnythingLetterSpacing,
      std::to_underlying(letter_spacing));
}
void ReadAnythingUntrustedPageHandler::OnFontChange(const std::string& font) {
  profile_->GetPrefs()->SetString(prefs::kAccessibilityReadAnythingFontName,
                                  font);
}

void ReadAnythingUntrustedPageHandler::OnFontSizeChange(double font_size) {
  profile_->GetPrefs()->SetDouble(prefs::kAccessibilityReadAnythingFontScale,
                                  AdjustFontScale(font_size, 0));
}

void ReadAnythingUntrustedPageHandler::OnLinksEnabledChanged(bool enabled) {
  profile_->GetPrefs()->SetBoolean(
      prefs::kAccessibilityReadAnythingLinksEnabled, enabled);
}

void ReadAnythingUntrustedPageHandler::OnTranslationRequested() {
  if (!features::IsReadAnythingTranslateEntryPointEnabled()) {
    mojo::ReportBadMessage("Translate entry point not enabled");
    return;
  }

  // Translating the tab also translates the content displayed in reading mode:
  // while reading mode is open, ContentTranslateDriver dispatches the
  // translation to both the tab's and the side panel's TranslateAgent. See
  // ContentTranslateDriver::GetTranslateAgents().
  content::WebContents* main_contents = tab_->GetContents();
  if (!main_contents) {
    return;
  }

  ChromeTranslateClient* translate_client =
      ChromeTranslateClient::FromWebContents(main_contents);
  if (!translate_client) {
    return;
  }

  translate::TranslateManager* translate_manager =
      translate_client->GetTranslateManager();
  if (!translate_manager) {
    return;
  }

  translate_manager->ShowTranslateUI(/*auto_translate=*/true,
                                     /*triggered_from_menu=*/true);
}

void ReadAnythingUntrustedPageHandler::OnSendFeedback() {
  if (!features::IsReadAnythingSendFeedbackEnabled()) {
    receiver_.ReportBadMessage("Send feedback entry point not enabled");
    return;
  }

  if (!HasTransientUserActivation()) {
    return;
  }

  if (!tab_->IsActivated() || !tab_->GetBrowserWindowInterface()) {
    return;
  }

  // Hide the send feedback entry point when feedback is disabled by policy.
  if (!chrome::CanShowFeedback(profile_)) {
    return;
  }

  PrefService* prefs = profile_->GetPrefs();
  // Use IsPdfContents() rather than `is_pdf_with_frame_` so that feedback
  // reports still log `is_pdf` as true when a PDF is open but its content
  // frame failed to load or distill.
  base::DictValue diagnostics =
      base::DictValue()
          .Set("presentation_state",
               std::to_underlying(
                   read_anything_controller_->GetWebUiOwner().value()))
          .Set("distillation_state", std::to_underlying(distillation_state_))
          .Set("is_pdf", IsPdfContents(GetWebContents(), !!pdf_observer_))
          .Set("font_name",
               prefs->GetString(prefs::kAccessibilityReadAnythingFontName))
          .Set("font_scale",
               prefs->GetDouble(prefs::kAccessibilityReadAnythingFontScale))
          .Set("color_theme",
               prefs->GetInteger(prefs::kAccessibilityReadAnythingColorInfo))
          .Set("line_spacing",
               prefs->GetInteger(prefs::kAccessibilityReadAnythingLineSpacing))
          .Set(
              "letter_spacing",
              prefs->GetInteger(prefs::kAccessibilityReadAnythingLetterSpacing))
          .Set("links_enabled",
               prefs->GetBoolean(prefs::kAccessibilityReadAnythingLinksEnabled))
          .Set(
              "images_enabled",
              prefs->GetBoolean(prefs::kAccessibilityReadAnythingImagesEnabled))
          .Set("line_focus",
               prefs->GetInteger(prefs::kAccessibilityReadAnythingLineFocus))
          .Set("speech_rate",
               prefs->GetDouble(prefs::kAccessibilityReadAnythingSpeechRate))
          .Set("highlight_granularity",
               prefs->GetInteger(
                   prefs::kAccessibilityReadAnythingHighlightGranularity));
#if !BUILDFLAG(IS_CHROMEOS)
  diagnostics.Set("tts_engine_state",
                  std::to_underlying(GetTtsEngineInstallationState(
                      extensions::ExtensionRegistry::Get(profile_))));
#endif

  std::string extra_diagnostics = base::WriteJson(diagnostics).value_or("");

  chrome::ShowFeedbackPage(
      tab_->GetBrowserWindowInterface(), feedback::kFeedbackSourceReadingMode,
      /*description_template=*/std::string(),
      /*description_placeholder_text=*/
      l10n_util::GetStringUTF8(IDS_READING_MODE_FEEDBACK_PLACEHOLDER),
      /*category_tag=*/kFeedbackCategoryTag, extra_diagnostics);
}

void ReadAnythingUntrustedPageHandler::OnImagesEnabledChanged(bool enabled) {
  profile_->GetPrefs()->SetBoolean(
      prefs::kAccessibilityReadAnythingImagesEnabled, enabled);
}

void ReadAnythingUntrustedPageHandler::OnColorChange(
    read_anything::mojom::Colors color) {
  profile_->GetPrefs()->SetInteger(prefs::kAccessibilityReadAnythingColorInfo,
                                   std::to_underlying(color));
}

void ReadAnythingUntrustedPageHandler::OnSpeechRateChange(double rate) {
  profile_->GetPrefs()->SetDouble(prefs::kAccessibilityReadAnythingSpeechRate,
                                  rate);
}
void ReadAnythingUntrustedPageHandler::OnVoiceChange(const std::string& voice,
                                                     const std::string& lang) {
  PrefService* prefs = profile_->GetPrefs();
  ScopedDictPrefUpdate update(prefs,
                              prefs::kAccessibilityReadAnythingVoiceName);
  update->Set(lang, voice);
}

void ReadAnythingUntrustedPageHandler::OnLanguagePrefChange(
    const std::string& lang,
    bool enabled) {
  PrefService* prefs = profile_->GetPrefs();
  ScopedListPrefUpdate update(
      prefs, prefs::kAccessibilityReadAnythingLanguagesEnabled);
  if (enabled) {
    if (!update.Get().contains(lang)) {
      update->Append(lang);
    }
  } else {
    update->EraseValue(base::Value(lang));
  }
}

void ReadAnythingUntrustedPageHandler::OnHighlightGranularityChanged(
    read_anything::mojom::HighlightGranularity granularity) {
  profile_->GetPrefs()->SetInteger(
      prefs::kAccessibilityReadAnythingHighlightGranularity,
      static_cast<size_t>(granularity));
}

void ReadAnythingUntrustedPageHandler::OnLineFocusChanged(
    read_anything::mojom::LineFocus current_line_focus,
    read_anything::mojom::LineFocus last_non_disabled_line_focus) {
  profile_->GetPrefs()->SetInteger(prefs::kAccessibilityReadAnythingLineFocus,
                                   static_cast<size_t>(current_line_focus));
  profile_->GetPrefs()->SetInteger(
      prefs::kAccessibilityReadAnythingLastNonDisabledLineFocus,
      static_cast<size_t>(last_non_disabled_line_focus));

  if (current_line_focus == read_anything::mojom::LineFocus::kOff) {
    return;
  }

  iph_controller_->OnLineFocusTurnedOn();
}

void ReadAnythingUntrustedPageHandler::OnAiPlaybackStateChanged(bool enabled) {
  iph_controller_->OnAiPlaybackStateChanged(enabled);
}

void ReadAnythingUntrustedPageHandler::OnAiPlaybackFeedback(
    read_anything::mojom::AiPlaybackFeedbackPtr feedback) {
  using Service = readaloud::ReadAloudService;
  Service::FeedbackType feedback_type = Service::FeedbackType::kPositive;
  std::vector<Service::NegativeFeedbackReason> service_reasons;
  switch (feedback->which()) {
    case read_anything::mojom::AiPlaybackFeedback::Tag::kPositive:
      feedback_type = Service::FeedbackType::kPositive;
      break;
    case read_anything::mojom::AiPlaybackFeedback::Tag::kNegative: {
      feedback_type = Service::FeedbackType::kNegative;
      const auto& reasons = feedback->get_negative();
      // LINT.IfChange(AiPlaybackNegativeFeedbackReasons)
      if (reasons->not_factually_correct) {
        service_reasons.push_back(
            Service::NegativeFeedbackReason::kNotFactuallyCorrect);
      }
      if (reasons->bad_voice) {
        service_reasons.push_back(Service::NegativeFeedbackReason::kBadVoice);
      }
      if (reasons->not_engaging) {
        service_reasons.push_back(
            Service::NegativeFeedbackReason::kNotEngaging);
      }
      if (reasons->offensive_content) {
        service_reasons.push_back(
            Service::NegativeFeedbackReason::kOffensiveContent);
      }
      if (reasons->technical_issue) {
        service_reasons.push_back(
            Service::NegativeFeedbackReason::kTechnicalIssue);
      }
      // LINT.ThenChange(//chrome/common/read_anything/read_anything.mojom:AiPlaybackNegativeFeedbackReasons)
      if (service_reasons.empty()) {
        receiver_.ReportBadMessage("AI Playback feedback has no reasons");
        return;
      }
      break;
    }
  }

  content::WebContents* contents = tab_->GetContents();
  if (!contents || !chrome::CanSubmitFeedback(profile_)) {
    return;
  }
  // TODO(b/584339399): No-op until ReadAloudService playback is wired on
  // desktop.
  Service* service =
      readaloud::ReadAloudServiceFactory::GetForProfileIfExists(profile_);
  if (!service) {
    return;
  }
  // Feedback uploads without a confirmation dialog; consume activation so a
  // compromised renderer cannot send multiple IPCs from one click's window.
  if (!ConsumeTransientUserActivation()) {
    return;
  }
  if (!service->SendAiPlaybackFeedback(
          contents, Service::AiPlaybackFeedbackSurface::kDesktopReadingMode,
          feedback_type, service_reasons)) {
    return;
  }
  // Resolve via `read_anything_controller_` (cleared on tab destruction) and
  // require an active tab so background panels cannot preempt the browser
  // window's active toast.
  tabs::TabInterface* tab =
      read_anything_controller_ ? read_anything_controller_->tab() : nullptr;
  if (!tab || !tab->IsActivated()) {
    return;
  }
  if (ToastController* toast_controller =
          ToastController::MaybeGetForTabInterface(tab)) {
    toast_controller->MaybeShowToast(
        ToastParams(ToastId::kReadAnythingAiPlaybackFeedback));
  }
}

void ReadAnythingUntrustedPageHandler::UpdateForListenToThisPage(
    bool& playing) {
  if (playing) {
    if (listen_to_this_page_playback_state_ ==
        ListenToThisPagePlaybackMetricState::kWaitingForAudioStart) {
      listen_to_this_page_playback_state_ =
          ListenToThisPagePlaybackMetricState::kWaitingForSustainedPlayback;
      listen_to_this_page_playback_timer_.Start(
          FROM_HERE, kListenToThisPagePlaybackSustainedDuration,
          base::BindOnce(&ReadAnythingUntrustedPageHandler::
                             RecordListenToThisPagePlaybackMetric,
                         base::Unretained(this),
                         /*successful_playback=*/true));
    }
  } else {
    if (listen_to_this_page_playback_state_ ==
        ListenToThisPagePlaybackMetricState::kWaitingForSustainedPlayback) {
      RecordListenToThisPagePlaybackMetric(/*successful_playback=*/false);
    }
  }
}

void ReadAnythingUntrustedPageHandler::OnReadAloudAudioStateChange(
    bool playing) {
  if (features::IsReadAnythingImprovedUiEnabled()) {
    UpdateForListenToThisPage(playing);
  }
  // Show the tab audio icon when read aloud is playing, and hide it when it
  // stops playing.
  content::WebContents* contents = GetWebContents();
  if (contents) {
    if (playing) {
      audible_closure_ = contents->MarkAudible();
    } else {
      audible_closure_.RunAndReset();
    }
  }
}

void ReadAnythingUntrustedPageHandler::OnLinkClicked(
    const ui::AXTreeID& target_tree_id,
    ui::AXNodeID target_node_id) {
  if (!HasTransientUserActivation()) {
    VLOG(1) << "OnLinkClicked failed with no transient user activation";
    return;
  }

  if (!CheckAndRecordRendererRequestAllowed(target_tree_id,
                                            kRendererLinkRequestHistogram,
                                            "link click", target_node_id)) {
    return;
  }

  if (!ui::IsValidAXNodeIDFromRenderer(target_node_id)) {
    VLOG(1) << "Received link click request with invalid target_node_id "
            << target_node_id;
    return;
  }
  ui::AXActionData action_data;
  action_data.target_tree_id = target_tree_id;
  action_data.action = ax::mojom::Action::kDoDefault;
  action_data.target_node_id = target_node_id;

  PerformActionInTargetTree(action_data);
}

void ReadAnythingUntrustedPageHandler::OnImageDataRequested(
    const ui::AXTreeID& target_tree_id,
    ui::AXNodeID target_node_id) {
  if (!CheckAndRecordRendererRequestAllowed(
          target_tree_id, kRendererImageRequestHistogram, "image data")) {
    return;
  }

  if (!ui::IsValidAXNodeIDFromRenderer(target_node_id)) {
    VLOG(1) << "Received image data request with invalid target_node_id "
            << target_node_id;
    return;
  }

#if BUILDFLAG(ENABLE_PDF)
  if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled()) {
    if (auto* rfh = content::RenderFrameHost::FromAXTreeID(target_tree_id)) {
      if (auto* pdf_helper =
              pdf::PDFDocumentHelper::GetForCurrentDocument(rfh)) {
        pdf_helper->GetImageForNode(
            target_node_id,
            base::BindOnce(
                &ReadAnythingUntrustedPageHandler::OnPdfImageDataReceived,
                weak_factory_.GetWeakPtr(), target_tree_id, target_node_id));
        return;
      }
    }
  }
#endif  // BUILDFLAG(ENABLE_PDF)

  main_observer_->web_contents()->DownloadImageFromAxNode(
      target_tree_id, target_node_id,
      /*preferred_size=*/gfx::Size(),
      /*max_bitmap_size=*/0, /*bypass_cache=*/false,
      base::BindOnce(&ReadAnythingUntrustedPageHandler::OnImageDataDownloaded,
                     weak_factory_.GetWeakPtr(), target_tree_id,
                     target_node_id));
}

void ReadAnythingUntrustedPageHandler::OnImageDataDownloaded(
    const ui::AXTreeID& target_tree_id,
    ui::AXNodeID node_id,
    int id,
    int http_status_code,
    const GURL& image_url,
    const std::vector<SkBitmap>& bitmaps,
    const std::vector<gfx::Size>& sizes) {
  // The target frame may have been removed or navigated while the image was
  // downloading.
  if (!IsObservingTree(target_tree_id)) {
    return;
  }
  if (!ui::IsValidAXNodeIDFromRenderer(node_id)) {
    VLOG(1) << "Received image data download notification with invalid node_id "
            << node_id;
    return;
  }

  bool download_was_successful =
      network::IsSuccessfulStatus(http_status_code) || http_status_code == 0;

  if (!download_was_successful || bitmaps.empty()) {
    // If there was a failure, leave the canvas empty.
    return;
  }
  // There should be at least one image.
  const auto& bitmap = bitmaps[0];
  if (bitmap.isNull()) {
    // If there was a failure, leave the canvas empty.
    return;
  }
  page_->OnImageDataDownloaded(target_tree_id, node_id, bitmap);
}

#if BUILDFLAG(ENABLE_PDF)
void ReadAnythingUntrustedPageHandler::OnPdfImageDataReceived(
    const ui::AXTreeID& target_tree_id,
    ui::AXNodeID node_id,
    const SkBitmap& bitmap) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  // The target frame may have been removed or navigated while the image was
  // being fetched.
  if (!IsObservingTree(target_tree_id) ||
      !ui::IsValidAXNodeIDFromRenderer(node_id) || bitmap.drawsNothing()) {
    return;
  }
  page_->OnImageDataDownloaded(target_tree_id, node_id, bitmap);
}
#endif  // BUILDFLAG(ENABLE_PDF)

void ReadAnythingUntrustedPageHandler::ScrollToTargetNode(
    const ui::AXTreeID& target_tree_id,
    ui::AXNodeID target_node_id) {
  if (!IsObservingTree(target_tree_id)) {
    base::UmaHistogramEnumeration(
        kRendererScrollRequestHistogram,
        ReadAnythingRendererRequestResult::kNotObservedTree);
    VLOG(1) << "Received scroll request for tree_id " << target_tree_id
            << " which is not currently being observed";
    return;
  }

  // If the render frame is in an errored state, return early instead of
  // scrolling to avoid performing actions on invalid nodes.
  content::RenderFrameHost* rfh =
      content::RenderFrameHost::FromAXTreeID(target_tree_id);
  if (!rfh || rfh->IsErrorDocument()) {
    return;
  }

  base::UmaHistogramEnumeration(kRendererScrollRequestHistogram,
                                ReadAnythingRendererRequestResult::kAllowed);
  if (!ui::IsValidAXNodeIDFromRenderer(target_node_id)) {
    VLOG(1) << "Received scroll request with invalid target_node_id "
            << target_node_id;
    return;
  }
  ui::AXActionData action_data;
  action_data.target_tree_id = target_tree_id;
  action_data.target_node_id = target_node_id;
  action_data.vertical_scroll_alignment =
      ax::mojom::ScrollAlignment::kScrollAlignmentTop;
  action_data.scroll_behavior =
      ax::mojom::ScrollBehavior::kDoNotScrollIfVisible;
  action_data.action = ax::mojom::Action::kScrollToMakeVisible;

  PerformActionInTargetTree(action_data);
}

void ReadAnythingUntrustedPageHandler::CloseUI() {
  CHECK(read_anything_controller_);
  // Because Mojo messages from the untrusted WebUI arrive asynchronously, the
  // WebUI owner may have already changed away from kImmersiveOverlay (e.g., due
  // to tab switching or closing the overlay). Ignore stale close requests
  // rather than DCHECK / CHECK-ing.
  if (read_anything_controller_->GetWebUiOwner() !=
      ReadAnythingController::WebUiOwner::kImmersiveOverlay) {
    VLOG(1) << "Received CloseUI request when WebUI owner is not "
               "kImmersiveOverlay";
    return;
  }
  read_anything_controller_->CloseImmersiveUI(
      base::PassKey<ReadAnythingUntrustedPageHandler>(),
      ReadAnythingCloseReason::kClosedByUser);
}

void ReadAnythingUntrustedPageHandler::TogglePinState() {
  CHECK(pinned_toolbar_);
  immersive_read_anything_pin_state_ = !immersive_read_anything_pin_state_;
  pinned_toolbar_->UpdatePinnedState(kActionSidePanelShowReadAnything,
                                     immersive_read_anything_pin_state_);
}

void ReadAnythingUntrustedPageHandler::SendPinStateRequest() {
  page_->OnPinStatusReceived(immersive_read_anything_pin_state_);
}

void ReadAnythingUntrustedPageHandler::TogglePresentation() {
  CHECK(read_anything_controller_);
  read_anything_controller_->TogglePresentation(
      base::PassKey<ReadAnythingUntrustedPageHandler>(),
      /*is_user_initiated=*/true);
}

void ReadAnythingUntrustedPageHandler::AckReadingModeHidden() {
  ack_timed_out_for_testing_ = false;
  reading_mode_hidden_ack_timer_.Stop();
}

void ReadAnythingUntrustedPageHandler::OnSpeechEngineStalled() {
#if !BUILDFLAG(IS_CHROMEOS)
  extensions::ExtensionRegistrar* extension_registrar =
      extensions::ExtensionRegistrar::Get(profile_);

  if (extension_registrar) {
    extension_registrar->ReloadExtension(
        extension_misc::kComponentUpdaterTTSEngineExtensionId);
  }
#endif
}

void ReadAnythingUntrustedPageHandler::RequestReadabilityDistillation(
    read_anything::mojom::ReadabilityDistillationReason reason,
    RequestReadabilityDistillationCallback callback) {
  // Use a local wrapper so any early return or teardown runs the callback with
  // (kIneligible, "", "") on destruction, containing fallback handling to this
  // function scope.
  auto wrapped_callback = mojo::WrapCallbackWithDefaultInvokeIfNotRun(
      std::move(callback),
      read_anything::mojom::ReadabilityDistillationResult::kIneligible, "", "");
  if (!features::IsReadAnythingWithReadabilityEnabled()) {
    return;
  }

  // Keep timing renderer-initiated tree-change distillations; exclude
  // re-distillations from the metric.
  const base::TimeTicks tree_change_start_time =
      reason ==
              read_anything::mojom::ReadabilityDistillationReason::kTreeChanged
          ? readability_distillation_tree_change_start_time_
          : base::TimeTicks();
  // Tree changes reset this state in OnActiveAXTreeIDChanged(), but
  // same-document (SPA) navigations reuse the AXTree ID, so reset here.
  ResetReadabilityState();
  readability_distillation_tree_change_start_time_ = tree_change_start_time;

  // Registered before starting so a result can never arrive before the
  // callback. Resetting replies (kIneligible, "", "") if distillation never
  // started.
  readability_callback_ = std::move(wrapped_callback);
  if (!MaybeStartReadabilityDistillation(tab_->GetContents())) {
    readability_callback_.Reset();
  }
}

void ReadAnythingUntrustedPageHandler::ResetReadabilityState() {
  if (readability_callback_) {
    std::move(readability_callback_)
        .Run(read_anything::mojom::ReadabilityDistillationResult::kCancelled,
             "", "");
  }
  readability_callback_.Reset();
  if (distiller_delegate_) {
    distiller_delegate_->CancelDistillation();
  }
  readability_title_.reset();
  readability_content_.reset();
  readability_distillation_tree_change_start_time_ = base::TimeTicks();
}

bool ReadAnythingUntrustedPageHandler::PerformActionInTargetTree(
    const ui::AXActionData& data) {
  CHECK(IsObservingTree(data.target_tree_id));
  ui::AXActionHandlerBase* handler =
      ui::AXActionHandlerRegistry::GetInstance()->GetActionHandler(
          data.target_tree_id);
  if (!handler) {
    return false;
  }
  handler->PerformAction(data);
  return true;
}

void ReadAnythingUntrustedPageHandler::OnSelectionChange(
    const ui::AXTreeID& target_tree_id,
    ui::AXNodeID anchor_node_id,
    int anchor_offset,
    ui::AXNodeID focus_node_id,
    int focus_offset,
    OnSelectionChangeCallback callback) {
  if (!HasTransientUserActivation()) {
    VLOG(1) << "OnSelectionChange failed with no transient user activation";
    std::move(callback).Run(false);
    return;
  }

  if (!CheckAndRecordRendererRequestAllowed(
          target_tree_id, kRendererSelectionRequestHistogram, "selection")) {
    std::move(callback).Run(false);
    return;
  }

  if (!ui::IsValidAXNodeIDFromRenderer(anchor_node_id)) {
    VLOG(1) << "Received selection request with invalid anchor_node_id "
            << anchor_node_id;
    std::move(callback).Run(false);
    return;
  }
  if (!ui::IsValidAXNodeIDFromRenderer(focus_node_id)) {
    VLOG(1) << "Received selection request with invalid focus_node_id "
            << focus_node_id;
    std::move(callback).Run(false);
    return;
  }
  ui::AXActionData action_data;
  action_data.target_tree_id = target_tree_id;
  action_data.action = ax::mojom::Action::kSetSelection;
  action_data.anchor_node_id = anchor_node_id;
  action_data.anchor_offset = anchor_offset;
  action_data.focus_node_id = focus_node_id;
  action_data.focus_offset = focus_offset;

  std::move(callback).Run(PerformActionInTargetTree(action_data));
}

void ReadAnythingUntrustedPageHandler::OnCollapseSelection(
    OnCollapseSelectionCallback callback) {
  if (!HasTransientUserActivation()) {
    VLOG(1) << "OnCollapseSelection failed with no transient user activation";
    std::move(callback).Run(false);
    return;
  }

  content::WebContents* contents = tab_->GetContents();
  if (!contents ||
      !CheckAndRecordRendererRequestAllowed(
          GetFocusedFrameTreeId(contents),
          kRendererCollapseSelectionRequestHistogram, "collapse selection")) {
    std::move(callback).Run(false);
    return;
  }
  contents->CollapseSelection();
  std::move(callback).Run(true);
}

void ReadAnythingUntrustedPageHandler::OnDistillationStatus(
    read_anything::mojom::DistillationStatus status,
    int word_count) {
  if (last_open_trigger_ == ReadAnythingOpenTrigger::kOmniboxChip &&
      status != read_anything::mojom::DistillationStatus::kStillRunning) {
    last_open_trigger_ = ReadAnythingOpenTrigger::kUnknown;
    base::UmaHistogramEnumeration(
        "Accessibility.ReadAnything.DistillationStatusAfterOmnibox", status);
    base::UmaHistogramCustomCounts(
        "Accessibility.ReadAnything.WordsDistilledAfterOmnibox", word_count, 1,
        kMaxWordsDistilled, kWordsDistilledBuckets);

    content::WebContents* web_contents = tab_->GetContents();
    if (web_contents && web_contents->GetPrimaryMainFrame()) {
      ukm::builders::Accessibility_ReadAnything_OmniboxEntryPointDistillation(
          web_contents->GetPrimaryMainFrame()->GetPageUkmSourceId())
          .SetDistillationStatus(static_cast<int>(status))
          .Record(ukm::UkmRecorder::Get());
    }
  }
}

void ReadAnythingUntrustedPageHandler::SetDefaultLanguageCode(
    const std::string& code) {
  page_->SetLanguageCode(code);
  page_->SetDefaultLanguageCode(code);
}

///////////////////////////////////////////////////////////////////////////////
// ReadAnythingLifecycleObserver:
///////////////////////////////////////////////////////////////////////////////

void ReadAnythingUntrustedPageHandler::Activate(
    bool active,
    ReadAnythingOpenTrigger open_trigger,
    std::optional<base::TimeDelta> completed_session_duration) {
  if (active) {
    last_open_trigger_ = open_trigger;
    MaybeStartListenToThisPagePlaybackTimer(open_trigger);
    page_->OnReadingModeShown(
        static_cast<read_anything::mojom::ReadAnythingOpenTrigger>(
            open_trigger),
        read_anything_controller_->GetWebUiOwner().value());
    tab_will_detach_ = false;
    RestoreSettingsFromPrefs();

    // The content may have been distilled before Reading Mode was shown, in
    // which case the distillation state won't change again.
    if (distillation_state_ ==
        read_anything::mojom::ReadAnythingDistillationState::
            kDistillationWithContent) {
      MaybeTriggerPendingPdfTranslation();
    }
  }
  if (!active && !tab_will_detach_) {
    if (features::IsReadAnythingImprovedUiEnabled() &&
        listen_to_this_page_playback_state_ !=
            ListenToThisPagePlaybackMetricState::kInactive) {
      RecordListenToThisPagePlaybackMetric(/*successful_playback=*/false);
    }
    page_->OnReadingModeHidden(
        tab_->IsActivated(),
        read_anything_controller_->GetWebUiOwner().value());

    // When Reading mode is hidden (with immersive flag enabled), we need to
    // verify that the renderer is still responsive. Waiting until the mojo
    // disconnects is slow and would cause a crash. If the renderer is
    // unresponsive, then notify the controller that it should recreate the
    // WebUI wrapper, otherwise it's never torn down once it's created, and
    // we'll be stuck in an unresponsive state. We do this when Reading mode is
    // hidden because if the user notices a crash they will likely try to close
    // and reopen RM. Detecting a crash programmatically is often slower than
    // the user noticing, so this handles that case.
    reading_mode_hidden_ack_timer_.Start(
        FROM_HERE, kReadingModeHiddenAckTimeout,
        base::BindOnce(
            &ReadAnythingUntrustedPageHandler::OnReadingModeHiddenAckTimeout,
            base::Unretained(this)));
  }
}

void ReadAnythingUntrustedPageHandler::OnReadingModeHiddenAckTimeout() {
  ack_timed_out_for_testing_ = true;
  CHECK(read_anything_controller_);
  read_anything_controller_->RecreateWebUIWrapper();
}

void ReadAnythingUntrustedPageHandler::OnPresentationTransitioned(
    ReadAnythingOpenTrigger open_trigger) {
  MaybeStartListenToThisPagePlaybackTimer(open_trigger);
  page_->OnPresentationTransitioned(
      open_trigger, read_anything_controller_->GetWebUiOwner().value());
  // Sent after the page applied `open_trigger`, so that a PDF translation
  // requested from the new presentation stays behind the loading screen.
  if (distillation_state_ ==
      read_anything::mojom::ReadAnythingDistillationState::
          kDistillationWithContent) {
    MaybeTriggerPendingPdfTranslation();
  }
}

void ReadAnythingUntrustedPageHandler::MaybeStartListenToThisPagePlaybackTimer(
    ReadAnythingOpenTrigger open_trigger) {
  if (!features::IsReadAnythingImprovedUiEnabled() ||
      open_trigger != ReadAnythingOpenTrigger::kListenToThisPageContextMenu) {
    return;
  }
  if (listen_to_this_page_playback_state_ !=
      ListenToThisPagePlaybackMetricState::kInactive) {
    RecordListenToThisPagePlaybackMetric(/*successful_playback=*/false);
  }
  listen_to_this_page_playback_state_ =
      ListenToThisPagePlaybackMetricState::kWaitingForAudioStart;
  listen_to_this_page_playback_timer_.Start(
      FROM_HERE, kListenToThisPagePlaybackStartupTimeout,
      base::BindOnce(&ReadAnythingUntrustedPageHandler::
                         RecordListenToThisPagePlaybackMetric,
                     base::Unretained(this),
                     /*successful_playback=*/false));
}

// This is used for same-document navigations (such as fragment navigations) in
// the main frame, as well as subframe navigations that may commit a late-
// arriving PDF content frame.
void ReadAnythingUntrustedPageHandler::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->HasCommitted()) {
    return;
  }

  if (!navigation_handle->IsInPrimaryMainFrame()) {
    if (IsFullPagePdf(main_observer_->web_contents())) {
      CheckForPdfContentFrame();
    }
    return;
  }

  if (!navigation_handle->IsSameDocument()) {
    return;
  }

  // When passing the URL to the untrusted renderer, make sure any credentials
  // are stripped out of the URL.
  GURL url = navigation_handle->GetURL();
  if (url.has_username() || url.has_password()) {
    GURL::Replacements replacements;
    replacements.ClearUsername();
    replacements.ClearPassword();
    url = url.ReplaceComponents(replacements);
  }
  page_->OnMainFrameSameDocumentNavigation(url);
}

void ReadAnythingUntrustedPageHandler::RenderFrameDeleted(
    content::RenderFrameHost* render_frame_host) {
#if BUILDFLAG(ENABLE_PDF)
  // `is_pdf_with_frame_` is otherwise only cleared on a primary page change, so
  // clear it here to resume looking for a PDF content frame if the current one
  // goes away without a navigation, such as when the plugin crashes.
  content::WebContents* contents = GetWebContents();
  if (is_pdf_with_frame_ && contents &&
      render_frame_host == FindPdfContentFrame(contents)) {
    is_pdf_with_frame_ = false;
  }
#endif  // BUILDFLAG(ENABLE_PDF)
}

void ReadAnythingUntrustedPageHandler::OnTabDiscarded(
    tabs::TabInterface* tab,
    content::WebContents* old_contents,
    content::WebContents* new_contents) {
  // The old contents, and its translate driver, will be destroyed, so stop
  // observing it now. The new contents is observed in
  // OnActiveAXTreeIDChanged().
  translate_observer_.Reset();
  main_observer_ = std::make_unique<ReadAnythingWebContentsObserver>(
      weak_factory_.GetSafeRef(), new_contents, kReadAnythingAXMode);
  SetUpPdfObserver();
  OnActiveAXTreeIDChanged();
}

void ReadAnythingUntrustedPageHandler::OnDestroyed() {
  read_anything_controller_ = nullptr;
}

void ReadAnythingUntrustedPageHandler::OnTabWillDetach(
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason reason) {
  OnReadAloudAudioStateChange(false);

  // When multiple tabs are open, we receive this call multiple times, so only
  // inform once.
  if (!tab_will_detach_) {
    tab_will_detach_ = true;
    page_->OnTabWillDetach();
  }
}

///////////////////////////////////////////////////////////////////////////////
// screen_ai::ScreenAIInstallState::Observer:
///////////////////////////////////////////////////////////////////////////////

void ReadAnythingUntrustedPageHandler::OnScreenAIServiceInitialized(
    bool successful) {
  if (successful) {
    page_->ScreenAIServiceReady();
  }
}

void ReadAnythingUntrustedPageHandler::SetUpPdfObserver() {
#if BUILDFLAG(ENABLE_PDF)
  content::WebContents* main_contents = main_observer_->web_contents();
  // TODO(crbug.com/340272378): When removing this feature flag, delete
  // `pdf_observer_` and integrate ReadAnythingWebContentsObserver with
  // ReadAnythingUntrustedPageHandler.
  content::WebContents* pdf_contents = nullptr;
  // Only adopt the PDF guest when the tab itself is a full-page PDF. An
  // embedded PDF on an HTML page is not distilled as a PDF.
  if (!chrome_pdf::features::IsOopifPdfEnabled() &&
      IsFullPagePdf(main_contents)) {
    std::vector<content::WebContents*> inner_contents =
        main_contents ? main_contents->GetInnerWebContents()
                      : std::vector<content::WebContents*>();
    // Check if this is a pdf.
    if (AreInnerContentsPdfContent(inner_contents)) {
      pdf_contents = inner_contents[0];
    }
  }

  // Constructing the observer resets accessibility on the contents, which
  // generates another round of accessibility events. CheckForPdfContentFrame()
  // can run several times before a PDF content frame is found, so only recreate
  // the observer when the contents to observe changes. Without PDF contents,
  // still reset the observer: a destroyed guest's observer has null contents
  // too, and keeping it would hide the tab's contents.
  if (pdf_contents && pdf_observer_ &&
      pdf_observer_->web_contents() == pdf_contents) {
    return;
  }

  pdf_observer_.reset();
  if (pdf_contents) {
    pdf_observer_ = std::make_unique<ReadAnythingWebContentsObserver>(
        weak_factory_.GetSafeRef(), pdf_contents, kReadAnythingAXMode);
  }
#endif  // BUILDFLAG(ENABLE_PDF)
}

void ReadAnythingUntrustedPageHandler::CheckIfActiveAXTreeChangedToPdf() {
#if BUILDFLAG(ENABLE_PDF)
  content::WebContents* contents = GetWebContents();
  if (!IsPdfContents(contents, !!pdf_observer_)) {
    return;
  }

  content::RenderFrameHost* pdf_rfh = FindPdfContentFrame(contents);

  if (pdf_rfh) {
    is_pdf_with_frame_ = true;
    VLOG(1) << "Sending pdf tree with id " << pdf_rfh->GetAXTreeID();
    forwarded_tree_ids_.insert(pdf_rfh->GetAXTreeID());
    page_->OnActiveAXTreeIDChanged(
        pdf_rfh->GetAXTreeID(), pdf_rfh->GetPageUkmSourceId(), /*is_pdf=*/true);
  } else {
    VLOG(1) << "Page is a pdf, but has no pdf frame yet";
  }
#endif  // BUILDFLAG(ENABLE_PDF)
}

void ReadAnythingUntrustedPageHandler::OnActiveAXTreeIDChanged() {
  // Reset the distillation from the previous tree/page so its result is not
  // used as stale content.
  ResetReadabilityState();
  // Likewise, the previous page's distillation state no longer applies, and
  // distillation of the new page hasn't been attempted yet. Otherwise, e.g.
  // Activate() could trigger a pending PDF translation before the new page's
  // content is distilled. This is set directly rather than through
  // OnDistillationStateChanged(), whose validation of the renderer's messages
  // still rejects kNotAttempted after initialization. Leave kUndefined alone:
  // this is also called from the constructor, before the renderer reports its
  // initial kNotAttempted state, which must still be accepted.
  if (distillation_state_ !=
      read_anything::mojom::ReadAnythingDistillationState::kUndefined) {
    distillation_state_ =
        read_anything::mojom::ReadAnythingDistillationState::kNotAttempted;
  }

  is_pdf_with_frame_ = false;

  content::WebContents* contents = GetWebContents();
  if (!contents) {
    VLOG(1) << "Sending unknown tree because no contents. Used pdf: "
            << !!pdf_observer_;
    page_->OnActiveAXTreeIDChanged(ui::AXTreeIDUnknown(), ukm::kInvalidSourceId,
                                   /*is_pdf=*/false);
    return;
  }

  // Observe the new contents to get the page language once it's
  // determined, and observe the tab's translation state so the page knows
  // whether the content it displays is translated. Translation state is
  // observed on the tab's contents rather than pdf_observer_'s, because the
  // translation of the content displayed in reading mode (including PDFs) is
  // driven by the tab's ContentTranslateDriver. See OnTranslationRequested().
  // The tab's contents exists here: either it's `contents`, or it contains
  // `contents` as the PDF's inner contents.
  translate_observer_.Observe(
      /*tab_contents=*/CHECK_DEREF(main_observer_->web_contents()),
      /*web_contents=*/*contents);

#if BUILDFLAG(ENABLE_PDF)
  CheckIfActiveAXTreeChangedToPdf();
  // If the current page is a pdf, either OnActiveAXTreeIDChanged was already
  // sent above with the pdf frame's tree id, or the pdf frame has not loaded
  // yet and OnActiveAXTreeIDChanged will be called once the pdf frame commits.
  if (IsPdfContents(contents, !!pdf_observer_)) {
    return;
  }
#endif  // BUILDFLAG(ENABLE_PDF)

  content::RenderFrameHost* rfh = contents->GetPrimaryMainFrame();
  VLOG(1) << "Sending non-pdf tree with id " << rfh->GetAXTreeID();

  // Google Docs enforces a strict TrustedHTML Content Security Policy that
  // causes Readability script injection to fail. Avoid requesting Readability
  // distillation when on Google Docs so the renderer can fall back cleanly to
  // Screen2x.
  const bool use_readability =
      features::IsReadAnythingWithReadabilityEnabled() && !is_pdf_with_frame_ &&
      !IsGoogleDocs(contents->GetLastCommittedURL());

  if (use_readability) {
    readability_distillation_tree_change_start_time_ = base::TimeTicks::Now();

    if (!features::IsReadAnythingDistillerRefactorEnabled()) {
      // We must emit `kDistillationInProgress` before sending the new tree ID
      // to the renderer with page_->OnActiveAXTreeIDChanged. This ensures the
      // renderer pauses its update processing
      // (`ReadAnythingAppController::IsUpdateProcessingPaused() == true`) for
      // the new tree. If we reverse this order, any A11y events arriving in the
      // gap will be processed on an incomplete tree and cause a crash.
      page_->OnReadabilityDistillationStateChanged(
          read_anything::mojom::ReadAnythingDistillationState::
              kDistillationInProgress);
    }
  }

  // When IsReadAnythingWithReadabilityEnabled is true, we still send AX tree
  // for text selection.
  forwarded_tree_ids_.insert(rfh->GetAXTreeID());
  page_->OnActiveAXTreeIDChanged(rfh->GetAXTreeID(), rfh->GetPageUkmSourceId(),
                                 /*is_pdf=*/false);

  if (use_readability) {
    // This flag initiates a Readability Distillation in the renderer, so don't
    // request a distillation here if it's enabled.
    if (features::IsReadAnythingDistillerRefactorEnabled()) {
      return;
    }
    // Now that the renderer is prepped, request distillation. If this fails
    // synchronously, the renderer will correctly fall back to Screen2x for the
    // *new* tree.
    MaybeStartReadabilityDistillation(contents);
  }
}

bool ReadAnythingUntrustedPageHandler::MaybeStartReadabilityDistillation(
    content::WebContents* content) {
  if (!content || !features::IsReadAnythingWithReadabilityEnabled() ||
      IsPdfContents(content, !!pdf_observer_) ||
      IsGoogleDocs(content->GetLastCommittedURL())) {
    return false;
  }

  // Don't attempt Readability distillation in automated tests. This is to prevent internal
  // scripts from leaking.
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kEnableAutomation)) {
    MaybeSendEmptyReadabilityContent();
    return false;
  }

  const GURL& url = content->GetLastCommittedURL();
  RecordDistillationSchemeHistogram(url);

  content::RenderFrameHost* rfh = content->GetPrimaryMainFrame();
  if (!url.SchemeIsHTTPOrHTTPS() || !rfh || rfh->IsErrorDocument()) {
    VLOG(1) << kReadAnythingPrefix
            << ": URL is not HTTP/HTTPS or is error document, skipping for "
            << url.spec();
    MaybeSendEmptyReadabilityContent();
    return false;
  }

  web_distiller::WebDistillerService* web_distiller_service =
      reader_mode::ReaderModeServiceFactory::GetForBrowserContext(
          content->GetBrowserContext());
  CHECK(web_distiller_service, base::NotFatalUntil::M162);
  if (!features::IsReadAnythingDistillerRefactorEnabled()) {
    page_->OnReadabilityDistillationStateChanged(
        read_anything::mojom::ReadAnythingDistillationState::
            kDistillationInProgress);
  }
  distiller_delegate_->StartDistillation(web_distiller_service, content);
  return true;
}

void ReadAnythingUntrustedPageHandler::MaybeSendEmptyReadabilityContent() {
  if (features::IsReadAnythingDistillerRefactorEnabled()) {
    return;
  }
  page_->OnReadabilityDistillationStateChanged(
      read_anything::mojom::ReadAnythingDistillationState::kDistillationEmpty);
  page_->UpdateContent(/*title=*/"", /*content=*/"");
}

void ReadAnythingUntrustedPageHandler::RecordListenToThisPagePlaybackMetric(
    bool successful_playback) {
  if (!features::IsReadAnythingImprovedUiEnabled() ||
      listen_to_this_page_playback_state_ ==
          ListenToThisPagePlaybackMetricState::kInactive) {
    return;
  }
  listen_to_this_page_playback_timer_.Stop();
  listen_to_this_page_playback_state_ =
      ListenToThisPagePlaybackMetricState::kInactive;
  base::UmaHistogramBoolean(
      "Accessibility.ReadAnything.ListenToThisPage."
      "AudioPlaybackStartedWithin5Seconds",
      successful_playback);
}

void ReadAnythingUntrustedPageHandler::
    RecordListenToThisPagePlaybackMetricForTesting(bool successful_playback) {
  RecordListenToThisPagePlaybackMetric(successful_playback);
}

void ReadAnythingUntrustedPageHandler::RecordDistillationSchemeHistogram(
    const GURL& url) const {
  ReadAnythingDistillationScheme scheme =
      ReadAnythingDistillationScheme::kOther;

  if (url.SchemeIsHTTPOrHTTPS()) {
    scheme = ReadAnythingDistillationScheme::kHttpOrHttps;
  } else if (url.SchemeIsFile()) {
    scheme = ReadAnythingDistillationScheme::kFile;
  } else if (url.SchemeIs(url::kDataScheme)) {
    scheme = ReadAnythingDistillationScheme::kData;
  } else if (url.SchemeIs(extensions::kExtensionScheme)) {
    scheme = ReadAnythingDistillationScheme::kExtension;
  } else if (url.IsAboutBlank() || url.IsAboutSrcdoc()) {
    scheme = ReadAnythingDistillationScheme::kAbout;
  } else if (url.SchemeIsBlob()) {
    scheme = ReadAnythingDistillationScheme::kBlob;
  } else if (url.SchemeIs(content::kChromeUIScheme)) {
    scheme = ReadAnythingDistillationScheme::kInternal;
  }

  base::UmaHistogramEnumeration("Accessibility.ReadAnything.DistillationScheme",
                                scheme);
}

void ReadAnythingUntrustedPageHandler::ProcessDistilledArticle(
    const web_distiller::DistilledArticleProto* article_proto) {
  CHECK(features::IsReadAnythingWithReadabilityEnabled() &&
        !is_pdf_with_frame_);
  if (article_proto && article_proto->pages_size() > 0) {
    readability_title_ = article_proto->title();

    std::string full_html;
    for (const auto& page : article_proto->pages()) {
      full_html.append(page.html());
    }
    readability_content_ = full_html;

    // If distillation successfully produced content, update the distillation
    // state and notify the renderer.
    if (readability_content()) {
      // `readability_callback_` Set only for renderer-requested distillations.
      if (readability_callback_) {
        const std::string& content = readability_content().value();
        std::move(readability_callback_)
            .Run(content.empty() ? read_anything::mojom::
                                       ReadabilityDistillationResult::kEmpty
                                 : read_anything::mojom::
                                       ReadabilityDistillationResult::kSuccess,
                 readability_title().value_or(""), content);
      }
      if (!features::IsReadAnythingDistillerRefactorEnabled()) {
        page_->OnReadabilityDistillationStateChanged(
            read_anything::mojom::ReadAnythingDistillationState::
                kDistillationWithContent);
        page_->UpdateContent(readability_title().value_or(""),
                             readability_content().value());
      }
      if (features::IsReadAnythingDistillationQualityEvaluationEnabled()) {
        EvaluateDistillationQuality(readability_content().value());
      }
      if (!readability_distillation_tree_change_start_time_.is_null()) {
        base::UmaHistogramMediumTimes(
            "Accessibility.ReadAnything."
            "TimeFromTreeChangedToDistillationComplete",
            base::TimeTicks::Now() -
                readability_distillation_tree_change_start_time_);
      }
    }
  } else {
    if (readability_callback_) {
      std::move(readability_callback_)
          .Run(read_anything::mojom::ReadabilityDistillationResult::kEmpty,
               /*title=*/"", /*content=*/"");
    }
    MaybeSendEmptyReadabilityContent();
  }
  // Reset the tree-change start time once distillation has finished,
  // regardless of whether content was successfully produced.
  readability_distillation_tree_change_start_time_ = base::TimeTicks();
}

void ReadAnythingUntrustedPageHandler::EvaluateDistillationQuality(
    const std::string& distilled_html) {
  if (!features::IsReadAnythingDistillationQualityEvaluationEnabled()) {
    return;
  }

  if (distilled_html.empty()) {
    base::UmaHistogramEnumeration(
        "Accessibility.ReadAnything.DistillationQuality.EvaluationStatus",
        reading_mode::mojom::EvaluationStatus::kEmptyDistilledHtml);
    return;
  }

  constexpr size_t kMaxDistilledHtmlLengthForMetrics = 100 * 1024;  // 100KB
  if (distilled_html.length() > kMaxDistilledHtmlLengthForMetrics) {
    // To ensure a correct metrics evaluation, we need that both the AX tree
    // and the distilled HTML are within complete. So we skip the evaluation
    // if the distilled HTML is too large or if the AX tree is incomplete.
    LOG(WARNING) << "Skipping distillation quality evaluation: distilled "
                    "content too large ("
                 << distilled_html.length() << " chars).";
    base::UmaHistogramEnumeration(
        "Accessibility.ReadAnything.DistillationQuality.EvaluationStatus",
        reading_mode::mojom::EvaluationStatus::kHtmlTooLarge);
    return;
  }

  if (!distillation_evaluator_) {
    content::ServiceProcessHost::Launch(
        distillation_evaluator_.BindNewPipeAndPassReceiver(),
        content::ServiceProcessHost::Options()
            .WithDisplayName("Reading Mode Quality Metrics")
            .Pass());
    distillation_evaluator_.reset_on_disconnect();
  }

  tab_->GetContents()->RequestAXTreeSnapshot(
      base::BindOnce(
          &ReadAnythingUntrustedPageHandler::OnAXTreeSnapshotReceived,
          weak_factory_.GetWeakPtr(), distilled_html),
      ui::kAXModeWebContentsOnly,
      /* max_nodes= */ kMaxNodesForDistillationQualityEvaluation,
      /* timeout= */ {}, content::WebContents::AXTreeSnapshotPolicy::kAll);
}

void ReadAnythingUntrustedPageHandler::OnAXTreeSnapshotReceived(
    const std::string& distilled_html,
    ui::AXTreeUpdate& snapshot) {
  // If the snapshot reached the limit, it's likely incomplete. Skip evaluation.
  if (snapshot.nodes.size() >= kMaxNodesForDistillationQualityEvaluation) {
    LOG(WARNING) << "AXTree snapshot reached the limit of "
                 << kMaxNodesForDistillationQualityEvaluation
                 << " nodes. Skipping metrics evaluation for incomplete tree.";
    base::UmaHistogramEnumeration(
        "Accessibility.ReadAnything.DistillationQuality.EvaluationStatus",
        reading_mode::mojom::EvaluationStatus::kSnapshotReachedLimit);
  }

  // Skip evaluation on empty snapshots to prevent metric pollution
  // (artificially logging 0.0 averages to UKMs) and to completely avoid
  // spawning or calling the utility process.
  if (snapshot.nodes.empty()) {
    VLOG(1) << "AXTree snapshot is empty. Skipping metrics evaluation.";
    base::UmaHistogramEnumeration(
        "Accessibility.ReadAnything.DistillationQuality.EvaluationStatus",
        reading_mode::mojom::EvaluationStatus::kEmptySnapshot);
    return;
  }

  distillation_evaluator_->Evaluate(
      snapshot, distilled_html,
      base::BindOnce(
          &ReadAnythingUntrustedPageHandler::OnQualityMetricsEvaluated,
          weak_factory_.GetWeakPtr()));
}

void ReadAnythingUntrustedPageHandler::OnQualityMetricsEvaluated(
    base::expected<reading_mode::mojom::DistillationMetricsPtr,
                   reading_mode::mojom::EvaluationStatus> result) {
  reading_mode::mojom::EvaluationStatus status =
      result.has_value() ? reading_mode::mojom::EvaluationStatus::kSuccess
                         : result.error();
  // Log distillation quality metrics to UKM to evaluate performance per page
  // source.
  base::UmaHistogramEnumeration(
      "Accessibility.ReadAnything.DistillationQuality.EvaluationStatus",
      status);

  // Telemetry Integrity Protection: Commit to UKM strictly on Success.
  if (!result.has_value() || !result.value()) {
    return;
  }

  const auto& metrics = result.value();
  LogDistillationQualityMetrics(metrics);
}

void ReadAnythingUntrustedPageHandler::LogDistillationQualityMetrics(
    const reading_mode::mojom::DistillationMetricsPtr& metrics) {
  if (tab_ && tab_->GetContents()) {
    ukm::SourceId source_id =
        tab_->GetContents()->GetPrimaryMainFrame()->GetPageUkmSourceId();
    ukm::builders::Accessibility_ReadAnything_DistillationQuality(source_id)
        .SetRougeLF1(static_cast<int>(metrics->rouge_l_f1 * 100.0))
        .SetRougeLPrecision(
            static_cast<int>(metrics->rouge_l_precision * 100.0))
        .SetRougeLRecall(static_cast<int>(metrics->rouge_l_recall * 100.0))
        .SetRougeLF2(static_cast<int>(metrics->rouge_l_f2 * 100.0))
        .SetStructScore(static_cast<int>(metrics->struct_score * 100.0))
        .SetFormatScore(static_cast<int>(metrics->format_score * 100.0))
        .SetLinkDensityRatio(
            static_cast<int>(metrics->link_density_ratio * 100.0))
        .Record(ukm::UkmRecorder::Get());
  }

  base::UmaHistogramPercentage(
      "Accessibility.ReadAnything.DistillationQuality.RougeLF1",
      static_cast<int>(metrics->rouge_l_f1 * 100.0));
  base::UmaHistogramPercentage(
      "Accessibility.ReadAnything.DistillationQuality.RougeLPrecision",
      static_cast<int>(metrics->rouge_l_precision * 100.0));
  base::UmaHistogramPercentage(
      "Accessibility.ReadAnything.DistillationQuality.RougeLRecall",
      static_cast<int>(metrics->rouge_l_recall * 100.0));
  base::UmaHistogramPercentage(
      "Accessibility.ReadAnything.DistillationQuality.RougeLF2",
      static_cast<int>(metrics->rouge_l_f2 * 100.0));
  base::UmaHistogramPercentage(
      "Accessibility.ReadAnything.DistillationQuality.StructScore",
      static_cast<int>(metrics->struct_score * 100.0));
  base::UmaHistogramPercentage(
      "Accessibility.ReadAnything.DistillationQuality.FormatScore",
      static_cast<int>(metrics->format_score * 100.0));
  base::UmaHistogramPercentage(
      "Accessibility.ReadAnything.DistillationQuality.LinkDensityRatio",
      static_cast<int>(metrics->link_density_ratio * 100.0));
}

void ReadAnythingUntrustedPageHandler::SetLanguageCode(
    const std::string& code) {
  const std::string& language_code =
      (code.empty() || code == language_detection::kUnknownLanguageCode) ? ""
                                                                         : code;
  // Only send the language code if it's a new language, unless it's an empty
  // code. Always send an empty code so we know to use the tree language.
  if (language_code.empty() || (language_code != current_language_code_)) {
    current_language_code_ = language_code;
    page_->SetLanguageCode(current_language_code_);
  }
}

void ReadAnythingUntrustedPageHandler::SendTranslationState(
    bool is_translated) {
  if (!base::FeatureList::IsEnabled(translate::kEnableTranslatePdf)) {
    return;
  }
  // Always forward `true`: Reading Mode may have entered kAwaiting while
  // redistilling an already-translated PDF and needs the notification to show
  // the re-translated content. Still skip redundant `false` updates.
  if (!is_translated && last_sent_is_translated_.has_value() &&
      !last_sent_is_translated_.value()) {
    return;
  }
  last_sent_is_translated_ = is_translated;
  page_->OnTranslationStateChanged(is_translated);
}

translate::ContentTranslateDriver*
ReadAnythingUntrustedPageHandler::GetPdfTranslateDriver() {
#if BUILDFLAG(ENABLE_PDF)
  if (!base::FeatureList::IsEnabled(translate::kEnableTranslatePdf)) {
    return nullptr;
  }
  content::WebContents* tab_contents = tab_ ? tab_->GetContents() : nullptr;
  if (!tab_contents) {
    return nullptr;
  }
  return translate::ContentTranslateDriver::FromWebContents(tab_contents);
#else
  return nullptr;
#endif  // BUILDFLAG(ENABLE_PDF)
}

void ReadAnythingUntrustedPageHandler::MaybeTriggerPendingPdfTranslation() {
  if (translate::ContentTranslateDriver* driver = GetPdfTranslateDriver()) {
    // This is a no-op unless a PDF translation is pending.
    driver->MaybeTriggerPendingPdfTranslation();
  }
}

void ReadAnythingUntrustedPageHandler::SendTranslationFailed() {
  if (!base::FeatureList::IsEnabled(translate::kEnableTranslatePdf)) {
    return;
  }
  page_->OnTranslationFailed();
}

void ReadAnythingUntrustedPageHandler::LogExtensionState() {
#if !BUILDFLAG(IS_CHROMEOS)
  // A system voice.
  base::UmaHistogramEnumeration(
      "Accessibility.ReadAnything."
      "SystemVoiceExtensionInstallationState",
      GetTtsEngineInstallationState(
          extensions::ExtensionRegistry::Get(profile_)));
#endif
}

void ReadAnythingUntrustedPageHandler::LogTextStyle() {
  // This is called when the side panel closes, so retrieving the values from
  // preferences won't happen very often.
  PrefService* prefs = profile_->GetPrefs();
  LogFontScale(prefs->GetDouble(prefs::kAccessibilityReadAnythingFontScale));
  LogFontName(prefs->GetString(prefs::kAccessibilityReadAnythingFontName));
  read_anything::mojom::Colors color =
      static_cast<read_anything::mojom::Colors>(
          prefs->GetInteger(prefs::kAccessibilityReadAnythingColorInfo));
  base::UmaHistogramEnumeration("Accessibility.ReadAnything.Color", color);
  read_anything::mojom::LineSpacing line_spacing =
      static_cast<read_anything::mojom::LineSpacing>(
          prefs->GetInteger(prefs::kAccessibilityReadAnythingLineSpacing));
  base::UmaHistogramEnumeration("Accessibility.ReadAnything.LineSpacing",
                                line_spacing);
  read_anything::mojom::LetterSpacing letter_spacing =
      static_cast<read_anything::mojom::LetterSpacing>(
          prefs->GetInteger(prefs::kAccessibilityReadAnythingLetterSpacing));
  base::UmaHistogramEnumeration("Accessibility.ReadAnything.LetterSpacing",
                                letter_spacing);
  base::UmaHistogramBoolean(
      "Accessibility.ReadAnything.Images",
      prefs->GetBoolean(prefs::kAccessibilityReadAnythingImagesEnabled));
  base::UmaHistogramBoolean(
      "Accessibility.ReadAnything.Links",
      prefs->GetBoolean(prefs::kAccessibilityReadAnythingLinksEnabled));
  auto line_focus = static_cast<read_anything::mojom::LineFocus>(
      prefs->GetInteger(prefs::kAccessibilityReadAnythingLineFocus));
  base::UmaHistogramEnumeration("Accessibility.ReadAnything.LineFocus",
                                line_focus);
}

void ReadAnythingUntrustedPageHandler::RestoreSettingsFromPrefs() {
  PrefService* prefs = profile_->GetPrefs();
  base::DictValue voices = base::DictValue();
  voices = prefs->GetDict(prefs::kAccessibilityReadAnythingVoiceName).Clone();
  read_anything::mojom::LineFocus line_focus =
      static_cast<read_anything::mojom::LineFocus>(
          prefs->GetInteger(prefs::kAccessibilityReadAnythingLineFocus));
  bool line_focus_enabled = line_focus != read_anything::mojom::LineFocus::kOff;
  read_anything::mojom::LineFocus last_non_disabled_line_focus =
      static_cast<read_anything::mojom::LineFocus>(prefs->GetInteger(
          prefs::kAccessibilityReadAnythingLastNonDisabledLineFocus));

  page_->OnSettingsRestoredFromPrefs(
      static_cast<read_anything::mojom::LineSpacing>(
          prefs->GetInteger(prefs::kAccessibilityReadAnythingLineSpacing)),
      static_cast<read_anything::mojom::LetterSpacing>(
          prefs->GetInteger(prefs::kAccessibilityReadAnythingLetterSpacing)),
      prefs->GetString(prefs::kAccessibilityReadAnythingFontName),
      prefs->GetDouble(prefs::kAccessibilityReadAnythingFontScale),
      prefs->GetBoolean(prefs::kAccessibilityReadAnythingLinksEnabled),
      prefs->GetBoolean(prefs::kAccessibilityReadAnythingImagesEnabled),
      static_cast<read_anything::mojom::Colors>(
          prefs->GetInteger(prefs::kAccessibilityReadAnythingColorInfo)),
      prefs->GetDouble(prefs::kAccessibilityReadAnythingSpeechRate),
      std::move(voices),
      prefs->GetList(prefs::kAccessibilityReadAnythingLanguagesEnabled).Clone(),
      static_cast<read_anything::mojom::HighlightGranularity>(prefs->GetDouble(
          prefs::kAccessibilityReadAnythingHighlightGranularity)),
      last_non_disabled_line_focus, line_focus_enabled);
}

void ReadAnythingUntrustedPageHandler::
    OnDependencyParserModelFileAvailabilityChanged(
        GetDependencyParserModelCallback callback,
        bool is_available) {
  if (!is_available) {
    std::move(callback).Run(base::File());
    return;
  }

  DependencyParserModelLoader* loader =
      DependencyParserModelLoaderFactory::GetForProfile(profile_);
  std::move(callback).Run(loader->GetDependencyParserModelFile());
}

// ash::SessionObserver
#if BUILDFLAG(IS_CHROMEOS)
void ReadAnythingUntrustedPageHandler::OnLockStateChanged(bool locked) {
  if (locked) {
    page_->OnDeviceLocked();
  }
}
#endif

bool ReadAnythingUntrustedPageHandler::HasTransientUserActivation() const {
  return web_ui_ && web_ui_->GetRenderFrameHost() &&
         web_ui_->GetRenderFrameHost()->HasTransientUserActivation();
}

bool ReadAnythingUntrustedPageHandler::ConsumeTransientUserActivation() {
  return web_ui_ && web_ui_->GetRenderFrameHost() &&
         web_ui_->GetRenderFrameHost()->ConsumeTransientUserActivation();
}
