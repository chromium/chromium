// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_handler.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/contextual_search/contextual_search_service_factory.h"
#include "chrome/browser/contextual_search/contextual_search_web_contents_helper.h"
#include "chrome/browser/contextual_tasks/active_task_context_provider.h"
#include "chrome/browser/contextual_tasks/contextual_tasks.mojom.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_context_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_context_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_interface.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_web_contents_user_data.h"
#include "chrome/browser/contextual_tasks/smart_tab_sharing_metrics.h"
#include "chrome/browser/feature_engagement/non_iph_promo.h"
#include "chrome/browser/feature_engagement/tracker_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/tab_list/constants.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/tab_list/tab_list_interface_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/contextual_search/desktop_query_contextualizer_delegate.h"
#include "chrome/browser/ui/contextual_search/tab_contextualization_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_tab_favicon_helper.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_utils.h"
#include "chrome/browser/ui/webui/new_tab_page/composebox/variations/composebox_fieldtrial.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/webui_url_constants.h"
#include "components/contextual_search/contextual_search_metrics_recorder.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_search/footprints/public/drive_disclaimer_controller.h"
#include "components/contextual_search/footprints/public/fpop_service.h"
#include "components/contextual_search/input_state_model.h"
#include "components/contextual_search/input_state_model_routing.h"
#include "components/contextual_search/pref_names.h"
#include "components/contextual_tasks/public/account_utils.h"
#include "components/contextual_tasks/public/contextual_tasks_service.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/prefs.h"
#include "components/contextual_tasks/public/query_contextualizer.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/feature_engagement/public/tracker.h"
#include "components/google/core/common/google_util.h"
#include "components/lens/contextual_input.h"
#include "components/lens/lens_bitmap_processing.h"
#include "components/lens/lens_features.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/page_classification_functions.h"
#include "components/omnibox/browser/vector_icons.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/input_state.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/omnibox/composebox/contextual_search_mojom_traits.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "components/tabs/public/tab_network_state.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/url_constants.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "third_party/omnibox_proto/aim_eligibility_response.pb.h"
#include "third_party/omnibox_proto/searchbox_config.pb.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/webui/web_ui_util.h"
#include "ui/base/window_open_disposition_utils.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/lens/lens_search_controller.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere_service.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere_service_factory.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/drive_picker_host/drive_picker_host_controller.h"
#include "chrome/browser/ui/views/drive_picker_host/drive_picker_sanitizer.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_aim_presenter.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_base.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_delegate.h"
#include "chrome/browser/ui/webui/drive_picker_host/drive_picker_host_request.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_web_contents_helper.h"
#include "chrome/grit/branded_strings.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "content/public/browser/browser_thread.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/views/widget/widget.h"
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/ui/views/search_ai_mode/signin_promo_controller.h"
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_ANDROID)
#include "base/android/callback_android.h"
#include "base/android/jni_string.h"
#include "components/contextual_search/drive_file_sanitizer.h"
#include "net/base/mime_util.h"
#include "third_party/jni_zero/default_conversions.h"
#include "ui/android/window_android.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/ui/android/omnibox/jni_headers/DriveAttachmentMetadata_jni.h"
#include "chrome/browser/ui/android/omnibox/jni_headers/DrivePickerBridge_jni.h"

namespace jni_zero {
template <>
inline contextual_search::ContextualSearchSessionHandle::DriveUploadParams
FromJniType<
    contextual_search::ContextualSearchSessionHandle::DriveUploadParams>(
    JNIEnv* env,
    const JavaRef<jobject>& j_metadata) {
  contextual_search::ContextualSearchSessionHandle::DriveUploadParams params;
  params.drive_id = Java_DriveAttachmentMetadata_getDriveId(env, j_metadata);
  params.resource_key =
      Java_DriveAttachmentMetadata_getResourceKey(env, j_metadata);
  params.file_name = Java_DriveAttachmentMetadata_getTitle(env, j_metadata);
  params.mime_type = Java_DriveAttachmentMetadata_getMimeType(env, j_metadata);
  return params;
}
}  // namespace jni_zero
#endif  // BUILDFLAG(IS_ANDROID)

namespace {

#if BUILDFLAG(IS_ANDROID)
std::optional<GURL> GetDriveFileTypeIconUrl(const std::string& top_level_type,
                                            const std::string& subtype) {
  static constexpr char kBaseFileIconUrl[] =
      "https://drive-thirdparty.googleusercontent.com/32/type/";
  GURL url(base::StrCat({kBaseFileIconUrl, top_level_type, "/", subtype}));
  if (!url.is_valid() || url.has_query() || url.has_ref() ||
      url.path() != base::StrCat({"/32/type/", top_level_type, "/", subtype})) {
    return std::nullopt;
  }
  return url;
}
#endif  // BUILDFLAG(IS_ANDROID)

constexpr int kThumbnailWidth = 125;
constexpr int kThumbnailHeight = 200;
#if !BUILDFLAG(IS_ANDROID)
constexpr size_t kMaxSize = 100 * 1000 * 1000;
#endif

bool IsMimeTypeAllowed(const std::string& mime_type,
                       const std::string& allowed_types_str) {
  std::string lower_mime_type = base::ToLowerASCII(mime_type);
  std::vector<std::string> allowed_types = base::SplitString(
      allowed_types_str, ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  for (const std::string& type : allowed_types) {
    if (base::EndsWith(type, "/*", base::CompareCase::SENSITIVE)) {
      std::string prefix = type.substr(0, type.length() - 1);
      if (base::StartsWith(lower_mime_type, prefix,
                           base::CompareCase::SENSITIVE)) {
        return true;
      }
    } else if (lower_mime_type == type) {
      return true;
    }
  }
  return false;
}

base::TimeTicks GetTabLastActiveTimeTicks(tabs::TabInterface* tab) {
  if (content::WebContents* web_contents = tab->GetContents()) {
    return std::max(web_contents->GetLastActiveTimeTicks(),
                    web_contents->GetLastInteractionTimeTicks());
  }
  // For unloaded tabs on Android where WebContents is nullptr, convert
  // wall-clock time (base::Time) to monotonic time (base::TimeTicks) so recency
  // sorting remains consistent across all tabs.
  const base::TimeDelta time_since_active =
      base::Time::Now() - tab->GetLastActiveTime();
  return base::TimeTicks::Now() - time_since_active;
}

// Returns whether the tab strip would show a loading indicator for
// `web_contents`. Mirrors `NetworkStateIsAnimated()` in `TabIcon`.
bool IsTabShowingLoadingIndicator(content::WebContents* web_contents) {
  if (!web_contents) {
    return false;
  }
  const tabs::TabNetworkState state =
      tabs::TabNetworkStateForWebContents(web_contents);
  return state == tabs::TabNetworkState::kWaiting ||
         state == tabs::TabNetworkState::kLoading;
}

omnibox::InputType GetInputType(const std::string& type,
                                const std::string& image_file_types) {
  if (type == "tab") {
    return omnibox::INPUT_TYPE_BROWSER_TAB;
  }
  if (type == "image") {
    return omnibox::INPUT_TYPE_LENS_IMAGE;
  }
  if (type == "pdf") {
    return omnibox::INPUT_TYPE_LENS_FILE;
  }

  if (IsMimeTypeAllowed(type, image_file_types)) {
    return omnibox::INPUT_TYPE_LENS_IMAGE;
  }

  // Arbitrary file types are treated as Lens files.
  return omnibox::INPUT_TYPE_LENS_FILE;
}

content::WebContents* GetActiveTabWebContents(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return nullptr;
  }
  auto* browser_window_interface =
      webui::GetBrowserWindowInterface(web_contents);
  if (browser_window_interface) {
    if (auto* tab_list = TabListInterface::From(browser_window_interface)) {
      if (auto* active_tab = tab_list->GetActiveTab()) {
        return active_tab->GetContents();
      }
    }
  }
  // Top Chrome searchboxes (WebUI toolbar and omnibox popup) are shared across
  // tabs and may run in `TopChromeWebUIProfile`, which has no services or prefs
  // of a user, so they can't hold the state of a tab.
  const GURL& url = web_contents->GetLastCommittedURL();
  if (Profile::FromBrowserContext(web_contents->GetBrowserContext())
          ->IsTopChromeWebUIProfile() ||
      (url.SchemeIs(content::kChromeUIScheme) &&
       (url.host() == chrome::kChromeUIWebUIToolbarHost ||
        url.host() == chrome::kChromeUIOmniboxPopupHost))) {
    return nullptr;
  }
  return web_contents;
}

struct TabTime {
  raw_ptr<tabs::TabInterface> tab;
  base::TimeTicks time;
};

bool IsImplicitUpload(
    contextual_search::ContextualSearchSessionHandle* session_handle,
    const base::UnguessableToken& context_token) {
  if (!session_handle) {
    return false;
  }
  auto* controller = session_handle->GetController();
  if (!controller) {
    return false;
  }
  const auto* file_info = controller->GetFileInfo(context_token);
  if (!file_info) {
    return false;
  }
  return file_info->is_implicit_upload ||
         (file_info->input_data &&
          file_info->input_data->was_smart_tab_selection);
}

bool IsFailedTerminalStatus(
    contextual_search::ContextUploadStatus context_upload_status) {
  return contextual_search::IsTerminalContextStatus(context_upload_status) &&
         context_upload_status !=
             contextual_search::ContextUploadStatus::kUploadSuccessful;
}
}  // namespace

// static
std::optional<lens::ImageEncodingOptions>
ContextualSearchboxHandler::CreateImageEncodingOptions() {
  return contextual_tasks::CreateImageEncodingOptions();
}

ContextualOmniboxClient::ContextualOmniboxClient(
    Profile* profile,
    content::WebContents* web_contents)
    : SearchboxOmniboxClient(profile, web_contents) {}

ContextualOmniboxClient::~ContextualOmniboxClient() = default;

std::optional<lens::proto::LensOverlaySuggestInputs>
ContextualOmniboxClient::GetLensOverlaySuggestInputs() const {
  return suggest_inputs_callback_ ? suggest_inputs_callback_.Run()
                                  : std::nullopt;
}

bool ContextualOmniboxClient::HasPreviousSubmittedThreadContext() const {
  return has_previous_submitted_thread_context_callback_
             ? has_previous_submitted_thread_context_callback_.Run()
             : false;
}

bool ContextualOmniboxClient::HasAutoSuggestedTab() const {
  return has_auto_suggested_tab_callback_
             ? has_auto_suggested_tab_callback_.Run()
             : false;
}

int ContextualSearchboxHandler::GetContextMenuMaxTabSuggestions() {
  omnibox::InputState input_state = GetValidInputState();
  if (auto it = input_state.max_inputs_by_type.find(
          omnibox::InputType::INPUT_TYPE_BROWSER_TAB);
      it != input_state.max_inputs_by_type.end()) {
    return it->second;
  }
  return ntp_composebox::kContextMenuMaxTabSuggestions.Get();
}

// static
std::vector<searchbox::mojom::TabInfoPtr>
ContextualSearchboxHandler::GetRecentTabInfos(
    BrowserWindowInterface* browser_window_interface,
    std::optional<int> max_tab_suggestions,
    const base::flat_set<SessionID>& always_include_tab_ids,
    bool exclude_page_context_ineligible_tabs) {
  if (!browser_window_interface) {
    return {};
  }

  // Get tabs with recency only first, for the sort and cull step.
  auto* tab_list = TabListInterface::From(browser_window_interface);
  if (!tab_list) {
    return {};
  }

  std::vector<TabTime> tab_times;
  tabs::TabInterface* active_tab_interface = tab_list->GetActiveTab();
  content::WebContents* active_web_contents =
      active_tab_interface ? active_tab_interface->GetContents() : nullptr;
  for (tabs::TabInterface* tab : tab_list->GetAllTabs()) {
    if (!tab || !contextual_tasks::IsRecentTabSelectable(
                    *tab, tab->GetURL(), always_include_tab_ids,
                    exclude_page_context_ineligible_tabs)) {
      continue;
    }
    tab_times.push_back({
        .tab = tab,
        .time = GetTabLastActiveTimeTicks(tab),
    });
  }

  // Sort the tabs by last active time, prioritizing the active tab.
  auto cmp = [active_tab_interface](const TabTime& a, const TabTime& b) {
    const bool a_is_active = a.tab == active_tab_interface;
    const bool b_is_active = b.tab == active_tab_interface;
    if (a_is_active != b_is_active) {
      return a_is_active > b_is_active;
    }
    return a.time > b.time;
  };
  if (max_tab_suggestions.has_value() && *max_tab_suggestions > 0) {
    int count =
        std::min(static_cast<int>(tab_times.size()), *max_tab_suggestions);
    std::partial_sort(tab_times.begin(), tab_times.begin() + count,
                      tab_times.end(), cmp);
    tab_times.resize(count);
  } else {
    std::sort(tab_times.begin(), tab_times.end(), cmp);
  }

  // Now that tabs have been culled, extract data for only this most recent
  // selection, which is a small subset of all tabs.
  const bool tab_deselection_enabled =
      omnibox::IsTabDeselectionInComposeboxEnabled();

  std::vector<searchbox::mojom::TabInfoPtr> tabs;
  for (const TabTime& tab_time : tab_times) {
    content::WebContents* web_contents = tab_time.tab->GetContents();
    const GURL url = web_contents ? (tab_deselection_enabled
                                         ? web_contents->GetVisibleURL()
                                         : web_contents->GetLastCommittedURL())
                                  : tab_time.tab->GetURL();

    auto tab_data = searchbox::mojom::TabInfo::New();
    tab_data->tab_id = tab_time.tab->GetHandle().raw_value();
    tab_data->title = base::UTF16ToUTF8(
        web_contents ? web_contents->GetTitle() : tab_time.tab->GetTitle());
    tab_data->url = url;
    const bool show_in_current_tab_chip = tab_time.tab == active_tab_interface;
    tab_data->show_in_current_tab_chip = show_in_current_tab_chip;

    lens::TabContextualizationController* tab_context_controller =
        lens::TabContextualizationController::From(tab_time.tab);
    tab_data->show_in_previous_tab_chip =
        !google_util::IsGoogleSearchUrl(url) &&
        (tab_context_controller
             ? tab_context_controller->GetInitialPageContextEligibility()
             : false) &&
        active_web_contents &&
        active_web_contents->GetLastCommittedURL() ==
            chrome::ChromeUINewTabURLAsGURL() &&
        !show_in_current_tab_chip;
    tab_data->last_active = tab_time.time;
    tab_data->is_loading = IsTabShowingLoadingIndicator(web_contents);
    tab_data->recent_tab = tabs.empty();
    tabs.push_back(std::move(tab_data));
  }

  return tabs;
}

