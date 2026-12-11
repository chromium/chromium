// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_TTC_PAGE_CONTEXT_MONITOR_H_
#define CHROME_BROWSER_TTC_CORE_TTC_PAGE_CONTEXT_MONITOR_H_

#include <memory>
#include <optional>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/process/kill.h"
#include "base/scoped_observation.h"
#include "chrome/browser/ttc/core/page_context_result.h"
#include "chrome/browser/ttc/core/session_controller.h"
#include "chrome/browser/ttc/core/states.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/ttc/app/public/page_context_types.h"
#include "content/public/browser/web_contents_observer.h"

namespace actor {
class EnterprisePolicyChecker;
}

namespace content {
class NavigationHandle;
class Page;
class WebContents;
}  // namespace content

namespace optimization_guide {
class PageContextEligibility;
}  // namespace optimization_guide

namespace ttc {

class SessionControllerImpl;
class SessionJournalImpl;

// Extracts page context from the monitored `WebContents` and dispatches it
// (via a provided `PageContextFetchedCallback`) when the user starts speaking,
// or immediately upon construction when the user is already speaking (or a
// refresh was already pending) and the page is not loading. Invalidates page
// context (via a provided `PageContextInvalidatedCallback`) when its primary
// main frame navigates, and reports a restriction when its primary main-frame
// renderer crashes.
//
// Extracted page context is never emitted for a restricted page (see
// `GetPageRestrictionForUrl()` and server-upload eligibility). Instead,
// `PageContextError::Restricted(...)` is emitted.
//
// For an unrestricted PDF, `PageContextError::FetchFailed()` is emitted so the
// tab metadata and MIME type can still be shared without APC.
// TODO(b/555804152): Monitor for additional non-navigation, in-page changes.
class TtcPageContextMonitor : public content::WebContentsObserver,
                              public SessionController::Observer {
 public:
  // Invoked whenever the page shown in the monitored tab changes in a way
  // that invalidates previously obtained page context.
  using PageContextInvalidatedCallback = base::RepeatingClosure;

  // Invoked when fresh page context is extracted for `page`, the monitored
  // page, or with an error when page context can't be provided for it, e.g.
  // because its renderer crashed or its URL isn't supported. `page` is still
  // the primary page of the monitored `WebContents` when this is invoked.
  using PageContextFetchedCallback =
      base::RepeatingCallback<void(content::Page& page, PageContextResult)>;

  // If `refresh_immediately` is true (e.g. an outgoing monitor had an in-flight
  // refresh) or the user is already speaking, triggers an extraction right away
  // unless `web_contents` is currently loading.
  TtcPageContextMonitor(
      content::WebContents& web_contents,
      SessionControllerImpl& session_controller,
      const actor::EnterprisePolicyChecker* enterprise_policy_checker,
      PageContextInvalidatedCallback on_page_context_invalidated,
      PageContextFetchedCallback on_page_context_fetched,
      bool refresh_immediately = false);
  ~TtcPageContextMonitor() override;

  TtcPageContextMonitor(const TtcPageContextMonitor&) = delete;
  TtcPageContextMonitor& operator=(const TtcPageContextMonitor&) = delete;

  // Returns true if an APC extraction, asynchronous URL restriction check, or
  // posted restriction notification is pending.
  bool HasPendingRefresh() const;

  // Returns true if an APC extraction request issued by this monitor is
  // currently in flight.
  bool IsFetchingForTesting() const;

  // content::WebContentsObserver:
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override;

  // SessionController::Observer:
  void OnSpeakerChanged(Speaker speaker) override;

 private:
  SessionJournalImpl& GetJournal();

  // Triggers a fresh actionable APC extraction for the monitored page. No-ops
  // when the current page was already reported as restricted since the last
  // navigation.
  void RefreshPageContext();

  // Cancels any in-flight extraction request or asynchronous URL restriction /
  // restriction-delivery task.
  void CancelPendingWork();

  // Returns whether `page` is the primary page of the monitored `WebContents`.
  bool IsMonitoredPage(const content::Page& page) const;

  // If `page` has an immediate non-extracted result (crashed renderer,
  // synchronously restricted URL, or PDF), schedules delivery asynchronously
  // and returns true.
  bool MaybeNotifyImmediatePageContext(content::Page& page);

  // Posts `NotifyPageContextFetched()` asynchronously for an already-known
  // restriction so `RefreshPageContext()` never re-enters session observers.
  void PostRestrictedPageContext(content::Page& page,
                                 PageRestrictionReason reason);

  // Evaluates `GetPageRestrictionForUrl()` for `page`, then invokes
  // `NotifyPageContextFetched()`.
  void MaybeNotifyPageContextFetched(content::Page& page,
                                     PageContextResult result);
  void NotifyPageContextFetched(base::WeakPtr<content::Page> weak_page,
                                PageContextResult result);
  void OnPageContentFetched(
      base::WeakPtr<content::Page> weak_page,
      optimization_guide::AIPageContentResultOrError result);
  void OnEligibilityResolved(
      base::WeakPtr<content::Page> weak_page,
      optimization_guide::AIPageContentResult result,
      optimization_guide::PageContextEligibility* page_context_eligibility);

  const raw_ref<SessionControllerImpl> session_controller_;
  base::ScopedObservation<SessionController, SessionController::Observer>
      session_controller_observation_{this};

  const raw_ptr<const actor::EnterprisePolicyChecker>
      enterprise_policy_checker_;

  PageContextInvalidatedCallback on_page_context_invalidated_;
  PageContextFetchedCallback on_page_context_fetched_;

  // Tracks the active `TtcPageContextRefresh` journal event. Owned here rather
  // than bound into `GetAIPageContent()`'s callback so teardown and
  // cancellation end the span before `ActorKeyedService` destroys the journal.
  std::unique_ptr<actor::AggregatedJournal::PendingAsyncEntry>
      pending_refresh_journal_event_;

  // Set when a restricted `PageContextError` has been delivered for the
  // current monitored page; cleared on navigation or when a non-restricted
  // update is delivered. Used to skip redundant speech-turn refreshes before
  // the next navigation.
  std::optional<PageRestrictionReason> last_reported_restriction_;

  // Scopes in-flight extraction requests (`IsFetchingForTesting()`).
  base::WeakPtrFactory<TtcPageContextMonitor> fetch_weak_ptr_factory_{this};
  // Scopes asynchronous URL restriction checks
  // (`MaybeNotifyPageContextFetched()`) and posted restriction deliveries
  // (`PostRestrictedPageContext()`).
  base::WeakPtrFactory<TtcPageContextMonitor> weak_ptr_factory_{this};
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_TTC_PAGE_CONTEXT_MONITOR_H_
