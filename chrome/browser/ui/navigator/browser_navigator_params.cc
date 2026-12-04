// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/navigator/browser_navigator_params.h"

#include <utility>

#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/renderer_host/chrome_navigation_ui_data.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"

using content::GlobalRequestID;
using content::NavigationController;
using content::WebContents;

#if BUILDFLAG(IS_ANDROID)
NavigateParams::NavigateParams(std::unique_ptr<WebContents> contents_to_insert)
    : contents_to_insert(std::move(contents_to_insert)) {}
#endif

NavigateParams::NavigateParams(BrowserWindowInterface* a_browser,
                               const GURL& a_url,
                               ui::PageTransition a_transition)
    : url(a_url), transition(a_transition), browser(a_browser) {}

NavigateParams::NavigateParams(BrowserWindowInterface* a_browser,
                               std::unique_ptr<WebContents> contents_to_insert)
    : contents_to_insert(std::move(contents_to_insert)), browser(a_browser) {}

NavigateParams::NavigateParams(Profile* a_profile,
                               const GURL& a_url,
                               ui::PageTransition a_transition)
    : url(a_url),
      disposition(ui::mojom::WindowOpenDisposition::kNewForegroundTab),
      transition(a_transition),
      window_action(WindowAction::kShowWindow),
      initiating_profile(a_profile) {}

NavigateParams::NavigateParams(NavigateParams&&) = default;

NavigateParams::~NavigateParams() = default;

void NavigateParams::FillNavigateParamsFromOpenURLParams(
    const content::OpenURLParams& params) {
#if DCHECK_IS_ON()
  CHECK(params.Valid(), base::NotFatalUntil::M162);
#endif

  this->initiator_frame_token = params.initiator_frame_token;
  this->initiator_process_id = params.initiator_process_id;
  this->initiator_origin = params.initiator_origin;
  this->initiator_navigation_state = params.initiator_navigation_state;
  this->referrer = params.referrer;
  this->reload_type = params.reload_type;
  this->source_site_instance = params.source_site_instance;
  if (params.source_site_instance) {
    this->initiating_profile =
        static_cast<Profile*>(params.source_site_instance->GetBrowserContext());
  }
  this->source_contents = content::WebContents::FromRenderFrameHost(
      content::RenderFrameHost::FromID(params.source_render_process_id,
                                       params.source_render_frame_id));
  this->frame_tree_node_id = params.frame_tree_node_id;
  this->redirect_chain = params.redirect_chain;
  this->extra_headers = params.extra_headers;
  this->disposition = params.disposition;
  this->trusted_source = false;
  this->is_renderer_initiated = params.is_renderer_initiated;
  this->should_replace_current_entry = params.should_replace_current_entry;
  this->post_data = params.post_data;
  this->started_from_context_menu = params.started_from_context_menu;
  this->is_service_worker_open_window = params.is_service_worker_open_window;
  this->user_gesture = params.user_gesture;
  this->original_user_gesture = params.user_gesture;
  this->blob_url_loader_factory = params.blob_url_loader_factory;
  this->href_translate = params.href_translate;
  this->internal_scroll_to_text_fragment =
      params.internal_scroll_to_text_fragment;
  this->started_by_ad = params.started_by_ad;
  this->navigation_ui_data =
      params.navigation_ui_data
          ? ChromeNavigationUIData::CloneUnboundOrNew(
                static_cast<const ChromeNavigationUIData*>(
                    params.navigation_ui_data.get()))
          : nullptr;

  // Implementation notes:
  //   The following NavigateParams don't have an equivalent in OpenURLParams:
  //     browser
  //     contents_to_insert
  //     opened_by_another_window
  //     extension_app_id
  //     frame_name
  //     group
  //     input_start
  //     navigated_or_inserted_contents
  //     opener
  //     path_behavior
  //     switch_to_singleton_tab
  //     tabstrip_add_types
  //     tabstrip_index
  //     was_activated
  //     window_action
  //     window_bounds
  //
  //   The following OpenURLParams don't have an equivalent in NavigateParams:
  //     triggering_event_info
}

bool NavigateParams::TargetsPrimaryMainFrameOf(
    content::WebContents& target_contents) const {
  content::RenderFrameHost* primary_main_frame =
      target_contents.GetPrimaryMainFrame();
  if (!frame_tree_node_id.is_null()) {
    return frame_tree_node_id == primary_main_frame->GetFrameTreeNodeId();
  }

  if (frame_name.empty() || primary_main_frame->GetFrameName() == frame_name) {
    return true;
  }

  // Mirror `NavigationControllerImpl::GetTargetFrameTreeNodeForNavigation()`
  // and `FrameTree::FindByName()`: search the primary `FrameTree` (skipping
  // inner frame trees such as fenced frames and guest views). If a subframe
  // matches `frame_name`, this navigates that subframe; if no frame matches,
  // `//content` falls back to the primary main frame.
  bool targets_subframe = false;
  primary_main_frame->ForEachRenderFrameHostWithAction(
      [&](content::RenderFrameHost* rfh) {
        if (rfh == primary_main_frame) {
          return content::RenderFrameHost::FrameIterationAction::kContinue;
        }
        if (rfh->GetMainFrame() != primary_main_frame) {
          return content::RenderFrameHost::FrameIterationAction::kSkipChildren;
        }
        if (rfh->GetFrameName() == frame_name) {
          targets_subframe = true;
          return content::RenderFrameHost::FrameIterationAction::kStop;
        }
        return content::RenderFrameHost::FrameIterationAction::kContinue;
      });
  return !targets_subframe;
}
