// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/svg/svg_resource.h"

#include "services/network/public/mojom/content_security_policy.mojom-blink.h"
#include "third_party/blink/public/common/loader/referrer_utils.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_utilities.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/element_traversal.h"
#include "third_party/blink/renderer/core/dom/flat_tree_traversal.h"
#include "third_party/blink/renderer/core/dom/id_target_observer.h"
#include "third_party/blink/renderer/core/dom/tree_scope.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/layout/svg/layout_svg_resource_container.h"
#include "third_party/blink/renderer/core/loader/resource/image_resource_content.h"
#include "third_party/blink/renderer/core/svg/graphics/svg_image.h"
#include "third_party/blink/renderer/core/svg/svg_document_extensions.h"
#include "third_party/blink/renderer/core/svg/svg_element.h"
#include "third_party/blink/renderer/core/svg/svg_fe_image_element.h"
#include "third_party/blink/renderer/core/svg/svg_filter_element.h"
#include "third_party/blink/renderer/core/svg/svg_foreign_object_element.h"
#include "third_party/blink/renderer/core/svg/svg_resource_client.h"
#include "third_party/blink/renderer/core/svg/svg_resource_document_content.h"
#include "third_party/blink/renderer/core/svg/svg_uri_reference.h"
#include "third_party/blink/renderer/platform/bindings/script_forbidden_scope.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_initiator_type_names.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_parameters.h"
#include "third_party/blink/renderer/platform/loader/fetch/integrity_metadata.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource.h"
#include "third_party/blink/renderer/platform/loader/subresource_integrity.h"

namespace blink {

SVGResource::SVGResource() = default;

SVGResource::~SVGResource() = default;

void SVGResource::Trace(Visitor* visitor) const {
  visitor->Trace(target_);
  visitor->Trace(clients_);
  visitor->Trace(observer_wrappers_);
}

void SVGResource::AddClient(SVGResourceClient& client) {
  auto& entry = clients_.insert(&client, ClientEntry()).stored_value->value;
  entry.count++;
  entry.cached_cycle_check = kNeedCheck;
  if (LayoutSVGResourceContainer* container =
          ResourceContainerNoCycleCheck(Usage::kElement)) {
    container->ClearInvalidationMask();
  }
}

void SVGResource::RemoveClient(SVGResourceClient& client) {
  auto it = clients_.find(&client);
  CHECK_NE(it, clients_.end());
  it->value.count--;
  if (it->value.count)
    return;
  clients_.erase(it);
  // The last instance of |client| was removed. Clear its entry in
  // resource's cache.
  if (LayoutSVGResourceContainer* container =
          ResourceContainerNoCycleCheck(Usage::kElement)) {
    container->RemoveClientFromCache(client);
    if (clients_.empty()) {
      container->LastClientRemoved();
    }
  }
}

class SVGResource::ImageResourceObserverWrapper
    : public GarbageCollected<SVGResource::ImageResourceObserverWrapper>,
      public SVGResourceClient {
 public:
  explicit ImageResourceObserverWrapper(ImageResourceObserver& observer)
      : observer_(observer) {}

  void IncRef() { count_++; }
  bool DecRef() {
    --count_;
    return count_ == 0;
  }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(observer_);
    SVGResourceClient::Trace(visitor);
  }

 private:
  void ResourceContentChanged(SVGResource* resource) override {
    observer_->ImageChanged(static_cast<WrappedImagePtr>(resource),
                            ImageResourceObserver::CanDeferInvalidation::kNo);
  }

  Member<ImageResourceObserver> observer_;
  int count_ = 0;
};

void SVGResource::AddObserver(ImageResourceObserver& observer) {
  auto& wrapper =
      observer_wrappers_.insert(&observer, nullptr).stored_value->value;
  if (!wrapper) {
    wrapper = MakeGarbageCollected<ImageResourceObserverWrapper>(observer);
    AddClient(*wrapper);
  }
  wrapper->IncRef();
}

void SVGResource::RemoveObserver(ImageResourceObserver& observer) {
  auto it = observer_wrappers_.find(&observer);
  CHECK_NE(it, observer_wrappers_.end());
  if (it->value->DecRef()) {
    RemoveClient(*it->value);
    observer_wrappers_.erase(it);
  }
}

SVGResourceClient* SVGResource::GetObserverResourceClient(
    ImageResourceObserver& observer) {
  auto it = observer_wrappers_.find(&observer);
  return it != observer_wrappers_.end() ? it->value : nullptr;
}

