// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/resource_coordinator/utils.h"

#include "base/check.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/performance_manager/policies/page_discarding_helper.h"
#include "chrome/browser/resource_coordinator/lifecycle_unit_state.mojom.h"
#include "chrome/browser/resource_coordinator/resource_coordinator_parts.h"
#include "components/performance_manager/public/graph/graph.h"
#include "components/performance_manager/public/performance_manager.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/child_process_id.h"
#include "content/public/common/content_features.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "third_party/blink/public/mojom/frame/sudden_termination_disabler_type.mojom.h"

namespace resource_coordinator {

namespace {

// Shutting down a process synchronously notifies process-exit observers,
// which can close, detach, discard, or navigate the tab. Returns the main
// frame if it is still the one AttemptFastKillForDiscard() was asked to fast
// kill and the caller still wants to proceed, or nullptr otherwise.
content::RenderFrameHost* GetMainFrameIfStillEligible(
    const base::WeakPtr<content::WebContents>& weak_web_contents,
    const content::WeakDocumentPtr& weak_main_document,
    base::FunctionRef<bool()> should_continue) {
  if (!weak_web_contents || weak_web_contents->WasDiscarded() ||
      !should_continue()) {
    return nullptr;
  }
  content::RenderFrameHost* rfh = weak_main_document.AsRenderFrameHostIfValid();
  if (!rfh || rfh != weak_web_contents->GetPrimaryMainFrame() ||
      !rfh->IsActive()) {
    return nullptr;
  }
  return rfh;
}

bool MainFrameHostsProcess(content::RenderFrameHost* main_frame,
                           content::RenderProcessHost* target) {
  bool found = false;
  main_frame->ForEachRenderFrameHostWithAction(
      [&](content::RenderFrameHost* rfh) {
        if (rfh->GetProcess() == target) {
          found = true;
          return content::RenderFrameHost::FrameIterationAction::kStop;
        }
        return content::RenderFrameHost::FrameIterationAction::kContinue;
      });
  return found;
}

}  // namespace

TabLifecycleUnitSource* GetTabLifecycleUnitSource() {
  CHECK(g_browser_process, base::NotFatalUntil::M163);
  auto* source = g_browser_process->resource_coordinator_parts()
                     ->tab_lifecycle_unit_source();
  CHECK(source, base::NotFatalUntil::M163);
  return source;
}

void AttemptFastKillForDiscard(
    content::WebContents* web_contents,
    ::mojom::LifecycleUnitDiscardReason discard_reason,
    base::FunctionRef<bool()> should_continue) {
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  CHECK(main_frame);
  content::RenderProcessHost* render_process_host = main_frame->GetProcess();
  CHECK(render_process_host);

  const bool web_contents_discard_enabled =
      base::FeatureList::IsEnabled(features::kWebContentsDiscard);

  bool allow_skip_unload = false;
  if (web_contents_discard_enabled) {
    allow_skip_unload = true;
  } else if (discard_reason == ::mojom::LifecycleUnitDiscardReason::URGENT) {
#if BUILDFLAG(IS_CHROMEOS)
    allow_skip_unload = true;
#endif
  }

  const bool should_ignore_workers = web_contents_discard_enabled;

  // Check if any frame has a beforeunload handler. On URGENT discards, the
  // discard eligibility policy has already accounted for beforeunload, and
  // legacy discard destroyed the WebContents without running beforeunload.
  const bool check_before_unload =
      !web_contents_discard_enabled ||
      discard_reason != ::mojom::LifecycleUnitDiscardReason::URGENT;
  bool has_before_unload = false;
  const content::ChildProcessId main_process_id = render_process_host->GetID();
  absl::flat_hash_set<content::ChildProcessId> subframe_process_ids;
  main_frame->ForEachRenderFrameHost([&](content::RenderFrameHost* rfh) {
    if (check_before_unload && rfh->GetSuddenTerminationDisablerState(
                                   blink::mojom::SuddenTerminationDisablerType::
                                       kBeforeUnloadHandler)) {
      has_before_unload = true;
    }
    content::RenderProcessHost* process = rfh->GetProcess();
    if (process && process != render_process_host) {
      subframe_process_ids.insert(process->GetID());
    }
  });

  AttemptFastKillForDiscardResult result =
      AttemptFastKillForDiscardResult::kSkipped;
  absl::Cleanup record_result = [&]() {
    base::UmaHistogramEnumeration("Discarding.AttemptFastKillForDiscardResult",
                                  result);
  };

  const bool should_skip_unload = allow_skip_unload && !has_before_unload;
  if (web_contents_discard_enabled && !subframe_process_ids.empty()) {
    base::WeakPtr<content::WebContents> weak_web_contents =
        web_contents->GetWeakPtr();
    // Track the main frame's document rather than its RenderFrameHost so that
    // both the deletion of the RenderFrameHost and a cross-document navigation
    // committing in it are detected.
    const content::WeakDocumentPtr weak_main_document =
        main_frame->GetWeakDocumentPtr();

    // Attempt fast shutdown for any dedicated out-of-process iframe (OOPIF)
    // processes before shutting down the main frame process. Shutting down the
    // main frame process triggers RenderProcessGone() -> ResetChildren(), which
    // would detach child frames and prevent
    // GetOutermostMainFrameCountForFastShutdown from associating the OOPIF
    // process with this tab's active main frame.
    bool any_subframe_killed = false;
    for (content::ChildProcessId process_id : subframe_process_ids) {
      content::RenderProcessHost* process =
          content::RenderProcessHost::FromID(process_id);
      // Intentionally skip processes that are no longer reachable from
      // `main_frame` after an earlier OOPIF shutdown (e.g. nested OOPIFs
      // detached when their parent OOPIF exited, or processes moved elsewhere).
      if (!process || process->IsDeletingSoon() ||
          (any_subframe_killed &&
           !MainFrameHostsProcess(main_frame, process))) {
        continue;
      }
      bool subframe_killed = process->FastShutdownIfPossible(
          1u, /*skip_unload_handlers=*/false,
          /*ignore_workers=*/false,
          /*ignore_keep_alive=*/false,
          /*ignore_pending_reuse=*/false,
          /*use_outermost_main_frame_check=*/true);
      if (!subframe_killed && should_skip_unload) {
        subframe_killed = process->FastShutdownIfPossible(
            1u, /*skip_unload_handlers=*/true,
            /*ignore_workers=*/should_ignore_workers,
            /*ignore_keep_alive=*/false,
            /*ignore_pending_reuse=*/false,
            /*use_outermost_main_frame_check=*/true);
      }
      if (subframe_killed) {
        any_subframe_killed = true;
        main_frame = GetMainFrameIfStillEligible(
            weak_web_contents, weak_main_document, should_continue);
        if (!main_frame) {
          return;
        }
      }
    }

    // If any OOPIF was killed above, `main_frame` was revalidated after the
    // last process shutdown, so it is safe to dereference here.
    if (any_subframe_killed) {
      render_process_host = content::RenderProcessHost::FromID(main_process_id);
      if (!render_process_host || render_process_host->IsDeletingSoon() ||
          main_frame->GetProcess() != render_process_host) {
        return;
      }
    }
  }

  // Now try to fast-kill the main frame process, if it's just running a single
  // tab.
  if (render_process_host->FastShutdownIfPossible(
          1u,
          /*skip_unload_handlers=*/false,
          /*ignore_workers=*/false,
          /*ignore_keep_alive=*/false,
          /*ignore_pending_reuse=*/false,
          /*use_outermost_main_frame_check=*/web_contents_discard_enabled)) {
    result = AttemptFastKillForDiscardResult::kKilled;
  } else if (should_skip_unload) {
    // We avoid fast shutdown on tabs with beforeunload handlers, as that is
    // often an indication of unsaved user state.
    if (render_process_host->FastShutdownIfPossible(
            1u, /*skip_unload_handlers=*/true,
            /*ignore_workers=*/false,
            /*ignore_keep_alive=*/false,
            /*ignore_pending_reuse=*/false,
            /*use_outermost_main_frame_check=*/web_contents_discard_enabled)) {
      result = AttemptFastKillForDiscardResult::kKilledWithoutUnloadHandlers;
    } else if (should_ignore_workers &&
               render_process_host->FastShutdownIfPossible(
                   1u, /*skip_unload_handlers=*/true,
                   /*ignore_workers=*/true,
                   /*ignore_keep_alive=*/false,
                   /*ignore_pending_reuse=*/false,
                   /*use_outermost_main_frame_check=*/
                   web_contents_discard_enabled)) {
      result = AttemptFastKillForDiscardResult::
          kKilledWithoutUnloadHandlersAndWorkers;
    }
  }
}

content::WebContents* DiscardLeastImportantTab(
    ::mojom::LifecycleUnitDiscardReason discard_reason,
    bool ignore_recent_visibility,
    std::optional<absl::flat_hash_set<base::UnguessableToken>>
        allowed_browser_context_ids) {
  performance_manager::Graph* graph =
      performance_manager::PerformanceManager::GetGraph();
  CHECK(graph);

  auto* discarding_helper =
      performance_manager::policies::PageDiscardingHelper::GetFromGraph(graph);
  if (!discarding_helper) {
    return nullptr;
  }

  return discarding_helper
      ->DiscardAPage(discard_reason, ignore_recent_visibility,
                     std::move(allowed_browser_context_ids))
      .first_content_after_discard;
}

}  // namespace resource_coordinator
