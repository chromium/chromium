// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_CR_COMPONENTS_SEARCHBOX_SEARCHBOX_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_CR_COMPONENTS_SEARCHBOX_SEARCHBOX_HANDLER_H_

#include <optional>
#include <string>

#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/speech/speech_audio_level_observer.h"
#include "components/contextual_search/contextual_search_types.h"
#include "components/contextual_search/pref_names.h"
#include "components/omnibox/browser/autocomplete_controller.h"
#include "components/omnibox/browser/omnibox_client.h"
#include "components/omnibox/browser/omnibox_popup_selection.h"
#include "components/omnibox/browser/searchbox.mojom.h"
#include "components/omnibox/browser/searchbox_utils.h"
#include "components/omnibox/common/input_state.h"
#include "components/permissions/permission_prompt_observer.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/search_engines/template_url_service_observer.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "third_party/omnibox_proto/chrome_searchbox_stats.pb.h"
#include "third_party/omnibox_proto/model_mode.pb.h"
#include "third_party/omnibox_proto/tool_mode.pb.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/webui/resources/cr_components/composebox/composebox.mojom.h"

class GURL;
class OmniboxController;
class OmniboxClient;
class Profile;
class OmniboxEditModel;
class TemplateURL;
class TemplateURLService;

namespace content {
class WebContents;
}  // namespace content

namespace searchbox_internal {
// Internal constants for icon resource paths shared by SearchboxHandler and its
// subclasses.
inline constexpr char kSearchSparkIconResourceName[] =
    "//resources/cr_components/searchbox/icons/search_spark.svg";
inline constexpr char kReplyRotated180IconResourceName[] =
    "//resources/cr_components/searchbox/icons/reply_rotated180.svg";
// Side panel icons. Following Chrome's naming, "dock_to_right" shows the side
// panel on the left and "dock_to_left" shows it on the right.
inline constexpr char kDockToLeftIconResourceName[] =
    "//resources/cr_components/searchbox/icons/dock_to_left.svg";
inline constexpr char kDockToRightIconResourceName[] =
    "//resources/cr_components/searchbox/icons/dock_to_right.svg";
}  // namespace searchbox_internal

namespace gfx {
class Size;
}  // namespace gfx

// Base class for browser-side handlers that handle bi-directional communication
// with WebUI search boxes.

// This just allows declaration in class to avoid cluttering global namespace.
#define DECLARE_FEATURE(feature) static constinit const base::Feature feature