void SVGResource::InvalidateCycleCache() {
  for (auto& client_entry : clients_.Values())
    client_entry.cached_cycle_check = kNeedCheck;
}

void SVGResource::NotifyContentChanged() {
  InvalidateCycleCache();

  HeapVector<Member<SVGResourceClient>> clients(clients_.Keys());
  for (SVGResourceClient* client : clients)
    client->ResourceContentChanged(this);
}

Element* SVGResource::Target(Usage usage) const {
  if (!target_) {
    return nullptr;
  }
  if (usage == Usage::kContent) {
    UpdateContentLifecycleForUse();
    // TODO(crbug.com/576326793): Skipping all paint-locked targets here means
    // forced-layout queries (e.g., getBBox) on elements inside a display-locked
    // subtree will not resolve resources in the same subtree.
    if (DisplayLockUtilities::IsDisplayLockedPreventingPaint(
            target_, /*inclusive_check=*/true)) {
      return nullptr;
    }
  }
  return target_;
}

LayoutSVGResourceContainer* SVGResource::ResourceContainerNoCycleCheck(
    Usage usage) const {
  if (Element* target = Target(usage)) {
    return DynamicTo<LayoutSVGResourceContainer>(target->GetLayoutObject());
  }
  return nullptr;
}

LayoutSVGResourceContainer* SVGResource::ResourceContainerForCycleCheck()
    const {
  if (auto* container = ResourceContainerNoCycleCheck(Usage::kContent)) {
    // Clear the invalidation mask when performing the cycle-check so that it
    // doesn't block any future invalidations from invalidating the cycle-cache.
    //
    // This makes calls to ClearInvalidationMask() from painting code
    // redundant.
    container->ClearInvalidationMask();
    return container;
  }
  return nullptr;
}

LayoutSVGResourceContainer* SVGResource::ResourceContainer(
    SVGResourceClient& client) const {
  if (!clients_.Contains(&client)) {
    return nullptr;
  }
  auto* container = ResourceContainerForCycleCheck();
  if (!container) {
    return nullptr;
  }
  // ResourceContainerForCycleCheck() can perform a lifecycle update which
  // allocates memory and triggers a GC that invalidates iterators.
  auto it = clients_.find(&client);
  CHECK(it != clients_.end());
  if (it->value.cached_cycle_check == kNeedCheck) {
    it->value.cached_cycle_check = kPerformingCheck;
    bool has_cycle = container->FindCycle();
    // FindCycle() can modify clients_ and invalidate the iterator
    it = clients_.find(&client);
    CHECK(it != clients_.end());
    DCHECK_EQ(it->value.cached_cycle_check, kPerformingCheck);
    it->value.cached_cycle_check = has_cycle ? kHasCycle : kNoCycle;
  }
  if (it->value.cached_cycle_check == kHasCycle) {
    return nullptr;
  }
  DCHECK_EQ(it->value.cached_cycle_check, kNoCycle);
  return container;
}

bool SVGResource::FindCycle(SVGResourceClient& client) const {
  if (!clients_.Contains(&client)) {
    return false;
  }
  auto* container = ResourceContainerForCycleCheck();
  if (!container) {
    return false;
  }
  // ResourceContainerForCycleCheck() can perform a lifecycle update which
  // allocates memory and triggers a GC that invalidates iterators.
  auto it = clients_.find(&client);
  CHECK(it != clients_.end());
  switch (it->value.cached_cycle_check) {
    case kNeedCheck: {
      it->value.cached_cycle_check = kPerformingCheck;
      bool has_cycle = container->FindCycle();
      // FindCycle() can modify clients_ and invalidate the iterator
      it = clients_.find(&client);
      CHECK(it != clients_.end());
      DCHECK_EQ(it->value.cached_cycle_check, kPerformingCheck);
      // Update our cached state based on the result of FindCycle(), but don't
      // signal a cycle since ResourceContainer() will consider the resource
      // invalid if one is present, thus we break the cycle at this resource.
      it->value.cached_cycle_check = has_cycle ? kHasCycle : kNoCycle;
      return false;
    }
    case kNoCycle: {
      it->value.cached_cycle_check = kPerformingCheck;
      bool has_cycle = container->FindCycle();
      // FindCycle() can modify clients_ and invalidate the iterator
      it = clients_.find(&client);
      CHECK(it != clients_.end());
      DCHECK_EQ(it->value.cached_cycle_check, kPerformingCheck);
      it->value.cached_cycle_check = kNoCycle;
      return has_cycle;
    }
    case kPerformingCheck:
      // If we're on the current checking path, signal a cycle.
      return true;
    case kHasCycle:
      // We have a cached result, but don't signal a cycle since
      // ResourceContainer() will consider the resource invalid if one is
      // present.
      return false;
  }
}

