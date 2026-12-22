// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/persistent_widgets/persistent_widget_manager.h"

#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/expected.h"
#include "content/browser/bad_message.h"
#include "content/browser/persistent_widgets/persistent_widget_page_holder.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "third_party/blink/public/common/features.h"
#include "url/origin.h"

namespace content {

WEB_CONTENTS_USER_DATA_KEY_IMPL(PersistentWidgetManager);

PersistentWidgetManager::PersistentWidgetManager(WebContents* web_contents)
    : WebContentsObserver(web_contents),
      WebContentsUserData<PersistentWidgetManager>(*web_contents) {
  CHECK(base::FeatureList::IsEnabled(blink::features::kPersistentWidgetAPI));
}

PersistentWidgetManager::~PersistentWidgetManager() {
  RemoveAllWidgets();
}

// static
void PersistentWidgetManager::BindReceiver(
    RenderFrameHost* render_frame_host,
    mojo::PendingAssociatedReceiver<blink::mojom::PersistentWidgetManager>
        receiver) {
  if (!render_frame_host) {
    return;
  }
  if (!base::FeatureList::IsEnabled(blink::features::kPersistentWidgetAPI)) {
    bad_message::ReceivedBadMessage(render_frame_host->GetProcess(),
                                    bad_message::PWM_USE_WITHOUT_FEATURE);
    return;
  }
  if (!render_frame_host->IsRenderFrameLive()) {
    return;
  }
  WebContents* web_contents =
      WebContents::FromRenderFrameHost(render_frame_host);
  if (!web_contents) {
    return;
  }
  auto* manager =
      PersistentWidgetManager::GetOrCreateForWebContents(web_contents);
  manager->receivers_.Add(
      manager, std::move(receiver),
      static_cast<RenderFrameHostImpl*>(render_frame_host)->GetWeakPtr());
}

// Note on destruction order: `~PersistentWidgetPageHolder()` calls
// `FrameTree::Shutdown()`, which synchronously fires
// `WebContentsObserver::RenderFrameDeleted()` and `FrameDeleted()` and
// re-enters `PersistentWidgetManager`. Holders must therefore be removed from
// `widgets_` / `pending_deletion_widgets_` before they are destroyed, so that
// re-entrant calls never observe a holder that is mid-destruction.

void PersistentWidgetManager::RemoveAllWidgets() {
  // Calling `widgets_.clear()` directly would destroy each holder while it is
  // still in `widgets_`, and the re-entrant `RenderFrameDeleted()` /
  // `FrameDeleted()` calls fired by its destructor would then iterate over a
  // `widgets_` that is in the middle of being cleared. Move all of the holders
  // out of `widgets_` first—before `DeletePendingWidgets()`, whose destructors
  // can also re-enter `RemoveAllWidgets()` via `FrameDeleted()` while the
  // WebContents is being destroyed—so that `widgets_` is empty before any
  // holder is destroyed.
  auto widgets = std::move(widgets_);
  widgets_.clear();
  DeletePendingWidgets();
  widgets.clear();
}

void PersistentWidgetManager::DeletePendingWidgets() {
  // Calling `pending_deletion_widgets_.clear()` directly would destroy each
  // holder while it is still in `pending_deletion_widgets_`, and the
  // re-entrant `RenderFrameDeleted()` / `FrameDeleted()` calls fired by its
  // destructor would then iterate over a `pending_deletion_widgets_` that is
  // in the middle of being cleared. Instead, move all of the holders out of
  // `pending_deletion_widgets_` first so that it is empty, and only then
  // destroy them.
  auto pending = std::move(pending_deletion_widgets_);
  pending_deletion_widgets_.clear();
  pending.clear();
}

std::vector<std::unique_ptr<PersistentWidgetPageHolder>>
PersistentWidgetManager::ExtractWidgetsIf(
    base::FunctionRef<bool(PersistentWidgetPageHolder&)> predicate) {
  std::vector<std::unique_ptr<PersistentWidgetPageHolder>> extracted;
  for (auto& [key, holder] : widgets_) {
    if (predicate(*holder)) {
      extracted.push_back(std::move(holder));
    }
  }
  base::EraseIf(widgets_, [](const auto& entry) { return !entry.second; });
  return extracted;
}

void PersistentWidgetManager::EraseWidgetsIf(
    base::FunctionRef<bool(PersistentWidgetPageHolder&)> predicate) {
  // Destroyed at end of scope, after being removed from `widgets_`.
  auto to_delete = ExtractWidgetsIf(predicate);
}

void PersistentWidgetManager::ErasePendingWidgetsIf(
    base::FunctionRef<bool(PersistentWidgetPageHolder&)> predicate) {
  std::vector<std::unique_ptr<PersistentWidgetPageHolder>> to_delete;
  for (auto& holder : pending_deletion_widgets_) {
    if (predicate(*holder)) {
      to_delete.push_back(std::move(holder));
    }
  }
  std::erase(pending_deletion_widgets_, nullptr);
  // `to_delete` is destroyed at end of scope, after being removed from
  // `pending_deletion_widgets_`.
}

void PersistentWidgetManager::DestroyOrDeferWidgetsIf(
    base::FunctionRef<bool(PersistentWidgetPageHolder&)> predicate) {
  // `to_delete` is destroyed at end of scope, after its holders have been
  // removed from `widgets_`.
  std::vector<std::unique_ptr<PersistentWidgetPageHolder>> to_delete;
  bool deferred = false;
  for (auto& holder : ExtractWidgetsIf(predicate)) {
    if (holder->IsWidgetProcessDead()) {
      pending_deletion_widgets_.push_back(std::move(holder));
      deferred = true;
    } else {
      to_delete.push_back(std::move(holder));
    }
  }
  if (deferred) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&PersistentWidgetManager::DeletePendingWidgets,
                       weak_factory_.GetWeakPtr()));
  }
}

