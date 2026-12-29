// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/lens/lens_overlay_side_panel_coordinator.h"

#include <vector>

#include "base/feature_list.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/companion/text_finder/text_finder_manager.h"
#include "chrome/browser/companion/text_finder/text_highlighter_manager.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/lens/lens_help_menu_utils.h"
#include "chrome/browser/ui/lens/lens_media_link_handler.h"
#include "chrome/browser/ui/lens/lens_overlay_controller.h"
#include "chrome/browser/ui/lens/lens_overlay_query_controller.h"
#include "chrome/browser/ui/lens/lens_overlay_url_builder.h"
#include "chrome/browser/ui/lens/lens_search_controller.h"
#include "chrome/browser/ui/lens/lens_search_feature_flag_utils.h"
#include "chrome/browser/ui/lens/lens_searchbox_controller.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "components/google/core/common/google_util.h"
#include "components/lens/lens_features.h"
#include "components/lens/lens_overlay_dismissal_source.h"
#include "components/lens/lens_overlay_invocation_source.h"
#include "components/lens/lens_overlay_metrics.h"
#include "components/lens/lens_overlay_side_panel_menu_option.h"
#include "components/lens/lens_overlay_side_panel_result.h"
#include "components/lens/lens_url_utils.h"
#include "components/shared_highlighting/core/common/fragment_directives_utils.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/media_session.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "net/base/net_errors.h"
#include "net/base/network_change_notifier.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "net/base/url_util.h"
#include "third_party/lens_server_proto/lens_overlay_selection_type.pb.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/window_open_disposition_utils.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/vector_icons.h"

#if BUILDFLAG(ENABLE_PDF)
#include "chrome/browser/pdf/pdf_extension_util.h"
#include "components/pdf/browser/pdf_document_helper.h"
#endif  // BUILDFLAG(ENABLE_PDF)

