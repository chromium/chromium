// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/persistent_widgets/persistent_widget_page_holder.h"

#include "base/check.h"
#include "base/feature_list.h"
#include "base/notreached.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "content/browser/back_forward_cache/back_forward_cache_impl.h"
#include "content/browser/persistent_widgets/persistent_widget_manager.h"
#include "content/browser/renderer_host/cross_process_frame_connector.h"
#include "content/browser/renderer_host/frame_tree.h"
#include "content/browser/renderer_host/navigator.h"
#include "content/browser/renderer_host/policy_container_host.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_frame_proxy_host.h"
#include "content/browser/renderer_host/render_view_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_view_child_frame.h"
#include "content/browser/site_instance_impl.h"
#include "content/browser/url_info.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/public/browser/initiator_navigation_state.h"
#include "content/public/browser/site_instance.h"
#include "content/public/common/referrer.h"
#include "services/network/public/mojom/referrer_policy.mojom-shared.h"
#include "services/network/public/mojom/source_location.mojom.h"
#include "third_party/blink/public/common/features.h"
#include "ui/base/page_transition_types.h"

#if BUILDFLAG(IS_ANDROID)
#include "components/viz/common/gpu/raster_context_provider.h"
#include "ui/gfx/color_space.h"
#endif

namespace content {

PersistentWidgetPageHolder::PersistentWidgetPageHolder(
    WebContentsImpl& owner_web_contents,
    const GURL& initial_url,
    const std::string& widget_id,
    RenderFrameHostImpl& opener_rfh)
    : owner_web_contents_(owner_web_contents),
      initial_url_(initial_url),
      widget_id_(widget_id),
      opener_rfh_(opener_rfh.GetWeakPtr()),
      frame_tree_(owner_web_contents.GetBrowserContext(),
                  /*delegate=*/this,
                  /*navigation_controller_delegate=*/this,
                  /*navigator_delegate=*/&owner_web_contents,
                  /*render_frame_delegate=*/&owner_web_contents,
                  /*render_view_delegate=*/&owner_web_contents,
                  /*render_widget_delegate=*/&owner_web_contents,
                  /*manager_delegate=*/&owner_web_contents,
                  /*page_delegate=*/&owner_web_contents,
                  FrameTree::Type::kPersistentWidget) {
  CHECK(base::FeatureList::IsEnabled(blink::features::kPersistentWidgetAPI));
  // Having a separate SiteInstance from the embedder is necessary in order for
  // the persistent widget to have its own lifetime. Derive the
  // StoragePartitionConfig and WebExposedIsolationInfo from the embedder's
  // SiteInstance so that the widget stays in the same storage partition and
  // isolation state.
  CHECK(initial_url.is_valid());
  SiteInstanceImpl* opener_site_instance = opener_rfh.GetSiteInstance();
  scoped_refptr<SiteInstanceImpl> site_instance =
      SiteInstanceImpl::CreateForUrlInfo(
          owner_web_contents.GetBrowserContext(),
          UrlInfo(UrlInfoInit(initial_url)
                      .WithStoragePartitionConfig(
                          opener_site_instance->GetSecurityPrincipal()
                              .GetStoragePartitionConfig())
                      .WithWebExposedIsolationInfo(
                          opener_site_instance->GetWebExposedIsolationInfo())),
          /*is_guest=*/opener_site_instance->GetSecurityPrincipal().IsGuest(),
          /*is_fenced=*/false,
          /*is_fixed_storage_partition=*/
          opener_site_instance->IsFixedStoragePartition());

  blink::FramePolicy frame_policy;
  frame_policy.sandbox_flags = opener_rfh.active_sandbox_flags();
  // TODO(crbug.com/537818859): Inherit and validate PermissionsPolicy from
  // `opener_rfh` in a follow-up CL so a <persistentwidget> cannot bypass its
  // embedder's Permissions-Policy header or container policy restrictions.
  frame_tree_.Init(site_instance.get(),
                   /*renderer_initiated_creation=*/false,
                   /*main_frame_name=*/"",
                   /*opener_for_origin=*/nullptr, frame_policy,
                   /*devtools_frame_token=*/base::UnguessableToken::Create());
  // `FrameTree::Init()` only applies `frame_policy` to the initial empty
  // document. Also make it the root's pending frame policy, which is what
  // navigations commit, so that the sandbox flags inherited from the embedder
  // are kept when the widget navigates.
  frame_tree_.root()->SetPendingFramePolicy(frame_policy);

  // Notify WebContentsObservers (via RenderFrameHostChanged) that the widget's
  // initial root RenderFrameHost has been created and fully initialized.
  // FrameTree::Init does not call this automatically because it expects the
  // view and manager to be set up first.
  owner_web_contents.NotifySwappedFromRenderManager(
      /*old_frame=*/nullptr,
      frame_tree_.root()->render_manager()->current_frame_host());
}

PersistentWidgetPageHolder::~PersistentWidgetPageHolder() {
  DetachOuter();
  frame_tree_.Shutdown();
}

void PersistentWidgetPageHolder::set_outer_frame_tree_node_id(
    FrameTreeNodeId outer_frame_tree_node_id) {
  outer_frame_tree_node_id_ = outer_frame_tree_node_id;
}

void PersistentWidgetPageHolder::Attach(
    RenderFrameHostImpl* outer_placeholder_rfh,
    blink::mojom::RemoteFrameInterfacesFromRendererPtr remote_frame_interfaces,
    blink::mojom::PersistentWidgetManager::GetOrCreatePersistentWidgetCallback
        callback) {
  CHECK(outer_placeholder_rfh);
  CHECK(remote_frame_interfaces);
  opener_rfh_ = outer_placeholder_rfh->GetWeakPtr();

  // Create a dummy outer delegate node to serve as a placeholder in the
  // embedder's FrameTree for our inner FrameTree.
  outer_delegate_frame_tree_node_ =
      outer_placeholder_rfh->frame_tree()->CreateDelegateFrameTreeNode(
          outer_placeholder_rfh,
          blink::FrameOwnerElementType::kPersistentwidget);
  outer_delegate_frame_tree_node_->AddObserver(this);

  // Record the ID of the outer dummy FrameTreeNode and link its RenderFrameHost
  // to the root FrameTreeNode of our inner FrameTree. This establishes the
  // inner/outer FrameTree relationship in the browser process.
  set_outer_frame_tree_node_id(
      outer_delegate_frame_tree_node_->frame_tree_node_id());
  RenderFrameProxyHost* proxy_host = frame_tree_.ConnectOuterDelegateProxy(
      outer_delegate_frame_tree_node_, outer_placeholder_rfh,
      std::move(remote_frame_interfaces));

  FrameTreeNode* inner_root = frame_tree_.root();
  // Send the reply containing `frame_token` and `devtools_frame_token` before
  // sending any IPCs on `proxy_host`'s associated RemoteFrame interface (such
  // as PropagateEmbeddingTokenToParentFrame or SetFrameSinkId), so that the
  // renderer binds the RemoteFrame receiver before those associated messages
  // arrive on the pipe.
  std::move(callback).Run(blink::mojom::PersistentWidgetAttachInfo::New(
      proxy_host->GetFrameToken(),
      inner_root->current_frame_host()->devtools_frame_token()));

  inner_root->current_frame_host()->PropagateEmbeddingTokenToParentFrame();

  if (!frame_tree_.InitRenderViewForInnerFrameTree() || !opener_rfh_) {
    return;
  }

  base::TimeTicks now = base::TimeTicks::Now();
  RenderFrameHostImpl* initiator_rfh = opener_rfh_.get();
  GURL validated_url = initial_url_;
  if (initiator_rfh->GetSiteInstance()->GetProcess()->FilterURL(
          /*empty_allowed=*/false, &validated_url) !=
      RenderProcessHost::FilterURLResult::kAllowed) {
    return;
  }
  network::mojom::ReferrerPolicy referrer_policy =
      initiator_rfh->policy_container_host()
          ? initiator_rfh->policy_container_host()->policies().referrer_policy
          : network::mojom::ReferrerPolicy::kDefault;
  Referrer referrer = Referrer::SanitizeForRequest(
      validated_url,
      Referrer(initiator_rfh->GetLastCommittedURL(), referrer_policy));
  inner_root->navigator().NavigateFromFrameProxy(
      /*render_frame_host=*/inner_root->current_frame_host(),
      /*url=*/validated_url,
      /*initiator_frame_token=*/&initiator_rfh->GetFrameToken(),
      /*initiator_process_id=*/initiator_rfh->GetProcess()->GetID(),
      /*initiator_origin=*/initiator_rfh->GetLastCommittedOrigin(),
      // initiator_base_url must be std::nullopt for any navigation URL
      // that is not about:blank or about:srcdoc.
      /*initiator_base_url=*/std::nullopt,
      /*initiator_navigation_state=*/
      initiator_rfh->GetCurrentInitiatorNavigationState(), referrer,
      ui::PAGE_TRANSITION_LINK,
      /*should_replace_current_entry=*/true,
      /*download_policy=*/blink::NavigationDownloadPolicy(),
      /*method=*/"GET",
      /*post_body=*/nullptr,
      /*extra_headers=*/"",
      /*blob_url_loader_factory=*/nullptr,
      // TODO(crbug.com/537818859): Set source_location to the
      // <persistentwidget> element from the embedding renderer.
      /*source_location=*/network::mojom::SourceLocation::New(),
      /*has_user_gesture=*/false,
      /*is_form_submission=*/false,
      /*started_by_ad=*/false,
      /*actual_navigation_start_time=*/now,
      /*navigation_start_time=*/now,
      /*is_embedder_initiated_fenced_frame_navigation=*/false,
      /*is_container_initiated=*/false,
      /*has_rel_opener=*/false);
}

void PersistentWidgetPageHolder::OnFrameTreeNodeDestroyed(FrameTreeNode* node) {
  if (outer_delegate_frame_tree_node_ == node) {
    outer_delegate_frame_tree_node_ = nullptr;
    outer_frame_tree_node_id_ = FrameTreeNodeId();
  }
}

void PersistentWidgetPageHolder::DisconnectOuterDelegateProxy(
    FrameTreeNode* outer_node,
    bool notify_renderer) {
  FrameTreeNode* inner_root = frame_tree_.root();
  if (!inner_root || !inner_root->current_frame_host() ||
      !outer_node->current_frame_host()) {
    return;
  }
  SiteInstanceGroup* outer_group =
      outer_node->current_frame_host()->GetSiteInstance()->group();
  BrowsingContextState* browsing_context_state =
      inner_root->current_frame_host()->browsing_context_state().get();
  RenderFrameProxyHost* proxy_host =
      browsing_context_state->GetRenderFrameProxyHost(
          outer_group,
          BrowsingContextState::ProxyAccessMode::kAllowOuterDelegate);
  if (!proxy_host) {
    return;
  }
  if (notify_renderer && proxy_host->GetProcess()->IsInitializedAndNotDead() &&
      proxy_host->is_render_frame_proxy_live()) {
    proxy_host->GetAssociatedRemoteFrame()->DetachAndDispose();
  }
  if (proxy_host->cross_process_frame_connector()) {
    proxy_host->cross_process_frame_connector()->SetView(
        nullptr, /*allow_paint_holding=*/false);
  }
  browsing_context_state->DeleteRenderFrameProxyHost(
      outer_group, BrowsingContextState::ProxyAccessMode::kAllowOuterDelegate);
}

void PersistentWidgetPageHolder::DetachOuter() {
  if (outer_delegate_frame_tree_node_) {
    outer_delegate_frame_tree_node_->RemoveObserver(this);
    FrameTreeNode* doomed_node = outer_delegate_frame_tree_node_;
    outer_delegate_frame_tree_node_ = nullptr;
    DisconnectOuterDelegateProxy(doomed_node, /*notify_renderer=*/true);
    outer_frame_tree_node_id_ = FrameTreeNodeId();
    if (doomed_node->current_frame_host()) {
      doomed_node->current_frame_host()->set_inner_tree_main_frame_tree_node_id(
          FrameTreeNodeId());
    }
    doomed_node->render_manager()->set_detach_inner_delegate_complete();
    if (RenderFrameHostImpl* parent = doomed_node->parent()) {
      if (parent->frame_tree()) {
        parent->frame_tree()->RemoveFrame(doomed_node);
      }
    }
  } else {
    outer_frame_tree_node_id_ = FrameTreeNodeId();
  }
}

void PersistentWidgetPageHolder::ClearOuterDelegateFrameTreeNode() {
  if (outer_delegate_frame_tree_node_) {
    FrameTreeNode* outer_node = outer_delegate_frame_tree_node_;
    outer_node->RemoveObserver(this);
    outer_delegate_frame_tree_node_ = nullptr;
    // Once `outer_frame_tree_node_id_` is cleared below, the widget's root is
    // no longer the main frame of an inner delegate, which the outer delegate
    // proxy's RemoteFrameHost message handlers CHECK. Delete the proxy so that
    // the embedder's renderer can't reach them anymore, after detaching the
    // widget's view from the proxy's CrossProcessFrameConnector.
    DisconnectOuterDelegateProxy(outer_node, /*notify_renderer=*/false);
  }
  outer_frame_tree_node_id_ = FrameTreeNodeId();
}

void PersistentWidgetPageHolder::Destroy() {
  auto* manager =
      PersistentWidgetManager::FromWebContents(&*owner_web_contents_);
  CHECK(manager);
  manager->DestroyWidget(this);
}

bool PersistentWidgetPageHolder::IsAttachedToAncestorMatching(
    base::FunctionRef<bool(RenderFrameHostImpl*)> predicate) const {
  RenderFrameHostImpl* parent = outer_delegate_frame_tree_node_
                                    ? outer_delegate_frame_tree_node_->parent()
                                    : opener_rfh_.get();
  for (RenderFrameHostImpl* current = parent; current;
       current = current->GetParent()) {
    if (predicate(current)) {
      return true;
    }
  }
  return false;
}

bool PersistentWidgetPageHolder::IsAttachedToDescendantOf(
    RenderFrameHostImpl* ancestor) const {
  return IsAttachedToAncestorMatching(
      [ancestor](RenderFrameHostImpl* current) { return current == ancestor; });
}

bool PersistentWidgetPageHolder::IsAttachedToDescendantOf(
    FrameTreeNodeId ancestor_ftn_id) const {
  return IsAttachedToAncestorMatching(
      [ancestor_ftn_id](RenderFrameHostImpl* current) {
        return current->GetFrameTreeNodeId() == ancestor_ftn_id;
      });
}

bool PersistentWidgetPageHolder::IsWidgetProcessDead() {
  RenderFrameHostImpl* widget_rfh = frame_tree_.root()->current_frame_host();
  return widget_rfh && !widget_rfh->GetProcess()->IsInitializedAndNotDead();
}

bool PersistentWidgetPageHolder::IsHidden() {
  return owner_web_contents_->IsHidden();
}

FrameTreeNodeId PersistentWidgetPageHolder::GetOuterDelegateFrameTreeNodeId() {
  return outer_frame_tree_node_id_;
}

RenderFrameHostImpl* PersistentWidgetPageHolder::GetProspectiveOuterDocument() {
  // While attached to an outer delegate FrameTreeNode, return its parent.
  if (outer_frame_tree_node_id_) {
    FrameTreeNode* outer_node =
        FrameTreeNode::GloballyFindByID(outer_frame_tree_node_id_);
    if (outer_node && outer_node->parent()) {
      return outer_node->parent();
    }
  }
  // During construction (in `frame_tree_.Init()` before `Attach()`) or during
  // teardown (after `DetachOuter()` in `~PersistentWidgetPageHolder()`), fall
  // back to `opener_rfh_`. This must always return a non-null
  // `RenderFrameHostImpl` so `RenderFrameHostImpl::IsOutermostMainFrame()`
  // never flips from `false` to `true`, which would hit a `CHECK` in
  // `RenderProcessHostImpl::UnregisterRenderFrameHost()`.
  CHECK(opener_rfh_);
  return opener_rfh_.get();
}

FrameTree* PersistentWidgetPageHolder::LoadingTree() {
  return &frame_tree_;
}

void PersistentWidgetPageHolder::SetFocusedFrame(FrameTreeNode* node,
                                                 SiteInstanceGroup* source) {
  owner_web_contents_->SetFocusedFrame(node, source);
}

FrameTree*
PersistentWidgetPageHolder::GetOwnedDocumentPictureInPictureFrameTree() {
  return nullptr;
}

FrameTree*
PersistentWidgetPageHolder::GetDocumentPictureInPictureOpenerFrameTree() {
  return nullptr;
}

bool PersistentWidgetPageHolder::OnRenderFrameProxyVisibilityChanged(
    RenderFrameProxyHost* render_frame_proxy_host,
    blink::mojom::FrameVisibility visibility) {
  return false;
}

PrerenderHostId PersistentWidgetPageHolder::GetPrerenderHostId() {
  return PrerenderHostId();
}

BackForwardCacheImpl& PersistentWidgetPageHolder::GetBackForwardCache() {
  return owner_web_contents_->GetController().GetBackForwardCache();
}

bool PersistentWidgetPageHolder::ActivateAndShowRepostFormWarningDialog() {
  // Persistent widgets cannot show the form repost dialog.
  return false;
}

bool PersistentWidgetPageHolder::ShouldPreserveAbortedURLs() {
  return false;
}

#if BUILDFLAG(IS_ANDROID)
scoped_refptr<viz::RasterContextProvider>
PersistentWidgetPageHolder::GetRasterContextProvider() {
  return owner_web_contents_->GetRasterContextProvider();
}

gfx::ColorSpace PersistentWidgetPageHolder::GetOutputColorSpace(
    gfx::ContentColorUsage color_usage,
    bool needs_alpha) {
  return owner_web_contents_->GetOutputColorSpace(color_usage, needs_alpha);
}
#endif

}  // namespace content