void ContextualSearchboxHandler::GetRecentTabs(GetRecentTabsCallback callback) {
  if (!IsContextualSearchTabSharingEligible()) {
    std::move(callback).Run({});
    return;
  }

  auto* browser_window_interface =
      webui::GetBrowserWindowInterface(web_contents_);
  if (!browser_window_interface) {
    std::move(callback).Run({});
    return;
  }

  // Get tabs with recency only first, for the sort and cull step.
  auto* tab_list = TabListInterface::From(browser_window_interface);
  if (!tab_list) {
    std::move(callback).Run({});
    return;
  }

  if (!tab_list_observation_.IsObservingSource(tab_list)) {
    tab_list_observation_.Reset();
    tab_list_observation_.Observe(tab_list);
  }

  std::optional<int> max_tab_suggestions;
  if (!base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox)) {
    max_tab_suggestions = GetContextMenuMaxTabSuggestions();
  }

  base::flat_set<SessionID> always_include_tab_ids;
  if (contextual_search::ContextualSearchSessionHandle* session_handle =
          GetContextualSessionHandle()) {
    always_include_tab_ids = session_handle->GetNonDeselectedTabSessionIds();
  }

  std::vector<searchbox::mojom::TabInfoPtr> tabs = GetRecentTabInfos(
      browser_window_interface, max_tab_suggestions, always_include_tab_ids);

  if (auto* metrics_recorder = GetMetricsRecorder()) {
    // Count duplicate tab titles to record in an UMA histogram.
    // For example, if 2 tabs with title "Wikipedia" and 3 tabs with title
    // "Weather" are open, this histogram will record 2.
    // Note however that since the tab count is limited to 3 tabs in the
    // default configuration, in practice this will not exceed 1 unless
    // the max tab count is increased (4 tabs -> max 2 duplicates, etc.).
    std::map<std::string, int> title_counts;
    for (const auto& tab : tabs) {
      title_counts[tab->title]++;
    }
    const int duplicate_count = std::ranges::count_if(
        title_counts, [](const std::pair<const std::string, int>& pair) {
          return pair.second > 1;
        });

    metrics_recorder->RecordTabContextMenuMetrics(tab_list->GetTabCount(),
                                                  duplicate_count);
  }

  UpdateTabLoadStopObservers(tabs);
  std::move(callback).Run(std::move(tabs));
}