namespace lens {

namespace {

inline constexpr char kChromeSideSearchVersionHeaderName[] =
    "X-Chrome-Side-Search-Version";
inline constexpr char kChromeSideSearchVersionHeaderValue[] = "1";

// Checks to see if the navigation is a same document navigation that is not in
// the iframe. This is used to ignore navigations that are not relevant to the
// results in the side panel iframe.
bool IsIframesResultsNavigation(content::NavigationHandle* navigation_handle) {
  const GURL& nav_url = navigation_handle->GetURL();
  return navigation_handle->IsRendererInitiated() &&
         nav_url.SchemeIsHTTPOrHTTPS() && !navigation_handle->IsSameDocument() &&
         !navigation_handle->IsInPrimaryMainFrame() &&
         navigation_handle->GetParentFrame() &&
         navigation_handle->GetParentFrame()->IsInPrimaryMainFrame();
}

bool IsSiteTrusted(const GURL& url) {
  if (google_util::IsGoogleDomainUrl(
          url, google_util::ALLOW_SUBDOMAIN,
          google_util::DISALLOW_NON_STANDARD_PORTS)) {
    return true;
  }

  // This is a workaround for local development where the URL may be a
  // non-Google domain / proxy. If the Finch flag for the lens overlay results
  // search URL is not set to a Google domain, make sure the request is coming
  // from the results search URL page.
  if (net::registry_controlled_domains::SameDomainOrHost(
          url, GURL(lens::features::GetLensOverlayResultsSearchURL()),
          net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES)) {
    return true;
  }

  return false;
}

SidePanelUI* GetSidePanelUI(LensSearchController* controller) {
  return SidePanelUI::From(
      controller->GetTabInterface()->GetBrowserWindowInterface());
}

}  // namespace

SearchQuery::SearchQuery(std::string text_query, GURL url)
    : search_query_text_(std::move(text_query)),
      search_query_url_(std::move(url)) {}

SearchQuery::SearchQuery(const SearchQuery& other) {
  search_query_text_ = other.search_query_text_;
  if (other.selected_region_) {
    selected_region_ = other.selected_region_->Clone();
  }
  selected_region_bitmap_ = other.selected_region_bitmap_;
  selected_region_thumbnail_uri_ = other.selected_region_thumbnail_uri_;
  search_query_url_ = other.search_query_url_;
  selected_text_ = other.selected_text_;
  lens_selection_type_ = other.lens_selection_type_;
}

SearchQuery& SearchQuery::operator=(const SearchQuery& other) {
  search_query_text_ = other.search_query_text_;
  if (other.selected_region_) {
    selected_region_ = other.selected_region_->Clone();
  }
  selected_region_bitmap_ = other.selected_region_bitmap_;
  selected_region_thumbnail_uri_ = other.selected_region_thumbnail_uri_;
  search_query_url_ = other.search_query_url_;
  selected_text_ = other.selected_text_;
  lens_selection_type_ = other.lens_selection_type_;
  return *this;
}

SearchQuery::~SearchQuery() = default;

LensOverlaySidePanelCoordinator::LensOverlaySidePanelCoordinator(
    LensSearchController* lens_search_controller)
    : lens_search_controller_(lens_search_controller) {}

LensOverlaySidePanelCoordinator::~LensOverlaySidePanelCoordinator() = default;

void LensOverlaySidePanelCoordinator::RegisterEntryAndShow() {
  if (state_ != State::kOff) {
    // Exit early if the side panel is already registered or opening.
    return;
  }

  state_ = State::kOpeningSidePanel;
  initialization_data_ = std::make_unique<SidePanelInitializationData>();
}

SidePanelType LensOverlaySidePanelCoordinator::GetPanelType() const {
  return SidePanelType::kContent;
}

void LensOverlaySidePanelCoordinator::SetSidePanelNewTabUrl(const GURL& url) {
  side_panel_new_tab_url_ = lens::RemoveSidePanelURLParameters(url);
}

void LensOverlaySidePanelCoordinator::OnEntryWillHide(
    SidePanelEntry* entry,
    SidePanelEntryHideReason reason) {
  GetLensSearchController()->OnSidePanelWillHide(reason);
}

void LensOverlaySidePanelCoordinator::OnEntryHidden(
    SidePanelEntry* entry,
    SidePanelEntryHideReason reason) {
  // We cannot distinguish between:
  //   (1) A teardown during the middle of the async close process from
  //   LensOverlayController.
  //   (2) The user clicked the 'x' button while the overlay is showing.
  //   (3) The side panel naturally went away after a tab switch.
  // Forward to LensOverlayController to have it disambiguate.
  GetLensSearchController()->OnSidePanelHidden();
}

content::WebContents*
LensOverlaySidePanelCoordinator::GetSidePanelWebContents() {
  return nullptr;
}

bool LensOverlaySidePanelCoordinator::MaybeHandleTextDirectives(
    content::NavigationHandle* navigation_handle) {
  const GURL& nav_url = navigation_handle->GetURL();
  if (ShouldHandleTextDirectives(nav_url)) {
    const GURL& page_url = lens_search_controller_->GetTabInterface()
                               ->GetContents()
                               ->GetLastCommittedURL();
    // Need to check if the page URL matches the navigation URL again. This is
    // because in the case of the navigation URL being a search URL with a text
    // fragment, it should open in a new tab instead of the side panel. This
    // also adds an additional check to make sure the text query parameters
    // match.
    if (lens::IsValidSearchResultsUrl(nav_url)) {
      auto page_url_text_query = lens::ExtractTextQueryParameterValue(page_url);
      auto nav_url_text_query = lens::ExtractTextQueryParameterValue(nav_url);
      if (page_url.GetHost() != nav_url.GetHost() ||
          page_url.GetPath() != nav_url.GetPath() ||
          page_url_text_query != nav_url_text_query) {
        lens::RecordHandleTextDirectiveResult(
            lens::LensOverlayTextDirectiveResult::kOpenedInNewTab);
        // Preserve security-relevant initiator information from the original
        // navigation.
        content::OpenURLParams params =
            content::OpenURLParams::FromNavigationHandle(navigation_handle);
        params.frame_tree_node_id = content::FrameTreeNodeId();
        params.disposition =
            ui::mojom::WindowOpenDisposition::kNewForegroundTab;
        lens_search_controller_->GetTabInterface()
            ->GetBrowserWindowInterface()
            ->OpenURL(params, /*navigation_handle_callback=*/{});
        return true;
      }
    }

    // Nav url should have a text fragment.
    auto text_fragments =
        shared_highlighting::ExtractTextFragments(nav_url.GetRef());

    // Create and attach a `TextFinderManager` to the primary page.
    content::Page& page = lens_search_controller_->GetTabInterface()
                              ->GetContents()
                              ->GetPrimaryPage();
    companion::TextFinderManager* text_finder_manager =
        companion::TextFinderManager::GetOrCreateForPage(page);
    // Preserve security-relevant initiator information from the original
    // navigation.
    content::OpenURLParams params =
        content::OpenURLParams::FromNavigationHandle(navigation_handle);
    params.frame_tree_node_id = content::FrameTreeNodeId();
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;

    text_finder_manager->CreateTextFinders(
        text_fragments,
        base::BindOnce(
            &LensOverlaySidePanelCoordinator::OnTextFinderLookupComplete,
            weak_ptr_factory_.GetWeakPtr(), std::move(params)));
    return true;
  }
  return false;
}

bool LensOverlaySidePanelCoordinator::MaybeHandleContextualMediaLink(
    const GURL& nav_url) {
  // Exit early if the feature is disabled or the overlay is showing.
  if (!lens::features::IsLensVideoCitationsEnabled() ||
      GetLensOverlayController()->IsOverlayShowing()) {
    return false;
  }

  return lens::LensMediaLinkHandler(
             lens_search_controller_->GetTabInterface()->GetContents())
      .MaybeReplaceNavigation(nav_url);
}

bool LensOverlaySidePanelCoordinator::IsEntryShowing() {
  auto* side_panel_ui = GetSidePanelUI(GetLensSearchController());
  if (!side_panel_ui) {
    return false;
  }

  return side_panel_ui->IsSidePanelEntryShowing(
      SidePanelEntry::Key(SidePanelEntry::Id::kLensOverlayResults));
}

void LensOverlaySidePanelCoordinator::NotifyNewQueryLoaded(std::string query,
                                                           GURL search_url) {
  CHECK(initialization_data_);

  // If we are loading the query that was just popped, do not add it to the
  // stack.
  auto loaded_search_query =
      initialization_data_->currently_loaded_search_query_;
  if (loaded_search_query &&
      AreSearchUrlsEquivalent(loaded_search_query->search_query_url_,
                              search_url)) {
    return;
  }

  // A search URL without a Lens mode parameter indicates a click on a related
  // search or other in-SRP refinement. In this case, we should clear all
  // selection and thumbnail state.
  const std::string lens_mode = lens::ExtractLensModeParameterValue(search_url);
  if (lens_mode.empty()) {
    GetLensOverlayController()->SetAdditionalSearchQueryParams(
        /*additional_search_query_params=*/{});
    GetLensSearchboxController()->SetSearchboxThumbnail("");
    GetLensOverlayController()->ClearAllSelections();
    GetLensSearchboxController()->SetSearchboxThumbnail(std::string());
    GetLensSearchboxController()->SetShowSidePanelSearchboxThumbnail(false);
  } else {
    GetLensSearchboxController()->SetShowSidePanelSearchboxThumbnail(true);
  }

  // Grab the current state of the overlay and use it to update populate the
  // query stack and currently loaded query.
  lens::SearchQuery search_query(query, search_url);
  GetLensOverlayController()->AddOverlayStateToSearchQuery(search_query);
  GetLensSearchboxController()->AddSearchboxStateToSearchQuery(search_query);

  // Add what was the currently loaded search query to the query stack,
  // if it is present.
  if (loaded_search_query) {
    initialization_data_->search_query_history_stack_.push_back(
        loaded_search_query.value());
    SetBackArrowVisible(/*visible=*/true);
  }

  // Set the currently loaded search query to the one we just created.
  initialization_data_->currently_loaded_search_query_.reset();
  initialization_data_->currently_loaded_search_query_ = search_query;

  // Update searchbox and selection state to match the new query.
  GetLensSearchboxController()->SetSearchboxInputText(query);
}

void LensOverlaySidePanelCoordinator::ExecuteCommand(int command_id,
                                                     int event_flags) {
  switch (command_id) {
    case COMMAND_MY_ACTIVITY: {
      lens::RecordSidePanelMenuOptionSelected(
          lens::LensOverlaySidePanelMenuOption::kMyActivity);
      ActivityRequestedByEvent(lens_search_controller_->GetTabInterface(),
                               event_flags);
      break;
    }
    case COMMAND_LEARN_MORE: {
      lens::RecordSidePanelMenuOptionSelected(
          lens::LensOverlaySidePanelMenuOption::kLearnMore);
      InfoRequestedByEvent(lens_search_controller_->GetTabInterface(),
                           event_flags);
      break;
    }
    case COMMAND_SEND_FEEDBACK: {
      lens::RecordSidePanelMenuOptionSelected(
          lens::LensOverlaySidePanelMenuOption::kSendFeedback);
      FeedbackRequestedByEvent(lens_search_controller_->GetTabInterface(),
                               event_flags);
      break;
    }
    default: {
      lens::RecordSidePanelMenuOptionSelected(
          lens::LensOverlaySidePanelMenuOption::kUnknown);
      NOTREACHED() << "Unknown option";
    }
  }
}

void LensOverlaySidePanelCoordinator::SetShowProtectedErrorPage(
    bool show_protected_error_page) {
  if (show_protected_error_page) {
    side_panel_should_show_error_page_ = true;
    side_panel_result_status_ = SidePanelResultStatus::kErrorPageShownProtected;
  } else if (side_panel_result_status_ ==
             SidePanelResultStatus::kErrorPageShownProtected) {
    side_panel_should_show_error_page_ = false;
    side_panel_result_status_ = SidePanelResultStatus::kResultShown;
  }
}

bool LensOverlaySidePanelCoordinator::IsShowingProtectedErrorPage() {
  return side_panel_should_show_error_page_ &&
         side_panel_result_status_ ==
             SidePanelResultStatus::kErrorPageShownProtected;
}

void LensOverlaySidePanelCoordinator::SetLatestPageUrlWithResponse(
    const GURL& url) {
  latest_page_url_with_response_ = url;
}

bool LensOverlaySidePanelCoordinator::IsSidePanelBound() {
  return false;
}

void LensOverlaySidePanelCoordinator::LoadURLInResultsFrame(const GURL& url) {
  CHECK(state_ != State::kOff) << "Side panel is not registered. You must "
                                  "first call RegisterEntryAndShow().";
  pending_side_panel_url_ = std::make_optional<GURL>(url);
  RegisterEntryAndShow();
}

void LensOverlaySidePanelCoordinator::NotifyPageContentUpdated() {}

void LensOverlaySidePanelCoordinator::MaybeSetSidePanelShowErrorPage(
    bool should_show_error_page,
    SidePanelResultStatus status) {
  if (side_panel_should_show_error_page_ == should_show_error_page &&
      side_panel_result_status_ != SidePanelResultStatus::kUnknown) {
    return;
  }

  side_panel_should_show_error_page_ = should_show_error_page;
  side_panel_result_status_ = status;
}

void LensOverlaySidePanelCoordinator::SetSidePanelIsOffline(bool is_offline) {
  if (side_panel_result_status_ ==
          SidePanelResultStatus::kErrorPageShownStartQueryError ||
      side_panel_result_status_ ==
          SidePanelResultStatus::kErrorPageShownProtected) {
    return;
  }

  MaybeSetSidePanelShowErrorPage(
      is_offline, is_offline ? SidePanelResultStatus::kErrorPageShownOffline
                             : SidePanelResultStatus::kResultShown);
}

void LensOverlaySidePanelCoordinator::SetSidePanelIsLoadingResults(
    bool is_loading) {}

void LensOverlaySidePanelCoordinator::SetBackArrowVisible(bool visible) {}

void LensOverlaySidePanelCoordinator::SetPageContentUploadProgress(
    double progress) {}

void LensOverlaySidePanelCoordinator::SendClientMessageToAim(
    const std::vector<uint8_t>& serialized_message) {}

void LensOverlaySidePanelCoordinator::AimHandshakeReceived() {}

void LensOverlaySidePanelCoordinator::AimResultsChanged(bool on_aim) {
  // Close the overlay if the user transitions to the AIM UI.
  if (on_aim && GetLensOverlayController()->IsOverlayShowing()) {
    lens_search_controller_->HideOverlay(
        lens::LensOverlayDismissalSource::kContextualTasksSrpToAimTransition);
  }
}

void LensOverlaySidePanelCoordinator::SetIsOverlayShowing(bool is_showing) {}

void LensOverlaySidePanelCoordinator::FocusResultsFrame() {}

void LensOverlaySidePanelCoordinator::SuppressGhostLoader() {}

void LensOverlaySidePanelCoordinator::FocusSearchbox() {}

LensOverlaySidePanelCoordinator::SidePanelInitializationData::
    SidePanelInitializationData() = default;
LensOverlaySidePanelCoordinator::SidePanelInitializationData::
    ~SidePanelInitializationData() = default;

void LensOverlaySidePanelCoordinator::DeregisterEntryAndCleanup() {
  auto* tab_interface = lens_search_controller_->GetTabInterface();
  auto* registry = SidePanelRegistry::From(tab_interface);

  CHECK(registry);

  // Remove the side panel entry observer if it is present.
  auto* registered_entry = registry->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntry::Id::kLensOverlayResults));
  if (registered_entry) {
    registered_entry->RemoveObserver(this);
  }

  // This is a no-op if the entry does not exist.
  registry->Deregister(
      SidePanelEntry::Key(SidePanelEntry::Id::kLensOverlayResults));

  // Cleanup internal state.
  initialization_data_.reset();
  pending_side_panel_url_.reset();
  side_panel_should_show_error_page_ = false;
  side_panel_new_tab_url_ = GURL();
  side_panel_result_status_ = SidePanelResultStatus::kUnknown;

  state_ = State::kOff;
}

