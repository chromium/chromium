// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/sad_tab_helper.h"

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/task/sequenced_task_runner.h"
#include "build/build_config.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/preloading/prefetch/no_state_prefetch/chrome_no_state_prefetch_contents_delegate.h"
#include "chrome/browser/resource_coordinator/tab_lifecycle_unit_external.h"
#include "chrome/browser/ui/sad_tab.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/performance_manager/public/mojom/lifecycle.mojom.h"
#include "components/tabs/public/tab_interface.h"
#include "content/common/content_navigation_policy.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"

namespace {

SadTabKind SadTabKindFromTerminationStatus(base::TerminationStatus status) {
  switch (status) {
#if BUILDFLAG(IS_CHROMEOS)
    case base::TERMINATION_STATUS_PROCESS_WAS_KILLED_BY_OOM:
      return SAD_TAB_KIND_KILLED_BY_OOM;
#endif
    case base::TERMINATION_STATUS_PROCESS_WAS_KILLED:
    case base::TERMINATION_STATUS_LAUNCH_FAILED:
      return SAD_TAB_KIND_KILLED;
    case base::TERMINATION_STATUS_OOM:
    case base::TERMINATION_STATUS_EVICTED_FOR_MEMORY:
      return SAD_TAB_KIND_OOM;
    default:
      return SAD_TAB_KIND_CRASHED;
  }
}

}  // namespace

SadTabHelper::~SadTabHelper() = default;

DEFINE_USER_DATA(SadTabHelper);

SadTabHelper::SadTabHelper(tabs::TabInterface& tab,
                           content::WebContents* web_contents)
    : content::WebContentsObserver(web_contents),
      scoped_unowned_user_data_(tab.GetUnownedUserDataHost(), *this) {}

// static
SadTabHelper* SadTabHelper::From(tabs::TabInterface* tab) {
  return Get(tab->GetUnownedUserDataHost());
}

void SadTabHelper::ReinstallInWebView() {
  if (sad_tab_) {
    sad_tab_->ReinstallInWebView();
  }
}

void SadTabHelper::RenderFrameCreated(
    content::RenderFrameHost* render_frame_host) {
  if (!content::ShouldSkipEarlyCommitPendingForCrashedFrame()) {
    return;
  }

  // Only a new RenderFrame for the primary main frame (e.g., the speculative
  // RenderFrameHost of a navigation away from the crashed frame) should remove
  // the sad tab. RenderFrames in other frame trees, such as prerendered pages,
  // don't replace what the user sees.
  if (render_frame_host->GetFrameTreeNodeId() !=
      web_contents()->GetPrimaryMainFrame()->GetFrameTreeNodeId()) {
    return;
  }

  // Remove the sad tab in a separate task, since this can be called in the
  // middle of other sad tab work, e.g., when a navigation starts synchronously
  // while SadTabController::ReinstallInWebView() makes the WebContents visible,
  // or from the sad tab's own reload button. This keeps the timing from before
  // features::kSkipEarlyCommitPendingForCrashedFrame, when crashed frames were
  // replaced early in a navigation and the sad tab was removed in a posted
  // RenderViewReady().
  PostRemoveSadTab(render_frame_host->GetGlobalId());
}

void SadTabHelper::PostRemoveSadTab(
    content::GlobalRenderFrameHostId render_frame_host_id) {
  if (!sad_tab_) {
    return;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&SadTabHelper::RemoveSadTabIfFrameIsLive,
                                weak_ptr_factory_.GetWeakPtr(), sad_tab_id_,
                                render_frame_host_id));
}

