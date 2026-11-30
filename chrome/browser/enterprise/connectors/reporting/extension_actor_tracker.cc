// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/reporting/extension_actor_tracker.h"

#include <algorithm>
#include <utility>

#include "base/feature_list.h"
#include "base/hash/hash.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "chrome/browser/enterprise/connectors/connectors_service.h"
#include "chrome/browser/enterprise/connectors/reporting/download_extension_actor_data.h"
#include "chrome/browser/enterprise/connectors/reporting/extension_actor_attribution_metrics.h"
#include "chrome/browser/extensions/api/tabs/tabs_api.h"
#include "components/download/public/common/download_item.h"
#include "components/download/public/common/download_source.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/enterprise/connectors/core/reporting_constants.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/download_item_utils.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/api/scripting/scripting_api.h"
#include "extensions/common/constants.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace enterprise_connectors {

namespace {

// Returns true if `extension_id` is the built-in PDF Viewer. It navigates the
// links a user clicks in a PDF with `chrome.tabs.update()` and
// `chrome.tabs.create()`, so the user is the actor, not the PDF Viewer.
// TODO(crbug.com/570065942): Other extensions that navigate for the user (e.g.
// other built-in extensions, third-party document viewers) are still recorded
// as the actor. Track these false positives and exclude them if needed.
bool IsPdfViewer(std::string_view extension_id) {
  return extension_id == extension_misc::kPdfExtensionId;
}

// Returns true if `origin` is the origin of an extension that can be the actor.
bool IsActorExtensionOrigin(const url::Origin& origin) {
  return origin.scheme() == extensions::kExtensionScheme &&
         !IsPdfViewer(origin.host());
}

// Returns true if `transition` is a reload or a back/forward navigation.
bool IsReloadOrHistoryTransition(ui::PageTransition transition) {
  return ui::PageTransitionCoreTypeIs(transition, ui::PAGE_TRANSITION_RELOAD) ||
         (transition & ui::PAGE_TRANSITION_FORWARD_BACK);
}

// Returns true if `command` navigates to an existing session history entry.
bool IsHistoryNavigation(std::string_view command) {
  return command == extensions::TabsGoBackFunction::static_function_name() ||
         command == extensions::TabsGoForwardFunction::static_function_name() ||
         command == "Page.navigateToHistoryEntry";
}

// Returns true if `command` starts a top-level tab navigation that doesn't have
// the extension as its initiator. CDP commands are defined in
// `third_party/blink/public/devtools_protocol/domains/Page.pdl`.
bool IsNavigation(std::string_view command) {
  return command == extensions::TabsCreateFunction::static_function_name() ||
         command == extensions::TabsReloadFunction::static_function_name() ||
         command == "Page.reload" || IsHistoryNavigation(command);
}

// Returns true if `command` can actuate a tab and should be tracked. CDP
// commands and domains are defined in `v8/include/js_protocol.pdl` and
// `third_party/blink/public/devtools_protocol/domains/`.
bool IsTracked(std::string_view command) {
  return IsNavigation(command) ||
         command == extensions::TabsUpdateFunction::static_function_name() ||
         command == extensions::ScriptingExecuteScriptFunction::
                        static_function_name() ||
         command == "Page.navigate" || command == "Runtime.evaluate" ||
         command == "Runtime.callFunctionOn" || command.starts_with("Input.") ||
         command == "DOM.focus" || command.starts_with("DOM.set");
}

}  // namespace

// A download that started on this tab while an extension was acting on it, and
// that has no `DownloadItem` yet.
struct ExtensionActorTracker::PendingDownload {
  // Hash of the requested URL. URLs can be large (e.g. `data:` URLs), so the
  // URL itself is not kept.
  size_t url_hash;
  // Whether the download was renderer-initiated when it was checked. If not,
  // it was a navigation.
  bool content_initiated;
  extensions::ExtensionId actor_id;
};

// static
bool ExtensionActorTracker::IsEnabled(
    content::BrowserContext* browser_context) {
  if (!browser_context ||
      !base::FeatureList::IsEnabled(kEnterpriseExtensionActorAttribution)) {
    return false;
  }
  auto* service =
      ConnectorsServiceFactory::GetForBrowserContext(browser_context);
  return service &&
         (service->GetReportingSettings().has_value() ||
          service->GetAppliedRealTimeUrlCheck() != REAL_TIME_CHECK_DISABLED);
}

ExtensionActorTracker::ExtensionActorTracker(content::WebContents* web_contents)
    : content::WebContentsObserver(web_contents),
      content::WebContentsUserData<ExtensionActorTracker>(*web_contents) {}

ExtensionActorTracker::~ExtensionActorTracker() = default;

