// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/navigator/browser_navigator_params_utils.h"

#include <algorithm>
#include <memory>
#include <utility>

#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/renderer_host/chrome_navigation_ui_data.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "components/captive_portal/core/buildflags.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/search_engines/template_url_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_url_handler.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/url_constants.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"

#if BUILDFLAG(ENABLE_CAPTIVE_PORTAL_DETECTION)
#include "components/captive_portal/content/captive_portal_tab_helper.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/android/tab_android.h"
#endif

content::NavigationController::LoadURLParams LoadURLParamsFromNavigateParams(
    NavigateParams* params) {
  content::NavigationController::LoadURLParams load_url_params(params->url);
  load_url_params.initiator_frame_token = params->initiator_frame_token;
  // TODO(crbug.com/379869738): Remove FromUnsafeValue.
  load_url_params.initiator_process_id =
      content::ChildProcessId::FromUnsafeValue(params->initiator_process_id);
  load_url_params.initiator_origin = params->initiator_origin;
  load_url_params.initiator_base_url = params->initiator_base_url;
  load_url_params.initiator_navigation_state =
      params->initiator_navigation_state;
  load_url_params.source_site_instance = params->source_site_instance;
  load_url_params.referrer = params->referrer;
  load_url_params.frame_name = params->frame_name;
  load_url_params.frame_tree_node_id = params->frame_tree_node_id;
  load_url_params.redirect_chain = params->redirect_chain;
  load_url_params.transition_type = params->transition;
  load_url_params.extra_headers = params->extra_headers;
  load_url_params.remove_extra_headers_on_cross_origin_redirect =
      params->remove_extra_headers_on_cross_origin_redirect;
  load_url_params.should_replace_current_entry =
      params->should_replace_current_entry;
  load_url_params.is_renderer_initiated = params->is_renderer_initiated;
  load_url_params.started_from_context_menu = params->started_from_context_menu;
  load_url_params.has_user_gesture = params->user_gesture;
  load_url_params.blob_url_loader_factory = params->blob_url_loader_factory;
  load_url_params.input_start = params->input_start;
  load_url_params.was_activated = params->was_activated;
  load_url_params.href_translate = params->href_translate;
  load_url_params.reload_type = params->reload_type;
  load_url_params.internal_scroll_to_text_fragment =
      params->internal_scroll_to_text_fragment;
  load_url_params.started_by_ad = params->started_by_ad;

  if (params->post_data) {
    load_url_params.load_type =
        content::NavigationController::LOAD_TYPE_HTTP_POST;
    load_url_params.post_data = params->post_data;
  }
  return load_url_params;
}

namespace {

// Constructs the upfront `ChromeNavigationUIData` for a main-frame navigation,
// starting from a copy of the unbound `params.navigation_ui_data` (if any)
// and overlaying the legacy standalone `NavigateParams` flags with OR-only
// semantics.
//
// TODO(https://crbug.com/517725655): Migrate callers of
// `is_using_https_as_default_scheme`, `url_typed_with_http_scheme`, and
// `navigation_initiated_from_sync` onto `NavigateParams::navigation_ui_data`
// and remove the duplicate standalone fields from `NavigateParams`.
std::unique_ptr<ChromeNavigationUIData> CreateMainFrameNavigationUIData(
    const NavigateParams& params) {
  auto navigation_ui_data = ChromeNavigationUIData::CloneUnboundOrNew(
      params.navigation_ui_data.get());
  if (params.is_using_https_as_default_scheme) {
    navigation_ui_data->set_is_using_https_as_default_scheme(true);
  }

  const bool force_no_https_upgrade =
      params.url_typed_with_http_scheme ||
      params.captive_portal_window_type !=
          captive_portal::CaptivePortalWindowType::kNone;
  if (force_no_https_upgrade) {
    navigation_ui_data->set_force_no_https_upgrade(true);
  }

#if !BUILDFLAG(IS_ANDROID)
  // This field is not available on Android.
  if (params.navigation_initiated_from_sync) {
    navigation_ui_data->set_navigation_initiated_from_sync(true);
  }
#endif

  return navigation_ui_data;
}

}  // namespace

