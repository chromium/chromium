// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/ttc_page_context_monitor.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/process/kill.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/expected.h"
#include "chrome/browser/ttc/core/page_context_result.h"
#include "chrome/browser/ttc/core/page_context_util.h"
#include "chrome/browser/ttc/core/session_controller_impl.h"
#include "chrome/browser/ttc/core/session_journal_impl.h"
#include "chrome/browser/ttc/core/states.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/content/browser/page_context_eligibility.h"
#include "components/pdf/common/constants.h"
#include "components/ttc/app/public/page_context_types.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"
#include "url/gurl.h"

namespace ttc {

TtcPageContextMonitor::TtcPageContextMonitor(
    content::WebContents& web_contents,
    SessionControllerImpl& session_controller,
    const actor::EnterprisePolicyChecker* enterprise_policy_checker,
    PageContextInvalidatedCallback on_page_context_invalidated,
    PageContextFetchedCallback on_page_context_fetched,
    bool refresh_immediately)
    : content::WebContentsObserver(&web_contents),
      session_controller_(session_controller),
      enterprise_policy_checker_(enterprise_policy_checker),
      on_page_context_invalidated_(std::move(on_page_context_invalidated)),
      on_page_context_fetched_(std::move(on_page_context_fetched)) {
  CHECK(on_page_context_invalidated_);
  CHECK(on_page_context_fetched_);
  session_controller_observation_.Observe(&session_controller);
  if ((refresh_immediately ||
       session_controller_->GetSpeaker() == Speaker::kUser) &&
      !web_contents.ShouldShowLoadingUI()) {
    RefreshPageContext();
  }
}

TtcPageContextMonitor::~TtcPageContextMonitor() = default;

bool TtcPageContextMonitor::HasPendingRefresh() const {
  return fetch_weak_ptr_factory_.HasWeakPtrs() ||
         weak_ptr_factory_.HasWeakPtrs();
}

bool TtcPageContextMonitor::IsFetchingForTesting() const {
  return fetch_weak_ptr_factory_.HasWeakPtrs();
}

SessionJournalImpl& TtcPageContextMonitor::GetJournal() {
  return session_controller_->GetJournal();
}

void TtcPageContextMonitor::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      !navigation_handle->HasCommitted()) {
    return;
  }
  if (navigation_handle->IsSameDocument() &&
      !navigation_handle->ShouldUpdateHistory()) {
    return;
  }

  // Deliberately not gated on `GetPageRestrictionForUrl()`, so that
  // observers learn that context for the previous page no longer applies.
  last_reported_restriction_.reset();
  CancelPendingWork();
  on_page_context_invalidated_.Run();
}

void TtcPageContextMonitor::PrimaryMainFrameRenderProcessGone(
    base::TerminationStatus status) {
  // Normal termination (e.g. fast shutdown while closing a tab or browser
  // window) is not a renderer crash. Tab teardown clears page context instead.
  if (!web_contents()->IsCrashed()) {
    return;
  }
  // The page's content is gone until it is reloaded. Report it as restricted
  // rather than checking whether its URL is supported: the crashed main
  // document no longer has one.
  CancelPendingWork();
  NotifyPageContextFetched(web_contents()->GetPrimaryPage().GetWeakPtr(),
                           base::unexpected(PageContextError::Restricted(
                               PageRestrictionReason::kRendererUnavailable)));
}

void TtcPageContextMonitor::OnSpeakerChanged(Speaker speaker) {
  if (speaker == Speaker::kUser) {
    RefreshPageContext();
  }
}

void TtcPageContextMonitor::RefreshPageContext() {
  if (!web_contents() || last_reported_restriction_.has_value()) {
    return;
  }

  CancelPendingWork();
  content::Page& page = web_contents()->GetPrimaryPage();
  if (MaybeNotifyImmediatePageContext(page)) {
    return;
  }

  const GURL& url = page.GetMainDocument().GetLastCommittedURL();
  pending_refresh_journal_event_ = GetJournal().BeginAsyncEvent(
      "TtcPageContextRefresh",
      actor::JournalDetailsBuilder().Add("url", url).Build());
  optimization_guide::GetAIPageContent(
      web_contents(), CreateActionablePageContentOptions(),
      base::BindOnce(&TtcPageContextMonitor::OnPageContentFetched,
                     fetch_weak_ptr_factory_.GetWeakPtr(), page.GetWeakPtr()));
}

void TtcPageContextMonitor::CancelPendingWork() {
  pending_refresh_journal_event_.reset();
  fetch_weak_ptr_factory_.InvalidateWeakPtrs();
  weak_ptr_factory_.InvalidateWeakPtrs();
}

bool TtcPageContextMonitor::IsMonitoredPage(const content::Page& page) const {
  return web_contents() && &page == &web_contents()->GetPrimaryPage();
}

