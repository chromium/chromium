// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/omnibox_everywhere/omnibox_everywhere_handler.h"

#include <string>
#include <utility>

#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/omnibox/omnibox_context_menu_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_fre_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_prefs.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere_service.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_omnibox_client.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_utils.h"
#include "chrome/browser/ui/webui/metrics_reporter/metrics_reporter.h"
#include "chrome/browser/ui/webui/omnibox_everywhere/omnibox_everywhere_hotkey_bubble_view.h"
#include "chrome/browser/ui/webui/omnibox_everywhere/omnibox_everywhere_ui.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/omnibox_pref_names.h"
#include "components/omnibox/browser/searchbox.mojom-shared.h"
#include "components/prefs/pref_service.h"
#include "components/search/search.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/accelerators/command.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/webui/web_ui_util.h"
#include "ui/base/window_open_disposition_utils.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace {

// Query parameter key ("gs_ivs" = "Google Search Input Voice Search") and
// value ("1") used by Google Search (matching ComposeboxQueryController and
// New Tab Page voice search) to signal that the query was initiated via speech
// recognition, allowing Google Search to return voice-optimized results.
constexpr char kVoiceSearchQueryParameterKey[] = "gs_ivs";
constexpr char kVoiceSearchQueryParameterValue[] = "1";

omnibox_everywhere::FreStage MojoFreStageToFreStage(
    searchbox::mojom::FreStage stage) {
  switch (stage) {
    case searchbox::mojom::FreStage::kNone:
      return omnibox_everywhere::FreStage::kNone;
    case searchbox::mojom::FreStage::kIntroModal:
      return omnibox_everywhere::FreStage::kIntroModal;
    case searchbox::mojom::FreStage::kShortcutSetupChin:
      return omnibox_everywhere::FreStage::kShortcutSetupChin;
    case searchbox::mojom::FreStage::kShortcutReminderChin:
      return omnibox_everywhere::FreStage::kShortcutReminderChin;
  }
}

searchbox::mojom::FreStage FreStageToMojoFreStage(
    omnibox_everywhere::FreStage stage) {
  switch (stage) {
    case omnibox_everywhere::FreStage::kNone:
      return searchbox::mojom::FreStage::kNone;
    case omnibox_everywhere::FreStage::kIntroModal:
      return searchbox::mojom::FreStage::kIntroModal;
    case omnibox_everywhere::FreStage::kShortcutSetupChin:
      return searchbox::mojom::FreStage::kShortcutSetupChin;
    case omnibox_everywhere::FreStage::kShortcutReminderChin:
      return searchbox::mojom::FreStage::kShortcutReminderChin;
  }
}

class OmniboxEverywhereClient : public ContextualOmniboxClient {
 public:
  OmniboxEverywhereClient(Profile* profile,
                          content::WebContents* web_contents,
                          OmniboxEverywhereService* service)
      : ContextualOmniboxClient(profile, web_contents), service_(service) {}
  ~OmniboxEverywhereClient() override = default;

  metrics::OmniboxEventProto::PageClassification GetPageClassification(
      bool is_prefetch) const override {
    return metrics::OmniboxEventProto::OMNIBOX_EVERYWHERE;
  }

  // Base class SearchboxOmniboxClient::OnAutocompleteAccept invokes
  // web_contents_->OpenURL(...) directly on the WebContents, which for
  // Omnibox Everywhere is the standalone popup widget. Omnibox Everywhere
  // routes all navigations to the browser window and dismisses the popup via
  // OmniboxEverywhereService::OpenQueryUrl, so we intentionally override and
  // bypass the base class navigation.
  void OnAutocompleteAccept(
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
      const AutocompleteMatch& alternative_nav_match) override {
    if (!service_) {
      return;
    }
    std::string extra_headers;
    for (const auto& header : match.extra_headers) {
      base::StrAppend(&extra_headers,
                      {header.first, ": ", header.second, "\r\n"});
    }
    service_->OpenQueryUrl(destination_url, disposition, transition,
                           extra_headers);
  }

