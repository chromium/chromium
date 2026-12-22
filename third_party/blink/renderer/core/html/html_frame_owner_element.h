/*
 * Copyright (C) 2006, 2007, 2009 Apple Inc. All rights reserved.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_HTML_HTML_FRAME_OWNER_ELEMENT_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_HTML_HTML_FRAME_OWNER_ELEMENT_H_

#include <optional>

#include "services/network/public/cpp/permissions_policy/permissions_policy_declaration.h"
#include "services/network/public/mojom/trust_tokens.mojom-blink-forward.h"
#include "third_party/blink/public/common/frame/frame_name_digest.h"
#include "third_party/blink/public/common/frame/frame_owner_element_type.h"
#include "third_party/blink/public/mojom/frame/frame_owner_properties.mojom-blink.h"
#include "third_party/blink/public/mojom/scroll/scrollbar_mode.mojom-blink.h"
#include "third_party/blink/public/mojom/timing/resource_timing.mojom-blink-forward.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/frame/dom_window.h"
#include "third_party/blink/renderer/core/frame/embedded_content_view.h"
#include "third_party/blink/renderer/core/frame/frame_owner.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/layout/natural_sizing_info.h"
#include "third_party/blink/renderer/core/permissions_policy/permissions_policy_parser.h"
#include "third_party/blink/renderer/core/scroll/scroll_types.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_set.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/weborigin/security_policy.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"
#include "third_party/blink/renderer/platform/wtf/hash_counted_set.h"

namespace blink {

class Document;
class Frame;
class FrameSwapScope;
class LayoutEmbeddedContent;
class LazyLoadFrameObserver;
class ResourceRequestHead;
class SecurityOrigin;

class CORE_EXPORT HTMLFrameOwnerElement : public HTMLElement,
                                          public FrameOwner {
  friend class FrameSwapScope;

 public:
  ~HTMLFrameOwnerElement() override;

  DOMWindow* contentWindow() const;
  Document* contentDocument() const;

  virtual void DisconnectContentFrame();

  // Most subclasses use LayoutEmbeddedContent (either LayoutEmbeddedObject or
  // LayoutIFrame) except for HTMLObjectElement and HTMLEmbedElement which may
  // return any LayoutObject when using fallback content.
  LayoutEmbeddedContent* GetLayoutEmbeddedContent() const;

  // Whether to collapse the frame owner element in the embedder document. That
  // is, to remove it from the layout as if it did not exist.
  virtual void SetCollapsed(bool) {}

  virtual FrameOwnerElementType OwnerType() const = 0;

  virtual const QualifiedName& SubResourceAttributeName() const;

  Document* getSVGDocument() const;

  void SetEmbeddedContentView(EmbeddedContentView*);
  EmbeddedContentView* ReleaseEmbeddedContentView();
  EmbeddedContentView* OwnedEmbeddedContentView() const {
    return embedded_content_view_.Get();
  }

  // The last `NaturalSizingInfo` received from the embedded content.
  // This persists across the lifetime of the embedded content.
  const std::optional<NaturalSizingInfo>& LastNaturalSizingInfo() const {
    return last_natural_sizing_info_;
  }

  void SetColorScheme(mojom::blink::ColorScheme);
  void SetPreferredColorScheme(mojom::blink::PreferredColorScheme);

  // Node overrides:
  Node::InsertionNotificationRequest InsertedInto(
      ContainerNode& insertion_point) override;
  void RemovedFrom(ContainerNode& insertion_point) override;
  void DetachLayoutTree(DetachReason) override;
  // Element overrides:
  void DidRecalcStyle(const StyleRecalcChange) override;

  AtomicString BrowsingContextContainerName() const {
    return FastGetAttribute(html_names::kNameAttr);
  }
  // Returns a digest of the browsing context name, or std::nullopt if the
  // name is empty.
  const std::optional<FrameNameDigest>& BrowsingContextContainerNameDigest()
      const;

  // FrameOwner overrides:
  Frame* ContentFrame() const final { return content_frame_.Get(); }
  void SetContentFrame(Frame&) final;
  void ClearContentFrame() final;
  void AddResourceTiming(mojom::blink::ResourceTimingInfoPtr) final;
  void DispatchLoad() final;
  const FramePolicy& GetFramePolicy() const final { return frame_policy_; }
  void NaturalSizingInfoChanged() override;
  void ClearLastNaturalSizingInfo() override;
  void ClearAllNaturalSizingInfo() override;
  void SetNeedsOcclusionTracking(bool) override {}
  bool BrowsingContextContainerNameEquals(
      const AtomicString& name) const override;
  mojom::blink::ScrollbarMode ScrollbarMode() const override {
    return mojom::blink::ScrollbarMode::kAuto;
  }
  int MarginWidth() const override { return -1; }
  int MarginHeight() const override { return -1; }
  bool AllowFullscreen() const override { return false; }
  bool AllowPaymentRequest() const override { return false; }
  bool IsDisplayNone() const override { return !embedded_content_view_; }
  mojom::blink::FrameResponsiveSizing GetResponsiveSizing() const override;
  mojom::blink::ColorScheme GetColorScheme() const override;
  mojom::blink::PreferredColorScheme GetPreferredColorScheme() const override;
  bool ShouldLazyLoadChildren() const final;
  bool IsDisplayLocked() const final;
  void UpdateThrottlingStatusAfterMove();
  void DidReportResourceTiming();
  bool HasPendingFallbackTimingInfo() const;

  // For unit tests, manually trigger the UpdateContainerPolicy method.
  void UpdateContainerPolicyForTests() { UpdateContainerPolicy(); }

  // Updates the deferred fetch policy and notify the frame loader client of any
  // changes after `LoadOrRedirectSubframe()` is called and navigating to
  // a target URL origin `to_origin`.
  // Must be called during the "Beginning navigation" algorithm as described in
  // https://whatpr.org/html/10903/d1c086a...0e0afb3/browsing-the-web.html#beginning-navigation
  void UpdateDeferredFetchPolicy(scoped_refptr<const SecurityOrigin> to_origin);

  // Potentially clear its deferred-fetch policy.
  // Must be called during "document creation" flow as described in
  // https://whatpr.org/html/10903/d1c086a...0e0afb3/document-lifecycle.html
  void MaybeClearDeferredFetchPolicy();

  void CancelPendingLazyLoad();

  void ParseAttribute(const AttributeModificationParams&) override;

  // If the iframe is lazy-loaded, initiate its load, and return true if such
  // a load was initiated.
  bool LoadImmediatelyIfLazy();

  // By default, inserting an HTMLFrameOwnerElement (such as <iframe>) into a
  // user-agent shadow tree triggers a CHECK failure. Bugs that expose a
  // user-agent ShadowRoot to JavaScript can otherwise be escalated into
  // security vulnerabilities by inserting frame owners into the shadow tree.
  // Internal code paths that legitimately need to insert a frame owner into a
  // user-agent shadow tree must instantiate this scope around the insertion.
  class CORE_EXPORT [[nodiscard]] AllowInUserAgentShadowTreeScope {
    STACK_ALLOCATED();

   public:
    explicit AllowInUserAgentShadowTreeScope(Document& document);
    ~AllowInUserAgentShadowTreeScope();
    AllowInUserAgentShadowTreeScope(const AllowInUserAgentShadowTreeScope&) =
        delete;
    AllowInUserAgentShadowTreeScope& operator=(
        const AllowInUserAgentShadowTreeScope&) = delete;

   private:
    Document* document_;
    bool previous_value_;
  };

  bool IsSwappingFrames() const { return is_swapping_frames_; }

  void Trace(Visitor*) const override;

 protected:
  HTMLFrameOwnerElement(const QualifiedName& tag_name, Document&);

  void SetSandboxFlags(network::mojom::blink::WebSandboxFlags);

  bool LoadOrRedirectSubframe(const KURL&,
                              const AtomicString& frame_name,
                              bool replace_current_item);
  bool IsKeyboardFocusableSlow(
      UpdateBehavior update_behavior =
          UpdateBehavior::kStyleAndLayout) const override;
  FocusgroupFlags NativeArrowKeyAxes() const final;
  void FrameOwnerPropertiesChanged();
  // Clears `embedded_content_view_` during an atomic move while deferring the
  // `is_display_none` frame owner property notification until reattach.
  void ClearEmbeddedContentViewForAtomicMove();
  // Sends a deferred `is_display_none=true` notification if no view was
  // reattached. Subclasses overriding `AttachLayoutTree()` must call this on
  // paths that do not call `SetEmbeddedContentView()`.
  void FlushDeferredDisplayNoneNotification();
  virtual void DidChangeAttributes() {}

  // Return the origin which is to be used for permissions policy container
  // policies, as "the origin of the URL in the frame's src attribute" (see
  // https://w3c.github.io/webappsec-permissions-policy/#iframe-allow-attribute).
  // This method is intended to be overridden by specific frame classes.
  virtual scoped_refptr<const SecurityOrigin> MakeOriginForPermissionsPolicy()
      const {
    return SecurityOrigin::CreateUniqueOpaque();
  }

  // Return a permissions policy container policy for this frame, based on the
  // frame attributes and the effective origin specified in the frame
  // attributes.
  virtual network::ParsedPermissionsPolicy ConstructContainerPolicy() const = 0;

  // Update the container policy and notify the frame loader client of any
  // changes.
  void UpdateContainerPolicy();

  // Called when the container policy changes. Typically used to sync a
  // container policy update to the browser process.
  virtual void DidChangeContainerPolicy();

  // Return a document policy required policy for this frame, based on the
  // frame attributes.
  virtual DocumentPolicyFeatureState ConstructRequiredPolicy() const {
    return DocumentPolicyFeatureState{};
  }

  // Update the required policy and notify the frame loader client of any
  // changes.
  void UpdateRequiredPolicy();

  // Return a set of Trust Tokens parameters for requests for this frame,
  // based on the frame attributes.
  virtual network::mojom::blink::TrustTokenParamsPtr ConstructTrustTokenParams()
      const;
  void ReportFallbackResourceTimingIfNeeded();

  // Check for potential Permissions Policy violation based on the combination
  // of Permissions Policy and an allow attribute.
  virtual void CheckPotentialPermissionsPolicyViolation() {}

 protected:
  // Checks that the number of frames on the page are within the current limit.
  bool IsCurrentlyWithinFrameLimit() const;

  // Pre-iframe frame-owning elements have certain policies by default.
  static network::ParsedPermissionsPolicy GetLegacyFramePolicies();

 private:
  // Intentionally private to prevent redundant checks when the type is
  // already HTMLFrameOwnerElement.
  bool IsLocal() const final { return true; }
  bool IsRemote() const final { return false; }
  bool IsFrameOwnerElement() const final { return true; }
  void SetIsSwappingFrames(bool is_swapping) {
    is_swapping_frames_ = is_swapping;
  }

  // Check if the frame should be lazy-loaded and apply when conditions are
  // passed. Return true when lazy-load is applied.
  bool LazyLoadIfPossible(const KURL&,
                          const ResourceRequestHead&,
                          WebFrameLoadType frame_load_type);

  virtual network::mojom::ReferrerPolicy ReferrerPolicyAttribute() {
    return network::mojom::ReferrerPolicy::kDefault;
  }

  // Updates `embedded_content_view_` and notifies the browser of changed
  // FrameOwnerProperties. When `defer_display_none_notification` is true and
  // clearing the view during an atomic move's eager detach, defers the
  // `is_display_none` notification until the next attach or full removal so an
  // OOPIF does not transiently tear down its layout tree.
  void SetEmbeddedContentViewInternal(EmbeddedContentView*,
                                      bool defer_display_none_notification);

  Member<Frame> content_frame_;
  Member<EmbeddedContentView> embedded_content_view_;
  FramePolicy frame_policy_;

  Member<LazyLoadFrameObserver> lazy_load_frame_observer_;
  mojom::blink::ResourceTimingInfoPtr fallback_timing_info_;
  std::optional<NaturalSizingInfo> last_natural_sizing_info_;
  bool should_lazy_load_children_;
  bool is_swapping_frames_{false};
  // Cache for BrowsingContextContainerNameDigest(), which is sent whenever any
  // owner property changes, and the name it was computed for. Names can be
  // long, so they are only digested when they change.
  mutable AtomicString digested_container_name_;
  mutable std::optional<FrameNameDigest> container_name_digest_;
  bool has_deferred_display_none_notification_{false};
  mojom::blink::FrameResponsiveSizing responsive_sizing_{
      mojom::blink::FrameResponsiveSizing::kNone};
  mojom::blink::PreferredColorScheme preferred_color_scheme_{
      mojom::blink::PreferredColorScheme::kLight};
};

class [[nodiscard]] SubframeLoadingDisabler {
  STACK_ALLOCATED();

 public:
  explicit SubframeLoadingDisabler(Node& root)
      : SubframeLoadingDisabler(&root) {}

  explicit SubframeLoadingDisabler(Node* root) : root_(root) {
    if (root_)
      DisabledSubtreeRoots().insert(root_);
  }

  ~SubframeLoadingDisabler() {
    if (root_)
      DisabledSubtreeRoots().erase(root_);
  }

  // Returns true if `root` or any of its shadow-including ancestors is disabled
  // for subframe loading.
  CORE_EXPORT static bool IsSubtreeDisabled(const Node& root);

  static bool CanLoadFrame(HTMLFrameOwnerElement& owner) {
    return !IsSubtreeDisabled(owner);
  }

 private:
  // The use of UntracedMember<const Node> is safe as all SubtreeRootSet
  // references are on the stack and reachable in case a conservative
  // GC hits.
  // TODO(sof): go back to HeapHashSet<> once crbug.com/684551 has been
  // resolved.
  using SubtreeRootSet = HashCountedSet<UntracedMember<const Node>>;

  CORE_EXPORT static SubtreeRootSet& DisabledSubtreeRoots();

  const Node* root_;
};

template <>
struct DowncastTraits<HTMLFrameOwnerElement> {
  static bool AllowFrom(const FrameOwner& owner) { return owner.IsLocal(); }
  static bool AllowFrom(const Node& node) { return node.IsFrameOwnerElement(); }
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_HTML_HTML_FRAME_OWNER_ELEMENT_H_
