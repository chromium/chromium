// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/browser/navigation_controller.h"

#include "base/memory/ref_counted_memory.h"
#include "build/build_config.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "services/network/public/cpp/resource_request_body.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "third_party/blink/public/mojom/navigation/was_activated_option.mojom.h"

namespace content {

NavigationController::LoadURLParams::LoadURLParams(const GURL& url)
    : url(url) {}

NavigationController::LoadURLParams::LoadURLParams(
    NavigationController::LoadURLParams&&) = default;

NavigationController::LoadURLParams::LoadURLParams(const OpenURLParams& input)
    : url(input.url),
      initiator_frame_token(input.initiator_frame_token),
      // TODO(crbug.com/379869738): Remove FromUnsafeValue.
      initiator_process_id(
          ChildProcessId::FromUnsafeValue(input.initiator_process_id)),
      initiator_origin(input.initiator_origin),
      initiator_base_url(input.initiator_base_url),
      initiator_navigation_state(input.initiator_navigation_state),
      should_ignore_initiator_policies_for_inheritance(
          input.should_ignore_initiator_policies_for_inheritance),
      source_site_instance(input.source_site_instance),
      load_type(input.post_data ? LOAD_TYPE_HTTP_POST : LOAD_TYPE_DEFAULT),
      transition_type(input.transition),
      frame_tree_node_id(input.frame_tree_node_id),
      referrer(input.referrer),
      redirect_chain(input.redirect_chain),
      extra_headers(input.extra_headers),
      is_renderer_initiated(input.is_renderer_initiated),
      post_data(input.post_data),
      should_replace_current_entry(input.should_replace_current_entry),
      has_user_gesture(input.user_gesture),
      started_from_context_menu(input.started_from_context_menu),
      blob_url_loader_factory(input.blob_url_loader_factory),
      navigation_ui_data(input.navigation_ui_data.Clone()),
      href_translate(input.href_translate),
      reload_type(input.reload_type),
      is_pdf(input.is_pdf),
      has_rel_opener(input.has_rel_opener),
      internal_scroll_to_text_fragment(input.internal_scroll_to_text_fragment) {
#if DCHECK_IS_ON()
  DCHECK(input.Valid());
#endif
  // A non-null |source_site_instance| is important for picking the right
  // renderer process for hosting about:blank and/or data: URLs (their origin's
  // precursor is based on |initiator_origin|).
  if (url.IsAboutBlank() || url.SchemeIs(url::kDataScheme)) {
    DCHECK_EQ(initiator_origin.has_value(),
              static_cast<bool>(source_site_instance));
  }

  // Implementation notes:
  //   The following LoadURLParams don't have an equivalent in OpenURLParams:
  //     base_url_for_data_url
  //     virtual_url_for_special_cases
  //     data_url_as_string
  //
  //     can_load_local_resources
  //     frame_name
  //     from_download_cross_origin_redirect
  //     input_start
  //     override_user_agent
  //     should_clear_history_list
  //     was_activated
  //     is_prerendering
  //
  //   The following OpenURLParams don't have an equivalent in LoadURLParams:
  //     disposition
  //     is_service_worker_open_window
  //     source_render_frame_id
  //     source_render_process_id
  //     triggering_event_info
}

NavigationController::LoadURLParams::~LoadURLParams() = default;

NavigationController::LoadURLParams&
NavigationController::LoadURLParams::operator=(
    NavigationController::LoadURLParams&&) = default;

base::WeakPtr<NavigationHandle> NavigationController::LoadURLWithParams(
    const LoadURLParams& params) {
  // Callers of this overload cannot act on the reason a navigation failed to
  // start, so collapse every error to a null handle.
  return LoadURLWithParamsForResult(params).value_or(nullptr);
}

}  // namespace content