void SadTabHelper::RemoveSadTabIfFrameIsLive(
    int sad_tab_id,
    content::GlobalRenderFrameHostId render_frame_host_id) {
  // Ignore removals that were posted for an earlier sad tab.
  if (sad_tab_id != sad_tab_id_) {
    return;
  }
  // Keep the sad tab if the new RenderFrameHost went away or isn't live
  // anymore, e.g., if its navigation was canceled or its renderer crashed too.
  content::RenderFrameHost* render_frame_host =
      content::RenderFrameHost::FromID(render_frame_host_id);
  if (!render_frame_host || !render_frame_host->IsRenderFrameLive()) {
    return;
  }
  sad_tab_.reset();
}

void SadTabHelper::RenderViewReady() {
  if (!content::ShouldSkipEarlyCommitPendingForCrashedFrame()) {
    sad_tab_.reset();
  }
}

void SadTabHelper::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!content::ShouldSkipEarlyCommitPendingForCrashedFrame()) {
    return;
  }
  // A new document committed in the primary main frame, so the sad tab is no
  // longer needed. This matters when the committed RenderFrameHost was created
  // in another frame tree or before the crash, e.g., for an activated
  // prerendered page or a back/forward cache restore.
  if (navigation_handle->IsInPrimaryMainFrame() &&
      navigation_handle->HasCommitted()) {
    PostRemoveSadTab(navigation_handle->GetRenderFrameHost()->GetGlobalId());
    return;
  }
  // If the navigation did not commit and we went back to the crashed frame,
  // reinstall the sad tab, if needed.
  if (!sad_tab_ && navigation_handle->IsInPrimaryMainFrame() &&
      !navigation_handle->HasCommitted() && web_contents()->IsCrashed()) {
    InstallSadTab(web_contents()->GetCrashedStatus());
  }
}

void SadTabHelper::PrimaryMainFrameRenderProcessGone(
    base::TerminationStatus status) {
  // The primary main frame's renderer went away again, so cancel any pending
  // removals of the sad tab. Otherwise, a removal posted for a RenderFrameHost
  // that is still live (e.g., one now in the back/forward cache) could remove
  // the sad tab after this crash.
  ++sad_tab_id_;

  // Only show the sad tab if we're not in browser shutdown, so that WebContents
  // objects that are not in a browser (e.g., HTML dialogs) and thus are
  // visible do not flash a sad tab page.
  if (browser_shutdown::HasShutdownStarted()) {
    return;
  }

  if (status == base::TERMINATION_STATUS_EVICTED_FOR_MEMORY) {
    // If the renderer was terminated to prevent an browser OOM crash, discard
    // the tab instead of showing a sad tab, unless the tab is visible. The tab
    // will then be reloaded upon reactivation, which is the same user
    // experience as if the tab had been proactively discarded in response to
    // memory pressure. The discard is performed here because the termination
    // point (in PartitionAlloc) cannot allocate memory to perform the discard
    // itself.
    if (web_contents()->GetVisibility() != content::Visibility::VISIBLE) {
      auto* tab_lifecycle_unit_external =
          resource_coordinator::TabLifecycleUnitExternal::FromWebContents(
              web_contents());

      if (!tab_lifecycle_unit_external &&
          prerender::ChromeNoStatePrefetchContentsDelegate::FromWebContents(
              web_contents())) {
        // No-state prefetch can be evicted for memory with prefetched web
        // contents be hidden but not in a TabStripModel.
        return;
      }
      CHECK(tab_lifecycle_unit_external);
      base::WeakPtr<SadTabHelper> weak_this = weak_ptr_factory_.GetWeakPtr();
      if (tab_lifecycle_unit_external->DiscardTab(
              ::mojom::LifecycleUnitDiscardReason::URGENT) ||
          !weak_this || !web_contents()) {
        return;
      }
    }
  }

  if (sad_tab_) {
    return;
  }

  if (SadTab::ShouldShow(status)) {
    InstallSadTab(status);
  }
}

void SadTabHelper::InstallSadTab(base::TerminationStatus status) {
  ++sad_tab_id_;
  sad_tab_ =
      SadTab::Create(web_contents(), SadTabKindFromTerminationStatus(status));
}