  void OpenUrl(GURL gurl,
               ui::mojom::WindowOpenDisposition disposition) override {
    if (service_) {
      service_->OpenQueryUrl(gurl, disposition, ui::PAGE_TRANSITION_GENERATED,
                             /*extra_headers=*/"");
    }
  }

 private:
  raw_ptr<OmniboxEverywhereService> service_;
};

}  // namespace

OmniboxEverywhereHandler::OmniboxEverywhereHandler(
    mojo::PendingReceiver<searchbox::mojom::PageHandler> pending_page_handler,
    mojo::PendingRemote<searchbox::mojom::Page> pending_page,
    MetricsReporter* metrics_reporter,
    content::WebUI* web_ui,
    OmniboxEverywhereService* service,
    GetSessionHandleCallback get_session_callback,
    ContextualSearchboxScreenshareController::Delegate* screenshare_delegate)
    : ContextualSearchboxHandler(
          std::move(pending_page_handler),
          std::move(pending_page),
          Profile::FromWebUI(web_ui),
          web_ui->GetWebContents(),
          std::make_unique<OmniboxEverywhereClient>(Profile::FromWebUI(web_ui),
                                                    web_ui->GetWebContents(),
                                                    service),
          std::move(get_session_callback),
          screenshare_delegate),
      service_(service) {
  static_cast<ContextualOmniboxClient*>(client())->SetSuggestInputsCallback(
      base::BindRepeating(&OmniboxEverywhereHandler::GetSuggestInputs,
                          base::Unretained(this)));
  autocomplete_controller_observation_.Observe(autocomplete_controller());
  if (auto* aim_eligibility_service =
          AimEligibilityServiceFactory::GetForProfile(profile_)) {
    aim_eligibility_subscription_ =
        aim_eligibility_service->RegisterEligibilityChangedCallback(
            base::BindRepeating(
                &OmniboxEverywhereHandler::OnAiModeEligibilityOrPrefChanged,
                base::Unretained(this)));
  }
  if (profile_ && profile_->GetPrefs()) {
    pref_change_registrar_.Init(profile_->GetPrefs());
    pref_change_registrar_.Add(
        omnibox_everywhere::prefs::kOmniboxEverywhereShowAiMode,
        base::BindRepeating(
            &OmniboxEverywhereHandler::OnAiModeEligibilityOrPrefChanged,
            base::Unretained(this)));
  }

  if (service_ && service_->fre_controller()) {
    fre_state_subscription_ =
        service_->fre_controller()->RegisterStateChangedCallback(
            base::BindRepeating(&OmniboxEverywhereHandler::PushFreState,
                                base::Unretained(this)));
  }

  if (g_browser_process && g_browser_process->profile_manager()) {
    profile_attributes_storage_observation_.Observe(
        &g_browser_process->profile_manager()->GetProfileAttributesStorage());
  }
  PushFreState();
  PushSearchEngineInfo();
  PushProfileInfo();

  // Explicitly initialize the `InputStateModel` for the standalone Omnibox
  // Everywhere searchbox. This ensures that dynamic context menu items and
  // input tools are available immediately from the classic Omnibox view before
  // transitioning into Composebox view.
  InitializeInputStateModel();
}

OmniboxEverywhereHandler::~OmniboxEverywhereHandler() {
  omnibox_everywhere::OmniboxEverywhereHotkeyBubbleView::CloseIfOpen();
  if (service_) {
    service_->OnHotkeyDropdownClosed();
  }
}

void OmniboxEverywhereHandler::OnDriveUploadClicked(
    OnDriveUploadClickedCallback callback) {
  // Notify the service that the Google Drive picker is being opened so it can
  // suppress auto-dismissal of the standalone Omnibox Everywhere widget.
  if (service_) {
    service_->OnDrivePickerOpened();
  }

  // Since the Omnibox Everywhere widget is a standalone popup without a native
  // embedding browser window, we must dynamically associate the WebContents
  // with the latest active browser window interface. Doing this on each click
  // ensures that even if the previously associated browser tab/window was
  // closed, the flow can still resolve a valid BrowserWindowInterface and
  // successfully reopen the modal picker dialog. If no active browser window
  // exists (e.g. Chrome is running in the background), we pass nullptr and
  // let the DrivePickerHostController handle the top-level dialog.
  ProfileBrowserCollection* profile_collection =
      ProfileBrowserCollection::GetForProfile(profile_);
  CHECK(profile_collection);
  BrowserWindowInterface* active_bwi =
      profile_collection->GetLastActiveBrowser();
  webui::SetBrowserWindowInterface(web_contents_, active_bwi);

  ContextualSearchboxHandler::OnDriveUploadClicked(std::move(callback));
}

