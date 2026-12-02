// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/browsing_context_state.h"

#include <tuple>
#include <utility>

#include "base/memory/ptr_util.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_view_host_impl.h"
#include "content/browser/site_instance_impl.h"
#include "content/common/content_navigation_policy.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy_declaration.h"
#include "services/network/public/cpp/web_sandbox_flags.h"
#include "services/network/public/mojom/web_sandbox_flags.mojom.h"
#include "third_party/perfetto/include/perfetto/tracing/track.h"

namespace features {
BASE_FEATURE(kNewBrowsingContextStateOnBrowsingContextGroupSwap,
             base::FEATURE_DISABLED_BY_DEFAULT);

BrowsingContextStateImplementationType GetBrowsingContextMode() {
  if (base::FeatureList::IsEnabled(
          kNewBrowsingContextStateOnBrowsingContextGroupSwap)) {
    return BrowsingContextStateImplementationType::
        kSwapForCrossBrowsingInstanceNavigations;
  }

  return BrowsingContextStateImplementationType::
      kLegacyOneToOneWithFrameTreeNode;
}
}  // namespace features

namespace content {

using perfetto::protos::pbzero::ChromeTrackEvent;

BrowsingContextState::BrowsingContextState(
    blink::mojom::FrameReplicationStatePtr replication_state,
    RenderFrameHostImpl* parent,
    std::optional<BrowsingInstanceId> browsing_instance_id)
    : replication_state_(std::move(replication_state)),
      parent_(parent),
      browsing_instance_id_(browsing_instance_id) {
  TRACE_EVENT_BEGIN(
      "navigation.debug", "BrowsingContextState",
      perfetto::NamedTrack::FromPointer("BrowsingContextState", this),
      "browsing_context_state_when_created", this);
}

BrowsingContextState::~BrowsingContextState() {
  TRACE_EVENT_END("navigation.debug", perfetto::NamedTrack::FromPointer(
                                          "BrowsingContextState", this));
  CHECK(proxy_hosts_.empty());
}

RenderFrameProxyHost* BrowsingContextState::GetRenderFrameProxyHost(
    SiteInstanceGroup* site_instance_group,
    ProxyAccessMode proxy_access_mode) const {
  TRACE_EVENT_BEGIN("navigation.debug",
                    "BrowsingContextState::GetRenderFrameProxyHost",
                    ChromeTrackEvent::kBrowsingContextState, this,
                    ChromeTrackEvent::kSiteInstanceGroup, site_instance_group);
  auto* proxy =
      GetRenderFrameProxyHostImpl(site_instance_group, proxy_access_mode);
  TRACE_EVENT_END("navigation.debug", ChromeTrackEvent::kRenderFrameProxyHost,
                  proxy);
  return proxy;
}

RenderFrameProxyHost* BrowsingContextState::GetRenderFrameProxyHostImpl(
    SiteInstanceGroup* site_instance_group,
    ProxyAccessMode proxy_access_mode) const {
  if (features::GetBrowsingContextMode() ==
          features::BrowsingContextStateImplementationType::
              kSwapForCrossBrowsingInstanceNavigations &&
      proxy_access_mode == ProxyAccessMode::kRegular) {
    // CHECK to verify that the proxy is being accessed from the correct
    // BrowsingContextState. As both BrowsingContextState (in non-legacy mode)
    // and RenderFrameProxyHost (via SiteInstance) are tied to a given
    // BrowsingInstance, the browsing_instance_id of the BrowsingContextState
    // (in the non-legacy mode) and of the SiteInstanceGroup should match. If
    // they do not, the code calling this method has likely chosen the wrong
    // BrowsingContextState (e.g. one from the current RenderFrameHost rather
    // than from speculative or vice versa) – as this can lead to various
    // unpredictable bugs in proxy management logic, we want to crash the
    // browser here when this condition fails.
    //
    // Note: Outer delegates are an exception, and when we're expecting to
    // interact with one, we should pass in the proper `proxy_access_mode` to
    // not end up in this condition.
    CHECK_EQ(browsing_instance_id_.value(),
             site_instance_group->browsing_instance_id());
  }
  auto it = proxy_hosts_.find(site_instance_group->GetId());
  if (it != proxy_hosts_.end()) {
    return it->second.get();
  }
  return nullptr;
}

void BrowsingContextState::DeleteRenderFrameProxyHost(
    SiteInstanceGroup* site_instance_group,
    ProxyAccessMode proxy_access_mode) {
  if (features::GetBrowsingContextMode() ==
          features::BrowsingContextStateImplementationType::
              kSwapForCrossBrowsingInstanceNavigations &&
      proxy_access_mode == ProxyAccessMode::kRegular) {
    // See comments in GetRenderFrameProxyHost for why this check is needed.
    CHECK_EQ(browsing_instance_id_.value(),
             site_instance_group->browsing_instance_id());
  }
  TRACE_EVENT("navigation", "BrowsingContextState::DeleteRenderFrameProxyHost",
              ChromeTrackEvent::kBrowsingContextState, this,
              ChromeTrackEvent::kSiteInstanceGroup, site_instance_group);
  site_instance_group->RemoveObserver(this);
  // Extract the proxy before destroying it, so that a re-entrant
  // `DeleteRenderFrameProxyHost()` from `~RenderFrameProxyHost()` sees a
  // consistent `proxy_hosts_`.
  std::ignore = proxy_hosts_.extract(site_instance_group->GetId());
}

RenderFrameProxyHost* BrowsingContextState::CreateRenderFrameProxyHost(
    SiteInstanceGroup* site_instance_group,
    const scoped_refptr<RenderViewHostImpl>& rvh,
    FrameTreeNode* frame_tree_node,
    ProxyAccessMode proxy_access_mode,
    const blink::RemoteFrameToken& frame_token) {
  TRACE_EVENT_BEGIN(
      "navigation", "BrowsingContextState::CreateRenderFrameProxyHost",
      ChromeTrackEvent::kBrowsingContextState, this,
      ChromeTrackEvent::kSiteInstanceGroup, site_instance_group,
      ChromeTrackEvent::kRenderViewHost, rvh ? rvh.get() : nullptr,
      ChromeTrackEvent::kFrameTreeNodeInfo, frame_tree_node);

  if (features::GetBrowsingContextMode() ==
      features::BrowsingContextStateImplementationType::
          kLegacyOneToOneWithFrameTreeNode) {
    CHECK_EQ(this,
             frame_tree_node->current_frame_host()->browsing_context_state(),
             base::NotFatalUntil::M152);
  }

  if (features::GetBrowsingContextMode() ==
          features::BrowsingContextStateImplementationType::
              kSwapForCrossBrowsingInstanceNavigations &&
      proxy_access_mode == ProxyAccessMode::kRegular) {
    // See comments in GetRenderFrameProxyHost for why this check is needed.
    CHECK_EQ(browsing_instance_id_.value(),
             site_instance_group->browsing_instance_id());
  }

  auto site_instance_group_id = site_instance_group->GetId();
  CHECK(proxy_hosts_.find(site_instance_group_id) == proxy_hosts_.end())
      << "A proxy already existed for this SiteInstanceGroup.";
  RenderFrameProxyHost* proxy_host = new RenderFrameProxyHost(
      site_instance_group, std::move(rvh), frame_tree_node, frame_token);
  proxy_hosts_[site_instance_group_id] = base::WrapUnique(proxy_host);
  site_instance_group->AddObserver(this);

  TRACE_EVENT_END("navigation", ChromeTrackEvent::kRenderFrameProxyHost,
                  proxy_host);
  return proxy_host;
}

RenderFrameProxyHost* BrowsingContextState::CreateOuterDelegateProxy(
    SiteInstanceGroup* outer_contents_site_instance_group,
    FrameTreeNode* frame_tree_node,
    const blink::RemoteFrameToken& frame_token) {
  // We only get here when Delegate for this manager is an inner delegate.
  return CreateRenderFrameProxyHost(outer_contents_site_instance_group,
                                    /*rvh=*/nullptr, frame_tree_node,
                                    ProxyAccessMode::kAllowOuterDelegate,
                                    frame_token);
}

size_t BrowsingContextState::GetProxyCount() {
  return proxy_hosts_.size();
}

bool BrowsingContextState::UpdateFramePolicyHeaders(
    network::mojom::WebSandboxFlags sandbox_flags,
    const network::ParsedPermissionsPolicy& parsed_header) {
  bool changed = false;
  if (replication_state_->permissions_policy_header != parsed_header) {
    replication_state_->permissions_policy_header = parsed_header;
    changed = true;
  }
  // TODO(iclelland): Kill the renderer if sandbox flags is not a subset of the
  // currently effective sandbox flags from the frame. https://crbug.com/740556
  network::mojom::WebSandboxFlags updated_flags =
      sandbox_flags | replication_state_->frame_policy.sandbox_flags;
  if (replication_state_->active_sandbox_flags != updated_flags) {
    replication_state_->active_sandbox_flags = updated_flags;
    changed = true;
  }
  // Notify any proxies if the policies have been changed.
  if (changed) {
    TRACE_EVENT("navigation",
                "BrowsingContextState::UpdateFramePolicyHeaders broadcast");
    ExecuteRemoteFramesBroadcastMethod(
        [this](RenderFrameProxyHost* proxy) {
          proxy->GetAssociatedRemoteFrame()->DidSetFramePolicyHeaders(
              replication_state_->active_sandbox_flags,
              replication_state_->permissions_policy_header);
        },
        /*group_to_skip=*/nullptr, /*outer_delegate_proxy=*/nullptr);
  }
  return changed;
}

bool BrowsingContextState::CommitFramePolicy(
    const blink::FramePolicy& new_frame_policy) {
  // Documents create iframes, iframes host new documents. Both are associated
  // with sandbox flags. They are required to be stricter or equal to their
  // owner when they change, as we go down.
  // TODO(crbug.com/40202483). Enforce the invariant mentioned above,
  // once the interactions with fenced frame has been tested and clarified.

  bool did_change_flags = new_frame_policy.sandbox_flags !=
                          replication_state_->frame_policy.sandbox_flags;
  bool did_change_container_policy =
      new_frame_policy.container_policy !=
      replication_state_->frame_policy.container_policy;
  bool did_change_required_document_policy =
      new_frame_policy.required_document_policy !=
      replication_state_->frame_policy.required_document_policy;

  if (did_change_flags) {
    replication_state_->frame_policy.sandbox_flags =
        new_frame_policy.sandbox_flags;
  }
  if (did_change_container_policy) {
    replication_state_->frame_policy.container_policy =
        new_frame_policy.container_policy;
  }
  if (did_change_required_document_policy) {
    replication_state_->frame_policy.required_document_policy =
        new_frame_policy.required_document_policy;
  }

  UpdateFramePolicyHeaders(new_frame_policy.sandbox_flags,
                           replication_state_->permissions_policy_header);
  return did_change_flags || did_change_container_policy ||
         did_change_required_document_policy;
}

void BrowsingContextState::SetFrameName(const std::string& name,
                                        const std::string& unique_name) {
  if (name == replication_state_->name) {
    // |unique_name| shouldn't change unless |name| changes.
    // TODO(crbug.com/545190061): CHECK-exclusion: Convert to a CHECK once we
    // are confident it won't be triggered.
    DCHECK_EQ(unique_name, replication_state_->unique_name);
    return;
  }

  if (parent_) {
    // Non-main frames should have a non-empty unique name.
    CHECK(!unique_name.empty(), base::NotFatalUntil::M152);
  } else {
    // Unique name of main frames should always stay empty.
    CHECK(unique_name.empty(), base::NotFatalUntil::M152);
  }

  // Note the unique name should only be able to change before the first real
  // load is committed, but that's not strongly enforced here.
  {
    TRACE_EVENT("navigation", "BrowsingContextState::SetFrameName broadcast",
                "name", name, "unique_name", unique_name);
    ExecuteRemoteFramesBroadcastMethod(
        [&name, &unique_name](RenderFrameProxyHost* proxy) {
          proxy->GetAssociatedRemoteFrame()->SetReplicatedName(name,
                                                               unique_name);
        },
        /*group_to_skip=*/nullptr, /*outer_delegate_proxy=*/nullptr);
  }
  replication_state_->unique_name = unique_name;
  replication_state_->name = name;
}

void BrowsingContextState::SetCurrentOrigin(
    const url::Origin& origin,
    bool is_potentially_trustworthy_unique_origin) {
  if (origin.IsSameOriginWith(replication_state_->origin) &&
      replication_state_->has_potentially_trustworthy_unique_origin ==
          is_potentially_trustworthy_unique_origin) {
    return;
  }

  {
    TRACE_EVENT("navigation",
                "BrowsingContextState::SetCurrentOrigin broadcast", "origin",
                origin);
    ExecuteRemoteFramesBroadcastMethod(
        [&origin, is_potentially_trustworthy_unique_origin](
            RenderFrameProxyHost* proxy) {
          proxy->GetAssociatedRemoteFrame()->SetReplicatedOrigin(
              origin, is_potentially_trustworthy_unique_origin);
        },
        /*group_to_skip=*/nullptr, /*outer_delegate_proxy=*/nullptr);
  }

  replication_state_->origin = origin;
  replication_state_->has_potentially_trustworthy_unique_origin =
      is_potentially_trustworthy_unique_origin;
}

void BrowsingContextState::SetInsecureRequestPolicy(
    blink::mojom::InsecureRequestPolicy policy) {
  if (policy == replication_state_->insecure_request_policy)
    return;
  {
    TRACE_EVENT("navigation",
                "BrowsingContextState::SetInsecureRequestPolicy broadcast");
    ExecuteRemoteFramesBroadcastMethod(
        [policy](RenderFrameProxyHost* proxy) {
          proxy->GetAssociatedRemoteFrame()->EnforceInsecureRequestPolicy(
              policy);
        },
        /*group_to_skip=*/nullptr, /*outer_delegate_proxy=*/nullptr);
  }
  replication_state_->insecure_request_policy = policy;
}

void BrowsingContextState::SetInsecureNavigationsSet(
    const std::vector<uint32_t>& insecure_navigations_set) {
  CHECK(std::is_sorted(insecure_navigations_set.begin(),
                       insecure_navigations_set.end()),
        base::NotFatalUntil::M152);
  if (insecure_navigations_set == replication_state_->insecure_navigations_set)
    return;
  {
    TRACE_EVENT("navigation",
                "BrowsingContextState::SetInsecureNavigationsSet broadcast");
    ExecuteRemoteFramesBroadcastMethod(
        [&insecure_navigations_set](RenderFrameProxyHost* proxy) {
          proxy->GetAssociatedRemoteFrame()->EnforceInsecureNavigationsSet(
              insecure_navigations_set);
        },
        /*group_to_skip=*/nullptr, /*outer_delegate_proxy=*/nullptr);
  }
  replication_state_->insecure_navigations_set = insecure_navigations_set;
}

void BrowsingContextState::OnSetHadStickyUserActivationBeforeNavigation(
    bool value) {
  {
    TRACE_EVENT("navigation",
                "BrowsingContextState::"
                "OnSetHadStickyUserActivationBeforeNavigation broadcast",
                "value", value);
    ExecuteRemoteFramesBroadcastMethod(
        [value](RenderFrameProxyHost* proxy) {
          proxy->GetAssociatedRemoteFrame()
              ->SetHadStickyUserActivationBeforeNavigation(value);
        },
        /*group_to_skip=*/nullptr, /*outer_delegate_proxy=*/nullptr);
  }
  replication_state_->has_received_user_gesture_before_nav = value;
}

void BrowsingContextState::SetAdFrameStatus(
    blink::mojom::FrameAdStatus ad_frame_status) {
  // A frame's ad status can only be upgraded monotonically. Ignore redundant
  // updates and reject attempted downgrades. This fails safe in production
  // and CHECKs with NOT_FATAL_UNTIL to gather crash reports.
  if (ad_frame_status <= replication_state_->ad_frame_status) {
    CHECK_EQ(ad_frame_status, replication_state_->ad_frame_status,
             base::NotFatalUntil::M160)
        << "A frame's ad status must not be downgraded.";
    return;
  }

  replication_state_->ad_frame_status = ad_frame_status;
  {
    TRACE_EVENT("navigation",
                "BrowsingContextState::SetAdFrameStatus broadcast",
                "ad_frame_status", static_cast<int>(ad_frame_status));
    ExecuteRemoteFramesBroadcastMethod(
        [ad_frame_status](RenderFrameProxyHost* proxy) {
          proxy->GetAssociatedRemoteFrame()->SetReplicatedAdFrameStatus(
              ad_frame_status);
        },
        /*group_to_skip=*/nullptr, /*outer_delegate_proxy=*/nullptr);
  }
}

blink::mojom::FrameAdStatus BrowsingContextState::ad_frame_status() const {
  return replication_state_->ad_frame_status;
}

void BrowsingContextState::SetIsSecureContextRoot(bool is_secure_context_root) {
  if (is_secure_context_root == replication_state_->is_secure_context_root) {
    return;
  }

  replication_state_->is_secure_context_root = is_secure_context_root;
  {
    TRACE_EVENT("navigation",
                "BrowsingContextState::SetIsSecureContextRoot broadcast",
                "is_secure_context_root", is_secure_context_root);
    ExecuteRemoteFramesBroadcastMethod(
        [is_secure_context_root](RenderFrameProxyHost* proxy) {
          proxy->GetAssociatedRemoteFrame()->SetReplicatedIsSecureContextRoot(
              is_secure_context_root);
        },
        /*group_to_skip=*/nullptr, /*outer_delegate_proxy=*/nullptr);
  }
}

void BrowsingContextState::ActiveFrameCountIsZero(
    SiteInstanceGroup* site_instance_group) {
  CheckIfSiteInstanceGroupIsUnused(site_instance_group, kActiveFrameCount);
}

void BrowsingContextState::KeepAliveCountIsZero(
    SiteInstanceGroup* site_instance_group) {
  CheckIfSiteInstanceGroupIsUnused(site_instance_group, kKeepAliveCount);
}

void BrowsingContextState::CheckIfSiteInstanceGroupIsUnused(
    SiteInstanceGroup* site_instance_group,
    RefCountType ref_count_type) {
  // Only delete the proxy if both counts are zero.
  if (site_instance_group->keep_alive_count() > 0 ||
      site_instance_group->active_frame_count() > 0) {
    return;
  }

  // |site_instance_group| no longer contains any active RenderFrameHosts or
  // NavigationStateKeepAlive objects, so we don't need to maintain a proxy
  // there anymore.
  RenderFrameProxyHost* proxy = GetRenderFrameProxyHost(site_instance_group);
  CHECK(proxy);

  if (kActiveFrameCount) {
    TRACE_EVENT_INSTANT("navigation",
                        "BrowsingContextState::ActiveFrameCountIsZero",
                        ChromeTrackEvent::kBrowsingContextState, this,
                        ChromeTrackEvent::kRenderFrameProxyHost, proxy);
  } else if (kKeepAliveCount) {
    TRACE_EVENT_INSTANT("navigation",
                        "BrowsingContextState::KeepAliveCountIsZero",
                        ChromeTrackEvent::kBrowsingContextState, this,
                        ChromeTrackEvent::kRenderFrameProxyHost, proxy);
  }

  // Unregister the RVH from the FrameTree map before deleting the proxy.
  // After proxy deletion, the RVH would have no proxy or main frame
  // associated with it. Without this, the stale RVH remains discoverable
  // in the FrameTree map and can be reused in an uninitialized state,
  // leading to CHECK failures. This is consistent with the DisallowReuse()
  // call in RenderFrameHostManager::CommitPending().
  if (RenderViewHostImpl* rvh = proxy->GetRenderViewHost()) {
    rvh->DisallowReuse();
  }
  DeleteRenderFrameProxyHost(site_instance_group);
}

void BrowsingContextState::RenderProcessGone(
    SiteInstanceGroup* site_instance_group,
    const ChildProcessTerminationInfo& info) {
  GetRenderFrameProxyHost(site_instance_group,
                          ProxyAccessMode::kAllowOuterDelegate)
      ->SetRenderFrameProxyCreated(false);
}

void BrowsingContextState::SendFramePolicyUpdatesToProxies(
    SiteInstanceGroup* parent_group,
    const blink::FramePolicy& frame_policy) {
  // Notify all of the frame's proxies about updated policies, excluding
  // the parent process since it already knows the latest state.
  TRACE_EVENT(
      "navigation",
      "BrowsingContextState::SendFramePolicyUpdatesToProxies broadcast");
  ExecuteRemoteFramesBroadcastMethod(
      [parent_group, &frame_policy](RenderFrameProxyHost* proxy) {
        if (proxy->site_instance_group() == parent_group) {
          return;
        }
        proxy->GetAssociatedRemoteFrame()->DidUpdateFramePolicy(frame_policy);
      },
      /*group_to_skip=*/nullptr, /*outer_delegate_proxy=*/nullptr);
}

void BrowsingContextState::OnDidStartLoading() {
  TRACE_EVENT("navigation",
              "BrowsingContextState::OnDidStartLoading broadcast");
  ExecuteRemoteFramesBroadcastMethod(
      [](RenderFrameProxyHost* proxy) {
        proxy->GetAssociatedRemoteFrame()->DidStartLoading();
      },
      /*group_to_skip=*/nullptr, /*outer_delegate_proxy=*/nullptr);
}

void BrowsingContextState::OnDidStopLoading() {
  TRACE_EVENT("navigation", "BrowsingContextState::OnDidStopLoading broadcast");
  ExecuteRemoteFramesBroadcastMethod(
      [](RenderFrameProxyHost* proxy) {
        proxy->GetAssociatedRemoteFrame()->DidStopLoading();
      },
      /*group_to_skip=*/nullptr, /*outer_delegate_proxy=*/nullptr);
}

void BrowsingContextState::ResetProxyHosts() {
  for (const auto& pair : proxy_hosts_) {
    pair.second->site_instance_group()->RemoveObserver(this);
  }
  // Empty `proxy_hosts_` before destroying the proxies, so that a re-entrant
  // `DeleteRenderFrameProxyHost()` from `~RenderFrameProxyHost()` sees a
  // consistent `proxy_hosts_`.
  std::ignore = std::exchange(proxy_hosts_, {});
}

void BrowsingContextState::UpdateOpener(
    SiteInstanceGroup* source_site_instance_group) {
  for (const auto& pair : proxy_hosts_) {
    if (pair.second->site_instance_group() == source_site_instance_group)
      continue;
    pair.second->UpdateOpener();
  }
}

void BrowsingContextState::OnDidUpdateFrameOwnerProperties(
    const blink::mojom::FrameOwnerProperties& properties) {
  // Notify this frame's proxies if they live in a different process from its
  // parent.  This is only currently needed for the allowFullscreen property,
  // since that can be queried on RemoteFrame ancestors.
  //
  // TODO(alexmos): It would be sufficient to only send this update to proxies
  // in the current FrameTree.
  SiteInstanceGroup* parent_group = parent_->GetSiteInstance()->group();
  {
    TRACE_EVENT(
        "navigation",
        "BrowsingContextState::OnDidUpdateFrameOwnerProperties broadcast");
    ExecuteRemoteFramesBroadcastMethod(
        [parent_group, &properties](RenderFrameProxyHost* proxy) {
          if (proxy->site_instance_group() == parent_group) {
            return;
          }
          proxy->GetAssociatedRemoteFrame()->SetFrameOwnerProperties(
              properties.Clone());
        },
        /*group_to_skip=*/nullptr, /*outer_delegate_proxy=*/nullptr);
  }
}

void BrowsingContextState::ExecuteRemoteFramesBroadcastMethod(
    base::FunctionRef<void(RenderFrameProxyHost*)> callback,
    SiteInstanceGroup* group_to_skip,
    RenderFrameProxyHost* outer_delegate_proxy) {
  TRACE_EVENT("navigation",
              "BrowsingContextState::ExecuteRemoteFramesBroadcastMethod");
  for (const auto& pair : proxy_hosts_) {
    if (outer_delegate_proxy == pair.second.get())
      continue;
    if (pair.second->site_instance_group() == group_to_skip) {
      continue;
    }
    if (!pair.second->is_render_frame_proxy_live())
      continue;
    callback(pair.second.get());
  }
}

void BrowsingContextState::WriteIntoTrace(
    perfetto::TracedProto<TraceProto> proto) const {
  if (browsing_instance_id_.has_value()) {
    proto->set_browsing_instance_id(browsing_instance_id_.value().value());
  }

  perfetto::TracedDictionary dict = std::move(proto).AddDebugAnnotations();
  dict.Add("this", static_cast<const void*>(this));
}

base::SafeRef<BrowsingContextState> BrowsingContextState::GetSafeRef() {
  return weak_factory_.GetSafeRef();
}

}  // namespace content