void PersistentWidgetManager::DestroyWidget(
    PersistentWidgetPageHolder* holder) {
  holder->ClearOuterDelegateFrameTreeNode();
  // If `holder` is not in `widgets_`, it is either already in
  // `pending_deletion_widgets_` or in the middle of being destroyed.
  DestroyOrDeferWidgetsIf([holder](PersistentWidgetPageHolder& candidate) {
    return &candidate == holder;
  });
}

void PersistentWidgetManager::GetOrCreatePersistentWidget(
    const GURL& url,
    const std::string& id,
    blink::mojom::RemoteFrameInterfacesFromRendererPtr remote_frame_interfaces,
    GetOrCreatePersistentWidgetCallback callback) {
  if (!base::FeatureList::IsEnabled(blink::features::kPersistentWidgetAPI)) {
    // Use the ReceiverSet's bad message reporting rather than
    // `bad_message::ReceivedBadMessage()` so that the receiver is closed
    // synchronously, which allows `callback` to be dropped without being run.
    receivers_.ReportBadMessage(
        "GetOrCreatePersistentWidget called without kPersistentWidgetAPI.");
    return;
  }
  base::WeakPtr<RenderFrameHostImpl> weak_rfh = receivers_.current_context();
  // This can be called by a frame that is pending deletion or in the
  // back/forward cache, which must not be able to create a widget.
  if (!weak_rfh || !weak_rfh->IsRenderFrameLive() || !weak_rfh->IsActive()) {
    std::move(callback).Run(base::unexpected("No calling frame context."));
    return;
  }
  if (!url.is_valid()) {
    std::move(callback).Run(base::unexpected("Invalid widget URL."));
    return;
  }

  GURL validated_url = url;
  if (weak_rfh->GetSiteInstance()->GetProcess()->FilterURL(
          /*empty_allowed=*/false, &validated_url) !=
      RenderProcessHost::FilterURLResult::kAllowed) {
    std::move(callback).Run(base::unexpected("Blocked widget URL."));
    return;
  }

  if (weak_rfh->IsNestedWithinFencedFrame() || weak_rfh->IsCredentialless() ||
      weak_rfh->GetSiteInstance()->GetSecurityPrincipal().IsGuest() ||
      weak_rfh->GetStorageKey().IsThirdPartyContext() ||
      weak_rfh->GetStorageKey()
          .CopyWithForceEnabledThirdPartyStoragePartitioning()
          .IsThirdPartyContext() ||
      weak_rfh->GetStorageKey().ForbidsUnpartitionedStorageAccess()) {
    std::move(callback).Run(
        base::unexpected("<persistentwidget> cannot be created in a "
                         "partitioned or fenced context."));
    return;
  }

  // Persistent widgets must be non-opaque and same-origin with both the
  // embedding document (`weak_rfh`) and the outermost main frame.
  //
  // Why this is required:
  // 1. Persistent widgets are designed exclusively for same-origin use cases
  //    (persisting a document across same-origin navigations and communicating
  //    with the embedder via postMessage / window.persistentWidgetOpener).
  // 2. A persistent widget is hosted in its own MPArch inner FrameTree whose
  //    root frame is a main frame (`RenderFrameHostImpl::GetMainFrame()` in the
  //    browser, `Frame::Tree().Top()` in Blink). Many security and storage
  //    partitioning checks in Blink and the browser stop at the FrameTree root
  //    (`GetMainFrame()` / `Tree().Top()`) rather than walking out to
  //    `GetOutermostMainFrame()`. Unlike fenced frames (which enforce an
  //    opaque/unique storage key and partitioned nonce across the inner
  //    FrameTree), persistent widgets share first-party storage with their
  //    embedder.
  // 3. If a cross-origin <persistentwidget> were allowed—or if a cross-site
  //    <iframe> (e.g. b.com embedded in a.com) were allowed to create a
  //    <persistentwidget> for its own origin (b.com)—the widget's inner
  //    FrameTree root would have origin b.com. Any check stopping at the inner
  //    FrameTree root (such as `Tree().Top()`, `SiteForCookies`, or
  //    `StorageKey` computation) would see b.com embedded in b.com, treating it
  //    as a first-party context and granting unpartitioned first-party cookie
  //    and storage access inside a third-party context (a.com).
  //
  // Requiring the embedding document, the outermost main frame, and the
  // persistent widget's main frame (both here and on any subsequent navigation
  // via PersistentWidgetNavigationThrottle) to all be same-origin and
  // non-opaque guarantees that the inner FrameTree root's origin always matches
  // the outermost main frame's origin.
  const url::Origin& embedder_origin = weak_rfh->GetLastCommittedOrigin();
  const url::Origin& top_origin =
      weak_rfh->GetOutermostMainFrame()->GetLastCommittedOrigin();
  url::Origin target_origin = url::Origin::Create(validated_url);
  if (embedder_origin.opaque() || top_origin.opaque() ||
      target_origin.opaque() || !embedder_origin.IsSameOriginWith(top_origin) ||
      !embedder_origin.IsSameOriginWith(target_origin)) {
    std::move(callback).Run(
        base::unexpected("<persistentwidget> must be same-origin with both its "
                         "embedding document and the top-level document."));
    return;
  }

  // Nested persistent widgets (a <persistentwidget> created by a document that
  // is itself inside a persistent widget's FrameTree) are not supported. Their
  // lifetime would be tied to the outer widget's FrameTree, which is torn down
  // while `PersistentWidgetManager` is iterating its widgets, and the inner
  // widget's prospective outer document could be destroyed before it. This
  // also prevents a widget's document from replacing (and thereby destroying)
  // the widget that contains it.
  for (RenderFrameHostImpl* current = weak_rfh.get(); current;
       current = current->GetParentOrOuterDocument()) {
    if (current->frame_tree()->is_persistent_widget()) {
      std::move(callback).Run(base::unexpected(
          "<persistentwidget> cannot be created inside another "
          "<persistentwidget>."));
      return;
    }
  }

  WidgetKey key = {validated_url, id};
  // TODO(crbug.com/537818859): Reuse existing PersistentWidgetPageHolder in
  // widgets_ when implementing persistence in a follow-up patch.
  if (auto it = widgets_.find(key); it != widgets_.end()) {
    // Move the existing holder out of `widgets_` and into
    // `pending_deletion_widgets_` before calling `DetachOuter()`, because
    // `RemoveFrame()` synchronously fires
    // `WebContentsObserver::FrameDeleted()`. Keeping ownership in
    // `pending_deletion_widgets_` ensures re-entrant teardown (such as
    // destroying the WebContents or the embedding frame) still finds and
    // destroys `old_holder` while its `owner_web_contents_` and `opener_rfh_`
    // are alive.
    base::WeakPtr<PersistentWidgetManager> self = weak_factory_.GetWeakPtr();
    base::WeakPtr<PersistentWidgetPageHolder> old_holder =
        it->second->GetWeakPtr();
    pending_deletion_widgets_.push_back(std::move(it->second));
    widgets_.erase(it);
    old_holder->DetachOuter();
    if (!self) {
      std::move(callback).Run(base::unexpected("No calling frame context."));
      return;
    }
    if (old_holder) {
      if (old_holder->IsWidgetProcessDead()) {
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE,
            base::BindOnce(&PersistentWidgetManager::DeletePendingWidgets,
                           weak_factory_.GetWeakPtr()));
      } else {
        PersistentWidgetPageHolder* old_holder_ptr = old_holder.get();
        ErasePendingWidgetsIf(
            [old_holder_ptr](PersistentWidgetPageHolder& candidate) {
              return &candidate == old_holder_ptr;
            });
      }
    }
    if (!self || !weak_rfh || !weak_rfh->IsRenderFrameLive() ||
        !weak_rfh->IsActive()) {
      std::move(callback).Run(base::unexpected("No calling frame context."));
      return;
    }
  }

  RenderFrameHostImpl* rfh = weak_rfh.get();
  auto new_holder = std::make_unique<PersistentWidgetPageHolder>(
      static_cast<WebContentsImpl&>(*web_contents()), validated_url, id, *rfh);
  PersistentWidgetPageHolder* holder = new_holder.get();
  widgets_[key] = std::move(new_holder);

  holder->Attach(rfh, std::move(remote_frame_interfaces), std::move(callback));
}