void OmniboxEverywhereHandler::StartScreenshare(
    bool prefer_entire_screen,
    StartScreenshareCallback callback) {
  if (auto* omnibox_everywhere_ui =
          OmniboxContextMenuController::GetOmniboxEverywhereUI(web_contents_)) {
    omnibox_everywhere_ui->ExecuteScreenshotOption(
        prefer_entire_screen ? OmniboxEverywhereUI::kScreenshotEntireScreen
                             : OmniboxEverywhereUI::kScreenshotWindow,
        screenshare_controller_ ? screenshare_controller_->GetWeakPtr()
                                : nullptr);
  }
  std::move(callback).Run(std::nullopt);
}

void OmniboxEverywhereHandler::CaptureRegionScreenshot(
    CaptureRegionScreenshotCallback callback) {
  if (auto* omnibox_everywhere_ui =
          OmniboxContextMenuController::GetOmniboxEverywhereUI(web_contents_)) {
    omnibox_everywhere_ui->ExecuteScreenshotOption(
        OmniboxEverywhereUI::kScreenshotRegion,
        screenshare_controller_ ? screenshare_controller_->GetWeakPtr()
                                : nullptr);
  }
  std::move(callback).Run(std::nullopt);
}

void OmniboxEverywhereHandler::CleanupDrivePicker() {
  ContextualSearchboxHandler::CleanupDrivePicker();
  // Notify the service that the Drive picker has closed (either via success,
  // cancel, or error) so that the widget can regain focus and restore standard
  // auto-dismissal.
  if (service_) {
    service_->OnDrivePickerClosed();
  }
}

void OmniboxEverywhereHandler::SubmitQuery(const std::string& query_text,
                                           uint8_t mouse_button,
                                           bool alt_key,
                                           bool ctrl_key,
                                           bool meta_key,
                                           bool shift_key,
                                           bool is_voice_search) {
  if (!is_voice_search && OmniboxEverywhereUI::IsFuseboxEnabled(profile_)) {
    ContextualSearchboxHandler::SubmitQuery(query_text, mouse_button, alt_key,
                                            ctrl_key, meta_key, shift_key,
                                            is_voice_search);
    return;
  }

  // In classic Omnibox mode, unlike Composebox mode (which handles contextual
  // file/tab attachments via ComposeboxEverywhereHandler and routes through
  // ComposeboxQueryController), there are no contextual attachments. Voice
  // searches from classic Omnibox mode, and typed queries when AI Mode is
  // unavailable, should navigate directly to the user's default search provider
  // rather than being routed to AI Mode (udm=50).
  //
  // Unlike the New Tab Page, which can perform a client-side navigation inside
  // its own tab, Omnibox Everywhere runs in a standalone popup window. We must
  // route query submissions through OpenUrl so that the navigation redirects
  // to the active browser window/tab and dismisses the popup widget.
  //
  // This override lives specifically in OmniboxEverywhereHandler to avoid
  // altering default behavior in the shared base ContextualSearchboxHandler.
  TemplateURLService* template_url_service = client()->GetTemplateURLService();
  if (!template_url_service) {
    return;
  }
  const TemplateURL* default_provider =
      template_url_service->GetDefaultSearchProvider();
  if (!default_provider) {
    return;
  }

  TemplateURLRef::SearchTermsArgs search_terms_args(
      base::UTF8ToUTF16(query_text));
  if (is_voice_search &&
      search::DefaultSearchProviderIsGoogle(template_url_service)) {
    search_terms_args.additional_query_params = base::StrCat(
        {kVoiceSearchQueryParameterKey, "=", kVoiceSearchQueryParameterValue});
  }

  const ui::mojom::WindowOpenDisposition disposition = ui::DispositionFromClick(
      /*middle_button=*/mouse_button == 1, alt_key, ctrl_key, meta_key,
      shift_key);
  GURL search_url = GURL(default_provider->url_ref().ReplaceSearchTerms(
      search_terms_args, template_url_service->search_terms_data()));
  ClearFiles(/*should_block_auto_suggested_tabs=*/false,
             /*query_submitted=*/true);
  client()->OpenUrl(search_url, disposition);
}

