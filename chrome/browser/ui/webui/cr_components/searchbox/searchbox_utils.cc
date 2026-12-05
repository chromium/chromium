// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_utils.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/web_contents.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "third_party/omnibox_proto/chrome_aim_entry_point.pb.h"

using OEP = ::metrics::OmniboxEventProto;

omnibox::ChromeAimEntryPoint GetAimEntryPoint(
    metrics::OmniboxEventProto::PageClassification page_class,
    const contextual_search::ContextualSearchSessionHandle* session_handle) {
  if (session_handle &&
      session_handle->invocation_source() ==
          lens::LensOverlayInvocationSource::kOmniboxPageAction) {
    return omnibox::DESKTOP_CHROME_COBROWSE_OMNIBOX_TAB_SEARCH;
  }
  switch (page_class) {
    // Omnibox Entry Points.
    case OEP::NTP_OMNIBOX_COMPOSEBOX:
      return omnibox::DESKTOP_CHROME_NTP_OMNIBOX_COMPOSEBOX_ENTRY_POINT;
    case OEP::SRP_OMNIBOX_COMPOSEBOX:
      return omnibox::DESKTOP_CHROME_SRP_OMNIBOX_COMPOSEBOX_ENTRY_POINT;
    case OEP::OTHER_OMNIBOX_COMPOSEBOX:
      return omnibox::DESKTOP_CHROME_OTHER_OMNIBOX_COMPOSEBOX_ENTRY_POINT;
    // Realbox Entry Point.
    case OEP::NTP_REALBOX:
    case OEP::NTP_COMPOSEBOX:
      return omnibox::DESKTOP_CHROME_NTP_REALBOX_ENTRY_POINT;
    // Lens Entry Point.
    case OEP::CONTEXTUAL_SEARCHBOX:
      return omnibox::DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT;
    // Co-browsing Entry Point.
    case OEP::CO_BROWSING_COMPOSEBOX:
      return omnibox::DESKTOP_CHROME_CO_BROWSING_COMPOSEBOX_ENTRY_POINT;
    // Omnibox Everywhere Entry Points.
    case OEP::OMNIBOX_EVERYWHERE:
      return omnibox::DESKTOP_CHROME_OMNIBOX_EVERYWHERE;
    case OEP::COMPOSEBOX_EVERYWHERE:
      return omnibox::DESKTOP_CHROME_COMPOSEBOX_EVERYWHERE;
    default:
      return omnibox::UNKNOWN_AIM_ENTRY_POINT;
  }
}

void OpenUrlAsync(content::WebContents* web_contents,
                  const content::OpenURLParams& params,
                  base::OnceCallback<void(content::NavigationHandle&)>
                      navigation_handle_callback) {
  if (!web_contents) {
    return;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(
                     [](base::WeakPtr<content::WebContents> web_contents,
                        const content::OpenURLParams& params,
                        base::OnceCallback<void(content::NavigationHandle&)>
                            navigation_handle_callback) {
                       if (web_contents) {
                         web_contents->OpenURL(
                             params, std::move(navigation_handle_callback));
                       }
                     },
                     web_contents->GetWeakPtr(), params,
                     std::move(navigation_handle_callback)));
}