void PersistentWidgetManager::RenderFrameDeleted(
    RenderFrameHost* render_frame_host) {
  auto* rfh_impl = static_cast<RenderFrameHostImpl*>(render_frame_host);

  if (rfh_impl->GetProcess()->IsInitializedAndNotDead()) {
    ErasePendingWidgetsIf([rfh_impl](PersistentWidgetPageHolder& holder) {
      return holder.IsAttachedToDescendantOf(rfh_impl);
    });
    EraseWidgetsIf([rfh_impl](PersistentWidgetPageHolder& holder) {
      return holder.IsAttachedToDescendantOf(rfh_impl);
    });
    return;
  }

  // `rfh_impl`'s renderer process has terminated, so this is being called from
  // `RenderProcessHostImpl::ProcessDied()` via
  // `RenderFrameHostImpl::RenderProcessGone()`. Don't synchronously destroy a
  // widget FrameTree whose own process is dead:
  // - If `rfh_impl` is the widget's root, its `RenderProcessGone()` is still
  //   on the call stack and keeps using `rfh_impl` after this returns.
  // - If `rfh_impl` is (an ancestor of) the embedder, the embedder and the
  //   widget may share a RenderProcessHost since they are same-origin. The
  //   widget's frames may then be notified of the same process death later in
  //   the same `ProcessDied()` call, or may already be partway through
  //   handling it.
  // Instead, remove such holders from `widgets_` immediately and defer their
  // `FrameTree::Shutdown()` to a posted task. Holders that are already in
  // `pending_deletion_widgets_` are left for a posted task to destroy.
  //
  // A widget whose own process is still alive is not involved in this
  // `ProcessDied()` call, and is destroyed right away so that it doesn't
  // outlive the embedder's RenderFrame.
  DestroyOrDeferWidgetsIf([rfh_impl](PersistentWidgetPageHolder& holder) {
    return holder.IsAttachedToDescendantOf(rfh_impl) ||
           holder.frame_tree().root()->current_frame_host() == rfh_impl;
  });
}