LocalSVGResource::LocalSVGResource(TreeScope& tree_scope,
                                   const AtomicString& id)
    : tree_scope_(tree_scope) {
  target_ = SVGURIReference::ObserveTarget(
      id_observer_, tree_scope, id,
      BindRepeating(&LocalSVGResource::TargetChanged, WrapWeakPersistent(this),
                    id));
}

void LocalSVGResource::Unregister() {
  SVGURIReference::UnobserveTarget(id_observer_);
}

namespace {

// Returns true if:
//  * `target` is `element`.
//  * `target` is inside `element`'s flat-tree subtree. For example:
//    <div id="element"><svg><linearGradient id="target"/></svg></div>
//  * `target` contains `element` via a `<foreignObject>`. For example:
//    <g id="target"><foreignObject><div id="element"/></foreignObject></g>
//    `enclosing_foreign_object` is the innermost `<foreignObject>` flat-tree
//    ancestor of `element`, if any.
bool IsElementAffectedByDisplayLock(
    const Element& target,
    const Element& element,
    const SVGForeignObjectElement* enclosing_foreign_object) {
  DCHECK(target.isConnected());
  DCHECK(element.isConnected());
  if (FlatTreeTraversal::Contains(element, target)) {
    return true;
  }
  return enclosing_foreign_object &&
         FlatTreeTraversal::Contains(target, *enclosing_foreign_object);
}

// Returns true if locking or unlocking `element` affects the resource
// rooted at `target`, which covers the following scenarios:
//  * True if `target` itself is affected (`IsElementAffectedByDisplayLock`).
//  * True if a transitive outgoing reference (`href` chain) is affected. E.g.:
//    <div id="element"><svg><linearGradient id="g"/></svg></div>
//    <svg><linearGradient id="target" href="#g"/></svg>
//  * True if a `<filter>`'s `<feImage>` target is affected. E.g.:
//    <div id="element"><svg><rect id="r"/></svg></div>
//    <svg><filter id="target"><feImage href="#r"/></filter></svg>
bool IsResourceTargetAffectedByDisplayLock(
    Element& target,
    const Element& element,
    const SVGForeignObjectElement* enclosing_foreign_object) {
  if (!target.isConnected()) {
    return false;
  }
  Document& document = target.GetDocument();
  if (!element.isConnected() || document.IsSlotAssignmentDirty()) {
    return true;
  }
  if (IsElementAffectedByDisplayLock(target, element,
                                     enclosing_foreign_object)) {
    return true;
  }
  const auto* svg_target = DynamicTo<SVGElement>(target);
  if (!svg_target) {
    return false;
  }

  HeapVector<Member<const SVGElement>, 4> stack;
  auto push_outgoing = [&stack](const SVGElement& svg_element) {
    if (const SVGElementSet* outgoing = svg_element.SetOfOutgoingReferences()) {
      for (const Member<SVGElement>& ref : *outgoing) {
        if (ref->isConnected()) {
          stack.push_back(ref);
        }
      }
    }
  };

  push_outgoing(*svg_target);
  if (IsA<SVGFilterElement>(*svg_target)) {
    for (const SVGFEImageElement& fe_image :
         Traversal<SVGFEImageElement>::ChildrenOf(*svg_target)) {
      push_outgoing(fe_image);
    }
  }
  if (stack.empty()) {
    return false;
  }

  HeapHashSet<Member<const SVGElement>> visited;
  visited.insert(svg_target);
  while (!stack.empty()) {
    const SVGElement* current = stack.back();
    stack.pop_back();
    if (!visited.insert(current).is_new_entry) {
      continue;
    }
    if (IsElementAffectedByDisplayLock(*current, element,
                                       enclosing_foreign_object)) {
      return true;
    }
    push_outgoing(*current);
  }
  return false;
}

}  // namespace

void LocalSVGResource::NotifyDisplayLockChanged(
    const Element& element,
    const SVGForeignObjectElement* enclosing_foreign_object) {
  if (!target_) {
    return;
  }
  LayoutSVGResourceContainer* container =
      ResourceContainerNoCycleCheck(Usage::kElement);
  if (!container && clients_.empty()) {
    return;
  }
  if (!IsResourceTargetAffectedByDisplayLock(*target_, element,
                                             enclosing_foreign_object)) {
    return;
  }
  if (container) {
    container->ClearInvalidationMask();
    container->RemoveAllClientsFromCache();
    return;
  }
  Document& document = tree_scope_->GetDocument();
  if (document.InStyleRecalc() ||
      document.GetStyleEngine().InDetachLayoutTree()) {
    document.AccessSVGExtensions().ScheduleResourceInvalidation(*this);
  } else {
    NotifyContentChanged();
  }
}

