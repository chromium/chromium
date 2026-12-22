// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_PERSISTENT_WIDGETS_PERSISTENT_WIDGET_PAGE_HOLDER_H_
#define CONTENT_BROWSER_PERSISTENT_WIDGETS_PERSISTENT_WIDGET_PAGE_HOLDER_H_

#include <string>

#include "base/functional/function_ref.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "content/browser/renderer_host/frame_tree.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/navigation_controller_delegate.h"
#include "content/common/content_export.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "third_party/blink/public/mojom/persistent_widgets/persistent_widgets.mojom.h"
#include "url/gurl.h"

namespace content {

class BackForwardCacheImpl;
class RenderFrameHostImpl;
class WebContentsImpl;

// Manages an inner FrameTree for a persistent widget (the <persistentwidget>
// HTML element).
class CONTENT_EXPORT PersistentWidgetPageHolder
    : public FrameTree::Delegate,
      public FrameTreeNode::Observer,
      public NavigationControllerDelegate {
 public:
  PersistentWidgetPageHolder(WebContentsImpl& owner_web_contents,
                             const GURL& initial_url,
                             const std::string& widget_id,
                             RenderFrameHostImpl& opener_rfh);
  ~PersistentWidgetPageHolder() override;

  FrameTree& frame_tree() { return frame_tree_; }

  base::WeakPtr<PersistentWidgetPageHolder> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

  void set_outer_frame_tree_node_id(FrameTreeNodeId outer_frame_tree_node_id);

  // Attaches this persistent widget's inner FrameTree to an embedder
  // placeholder frame (outer_placeholder_rfh).
  void Attach(
      RenderFrameHostImpl* outer_placeholder_rfh,
      blink::mojom::RemoteFrameInterfacesFromRendererPtr
          remote_frame_interfaces,
      blink::mojom::PersistentWidgetManager::GetOrCreatePersistentWidgetCallback
          callback);

  // Detaches the widget from its outer embedder FrameTreeNode, notifies the
  // renderer's placeholder RemoteFrame to detach, and clears the view on the
  // CrossProcessFrameConnector.
  void DetachOuter();

  // Called when the outer delegate FrameTreeNode is being destroyed. Forgets
  // it, and disconnects and deletes the outer delegate proxy that represents
  // the widget in the embedder's process.
  void ClearOuterDelegateFrameTreeNode();

  // Asks the owning PersistentWidgetManager to destroy this widget. `this` may
  // be deleted synchronously, so it must not be used after this call.
  void Destroy();
  // Returns true if the widget's main frame is in a renderer process that has
  // terminated or was never launched.
  bool IsWidgetProcessDead();

  bool IsAttachedToDescendantOf(RenderFrameHostImpl* ancestor) const;
  bool IsAttachedToDescendantOf(FrameTreeNodeId ancestor_ftn_id) const;

  // FrameTreeNode::Observer implementation.
  void OnFrameTreeNodeDestroyed(FrameTreeNode* node) override;

  // FrameTree::Delegate implementation.
  void LoadingStateChanged(LoadingState new_state) override {}
  void DidStartLoading(FrameTreeNode* frame_tree_node) override {}
  void DidStopLoading() override {}
  bool IsHidden() override;
  FrameTreeNodeId GetOuterDelegateFrameTreeNodeId() override;
  RenderFrameHostImpl* GetProspectiveOuterDocument() override;
  FrameTree* LoadingTree() override;
  void SetFocusedFrame(FrameTreeNode* node, SiteInstanceGroup* source) override;
  FrameTree* GetOwnedDocumentPictureInPictureFrameTree() override;
  FrameTree* GetDocumentPictureInPictureOpenerFrameTree() override;
  bool OnRenderFrameProxyVisibilityChanged(
      RenderFrameProxyHost* render_frame_proxy_host,
      blink::mojom::FrameVisibility visibility) override;
  PrerenderHostId GetPrerenderHostId() override;

  // NavigationControllerDelegate implementation.
  BackForwardCacheImpl& GetBackForwardCache() override;
  void NotifyNavigationStateChangedFromController(
      InvalidateTypes changed_flags) override {}
  void NotifyBeforeFormRepostWarningShow() override {}
  void NotifyNavigationEntryCommitted(
      const LoadCommittedDetails& load_details) override {}
  void NotifyNavigationEntryChanged(
      const EntryChangedDetails& change_details) override {}
  void NotifyNavigationListPruned(
      const PrunedDetails& pruned_details) override {}
  void NotifyNavigationEntriesDeleted() override {}
  bool ActivateAndShowRepostFormWarningDialog() override;
  bool ShouldPreserveAbortedURLs() override;
  void UpdateOverridingUserAgent() override {}
#if BUILDFLAG(IS_ANDROID)
  scoped_refptr<viz::RasterContextProvider> GetRasterContextProvider() override;
  gfx::ColorSpace GetOutputColorSpace(gfx::ContentColorUsage color_usage,
                                      bool needs_alpha) override;
#endif

 private:
  bool IsAttachedToAncestorMatching(
      base::FunctionRef<bool(RenderFrameHostImpl*)> predicate) const;

  // Detaches the widget's view from the CrossProcessFrameConnector of the
  // outer delegate proxy for `outer_node` (telling the renderer's RemoteFrame
  // to detach first if `notify_renderer` is true) and deletes that proxy.
  void DisconnectOuterDelegateProxy(FrameTreeNode* outer_node,
                                    bool notify_renderer);

  // The WebContents that owns the PersistentWidgetManager which in turn
  // owns this holder. Used as the delegate for `frame_tree_` and for querying
  // visibility, focus, and back/forward cache state.
  const raw_ref<WebContentsImpl> owner_web_contents_;

  // The URL of the persistent widget from the src attribute of the
  // <persistentwidget> element. Used for the initial navigation of the inner
  // frame tree.
  GURL initial_url_;

  // The identifier of the persistent widget from the id attribute of the
  // <persistentwidget> element.
  std::string widget_id_;

  // The ID of `outer_delegate_frame_tree_node_`, the embedder placeholder frame
  // in the outer FrameTree.
  FrameTreeNodeId outer_frame_tree_node_id_;

  // The placeholder FrameTreeNode in the outer (embedder) FrameTree that hosts
  // this persistent widget.
  raw_ptr<FrameTreeNode> outer_delegate_frame_tree_node_ = nullptr;

  // A weak pointer to the RenderFrameHostImpl that created or most recently
  // attached this persistent widget.
  base::WeakPtr<RenderFrameHostImpl> opener_rfh_;

  // The inner FrameTree for the persistent widget.
  FrameTree frame_tree_;

  base::WeakPtrFactory<PersistentWidgetPageHolder> weak_factory_{this};
};

}  // namespace content

#endif  // CONTENT_BROWSER_PERSISTENT_WIDGETS_PERSISTENT_WIDGET_PAGE_HOLDER_H_