void ContextualSearchboxHandler::GetTabPreview(int32_t tab_id,
                                               GetTabPreviewCallback callback) {
  if (!IsContextualSearchTabSharingEligible()) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  tabs::TabInterface* const tab = GetShareableTabForProfile(tab_id);
  if (!tab) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  lens::TabContextualizationController* tab_context_controller =
      lens::TabContextualizationController::From(tab);
  content::WebContents* web_contents = tab->GetContents();
  if (!tab_context_controller || !web_contents) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  tab_context_controller->CaptureScreenshot(
      CreateTabPreviewEncodingOptions(web_contents),
      base::BindOnce(&ContextualSearchboxHandler::OnPreviewReceived,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void ContextualSearchboxHandler::OnPreviewReceived(
    GetTabPreviewCallback callback,
    const SkBitmap& preview_bitmap) {
  if (!IsContextualSearchTabSharingEligible()) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  std::move(callback).Run(
      preview_bitmap.isNull()
          ? std::nullopt
          : std::make_optional(webui::GetBitmapDataUrl(preview_bitmap)));
}

std::optional<lens::ImageEncodingOptions>
ContextualSearchboxHandler::CreateTabPreviewEncodingOptions(
    content::WebContents* web_contents) {
  float scale_factor = 1.0f;
  if (content::RenderWidgetHostView* view =
          web_contents->GetRenderWidgetHostView()) {
    scale_factor = view->GetDeviceScaleFactor();
  }
  const int max_height_pixels =
      static_cast<int>(kThumbnailHeight * scale_factor);
  const int max_width_pixels = static_cast<int>(kThumbnailWidth * scale_factor);
  return lens::ImageEncodingOptions{.max_height = max_height_pixels,
                                    .max_width = max_width_pixels};
}

void ContextualSearchboxHandler::WaitForTabFaviconLoad(
    int32_t tab_id,
    WaitForTabFaviconLoadCallback callback) {
  if (!IsContextualSearchTabSharingEligible()) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  tab_favicon_helper_->WaitForTabFaviconLoad(
      tab_id, profile_,
      base::BindOnce(
          [](base::WeakPtr<ContextualSearchboxHandler> self,
             WaitForTabFaviconLoadCallback callback,
             const std::optional<GURL>& favicon_data_url) {
            if (!self || !self->IsContextualSearchTabSharingEligible()) {
              std::move(callback).Run(std::nullopt);
              return;
            }
            std::move(callback).Run(favicon_data_url);
          },
          weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

// Helper class that observes the WebContents of the active tab for navigation.
// When a navigation is committed in the primary main frame, it runs
// a callback to trigger a refresh of tab suggestions in the WebUI.
class ContextualSearchboxHandler::ActiveTabNavigationObserver
    : public content::WebContentsObserver {
 public:
  explicit ActiveTabNavigationObserver(base::RepeatingClosure on_navigation_cb)
      : on_navigation_cb_(on_navigation_cb) {}
  ActiveTabNavigationObserver(const ActiveTabNavigationObserver&) = delete;
  ActiveTabNavigationObserver& operator=(const ActiveTabNavigationObserver&) =
      delete;
  ~ActiveTabNavigationObserver() override = default;

  void ObserveTab(tabs::TabInterface* tab) {
    if (tab) {
      Observe(tab->GetContents());
    } else {
      Observe(nullptr);
    }
  }

  // content::WebContentsObserver:
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override {
    if (navigation_handle->IsInPrimaryMainFrame() &&
        navigation_handle->HasCommitted() &&
        !navigation_handle->IsSameDocument()) {
      on_navigation_cb_.Run();
    }
  }

  void TitleWasSet(content::NavigationEntry* entry) override {
    on_navigation_cb_.Run();
  }

 private:
  base::RepeatingClosure on_navigation_cb_;
};

class ContextualSearchboxHandler::AllTabNavigationObserver
    : public content::WebContentsObserver {
 public:
  AllTabNavigationObserver(
      content::WebContents* web_contents,
      base::RepeatingCallback<void(content::WebContents*)> on_navigation_cb)
      : content::WebContentsObserver(web_contents),
        on_navigation_cb_(on_navigation_cb) {}
  ~AllTabNavigationObserver() override = default;

  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override {
    if (navigation_handle->IsInPrimaryMainFrame() &&
        navigation_handle->HasCommitted() &&
        !navigation_handle->IsSameDocument()) {
      on_navigation_cb_.Run(web_contents());
    }
  }

  void TitleWasSet(content::NavigationEntry* entry) override {
    on_navigation_cb_.Run(web_contents());
  }

 private:
  base::RepeatingCallback<void(content::WebContents*)> on_navigation_cb_;
};

// Notifies when an observed tab stops loading.
class ContextualSearchboxHandler::TabLoadStopObserver
    : public content::WebContentsObserver {
 public:
  TabLoadStopObserver(content::WebContents* web_contents,
                      base::RepeatingClosure on_stop_loading_cb)
      : content::WebContentsObserver(web_contents),
        on_stop_loading_cb_(std::move(on_stop_loading_cb)) {}
  TabLoadStopObserver(const TabLoadStopObserver&) = delete;
  TabLoadStopObserver& operator=(const TabLoadStopObserver&) = delete;
  ~TabLoadStopObserver() override = default;

  // content::WebContentsObserver:
  void DidStopLoading() override { on_stop_loading_cb_.Run(); }

 private:
  base::RepeatingClosure on_stop_loading_cb_;
};

ContextualSearchboxHandler::ContextualSearchboxHandler(
    mojo::PendingReceiver<searchbox::mojom::PageHandler>
        pending_searchbox_handler,
    mojo::PendingRemote<searchbox::mojom::Page> pending_page,
    Profile* profile,
    content::WebContents* web_contents,
    std::unique_ptr<OmniboxClient> client,
    GetSessionHandleCallback get_session_callback,
    ContextualSearchboxScreenshareController::Delegate* screenshare_delegate)
    : SearchboxHandler(std::move(pending_searchbox_handler),
                       std::move(pending_page),
                       profile,
                       web_contents,
                       std::move(client)),
      get_session_callback_(std::move(get_session_callback)),
      screenshare_controller_(
          std::make_unique<ContextualSearchboxScreenshareController>(
              web_contents,
              this,
              screenshare_delegate)) {
  if (profile) {
    if (auto* aim_eligibility_service =
            AimEligibilityServiceFactory::GetForProfile(profile)) {
      aim_eligibility_subscription_ =
          aim_eligibility_service->RegisterEligibilityChangedCallback(
              base::BindRepeating(
                  &ContextualSearchboxHandler::OnAimEligibilityChanged,
                  weak_ptr_factory_.GetWeakPtr()));
    }
  }
  InitializeInputStateModel();
  tab_favicon_helper_ = std::make_unique<ContextualSearchboxTabFaviconHelper>();

  active_tab_nav_observer_ = std::make_unique<ActiveTabNavigationObserver>(
      base::BindRepeating(&ContextualSearchboxHandler::OnActiveTabNavigated,
                          base::Unretained(this)));
  ObserveEmbeddingWindowTabs();

  contextual_tasks_context_service_ =
      profile ? contextual_tasks::ContextualTasksContextServiceFactory::
                    GetForProfile(profile)
              : nullptr;
  if (contextual_tasks_context_service_ && IsSmartTabSharingActive()) {
    contextual_tasks_context_service_->EnsureObservingPageEmbeddingsService();
  }
  contextual_tasks_service_ =
      profile ? contextual_tasks::ContextualTasksServiceFactory::GetForProfile(
                    profile)
              : nullptr;
  // It is safe to use base::Unretained(this) here because `desktop_delegate_`
  // is owned by `this` and will be destroyed when `this` is destroyed,
  // cancelling any pending callbacks.
  desktop_delegate_ =
      std::make_unique<contextual_tasks::DesktopQueryContextualizerDelegate>(
          profile,
          base::BindRepeating(
              &ContextualSearchboxHandler::GetContextualSessionHandle,
              base::Unretained(this)),
          base::BindRepeating(
              &ContextualSearchboxHandler::CreateImageEncodingOptions),
          contextual_tasks_context_service_,
          base::BindRepeating(
              [](ContextualSearchboxHandler* handler,
                 content::WebContents* web_contents)
                  -> BrowserWindowInterface* {
                if (handler->client()) {
                  const auto page_classification =
                      handler->client()->GetPageClassification(
                          /*is_prefetch=*/false);
                  if (page_classification ==
                          metrics::OmniboxEventProto::COMPOSEBOX_EVERYWHERE ||
                      page_classification ==
                          metrics::OmniboxEventProto::OMNIBOX_EVERYWHERE) {
                    return nullptr;
                  }
                }
                return webui::GetBrowserWindowInterface(web_contents);
              },
              base::Unretained(this), web_contents_.get()));
  query_contextualizer_ =
      std::make_unique<contextual_tasks::QueryContextualizer>(
          contextual_tasks_service_, desktop_delegate_.get());
}

void ContextualSearchboxHandler::UpdateTabListObservation(
    TabListInterface* tab_list) {
  tab_list_observation_.Reset();
  if (tab_list) {
    tab_list_observation_.Observe(tab_list);
  }
}

void ContextualSearchboxHandler::OnTabAdded(TabListInterface& tab_list,
                                            tabs::TabInterface* tab,
                                            int index) {
  UpdateAllTabNavigationObservers();
  page_->OnTabStripChanged();
}

void ContextualSearchboxHandler::OnActiveTabChanged(TabListInterface& tab_list,
                                                    tabs::TabInterface* tab) {
  active_tab_nav_observer_->ObserveTab(tab);
#if !BUILDFLAG(IS_ANDROID) && BUILDFLAG(ENABLE_DICE_SUPPORT)
  composebox_drive_signin_promo_controller_.reset();
#endif  // !BUILDFLAG(IS_ANDROID) && BUILDFLAG(ENABLE_DICE_SUPPORT)
  // The model may not exist yet if there was no active tab before, e.g. for
  // the WebUI omnibox popup in TopChromeWebUIProfile.
  if (!input_state_model_) {
    InitializeInputStateModel();
  } else {
    contextual_tasks::ContextualTasksWebContentsUserData::
        UpdateInputStateModelIdentity(GetActiveTabWebContents(web_contents_),
                                      input_state_model_.get());
  }
  page_->OnTabStripChanged();
}

void ContextualSearchboxHandler::OnActiveTabNavigated() {
#if !BUILDFLAG(IS_ANDROID) && BUILDFLAG(ENABLE_DICE_SUPPORT)
  composebox_drive_signin_promo_controller_.reset();
#endif  // !BUILDFLAG(IS_ANDROID) && BUILDFLAG(ENABLE_DICE_SUPPORT)
  if (!input_state_model_) {
    InitializeInputStateModel();
  } else {
    contextual_tasks::ContextualTasksWebContentsUserData::
        UpdateInputStateModelIdentity(GetActiveTabWebContents(web_contents_),
                                      input_state_model_.get());
  }
  page_->OnTabStripChanged();
}

void ContextualSearchboxHandler::OnTabRemoved(TabListInterface& tab_list,
                                              tabs::TabInterface* tab,
                                              TabRemovedReason removed_reason) {
  UpdateAllTabNavigationObservers();
  page_->OnTabStripChanged();
}

void ContextualSearchboxHandler::OnTabListDestroyed(
    TabListInterface& tab_list) {
  tab_list_observation_.Reset();
  all_tab_nav_observers_.clear();
}

void ContextualSearchboxHandler::OnAllTabsAreClosing(
    TabListInterface& tab_list) {
  page_->OnTabStripChanged();
}

contextual_search::ContextualSearchSessionHandle*
ContextualSearchboxHandler::GetContextualSessionHandle() {
  if (!get_session_callback_) {
    return nullptr;
  }

  auto* session_handle = get_session_callback_.Run();
  auto* context_controller =
      session_handle ? session_handle->GetController() : nullptr;
  // Remove the old context controller if it's different from the new one.
  if (context_controller_ && context_controller_.get() != context_controller) {
    context_controller_->RemoveObserver(this);
    context_controller_ = nullptr;
  }
  // Reset to the new context controller if it is different.
  if (context_controller && !context_controller_) {
    context_controller->AddObserver(this);
    context_controller_ = context_controller->AsWeakPtr();
  }
  return session_handle;
}

ContextualSearchboxHandler::~ContextualSearchboxHandler() {
  CancelAllTabContextFetches();
  query_contextualizer_.reset();
  if (context_controller_) {
    context_controller_->RemoveObserver(this);
  }

#if BUILDFLAG(IS_ANDROID)
  CancelAndroidDrivePicker();
#endif

  // The `drive_upload_click_callback_` might be non-null if the handler is
  // destroyed (e.g. due to the user closing the window/tab) while the drive
  // picker UI is open. The callback must be run with a default response to
  // satisfy Mojo's response callback validation before destruction.
  if (!drive_upload_click_callback_.is_null()) {
    std::move(drive_upload_click_callback_)
        .Run(searchbox::mojom::DriveUploadResponse::New());
  }

  // Ensure any selected tabs are cleared when shutting down.
  if (base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox)) {
    if (auto* active_task_context_provider = GetActiveTaskContextProvider()) {
      // Clear local tab underlines specific to this surface, not all local tab
      // underlines shared browser-wide.
      for (const auto& [token, handle] : selected_tabs) {
        active_task_context_provider->RemoveLocalTabUnderline(
            tabs::TabHandle(handle), web_contents_);
      }
    }
  }
}

void ContextualSearchboxHandler::set_screenshare_delegate_for_testing(
    ContextualSearchboxScreenshareController::Delegate* screenshare_delegate) {
  if (screenshare_controller_) {
    screenshare_controller_->set_delegate(screenshare_delegate);
  }
}

void ContextualSearchboxHandler::ObserveEmbeddingWindowTabs() {
  auto* browser_window_interface =
      webui::GetBrowserWindowInterface(web_contents_);
  if (!browser_window_interface) {
    return;
  }
  if (auto* tab_list = TabListInterface::From(browser_window_interface)) {
    // TODO(crbug.com/449196853): We should be using the `tab_strip_api` on
    // the typescript side, but it's not visible to `cr_components`, so we're
    // using `TabListInterfaceObserver` for now until `tab_strip_api` gets
    // moved out of
    // //chrome. The current implementation is likely brittle, as it's not a
    // supported API for external users.
    tab_list_observation_.Observe(tab_list);
    active_tab_nav_observer_->ObserveTab(tab_list->GetActiveTab());
    UpdateAllTabNavigationObservers();
  }
}

void ContextualSearchboxHandler::UpdateAllTabNavigationObservers() {
  all_tab_nav_observers_.clear();
  if (!omnibox::IsTabDeselectionInComposeboxEnabled()) {
    return;
  }
  auto* browser_window_interface =
      webui::GetBrowserWindowInterface(web_contents_);
  if (!browser_window_interface) {
    return;
  }
  auto* tab_list = TabListInterface::From(browser_window_interface);
  if (!tab_list) {
    return;
  }
  for (tabs::TabInterface* tab : tab_list->GetAllTabs()) {
    if (tab && tab->GetContents()) {
      all_tab_nav_observers_.push_back(
          std::make_unique<AllTabNavigationObserver>(
              tab->GetContents(),
              base::BindRepeating(
                  &ContextualSearchboxHandler::OnAnyTabNavigated,
                  base::Unretained(this))));
    }
  }
}

void ContextualSearchboxHandler::OnAnyTabNavigated(
    content::WebContents* web_contents) {
  page_->OnTabStripChanged();
}

void ContextualSearchboxHandler::UpdateTabLoadStopObservers(
    const std::vector<searchbox::mojom::TabInfoPtr>& tab_infos) {
  tab_load_stop_observers_.clear();
  for (const auto& tab_info : tab_infos) {
    if (!tab_info->is_loading) {
      continue;
    }
    tabs::TabInterface* tab = GetTabForProfile(tab_info->tab_id);
    if (!tab || !tab->GetContents()) {
      continue;
    }
    // Unretained is safe: `this` owns the observer, so the callback cannot
    // outlive it.
    tab_load_stop_observers_.push_back(std::make_unique<TabLoadStopObserver>(
        tab->GetContents(),
        base::BindRepeating(&ContextualSearchboxHandler::OnTabStoppedLoading,
                            base::Unretained(this))));
  }
}

void ContextualSearchboxHandler::OnTabStoppedLoading() {
  // The page refreshes its tab list in response, which re-reads `is_loading`
  // and rebuilds `tab_load_stop_observers_`.
  page_->OnTabStripChanged();
}

void ContextualSearchboxHandler::ResetInputStateModel() {
  input_state_model_.reset();
  smart_tab_sharing_active_for_thread_.reset();
  last_sent_smart_tab_sharing_active_.reset();
}

void ContextualSearchboxHandler::DetachFromBrowserWindow() {
  CancelAllTabContextFetches();
  tab_context_snapshot_.reset();
  context_input_data_ = std::nullopt;
  if (base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox)) {
    if (auto* active_task_context_provider = GetActiveTaskContextProvider()) {
      for (const auto& [token, handle] : selected_tabs) {
        active_task_context_provider->RemoveLocalTabUnderline(
            tabs::TabHandle(handle), web_contents_);
      }
    }
  }
  selected_tabs.clear();

  tab_list_observation_.Reset();
  active_tab_nav_observer_->ObserveTab(nullptr);
  all_tab_nav_observers_.clear();
  tab_load_stop_observers_.clear();
#if !BUILDFLAG(IS_ANDROID)
  // The Drive picker and sign-in promo are tied to the old window.
  OnCancel();
#endif  // !BUILDFLAG(IS_ANDROID)

  // The model belongs to the active tab of the window being left.
  ResetInputStateModel();
  input_state_subscription_ = {};
}

void ContextualSearchboxHandler::AttachToBrowserWindow() {
  ObserveEmbeddingWindowTabs();
  InitializeInputStateModel();
  page_->OnTabStripChanged();
}

void ContextualSearchboxHandler::OnAimEligibilityChanged() {
  if (!input_state_model_) {
    InitializeInputStateModel();
    return;
  }
  contextual_tasks::ContextualTasksWebContentsUserData::
      UpdateInputStateModelIdentity(GetActiveTabWebContents(web_contents_),
                                    input_state_model_.get());
  UpdateDrivePickerAvailability();
  auto* aim_eligibility_service =
      AimEligibilityServiceFactory::GetForProfile(profile_);
  const omnibox::SearchboxConfig* config =
      aim_eligibility_service ? aim_eligibility_service->GetSearchboxConfig()
                              : nullptr;
  if (config) {
    input_state_model_->UpdateConfig(*config);
  }
  UpdateServerSrpInputMode();
}

contextual_search::ContextualSearchMetricsRecorder*
ContextualSearchboxHandler::GetMetricsRecorder() {
  auto* contextual_session_handle = GetContextualSessionHandle();
  return contextual_session_handle
             ? contextual_session_handle->GetMetricsRecorder()
             : nullptr;
}

std::optional<lens::proto::LensOverlaySuggestInputs>
ContextualSearchboxHandler::GetSuggestInputs() {
  auto* contextual_session_handle = GetContextualSessionHandle();
  return contextual_session_handle
             ? contextual_session_handle->GetSuggestInputs()
             : std::nullopt;
}

bool ContextualSearchboxHandler::
    SessionHandleHasPreviousSubmittedThreadContext() {
  auto* contextual_session_handle = GetContextualSessionHandle();
  if (!contextual_session_handle) {
    return false;
  }
  return contextual_session_handle->has_submitted_context();
}

omnibox::InputState ContextualSearchboxHandler::GetInputState() const {
  if (input_state_model_) {
    return input_state_model_->GetInputState();
  }
  return omnibox::InputState();
}

// Returns the current input state. Unlike `GetInputState() const`, this method
// ensures the underlying `InputStateModel` is cleanly re-initialized if its
// weak pointer gets invalidated (e.g. when the window completes startup on Mac
// and updates its active WebContents context).
omnibox::InputState ContextualSearchboxHandler::GetValidInputState() {
  if (!input_state_model_) {
    InitializeInputStateModel();
  } else {
    contextual_tasks::ContextualTasksWebContentsUserData::
        UpdateInputStateModelIdentity(GetActiveTabWebContents(web_contents_),
                                      input_state_model_.get());
  }
  if (input_state_model_) {
    return input_state_model_->GetInputState();
  }
  return omnibox::InputState();
}

std::string ContextualSearchboxHandler::GetPreviousQuery() {
  auto* contextual_session_handle = GetContextualSessionHandle();
  return contextual_session_handle &&
                 !contextual_session_handle->previous_turns().empty()
             ? contextual_session_handle->previous_turns().back().query
             : std::string();
}

bool ContextualSearchboxHandler::IsSmartTabSharingActive() const {
  if (!IsContextualSearchTabSharingEligible()) {
    return false;
  }
  if (input_state_model_) {
    const auto& state = input_state_model_->GetInputState();
    if (std::ranges::contains(state.disabled_input_types,
                              omnibox::InputType::INPUT_TYPE_BROWSER_TAB)) {
      return false;
    }
  }
  if (smart_tab_sharing_active_for_thread_.has_value()) {
    return *smart_tab_sharing_active_for_thread_;
  }
  auto* session_handle =
      get_session_callback_ ? get_session_callback_.Run() : nullptr;
  if (session_handle &&
      session_handle->smart_tab_sharing_active().has_value()) {
    return *session_handle->smart_tab_sharing_active();
  }
  if (profile_ &&
      base::FeatureList::IsEnabled(
          contextual_tasks::
              kContextualTasksContextSmartTabSharingDefaultOnAvailability)) {
    return profile_->GetPrefs()->GetBoolean(
        contextual_tasks::kContextualTasksShareOpenTabsEveryThread);
  }
  return false;
}

#if !BUILDFLAG(IS_ANDROID)
void ContextualSearchboxHandler::SetSmartTabSharingActive(bool active) {
  if (!contextual_tasks::ContextualTasksContextService::
          GetIsSmartTabSharingEnabled(profile_)) {
    return;
  }

  if (smart_tab_sharing_active_for_thread_.has_value() &&
      *smart_tab_sharing_active_for_thread_ == active) {
    return;
  }
  contextual_tasks::LogMenuOptionClicked(
      active ? contextual_tasks::SmartTabSharingToggleState::kToggledOn
             : contextual_tasks::SmartTabSharingToggleState::kToggledOff);
  if (!active && IsSmartTabSharingActive() &&
      !contextual_tasks::ShouldToggleOffAfterSubmit()) {
    auto* session_handle = GetContextualSessionHandle();
    if (session_handle && !session_handle->previous_turns().empty()) {
      contextual_tasks::LogOptOutMidThread(true);
    }
  }
  smart_tab_sharing_active_for_thread_ = active;
  if (active && contextual_tasks_context_service_) {
    contextual_tasks_context_service_->EnsureObservingPageEmbeddingsService();
  }
  auto* session_handle = GetContextualSessionHandle();
  if (session_handle) {
    session_handle->OnSmartTabSharingToggled(active);
  }
  ClearFiles(/*should_block_auto_suggested_tabs=*/true);
  if (page_) {
    page_->SetAimThreadRestoredTabs({});
  }
  if (input_state_model_) {
    input_state_model_->SetSmartTabSharingActive(active);
    input_state_model_->OnContextChanged();
  }
  if (auto* active_task_context_provider = GetActiveTaskContextProvider()) {
    if (base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox)) {
      active_task_context_provider->ClearAllLocalTabUnderlines();
    }
    active_task_context_provider->RefreshContext();
  }
  selected_tabs.clear();
  bool computed_active = IsSmartTabSharingActive();
  if (!last_sent_smart_tab_sharing_active_.has_value() ||
      *last_sent_smart_tab_sharing_active_ != computed_active) {
    last_sent_smart_tab_sharing_active_ = computed_active;
    page()->UpdateSmartTabSharingActive(computed_active);
  }

  if (active && profile_ && !has_incremented_sts_activation_count_) {
    has_incremented_sts_activation_count_ = true;
    auto* tracker =
        feature_engagement::TrackerFactory::GetForBrowserContext(profile_);
    if (tracker) {
      tracker->NotifyEvent("smart_tab_sharing_activated");

      // Don't process the default-on promo if STS is already default-on.
      const bool default_on = profile_->GetPrefs()->GetBoolean(
          contextual_tasks::kContextualTasksShareOpenTabsEveryThread);
      if (!default_on &&
          base::FeatureList::IsEnabled(
              contextual_tasks::
                  kContextualTasksContextSmartTabSharingDefaultOnAvailability)) {
        if (feature_engagement::NonIphPromo::RequestPermissionToShow(
                profile_,
                feature_engagement::kIPHSmartTabSharingDefaultOnFeature)) {
          if (auto* web_ui_interface =
                  contextual_tasks::GetWebUiInterface(web_contents_)) {
            if (web_ui_interface->GetPageRemote().is_bound()) {
              web_ui_interface->GetPageRemote()
                  ->ShowSmartTabSharingDefaultOnIph();
            }
          }
        }
      }
    }
  }
}

void ContextualSearchboxHandler::GetSmartTabSharingActive(
    searchbox::mojom::PageHandler::GetSmartTabSharingActiveCallback callback) {
  std::move(callback).Run(IsSmartTabSharingActive());
}

void ContextualSearchboxHandler::ResetSmartTabSharing(
    searchbox::mojom::PageHandler::ResetSmartTabSharingCallback callback) {
  smart_tab_sharing_active_for_thread_.reset();
  if (auto* session_handle = GetContextualSessionHandle()) {
    session_handle->set_smart_tab_sharing_active(std::nullopt);
    session_handle->set_smart_tab_sharing_toggled_since_last_turn(false);
    session_handle->set_sts_toggled_removed_contexts({});
  }

  // After clearing the per-thread and session overrides above,
  // `IsSmartTabSharingActive()` recomputes the default state (from eligibility
  // and the default-on preference).
  const bool default_active = IsSmartTabSharingActive();
  // The page updates itself from the reply, so there is no need to also push
  // `UpdateSmartTabSharingActive()`. Record the value as sent first: the input
  // state model notifies `OnInputStateChanged()`, which would otherwise push
  // it.
  last_sent_smart_tab_sharing_active_ = default_active;
  if (input_state_model_) {
    input_state_model_->SetSmartTabSharingActive(default_active);
    input_state_model_->OnContextChanged();
  }
  std::move(callback).Run(default_active);
}
#endif

std::vector<int32_t> ContextualSearchboxHandler::GetSelectedTabIds() const {
  std::vector<int32_t> ids;
  for (const auto& entry : selected_tabs) {
    ids.push_back(entry.second);
  }
  return ids;
}

void ContextualSearchboxHandler::NotifySessionStarted() {
  auto* contextual_session_handle = GetContextualSessionHandle();
  if (contextual_session_handle) {
    contextual_session_handle->NotifySessionStarted();
  }
}

void ContextualSearchboxHandler::NotifySessionAbandoned() {
  auto* contextual_session_handle = GetContextualSessionHandle();
  if (contextual_session_handle) {
    contextual_session_handle->NotifySessionAbandoned();
  }
}

void ContextualSearchboxHandler::AddFileContext(
    searchbox::mojom::SelectedFileInfoPtr file_info_mojom,
    mojo_base::BigBuffer file_bytes,
    AddFileContextCallback callback) {
  if (!contextual_search::ContextualSearchService::IsContextSharingEnabled(
          profile_->GetPrefs())) {
    std::move(callback).Run(base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError));
    return;
  }

  auto* contextual_session_handle = GetContextualSessionHandle();
  if (!contextual_session_handle) {
    std::move(callback).Run(base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError));
    return;
  }

  context_input_data_ = std::nullopt;
  auto context_token = contextual_session_handle->CreateContextToken();
  // Return the token early, so that listeners can immediately begin
  // listening for file upload updates.
  // TODO(crbug.com/477324337): Consider calling this callback elsewhere in
  // the flow.
  std::move(callback).Run(base::ok(context_token));
  contextual_session_handle->StartFileContextUploadFlow(
      context_token, file_info_mojom->file_name, file_info_mojom->mime_type,
      std::move(file_bytes), CreateImageEncodingOptions());
}

// LINT.IfChange(ContextualSearchboxHandler_AddFileContextFromBrowser)
void ContextualSearchboxHandler::AddFileContextFromBrowser(
    std::string file_name,
    std::string mime_type,
    mojo_base::BigBuffer file_bytes,
    std::optional<lens::ImageEncodingOptions> image_encoding_options,
    AddFileContextCallback callback) {
  if (!contextual_search::ContextualSearchService::IsContextSharingEnabled(
          profile_->GetPrefs())) {
    std::move(callback).Run(base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError));
    return;
  }

  auto* contextual_session_handle = GetContextualSessionHandle();
  if (!contextual_session_handle) {
    std::move(callback).Run(base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError));
    return;
  }

  auto composebox_config =
      ntp_composebox::FeatureConfig::Get().config.composebox();
  const std::string image_mime_types =
      composebox_config.image_upload().mime_types_allowed();
  const std::string attachment_mime_types =
      composebox_config.attachment_upload().mime_types_allowed();

  omnibox::InputType input_type = GetInputType(mime_type, image_mime_types);

  omnibox::InputState input_state = GetValidInputState();

  if (input_state.active_tool == omnibox::TOOL_MODE_DEEP_SEARCH) {
    std::move(callback).Run(
        base::unexpected(contextual_search::ContextUploadErrorType::
                             kBrowserProcessingFileUploadNotAllowedError));
    return;
  } else if (input_state.active_tool != omnibox::TOOL_MODE_UNSPECIFIED) {
    auto& disabled = input_state.disabled_input_types;
    if (std::find(disabled.begin(), disabled.end(), input_type) !=
        disabled.end()) {
      std::move(callback).Run(
          base::unexpected(contextual_search::ContextUploadErrorType::
                               kBrowserProcessingUnsupportedFileTypeError));
      return;
    }
  }

  uint64_t file_size = file_bytes.size();
  uint64_t max_file_size = omnibox::GetComposeboxMaxFileSizeBytes(
      mime_type, input_type == omnibox::INPUT_TYPE_LENS_IMAGE,
      composebox_config.attachment_upload().max_size_bytes());
  if (file_size == 0 || file_size > max_file_size) {
    auto error_type = file_size == 0
                          ? contextual_search::ContextUploadErrorType::
                                kBrowserProcessingFileEmptyError
                          : contextual_search::ContextUploadErrorType::
                                kBrowserProcessingFileTooLargeError;
    std::move(callback).Run(base::unexpected(error_type));
    return;
  }

  bool is_file_allowed = lens::features::IsLensSendRawFileMediaTypesEnabled() ||
                         IsMimeTypeAllowed(mime_type, image_mime_types) ||
                         IsMimeTypeAllowed(mime_type, attachment_mime_types);
  if (!is_file_allowed) {
    std::move(callback).Run(
        base::unexpected(contextual_search::ContextUploadErrorType::
                             kBrowserProcessingUnsupportedFileTypeError));
    return;
  }

  int total_count = 0;
  int current_type_count = 0;
  auto uploaded_files =
      contextual_session_handle->GetUploadedContextFileInfos();
  total_count = uploaded_files.size();
  for (const auto& file : uploaded_files) {
    if (GetInputType(file.mime_type_string.value_or(""), image_mime_types) ==
        input_type) {
      current_type_count++;
    }
  }

  int max_total = composebox_config.max_num_files();
  if (input_state.max_total_inputs > 0) {
    max_total = input_state.max_total_inputs;
  }

  int max_type = max_total;
  if (input_state.max_inputs_by_type.find(input_type) !=
      input_state.max_inputs_by_type.end()) {
    max_type = input_state.max_inputs_by_type.at(input_type);
  }

  if (current_type_count >= max_type) {
    contextual_search::ContextUploadErrorType error_type;
    switch (input_type) {
      case omnibox::INPUT_TYPE_LENS_IMAGE:
        error_type = contextual_search::ContextUploadErrorType::
            kBrowserProcessingMaxImagesExceededError;
        break;
      case omnibox::INPUT_TYPE_LENS_FILE:
        error_type = contextual_search::ContextUploadErrorType::
            kBrowserProcessingMaxPdfsExceededError;
        break;
      default:
        error_type = contextual_search::ContextUploadErrorType::
            kBrowserProcessingMaxFilesExceededError;
        break;
    }
    std::move(callback).Run(base::unexpected(error_type));
    return;
  }

  if (total_count >= max_total) {
    std::move(callback).Run(
        base::unexpected(contextual_search::ContextUploadErrorType::
                             kBrowserProcessingMaxFilesExceededError));
    return;
  }

  auto context_token = contextual_session_handle->CreateContextToken();
  // Return the token early, so that listeners can immediately begin
  // listening for file upload updates.
  // TODO(crbug.com/477324337): Consider calling this callback elsewhere in
  // the flow.
  std::move(callback).Run(base::ok(context_token));
  contextual_session_handle->StartFileContextUploadFlow(
      context_token, file_name, mime_type, std::move(file_bytes),
      std::move(image_encoding_options));
}
// LINT.ThenChange(//ui/webui/resources/cr_components/composebox/composebox_mixin.ts:getValidationError)