// This method is called when the WebContents wants to open a link in a new
// tab (e.g. an anchor tag with target="_blank"). This delegate does not
// override AddNewContents(), so the WebContents is not actually created.
// Instead it forwards the parameters to the real browser. The navigation
// throttle is not sufficient to handle this because it only handles navigations
// within the same web contents.
void LensOverlaySidePanelCoordinator::DidOpenRequestedURL(
    content::WebContents* new_contents,
    content::RenderFrameHost* source_render_frame_host,
    const GURL& url,
    const content::Referrer& referrer,
    ui::mojom::WindowOpenDisposition disposition,
    ui::PageTransition transition,
    bool started_from_context_menu,
    bool renderer_initiated) {
  // Ensure that the navigation is coming from a page we trust before
  // redirecting to main browser.
  if (!IsSiteTrusted(
          source_render_frame_host->GetLastCommittedOrigin().GetURL())) {
    return;
  }

  // This navigation is created from this component to open a link in a new tab.
  // We use the `renderer_initiated` value from the source navigation and plumb
  // the `initiator_origin`, `initiator_frame_token`, and `initiator_process_id`
  // to preserve security properties (like sandbox flags).
  content::OpenURLParams params =
      renderer_initiated
          ? content::OpenURLParams::CreateRendererInitiated(
                lens::MaybeStripParamsForShopping(url), disposition, transition,
                referrer,
                source_render_frame_host->GetCurrentInitiatorNavigationState())
          : content::OpenURLParams::CreateBrowserInitiated(
                lens::MaybeStripParamsForShopping(url), disposition, transition,
                referrer);
  params.initiator_origin = source_render_frame_host->GetLastCommittedOrigin();
  params.initiator_frame_token = source_render_frame_host->GetFrameToken();
  params.initiator_process_id =
      source_render_frame_host->GetProcess()->GetID().GetUnsafeValue();

  // We can't open a new tab while the observer is running because it might
  // destroy this WebContents. Post as task instead.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&LensOverlaySidePanelCoordinator::OpenURLInBrowser,
                     weak_ptr_factory_.GetWeakPtr(), std::move(params)));
}