void LocalSVGResource::NotifyFilterPrimitiveChanged(
    SVGFilterPrimitiveStandardAttributes& primitive,
    const QualifiedName& attribute) {
  HeapVector<Member<SVGResourceClient>> clients(clients_.Keys());
  for (SVGResourceClient* client : clients)
    client->FilterPrimitiveChanged(this, primitive, attribute);
}

void LocalSVGResource::TargetChanged(const AtomicString& id) {
  Element* new_target = tree_scope_->getElementById(id);
  if (new_target == target_)
    return;
  // Clear out caches on the old resource, and then notify clients about the
  // change.
  if (LayoutSVGResourceContainer* old_resource =
          ResourceContainerNoCycleCheck(Usage::kElement)) {
    old_resource->RemoveAllClientsFromCache();
  }
  target_ = new_target;
  NotifyContentChanged();
}

void LocalSVGResource::Trace(Visitor* visitor) const {
  visitor->Trace(tree_scope_);
  visitor->Trace(id_observer_);
  SVGResource::Trace(visitor);
}

ExternalSVGResourceDocumentContent::ExternalSVGResourceDocumentContent(
    const KURL& url,
    const CSSUrlRequestModifiers& modifiers,
    const Referrer& referrer,
    bool is_from_origin_clean_style_sheet)
    : url_(url),
      modifiers_(modifiers),
      referrer_(referrer),
      is_from_origin_clean_style_sheet_(is_from_origin_clean_style_sheet) {}

void ExternalSVGResourceDocumentContent::Load(
    Document& document,
    CrossOriginAttributeValue cross_origin) {
  if (document_content_)
    return;
  // Loading SVG resources should not trigger script, see
  // https://crbug.com/1196853 This could be allowed if DOMContentLoaded and
  // other checkpoints were asynchronous per https://crbug.com/961428
  ScriptForbiddenScope forbid_script;
  ExecutionContext* execution_context = document.GetExecutionContext();
  ResourceLoaderOptions options(execution_context->GetCurrentWorld());
  options.initiator_info.name = fetch_initiator_type_names::kCSS;
  FetchParameters params(ResourceRequest(url_), options);
  params.SetFromOriginDirtyStyleSheet(!is_from_origin_clean_style_sheet_);

  ResourceRequest& resource_request = params.MutableResourceRequest();
  SetCSSSubresourceReferrer(resource_request, referrer_.referrer,
                            ReferrerUtils::MojoReferrerPolicyResolveDefault(
                                referrer_.referrer_policy),
                            modifiers_);

  CrossOriginAttributeValue effective_cross_origin =
      modifiers_.cross_origin != kCrossOriginAttributeNotSet
          ? modifiers_.cross_origin
          : cross_origin;
  if (effective_cross_origin == kCrossOriginAttributeNotSet) {
    params.MutableResourceRequest().SetMode(
        network::mojom::blink::RequestMode::kSameOrigin);
  } else {
    params.SetCrossOriginAccessControl(execution_context->GetSecurityOrigin(),
                                       effective_cross_origin);
  }

  if (!modifiers_.integrity.IsNull()) {
    IntegrityMetadataSet metadata_set;
    SubresourceIntegrity::ParseIntegrityAttribute(modifiers_.integrity,
                                                  metadata_set);
    params.SetIntegrityMetadata(metadata_set);
    params.MutableResourceRequest().SetFetchIntegrity(modifiers_.integrity);
  }

  document_content_ = SVGResourceDocumentContent::Fetch(params, document);
  if (!document_content_) {
    return;
  }
  document_content_->AddObserver(this);
  target_ = ResolveTarget();
}

void ExternalSVGResourceDocumentContent::LoadWithoutCSP(Document& document) {
  DCHECK(is_from_origin_clean_style_sheet_);
  if (document_content_)
    return;
  // Loading SVG resources should not trigger script, see
  // https://crbug.com/1196853 This could be allowed if DOMContentLoaded and
  // other checkpoints were asynchronous per https://crbug.com/961428
  ScriptForbiddenScope forbid_script;
  ExecutionContext* execution_context = document.GetExecutionContext();
  ResourceLoaderOptions options(execution_context->GetCurrentWorld());
  options.initiator_info.name = fetch_initiator_type_names::kCSS;
  FetchParameters params(ResourceRequest(url_), options);
  params.SetContentSecurityCheck(
      network::mojom::blink::CSPDisposition::DO_NOT_CHECK);
  params.MutableResourceRequest().SetMode(
      network::mojom::blink::RequestMode::kSameOrigin);
  document_content_ = SVGResourceDocumentContent::Fetch(params, document);
  if (!document_content_) {
    return;
  }
  document_content_->AddObserver(this);
  target_ = ResolveTarget();
}