void ContextualSearchboxHandler::ContinueAddTabContext(
    int32_t tab_id,
    bool delay_upload,
    base::UnguessableToken context_token,
    AddTabContextCallback callback) {
  // TODO(crbug.com/458050417): Move more of the tab context logic to
  // ContextualSessionHandle.
  tabs::TabInterface* const tab = GetShareableTabForProfile(tab_id);
  lens::TabContextualizationController* const tab_contextualization_controller =
      tab ? lens::TabContextualizationController::From(tab) : nullptr;
  if (!tab || !tab_contextualization_controller) {
    if (contextual_search::
            ContextualSearchSessionHandle* contextual_session_handle =
                GetContextualSessionHandle()) {
      contextual_session_handle->RemoveUploadedContextToken(context_token);
    }
    std::move(callback).Run(base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError));
    return;
  }

  RecordTabAddedMetric(tab, /*is_tab_suggestion_chip=*/delay_upload);

  // Track explicitly selected tabs so their tab underlines can be cleaned up
  // later if needed, and so they can be submitted to cobrowsing from an AIM
  // entrypoint.
  selected_tabs[context_token] = tab_id;

  if (base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox)) {
    // Underline the tabstrip immediately when the tab context is selected
    // (without submission).
    if (auto* active_task_context_provider = GetActiveTaskContextProvider()) {
      active_task_context_provider->AddLocalTabUnderline(
          tabs::TabHandle(tab_id), web_contents_);
    }
  }

  auto* contextual_session_handle = GetContextualSessionHandle();
  auto fetch = std::make_unique<TabContextFetch>();
  fetch->tab_id = tab_id;
  fetch->session = contextual_session_handle
                       ? contextual_session_handle->AsWeakPtr()
                       : nullptr;
  fetch->add_tab_context_callback = std::move(callback);
  pending_tab_context_fetches_.insert_or_assign(context_token,
                                                std::move(fetch));
  if (contextual_session_handle) {
    contextual_session_handle->RegisterPendingTabContextCapture(
        context_token,
        base::BindOnce(
            [](int32_t tab_id, base::UnguessableToken context_token) {
              if (auto* controller = lens::TabContextualizationController::From(
                      tabs::TabHandle(tab_id).Get())) {
                controller->CancelPageContextRequest(context_token);
              }
            },
            tab_id, context_token),
        base::BindOnce(&ContextualSearchboxHandler::OnTabContextFetchTimeout,
                       weak_ptr_factory_.GetWeakPtr(), context_token));
  }
  // `GetPageContext()` may synchronously start reloading a crashed or
  // discarded tab; if so, notify the page and observe when loading finishes.
  const bool was_loading = IsTabShowingLoadingIndicator(tab->GetContents());
  tab_contextualization_controller->GetPageContext(
      base::BindOnce(&ContextualSearchboxHandler::OnGetTabPageContext,
                     weak_ptr_factory_.GetWeakPtr(), delay_upload,
                     context_token),
      context_token);
  if (!was_loading && IsTabShowingLoadingIndicator(tab->GetContents())) {
    tab_load_stop_observers_.push_back(std::make_unique<TabLoadStopObserver>(
        tab->GetContents(),
        base::BindRepeating(&ContextualSearchboxHandler::OnTabStoppedLoading,
                            base::Unretained(this))));
    page_->OnTabStripChanged();
  }

  auto pending_request = pending_tab_context_fetches_.find(context_token);
  if (pending_request != pending_tab_context_fetches_.end() &&
      pending_request->second->add_tab_context_callback) {
    if (input_state_model_) {
      input_state_model_->OnContextChanged();
    }
    std::move(pending_request->second->add_tab_context_callback)
        .Run(base::ok(context_token));
  }
}

void ContextualSearchboxHandler::AddTabContext(
    int32_t tab_id,
    bool delay_upload,
    searchbox::mojom::TabAttachmentSource source,
    AddTabContextCallback callback) {
  // `source` is currently only used by subclasses (like WebuiOmniboxHandler)
  // that override this method to store the origin in pending context for
  // session restoration.
  if (!IsContextualSearchTabSharingEligible()) {
    std::move(callback).Run(base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError));
    return;
  }

  if (!profile_ ||
      !contextual_search::ContextualSearchService::IsContextSharingEnabled(
          profile_->GetPrefs())) {
    std::move(callback).Run(base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError));
    return;
  }
  // Validate before mutating session state or minting a token;
  // `ContinueAddTabContext()` re-checks for subclass callers that mint their
  // own token directly.
  tabs::TabInterface* const tab = GetShareableTabForProfile(tab_id);
  if (!tab || !lens::TabContextualizationController::From(tab)) {
    std::move(callback).Run(base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError));
    return;
  }
  auto* contextual_session_handle = GetContextualSessionHandle();
  if (!contextual_session_handle) {
    std::move(callback).Run(base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError));
    return;
  }
  if (omnibox::IsTabDeselectionInComposeboxEnabled()) {
    contextual_session_handle->RemoveDeselectedTab(
        SessionID::FromSerializedValue(tab_id));
  }
  auto context_token = contextual_session_handle->CreateContextToken();

  ContinueAddTabContext(tab_id, delay_upload, context_token,
                        std::move(callback));
}

#if !BUILDFLAG(IS_ANDROID)
void ContextualSearchboxHandler::OnDrivePickerDisconnected() {
  if (!drive_upload_click_callback_.is_null()) {
    std::move(drive_upload_click_callback_)
        .Run(searchbox::mojom::DriveUploadResponse::New());
  }
  CleanupDrivePicker();
}

void ContextualSearchboxHandler::OnSelection(
    std::vector<drive_picker_host::mojom::DriveFilePtr> files) {
  if (drive_upload_click_callback_.is_null()) {
    LOG(WARNING) << "No drive upload click callback, aborting upload.";
    CleanupDrivePicker();
    return;
  }

  auto response = searchbox::mojom::DriveUploadResponse::New();

  auto* contextual_session_handle = GetContextualSessionHandle();
  size_t valid_files_count =
      contextual_session_handle
          ? contextual_session_handle->GetUploadedContextFileInfos().size()
          : 0;

  bool count_limit_hit = false;
  bool size_limit_hit = false;
  const size_t max_total_inputs =
      static_cast<size_t>(GetValidInputState().max_total_inputs);
  if (max_total_inputs == 0) {
    std::move(drive_upload_click_callback_).Run(std::move(response));
    CleanupDrivePicker();
    return;
  }
  const size_t max_files = max_total_inputs;

  for (const auto& file_ptr : files) {
    std::optional<SanitizedDriveFileData> sanitized =
        DrivePickerSanitizer::Sanitize(file_ptr);
    if (!sanitized) {
      drive_picker_result_handler_receiver_.ReportBadMessage(
          "Invalid Drive file data received from renderer.");
      if (!drive_upload_click_callback_.is_null()) {
        std::move(drive_upload_click_callback_)
            .Run(searchbox::mojom::DriveUploadResponse::New());
      }
      CleanupDrivePicker();
      return;
    }
    const auto& file = sanitized.value();

    if (valid_files_count >= max_files) {
      count_limit_hit = true;
      break;
    }

    if (file.size_bytes > kMaxSize) {
      size_limit_hit = true;
      continue;
    }

    if (!contextual_session_handle) {
      continue;
    }

    base::UnguessableToken token =
        contextual_session_handle->CreateContextToken();
    contextual_search::ContextualSearchSessionHandle::DriveUploadParams params;
    params.drive_id = file.drive_id;
    params.resource_key = file.resource_key;
    params.mime_type = file.mime_type;
    params.file_name = file.file_name;
    contextual_session_handle->StartDriveContextUploadFlow(token, params);

    auto success_file = searchbox::mojom::DriveFile::New();
    success_file->token = token;
    success_file->file_name = file.file_name;
    success_file->mime_type = file.mime_type;
    success_file->icon_url = file.icon_url;

    response->files.push_back(std::move(success_file));
    valid_files_count++;
  }

  // Determine highest priority error. File limit takes precedence over size
  // limit.
  if (count_limit_hit) {
    response->error = searchbox::mojom::DriveUploadError::kMaxFilesExceeded;
  } else if (size_limit_hit) {
    response->error = searchbox::mojom::DriveUploadError::kSizeLimitExceeded;
  }

  std::move(drive_upload_click_callback_).Run(std::move(response));
  CleanupDrivePicker();
}

void ContextualSearchboxHandler::OnCancel() {
  if (!drive_upload_click_callback_.is_null()) {
    std::move(drive_upload_click_callback_)
        .Run(searchbox::mojom::DriveUploadResponse::New());
  }
  CleanupDrivePicker();
}

void ContextualSearchboxHandler::OnError(
    drive_picker_host::mojom::DrivePickerError error) {
  LOG(WARNING) << "Drive picker error: " << error;
  if (!drive_upload_click_callback_.is_null()) {
    std::move(drive_upload_click_callback_)
        .Run(searchbox::mojom::DriveUploadResponse::New());
  }
  CleanupDrivePicker();
}

void ContextualSearchboxHandler::OnPickerLoaded() {}
#endif

void ContextualSearchboxHandler::CleanupDrivePicker() {
#if BUILDFLAG(IS_ANDROID)
  // Keep `drive_disclaimer_controller_` owned for the handler's lifetime so
  // in-flight `GetDriveDisclaimerStatus()` calls are not canceled and
  // `FpopServiceImpl` is not destroyed synchronously inside its own callback.
  CancelAndroidDrivePicker();
#else
  drive_disclaimer_controller_.reset();
  drive_picker_result_handler_receiver_.reset();
  drive_picker_controller_.reset();
  drive_picker_deactivation_blocker_.reset();
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  composebox_drive_signin_promo_controller_.reset();
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
#endif  // BUILDFLAG(IS_ANDROID)
}