class SearchboxHandler : public searchbox::mojom::PageHandler,
                         public AutocompleteController::Observer,
                         public permissions::PermissionPromptObserver::Observer,
                         public speech::SpeechAudioLevelObserver::Observer,
                         public TemplateURLServiceObserver {
 public:
  // LINT.IfChange(OmniboxWebUIMatchActivationStatus)
  enum class MatchActivationStatus {
    kLiveResultMatch = 0,
    kSnapshotMatch = 1,
    kSnapshotNotFoundOrEvicted = 2,
    kUrlMismatch = 3,
    kIndexOutOfBounds = 4,
    kMaxValue = kIndexOutOfBounds,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/enums.xml:OmniboxWebUIMatchActivationStatus)

  static constexpr char kMatchActivationStatusHistogram[] =
      "Omnibox.WebUI.MatchActivationStatus";
  static constexpr char kSnapshotMatchSequenceDistanceHistogram[] =
      "Omnibox.WebUI.SnapshotMatchSequenceDistance";

  class Delegate {
   public:
    virtual void OnEmbeddedPermissionDialogChanged(
        bool is_showing,
        const gfx::Size& prompt_size) = 0;
    virtual OmniboxController* GetOmniboxController();
  };

  SearchboxHandler(const SearchboxHandler&) = delete;
  SearchboxHandler& operator=(const SearchboxHandler&) = delete;

  struct WebUIDataSourceOptions {
    bool enable_voice_search = false;
    bool enable_lens_search = false;
    bool session_allows_drag_and_drop = false;
    bool is_lens = false;
  };

  // The options of WebUIDataSourceOptions that
  // GetProfileIndependentWebUIDataSourceDict() uses.
  struct ProfileIndependentWebUIDataSourceOptions {
    bool enable_voice_search = false;
    bool enable_lens_search = false;
  };

  // The options of WebUIDataSourceOptions that
  // GetProfileDependentWebUIDataSourceDict() uses.
  struct ProfileDependentWebUIDataSourceOptions {
    bool session_allows_drag_and_drop = false;
    bool is_lens = false;
  };

  static bool GetAllVoiceSearchCoherenceComposeboxesEnabled();
  static bool GetVoiceSearchCoherenceAnySearchboxExperimentEnabled();
  static bool GetVoiceSearchCoherenceCobrowsingComposeboxEnabled();

  // Returns the values for the WebUIDataSource of a WebUI that uses the
  // searchbox, i.e. both GetProfileIndependentWebUIDataSourceDict() and
  // GetProfileDependentWebUIDataSourceDict().
  static base::DictValue GetWebUIDataSourceDict(Profile* profile);
  static base::DictValue GetWebUIDataSourceDict(Profile* profile,
                                                WebUIDataSourceOptions options);

  // Returns the values of GetWebUIDataSourceDict() that don't depend on the
  // profile.
  static base::DictValue GetProfileIndependentWebUIDataSourceDict(
      ProfileIndependentWebUIDataSourceOptions options);

  // Returns the values of GetWebUIDataSourceDict() that depend on `profile`,
  // e.g. on its prefs.
  static base::DictValue GetProfileDependentWebUIDataSourceDict(
      Profile* profile,
      ProfileDependentWebUIDataSourceOptions options);

  // Computes URL emphasis metadata for the given `text`.
  // Based on `OmniboxView::UpdateTextStyle()` (for URL component parsing and
  // deemphasis mode determination) and `OmniboxViewViews::UpdateSchemeStyle()`
  // (for security-related scheme styling when `include_security_style` is
  // true).
  static searchbox::mojom::UrlEmphasisPtr ComputeUrlEmphasis(
      const std::u16string& text,
      bool text_is_url,
      bool include_security_style,
      const OmniboxClient* client);

  // Maps all icons returned from either `AutocompleteMatch::GetVectorIcon()` or
  // `OmniboxAction::GetIconImage()` to svg resource strings.
  static std::string VectorIconToResourceName(const gfx::VectorIcon& icon);
  virtual std::string AutocompleteIconToResourceName(
      const gfx::VectorIcon& icon) const;

  // Builds an `InputKeywordModel` from `keyword` and `template_url` (when
  // present) so every browser path populates keyword presentation fields
  // (`display_text`, `icon_path`, `placeholder`) identically. Populates
  // `icon_path` with a PNG data URL when `template_url` is a featured agent
  // extension (with a non-null `client`) or the @gemini starter pack and the
  // icon is available; otherwise, because this method is static, keyword icons
  // always use `VectorIconToResourceName()` and bypass subclass overrides of
  // `AutocompleteIconToResourceName()`.
  static searchbox::mojom::InputKeywordModelPtr CreateInputKeywordModel(
      searchbox::mojom::KeywordType type,
      const std::u16string& keyword,
      const TemplateURL* template_url,
      const OmniboxClient* client);

  // Adds file context to the searchbox from the browser.
  virtual void AddFileContextFromBrowser(
      base::UnguessableToken token,
      searchbox::mojom::SelectedFileInfoPtr file_info);

  // Notifies the WebUI that the contextual input status has changed.
  virtual void OnContextualInputStatusChanged(
      base::UnguessableToken token,
      contextual_search::ContextUploadStatus status,
      std::optional<contextual_search::ContextUploadErrorType> error_type);

  void set_disconnect_handler(base::OnceClosure callback) {
    page_handler_.set_disconnect_handler(std::move(callback));
  }

  // AutocompleteController::Observer:
  void OnResultChanged(AutocompleteController* controller,
                       bool default_match_changed) override;
  void OnControllerDestroying(AutocompleteController* controller) override;

  // PermissionPromptObserver::Observer:
  void OnPermissionPromptChanged(bool is_showing,
                                 const gfx::Size& prompt_size) override;

  // speech::SpeechAudioLevelObserver::Observer:
  void OnSpeechAudioLevelChanged(float level) override;

  // TemplateURLServiceObserver:
  void OnTemplateURLServiceChanged() override;
  void OnTemplateURLServiceShuttingDown() override;

  // searchbox::mojom::PageHandler:
  void OnFocusChanged(bool focused) override;
  void QueryAutocomplete(int32_t query_id,
                         std::optional<int32_t> tab_id,
                         const std::u16string& input,
                         bool prevent_inline_autocomplete,
                         uint32_t cursor_position,
                         omnibox::SuggestInventory suggest_inventory,
                         bool is_on_focus,
                         const std::string& keyword,
                         searchbox::mojom::InputMethod input_method) override;
  void StopAutocomplete(bool clear_result) override;
  void OpenAutocompleteMatch(uint32_t result_sequence_id,
                             uint8_t line,
                             const GURL& url,
                             bool are_matches_showing,
                             uint8_t mouse_button,
                             searchbox::mojom::ActionModifiersPtr modifiers,
                             bool via_keyboard) override;
  void SetSmartComposeStats(
      searchbox::mojom::SmartComposeStatsPtr smart_compose_stats) override {}
  void SetPopupSelection(
      searchbox::mojom::OmniboxPopupSelectionPtr selection) override;
  void OpenPopupSelection(
      uint32_t result_sequence_id,
      searchbox::mojom::OmniboxPopupSelectionPtr selection,
      searchbox::mojom::ActionModifiersPtr modifiers) override;
  void OpenPopupSelectionWithDisposition(
      uint32_t result_sequence_id,
      searchbox::mojom::OmniboxPopupSelectionPtr selection,
      ui::mojom::WindowOpenDisposition disposition) override;
  void OnNavigationLikely(
      uint8_t line,
      const GURL& url,
      omnibox::mojom::NavigationPredictor navigation_predictor) override;
  void DeleteAutocompleteMatch(uint8_t line, const GURL& url) override;
  void ActivateKeyword(
      uint8_t line,
      const GURL& url,
      base::TimeTicks match_selection_timestamp,
      searchbox::mojom::KeywordActivationMethod activation_method) override;
  void ExecuteAction(uint8_t line,
                     uint8_t action_index,
                     const GURL& url,
                     base::TimeTicks match_selection_timestamp,
                     uint8_t mouse_button,
                     bool alt_key,
                     bool ctrl_key,
                     bool meta_key,
                     bool shift_key) override;
  void GetCyclingPlaceholderConfig(
      GetCyclingPlaceholderConfigCallback callback) override;
  void GetRecentTabs(GetRecentTabsCallback callback) override;
  void GetTabPreview(int32_t tab_id, GetTabPreviewCallback callback) override {}
  void WaitForTabFaviconLoad(int32_t tab_id,
                             WaitForTabFaviconLoadCallback callback) override;
  void GetInputState(GetInputStateCallback callback) override;
  void NotifySessionStarted() override {}
  void NotifySessionAbandoned() override {}
  void AddFileContext(searchbox::mojom::SelectedFileInfoPtr file_info,
                      mojo_base::BigBuffer file_bytes,
                      AddFileContextCallback callback) override {}
  void AddTabContext(int32_t tab_id,
                     bool delay_upload,
                     searchbox::mojom::TabAttachmentSource source,
                     AddTabContextCallback) override {}
  void DeleteContext(const base::UnguessableToken& file_token,
                     bool from_automatic_chip) override {}
  void DeleteTabContext(int32_t tab_id) override {}
  void ClearFiles(bool should_block_auto_suggested_tabs) override {}
  void SubmitQuery(const std::string& query_text,
                   uint8_t mouse_button,
                   bool alt_key,
                   bool ctrl_key,
                   bool meta_key,
                   bool shift_key,
                   bool is_voice_search) override {}
  void OpenLensSearch() override {}
  void SetActiveToolMode(omnibox::ToolKey tool, bool is_set_by_aim) override {}
  void RecordToolSelectionAction(omnibox::ToolKey tool) override {}
  void SetActiveModelMode(omnibox::ModelKey model,
                          bool is_set_by_aim) override {}
  void RecordModelSelectionAction(omnibox::ModelKey model) override {}
  void ActivateMetricsFunnel(const std::string& funnel_name) override {}
  void GetDriveDisclaimerStatus(
      GetDriveDisclaimerStatusCallback callback) override;
  void OnDriveDisclaimerAccepted() override;
  void OnDriveUploadClicked(OnDriveUploadClickedCallback callback) override;
  void OpenProfilePicker() override {}
  void ShowScreenshotMenu(const gfx::Rect& anchor_rect) override {}
  virtual void OnScreenshotMenuClosed();
  void GetPageClassification(GetPageClassificationCallback callback) override;
  void StartScreenshare(bool prefer_entire_screen,
                        StartScreenshareCallback callback) override;
  void CaptureRegionScreenshot(
      CaptureRegionScreenshotCallback callback) override;
#if !BUILDFLAG(IS_ANDROID)
  void SetSmartTabSharingActive(bool active) override;
  void GetSmartTabSharingActive(
      GetSmartTabSharingActiveCallback callback) override;
  void ResetSmartTabSharing(ResetSmartTabSharingCallback callback) override;
#endif
  void DismissFre(searchbox::mojom::FreStage stage) override {}
  void RecordFreImpression(searchbox::mojom::FreStage stage) override {}
  void ShowHotkeyDropdown(const gfx::Rect& anchor_bounds,
                          ShowHotkeyDropdownCallback callback) override;
  void OpenHotkeySettings() override {}
  void OnEscapePressed() override {}
  void set_delegate(Delegate* delegate) { omnibox_delegate_ = delegate; }

 protected:
  SearchboxHandler(
      mojo::PendingReceiver<searchbox::mojom::PageHandler> pending_page_handler,
      mojo::PendingRemote<searchbox::mojom::Page> pending_page,
      Profile* profile,
      content::WebContents* web_contents,
      std::unique_ptr<OmniboxClient> client,
      std::optional<base::TimeDelta> autocomplete_stop_timer_duration =
          std::nullopt);

  ~SearchboxHandler() override;

  OmniboxController* omnibox_controller() const;
  OmniboxClient* client() const;
  AutocompleteController* autocomplete_controller() const;
  OmniboxEditModel* edit_model() const;
  searchbox::mojom::Page* page() { return page_.get(); }

  const AutocompleteMatch* GetMatchWithUrl(uint32_t result_sequence_id,
                                           size_t index,
                                           const GURL& url) const;
  const AutocompleteMatch* GetMatchWithUrl(size_t index, const GURL& url) const;

  const AutocompleteInput* GetInput(uint32_t result_sequence_id) const;
  const searchbox::AutocompleteSnapshot* GetSnapshot(
      uint32_t result_sequence_id) const;

  MatchActivationStatus GetMatchActivationStatus(uint32_t result_sequence_id,
                                                 size_t line,
                                                 const GURL& url) const;

  virtual omnibox::InputState GetInputState() const;
  virtual std::string GetPreviousQuery();

  void SetAutocompleteControllerForTesting(
      std::unique_ptr<AutocompleteController> controller);
  void SendAvailableKeywordModels();

  raw_ptr<Profile> profile_;
  raw_ptr<content::WebContents> web_contents_;
  // Tracks the ID of the latest query received from the page and sent to
  // autocompletion. The ID is sent from the page along with the query details,
  // and returned to the page along with the autocomplete result. The page uses
  // it to filter out stale async results when it has began sending a new query
  // that hasn't yet traversed the mojom layer yet.
  int32_t current_query_id_ = -1;
  raw_ptr<OmniboxController> controller_;
  raw_ptr<Delegate> omnibox_delegate_;

  std::unique_ptr<OmniboxController> owned_controller_;
  std::unique_ptr<OmniboxClient> client_;
  std::unique_ptr<AutocompleteController> autocomplete_controller_;

  searchbox::InteractionMetricsTracker metrics_tracker_;

  base::ScopedObservation<AutocompleteController,
                          AutocompleteController::Observer>
      autocomplete_controller_observation_{this};
  base::ScopedObservation<TemplateURLService, TemplateURLServiceObserver>
      template_url_service_observation_{this};

  mojo::Receiver<searchbox::mojom::PageHandler> page_handler_;
  mojo::Remote<searchbox::mojom::Page> page_;
  PrefChangeRegistrar pref_change_registrar_;

  // Stores snapshots of autocomplete results sent to the WebUI keyed by
  // sequence ID.
  // Bounded to minimize memory usage while allowing out-of-sync match
  // activation requests from the WebUI to resolve deterministically during
  // in-flight races. Ref-counted so an in-progress match open can retain a
  // snapshot across map reallocations or evictions without copying it.
  using AutocompleteSnapshotRef = scoped_refptr<
      const base::RefCountedData<searchbox::AutocompleteSnapshot>>;
  base::flat_map<uint32_t, AutocompleteSnapshotRef>
      autocomplete_result_snapshots_;

  base::WeakPtrFactory<SearchboxHandler> weak_ptr_factory_{this};

  TemplateURLService* GetTemplateURLService() const;
  void OnKeywordSpaceTriggeringPrefChanged();

  void OpenMatch(OmniboxPopupSelection selection,
                 AutocompleteMatch match,
                 ui::mojom::WindowOpenDisposition disposition,
                 base::TimeTicks match_selection_timestamp,
                 const searchbox::AutocompleteSnapshot& snapshot);

  void OnDefaultSearchExtensionDialogDone(
      OmniboxPopupSelection selection,
      AutocompleteMatch match,
      ui::mojom::WindowOpenDisposition disposition,
      base::TimeTicks match_selection_timestamp,
      OmniboxClient::ExtensionControlledDialogResult dialog_result);

  searchbox::mojom::AutocompleteResultPtr CreateAutocompleteResult(
      int32_t query_id,
      const std::u16string& input,
      const AutocompleteResult& result,
      bookmarks::BookmarkModel* bookmark_model,
      const PrefService* prefs,
      const TemplateURLService* turl_service) const;
  base::flat_map<int32_t, searchbox::mojom::SuggestionGroupPtr>
  CreateSuggestionGroupsMap(
      const AutocompleteResult& result,
      const PrefService* prefs,
      const omnibox::GroupConfigMap& suggestion_groups_map) const;
  std::vector<searchbox::mojom::AutocompleteMatchPtr> CreateAutocompleteMatches(
      const AutocompleteResult& result,
      bookmarks::BookmarkModel* bookmark_model,
      const omnibox::GroupConfigMap& suggestion_groups_map,
      const TemplateURLService* turl_service) const;
  virtual bool ShouldShowFirstContextualSecondaryText() const;
  virtual bool SupportsKeywordMode() const;
  virtual void OverrideIconPaths(
      const AutocompleteMatch& match,
      searchbox::mojom::AutocompleteMatch* mojom_match) const;
  std::optional<searchbox::mojom::AutocompleteMatchPtr> CreateAutocompleteMatch(
      const AutocompleteMatch& match,
      bookmarks::BookmarkModel* bookmark_model,
      const omnibox::GroupConfigMap& suggestion_groups_map,
      const TemplateURLService* turl_service) const;
  // Populates the screen reader labels of `mojom_match`, which was created
  // from the match at `line` in `result`. Uses the same logic as the omnibox
  // edit model so all omnibox UIs announce the same text.
  void PopulateAccessibilityLabels(
      const AutocompleteResult& result,
      size_t line,
      const TemplateURLService* turl_service,
      searchbox::mojom::AutocompleteMatch* mojom_match) const;
  virtual ui::mojom::WindowOpenDisposition ComputeWindowOpenDisposition(
      uint8_t mouse_button,
      bool alt_key,
      bool ctrl_key,
      bool meta_key,
      bool shift_key,
      bool via_keyboard);
};

#endif  // CHROME_BROWSER_UI_WEBUI_CR_COMPONENTS_SEARCHBOX_SEARCHBOX_HANDLER_H_
