// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/payments/content/web_payments_observer.h"

#include "base/feature_list.h"
#include "base/memory/scoped_refptr.h"
#include "components/payments/core/features.h"
#include "components/payments/core/merchant_page_classifier.h"
#include "components/payments/core/web_payments_telemetry.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "net/http/http_response_headers.h"
#include "services/network/public/cpp/data_element.h"
#include "services/network/public/cpp/resource_request_body.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace payments {

namespace {

int GetHttpStatusCode(content::NavigationHandle* navigation_handle) {
  const net::HttpResponseHeaders* response_headers =
      navigation_handle->GetResponseHeaders();
  if (!response_headers && navigation_handle->IsSameDocument()) {
    // Same-document navigations have no network response, so inspect the
    // document's original response headers to keep 4xx/5xx pages excluded.
    const network::mojom::URLResponseHead* last_response_head =
        navigation_handle->GetRenderFrameHost()->GetLastResponseHead();
    response_headers =
        last_response_head ? last_response_head->headers.get() : nullptr;
  }
  return response_headers ? response_headers->response_code() : 0;
}

}  // namespace

WebPaymentsObserver::WebPaymentsObserver(content::WebContents* web_contents)
    : content::WebContentsObserver(web_contents),
      merchant_page_tracker_(web_contents->GetBrowserContext()) {}

WebPaymentsObserver::~WebPaymentsObserver() = default;

void WebPaymentsObserver::DidStartNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle) {
    return;
  }

  if (base::FeatureList::IsEnabled(features::kThreeDSecureTelemetry)) {
    RecordThreeDSecureTelemetry(navigation_handle);
  }
}

void WebPaymentsObserver::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      !navigation_handle->HasCommitted() ||
      web_contents()->GetBrowserContext()->IsOffTheRecord()) {
    return;
  }

  if (navigation_handle->IsSameDocument() &&
      navigation_handle->GetURL() ==
          navigation_handle->GetPreviousPrimaryMainFrameURL()) {
    return;
  }

  merchant_page_tracker_.OnNavigationCommitted({
      .is_http_or_https = navigation_handle->GetURL().SchemeIsHTTPOrHTTPS(),
      .is_history = navigation_handle->IsHistory(),
      .is_reload =
          navigation_handle->GetReloadType() != content::ReloadType::NONE,
      .is_error_page = navigation_handle->IsErrorPage(),
      .http_status_code = GetHttpStatusCode(navigation_handle),
      .is_origin_opaque = navigation_handle->GetRenderFrameHost()
                              ->GetLastCommittedOrigin()
                              .opaque(),
  });
}

void WebPaymentsObserver::TitleWasSet(content::NavigationEntry* entry) {
  // A page is only classified when its title is set, so a page whose title
  // never changes after the navigation commits is not classified.
  // TODO(crbug.com/574458447): Record how often that happens.
  if (entry != web_contents()->GetController().GetLastCommittedEntry()) {
    return;
  }

  merchant_page_tracker_.OnTitleUpdated(entry->GetURL(), entry->GetTitle());
}

void WebPaymentsObserver::RecordThreeDSecureTelemetry(
    content::NavigationHandle* navigation_handle) {
  // Filter for only HTTP POST requests from form submissions.
  if (!navigation_handle->IsPost() || !navigation_handle->IsFormSubmission()) {
    return;
  }

  scoped_refptr<const network::ResourceRequestBody> post_data =
      navigation_handle->GetPostData();
  if (!post_data || !post_data->elements()) {
    return;
  }

  for (const network::DataElement& element : *post_data->elements()) {
    if (const auto* bytes_element =
            element.TryAs<network::DataElementBytes>()) {
      RecordThreeDSecureTelemetryFromFormData(
          bytes_element->AsStringView(),
          navigation_handle->GetNextPageUkmSourceId());
    }
  }
}

}  // namespace payments