void ContextualSearchboxHandler::OnDriveUploadClicked(
    OnDriveUploadClickedCallback callback) {
  CHECK(
      base::FeatureList::IsEnabled(omnibox::kComposeboxDriveContextMenuOption));
  CHECK(contextual_search::ContextualSearchService::IsContextSharingEnabled(
      profile_->GetPrefs()));

  if (!drive_upload_click_callback_.is_null()) {
    std::move(callback).Run(searchbox::mojom::DriveUploadResponse::New());
    return;
  }

#if BUILDFLAG(IS_ANDROID)
  drive_upload_click_callback_ = std::move(callback);
#else
  if (drive_picker_result_handler_receiver_.is_bound()) {
    std::move(callback).Run(searchbox::mojom::DriveUploadResponse::New());
    return;
  }

  auto* browser_window_interface =
      webui::GetBrowserWindowInterface(web_contents_);
  if (!browser_window_interface &&
      base::FeatureList::IsEnabled(omnibox::kOmniboxEverywhere)) {
    ProfileBrowserCollection* profile_collection =
        ProfileBrowserCollection::GetForProfile(profile_);
    if (profile_collection) {
      browser_window_interface = profile_collection->GetLastActiveBrowser();
    }
  }
  // Standalone parentless WebContents (like OmniboxEverywhereUI) lack
  // a standard parent browser window interface (BWI). To allow the Drive picker
  // to function even when there is no active browser window (or when Chrome is
  // in the background), we allow `browser_window_interface` to be null, gated
  // behind the Loomnibox feature flag.
  if (!browser_window_interface &&
      !base::FeatureList::IsEnabled(omnibox::kOmniboxEverywhere)) {
    std::move(callback).Run(searchbox::mojom::DriveUploadResponse::New());
    return;
  }

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  // Show the sign-in promo if the user is not signed in with valid credentials.
  if (base::FeatureList::IsEnabled(
          omnibox::kComposeboxDriveContextMenuOptionSigninPromo) &&
      !IsSignedInWithValidCredentials()) {
    std::move(callback).Run(searchbox::mojom::DriveUploadResponse::New());
    // TODO(crbug.com/545561312): Handle visibility of the Drive option when
    // `browser_window_interface` is null (e.g., with `kOmniboxEverywhere`).
    if (browser_window_interface) {
      if (auto* helper = OmniboxPopupWebContentsHelper::FromWebContents(
              web_contents_.get())) {
        if (auto* controller = helper->get_omnibox_controller()) {
          controller->StopAutocomplete(/*clear_result=*/true);
          controller->popup_state_manager()->SetPopupState(
              OmniboxPopupState::kNone);
        }
      }
      if (content::WebContents* target_web_contents =
              GetActiveTabWebContents(web_contents_)) {
        composebox_drive_signin_promo_controller_ =
            std::make_unique<ComposeboxDriveSignInPromoController>(
                target_web_contents);
        composebox_drive_signin_promo_controller_->MaybeShowPromo(
            browser_window_interface);
      }
    }
    return;
  }
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

  drive_upload_click_callback_ = std::move(callback);

  bool is_standalone_popup =
      base::FeatureList::IsEnabled(omnibox::kOmniboxEverywhere) &&
      (web_contents_->GetVisibleURL().host() ==
       chrome::kChromeUIOmniboxEverywhereHost);

  views::Widget* anchor_widget =
      is_standalone_popup ? views::Widget::GetTopLevelWidgetForNativeView(
                                web_contents_->GetContentNativeView())
                          : nullptr;

  // Block deactivation while the Drive picker dialog is active.
  // The window can be absent in unit tests that stub out the browser.
  BrowserWindow* const browser_window =
      BrowserWindow::FromBrowser(browser_window_interface);
  if (auto* location_bar =
          browser_window ? browser_window->GetLocationBar() : nullptr) {
    if (auto* presenter_delegate = location_bar->GetPresenterDelegate()) {
      if (auto* presenter = presenter_delegate->GetOmniboxPopupAimPresenter()) {
        drive_picker_deactivation_blocker_ =
            presenter->CreateDeactivationBlocker();
      }
    }
  }

  if (!drive_picker_controller_) {
    drive_picker_controller_ = std::make_unique<DrivePickerHostController>(
        profile_, browser_window_interface, anchor_widget);
  }
  // Binds the controller's close callback to OnCancel to ensure that if the
  // user closes the widget (e.g. by pressing Escape), the entire session
  // is cleanly reset and all C++ and WebUI state is torn down.
  drive_picker_controller_->set_on_close_callback(base::BindOnce(
      &ContextualSearchboxHandler::OnCancel, weak_ptr_factory_.GetWeakPtr()));
#endif  // BUILDFLAG(IS_ANDROID)

  if (base::FeatureList::IsEnabled(omnibox::kForceDriveDisclaimerAccepted)) {
    ShowDrivePicker(
        drive_picker::DriveDisclaimerController::DisclaimerStatus::kAccepted);
    return;
  }

  auto* disclaimer_controller = GetDriveDisclaimerController();
  if (!disclaimer_controller) {
    if (!drive_upload_click_callback_.is_null()) {
      std::move(drive_upload_click_callback_)
          .Run(searchbox::mojom::DriveUploadResponse::New());
    }
    return;
  }

  disclaimer_controller->CheckDisclaimerStatusAsync(
      base::BindOnce(&ContextualSearchboxHandler::ShowDrivePicker,
                     weak_ptr_factory_.GetWeakPtr()));
}

std::vector<base::UnguessableToken>
ContextualSearchboxHandler::GetUploadedContextTokens() {
  auto* contextual_session_handle = GetContextualSessionHandle();
  if (contextual_session_handle) {
    return contextual_session_handle->GetUploadedContextTokens();
  }
  return {};
}

void ContextualSearchboxHandler::UploadSnapshotTabContextIfPresent() {
  if (!tab_context_snapshot_.has_value()) {
    return;
  }

  auto [context_token, page_content_data] =
      std::move(tab_context_snapshot_.value());
  tab_context_snapshot_.reset();

  UploadTabContext(context_token, std::move(page_content_data));
}

void ContextualSearchboxHandler::SetActiveToolMode(omnibox::ToolKey tool,
                                                   bool is_set_by_aim) {
  CHECK_GE(tool, 0);
  if (auto* metrics_recorder = GetMetricsRecorder()) {
    if (is_set_by_aim) {
      metrics_recorder->RecordToolChangedByAIM(tool);
    }
  }
  if (!input_state_model_) {
    return;
  }
  input_state_model_->SetActiveTool(tool);
}

void ContextualSearchboxHandler::RecordToolSelectionAction(
    omnibox::ToolKey tool) {
  CHECK_GE(tool, 0);
  if (auto* metrics_recorder = GetMetricsRecorder()) {
    metrics_recorder->RecordToolMode(tool);
  }
}

void ContextualSearchboxHandler::RecordModelSelectionAction(
    omnibox::ModelKey model) {
  CHECK_GE(model, 0);
  if (auto* metrics_recorder = GetMetricsRecorder()) {
    metrics_recorder->RecordModelMode(model);
  }
}

void ContextualSearchboxHandler::SetActiveModelMode(omnibox::ModelKey model,
                                                    bool is_set_by_aim) {
  CHECK_GE(model, 0);
  if (auto* metrics_recorder = GetMetricsRecorder()) {
    if (is_set_by_aim) {
      metrics_recorder->RecordModelChangedByAIM(model);
    }
  }
  if (!input_state_model_) {
    return;
  }
  input_state_model_->SetActiveModel(model);
}

void ContextualSearchboxHandler::ActivateMetricsFunnel(
    const std::string& funnel_name) {
  if (auto* metrics_recorder = GetMetricsRecorder()) {
    metrics_recorder->ActivateMetricsFunnel(funnel_name);
  }
}

void ContextualSearchboxHandler::GetInputState(GetInputStateCallback callback) {
  if (!input_state_model_) {
    InitializeInputStateModel();
  } else {
    contextual_tasks::ContextualTasksWebContentsUserData::
        UpdateInputStateModelIdentity(GetActiveTabWebContents(web_contents_),
                                      input_state_model_.get());
    UpdateDrivePickerAvailability();
  }
  if (input_state_model_) {
    std::move(callback).Run(input_state_model_->GetInputState());
  } else {
    std::move(callback).Run(std::nullopt);
  }
}

void ContextualSearchboxHandler::OnInputStateChanged(
    const contextual_search::InputState& state) {
  page_->OnInputStateChanged(state);
#if !BUILDFLAG(IS_ANDROID)
  bool active = IsSmartTabSharingActive();
  if (!last_sent_smart_tab_sharing_active_.has_value() ||
      *last_sent_smart_tab_sharing_active_ != active) {
    last_sent_smart_tab_sharing_active_ = active;
    page_->UpdateSmartTabSharingActive(active);
  }
#endif
}

base::WeakPtr<contextual_search::InputStateModel>
ContextualSearchboxHandler::GetOrCreateInputStateModel() {
  auto* session_handle = GetContextualSessionHandle();
  if (!session_handle) {
    return nullptr;
  }
  return GetOrCreateInputStateModelForSession(web_contents_, *session_handle);
}

// static
base::WeakPtr<contextual_search::InputStateModel>
ContextualSearchboxHandler::GetOrCreateInputStateModelForSession(
    content::WebContents* web_contents,
    contextual_search::ContextualSearchSessionHandle& session_handle) {
  // In the case of the Omnibox popup, `web_contents` refers to the popup's own
  // WebContents, which is shared across multiple tabs. To achieve true per-tab
  // persistence, we must associate the `InputStateModel` with the active tab's
  // `WebContents` instead. For other embedders of `ComposeboxHandler` (e.g.,
  // the Side Panel), `web_contents` already points to the tab's WebContents,
  // so this fallback ensures correct behavior across different embedding
  // contexts.
  content::WebContents* target_web_contents =
      GetActiveTabWebContents(web_contents);
  if (!target_web_contents) {
    return nullptr;
  }
  auto* user_data =
      contextual_tasks::ContextualTasksWebContentsUserData::FromWebContents(
          target_web_contents);
  if (!user_data) {
    contextual_tasks::ContextualTasksWebContentsUserData::CreateForWebContents(
        target_web_contents);
    user_data =
        contextual_tasks::ContextualTasksWebContentsUserData::FromWebContents(
            target_web_contents);
  }

  return user_data->GetOrCreateInputStateModel(session_handle);
}

void ContextualSearchboxHandler::EnableDynamicAimFulfillment() {
  dynamic_aim_fulfillment_enabled_ = true;
  if (input_state_model_) {
    input_state_model_->EnableDynamicAimFulfillment();
    UpdateServerSrpInputMode();
  }
}

void ContextualSearchboxHandler::UpdateServerSrpInputMode() {
  if (!input_state_model_ || !dynamic_aim_fulfillment_enabled_) {
    return;
  }
  auto* aim_eligibility_service =
      AimEligibilityServiceFactory::GetForProfile(profile_);
  if (!aim_eligibility_service) {
    input_state_model_->SetServerSrpInputMode(std::nullopt);
    return;
  }
  const omnibox::AimEligibilityResponse& response =
      aim_eligibility_service->GetMostRecentResponse();
  input_state_model_->SetServerSrpInputMode(
      contextual_search::ServerSrpInputModeFromResponse(response));
}

void ContextualSearchboxHandler::UpdateDrivePickerAvailability() {
#if BUILDFLAG(IS_ANDROID)
  if (!input_state_model_) {
    return;
  }
  input_state_model_->SetDrivePickerAvailable(DrivePickerBridgeJni::isAvailable(
      jni_zero::AttachCurrentThread(), profile_));
#endif  // BUILDFLAG(IS_ANDROID)
}

void ContextualSearchboxHandler::InitializeInputStateModel() {
  auto* previous_model = input_state_model_.get();
  input_state_model_ = GetOrCreateInputStateModel();
  if (!input_state_model_) {
    return;
  }
  // `GetOrCreateInputStateModel()` may return a new model, which starts with
  // dynamic AIM fulfillment disabled, so enable it again.
  if (dynamic_aim_fulfillment_enabled_) {
    input_state_model_->EnableDynamicAimFulfillment();
    UpdateServerSrpInputMode();
  }
  input_state_model_->SetSmartTabSharingActive(IsSmartTabSharingActive());
  input_state_model_->TogglePermanentlyDisabledInputType(
      omnibox::InputType::INPUT_TYPE_BROWSER_TAB,
      !IsContextualSearchTabSharingEligible());
  UpdateDrivePickerAvailability();

  if (input_state_model_.get() == previous_model && input_state_subscription_) {
    return;
  }

  if (profile_) {
    input_state_model_->SetPrefService(profile_->GetPrefs());
  }

  input_state_subscription_ = input_state_model_->Subscribe(
      base::BindRepeating(&ContextualSearchboxHandler::OnInputStateChanged,
                          weak_ptr_factory_.GetWeakPtr()));
  input_state_model_->Initialize();
}

bool ContextualSearchboxHandler::IsContextualSearchTabSharingEligible() const {
  // The default implementation returns true. Inheritors (such as the side
  // panel composebox) can override this to enforce custom or dynamic
  // eligibility.
  return true;
}

tabs::TabInterface* ContextualSearchboxHandler::GetTabForProfile(
    int32_t tab_id) {
  return contextual_tasks::GetTabForProfile(tab_id, profile_);
}

tabs::TabInterface* ContextualSearchboxHandler::GetShareableTabForProfile(
    int32_t tab_id) {
  tabs::TabInterface* const tab = GetTabForProfile(tab_id);
  content::WebContents* const contents = tab ? tab->GetContents() : nullptr;
  if (contents &&
      contextual_tasks::IsInternalPageUrl(contents->GetLastCommittedURL())) {
    return nullptr;
  }
  return tab;
}

void ContextualSearchboxHandler::RecordTabAddedMetric(
    tabs::TabInterface* const tab,
    bool is_tab_suggestion_chip) {
  contextual_tasks::RecordTabAddedMetric(
      tab, GetMetricsRecorder(), is_tab_suggestion_chip,
      webui::GetBrowserWindowInterface(web_contents_));
}

void ContextualSearchboxHandler::DeleteContext(
    const base::UnguessableToken& context_token,
    bool from_automatic_chip) {
  CancelTabContextFetch(context_token);
  // Delete tab underline if it exists:
  if (base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox)) {
    auto it = selected_tabs.find(context_token);
    if (it != selected_tabs.end()) {
      if (auto* active_task_context_provider = GetActiveTaskContextProvider()) {
        active_task_context_provider->RemoveLocalTabUnderline(
            tabs::TabHandle(it->second), web_contents_);
      }
    }
  }
  selected_tabs.erase(context_token);

  auto* contextual_session_handle = GetContextualSessionHandle();
  int num_files = 0;
  if (contextual_session_handle) {
    contextual_session_handle->DeleteFile(context_token);
    num_files = contextual_session_handle->GetUploadedContextFileInfos().size();
  }

  // If the context token matches the cached tab context, we clear the snapshot.
  if (tab_context_snapshot_.has_value() &&
      tab_context_snapshot_.value().first == context_token) {
    if (contextual_session_handle) {
      contextual_session_handle->RemoveUploadedContextToken(context_token);
    }
    tab_context_snapshot_.reset();
    context_input_data_ = std::nullopt;
  } else if (num_files == 0 && tab_context_snapshot_.has_value()) {
    context_input_data_ = std::optional(*tab_context_snapshot_.value().second);
  }

  // Ensure `input_state_model_` is updated when context deleted.
  if (input_state_model_) {
    input_state_model_->OnContextChanged();
  }

  if (base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox)) {
    if (auto* active_task_context_provider = GetActiveTaskContextProvider()) {
      // Trigger a refresh of the active task context provider to ensure that
      // the tab strip underlines are updated immediately to reflect the
      // deletion (e.g. removing the underline of the deselected tab).
      active_task_context_provider->RefreshContext();
    }
  }
}

