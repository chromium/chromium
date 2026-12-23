// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/cr_components/composebox/composebox_handler.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/json/values_util.h"
#include "base/metrics/histogram_functions.h"
#include "base/time/time.h"
#include "chrome/browser/page_load_metrics/chrome_navigation_initiator.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_handler.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_utils.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/pref_names.h"
#include "components/contextual_search/contextual_search_types.h"
#include "components/contextual_search/input_state_model.h"
#include "components/contextual_tasks/public/features.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/lens/lens_url_utils.h"
#include "components/metrics/metrics_provider.h"
#include "components/omnibox/browser/autocomplete_match_type.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/page_navigator.h"
#include "net/base/url_util.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "third_party/omnibox_proto/chrome_aim_entry_point.pb.h"
#include "ui/base/models/menu_model.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#endif


ComposeboxOmniboxClient::ComposeboxOmniboxClient(
    Profile* profile,
    content::WebContents* web_contents,
    ComposeboxHandler* composebox_handler)
    : ContextualOmniboxClient(profile, web_contents),
      composebox_handler_(composebox_handler) {}

ComposeboxOmniboxClient::~ComposeboxOmniboxClient() = default;

metrics::OmniboxEventProto::PageClassification
ComposeboxOmniboxClient::GetPageClassification(bool is_prefetch) const {
  return metrics::OmniboxEventProto::NTP_COMPOSEBOX;
}

std::optional<lens::ContextualInputData>
ComposeboxOmniboxClient::GetContextualInputData() const {
  if (composebox_handler_) {
    return composebox_handler_->context_input_data();
  }
  return std::nullopt;
}

void ComposeboxOmniboxClient::OnAutocompleteAccept(
    const GURL& destination_url,
    TemplateURLRef::PostContent* post_content,
    ui::mojom::WindowOpenDisposition disposition,
    ui::PageTransition transition,
    omnibox::AutocompleteMatchType match_type,
    base::TimeTicks match_selection_timestamp,
    bool destination_url_entered_without_scheme,
    bool destination_url_entered_with_http_scheme,
    const std::u16string& text,
    const AutocompleteMatch& match,
    const AutocompleteMatch& alternative_nav_match) {
  const std::map<std::string, std::string>& additional_params =
      lens::GetParametersMapWithoutQuery(destination_url);

  std::string query_text;
  net::GetValueForKeyInQuery(destination_url, "q", &query_text);
  composebox_handler_->SubmitQuery(
      query_text, disposition,
      GetAimEntryPoint(GetPageClassification(/*is_prefetch=*/false),
                       composebox_handler_->GetContextualSessionHandle()),
      additional_params, /*is_voice_search=*/false);
}

std::optional<page_load_metrics::NavigationInitiator>
ComposeboxOmniboxClient::GetNavigationInitiator() const {
  // TODO(crbug.com/517725655): Revisit renaming or splitting
  // `kNewTabPageAiMode` (e.g., to `kNewTabPageComposebox`) as Composebox
  // queries increasingly route to SRP rather than AI Mode.
  return chrome_navigation_initiator::kNewTabPageAiMode;
}

ComposeboxHandler::ComposeboxHandler(
    mojo::PendingReceiver<composebox::mojom::PageHandler> pending_handler,
    mojo::PendingReceiver<searchbox::mojom::PageHandler>
        pending_searchbox_handler,
    mojo::PendingRemote<searchbox::mojom::Page> pending_searchbox_page,
    Profile* profile,
    content::WebContents* web_contents,
    GetSessionHandleCallback get_session_callback,
    ClearSessionHandleCallback clear_session_callback)
    : ComposeboxHandler(std::move(pending_handler),
                        std::move(pending_searchbox_handler),
                        std::move(pending_searchbox_page),
                        profile,
                        web_contents,
                        std::make_unique<ComposeboxOmniboxClient>(profile,
                                                                  web_contents,
                                                                  this),
                        std::move(get_session_callback),
                        std::move(clear_session_callback),
                        /*screenshare_delegate=*/nullptr) {}