void OmniboxEverywhereHandler::OpenProfilePicker() {
  if (service_) {
    service_->ShowProfilePicker();
  }
}

void OmniboxEverywhereHandler::ActivateKeyword(
    uint8_t line,
    const GURL& url,
    base::TimeTicks match_selection_timestamp,
    searchbox::mojom::KeywordActivationMethod activation_method) {
  // OmniboxEverywhere does not make use of OmniboxEditModel. Keyword mode is
  // handled directly by the frontend SearchboxMixin.
}

void OmniboxEverywhereHandler::OnAiModeEligibilityOrPrefChanged() {
  InitializeInputStateModel();
  if (page()) {
    page()->UpdateAimPopupEligibility(
        OmniboxEverywhereUI::IsFuseboxEnabled(profile_));
  }
}

void OmniboxEverywhereHandler::ProcessContextAndOpenUrl(
    GURL url,
    const ui::mojom::WindowOpenDisposition disposition) {
  ContextualSearchboxHandler::ProcessContextAndOpenUrl(
      std::move(url),
      OmniboxEverywhereService::ShouldOpenQueryInNewWindow(disposition)
          ? ui::mojom::WindowOpenDisposition::kNewWindow
          : disposition);
}

void OmniboxEverywhereHandler::OpenUrl(
    GURL url,
    const ui::mojom::WindowOpenDisposition disposition,
    base::OnceCallback<void(content::NavigationHandle&)>
        navigation_handle_callback) {
  if (service_) {
    service_->OpenQueryUrl(url, disposition, ui::PAGE_TRANSITION_GENERATED,
                           /*extra_headers=*/"",
                           std::move(navigation_handle_callback));
  }
}

bool OmniboxEverywhereHandler::SupportsKeywordMode() const {
  return true;
}

void OmniboxEverywhereHandler::OnTemplateURLServiceChanged() {
  ContextualSearchboxHandler::OnTemplateURLServiceChanged();
  PushSearchEngineInfo();
}

void OmniboxEverywhereHandler::DismissFre(searchbox::mojom::FreStage stage) {
  if (service_ && service_->fre_controller()) {
    service_->fre_controller()->OnStageDismissed(MojoFreStageToFreStage(stage));
  }
}

void OmniboxEverywhereHandler::RecordFreImpression(
    searchbox::mojom::FreStage stage) {
  // Ignore impressions unless the WebContents is visibly presented and the
  // popup is actively shown (not closing, minimized, or demoted).
  if (!web_contents_ ||
      web_contents_->GetVisibility() != content::Visibility::VISIBLE ||
      !service_ || !service_->IsPopupVisibleForProfile() ||
      !service_->fre_controller()) {
    return;
  }
  service_->fre_controller()->IncrementImpression(
      MojoFreStageToFreStage(stage));
}

void OmniboxEverywhereHandler::SetHotkey(const std::string& hotkey_spec) {
  PrefService* local_state =
      g_browser_process ? g_browser_process->local_state() : nullptr;
  if (local_state) {
    omnibox_everywhere::prefs::SetOmniboxEverywhereHotkey(local_state,
                                                          hotkey_spec);
  }
}