void ContextualSearchboxHandler::DeleteTabContext(int32_t tab_id) {
  if (!omnibox::IsTabDeselectionInComposeboxEnabled() ||
      !SessionID::IsValidValue(tab_id)) {
    return;
  }

  SessionID session_id = SessionID::InvalidValue();

  // Try to resolve tab_id as a TabHandle first.
  auto* browser_window = webui::GetBrowserWindowInterface(web_contents_);
  auto* tab_list =
      browser_window ? TabListInterface::From(browser_window) : nullptr;
  if (tab_list) {
    for (int i = 0; i < tab_list->GetTabCount(); ++i) {
      tabs::TabInterface* tab = tab_list->GetTab(i);
      if (tab && tab->GetHandle() == tabs::TabHandle(tab_id)) {
        session_id = sessions::SessionTabHelper::IdForTab(tab->GetContents());
        break;
      }
    }
  }

  // Fallback to treating tab_id as SessionID directly.
  if (!session_id.is_valid()) {
    session_id = SessionID::FromSerializedValue(tab_id);
  }

  // TODO(crbug.com/528416084): Consider standardizing on SessionID instead of
  // TabHandle to avoid translation.

  if (!session_id.is_valid()) {
    mojo::ReportBadMessage("Invalid tab ID in DeleteTabContext.");
    return;
  }

  auto* contextual_session_handle = GetContextualSessionHandle();
  if (contextual_session_handle) {
    base::UnguessableToken token =
        contextual_session_handle->GetTokenForTab(session_id);
    if (!token.is_empty()) {
      DeleteContext(token, /*from_automatic_chip=*/false);
    }
  }
}

void ContextualSearchboxHandler::DeleteContextFromBrowser(
    const base::UnguessableToken& context_token,
    bool from_automatic_chip) {
  DeleteContext(context_token, from_automatic_chip);
  page_->OnContextualInputStatusChanged(
      context_token, contextual_search::ContextUploadStatus::kUploadReplaced,
      std::nullopt);
}

void ContextualSearchboxHandler::ClearFiles(
    bool should_block_auto_suggested_tabs) {
  ClearFiles(should_block_auto_suggested_tabs, /*query_submitted=*/false);
}

void ContextualSearchboxHandler::ClearFiles(
    bool should_block_auto_suggested_tabs,
    bool query_submitted) {
  CancelAllTabContextFetches();
  std::set<base::UnguessableToken> submitted_tokens;
  if (auto* contextual_session_handle = GetContextualSessionHandle()) {
    // Clears files if `query_submitted`=true, and if
    // `omnibox::kContextManagementInComposebox` is enabled.
    contextual_session_handle->ClearFiles(query_submitted);
    for (const auto& token :
         contextual_session_handle->GetActiveSubmittedContextTokens()) {
      submitted_tokens.insert(token);
    }
    // Clear cached tab images (snapshots) if tab context no longer exists
    // due to being deleted in `clearFiles` (this will clear it fully
    // if it does decide to).
    if (contextual_session_handle->GetUploadedContextTokens().empty()) {
      context_input_data_ = std::nullopt;
      tab_context_snapshot_.reset();
    }
  } else {  // No active contextual session -> clear all snapshot images.
    context_input_data_ = std::nullopt;
    tab_context_snapshot_.reset();
  }

  // Clear token-to-tab id pairs and local tab underlines for unsubmitted tabs
  // if this function is due to the 'clear all' or close button being clicked
  // (not on query submission). Tabs that were already submitted in previous
  // turns remain in context and keep their underlines.
  if (!query_submitted) {
    std::set<int32_t> removed_handles;
    std::erase_if(selected_tabs, [&](const auto& pair) {
      if (submitted_tokens.contains(pair.first)) {
        return false;
      }
      removed_handles.insert(pair.second);
      return true;
    });
    if (base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox)) {
      if (auto* active_task_context_provider = GetActiveTaskContextProvider()) {
        for (int32_t handle : removed_handles) {
          active_task_context_provider->RemoveLocalTabUnderline(
              tabs::TabHandle(handle), web_contents_);
        }
        // `RemoveLocalTabUnderline()` only removes from
        // `local_tab_underlines_`. Tabs attached on an AIM page are also cached
        // in the provider's `backend_context_tabs_` (which is unioned with
        // `local_tab_underlines_` when notifying observers). Calling
        // `RefreshContext()` after `contextual_session_handle->ClearFiles()`
        // dropped the pending tokens evicts those cleared unsubmitted tabs from
        // `backend_context_tabs_` while keeping any tabs already submitted in
        // prior turns underlined.
        active_task_context_provider->RefreshContext();
      }
    }
  }

  // Ensure `input_state_model_` is updated when context is cleared.
  if (input_state_model_) {
    input_state_model_->OnContextChanged();
  }
}

void ContextualSearchboxHandler::OpenAutocompleteMatch(
    uint32_t result_sequence_id,
    uint8_t line,
    const GURL& url,
    bool are_matches_showing,
    uint8_t mouse_button,
    searchbox::mojom::ActionModifiersPtr modifiers,
    bool via_keyboard) {
  const AutocompleteMatch* match =
      GetMatchWithUrl(result_sequence_id, line, url);

  // Record match navigations for composebox matches.
  const AutocompleteInput* input = GetInput(result_sequence_id);
  bool is_zero_suggest =
      input ? input->IsZeroSuggest()
            : autocomplete_controller()->input().IsZeroSuggest();
  auto* recorder = GetMetricsRecorder();
  bool record_composebox_metric =
      omnibox::IsComposebox(
          client()->GetPageClassification(/*is_prefetch=*/false)) &&
      match && recorder;

  if (record_composebox_metric) {
    if (is_zero_suggest) {
      recorder->RecordZeroSuggestClick(match->IsContextualSearchSuggestion());
    } else {
      recorder->RecordTypedSuggestNavigation(match->IsVerbatimType());
    }
  }

  if (recorder) {
    recorder->RecordNoAcMatchSubmitQuery(/*text_length=*/0, /*file_count=*/0,
                                         /*is_ac_match=*/true);
  }

  SearchboxHandler::OpenAutocompleteMatch(result_sequence_id, line, url,
                                          are_matches_showing, mouse_button,
                                          std::move(modifiers), via_keyboard);
}

void ContextualSearchboxHandler::SetSmartComposeStats(
    searchbox::mojom::SmartComposeStatsPtr smart_compose_stats) {
  if (smart_compose_stats) {
    omnibox::metrics::SmartComposeStats stats;
    stats.set_enabled(smart_compose_stats->enabled);
    stats.set_shown_count(smart_compose_stats->shown_count);
    stats.set_accepted_count(smart_compose_stats->accepted_count);
    stats.set_characters_accepted(smart_compose_stats->characters_accepted);
    stats.set_shown_length(smart_compose_stats->shown_length);
    autocomplete_controller()->SetSmartComposeStats(stats);
  }
}

void ContextualSearchboxHandler::GetDriveDisclaimerStatus(
    GetDriveDisclaimerStatusCallback callback) {
  if (!base::FeatureList::IsEnabled(
          omnibox::kComposeboxDriveContextMenuOption)) {
    std::move(callback).Run(
        searchbox::mojom::DriveDisclaimerStatus::kRestricted);
    return;
  }

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  // Bypass backend disclaimer check when not signed in with valid credentials
  // so WebUI allows the click to proceed to `OnDriveUploadClicked` to show
  // promo.
  if (base::FeatureList::IsEnabled(
          omnibox::kComposeboxDriveContextMenuOptionSigninPromo) &&
      !IsSignedInWithValidCredentials()) {
    std::move(callback).Run(
        searchbox::mojom::DriveDisclaimerStatus::kNotAccepted);
    return;
  }
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

  if (base::FeatureList::IsEnabled(omnibox::kForceDriveDisclaimerAccepted)) {
    std::move(callback).Run(searchbox::mojom::DriveDisclaimerStatus::kAccepted);
    return;
  }
  auto* controller = GetDriveDisclaimerController();
  if (!controller) {
    std::move(callback).Run(
        searchbox::mojom::DriveDisclaimerStatus::kRestricted);
    return;
  }
  controller->CheckDisclaimerStatusAsync(base::BindOnce(
      [](base::WeakPtr<ContextualSearchboxHandler> handler,
         GetDriveDisclaimerStatusCallback callback,
         drive_picker::DriveDisclaimerController::DisclaimerStatus status) {
        if (handler) {
          handler->UpdateDriveConsentPref(status);
        }
        DVLOG(1) << "ContextualSearchboxHandler::GetDriveDisclaimerStatus "
                    "callback: disclaimer status is "
                 << drive_picker::DriveDisclaimerController::
                        DisclaimerStatusToString(status);
        switch (status) {
          case drive_picker::DriveDisclaimerController::DisclaimerStatus::
              kAccepted:
            std::move(callback).Run(
                searchbox::mojom::DriveDisclaimerStatus::kAccepted);
            break;
          case drive_picker::DriveDisclaimerController::DisclaimerStatus::
              kNotAccepted:
            std::move(callback).Run(
                searchbox::mojom::DriveDisclaimerStatus::kNotAccepted);
            break;
          case drive_picker::DriveDisclaimerController::DisclaimerStatus::
              kRestricted:
            std::move(callback).Run(
                searchbox::mojom::DriveDisclaimerStatus::kRestricted);
            break;
        }
      },
      weak_ptr_factory_.GetWeakPtr(),
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(
          std::move(callback),
          searchbox::mojom::DriveDisclaimerStatus::kRestricted)));
}

void ContextualSearchboxHandler::OnDriveDisclaimerAccepted() {
  profile_->GetPrefs()->SetInteger(
      contextual_search::kDriveConsentState,
      static_cast<int>(contextual_search::DriveConsentState::kConsent));
}

void ContextualSearchboxHandler::QueryAutocomplete(
    int32_t query_id,
    std::optional<int32_t> tab_id,
    const std::u16string& input,
    bool prevent_inline_autocomplete,
    uint32_t cursor_position,
    omnibox::SuggestInventory suggest_inventory,
    bool is_on_focus,
    const std::string& keyword,
    searchbox::mojom::InputMethod input_method) {
  if (contextual_tasks_context_service_ && IsSmartTabSharingActive()) {
    BrowserWindowInterface* browser_window =
        webui::GetBrowserWindowInterface(web_contents_);
    contextual_tasks_context_service_->OnTypedQuery(
        browser_window ? browser_window->GetWeakPtr() : nullptr);
  }

  SearchboxHandler::QueryAutocomplete(
      query_id, tab_id, input, prevent_inline_autocomplete, cursor_position,
      suggest_inventory, is_on_focus, keyword, input_method);
}

void ContextualSearchboxHandler::OnContextUploadStatusChanged(
    const base::UnguessableToken& context_token,
    lens::MimeType mime_type,
    contextual_search::ContextUploadStatus context_upload_status,
    const std::optional<contextual_search::ContextUploadErrorType>&
        error_type) {
  const bool is_implicit_upload =
      IsImplicitUpload(GetContextualSessionHandle(), context_token);
  const bool is_failed_terminal_status =
      IsFailedTerminalStatus(context_upload_status);

  // Suppress WebUI error notifications for implicit background uploads (Smart
  // Tab Sharing / auto-recontextualization). Implicit uploads have no
  // composebox chip and forwarding errors to WebUI causes composebox_mixin.ts
  // to display <ntp-error-scrim> and call deleteContext().
  if (!is_implicit_upload || !is_failed_terminal_status) {
    page_->OnContextualInputStatusChanged(context_token, context_upload_status,
                                          error_type);
  }

  if (base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox) &&
      is_failed_terminal_status) {
    RemoveSelectedTabState(context_token);
  }

  // Ensure `input_state_model_` is updated when context status changes.
  if (input_state_model_) {
    input_state_model_->OnContextChanged();
  }
}

void ContextualSearchboxHandler::SubmitQuery(const std::string& query_text,
                                             uint8_t mouse_button,
                                             bool alt_key,
                                             bool ctrl_key,
                                             bool meta_key,
                                             bool shift_key,
                                             bool is_voice_search) {
  const ui::mojom::WindowOpenDisposition disposition = ui::DispositionFromClick(
      /*middle_button=*/mouse_button == 1, alt_key, ctrl_key, meta_key,
      shift_key);
  // TODO(crbug.com/465427521): This implementation may be able to be removed
  // for now since this is handled in `ComposeboxHandler`.
  auto* session_handle = GetContextualSessionHandle();
  omnibox::ChromeAimEntryPoint aim_entry_point = GetAimEntryPoint(
      client()->GetPageClassification(/*is_prefetch=*/false), session_handle);

  ContextualizeQueryAndOpenUrl(query_text, disposition, aim_entry_point,
                               /*additional_params=*/{}, is_voice_search);
}

void ContextualSearchboxHandler::ContextualizeQueryAndOpenUrl(
    const std::string& query_text,
    ui::mojom::WindowOpenDisposition disposition,
    omnibox::ChromeAimEntryPoint aim_entry_point,
    std::map<std::string, std::string> additional_params,
    bool is_voice_search) {
  contextual_tasks::LogThreadWithTabsSubmitted(IsSmartTabSharingActive());
  if (IsSmartTabSharingActive() &&
      !contextual_tasks::ShouldToggleOffAfterSubmit()) {
    auto* session_handle = GetContextualSessionHandle();
    if (session_handle && !session_handle->previous_turns().empty()) {
      contextual_tasks::LogOptOutMidThread(false);
    }
  }

  if (query_contextualizer_) {
    contextual_tasks::QueryContextualizer::ContextualizeParams params;
    params.task_id = GetTaskId();
    params.query_text = query_text;
    params.on_ineligible_callback = base::DoNothing();
    params.on_processed_callback = base::DoNothing();
    auto on_contextualized_callback = base::BindOnce(
        [](base::WeakPtr<ContextualSearchboxHandler> self,
           const std::string& query, ui::mojom::WindowOpenDisposition disp,
           omnibox::ChromeAimEntryPoint entry_point,
           std::map<std::string, std::string> params, bool voice,
           base::WeakPtr<contextual_search::ContextualSearchSessionHandle>
               handle) {
          if (!self) {
            return;
          }
          self->ComputeAndOpenQueryUrl(query, disp, entry_point,
                                       std::move(params), voice);
        },
        weak_ptr_factory_.GetWeakPtr(), query_text, disposition,
        aim_entry_point, std::move(additional_params), is_voice_search);
    bool is_omnibox = false;
#if !BUILDFLAG(IS_ANDROID)
    is_omnibox = OmniboxPopupWebContentsHelper::FromWebContents(
                     web_contents_.get()) != nullptr;
#endif
    if (contextual_tasks::
            GetIsContextualTasksNonBlockingUrlNavigationEnabled() &&
        is_omnibox) {
      params.on_uploads_started_callback =
          std::move(on_contextualized_callback);
      params.complete_callback = base::DoNothing();
    } else {
      params.complete_callback = std::move(on_contextualized_callback);
    }
    params.enable_smart_tab_selection = IsSmartTabSharingActive();
    query_contextualizer_->Contextualize(std::move(params));
    return;
  }

  ComputeAndOpenQueryUrl(query_text, disposition, aim_entry_point,
                         std::move(additional_params), is_voice_search);
}