void LensOverlaySidePanelCoordinator::DidStartNavigation(
    content::NavigationHandle* navigation_handle) {
  SetSidePanelIsOffline(net::NetworkChangeNotifier::IsOffline());

  const GURL& nav_url = navigation_handle->GetURL();

  // We only care about the navigation if it is the results frame, is HTTPS,
  // renderer initiated and NOT a same document navigation.
  if (!IsIframesResultsNavigation(navigation_handle)) {
    return;
  }

  // Any navigation that the results iframe attempts to a different domain
  // will fail. Since the navigation throttle may not be able to intercept
  // certain navigations before they result in an error page, we should make
  // sure these error pages don't commit and instead open these URLs in a new
  // tab.
  if (!lens::IsValidSearchResultsUrl(nav_url) &&
      lens::GetSearchResultsUrlFromRedirectUrl(nav_url).is_empty()) {
    navigation_handle->SetSilentlyIgnoreErrors();

#if BUILDFLAG(ENABLE_PDF)
    content::WebContents* web_contents =
        lens_search_controller_->GetTabInterface()->GetContents();

    // If a PDFDocumentHelper is found attached to the current web contents,
    // that means that the PDF viewer is currently loaded in it.
    if (ShouldHandlePDFViewportChange(nav_url)) {
      auto* pdf_helper =
          pdf::PDFDocumentHelper::MaybeGetForWebContents(*web_contents);
      if (pdf_helper) {
        pdf_extension_util::DispatchShouldUpdateViewportEvent(
            web_contents->GetPrimaryMainFrame(), nav_url);
        return;
      }
    }
#endif  // BUILDFLAG(ENABLE_PDF)

    // If the contextual search box is enabled, cross-origin navigations could
    // be a citation that should be rendered as text highlights in the current
    // tab.
    if (MaybeHandleTextDirectives(navigation_handle)) {
      return;
    }

    // If the contextual media link is enabled, cross-origin navigations could
    // be a video that should be played in the current tab.
    if (MaybeHandleContextualMediaLink(nav_url)) {
      return;
    }

    // Preserve security-relevant initiator information from the original
    // navigation.
    content::OpenURLParams params =
        content::OpenURLParams::FromNavigationHandle(navigation_handle);
    params.frame_tree_node_id = content::FrameTreeNodeId();
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    lens_search_controller_->GetTabInterface()
        ->GetBrowserWindowInterface()
        ->OpenURL(params, /*navigation_handle_callback=*/{});
    return;
  }

  // If the search URL should be opened in a new tab, open it here.
  auto* const profile = lens_search_controller_->GetTabInterface()
                            ->GetBrowserWindowInterface()
                            ->GetProfile();
  if (ShouldOpenSearchURLInNewTab(nav_url,
                                  lens::IsAimAndCsbEligible(profile))) {
    // Preserve security-relevant initiator information from the original
    // navigation.
    content::OpenURLParams params =
        content::OpenURLParams::FromNavigationHandle(navigation_handle);
    params.url = lens::MaybeStripParamsForShopping(params.url);
    params.frame_tree_node_id = content::FrameTreeNodeId();
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    lens_search_controller_->GetTabInterface()
        ->GetBrowserWindowInterface()
        ->OpenURL(params, /*navigation_handle_callback=*/{});
    return;
  }

  // If the query has text directives, return early to allow the navigation
  // throttle to handle the request. Have to check `ShouldHandleTextDirectives`
  // separately in case the navigation happens to be a citation on a valid
  // search result that would typically be loaded in the side panel. In this
  // case, the navigation throttle will cancel the navigation and call
  // `MaybeHandleTextDirectives` directly.
  if (ShouldHandleTextDirectives(nav_url)) {
    return;
  }

  // If we expect to load this URL in the side panel, show the loading
  // page and any feature-specific request headers.
  navigation_handle->SetRequestHeader(kChromeSideSearchVersionHeaderName,
                                      kChromeSideSearchVersionHeaderValue);
  SetSidePanelNewTabUrl(GURL());

  // Notify the side panel that the results have moved to/from the AIM UI.
  const bool is_aim_query = IsAimQuery(nav_url);
  AimResultsChanged(is_aim_query);

  // If this is an AIM query, to be opened in the side panel, exit early to
  // prevent the ghost loader from being shown. AIM supports soft navigations to
  // handle custom animations, and showing the ghost loader would cover those.
  if (is_aim_query) {
    return;
  }
  SetSidePanelIsLoadingResults(true);
}