bool TtcPageContextMonitor::MaybeNotifyImmediatePageContext(
    content::Page& page) {
  if (web_contents()->IsCrashed()) {
    PostRestrictedPageContext(page,
                              PageRestrictionReason::kRendererUnavailable);
    return true;
  }

  const GURL& url = page.GetMainDocument().GetLastCommittedURL();
  if (std::optional<PageRestrictionReason> restriction =
          GetPageRestrictionForUrlSync(url, enterprise_policy_checker_)) {
    PostRestrictedPageContext(page, *restriction);
    return true;
  }

  // We do not extract APC for a PDF. Report it like a fetch failure so tab
  // metadata can still be shared if the URL is allowed.
  if (page.GetContentsMimeType() == pdf::kPDFMimeType) {
    GetJournal().Log("TtcPageContextPdf",
                     actor::JournalDetailsBuilder().Add("url", url).Build());
    MaybeNotifyPageContextFetched(
        page, base::unexpected(PageContextError::FetchFailed()));
    return true;
  }

  return false;
}

void TtcPageContextMonitor::PostRestrictedPageContext(
    content::Page& page,
    PageRestrictionReason reason) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&TtcPageContextMonitor::NotifyPageContextFetched,
                     weak_ptr_factory_.GetWeakPtr(), page.GetWeakPtr(),
                     base::unexpected(PageContextError::Restricted(reason))));
}

void TtcPageContextMonitor::MaybeNotifyPageContextFetched(
    content::Page& page,
    PageContextResult result) {
  const GURL& url = page.GetMainDocument().GetLastCommittedURL();
  GetPageRestrictionForUrl(
      url, enterprise_policy_checker_,
      base::BindOnce(
          [](PageContextResult result,
             std::optional<PageRestrictionReason> url_restriction)
              -> PageContextResult {
            if (url_restriction.has_value()) {
              return base::unexpected(
                  PageContextError::Restricted(*url_restriction));
            }
            return result;
          },
          std::move(result))
          .Then(base::BindOnce(&TtcPageContextMonitor::NotifyPageContextFetched,
                               weak_ptr_factory_.GetWeakPtr(),
                               page.GetWeakPtr())));
}

void TtcPageContextMonitor::NotifyPageContextFetched(
    base::WeakPtr<content::Page> weak_page,
    PageContextResult result) {
  // The URL restriction check may complete asynchronously, by which time the
  // monitored page may have changed.
  if (!weak_page || !IsMonitoredPage(*weak_page)) {
    return;
  }
  const GURL& url = weak_page->GetMainDocument().GetLastCommittedURL();
  if (!result.has_value() && result.error().restriction.has_value()) {
    const PageRestrictionReason reason = *result.error().restriction;
    if (last_reported_restriction_ == reason) {
      return;
    }
    last_reported_restriction_ = reason;
    GetJournal().Log("TtcPageContextBlocked", actor::JournalDetailsBuilder()
                                                  .Add("url", url)
                                                  .Add("reason", reason)
                                                  .Build());
    on_page_context_fetched_.Run(*weak_page, std::move(result));
    return;
  }
  last_reported_restriction_.reset();
  GetJournal().Log("TtcPageContextUpdated",
                   actor::JournalDetailsBuilder().Add("url", url).Build());
  on_page_context_fetched_.Run(*weak_page, std::move(result));
}

void TtcPageContextMonitor::OnPageContentFetched(
    base::WeakPtr<content::Page> weak_page,
    optimization_guide::AIPageContentResultOrError result) {
  CHECK(pending_refresh_journal_event_);
  std::exchange(pending_refresh_journal_event_, nullptr)
      ->EndEntry(actor::JournalDetailsBuilder()
                     .Add("success", result.has_value())
                     .Build());
  if (!weak_page || !IsMonitoredPage(*weak_page)) {
    fetch_weak_ptr_factory_.InvalidateWeakPtrs();
    return;
  }
  if (!result.has_value()) {
    fetch_weak_ptr_factory_.InvalidateWeakPtrs();
    if (web_contents()->GetPrimaryMainFrame()->IsRenderFrameLive()) {
      MaybeNotifyPageContextFetched(
          *weak_page, base::unexpected(PageContextError::FetchFailed()));
    }
    return;
  }

  // TODO(crbug.com/590474045): Move `PageContextEligibility` into
  // `GetPageRestrictionForUrl()`.
  optimization_guide::PageContextEligibility::GetAsync(base::BindOnce(
      &TtcPageContextMonitor::OnEligibilityResolved,
      fetch_weak_ptr_factory_.GetWeakPtr(), weak_page, std::move(*result)));
}

void TtcPageContextMonitor::OnEligibilityResolved(
    base::WeakPtr<content::Page> weak_page,
    optimization_guide::AIPageContentResult result,
    optimization_guide::PageContextEligibility* page_context_eligibility) {
  fetch_weak_ptr_factory_.InvalidateWeakPtrs();
  if (!weak_page || !IsMonitoredPage(*weak_page)) {
    return;
  }

  const GURL& url = weak_page->GetMainDocument().GetLastCommittedURL();
  const bool is_eligible_for_server_upload =
      optimization_guide::IsPageContextEligible(
          url.GetHost(), url.GetPath(),
          optimization_guide::GetFrameMetadataFromPageContent(result),
          page_context_eligibility);

  if (!is_eligible_for_server_upload) {
    NotifyPageContextFetched(std::move(weak_page),
                             base::unexpected(PageContextError::Restricted(
                                 PageRestrictionReason::kSafetyPolicy)));
    return;
  }
  MaybeNotifyPageContextFetched(*weak_page, std::move(result.proto));
}

}  // namespace ttc