void ContextualSearchboxHandler::ComputeAndOpenQueryUrl(
    const std::string& query_text,
    ui::mojom::WindowOpenDisposition disposition,
    omnibox::ChromeAimEntryPoint aim_entry_point,
    std::map<std::string, std::string> additional_params,
    bool is_voice_search) {
  using SearchUrlType =
      contextual_search::ContextualSearchContextController::SearchUrlType;
  auto* contextual_session_handle = GetContextualSessionHandle();
  if (contextual_session_handle) {
    // Upload the cached tab context if it exists.
    UploadSnapshotTabContextIfPresent();

    SearchUrlType search_url_type = SearchUrlType::kAim;
    if (input_state_model_ && dynamic_aim_fulfillment_enabled_) {
      // The query goes where the input state model decided (AIM or SRP), unless
      // its params ask for AIM (e.g. an AI Mode suggestion). Typed queries are
      // submitted as their "search what you typed" match, with no `udm`.
      contextual_search::FulfillmentDecision decision =
          contextual_search::ResolveSubmitFulfillment(
              input_state_model_->GetFulfillmentDecision(),
              std::move(additional_params));
      additional_params = std::move(decision.url_params);
      search_url_type = decision.will_fulfill_in_aim ? SearchUrlType::kAim
                                                     : SearchUrlType::kSrp;
      if (auto* metrics_recorder =
              contextual_session_handle->GetMetricsRecorder()) {
        using Destination =
            contextual_search::ContextualSearchDynamicAimFulfillmentDestination;
        metrics_recorder->RecordDynamicAimFulfillmentDestination(
            decision.will_fulfill_in_aim ? Destination::kAim
                                         : Destination::kSrp);
      }
    } else if (input_state_model_) {
      for (auto const& [key, val] :
           // Appends url params for tool and model selection.
           input_state_model_->GetAdditionalQueryParams()) {
        additional_params[key] = val;
      }
    }

    auto search_url_request_info =
        std::make_unique<contextual_search::ContextualSearchContextController::
                             CreateSearchUrlRequestInfo>();
    // This is the time that the user clicked the submit button, however
    // optional autocomplete logic may be run before this if there was a match
    // associated with the query.
    search_url_request_info->query_start_time = base::Time::Now();
    search_url_request_info->query_text = query_text;
    search_url_request_info->search_url_type = search_url_type;
    search_url_request_info->additional_params = additional_params;
    search_url_request_info->aim_entry_point = aim_entry_point;
    search_url_request_info->is_voice_search = is_voice_search;

    // Do not keep tabs in composebox's 'future context to use' since this
    // searchbox handler will be destroyed when this query is submitted and
    // AIM/cobrowsing opens via `CreateSearchUrl`. Tabs are passed to cobrowse
    // composebox through web contents instead.
    auto weak_this = weak_ptr_factory_.GetWeakPtr();
    contextual_session_handle->CreateSearchUrl(
        std::move(search_url_request_info),
        base::BindOnce(
            [](base::WeakPtr<ContextualSearchboxHandler> self,
               ui::mojom::WindowOpenDisposition disposition, GURL url) {
              if (self) {
                self->ProcessContextAndOpenUrl(url, disposition);
              }
            },
            weak_this, disposition));
    if (!weak_this) {
      return;
    }
  }

  ClearFiles(/*should_block_auto_suggested_tabs=*/false,
             /*query_submitted=*/true);
}

void ContextualSearchboxHandler::OnGetTabPageContext(
    bool delay_upload,
    const base::UnguessableToken& context_token,
    std::unique_ptr<lens::ContextualInputData> page_content_data) {
  auto tab_context_fetch = TakeTabContextFetch(context_token);
  if (!tab_context_fetch) {
    return;
  }

  // A deferred fetch can capture the tab after it navigated to an internal
  // page; treat that as a failed fetch.
  if (page_content_data && page_content_data->page_url &&
      contextual_tasks::IsInternalPageUrl(*page_content_data->page_url)) {
    page_content_data.reset();
  }

  if (tab_context_fetch->session) {
    tab_context_fetch->session->CompletePendingTabContextCapture(context_token);
  }
  // `GetContextualSessionHandle()` can replace and destroy the session that
  // started this fetch, so re-check `session` after the lookup.
  auto* current_session_handle =
      tab_context_fetch->session ? GetContextualSessionHandle() : nullptr;
  const bool token_active =
      current_session_handle &&
      current_session_handle == tab_context_fetch->session.get() &&
      std::ranges::contains(current_session_handle->GetUploadedContextTokens(),
                            context_token);

  if (page_content_data && token_active) {
    if (tab_context_fetch->add_tab_context_callback) {
      std::move(tab_context_fetch->add_tab_context_callback)
          .Run(base::ok(context_token));
    }
    if (delay_upload) {
      SnapshotTabContext(context_token, std::move(page_content_data));
    } else {
      UploadTabContext(context_token, std::move(page_content_data));
    }
    if (input_state_model_) {
      input_state_model_->OnContextChanged();
    }
    return;
  }

  if (tab_context_fetch->session) {
    tab_context_fetch->session->RemoveUploadedContextToken(context_token);
  }
  if (!tab_context_fetch->add_tab_context_callback) {
    ReportTabContextFetchFailure(context_token);
    return;
  }

  RemoveSelectedTabState(context_token);
  if (input_state_model_) {
    input_state_model_->OnContextChanged();
  }
  std::move(tab_context_fetch->add_tab_context_callback)
      .Run(base::unexpected(
          contextual_search::ContextUploadErrorType::kBrowserProcessingError));
}

std::unique_ptr<ContextualSearchboxHandler::TabContextFetch>
ContextualSearchboxHandler::TakeTabContextFetch(
    const base::UnguessableToken& context_token) {
  auto it = pending_tab_context_fetches_.find(context_token);
  if (it == pending_tab_context_fetches_.end()) {
    return nullptr;
  }
  auto fetch = std::move(it->second);
  pending_tab_context_fetches_.erase(it);
  return fetch;
}

void ContextualSearchboxHandler::OnTabContextFetchTimeout(
    const base::UnguessableToken& context_token) {
  auto fetch = TakeTabContextFetch(context_token);
  if (!fetch) {
    return;
  }
  ReportTabContextFetchFailure(context_token);
}

void ContextualSearchboxHandler::CancelTabContextFetch(
    const base::UnguessableToken& context_token) {
  auto fetch = TakeTabContextFetch(context_token);
  if (fetch) {
    ReleaseTabContextFetchResources(context_token, *fetch);
  }
}

void ContextualSearchboxHandler::CancelAllTabContextFetches() {
  while (!pending_tab_context_fetches_.empty()) {
    base::UnguessableToken context_token =
        pending_tab_context_fetches_.begin()->first;
    CancelTabContextFetch(context_token);
  }
}

void ContextualSearchboxHandler::ReleaseTabContextFetchResources(
    const base::UnguessableToken& context_token,
    const TabContextFetch& fetch) {
  if (fetch.session) {
    fetch.session->RemoveUploadedContextToken(context_token);
    return;
  }
  auto* tab_contextualization_controller =
      lens::TabContextualizationController::From(
          GetTabForProfile(fetch.tab_id));
  if (tab_contextualization_controller) {
    tab_contextualization_controller->CancelPageContextRequest(context_token);
  }
}

void ContextualSearchboxHandler::ReportTabContextFetchFailure(
    const base::UnguessableToken& context_token) {
  OnContextUploadStatusChanged(
      context_token, lens::MimeType::kUnknown,
      contextual_search::ContextUploadStatus::kUploadFailed,
      contextual_search::ContextUploadErrorType::kBrowserProcessingError);
}

void ContextualSearchboxHandler::RemoveSelectedTabState(
    const base::UnguessableToken& context_token) {
  auto node = selected_tabs.extract(context_token);
  if (node &&
      base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox)) {
    auto* provider = GetActiveTaskContextProvider();
    if (provider) {
      provider->RemoveLocalTabUnderline(tabs::TabHandle(node.mapped()),
                                        web_contents_);
    }
  }
}

void ContextualSearchboxHandler::SnapshotTabContext(
    const base::UnguessableToken& context_token,
    std::unique_ptr<lens::ContextualInputData> page_content_data) {
  auto* contextual_session_handle = GetContextualSessionHandle();
  if (contextual_session_handle) {
    context_input_data_ =
        contextual_session_handle->GetUploadedContextFileInfos().size() > 0
            ? std::nullopt
            : std::optional(*page_content_data);
    if (page_content_data->tab_session_id.has_value()) {
      contextual_session_handle->AttachTabPendingUpload(
          context_token, page_content_data->tab_session_id->id(),
          page_content_data->page_url.value_or(GURL()),
          page_content_data->page_title.value_or(""));
    }
  }
  tab_context_snapshot_.emplace(context_token, std::move(page_content_data));

  page_->OnContextualInputStatusChanged(
      context_token, contextual_search::ContextUploadStatus::kProcessing,
      std::nullopt);
}

void ContextualSearchboxHandler::UploadTabContext(
    const base::UnguessableToken& context_token,
    std::unique_ptr<lens::ContextualInputData> page_content_data) {
  auto* contextual_session_handle = GetContextualSessionHandle();

  if (contextual_session_handle) {
    context_input_data_ = std::nullopt;
    contextual_session_handle->StartTabContextUploadFlow(
        context_token, std::move(page_content_data),
        CreateImageEncodingOptions());
  }
}

void ContextualSearchboxHandler::ProcessContextAndOpenUrl(
    GURL url,
    const ui::mojom::WindowOpenDisposition disposition) {
  if (!url.is_valid() || !profile_) {
    return;
  }

  auto* contextual_session_handle = GetContextualSessionHandle();
  if (!contextual_session_handle) {
    return;
  }

  // A Search results page URL opens like a normal search: skip the AIM side
  // panel and don't hand the session to the target tab, where a later AIM
  // navigation would pick up its context.
  if (dynamic_aim_fulfillment_enabled_ &&
      !contextual_search::UrlRoutesToAim(url)) {
    auto weak_this = weak_ptr_factory_.GetWeakPtr();
    OpenUrl(url, disposition, base::DoNothing());
    if (!weak_this) {
      return;
    }
    if (base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox)) {
      ClearFiles(/*should_block_auto_suggested_tabs=*/false,
                 /*query_submitted=*/true);
    }
    contextual_session_handle->ClearSubmittedContextTokens();
    return;
  }

  auto* contextual_session_service =
      ContextualSearchServiceFactory::GetForProfile(profile_);
  if (!contextual_session_service) {
    return;
  }
  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
      new_contextual_session_handle = contextual_session_service->GetSession(
          contextual_session_handle->session_id(),
          contextual_session_handle->invocation_source());
  if (!new_contextual_session_handle) {
    return;
  }
  new_contextual_session_handle->set_smart_tab_sharing_active(
      IsSmartTabSharingActive());
  new_contextual_session_handle->set_smart_tab_sharing_toggled_since_last_turn(
      contextual_session_handle->smart_tab_sharing_toggled_since_last_turn());
  new_contextual_session_handle->set_sts_toggled_removed_contexts(
      contextual_session_handle->sts_toggled_removed_contexts());
  new_contextual_session_handle->SetSubmittedContextTokens(
      contextual_session_handle->GetSubmittedContextTokens());
  new_contextual_session_handle->SetPersistedTabs(
      contextual_session_handle->GetPersistedTabs());
  new_contextual_session_handle->set_deselected_tabs_urls(
      contextual_session_handle->deselected_tabs_urls());

  // TODO(crbug.com/470404040): Determine what to do with the return
  // value of this call, or move this call to a different location.
  new_contextual_session_handle->CheckSearchContentSharingSettings(
      profile_->GetPrefs());

#if !BUILDFLAG(IS_ANDROID)
  if (OmniboxPopupWebContentsHelper::FromWebContents(web_contents_.get()) &&
      disposition == ui::mojom::WindowOpenDisposition::kCurrentTab) {
    auto* browser_window_interface =
        webui::GetBrowserWindowInterface(web_contents_);
    auto* tab_list = TabListInterface::From(browser_window_interface);
    auto* active_tab = tab_list ? tab_list->GetActiveTab() : nullptr;
    auto* active_web_contents =
        active_tab ? active_tab->GetContents() : nullptr;
    auto* lens_search_controller = LensSearchController::From(active_tab);
    omnibox::ChromeAimEntryPoint aim_entry_point =
        GetAimEntryPoint(client()->GetPageClassification(/*is_prefetch=*/false),
                         new_contextual_session_handle.get());
    if (lens_search_controller &&
        lens_search_controller->StartContextualAimQueryInSidePanel(
            url, new_contextual_session_handle, aim_entry_point)) {
      BrowserWindow* const browser_window =
          browser_window_interface
              ? BrowserWindow::FromBrowser(browser_window_interface)
              : nullptr;
      auto* location_bar =
          browser_window ? browser_window->GetLocationBar() : nullptr;
      if (location_bar) {
        if (auto* controller = location_bar->GetOmniboxController()) {
          if (auto* popup_state_manager = controller->popup_state_manager()) {
            popup_state_manager->SetPopupState(OmniboxPopupState::kNone);
          }
        }
        location_bar->Revert();
      }
      if (active_web_contents) {
        active_web_contents->Focus();
      }
      if (base::FeatureList::IsEnabled(
              omnibox::kContextManagementInComposebox)) {
        ClearFiles(/*should_block_auto_suggested_tabs=*/false,
                   /*query_submitted=*/true);
      }
      contextual_session_handle->ClearSubmittedContextTokens();
      return;
    }
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  std::unique_ptr<contextual_search::InputStateModel> new_input_state_model;
  if (input_state_model_) {
    new_input_state_model =
        std::make_unique<contextual_search::InputStateModel>(
            *input_state_model_, *new_contextual_session_handle);
  }

  std::vector<int32_t> selected_tab_ids;
  if (base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox)) {
    selected_tab_ids = GetSelectedTabIds();
  }