// static
void ExtensionActorTracker::SetActiveActorInternal(
    content::WebContents* web_contents,
    const extensions::ExtensionId& extension_id,
    bool is_initial_navigation) {
  if (!web_contents || extension_id.empty() ||
      !IsEnabled(web_contents->GetBrowserContext())) {
    return;
  }
  auto* tracker = GetOrCreateForWebContents(web_contents);
  tracker->active_actor_id_ = extension_id;
  tracker->is_initial_navigation_ |= is_initial_navigation;
}

// static
void ExtensionActorTracker::SetActiveActor(
    content::WebContents* web_contents,
    const extensions::ExtensionId& extension_id,
    std::string_view command) {
  if (!web_contents || !IsTracked(command) || IsPdfViewer(extension_id)) {
    return;
  }
  // Skip about:blank, which `tabs.create` commits first, except for history.
  bool is_initial_navigation =
      IsNavigation(command) && (IsHistoryNavigation(command) ||
                                !web_contents->GetVisibleURL().IsAboutBlank());
  SetActiveActorInternal(web_contents, extension_id, is_initial_navigation);
}

// static
void ExtensionActorTracker::ClearActiveActor(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return;
  }
  if (auto* tracker = FromWebContents(web_contents)) {
    tracker->ResetActiveActor(ExtensionActorClearReason::kExplicit);
  }
}

// static
std::optional<extensions::ExtensionId> ExtensionActorTracker::GetActiveActor(
    content::WebContents* web_contents) {
  if (!web_contents || !IsEnabled(web_contents->GetBrowserContext())) {
    return std::nullopt;
  }
  auto* tracker = FromWebContents(web_contents);
  return tracker ? tracker->active_actor_id_ : std::nullopt;
}

// static
void ExtensionActorTracker::RecordPendingDownload(
    content::WebContents* web_contents,
    const GURL& url,
    bool content_initiated,
    bool from_download_cross_origin_redirect) {
  // Without a tracker, no extension has acted on the tab.
  auto* tracker = web_contents ? FromWebContents(web_contents) : nullptr;
  if (!tracker) {
    return;
  }

  // An earlier download of `url` may have left an entry behind. Remove it, so
  // that it is not used for this download. If that download is still pending,
  // it loses its actor: the first `DownloadItem` created for `url` gets the
  // actor saved below. The second check of a download keeps what its first
  // check saved: the redirect can lead back to the URL that the download
  // started with.
  const size_t url_hash = base::FastHash(url.spec());
  std::erase_if(tracker->pending_downloads_,
                [url_hash, from_download_cross_origin_redirect](
                    const PendingDownload& pending) {
                  return pending.url_hash == url_hash &&
                         !(from_download_cross_origin_redirect &&
                           pending.content_initiated);
                });

  // A renderer-initiated download that redirected cross-origin restarts as a
  // navigation and is checked again. Its actor was saved by the first check.
  if (from_download_cross_origin_redirect) {
    return;
  }

  std::optional<extensions::ExtensionId> actor_id =
      GetActiveActor(web_contents);
  if (!actor_id.has_value()) {
    return;
  }
  if (tracker->pending_downloads_.size() >= kMaxPendingDownloads) {
    tracker->pending_downloads_.erase(tracker->pending_downloads_.begin());
  }
  tracker->pending_downloads_.push_back(
      {url_hash, content_initiated, std::move(*actor_id)});
}

// static
void ExtensionActorTracker::TagDownload(download::DownloadItem* download) {
  if (!download) {
    return;
  }
  const download::DownloadSource source = download->GetDownloadSource();
  if (source != download::DownloadSource::NAVIGATION &&
      source != download::DownloadSource::FROM_RENDERER) {
    return;
  }

  const std::vector<GURL>& url_chain = download->GetUrlChain();
  if (url_chain.empty()) {
    return;
  }

  // Use the original WebContents: the tracker is per-tab state and outlives the
  // page that started the download.
  content::WebContents* web_contents =
      content::DownloadItemUtils::GetOriginalWebContents(download);
  auto* tracker = web_contents ? FromWebContents(web_contents) : nullptr;
  if (!tracker) {
    return;
  }

  // A navigation is recorded after its redirects, so under its last URL. A
  // renderer-initiated download is recorded before them, so under its first
  // URL, also when a cross-origin redirect then restarted it as a navigation.
  auto find_pending = [tracker](const GURL& url, bool content_initiated) {
    const size_t url_hash = base::FastHash(url.spec());
    return std::ranges::find_if(
        tracker->pending_downloads_,
        [url_hash, content_initiated](const PendingDownload& pending) {
          return pending.url_hash == url_hash &&
                 pending.content_initiated == content_initiated;
        });
  };
  auto it = tracker->pending_downloads_.end();
  if (source == download::DownloadSource::NAVIGATION) {
    it = find_pending(url_chain.back(), /*content_initiated=*/false);
  }
  // This fallback is for a download that was restarted as a navigation, but
  // it also runs for any other navigation with no entry under its last URL.
  // Such a navigation can then be tagged with the actor of an unrelated,
  // earlier renderer-initiated download. That needs the earlier download to
  // have left its entry behind, because it never got a `DownloadItem` (e.g.
  // it was not allowed), and the navigation to start at the same URL and
  // redirect to another one.
  if (it == tracker->pending_downloads_.end()) {
    it = find_pending(url_chain.front(), /*content_initiated=*/true);
  }
  if (it == tracker->pending_downloads_.end()) {
    return;
  }
  DownloadExtensionActorData::CreateAndAttachToItem(download,
                                                    std::move(it->actor_id));
  tracker->pending_downloads_.erase(it);
}

