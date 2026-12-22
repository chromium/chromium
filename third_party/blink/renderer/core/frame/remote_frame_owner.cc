// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/frame/remote_frame_owner.h"

#include "base/check.h"
#include "third_party/blink/public/mojom/frame/frame.mojom-blink.h"
#include "third_party/blink/public/mojom/frame/intrinsic_sizing_info.mojom-blink.h"
#include "third_party/blink/public/mojom/timing/resource_timing.mojom-blink.h"
#include "third_party/blink/public/web/web_local_frame_client.h"
#include "third_party/blink/renderer/core/frame/frame_name_digest.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_client.h"
#include "third_party/blink/renderer/core/frame/web_frame_widget_impl.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/frame/web_remote_frame_impl.h"
#include "third_party/blink/renderer/core/layout/natural_sizing_info.h"
#include "third_party/blink/renderer/core/timing/performance.h"

namespace blink {

RemoteFrameOwner::RemoteFrameOwner(
    const FramePolicy& frame_policy,
    const WebFrameOwnerProperties& frame_owner_properties)
    : frame_policy_(frame_policy),
      browsing_context_container_name_digest_(
          frame_owner_properties.name_digest),
      scrollbar_(frame_owner_properties.scrollbar_mode),
      margin_width_(frame_owner_properties.margin_width),
      margin_height_(frame_owner_properties.margin_height),
      allow_fullscreen_(frame_owner_properties.allow_fullscreen),
      allow_payment_request_(frame_owner_properties.allow_payment_request),
      // TODO(paint-dev): add `is_display_locked` to WebFrameOwnerProperties
      is_display_locked_(false),
      is_display_none_(frame_owner_properties.is_display_none),
      responsive_sizing_(frame_owner_properties.responsive_sizing),
      color_scheme_(frame_owner_properties.color_scheme),
      preferred_color_scheme_(frame_owner_properties.preferred_color_scheme),
      needs_occlusion_tracking_(false) {}

void RemoteFrameOwner::Trace(Visitor* visitor) const {
  visitor->Trace(frame_);
  FrameOwner::Trace(visitor);
}

bool RemoteFrameOwner::BrowsingContextContainerNameEquals(
    const AtomicString& name) const {
  CHECK(!name.empty());
  return browsing_context_container_name_digest_ ==
         ComputeFrameNameDigest(name);
}

void RemoteFrameOwner::SetScrollbarMode(mojom::blink::ScrollbarMode mode) {
  scrollbar_ = mode;
}

void RemoteFrameOwner::SetIsDisplayLocked(bool is_display_locked) {
  if (is_display_locked_ == is_display_locked) {
    return;
  }
  is_display_locked_ = is_display_locked;
  if (!frame_) {
    return;
  }
  if (auto* view = frame_->View()) {
    view->UpdateRenderThrottlingStatus(view->IsHiddenForThrottling(),
                                       view->IsSubtreeThrottled(),
                                       is_display_locked, /*recurse=*/true);
  }
}

void RemoteFrameOwner::SetContentFrame(Frame& frame) {
  frame_ = &frame;
}

void RemoteFrameOwner::ClearContentFrame() {
  DCHECK_EQ(frame_->Owner(), this);
  frame_ = nullptr;
}

void RemoteFrameOwner::AddResourceTiming(
    mojom::blink::ResourceTimingInfoPtr info) {
  DCHECK(info);
  LocalFrame* frame = To<LocalFrame>(frame_.Get());
  CHECK(!frame->IsProvisional());
  frame->GetLocalFrameHostRemote().ForwardResourceTimingToParent(
      std::move(info));
}

void RemoteFrameOwner::DispatchLoad() {
  LocalFrame* frame = To<LocalFrame>(frame_.Get());
  CHECK(!frame->IsProvisional());
  auto& local_frame_host = To<LocalFrame>(*frame_).GetLocalFrameHostRemote();
  local_frame_host.DispatchLoad();
}

void RemoteFrameOwner::NaturalSizingInfoChanged() {
  LocalFrame& local_frame = To<LocalFrame>(*frame_);
  if (auto natural_sizing_info = local_frame.View()->GetNaturalDimensions()) {
    auto sizing_info = mojom::blink::IntrinsicSizingInfo::New(
        natural_sizing_info->size, natural_sizing_info->aspect_ratio,
        natural_sizing_info->has_width, natural_sizing_info->has_height,
        /*is_cleared=*/false);
    WebLocalFrameImpl::FromFrame(local_frame)
        ->FrameWidgetImpl()
        ->IntrinsicSizingInfoChanged(std::move(sizing_info));
  }
}

void RemoteFrameOwner::ClearLastNaturalSizingInfo() {
  LocalFrame& local_frame = To<LocalFrame>(*frame_);
  if (auto* web_frame = WebLocalFrameImpl::FromFrame(local_frame)) {
    if (WebFrameWidgetImpl* widget = web_frame->FrameWidgetImpl()) {
      auto sizing_info = mojom::blink::IntrinsicSizingInfo::New();
      sizing_info->is_cleared = true;
      widget->IntrinsicSizingInfoChanged(std::move(sizing_info));
    }
  }
}

void RemoteFrameOwner::ClearAllNaturalSizingInfo() {
  ClearLastNaturalSizingInfo();
}

void RemoteFrameOwner::SetNeedsOcclusionTracking(bool needs_tracking) {
  if (needs_tracking == needs_occlusion_tracking_)
    return;
  needs_occlusion_tracking_ = needs_tracking;
  LocalFrame* local_frame = To<LocalFrame>(frame_.Get());
  local_frame->GetLocalFrameHostRemote().SetNeedsOcclusionTracking(
      needs_tracking);
}

bool RemoteFrameOwner::ShouldLazyLoadChildren() const {
  // Don't use lazy load for children inside an OOPIF, since there's a good
  // chance that the parent FrameOwner was previously deferred by lazy load
  // and then loaded in for whatever reason.
  return false;
}

}  // namespace blink