#if !BUILDFLAG(IS_ANDROID)
  if (disposition == ui::mojom::WindowOpenDisposition::kCurrentTab) {
    content::WebContents* target_web_contents = web_contents_.get();
    if (OmniboxPopupWebContentsHelper::FromWebContents(web_contents_.get())) {
      if (auto* browser_window_interface =
              webui::GetBrowserWindowInterface(web_contents_)) {
        if (auto* tab_list = TabListInterface::From(browser_window_interface)) {
          if (auto* active_tab = tab_list->GetActiveTab()) {
            target_web_contents = active_tab->GetContents();
          }
        }
      }
    }
    if (target_web_contents) {
      ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
          target_web_contents)
          ->SetTaskSession(
              std::nullopt, std::move(new_contextual_session_handle),
              std::move(new_input_state_model), std::move(selected_tab_ids));
    }
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  auto navigation_handle_callback = base::BindOnce(
      [](std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
             handle,
         std::unique_ptr<contextual_search::InputStateModel> input_state_model,
         std::vector<int32_t> selected_tab_ids,
         content::NavigationHandle& navigation_handle) {
        if (!handle) {
          return;
        }
        content::WebContents* new_web_contents =
            navigation_handle.GetWebContents();
        ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
            new_web_contents)
            ->SetTaskSession(std::nullopt, std::move(handle),
                             std::move(input_state_model),
                             std::move(selected_tab_ids));
      },
      std::move(new_contextual_session_handle),
      std::move(new_input_state_model), std::move(selected_tab_ids));

  auto weak_this = weak_ptr_factory_.GetWeakPtr();
  OpenUrl(url, disposition, std::move(navigation_handle_callback));
  if (!weak_this) {
    return;
  }
  if (base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox)) {
    ClearFiles(/*should_block_auto_suggested_tabs=*/false,
               /*query_submitted=*/true);
  }
  contextual_session_handle->ClearSubmittedContextTokens();
}

void ContextualSearchboxHandler::OpenUrl(
    GURL url,
    const ui::mojom::WindowOpenDisposition disposition,
    base::OnceCallback<void(content::NavigationHandle&)>
        navigation_handle_callback) {
  // TODO(crbug.com/469137247): Consider moving this logic to the specific
  // subclasses that have aim navigation.
#if !BUILDFLAG(IS_ANDROID)
  if (OmniboxPopupWebContentsHelper::FromWebContents(web_contents_.get())) {
    // For the omnibox navigation case, the active tab's web contents differs
    // from the omnibox one. We transfer the session by creating a new handle
    // (copied from the omnibox handle) and assigning it to the active tab.
    auto* browser_window_interface =
        webui::GetBrowserWindowInterface(web_contents_);
    // Explicitly dismiss the popup and revert the location bar for any
    // query submitted from the Omnibox popup (side panel, web search, voice).
    BrowserWindow* const browser_window =
        browser_window_interface
            ? BrowserWindow::FromBrowser(browser_window_interface)
            : nullptr;
    auto* location_bar =
        browser_window ? browser_window->GetLocationBar() : nullptr;
    if (location_bar) {
      if (auto* controller = location_bar->GetOmniboxController()) {
        if (auto* popup_state_manager = controller->popup_state_manager()) {
          popup_state_manager->SetPopupState(OmniboxPopupState::kNone);
        }
      }
      location_bar->Revert();
    }
    // Popup queries are omnibox searches, like the AI Mode button and @aimode.
    content::OpenURLParams params =
        content::OpenURLParams::CreateBrowserInitiated(
            url, disposition, ui::PAGE_TRANSITION_GENERATED);
    auto* tab_list = TabListInterface::From(browser_window_interface);
    auto* active_tab = tab_list ? tab_list->GetActiveTab() : nullptr;
    auto* active_web_contents =
        active_tab ? active_tab->GetContents() : nullptr;

    auto* target_web_contents = active_web_contents->OpenURL(
        params, std::move(navigation_handle_callback));

    // Manually set the focus to the newly navigated content. Without this,
    // the focus is re-captured by the Omnibox after query submission (see:
    // http://crbug.com/469458346).
    if (target_web_contents &&
        disposition != ui::mojom::WindowOpenDisposition::kNewBackgroundTab) {
      target_web_contents->Focus();
    }
    return;
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  // `web_contents_` hosts the WebUI that owns `this`, so the navigation must
  // not run on this stack; see `OpenUrlAsync()`.
  OpenUrlAsync(web_contents_,
               content::OpenURLParams::CreateBrowserInitiated(
                   url, disposition, ui::PAGE_TRANSITION_LINK),
               std::move(navigation_handle_callback));
}

std::optional<base::Uuid> ContextualSearchboxHandler::GetTaskId() const {
  if (!web_contents_) {
    return std::nullopt;
  }
  auto* helper =
      ContextualSearchWebContentsHelper::FromWebContents(web_contents_);
  return helper ? helper->task_id() : std::nullopt;
}

contextual_tasks::ActiveTaskContextProvider*
ContextualSearchboxHandler::GetActiveTaskContextProvider() {
  auto* browser_window_interface =
      webui::GetBrowserWindowInterface(web_contents_);
  return browser_window_interface
             ? contextual_tasks::ActiveTaskContextProvider::From(
                   browser_window_interface)
             : nullptr;
}

contextual_tasks::ContextualTasksUIInterface*
ContextualSearchboxHandler::GetContextualTasksUiInterface() {
  return contextual_tasks::GetWebUiInterface(web_contents_);
}

#if !BUILDFLAG(IS_ANDROID)
void ContextualSearchboxHandler::ShowDrivePicker(
    drive_picker::DriveDisclaimerController::DisclaimerStatus status) {
  // Sync the authoritative backend Consent state into the profile's
  // `kDriveConsentState` Preference Cache.
  UpdateDriveConsentPref(status);

  bool accepted =
      status ==
      drive_picker::DriveDisclaimerController::DisclaimerStatus::kAccepted;

  auto request = std::make_unique<drive_picker_host::DrivePickerHostRequest>(
      accepted
          ? drive_picker_host::DrivePickerHostRequest::RequestType::kPickerUi
          : drive_picker_host::DrivePickerHostRequest::RequestType::
                kConsentDialog,
      drive_picker_result_handler_receiver_.BindNewPipeAndPassRemote());

  drive_picker_controller_->ShowDrivePickerHost(std::move(request));

  drive_picker_result_handler_receiver_.set_disconnect_handler(
      base::BindOnce(&ContextualSearchboxHandler::OnDrivePickerDisconnected,
                     weak_ptr_factory_.GetWeakPtr()));
}
#endif  // !BUILDFLAG(IS_ANDROID)

void ContextualSearchboxHandler::UpdateDriveConsentPref(
    drive_picker::DriveDisclaimerController::DisclaimerStatus status) {
  DVLOG(1) << "ContextualSearchboxHandler::UpdateDriveConsentPref: status is "
           << drive_picker::DriveDisclaimerController::DisclaimerStatusToString(
                  status);

  PrefService* prefs = profile_->GetPrefs();
  contextual_search::DriveConsentState consent_state =
      contextual_search::DriveConsentState::kNotReady;
  switch (status) {
    case drive_picker::DriveDisclaimerController::DisclaimerStatus::kAccepted:
      // User accepted the disclaimer.
      consent_state = contextual_search::DriveConsentState::kConsent;
      break;
    case drive_picker::DriveDisclaimerController::DisclaimerStatus::
        kNotAccepted:
      // Disclaimer has not been accepted.
      consent_state = contextual_search::DriveConsentState::kNotConsent;
      break;
    case drive_picker::DriveDisclaimerController::DisclaimerStatus::kRestricted:
      // Policy restricts access.
      consent_state = contextual_search::DriveConsentState::kRestricted;
      break;
  }
  prefs->SetInteger(contextual_search::kDriveConsentState,
                    static_cast<int>(consent_state));
}

#if !BUILDFLAG(IS_ANDROID)
bool ContextualSearchboxHandler::IsSignedInWithValidCredentials() const {
  auto* identity_manager = IdentityManagerFactory::GetForProfile(profile_);
  return contextual_tasks::IsSignedInToBrowserWithValidCredentials(
      identity_manager);
}
#endif  // !BUILDFLAG(IS_ANDROID)

drive_picker::DriveDisclaimerController*
ContextualSearchboxHandler::GetDriveDisclaimerController() {
  if (!drive_disclaimer_controller_) {
    auto* identity_manager = IdentityManagerFactory::GetForProfile(profile_);
    if (!identity_manager) {
      return nullptr;
    }
    auto url_loader_factory = profile_->GetDefaultStoragePartition()
                                  ->GetURLLoaderFactoryForBrowserProcess();
    auto fpop_service = contextual_search::FpopService::Create(
        identity_manager, std::move(url_loader_factory));
    drive_disclaimer_controller_ =
        std::make_unique<drive_picker::DriveDisclaimerController>(
            std::move(fpop_service));
  }
  return drive_disclaimer_controller_.get();
}

#if BUILDFLAG(IS_ANDROID)
void ContextualSearchboxHandler::ShowDrivePicker(
    drive_picker::DriveDisclaimerController::DisclaimerStatus status) {
  UpdateDriveConsentPref(status);
  if (drive_upload_click_callback_.is_null()) {
    CleanupDrivePicker();
    return;
  }

  ui::WindowAndroid* window =
      web_contents_ ? web_contents_->GetTopLevelNativeWindow() : nullptr;
  using DisclaimerStatus =
      drive_picker::DriveDisclaimerController::DisclaimerStatus;
  if (!window || status == DisclaimerStatus::kRestricted) {
    std::move(drive_upload_click_callback_)
        .Run(searchbox::mojom::DriveUploadResponse::New());
    CleanupDrivePicker();
    return;
  }

  JNIEnv* env = jni_zero::AttachCurrentThread();
  drive_picker_bridge_.Reset(DrivePickerBridgeJni::start(
      env, window, profile_,
      /*needsConsent=*/status != DisclaimerStatus::kAccepted,
      base::android::ToJniCallback<JList<JDriveAttachmentMetadata>>(
          base::BindOnce(&ContextualSearchboxHandler::OnDriveFilesPicked,
                         weak_ptr_factory_.GetWeakPtr()))));
}

void ContextualSearchboxHandler::OnDriveFilesPicked(
    const jni_zero::JavaRef<jobject>& j_files) {
  drive_picker_bridge_.Reset();
  if (drive_upload_click_callback_.is_null()) {
    CleanupDrivePicker();
    return;
  }
  ProcessPickedDriveFiles(
      jni_zero::FromJniType<std::vector<
          contextual_search::ContextualSearchSessionHandle::DriveUploadParams>>(
          j_files.As<JCollection<jobject>>()));
}

void ContextualSearchboxHandler::ProcessPickedDriveFiles(
    const std::vector<
        contextual_search::ContextualSearchSessionHandle::DriveUploadParams>&
        files) {
  if (drive_upload_click_callback_.is_null()) {
    CleanupDrivePicker();
    return;
  }

  auto response = searchbox::mojom::DriveUploadResponse::New();
  auto* contextual_session_handle = GetContextualSessionHandle();
  const int max_total_inputs = GetValidInputState().max_total_inputs;
  if (!contextual_session_handle || max_total_inputs <= 0) {
    std::move(drive_upload_click_callback_).Run(std::move(response));
    CleanupDrivePicker();
    return;
  }

  // Register each picked file for backend upload until `max_files` is reached,
  // counting the files already attached.
  const size_t max_files = static_cast<size_t>(max_total_inputs);
  size_t valid_files_count =
      contextual_session_handle->GetUploadedContextFileInfos().size();
  for (const auto& file : files) {
    std::string top_level_type;
    std::string subtype;
    if (!contextual_search::IsValidDriveId(file.drive_id) ||
        !net::ParseMimeTypeWithoutParameter(file.mime_type, &top_level_type,
                                            &subtype)) {
      continue;
    }
    std::optional<std::string> sanitized_name =
        contextual_search::SanitizeDriveFileName(file.file_name);
    if (!sanitized_name) {
      continue;
    }
    if (valid_files_count >= max_files) {
      response->error = searchbox::mojom::DriveUploadError::kMaxFilesExceeded;
      break;
    }

    contextual_search::ContextualSearchSessionHandle::DriveUploadParams
        sanitized_file = file;
    sanitized_file.file_name = std::move(*sanitized_name);
    sanitized_file.mime_type = base::StrCat({top_level_type, "/", subtype});
    if (sanitized_file.resource_key &&
        !contextual_search::IsValidDriveId(*sanitized_file.resource_key)) {
      sanitized_file.resource_key = std::nullopt;
    }

    base::UnguessableToken token =
        contextual_session_handle->CreateContextToken();
    contextual_session_handle->StartDriveContextUploadFlow(token,
                                                           sanitized_file);

    auto success_file = searchbox::mojom::DriveFile::New();
    success_file->token = token;
    success_file->file_name = sanitized_file.file_name;
    success_file->mime_type = sanitized_file.mime_type;
    success_file->icon_url = GetDriveFileTypeIconUrl(top_level_type, subtype);
    response->files.push_back(std::move(success_file));
    valid_files_count++;
  }

  std::move(drive_upload_click_callback_).Run(std::move(response));
  CleanupDrivePicker();
}

void ContextualSearchboxHandler::CancelAndroidDrivePicker() {
  if (auto bridge = std::move(drive_picker_bridge_)) {
    Java_DrivePickerBridge_destroy(jni_zero::AttachCurrentThread(), bridge);
  }
}
#endif  // BUILDFLAG(IS_ANDROID)

void ContextualSearchboxHandler::ShowScreenshotMenu(
    const gfx::Rect& anchor_rect) {
  if (screenshare_controller_) {
    screenshare_controller_->ShowScreenshotMenu(anchor_rect);
  }
}

void ContextualSearchboxHandler::StartScreenshare(
    bool prefer_entire_screen,
    StartScreenshareCallback callback) {
  if (screenshare_controller_) {
    screenshare_controller_->StartScreenshare(prefer_entire_screen,
                                              std::move(callback));
  } else {
    std::move(callback).Run(std::nullopt);
  }
}

void ContextualSearchboxHandler::CaptureRegionScreenshot(
    CaptureRegionScreenshotCallback callback) {
  if (screenshare_controller_) {
    screenshare_controller_->CaptureRegionScreenshot(std::move(callback));
  } else {
    std::move(callback).Run(std::nullopt);
  }
}

bool ContextualSearchboxHandler::CancelChromeDefaultPicker() {
  if (screenshare_controller_) {
    return screenshare_controller_->CancelChromeDefaultPicker();
  }
  return false;
}

void ContextualSearchboxHandler::CaptureWindow(
    const content::DesktopMediaID& window,
    StartScreenshareCallback callback) {
  if (!screenshare_controller_) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  screenshare_controller_->CaptureWindow(window, std::move(callback));
}

bool ContextualSearchboxHandler::IsScreenshareInProgress() const {
  return screenshare_controller_ &&
         screenshare_controller_->IsScreenshareInProgress();
}

void ContextualSearchboxHandler::UploadScreenshot(
    std::string file_name,
    std::string mime_type,
    mojo_base::BigBuffer file_bytes,
    std::optional<lens::ImageEncodingOptions> image_encoding_options,
    AddFileContextCallback callback) {
  AddFileContextFromBrowser(
      std::move(file_name), std::move(mime_type), std::move(file_bytes),
      std::move(image_encoding_options), std::move(callback));
}

void ContextualSearchboxHandler::AddFileContextToPage(
    const base::UnguessableToken& token,
    searchbox::mojom::SelectedFileInfoPtr file_info) {
  AddFileContextFromBrowser(token, std::move(file_info));
}

void ContextualSearchboxHandler::OnScreenshotMenuClosed() {
  if (page_) {
    page_->OnScreenshotMenuClosed();
  }
}
