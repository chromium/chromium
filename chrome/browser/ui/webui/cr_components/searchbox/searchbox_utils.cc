// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_utils.h"

#include <utility>

#include "base/containers/circular_deque.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_user_data.h"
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

namespace {

// Owns queued `OpenUrlAsync()` requests for a `WebContents` so their `params`
// and `navigation_handle_callback`s are destroyed with the `WebContents` rather
// than outliving it (and its `BrowserContext`/`Profile`) in the task queue.
class PendingNavigations
    : public content::WebContentsUserData<PendingNavigations> {
 public:
  explicit PendingNavigations(content::WebContents* web_contents)
      : content::WebContentsUserData<PendingNavigations>(*web_contents) {}
  ~PendingNavigations() override = default;

  void Enqueue(const content::OpenURLParams& params,
               base::OnceCallback<void(content::NavigationHandle&)>
                   navigation_handle_callback) {
    pending_.push_back({params, std::move(navigation_handle_callback)});
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&PendingNavigations::RunNext,
                                  weak_ptr_factory_.GetWeakPtr()));
  }

  WEB_CONTENTS_USER_DATA_KEY_DECL();

 private:
  struct Request {
    content::OpenURLParams params;
    base::OnceCallback<void(content::NavigationHandle&)> callback;
  };

  void RunNext() {
    if (pending_.empty()) {
      return;
    }
    content::WebContents& web_contents = GetWebContents();
    if (web_contents.IsBeingDestroyed()) {
      web_contents.RemoveUserData(UserDataKey());
      return;
    }
    Request request = std::move(pending_.front());
    pending_.pop_front();
    if (pending_.empty()) {
      web_contents.RemoveUserData(UserDataKey());
    }
    // `this` may have been destroyed above, and `OpenURL()` may synchronously
    // destroy `web_contents` (and any remaining `this`), so do not access
    // `this` past this point.
    web_contents.OpenURL(request.params, std::move(request.callback));
  }

  base::circular_deque<Request> pending_;
  base::WeakPtrFactory<PendingNavigations> weak_ptr_factory_{this};
};

WEB_CONTENTS_USER_DATA_KEY_IMPL(PendingNavigations);

}  // namespace

void OpenUrlAsync(content::WebContents* web_contents,
                  const content::OpenURLParams& params,
                  base::OnceCallback<void(content::NavigationHandle&)>
                      navigation_handle_callback) {
  if (!web_contents || web_contents->IsBeingDestroyed()) {
    return;
  }
  PendingNavigations::GetOrCreateForWebContents(web_contents)
      ->Enqueue(params, std::move(navigation_handle_callback));
}