void ExternalSVGResourceDocumentContent::ResourceNotifyFinished(
    SVGResourceDocumentContent* document_content) {
  DCHECK_EQ(document_content_, document_content);
  Element* new_target = ResolveTarget();
  // If no target was found when resolving in Load(), we want to notify clients
  // regardless of if a target was found or not, to be able to update rendering
  // based on loading state.
  if (target_ && new_target == target_) {
    return;
  }
  target_ = new_target;
  NotifyContentChanged();
}

void ExternalSVGResourceDocumentContent::ResourceContentChanged(
    SVGResourceDocumentContent* document_content) {
  DCHECK_EQ(document_content_, document_content);
  if (!target_) {
    return;
  }
  NotifyContentChanged();
}

bool ExternalSVGResourceDocumentContent::IsLoading() const {
  return !document_content_ || document_content_->IsLoading();
}

Element* ExternalSVGResourceDocumentContent::ResolveTarget() {
  if (!document_content_)
    return nullptr;
  if (!url_.HasFragmentIdentifier())
    return nullptr;
  Document* external_document = document_content_->GetDocument();
  if (!external_document)
    return nullptr;
  AtomicString decoded_fragment(DecodeUrlEscapeSequences(
      url_.FragmentIdentifier(), DecodeUrlMode::kUtf8OrIsomorphic));
  return external_document->getElementById(decoded_fragment);
}

void ExternalSVGResourceDocumentContent::UpdateContentLifecycleForUse() const {
  if (!document_content_) {
    return;
  }
  document_content_->UpdateLifecycleForUse();
}

void ExternalSVGResourceDocumentContent::Trace(Visitor* visitor) const {
  visitor->Trace(document_content_);
  SVGResource::Trace(visitor);
}

ExternalSVGResourceImageContent::ExternalSVGResourceImageContent(
    ImageResourceContent* image_content,
    const AtomicString& fragment)
    : image_content_(image_content), fragment_(fragment) {
  image_content_->AddObserver(this);
}

void ExternalSVGResourceImageContent::Prefinalize() {
  image_content_->DidRemoveObserver();
  image_content_ = nullptr;
}

bool ExternalSVGResourceImageContent::IsLoading() const {
  return image_content_->IsLoading();
}

Element* ExternalSVGResourceImageContent::ResolveTarget() {
  if (!image_content_->IsLoaded() || image_content_->ErrorOccurred()) {
    return nullptr;
  }
  if (!fragment_) {
    return nullptr;
  }
  auto* svg_image = DynamicTo<SVGImage>(image_content_->GetImage());
  if (!svg_image) {
    return nullptr;
  }
  AtomicString decoded_fragment(
      DecodeUrlEscapeSequences(fragment_, DecodeUrlMode::kUtf8OrIsomorphic));
  return svg_image->GetResourceElement(
      base::PassKey<ExternalSVGResourceImageContent>(), decoded_fragment);
}

void ExternalSVGResourceImageContent::UpdateContentLifecycleForUse() const {
  auto* svg_image = DynamicTo<SVGImage>(image_content_->GetImage());
  if (!svg_image) {
    return;
  }
  svg_image->UpdateLifecycleForUse(
      base::PassKey<ExternalSVGResourceImageContent>());
}

void ExternalSVGResourceImageContent::ImageNotifyFinished(
    ImageResourceContent*) {
  Element* new_target = ResolveTarget();
  // If no target was found when resolving in Load(), we want to notify clients
  // regardless of if a target was found or not, to be able to update rendering
  // based on loading state.
  if (target_ && new_target == target_) {
    return;
  }
  target_ = new_target;
  NotifyContentChanged();
}

String ExternalSVGResourceImageContent::DebugName() const {
  return "ExternalSVGResourceImageContent";
}

void ExternalSVGResourceImageContent::Trace(Visitor* visitor) const {
  visitor->Trace(image_content_);
  SVGResource::Trace(visitor);
  ImageResourceObserver::Trace(visitor);
}

}  // namespace blink