void OmniboxEverywhereHandler::ShowHotkeyDropdown(
    const gfx::Rect& anchor_bounds,
    ShowHotkeyDropdownCallback callback) {
  if (!web_contents_) {
    std::move(callback).Run();
    return;
  }

  views::Widget* widget = views::Widget::GetWidgetForNativeWindow(
      web_contents_->GetTopLevelNativeWindow());
  if (!widget) {
    std::move(callback).Run();
    return;
  }

  gfx::Rect screen_anchor_bounds =
      anchor_bounds + web_contents_->GetContainerBounds().OffsetFromOrigin();

  // Close any existing bubble before notifying the service to avoid re-entrancy
  // where the old bubble's close callback resets the newly opened state.
  omnibox_everywhere::OmniboxEverywhereHotkeyBubbleView::CloseIfOpen();

  if (service_) {
    service_->OnHotkeyDropdownOpened();
  }

  omnibox_everywhere::OmniboxEverywhereHotkeyBubbleView::Show(
      widget, screen_anchor_bounds,
      base::BindRepeating(&OmniboxEverywhereHandler::SetHotkey,
                          weak_ptr_factory_.GetWeakPtr()),
      base::BindOnce(&OmniboxEverywhereHandler::OnHotkeyDropdownClosed,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void OmniboxEverywhereHandler::OnHotkeyDropdownClosed(
    ShowHotkeyDropdownCallback callback) {
  if (service_) {
    service_->OnHotkeyDropdownClosed();
  }
  std::move(callback).Run();
}

void OmniboxEverywhereHandler::PushFreState() {
  if (!page_.is_bound()) {
    return;
  }
  PrefService* local_state =
      g_browser_process ? g_browser_process->local_state() : nullptr;
  auto state = searchbox::mojom::FreState::New();
  omnibox_everywhere::FreStage current_stage =
      (service_ && service_->fre_controller())
          ? service_->fre_controller()->GetCurrentStage()
          : omnibox_everywhere::FreStage::kNone;
  state->stage = FreStageToMojoFreStage(current_stage);
  state->is_google_dse =
      (service_ && service_->fre_controller())
          ? service_->fre_controller()->IsDefaultSearchProviderGoogle()
          : true;
  if (omnibox_everywhere::prefs::HasOmniboxEverywhereHotkey(local_state)) {
    ui::Accelerator current_accelerator =
        omnibox_everywhere::prefs::GetOmniboxEverywhereHotkey(local_state);
    state->current_hotkey_tokens =
        omnibox_everywhere::prefs::GetOmniboxEverywhereHotkeyTokens(
            current_accelerator);
  }
  page()->SetFreState(std::move(state));
}

void OmniboxEverywhereHandler::OpenHotkeySettings() {
  chrome::ShowSettingsSubPageForProfile(profile_, chrome::kSearchSubPage);
}

void OmniboxEverywhereHandler::OnEscapePressed() {
  if (service_) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&OmniboxEverywhereService::HidePopup,
                                  base::Unretained(service_)));
  }
}

void OmniboxEverywhereHandler::PushOtherEligibleProfilesForSwitch() {
  if (auto* omnibox_everywhere_ui =
          OmniboxContextMenuController::GetOmniboxEverywhereUI(web_contents_)) {
    omnibox_everywhere_ui->PushOtherEligibleProfilesForSwitch();
  }
}

void OmniboxEverywhereHandler::OnProfileAdded(
    const base::FilePath& profile_path) {
  PushOtherEligibleProfilesForSwitch();
}

void OmniboxEverywhereHandler::OnProfileWasRemoved(
    const base::FilePath& profile_path,
    const std::u16string& profile_name) {
  PushOtherEligibleProfilesForSwitch();
}

void OmniboxEverywhereHandler::OnProfileIsOmittedChanged(
    const base::FilePath& profile_path) {
  PushOtherEligibleProfilesForSwitch();
}

void OmniboxEverywhereHandler::OnProfileAvatarChanged(
    const base::FilePath& profile_path) {
  if (profile_ && profile_->GetPath() == profile_path) {
    PushProfileInfo();
  } else {
    PushOtherEligibleProfilesForSwitch();
  }
}

void OmniboxEverywhereHandler::OnProfileHighResAvatarLoaded(
    const base::FilePath& profile_path) {
  if (profile_ && profile_->GetPath() == profile_path) {
    PushProfileInfo();
  } else {
    PushOtherEligibleProfilesForSwitch();
  }
}