void PersistentWidgetManager::FrameDeleted(FrameTreeNodeId frame_tree_node_id) {
  if (web_contents()->IsBeingDestroyed()) {
    // If the primary frame tree is shutting down, we need to destroy any
    // persistent widget frame trees now. We can't wait until
    // WebContentsDestroyed to do this, otherwise other WebContentsObservers
    // will see a confusing sequence of events. This is the same pattern as
    // GuestViewBase::FrameDeleted.
    RemoveAllWidgets();
    return;
  }
  ErasePendingWidgetsIf(
      [frame_tree_node_id](PersistentWidgetPageHolder& holder) {
        return holder.IsAttachedToDescendantOf(frame_tree_node_id);
      });
  EraseWidgetsIf([frame_tree_node_id](PersistentWidgetPageHolder& holder) {
    return holder.IsAttachedToDescendantOf(frame_tree_node_id);
  });
}

void PersistentWidgetManager::RenderFrameHostChanged(
    RenderFrameHost* old_host,
    RenderFrameHost* new_host) {
  if (!old_host) {
    return;
  }
  auto* old_host_impl = static_cast<RenderFrameHostImpl*>(old_host);
  // Eagerly destroy widgets hosted by `old_host` (or its descendants) before
  // `RenderFrameHostManager::UnloadOldFrame()` unloads or destroys `old_host`.
  // This prevents any widget from existing in a state where it doesn't have a
  // parent `RenderFrameHostImpl` (see
  // `PersistentWidgetPageHolder::GetProspectiveOuterDocument()` for context).
  // TODO(crbug.com/537818859): Preserve same-origin persistent widgets across
  // primary page navigations when implementing persistence in a follow-up
  // patch.
  ErasePendingWidgetsIf([old_host_impl](PersistentWidgetPageHolder& holder) {
    return holder.IsAttachedToDescendantOf(old_host_impl);
  });
  EraseWidgetsIf([old_host_impl](PersistentWidgetPageHolder& holder) {
    return holder.IsAttachedToDescendantOf(old_host_impl);
  });
}

void PersistentWidgetManager::PrimaryPageChanged(Page& page) {
  // TODO(crbug.com/537818859): Preserve same-origin persistent widgets across
  // navigations when implementing persistence in a follow-up patch.
  RemoveAllWidgets();
}

}  // namespace content