ComposeboxHandler::ComposeboxHandler(
    mojo::PendingReceiver<composebox::mojom::PageHandler> pending_handler,
    mojo::PendingReceiver<searchbox::mojom::PageHandler>
        pending_searchbox_handler,
    mojo::PendingRemote<searchbox::mojom::Page> pending_searchbox_page,
    Profile* profile,
    content::WebContents* web_contents,
    std::unique_ptr<OmniboxClient> omnibox_client,
    GetSessionHandleCallback get_session_callback,
    ClearSessionHandleCallback clear_session_callback,
    ContextualSearchboxScreenshareController::Delegate* screenshare_delegate)
    : ContextualSearchboxHandler(std::move(pending_searchbox_handler),
                                 std::move(pending_searchbox_page),
                                 profile,
                                 web_contents,
                                 std::move(omnibox_client),
                                 std::move(get_session_callback),
                                 screenshare_delegate),
      clear_session_callback_(std::move(clear_session_callback)),
      handler_(this, std::move(pending_handler)) {
  // Set the callback for getting suggest inputs from the session.
  // The session is owned by WebUI controller and accessed via callback.
  // It is safe to use Unretained because omnibox client is owned by `this`.
  auto* contextual_client = static_cast<ContextualOmniboxClient*>(client());
  contextual_client->SetSuggestInputsCallback(base::BindRepeating(
      &ComposeboxHandler::GetSuggestInputs, base::Unretained(this)));
  contextual_client->SetHasPreviousSubmittedThreadContextCallback(
      base::BindRepeating(
          &ComposeboxHandler::SessionHandleHasPreviousSubmittedThreadContext,
          base::Unretained(this)));
  autocomplete_controller_observation_.Observe(autocomplete_controller());
}

ComposeboxHandler::~ComposeboxHandler() = default;

void ComposeboxHandler::FocusChanged(bool focused) {
  // Unimplemented. Currently the composebox session is tied to when it is
  // connected/disconnected from the DOM, so this is not needed.
}

void ComposeboxHandler::ClearSessionHandle() {
  if (clear_session_callback_) {
    clear_session_callback_.Run();
  }
}

void ComposeboxHandler::HandleLensButtonClick() {
  // Ignore, intentionally unimplemented for NTP.
}

void ComposeboxHandler::HandleFileUpload(bool is_image) {
  // Ignore, intentionally unimplemented for NTP.
}

void ComposeboxHandler::StartPlatformVoiceRecognition() {
  // Ignore, intentionally unimplemented for NTP.
}

void ComposeboxHandler::OnContextMenuOpened() {
  if (contextual_tasks::GetIsContextualTasksLazyFetchClusterInfoEnabled()) {
    auto* session_handle = GetContextualSessionHandle();
    if (session_handle && session_handle->GetController()) {
      session_handle->GetController()->TriggerFetchClusterInfo();
    }
  }
}

void ComposeboxHandler::NotifyComposeboxQuerySubmittedWithContext() {
#if !BUILDFLAG(IS_ANDROID)
  if (!web_contents_) {
    return;
  }
  auto* browser_window_interface =
      webui::GetBrowserWindowInterface(web_contents_);
  if (!browser_window_interface) {
    return;
  }
  auto* user_education_interface =
      BrowserUserEducationInterface::From(browser_window_interface);
  if (!user_education_interface) {
    return;
  }
  user_education_interface->NotifyFeaturePromoFeatureUsed(
      feature_engagement::kIPHDesktopRealboxContextualSearchFeature,
      FeaturePromoFeatureUsedAction::kClosePromoIfPresent);
#endif  // !BUILDFLAG(IS_ANDROID)
}

void ComposeboxHandler::NavigateUrl(const GURL& url) {
  if (!url.is_valid()) {
    return;
  }
  content::WebContents* current_web_contents = web_contents_.get();
  if (!current_web_contents) {
    return;
  }
  auto* browser_window_interface =
      webui::GetBrowserWindowInterface(current_web_contents);
  if (!browser_window_interface) {
    return;
  }
  content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui::PAGE_TRANSITION_LINK);
  browser_window_interface->OpenURL(std::move(params),
                                    /*navigation_handle_callback=*/{});
}