void OmniboxEverywhereHandler::OnProfileNameChanged(
    const base::FilePath& profile_path,
    const std::u16string& old_profile_name) {
  if (profile_ && profile_->GetPath() == profile_path) {
    PushProfileInfo();
  } else {
    PushOtherEligibleProfilesForSwitch();
  }
}

void OmniboxEverywhereHandler::OnProfilesOrderChanged() {
  PushOtherEligibleProfilesForSwitch();
}

void OmniboxEverywhereHandler::PushProfileInfo() {
  if (!g_browser_process || !g_browser_process->profile_manager() ||
      !profile_ || !page()) {
    return;
  }

  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile_->GetPath());
  if (!entry) {
    return;
  }

  gfx::Image icon = profiles::GetSizedAvatarIcon(
      entry->GetAvatarIcon(OmniboxEverywhereUI::kProfileAvatarSizePx),
      OmniboxEverywhereUI::kProfileAvatarSizePx,
      OmniboxEverywhereUI::kProfileAvatarSizePx);
  std::string profile_avatar_url = webui::GetBitmapDataUrl(icon.AsBitmap());

  page()->UpdateProfileInfo(GURL(profile_avatar_url),
                            base::UTF16ToUTF8(entry->GetName()),
                            base::UTF16ToUTF8(entry->GetUserName()));
}

// static
searchbox::mojom::SearchEngineInfoPtr
OmniboxEverywhereHandler::GetSearchEngineInfo(
    const TemplateURLService* template_url_service) {
  const TemplateURL* default_provider =
      template_url_service ? template_url_service->GetDefaultSearchProvider()
                           : nullptr;
  if (!default_provider) {
    return nullptr;
  }
  auto info = searchbox::mojom::SearchEngineInfo::New();
  info->placeholder_text = l10n_util::GetStringFUTF8(
      IDS_OMNIBOX_PLACEHOLDER_TEXT, default_provider->short_name());
  info->icon_path = GetDefaultSearchProviderIcon(template_url_service,
                                                 /*is_dark_mode=*/false);
  info->dark_mode_icon_path =
      GetDefaultSearchProviderIcon(template_url_service, /*is_dark_mode=*/true);
  return info;
}

void OmniboxEverywhereHandler::PushSearchEngineInfo() {
  if (!page_.is_bound()) {
    return;
  }
  page()->SetSearchEngineInfo(GetSearchEngineInfo(GetTemplateURLService()));
}

void OmniboxEverywhereHandler::AddFileContextToPage(
    const base::UnguessableToken& token,
    searchbox::mojom::SelectedFileInfoPtr file_info) {
  if (auto* omnibox_everywhere_ui =
          OmniboxContextMenuController::GetOmniboxEverywhereUI(web_contents_)) {
    omnibox_everywhere_ui->AddScreenshotContextToken(token);
  }
  ContextualSearchboxHandler::AddFileContextToPage(token, std::move(file_info));
}

void OmniboxEverywhereHandler::AddFileContextFromBrowser(
    base::UnguessableToken token,
    searchbox::mojom::SelectedFileInfoPtr file_info) {
  if (auto* omnibox_everywhere_ui =
          OmniboxContextMenuController::GetOmniboxEverywhereUI(web_contents_)) {
    omnibox_everywhere_ui->AddFileContext(token, std::move(file_info));
  }
}

void OmniboxEverywhereHandler::OnContextUploadStatusChanged(
    const base::UnguessableToken& context_token,
    lens::MimeType mime_type,
    contextual_search::ContextUploadStatus context_upload_status,
    const std::optional<contextual_search::ContextUploadErrorType>&
        error_type) {
  ContextualSearchboxHandler::OnContextUploadStatusChanged(
      context_token, mime_type, context_upload_status, error_type);
  if (auto* omnibox_everywhere_ui =
          OmniboxContextMenuController::GetOmniboxEverywhereUI(web_contents_)) {
    omnibox_everywhere_ui->OnContextualInputStatusChanged(
        context_token, context_upload_status, error_type);
  }
}