void LensOverlaySidePanelCoordinator::DOMContentLoaded(
    content::RenderFrameHost* render_frame_host) {
  // We only care about loads that happen one level down in the side panel.
  if (!render_frame_host->GetParent() ||
      render_frame_host->GetParent()->GetParent() ||
      !render_frame_host->GetLastCommittedURL().SchemeIsHTTPOrHTTPS()) {
    return;
  }

  SetSidePanelNewTabUrl(render_frame_host->GetLastCommittedURL());
  SetSidePanelIsLoadingResults(false);
}

web_modal::WebContentsModalDialogHost*
LensOverlaySidePanelCoordinator::GetWebContentsModalDialogHost(
    content::WebContents* web_contents) {
  return lens_search_controller_->GetTabInterface()
      ->GetBrowserWindowInterface()
      ->GetWebContentsModalDialogHostForWindow();
}

bool LensOverlaySidePanelCoordinator::ShouldHandleTextDirectives(
    const GURL& nav_url) {
  // Only handle text directives if the feature is enabled and the overlay is
  // not covering the current tab.
  if (!lens::features::HandleSidePanelTextDirectivesEnabled() ||
      GetLensOverlayController()->IsOverlayShowing()) {
    return false;
  }

  const GURL& page_url = lens_search_controller_->GetTabInterface()
                             ->GetContents()
                             ->GetLastCommittedURL();
  // Only handle text directives when the page URL and the URL being navigated
  // to have the same host and path, or if the URL being navigated to is result
  // search URL with a text fragment then it needs custom handling to open in a
  // new tab rather than in the side panel. This ignores the ref and query
  // attributes.
  if ((page_url.GetHost() != nav_url.GetHost() ||
       page_url.GetPath() != nav_url.GetPath()) &&
      !lens::IsValidSearchResultsUrl(nav_url)) {
    return false;
  }

  auto text_fragments =
      shared_highlighting::ExtractTextFragments(nav_url.GetRef());
  // If the url that is being navigated to does not have a text directive, then
  // it cannot be handled.
  return !text_fragments.empty();
}