std::optional<page_load_metrics::NavigationInitiator>
ComposeboxHandler::GetNavigationInitiator() const {
  return static_cast<const SearchboxOmniboxClient*>(client())
      ->GetNavigationInitiator();
}

void ComposeboxHandler::CloseLensOverlayFromWebUI(
    composebox::mojom::LensOverlayDismissalSource dismissal_source) {
  // Ignore, intentionally unimplemented for NTP.
}

// Required by composebox::mojom::PageHandler. Delegates to the base class
// ContextualSearchboxHandler which does not implement that interface.
void ComposeboxHandler::SetSmartTabSharingActive(bool active) {
#if !BUILDFLAG(IS_ANDROID)
  ContextualSearchboxHandler::SetSmartTabSharingActive(active);
#endif
}

// Required by composebox::mojom::PageHandler. Delegates to the base class
// ContextualSearchboxHandler which does not implement that interface.
void ComposeboxHandler::GetSmartTabSharingActive(
    GetSmartTabSharingActiveCallback callback) {
#if !BUILDFLAG(IS_ANDROID)
  ContextualSearchboxHandler::GetSmartTabSharingActive(std::move(callback));
#else
  std::move(callback).Run(false);
#endif
}

void ComposeboxHandler::ExecuteAction(uint8_t line,
                                      uint8_t action_index,
                                      const GURL& url,
                                      base::TimeTicks match_selection_timestamp,
                                      uint8_t mouse_button,
                                      bool alt_key,
                                      bool ctrl_key,
                                      bool meta_key,
                                      bool shift_key) {
  mojo::ReportBadMessage("Composebox does not have actions");
}

void ComposeboxHandler::OnThumbnailRemoved() {
  mojo::ReportBadMessage("No thumbnails in composebox input");
}

void ComposeboxHandler::ClearFiles(bool should_block_auto_suggested_tabs) {
  ContextualSearchboxHandler::ClearFiles(should_block_auto_suggested_tabs);
  // Reset the AIM tool mode to not include file upload if it currently does.
  if (GetInputState().active_tool ==
      omnibox::ToolMode::TOOL_MODE_IMAGE_GEN_UPLOAD) {
    if (auto* model = input_state_model()) {
      model->SetActiveTool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
    }
  }
}

void ComposeboxHandler::SubmitQuery(const std::string& query_text,
                                    uint8_t mouse_button,
                                    bool alt_key,
                                    bool ctrl_key,
                                    bool meta_key,
                                    bool shift_key,
                                    bool is_voice_search) {
  const ui::mojom::WindowOpenDisposition disposition = ui::DispositionFromClick(
      /*middle_button=*/mouse_button == 1, alt_key, ctrl_key, meta_key,
      shift_key);
  auto* session_handle = GetContextualSessionHandle();
  omnibox::ChromeAimEntryPoint aim_entry_point = GetAimEntryPoint(
      client()->GetPageClassification(/*is_prefetch=*/false), session_handle);

  if (auto* metrics_recorder = GetMetricsRecorder()) {
    int file_count = 0;
    if (session_handle) {
      file_count = session_handle->GetUploadedContextFileInfos().size();
    }
    metrics_recorder->RecordNoAcMatchSubmitQuery(query_text.size(), file_count,
                                                 /*is_ac_match=*/false);
  }

  SubmitQuery(query_text, disposition, aim_entry_point,
              /*additional_params=*/{}, is_voice_search);
}