content::NavigationController::LoadURLParams LoadURLParamsFromNavigateParams(
    content::WebContents* target_contents,
    NavigateParams* params) {
  auto load_url_params = LoadURLParamsFromNavigateParams(params);
  if (target_contents) {
    // `frame_tree_node_id` designates the frame to navigate in
    // `target_contents`: null denotes the primary main frame, and a non-null ID
    // denotes a specific frame, which can itself be the primary main frame
    // (e.g. `OpenURLParams::FromNavigationHandle()` copies the ID of the source
    // navigation). Both forms target the primary main frame.
    //
    // TODO(https://crbug.com/517725655): Move this check into a
    // `NavigateParams` method (e.g. `TargetsPrimaryMainFrameOf(const
    // content::WebContents&)`) so that the frame-targeting rule lives next to
    // `frame_tree_node_id`, and decide whether it should also account for
    // `frame_name`.
    const bool is_main_frame =
        params->frame_tree_node_id.is_null() ||
        params->frame_tree_node_id ==
            target_contents->GetPrimaryMainFrame()->GetFrameTreeNodeId();
    if (is_main_frame) {
      load_url_params.navigation_ui_data =
          CreateMainFrameNavigationUIData(*params);
    }

#if BUILDFLAG(IS_ANDROID)
    if (params->frame_tree_node_id.is_null()) {
      TabAndroid* tab_android = TabAndroid::FromWebContents(target_contents);
      if (tab_android) {
        load_url_params.override_user_agent =
            tab_android->CalculateUserAgentOverrideOption(params->url);
      }
    }
#endif
  }

  return load_url_params;
}

namespace {

// Returns true if two URLs are equal after taking |replacements| into account.
bool CompareURLsWithReplacements(const GURL& url,
                                 const GURL& other,
                                 const GURL::Replacements& replacements,
                                 TemplateURLService* template_url_service) {
  GURL url_replaced = url.ReplaceComponents(replacements);
  GURL other_replaced = other.ReplaceComponents(replacements);
  AutocompleteInput input;
  return AutocompleteMatch::GURLToStrippedGURL(
             url_replaced, input, template_url_service, std::u16string(),
             /*keep_search_intent_params=*/false) ==
         AutocompleteMatch::GURLToStrippedGURL(
             other_replaced, input, template_url_service, std::u16string(),
             /*keep_search_intent_params=*/false);
}

}  // namespace

int GetIndexOfExistingTabMatchingURL(BrowserWindowInterface* browser,
                                     const NavigateParams& params) {
  if (params.disposition != ui::mojom::WindowOpenDisposition::kSingletonTab &&
      params.disposition != ui::mojom::WindowOpenDisposition::kSwitchToTab) {
    return -1;
  }

  // In case the URL was rewritten by the BrowserURLHandler we need to ensure
  // that we do not open another URL that will get redirected to the rewritten
  // URL.
  const bool target_is_view_source =
      params.url.SchemeIs(content::kViewSourceScheme);
  GURL rewritten_url(params.url);
  content::BrowserURLHandler::GetInstance()->RewriteURLIfNecessary(
      &rewritten_url, browser->GetProfile());

  TemplateURLService* turl_service =
      TemplateURLServiceFactory::GetForProfile(browser->GetProfile());

  TabListInterface* tab_list = TabListInterface::From(browser);
  if (!tab_list) {
    return -1;
  }

  // If there are several matches: prefer the active tab by starting there.
  int start_index = std::max(0, tab_list->GetActiveIndex());
  int tab_count = tab_list->GetTabCount();
  for (int i = 0; i < tab_count; ++i) {
    int tab_index = (start_index + i) % tab_count;
    tabs::TabInterface* tab_interface = tab_list->GetTab(tab_index);
    if (!tab_interface) {
      continue;
    }

    content::WebContents* tab = tab_interface->GetContents();
    if (!tab) {
      continue;
    }

    GURL tab_url = tab->GetVisibleURL();

    // RewriteURLIfNecessary removes the "view-source:" scheme which could lead
    // to incorrect matching, so ensure that the target and the candidate are
    // either both view-source:, or neither is.
    if (tab_url.SchemeIs(content::kViewSourceScheme) != target_is_view_source) {
      continue;
    }

    GURL rewritten_tab_url = tab_url;
    content::BrowserURLHandler::GetInstance()->RewriteURLIfNecessary(
        &rewritten_tab_url, browser->GetProfile());

    GURL::Replacements replacements;
    replacements.ClearRef();
    if (params.path_behavior == NavigateParams::IGNORE_AND_NAVIGATE) {
      replacements.ClearPath();
      replacements.ClearQuery();
    }

    if (CompareURLsWithReplacements(tab_url, params.url, replacements,
                                    turl_service) ||
        CompareURLsWithReplacements(rewritten_tab_url, rewritten_url,
                                    replacements, turl_service)) {
      return tab_index;
    }
  }

  return -1;
}

std::pair<BrowserWindowInterface*, int> GetIndexAndBrowserOfMatchingTab(
    Profile* profile,
    const NavigateParams& params) {
  BrowserWindowInterface* browser_of_existing_tab = nullptr;
  int idx = -1;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&](BrowserWindowInterface* browser) {
        // When tab switching, only look at same profile and anonymity level.
        if (profile == browser->GetProfile() && !browser->IsDeleteScheduled()) {
          int index = GetIndexOfExistingTabMatchingURL(browser, params);
          if (index >= 0) {
            browser_of_existing_tab = browser;
            idx = index;
            return false;  // stop iterating
          }
        }
        return true;  // continue iterating
      });
  return {browser_of_existing_tab, idx};
}
