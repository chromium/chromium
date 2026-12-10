// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_HANDLER_H_

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_handler.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_screenshare_controller.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/prefs/pref_change_registrar.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"
#include "url/gurl.h"

class MetricsReporter;
class OmniboxEverywhereService;
class TemplateURLService;

namespace content {
class WebUI;
}

// Custom handler for OmniboxEverywhere searchbox.
// It owns its own OmniboxController and OmniboxEverywhereClient.
class OmniboxEverywhereHandler : public ContextualSearchboxHandler,
                                 public ProfileAttributesStorage::Observer {
 public:
  OmniboxEverywhereHandler(
      mojo::PendingReceiver<searchbox::mojom::PageHandler> pending_page_handler,
      mojo::PendingRemote<searchbox::mojom::Page> pending_page,
      MetricsReporter* metrics_reporter,
      content::WebUI* web_ui,
      OmniboxEverywhereService* service,
      GetSessionHandleCallback get_session_callback,
      ContextualSearchboxScreenshareController::Delegate* screenshare_delegate =
          nullptr);

  OmniboxEverywhereHandler(const OmniboxEverywhereHandler&) = delete;
  OmniboxEverywhereHandler& operator=(const OmniboxEverywhereHandler&) = delete;

  ~OmniboxEverywhereHandler() override;

  // Returns the default search engine's branding, or null if there is no
  // default search engine (e.g. disabled by policy). Used both to seed
  // `loadTimeData` on initial WebUI creation and to push live updates over
  // Mojo.
  static searchbox::mojom::SearchEngineInfoPtr GetSearchEngineInfo(
      const TemplateURLService* template_url_service);

  // searchbox::mojom::PageHandler:
  void ActivateKeyword(
      uint8_t line,
      const GURL& url,
      base::TimeTicks match_selection_timestamp,
      searchbox::mojom::KeywordActivationMethod activation_method) override;
  void OnThumbnailRemoved() override {}
  void SubmitQuery(const std::string& query_text,
                   uint8_t mouse_button,
                   bool alt_key,
                   bool ctrl_key,
                   bool meta_key,
                   bool shift_key,
                   bool is_voice_search) override;
  void DismissFre(searchbox::mojom::FreStage stage) override;
  void RecordFreImpression(searchbox::mojom::FreStage stage) override;
  void ShowHotkeyDropdown(const gfx::Rect& anchor_bounds,
                          ShowHotkeyDropdownCallback callback) override;
  void OpenHotkeySettings() override;
  void SetHotkey(const std::string& hotkey_spec);
  void StartScreenshare(bool prefer_entire_screen,
                        StartScreenshareCallback callback) override;
  void CaptureRegionScreenshot(
      CaptureRegionScreenshotCallback callback) override;
  void OnEscapePressed() override;

  // SearchboxHandler:
  bool SupportsKeywordMode() const override;
  void OnTemplateURLServiceChanged() override;

  // Overridden to intercept the Drive upload request, dynamically associate the
  // standalone WebContents with the latest active BrowserWindowInterface, and
  // update the OmniboxEverywhereService state.
  void OnDriveUploadClicked(OnDriveUploadClickedCallback callback) override;
  void OpenProfilePicker() override;

  // ContextualSearchboxHandler:
  void AddFileContextToPage(
      const base::UnguessableToken& token,
      searchbox::mojom::SelectedFileInfoPtr file_info) override;
  void ProcessContextAndOpenUrl(
      GURL url,
      const ui::mojom::WindowOpenDisposition disposition) override;
  void OpenUrl(GURL url,
               const ui::mojom::WindowOpenDisposition disposition,
               base::OnceCallback<void(content::NavigationHandle&)>
                   navigation_handle_callback) override;

  // Overridden to notify the OmniboxEverywhereService when the Drive picker is
  // dismissed, allowing the standalone widget to regain activation and focus.
  void CleanupDrivePicker() override;

  // ProfileAttributesStorage::Observer:
  void OnProfileAdded(const base::FilePath& profile_path) override;
  void OnProfileWasRemoved(const base::FilePath& profile_path,
                           const std::u16string& profile_name) override;
  void OnProfileIsOmittedChanged(const base::FilePath& profile_path) override;
  void OnProfileAvatarChanged(const base::FilePath& profile_path) override;
  void OnProfileHighResAvatarLoaded(
      const base::FilePath& profile_path) override;
  void OnProfileNameChanged(const base::FilePath& profile_path,
                            const std::u16string& old_profile_name) override;
  void OnProfilesOrderChanged() override;

  // Overridden to route file attachments and status changes to
  // OmniboxEverywhereUI so they can be dispatched or buffered for
  // ComposeboxEverywhereHandler.
  void AddFileContextFromBrowser(
      base::UnguessableToken token,
      searchbox::mojom::SelectedFileInfoPtr file_info) override;
  void OnContextUploadStatusChanged(
      const base::UnguessableToken& context_token,
      lens::MimeType mime_type,
      contextual_search::ContextUploadStatus context_upload_status,
      const std::optional<contextual_search::ContextUploadErrorType>&
          error_type) override;

 private:
  void OnAiModeEligibilityOrPrefChanged();
  void OnHotkeyDropdownClosed(ShowHotkeyDropdownCallback callback);
  void PushFreState();
  void PushProfileInfo();
  void PushOtherEligibleProfilesForSwitch();
  void PushSearchEngineInfo();

  raw_ptr<OmniboxEverywhereService> service_;
  base::CallbackListSubscription aim_eligibility_subscription_;
  base::CallbackListSubscription fre_state_subscription_;
  PrefChangeRegistrar pref_change_registrar_;
  base::ScopedObservation<ProfileAttributesStorage,
                          ProfileAttributesStorage::Observer>
      profile_attributes_storage_observation_{this};

  base::WeakPtrFactory<OmniboxEverywhereHandler> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_WEBUI_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_HANDLER_H_