void ExtensionActorTracker::DidStartNavigation(
    content::NavigationHandle* navigation_handle) {
  // Browser-initiated navigations (e.g. omnibox, bookmarks) are user input,
  // unless an extension just started this reload or history navigation.
  ui::PageTransition transition = navigation_handle->GetPageTransition();
  bool is_extension_reload_or_history =
      is_initial_navigation_ && IsReloadOrHistoryTransition(transition);
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      navigation_handle->IsRendererInitiated() ||
      (transition & ui::PAGE_TRANSITION_FROM_API) ||
      is_extension_reload_or_history) {
    return;
  }
  ResetActiveActor(ExtensionActorClearReason::kBrowserInitiatedNavigation);
}

void ExtensionActorTracker::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle || !navigation_handle->IsInPrimaryMainFrame() ||
      navigation_handle->GetURL().IsAboutBlank()) {
    return;
  }

  bool is_initial_navigation = std::exchange(is_initial_navigation_, false);

  // A reload or back/forward keeps the original initiator, even when the user
  // starts it (e.g. by bypassing an interstitial).
  const std::optional<url::Origin>& initiator_origin =
      navigation_handle->GetInitiatorOrigin();
  if (initiator_origin.has_value() &&
      IsActorExtensionOrigin(*initiator_origin) &&
      !IsReloadOrHistoryTransition(navigation_handle->GetPageTransition())) {
    active_actor_id_ = initiator_origin->host();
    return;
  }

  // Preserve attribution across the initial extension navigation, uncommitted
  // or same-document navigations, and form submissions.
  if (is_initial_navigation || !navigation_handle->HasCommitted() ||
      navigation_handle->IsSameDocument() ||
      (active_actor_id_.has_value() && navigation_handle->IsFormSubmission())) {
    return;
  }

  ResetActiveActor(ExtensionActorClearReason::kNonExtensionNavigation);
}

void ExtensionActorTracker::DidGetUserInteraction(
    const blink::WebInputEvent& event) {
  // Ignore synthetic inputs from `chrome.debugger` and passive scroll gestures.
  if ((event.GetModifiers() & blink::WebInputEvent::kFromDebugger) ||
      event.GetType() == blink::WebInputEvent::Type::kGestureScrollBegin) {
    return;
  }
  ResetActiveActor(ExtensionActorClearReason::kUserInteraction);
}

void ExtensionActorTracker::DidOpenRequestedURL(
    content::WebContents* new_contents,
    content::RenderFrameHost* source_render_frame_host,
    const GURL& url,
    const content::Referrer& referrer,
    ui::mojom::WindowOpenDisposition disposition,
    ui::PageTransition transition,
    bool started_from_context_menu,
    bool renderer_initiated) {
  if (!new_contents) {
    return;
  }

  // Propagate attribution to child tabs/popups (`window.open`), or clear any
  // stale attribution.
  if (active_actor_id_.has_value()) {
    SetActiveActorInternal(new_contents, *active_actor_id_,
                           /*is_initial_navigation=*/true);
  } else {
    ClearActiveActor(new_contents);
  }
}

void ExtensionActorTracker::ResetActiveActor(ExtensionActorClearReason reason) {
  is_initial_navigation_ = false;
  if (!active_actor_id_.has_value()) {
    return;
  }
  DVLOG(1) << "Cleared extension actor " << *active_actor_id_ << " (reason "
           << static_cast<int>(reason) << ")";
  active_actor_id_.reset();
  base::UmaHistogramEnumeration(kExtensionActorTrackerClearedHistogram, reason);
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(ExtensionActorTracker);

}  // namespace enterprise_connectors