bool LensOverlaySidePanelCoordinator::ShouldHandlePDFViewportChange(
    const GURL& nav_url) {
  // Only handle text directives if the feature is enabled and the overlay is
  // not covering the current tab.
  if (!lens::features::HandleSidePanelTextDirectivesEnabled() ||
      GetLensOverlayController()->IsOverlayShowing()) {
    return false;
  }

  const GURL& page_url = lens_search_controller_->GetTabInterface()
                             ->GetContents()
                             ->GetLastCommittedURL();
  // Handle the PDF hash change if the URL being navigated to is the same as the
  // URL loaded in the main tab. The URL being navigated to should also contain
  // a fragment with viewport parameters that will be parsed in the extension.
  return !nav_url.GetRef().empty() && page_url.GetHost() == nav_url.GetHost() &&
         page_url.GetPath() == nav_url.GetPath() &&
         page_url.GetQuery() == nav_url.GetQuery();
}

void LensOverlaySidePanelCoordinator::OnTextFinderLookupComplete(
    const content::OpenURLParams& params,
    const std::vector<std::pair<std::string, bool>>& lookup_results) {
  const GURL& nav_url = params.url;
  const GURL& page_url = lens_search_controller_->GetTabInterface()
                             ->GetContents()
                             ->GetLastCommittedURL();
  if (lookup_results.empty()) {
    if (lens::features::IsLensSearchNotFoundOnPageToastEnabled() &&
        URLsMatchWithoutTextFragment(page_url, nav_url)) {
      lens::RecordHandleTextDirectiveResult(
          lens::LensOverlayTextDirectiveResult::kNotFoundOnPage);
      ShowToast(l10n_util::GetStringUTF8(
          IDS_LENS_OVERLAY_TOAST_PAGE_CONTENT_NOT_FOUND_MESSAGE));
      return;
    }

    lens::RecordHandleTextDirectiveResult(
        lens::LensOverlayTextDirectiveResult::kOpenedInNewTab);
    lens_search_controller_->GetTabInterface()
        ->GetBrowserWindowInterface()
        ->OpenURL(params, /*navigation_handle_callback=*/{});
    return;
  }

  std::vector<std::string> text_directives;
  for (auto pair : lookup_results) {
    // If any of the text fragments are not found, then open in a new tab.
    if (!pair.second) {
      if (lens::features::IsLensSearchNotFoundOnPageToastEnabled() &&
          URLsMatchWithoutTextFragment(page_url, nav_url)) {
        lens::RecordHandleTextDirectiveResult(
            lens::LensOverlayTextDirectiveResult::kNotFoundOnPage);
        ShowToast(l10n_util::GetStringUTF8(
            IDS_LENS_OVERLAY_TOAST_PAGE_CONTENT_NOT_FOUND_MESSAGE));
        return;
      }

      lens::RecordHandleTextDirectiveResult(
          lens::LensOverlayTextDirectiveResult::kOpenedInNewTab);
      lens_search_controller_->GetTabInterface()
          ->GetBrowserWindowInterface()
          ->OpenURL(params, /*navigation_handle_callback=*/{});
      return;
    }
    text_directives.push_back(pair.first);
  }

  // Delete any existing `TextHighlighterManager` on the page. Without this, any
  // text highlights after the first to be rendered on the page will not render.
  auto& page = lens_search_controller_->GetTabInterface()
                   ->GetContents()
                   ->GetPrimaryPage();
  if (companion::TextHighlighterManager::GetForPage(page)) {
    companion::TextHighlighterManager::DeleteForPage(page);
  }

  // If every text fragment was found, then create a text highlighter manager to
  // render the text highlights. Focus the main tab first.
  lens::RecordHandleTextDirectiveResult(
      lens::LensOverlayTextDirectiveResult::kFoundOnPage);
  lens_search_controller_->GetTabInterface()->GetContents()->Focus();
  companion::TextHighlighterManager* text_highlighter_manager =
      companion::TextHighlighterManager::GetOrCreateForPage(page);
  text_highlighter_manager->CreateTextHighlightersAndRemoveExisting(
      text_directives);
}

void LensOverlaySidePanelCoordinator::OpenURLInBrowser(
    const content::OpenURLParams& params) {
  lens_search_controller_->GetTabInterface()
      ->GetBrowserWindowInterface()
      ->OpenURL(params, /*navigation_handle_callback=*/{});
}

void LensOverlaySidePanelCoordinator::ShowToast(std::string message) {}

}  // namespace lens