void ComposeboxHandler::SubmitQuery(
    const std::string& query_text,
    ui::mojom::WindowOpenDisposition disposition,
    omnibox::ChromeAimEntryPoint aim_entrypoint,
    std::map<std::string, std::string> additional_params,
    bool is_voice_search) {
  if (!input_state_model()) {
    InitializeInputStateModel();
    if (!input_state_model()) {
      return;
    }
  }

  if (auto* metrics_recorder = GetMetricsRecorder()) {
    // Record AIM tool and model mode on query submission.
    const auto& input_state = GetInputState();
    metrics_recorder->RecordModesOnSubmission(
        input_state.active_tool, input_state.active_model,
        input_state_model()->GetEffectiveInputTypes());
  }

  ContextualizeQueryAndOpenUrl(query_text, disposition, aim_entrypoint,
                               std::move(additional_params), is_voice_search);
}

void ComposeboxHandler::ProcessContextAndOpenUrl(
    GURL url,
    const ui::mojom::WindowOpenDisposition disposition) {
  auto weak_this = weak_ptr_factory_.GetWeakPtr();
  ContextualSearchboxHandler::ProcessContextAndOpenUrl(url, disposition);
  if (!weak_this) {
    return;
  }
  // To keep the current composebox in a valid state after passing along its
  // session handle and input state model, clear both of these values. This
  // way the state will reset on the next use of the composebox. Clear the
  // session handle before initializing the input state model, so the model
  // gets a fresh handle.
  ResetInputStateModel();
  ClearSessionHandle();
  InitializeInputStateModel();
  // This is technically wrong, it'll start a new session for the composebox
  // even before its been opened. This is needed to re-request the cluster info
  // for the composebox.
  // TODO(crbug.com/491871526): Re-request cluster info when needed, not on
  // navigation.
  auto* contextual_session_handle = GetContextualSessionHandle();
  if (contextual_session_handle) {
    contextual_session_handle->NotifySessionStarted();
  }
}

void ComposeboxHandler::CanShowNextboxAnimation(
    CanShowNextboxAnimationCallback callback) {
  PrefService* prefs = profile_->GetPrefs();
  const base::DictValue& state_dict =
      prefs->GetDict(prefs::kContextMenuAnimationState);

  int lifetime_count = state_dict.FindInt("nextbox_lifetime_count").value_or(0);
  if (lifetime_count >=
      omnibox::kContextMenuAnimationLifetimeLimit.Get()) {
    std::move(callback).Run(false);
    return;
  }

  base::Time last_impression_time =
      base::ValueToTime(state_dict.Find("nextbox_last_impression_time"))
          .value_or(base::Time());
  int daily_count = state_dict.FindInt("nextbox_daily_count").value_or(0);

  base::Time today_time = base::Time::Now().LocalMidnight();

  if (last_impression_time != today_time) {
    daily_count = 0;
  }

  bool can_show =
      daily_count < omnibox::kContextMenuAnimationDailyLimit.Get();
  std::move(callback).Run(can_show);
}

void ComposeboxHandler::RecordNextboxAnimationImpression(bool shown) {
  base::UmaHistogramBoolean(
      "Omnibox.ContextMenu.AnimationShown.ContextualTasks", shown);

  if (!shown) {
    return;
  }

  PrefService* prefs = profile_->GetPrefs();
  const base::DictValue& state_dict =
      prefs->GetDict(prefs::kContextMenuAnimationState);

  base::Time last_impression_time =
      base::ValueToTime(state_dict.Find("nextbox_last_impression_time"))
          .value_or(base::Time());
  int daily_count = state_dict.FindInt("nextbox_daily_count").value_or(0);
  int lifetime_count = state_dict.FindInt("nextbox_lifetime_count").value_or(0);

  base::Time today_time = base::Time::Now().LocalMidnight();

  if (last_impression_time != today_time) {
    daily_count = 0;
  }

  if (lifetime_count <
          omnibox::kContextMenuAnimationLifetimeLimit.Get() &&
      daily_count < omnibox::kContextMenuAnimationDailyLimit.Get()) {
    daily_count++;
    lifetime_count++;

    ScopedDictPrefUpdate update(profile_->GetPrefs(),
                                prefs::kContextMenuAnimationState);
    update->Set("nextbox_last_impression_time", base::TimeToValue(today_time));
    update->Set("nextbox_daily_count", daily_count);
    update->Set("nextbox_lifetime_count", lifetime_count);
  }
}
