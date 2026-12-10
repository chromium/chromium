// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/accessibility/ax_relation_cache.h"

#include <algorithm>
#include <array>

#include "base/containers/span.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "third_party/blink/renderer/bindings/core/v8/frozen_array.h"
#include "third_party/blink/renderer/core/dom/dom_node_ids.h"
#include "third_party/blink/renderer/core/dom/shadow_including_tree_order_traversal.h"
#include "third_party/blink/renderer/core/dom/tree_scope.h"
#include "third_party/blink/renderer/core/html/custom/element_internals.h"
#include "third_party/blink/renderer/core/html/forms/html_label_element.h"
#include "third_party/blink/renderer/core/html/forms/html_opt_group_element.h"
#include "third_party/blink/renderer/core/html/forms/html_option_element.h"
#include "third_party/blink/renderer/core/html/html_area_element.h"
#include "third_party/blink/renderer/core/html/html_br_element.h"
#include "third_party/blink/renderer/core/html/html_collection.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/html/html_map_element.h"
#include "third_party/blink/renderer/core/layout/layout_box.h"
#include "third_party/blink/renderer/modules/accessibility/ax_node_object.h"
#include "third_party/blink/renderer/modules/accessibility/ax_object-inl.h"
#include "ui/accessibility/ax_common.h"

namespace blink {

namespace {
// Return the DOM <map> whose children are cached on |ax_image|.
HTMLMapElement* GetMapOfCachedChildren(const AXObject* ax_image) {
  if (!ax_image) {
    return nullptr;
  }
  // In the AX tree, <map> children live under the image.
  for (AXObject* child : ax_image->CachedChildrenIncludingIgnored()) {
    // Get the child's DOM node and find its first <map> ancestor.
    if (Node* child_node = child->GetNode()) {
      return Traversal<HTMLMapElement>::FirstAncestor(*child_node);
    }
  }
  return nullptr;
}
}  // namespace
AXRelationCache::AXRelationCache(AXObjectCacheImpl* object_cache)
    : object_cache_(object_cache) {}

AXRelationCache::~AXRelationCache() = default;

void AXRelationCache::Init() {
  // Init the relation cache with elements already present.
  // Normally, these relations would be cached when the node is first attached,
  // via AXObjectCacheImpl::NodeIsConnected().
  // The initial scan must include both flat traversal and node traversal,
  // othrwise some connected elements can be missed.
  DoInitialDocumentScan(object_cache_->GetDocument());
  if (Document* popup_doc = object_cache_->GetPopupDocumentIfShowing()) {
    DoInitialDocumentScan(*popup_doc);
  }

#if AX_FAIL_FAST_BUILD()
  is_initialized_ = true;
#endif
}

void AXRelationCache::DoInitialDocumentScan(Document& document) {
#if DCHECK_IS_ON()
  DCHECK(document.Lifecycle().GetState() >= DocumentLifecycle::kLayoutClean)
      << "Unclean document at lifecycle " << document.Lifecycle().ToString();
#endif

  // TODO(crbug.com/1473733) Address flaw that all DOM ids are being cached
  // together regardless of their TreeScope, which can lead to conflicts.
  // Traverse all connected nodes in the document, via both DOM and shadow DOM.
  for (Node& node :
       ShadowIncludingTreeOrderTraversal::DescendantsOf(document)) {
    if (Element* element = DynamicTo<Element>(node)) {
      // Cache relations that do not require an AXObject.
      CacheRelations(*element);

      // Caching aria-owns requires creating target AXObjects.
      // TODO(crbug.com/41469336): Support aria-owns relations set via
      // explicitly set attr-elements on element or element internals.
      if (AXObject::HasAriaAttribute(*element, html_names::kAriaOwnsAttr)) {
        owner_axids_to_update_.insert(element->GetDomNodeId());
      }
    }
  }
}

void AXRelationCache::CacheRelations(Element& element) {
#if AX_FAIL_FAST_BUILD()
  // Register that the relations for this element have been cached, to
  // help enforce that relations are never missed.
  DOMNodeId node_id = element.GetDomNodeId();
  CHECK(node_id);
  processed_elements_.insert(node_id);
#endif

  UpdateRegisteredIdAttribute(element);

  const bool has_attributes = !element.AttributesWithoutUpdate().IsEmpty();
  const bool has_element_internals = element.GetElementInternals();
  if (!has_attributes && !has_element_internals) {
    return;
  }

  // Register aria-owns.
  UpdateReverseOwnsRelations(element);

  // Register <label for>.
  // TODO(crbug.com/41469336): Track reverse relations set via explicitly set
  // attr-elements for htmlFor, when/if this is supported.
  if (has_attributes) {
    const auto& for_id = element.FastGetAttribute(html_names::kForAttr);
    if (!for_id.empty()) {
      all_previously_seen_label_target_ids_.insert(for_id);
    }
  }

  // Register aria-labelledby, aria-describedby and interestfor relations.
  UpdateReverseTextRelations(element);

  // Register aria-activedescendant.
  UpdateReverseActiveDescendantRelations(element);

  // Register aria-controls, aria-details, aria-errormessage, aria-flowto, and
  // aria-actions.
  UpdateReverseOtherRelations(element);
}

#if AX_FAIL_FAST_BUILD()
void AXRelationCache::CheckRelationsCached(Element& element) {
  if (!is_initialized_) {
    return;
  }
  CheckElementWasProcessed(element);

  const bool has_attributes = !element.AttributesWithoutUpdate().IsEmpty();
  const bool has_element_internals = element.GetElementInternals();
  if (!has_attributes && !has_element_internals) {
    return;
  }

  // Check aria-owns.
  if (has_element_internals ||
      element.CouldHaveAttribute(html_names::kAriaOwnsAttr)) {
    Vector<AtomicString> owns_ids;
    HeapVector<Member<Element>> owns_elements;
    GetRelationTargets(element, html_names::kAriaOwnsAttr, owns_ids,
                       owns_elements);
    for (const auto& owns_id : owns_ids) {
      CHECK(aria_owns_id_map_.Contains(owns_id))
          << element << " with aria-owns=" << owns_id
          << " and DOMNodeId=" << DOMNodeIds::ExistingIdForNode(&element)
          << " should already be in cache.";
    }
    for (const Member<Element>& owns_element : owns_elements) {
      DOMNodeId owns_dom_node_id =
          DOMNodeIds::ExistingIdForNode(owns_element.Get());
      CHECK(owns_dom_node_id && aria_owns_node_map_.Contains(owns_dom_node_id))
          << element << " with ariaOwnsElements including " << owns_element
          << " and DOMNodeId=" << DOMNodeIds::ExistingIdForNode(&element)
          << " should already be in cache.";
    }
  }

  // Check <label for>.
  // TODO(crbug.com/41469336): Track reverse relations set via explicitly set
  // attr-elements for htmlFor, when/if this is supported.
  if (has_attributes && IsA<HTMLLabelElement>(element)) {
    const auto& for_id = element.FastGetAttribute(html_names::kForAttr);
    if (!for_id.empty()) {
      CHECK(all_previously_seen_label_target_ids_.Contains(for_id))
          << element << " <label for=" << for_id
          << " with DOMNodeId=" << DOMNodeIds::ExistingIdForNode(&element)
          << " should already be in cache.";
    }
  }

  // Check aria-labelledby, aria-describedby and interestfor.
  for (const auto& [attribute, filter] : GetTextRelationAttributes()) {
    if (!has_element_internals && !element.CouldMatchFilter(filter)) {
      continue;
    }
    Vector<AtomicString> text_relation_ids;
    HeapVector<Member<Element>> text_relation_elements;
    GetRelationTargets(element, attribute, text_relation_ids,
                       text_relation_elements);

    for (const auto& text_relation_id : text_relation_ids) {
      CHECK(aria_text_relations_id_map_.Contains(text_relation_id))
          << element << " with " << attribute << "=" << text_relation_id
          << " and DOMNodeId=" << DOMNodeIds::ExistingIdForNode(&element)
          << " should already be in cache.";
    }
    for (const Member<Element>& text_relation_element :
         text_relation_elements) {
      DOMNodeId text_relation_dom_node_id =
          DOMNodeIds::ExistingIdForNode(text_relation_element.Get());
      CHECK(text_relation_dom_node_id &&
            aria_text_relations_node_map_.Contains(text_relation_dom_node_id))
          << element << " with " << attribute
          << "-associated elements including " << text_relation_element
          << " and DOMNodeId=" << DOMNodeIds::ExistingIdForNode(&element)
          << " should already be in cache.";
    }
  }

  // Check aria-activedescendant.
  if (has_element_internals ||
      element.CouldHaveAttribute(html_names::kAriaActivedescendantAttr)) {
    AtomicString activedescendant_id;
    Element* active_descendant_element = nullptr;
    GetSingleRelationTarget(element, html_names::kAriaActivedescendantAttr,
                            activedescendant_id, &active_descendant_element);
    if (!activedescendant_id.empty()) {
      CHECK(aria_activedescendant_id_map_.Contains(activedescendant_id))
          << element << " with aria-activedescendant=" << activedescendant_id
          << " and DOMNodeId=" << DOMNodeIds::ExistingIdForNode(&element)
          << " should already be in cache.";
    } else if (active_descendant_element) {
      DOMNodeId active_descendant_dom_node_id =
          DOMNodeIds::ExistingIdForNode(active_descendant_element);
      CHECK(active_descendant_dom_node_id &&
            aria_activedescendant_node_map_.Contains(
                active_descendant_dom_node_id))
          << element << " with ariaActiveDescendantElement "
          << active_descendant_element
          << " and DOMNodeId=" << DOMNodeIds::ExistingIdForNode(&element)
          << " should already be in cache.";
    }
  }
}

void AXRelationCache::CheckElementWasProcessed(Element& element) {
  DOMNodeId node_id = DOMNodeIds::ExistingIdForNode(&element);
  if (node_id && processed_elements_.Contains(node_id)) {
    return;
  }

  // Find first ancestor that was not processed.
  Node* ancestor = &element;
  while (true) {
    Node* next_ancestor = FlatTreeTraversal::Parent(*ancestor);
    if (!next_ancestor) {
      break;
    }
    if (!IsA<Element>(next_ancestor)) {
      break;
    }

    node_id = DOMNodeIds::ExistingIdForNode(next_ancestor);
    if (node_id && processed_elements_.Contains(node_id)) {
      // next_ancestor was not processed, therefore ancestor is the
      // top unprocessed node.
      break;
    }
    ancestor = next_ancestor;
  }

  AXObject* obj = Get(ancestor);
  NOTREACHED()
      << "The following element was attached to the document, but "
         "UpdateCacheAfterNodeIsAttached() was never called with it, and it "
         "did not exist when the cache was first initialized:"
      << "\n* Element: " << ancestor
      << "\n* LayoutObject: " << ancestor->GetLayoutObject()
      << "\n* AXObject: " << obj << "\n"
      << (obj && obj->ParentObjectIncludedInTree()
              ? obj->ParentObjectIncludedInTree()->GetAXTreeForThis()
              : "");
}
#endif  // AX_FAIL_FAST_BUILD()

void AXRelationCache::ProcessUpdatesWithCleanLayout() {
  while (!owner_axids_to_update_.empty() ||
         !child_axids_to_restore_parent_.empty()) {
    RestorePendingParents();

    if (!owner_axids_to_update_.empty()) {
      HashSet<DOMNodeId> old_owner_axids_to_update;
      old_owner_axids_to_update.swap(owner_axids_to_update_);

      for (DOMNodeId aria_owner_axid : old_owner_axids_to_update) {
        AXObject* obj = ObjectFromAXID(aria_owner_axid);
        if (!obj) {
          owner_axids_to_update_.erase(aria_owner_axid);
          continue;
        }

        if (!UpdateAriaOwnsWithCleanLayout(obj)) {
          // Processing can requeue the same owner even when its validated
          // mapping is unchanged. Drop only that redundant self-requeue; other
          // owners queued while processing remain pending.
          owner_axids_to_update_.erase(aria_owner_axid);
        }

        RestorePendingParents();
      }
    }
  }
}

void AXRelationCache::RestorePendingParents() {
  // Prevent reentrant calls; the while loop will ensure
  // `child_axids_to_restore_parent_` is completely drained.
  if (is_restoring_parents_) {
    return;
  }
  base::AutoReset<bool> restoring(&is_restoring_parents_, true);
  while (!child_axids_to_restore_parent_.empty()) {
    // This swap is both to clear `child_axids_to_restore_parent_` and to
    // prevent iterator invalidation if `MaybeRestoreParentOfOwnedChild()`
    // recursively calls `RemoveAXID()`.
    HashSet<DOMNodeId> old_child_axids;
    old_child_axids.swap(child_axids_to_restore_parent_);
    for (DOMNodeId child_axid : old_child_axids) {
      if (aria_owned_child_to_owner_mapping_.Contains(child_axid)) {
        continue;
      }
      AXObject* child = ObjectFromAXID(child_axid);
      if (child && !child->IsMissingParent()) {
        continue;
      }
      MaybeRestoreParentOfOwnedChild(child_axid);
    }
  }
}

void AXRelationCache::QueueOwnerToUpdate(AXObject* owner) {
  DCHECK(owner);
  DCHECK(!owner->IsDetached());
  owner_axids_to_update_.insert(owner->AXObjectID());
}

void AXRelationCache::MarkImageMapsDirty() {
  has_dirty_image_maps_ = true;
  object_cache_->ScheduleAXUpdate();
}

void AXRelationCache::MaybeMarkImageMapsDirty(const Node& node) {
  if (IsA<HTMLMapElement>(node) ||
      (IsA<HTMLImageElement>(node) &&
       To<Element>(node).FastHasAttribute(html_names::kUsemapAttr))) {
    MarkImageMapsDirty();
  }
}

HeapVector<Member<Element>>
AXRelationCache::DetachStaleImageMapsWithCleanLayout() {
  HeapVector<Member<Element>> images_with_changed_map;
  if (!has_dirty_image_maps_) {
    return images_with_changed_map;
  }
  has_dirty_image_maps_ = false;
  DetachStaleImageMapsInDocument(object_cache_->GetDocument(),
                                 images_with_changed_map);
  if (Document* popup = object_cache_->GetPopupDocumentIfShowing()) {
    DetachStaleImageMapsInDocument(*popup, images_with_changed_map);
  }
  return images_with_changed_map;
}

void AXRelationCache::DetachStaleImageMapsInDocument(
    Document& document,
    HeapVector<Member<Element>>& images_with_changed_map) {
  HashSet<AtomicString> earlier_usemap_names;
  auto used_earlier = [&](const AtomicString& name) {
    return !name.empty() && earlier_usemap_names.Contains(name);
  };

  // O(N) time complexity to images in the document.
  for (Element* image : *document.images()) {
    const AtomicString& usemap =
        image->FastGetAttribute(html_names::kUsemapAttr);
    // Look up the image's DOM HTMLMapElement (no AXObject involved).
    HTMLMapElement* map = AXObject::GetMapForImage(image);

    // Only map->ImageElement() (the first image in the document where
    // MatchesUseMap() is true) gets the map's children.
    if (map && (!map->MatchesUseMap(usemap) || used_earlier(map->GetName()) ||
                used_earlier(map->GetIdAttribute()))) {
      map = nullptr;
    }
    // Record the target name so we can reject later images that point to the
    // same map.
    if (usemap.length() > 1) {
      earlier_usemap_names.insert(AtomicString(StringView(usemap, 1)));
    }
    // Get the existing AXObject for the image.
    AXObject* ax_image = Get(image);
    // Use the AXObject's children to look up its DOM HTMLMapElement.
    HTMLMapElement* cached_map = GetMapOfCachedChildren(ax_image);

    // If what the DOM map should be & the DOM map we looked up from the
    // AXTree agree, then we don't need to do any recalculation.
    if (cached_map == map) {
      continue;
    }

    // If we have an existing map in AX remove stale children now, so that no
    // queued update reaches them.
    if (cached_map) {
      object_cache_->RemoveImageMapChildren(*ax_image);
    }
    images_with_changed_map.push_back(image);
  }
}

void AXRelationCache::RebuildImageMapsWithCleanLayout(
    const HeapVector<Member<Element>>& images) {
  for (Element* image : images) {
    if (AXObject* ax_image = Get(image)) {
      object_cache_->ChildrenChangedWithCleanLayout(image, ax_image);
      // ChildrenChangedWithCleanLayout() defers rebuilding to FinalizeTree().
      // Rebuild now so any aria-owns in the <map> is queued before relations
      // are processed.
      ax_image->UpdateChildrenIfNecessary();
    }
  }
}

bool AXRelationCache::IsDirty() const {
  return !owner_axids_to_update_.empty() ||
         !child_axids_to_restore_parent_.empty() || has_dirty_image_maps_;
}

bool AXRelationCache::IsAriaOwned(const AXObject* child, bool check) const {
  if (!child)
    return false;
  DCHECK(!child->IsDetached()) << "Child was detached: " << child;
  bool is_owned =
      aria_owned_child_to_owner_mapping_.Contains(child->AXObjectID());
  if (is_owned) {
    return true;
  }

  if (!check) {
    return false;
  }

  // Ensure that unowned objects have the expected parent.
  AXObject* parent = child->ParentObjectIfPresent();
  if (parent && parent->GetElement() && child->GetElement() &&
      !child->GetElement()->IsPseudoElement()) {
    Node* natural_parent = AXObject::GetParentNodeForComputeParent(
        *object_cache_, child->GetElement());
    if (parent->GetNode() != natural_parent) {
      std::ostringstream msg;
      msg << "Unowned child should have natural parent:"
          << "\n* Child: " << child << "\n* Actual parent: " << parent
          << "\n* Natural ax parent: " << object_cache_->Get(natural_parent)
          << "\n* Natural dom parent: " << natural_parent << " #"
          << natural_parent->GetDomNodeId() << "\n* Owners to update:";
      for (AXID id : owner_axids_to_update_) {
        msg << " " << id;
      }
      // TODO(crbug.com/500774800): Investigate and convert to CHECK.
      DCHECK(false) << msg.str();
    }
  }

  return false;
}

AXObject* AXRelationCache::GetAriaOwnedParent(const AXObject* child) const {
  // Child IDs may still be present in owning parents whose list of children
  // have been marked as requiring an update, but have not been updated yet.
  HashMap<AXID, AXID>::const_iterator iter =
      aria_owned_child_to_owner_mapping_.find(child->AXObjectID());
  if (iter == aria_owned_child_to_owner_mapping_.end())
    return nullptr;
  return ObjectFromAXID(iter->value);
}

AXObject* AXRelationCache::ValidatedAriaOwner(const AXObject* child) {
  if (!child->GetNode()) {
    return nullptr;
  }
  AXObject* owner = GetAriaOwnedParent(child);
  if (!owner || IsValidOwnsRelation(owner, *child->GetNode())) {
    return owner;
  }
  AXID child_axid = child->AXObjectID();
  RemoveOwnedRelation(child_axid);
  MaybeRestoreParentOfOwnedChild(child_axid);
  return nullptr;
}

void AXRelationCache::GetRelationTargets(
    const Element& source,
    const QualifiedName& attr_name,
    Vector<AtomicString>& target_ids,
    HeapVector<Member<Element>>& target_elements) {
  const AtomicString& ids = source.FastGetAttribute(attr_name);
  if (!ids.empty()) {
    // If the attribute is set to an ID list string, the IDs are the primary key
    // for the relation.
    SpaceSplitString split_ids(ids);
    target_ids.append_range(split_ids);
    return;
  }

  // `Element::SetElementAttribute` and `Element::SetElementArrayAttribute`
  // always set the content attribute to `g_empty_atom` (`!ids.IsNull()`).
  if (!ids.IsNull()) {
    if (auto* explicitly_set_elements =
            source.GetExplicitlySetElementsForAttr(attr_name)) {
      for (const WeakMember<Element>& element : *explicitly_set_elements) {
        target_elements.push_back(element);
      }
      return;
    }
  }

  const ElementInternals* element_internals = source.GetElementInternals();
  if (!element_internals) {
    return;
  }

  if (ids.IsNull()) {
    const AtomicString& internals_ids =
        element_internals->FastGetAttribute(attr_name);
    if (!internals_ids.empty()) {
      SpaceSplitString split_ids(internals_ids);
      target_ids.append_range(split_ids);
      return;
    }
  }

  if (const FrozenArray<Element>* element_internals_attr_elements =
          element_internals->GetElementArrayAttribute(attr_name)) {
    target_elements = element_internals_attr_elements->AsVector();
  }
}

void AXRelationCache::UpdateReverseRelations(
    Element& source,
    const QualifiedName& attr_name,
    TargetIdToSourceNodeMap& id_map,
    TargetNodeToSourceNodeMap& node_map) {
  Vector<AtomicString> target_ids;
  HeapVector<Member<Element>> target_elements;
  GetRelationTargets(source, attr_name, target_ids, target_elements);
  UpdateReverseIdAttributeRelations(id_map, &source, target_ids);
  Vector<DOMNodeId> target_nodes;
  for (const Member<Element>& element : target_elements) {
    target_nodes.push_back(element->GetDomNodeId());
  }
  UpdateReverseElementAttributeRelations(node_map, &source, target_nodes);
}

void AXRelationCache::GetSingleRelationTarget(const Element& source,
                                              const QualifiedName& attr_name,
                                              AtomicString& target_id,
                                              Element** element) {
  const AtomicString& id = source.FastGetAttribute(attr_name);
  if (!id.empty()) {
    target_id = id;
    return;
  }

  if (!id.IsNull()) {
    if (auto* explicitly_set_elements =
            source.GetExplicitlySetElementsForAttr(attr_name);
        explicitly_set_elements && !explicitly_set_elements->empty()) {
      DCHECK_EQ(explicitly_set_elements->size(), 1u);
      *element = explicitly_set_elements->begin()->Get();
      return;
    }
  }

  const ElementInternals* element_internals = source.GetElementInternals();
  if (!element_internals) {
    return;
  }

  if (id.IsNull()) {
    const AtomicString& internals_id =
        element_internals->FastGetAttribute(attr_name);
    if (!internals_id.empty()) {
      target_id = internals_id;
      return;
    }
  }

  if (const FrozenArray<Element>* element_internals_attr_elements =
          element_internals->GetElementArrayAttribute(attr_name);
      element_internals_attr_elements &&
      !element_internals_attr_elements->empty()) {
    DCHECK_EQ(element_internals_attr_elements->size(), 1u);
    *element = element_internals_attr_elements->at(0).Get();
  }
}

void AXRelationCache::UpdateReverseSingleRelation(
    Element& source,
    const QualifiedName& attr_name,
    TargetIdToSourceNodeMap& id_map,
    TargetNodeToSourceNodeMap& node_map) {
  AtomicString target_id;
  Element* target_element = nullptr;
  GetSingleRelationTarget(source, attr_name, target_id, &target_element);

  if (!target_id.empty()) {
    UpdateReverseIdAttributeRelations(id_map, &source, {target_id});
    return;
  }

  if (!target_element) {
    return;
  }

  Vector<DOMNodeId> target_nodes;
  target_nodes.push_back(target_element->GetDomNodeId());
  UpdateReverseElementAttributeRelations(node_map, &source, target_nodes);
}

// Update reverse relation map, where source is related to target_ids.
void AXRelationCache::UpdateReverseIdAttributeRelations(
    TargetIdToSourceNodeMap& id_map,
    Node* source,
    const Vector<AtomicString>& target_ids) {
  // Add entries to reverse map.
  for (const AtomicString& target_id : target_ids) {
    auto result = id_map.insert(target_id, HashSet<DOMNodeId>());
    result.stored_value->value.insert(source->GetDomNodeId());
  }
}

// Update reverse relation map, where source is related to
// target_elements.
void AXRelationCache::UpdateReverseElementAttributeRelations(
    TargetNodeToSourceNodeMap& node_map,
    Node* source,
    const Vector<DOMNodeId>& target_nodes) {
  // Add entries to reverse map.
  for (const DOMNodeId& target_node : target_nodes) {
    auto result = node_map.insert(target_node, HashSet<DOMNodeId>());
    result.stored_value->value.insert(source->GetDomNodeId());
  }
}

const AXRelationCache::TextRelationAttributeArray&
AXRelationCache::GetTextRelationAttributes() {
  // The interestfor target is included because, when it is a plain hint, it
  // supplies the name or description of the invoker. As with aria-describedby,
  // being a relation target keeps the subtree of a hidden target in the tree.
  // This is also needed to tell whether a hidden popover is a plain or a rich
  // hint. See AXNodeObject::TextAlternativeFromTooltip() and
  // AXObject::GetRichHintTargetPopover().
  static base::NoDestructor<TextRelationAttributeArray> text_attributes(
      TextRelationAttributeArray{
          {{html_names::kAriaLabelledbyAttr,
            Element::FilterForAttribute(html_names::kAriaLabelledbyAttr)},
           {html_names::kAriaLabeledbyAttr,
            Element::FilterForAttribute(html_names::kAriaLabeledbyAttr)},
           {html_names::kAriaDescribedbyAttr,
            Element::FilterForAttribute(html_names::kAriaDescribedbyAttr)},
           {html_names::kInterestforAttr,
            Element::FilterForAttribute(html_names::kInterestforAttr)}}});
  return *text_attributes;
}

void AXRelationCache::UpdateReverseTextRelations(Element& source) {
  const bool has_element_internals = source.GetElementInternals();
  if (!has_element_internals && source.AttributesWithoutUpdate().IsEmpty()) {
    return;
  }
  for (const auto& [attribute, filter] : GetTextRelationAttributes()) {
    if (has_element_internals || source.CouldMatchFilter(filter)) {
      UpdateReverseTextRelations(source, attribute);
    }
  }
}

void AXRelationCache::UpdateReverseTextRelations(
    Element& source,
    const QualifiedName& attr_name) {
  Vector<AtomicString> id_vector;
  HeapVector<Member<Element>> target_elements;
  GetRelationTargets(source, attr_name, id_vector, target_elements);
  UpdateReverseIdAttributeTextRelations(source, id_vector);
  UpdateReverseElementAttributeTextRelations(source, target_elements);
}

void AXRelationCache::UpdateReverseIdAttributeTextRelations(
    Element& source,
    const Vector<AtomicString>& target_ids) {
  if (target_ids.empty()) {
    return;
  }

  Vector<AtomicString> new_target_ids;
  for (const AtomicString& id : target_ids) {
    if (aria_text_relations_id_map_.Contains(id)) {
      continue;
    }
    new_target_ids.push_back(id);
  }

  // Update the target ids so that the point back to the relation source node.
  UpdateReverseIdAttributeRelations(aria_text_relations_id_map_, &source,
                                    target_ids);

  // Mark all of the new text relation targets dirty.
  TreeScope& scope = source.GetTreeScope();
  for (const AtomicString& id : new_target_ids) {
    MarkNewRelationTargetDirty(scope.getElementById(id));
  }
}

void AXRelationCache::UpdateReverseElementAttributeTextRelations(
    Element& source,
    const HeapVector<Member<Element>>& target_elements) {
  if (target_elements.empty()) {
    return;
  }

  Vector<DOMNodeId> target_nodes;
  HeapVector<Member<Element>> new_target_elements;
  for (const Member<Element>& element : target_elements) {
    DOMNodeId dom_node_id = element->GetDomNodeId();
    target_nodes.push_back(dom_node_id);

    if (!aria_text_relations_node_map_.Contains(dom_node_id)) {
      new_target_elements.push_back(element);
    }
  }

  // Update the target nodes so that they point back to the relation source
  // node.
  UpdateReverseElementAttributeRelations(aria_text_relations_node_map_, &source,
                                         target_nodes);

  // Mark all of the new text relation targets dirty.
  for (const Member<Element>& element : new_target_elements) {
    MarkNewRelationTargetDirty(element.Get());
  }
}

void AXRelationCache::UpdateReverseActiveDescendantRelations(Element& source) {
  const bool has_element_internals = source.GetElementInternals();
  if (!has_element_internals && source.AttributesWithoutUpdate().IsEmpty()) {
    return;
  }
  if (has_element_internals ||
      source.CouldHaveAttribute(html_names::kAriaActivedescendantAttr)) {
    UpdateReverseSingleRelation(source, html_names::kAriaActivedescendantAttr,
                                aria_activedescendant_id_map_,
                                aria_activedescendant_node_map_);
  }
}

void AXRelationCache::UpdateReverseOwnsRelations(Element& source) {
  const bool has_element_internals = source.GetElementInternals();
  if (!has_element_internals && source.AttributesWithoutUpdate().IsEmpty()) {
    return;
  }
  if (has_element_internals ||
      source.CouldHaveAttribute(html_names::kAriaOwnsAttr)) {
    UpdateReverseRelations(source, html_names::kAriaOwnsAttr, aria_owns_id_map_,
                           aria_owns_node_map_);
  }
}

const AXRelationCache::OtherRelationAttributeArray&
AXRelationCache::GetOtherRelationAttributes() {
  static base::NoDestructor<OtherRelationAttributeArray> attributes(
      OtherRelationAttributeArray{
          {{html_names::kAriaControlsAttr,
            Element::FilterForAttribute(html_names::kAriaControlsAttr)},
           {html_names::kAriaDetailsAttr,
            Element::FilterForAttribute(html_names::kAriaDetailsAttr)},
           {html_names::kAriaErrormessageAttr,
            Element::FilterForAttribute(html_names::kAriaErrormessageAttr)},
           {html_names::kAriaFlowtoAttr,
            Element::FilterForAttribute(html_names::kAriaFlowtoAttr)},
           {html_names::kAriaActionsAttr,
            Element::FilterForAttribute(html_names::kAriaActionsAttr)},
           {html_names::kCommandforAttr,
            Element::FilterForAttribute(html_names::kCommandforAttr)},
           {html_names::kPopovertargetAttr,
            Element::FilterForAttribute(html_names::kPopovertargetAttr)},
           // Used by the FilterableSelect feature for <input filter=select_id>.
           {html_names::kFilterAttr,
            Element::FilterForAttribute(html_names::kFilterAttr)}}});
  return *attributes;
}

// static
bool AXRelationCache::IsOtherRelationAttribute(const QualifiedName& attr_name) {
  for (const auto& [attribute, filter] : GetOtherRelationAttributes()) {
    if (attribute == attr_name) {
      return true;
    }
  }
  return false;
}

void AXRelationCache::UpdateReverseOtherRelations(Element& source) {
  const bool has_element_internals = source.GetElementInternals();
  if (!has_element_internals && source.AttributesWithoutUpdate().IsEmpty()) {
    return;
  }
  for (const auto& [attribute, filter] : GetOtherRelationAttributes()) {
    if (has_element_internals || source.CouldMatchFilter(filter)) {
      UpdateReverseRelations(source, attribute, aria_other_relations_id_map_,
                             aria_other_relations_node_map_);
    }
  }
}

void AXRelationCache::MarkNewRelationTargetDirty(Node* target) {
  // Mark root of label dirty so that we can change inclusion states as
  // necessary (label subtrees are included in the tree even if hidden).
  if (object_cache_->lifecycle().StateAllowsImmediateTreeUpdates()) {
    // WHen the relation cache is first initialized, we are already in
    // processing deferred events, and must manually invalidate the
    // cached values (is_used_for_label_or_description may have changed).
    if (AXObject* ax_target = Get(target)) {
      ax_target->InvalidateCachedValues(
          TreeUpdateReason::kNewRelationTargetDirty);
    }
    // Must use clean layout method.
    object_cache_->MarkElementDirtyWithCleanLayout(target);
  } else {
    // This will automatically invalidate the cached values of the target.
    object_cache_->MarkElementDirty(target);
  }
}

// ContainsCycle() should:
// * Return true when a cycle is an authoring error, but not an error in Blink.
// * CHECK failure when Blink should have caught this error earlier ... we
//   should have never gotten into this state.
//
// For example, if a web page specifies that grandchild owns it's grandparent,
// what should happen is the ContainsCycle will start at the grandchild and go
// up, finding that it's grandparent is already in the ancestor chain, and
// return false, thus disallowing the relation. However, if on the way to the
// root, it discovers that any other two objects are repeated in the ancestor
// chain, this is unexpected, and results in the CHECK() failure.
static bool ContainsCycle(AXObject* owner, Node& child_node) {
  if (FlatTreeTraversal::IsDescendantOf(*owner->GetNode(), child_node)) {
    // A DOM descendant cannot own its ancestor.
    return true;
  }
  HashSet<AXID> visited;
  // Walk up the parents of the owner object, make sure that this child
  // doesn't appear there, as that would create a cycle.
  for (AXObject* ancestor = owner; ancestor;
       ancestor = ancestor->ParentObject()) {
    if (ancestor->GetNode() == &child_node) {
      return true;
    }
    CHECK(visited.insert(ancestor->AXObjectID()).is_new_entry)
        << "Cycle in unexpected place:\n"
        << "* Owner = " << owner << "* Child = " << child_node;
  }
  return false;
}

bool AXRelationCache::IsValidOwnsRelation(AXObject* owner,
                                          Node& child_node) const {
  if (!IsValidOwner(owner)) {
    return false;
  }

  if (!IsValidOwnedChild(child_node)) {
    return false;
  }

  // If this child is already aria-owned by a different owner, continue.
  // It's an author error if this happens and we don't worry about which of
  // the two owners wins ownership, as long as only one of them does.
  if (AXObject* child = object_cache_->Get(&child_node)) {
    if (IsAriaOwned(child) && GetAriaOwnedParent(child) != owner) {
      return false;
    }
  }

  // You can't own yourself or an ancestor!
  if (ContainsCycle(owner, child_node)) {
    return false;
  }

  return true;
}

// static
bool AXRelationCache::IsValidOwner(AXObject* owner) {
  if (!owner->GetNode()) {
    NOTREACHED() << "Cannot use aria-owns without a node on both ends";
  }

  // Can't have element children.
  // <br> is special in that it is allowed to have inline textbox children,
  // but no element children.
  if (!owner->CanHaveChildren() || IsA<HTMLBRElement>(owner->GetNode())) {
    return false;
  }

  // An aria-owns is disallowed on editable roots and atomic text fields, such
  // as <input>, <textarea> and content editables, otherwise the result would be
  // unworkable and totally unexpected on the browser side.
  if (owner->IsTextField())
    return false;

  // A frame/iframe/fencedframe can only parent a document.
  if (AXObject::IsFrame(owner->GetNode()))
    return false;

  // Images can only use <img usemap> to "own" <area> children.
  // This requires special parenting logic, and aria-owns is prevented here in
  // order to keep things from getting too complex.
  if (owner->RoleValue() == ax::mojom::blink::Role::kImage)
    return false;

  // Many types of nodes cannot be used as parent in normal situations.
  // These rules also apply to allowing aria-owns.
  if (!AXObject::CanComputeAsNaturalParent(owner->GetNode()))
    return false;

  // Per ARIA, "User agents MUST NOT resolve aria-owns when it is set on an
  // element that has been excluded from the accessibility tree."
  // https://w3c.github.io/aria/#aria-owns
  //
  // aria-hidden owners: also problematic for cycles, and does not solve a
  // known use case. Easiest to omit the possibility.
  if (owner->IsAriaHidden())
    return false;

  // Owners hidden via style, e.g. display:none (including via the hidden
  // attribute), visibility:hidden, or a descendant of such an element. The
  // referenced elements remain in their natural position in the tree, which
  // also keeps the name-from-contents of their natural parent intact.
  // Note that aria-owned children are already required to have a layout object
  // (see IsValidOwnedChild()), so this only closes the gap on the owner side.
  if (owner->IsHiddenViaStyle()) {
    return false;
  }

  return true;
}

// static
bool AXRelationCache::IsValidOwnedChild(Node& child_node) {
  Element* child_element = DynamicTo<Element>(child_node);
  if (!child_element) {
    return false;
  }

  // Require a layout object, in order to avoid strange situations where
  // a node tries to parent an AXObject that cannot exist because its node
  // cannot partake in layout tree building (e.g. unused fallback content of a
  // media element). This is the simplest way to avoid many types of abnormal
  // situations, and there's no known use case for pairing aria-owns with
  // invisible content.
  if (!child_node.GetLayoutObject()) {
    return false;
  }

  // An area can't be owned, only parented by <img usemap>.
  if (IsA<HTMLAreaElement>(child_node)) {
    return false;
  }

  // <select> options can only be children of AXMenuListPopup or AXListBox.
  if (IsA<HTMLOptionElement>(child_node) ||
      IsA<HTMLOptGroupElement>(child_node)) {
    return false;
  }

  // aria-hidden is problematic for cycles, and does not solve a known use case.
  // Easiest to omit the possibility.
  if (AXObject::IsAriaAttributeTrue(*child_element,
                                    html_names::kAriaHiddenAttr)) {
    return false;
  }

  return true;
}

void AXRelationCache::UnmapOwnedChildrenWithCleanLayout(
    const AXObject* owner,
    const Vector<AXID>& removed_child_ids,
    Vector<AXID>& unparented_child_ids) {
  DCHECK(owner);
  DCHECK(!owner->IsDetached());
  for (AXID removed_child_id : removed_child_ids) {
    // Find the AXObject for the child that this owner no longer owns.
    AXObject* removed_child = ObjectFromAXID(removed_child_id);

    // It's possible that this child has already been owned by some other
    // owner, in which case we don't need to do anything other than marking
    // the original parent dirty.
    if (removed_child && GetAriaOwnedParent(removed_child) != owner) {
      ChildrenChangedWithCleanLayout(removed_child->ParentObjectIfPresent());
      continue;
    }

    // Remove it from the child -> owner mapping so it's not owned by this
    // owner anymore.
    aria_owned_child_to_owner_mapping_.erase(removed_child_id);

    if (removed_child) {
      // Return the unparented children so their parent can be restored after
      // all aria-owns changes are complete.
      unparented_child_ids.push_back(removed_child_id);
    }
  }
}

void AXRelationCache::MapOwnedChildrenWithCleanLayout(
    const AXObject* owner,
    const Vector<AXID>& child_ids) {
  DCHECK(owner);
  DCHECK(!owner->IsDetached());
  for (AXID added_child_id : child_ids) {
    AXObject* added_child = ObjectFromAXID(added_child_id);
    if (!added_child || added_child->IsDetached()) {
      continue;
    }

    // Invalidating ensures that cached "included in tree" state is recomputed
    // on objects with changed ownership -- owned children must always be
    // included in the tree.
    added_child->InvalidateCachedValues(TreeUpdateReason::kUpdateAriaOwns);

    // Add this child to the mapping from child to owner.
    aria_owned_child_to_owner_mapping_.Set(added_child_id, owner->AXObjectID());

    // Now detach the object from its original parent and call childrenChanged
    // on the original parent so that it can recompute its list of children.
    AXObject* original_parent = added_child->ParentObjectIfPresent();
    if (original_parent != owner) {
      if (original_parent) {
        added_child->DetachFromParentNoNotify();
      }
      added_child->SetParent(const_cast<AXObject*>(owner));
      if (original_parent) {
        ChildrenChangedWithCleanLayout(original_parent);
        // Reparenting detection requires the parent of the original parent to
        // be reserialized.
        // This change prevents several DumpAccessibilityEventsTest failures:
        // - AccessibilityEventsSubtreeReparentedViaAriaOwns/linux
        // - AccessibilityEventsSubtreeReparentedViaAriaOwns2/linux
        // TODO(crbug.com/1299031) Find out why this is necessary.
        object_cache_->MarkAXObjectDirtyWithCleanLayout(
            original_parent->ParentObject());
      }
    }
    added_child->UpdateCachedAttributeValuesIfNeeded(false);

    // Re-evaluate the role since its required parent context is now satisfied.
    if (added_child->RoleValue() !=
        added_child->DetermineRawAriaRoleWithContext()) {
      added_child->UpdateRole();
    }

    // If the added child had a change in an inherited state because of the new
    // owner, that state needs to propagate into the subtree. Remove its
    // descendants so they are re-added with the correct cached states.
    // The new states would also be propagted in FinalizeTree(), but this is
    // safer for certain situations such as the aria-owns + aria-hidden state,
    // where the aria-hidden state could be invalidated late in the cycle due
    // to focus changes.
    if (added_child->ChildrenNeedToUpdateCachedValues()) {
      object_cache_->RemoveSubtree(added_child->GetNode(),
                                   /*remove_root*/ false);
      if (!added_child->IsDetached()) {
        added_child->UpdateChildrenIfNecessary();
      }
      if (owner->IsDetached()) {
        return;
      }
    }
  }
}

void AXRelationCache::UpdateAriaOwnsFromAttrAssociatedElementsWithCleanLayout(
    AXObject* owner,
    const GCedHeapVector<Member<Element>>& attr_associated_elements,
    HeapVector<Member<AXObject>>& validated_owned_children_result,
    bool force) {
  CHECK(!object_cache_->IsFrozen());

  // attr-associated elements have already had their scope validated, but they
  // need to be further validated to determine if they introduce a cycle or are
  // already owned by another element.

  Vector<DOMNodeId> owned_dom_node_ids;
  for (const auto& element : attr_associated_elements) {
    CHECK(element);
    if (!IsValidOwnsRelation(const_cast<AXObject*>(owner), *element)) {
      continue;
    }
    AXObject* child = GetOrCreate(element, owner);
    if (!child) {
      return;
    }
    owned_dom_node_ids.push_back(element->GetDomNodeId());
    validated_owned_children_result.push_back(child);
  }

  // Track reverse relations for future tree updates.
  UpdateReverseElementAttributeRelations(aria_owns_node_map_, owner->GetNode(),
                                         owned_dom_node_ids);

  // Update the internal mappings of owned children.
  UpdateAriaOwnerToChildrenMappingWithCleanLayout(
      owner, validated_owned_children_result, force);
}

void AXRelationCache::ValidatedAriaOwnedChildren(
    const AXObject* owner,
    HeapVector<Member<AXObject>>& validated_owned_children_result) {
  if (!aria_owner_to_children_mapping_.Contains(owner->AXObjectID()))
    return;
  Vector<AXID> current_child_axids =
      aria_owner_to_children_mapping_.at(owner->AXObjectID());
  for (AXID child_id : current_child_axids) {
    AXObject* child = ObjectFromAXID(child_id);
    if (!child) {
      RemoveOwnedRelation(child_id);
    } else if (ValidatedAriaOwner(child) == owner) {
      validated_owned_children_result.push_back(child);
      DCHECK(IsAriaOwned(child))
          << "Owned child not in owned child map:"
          << "\n* Owner = " << owner << "\n* Child = " << child;
    }
  }
}

bool AXRelationCache::UpdateAriaOwnsWithCleanLayout(AXObject* owner,
                                                    bool force) {
  CHECK(!object_cache_->IsFrozen());
  DCHECK(owner);
  Element* element = owner->GetElement();
  if (!element)
    return false;

  DCHECK(!element->GetDocument().NeedsLayoutTreeUpdateForNode(*element));

  Vector<AXID> previously_owned_child_ids;
  auto previous_mapping =
      aria_owner_to_children_mapping_.find(owner->AXObjectID());
  if (previous_mapping != aria_owner_to_children_mapping_.end()) {
    previously_owned_child_ids = previous_mapping->value;
  }

  // A refresh can occur even if not a valid owner, because the old object
  // that |owner| is replacing may have previously been a valid owner. In this
  // case, the old owned child mappings will need to be removed.
  bool is_valid_owner = IsValidOwner(owner);
  if (!force && !is_valid_owner) {
    // Make sure that the owner's children are updated even in the case where
    // aria-owns is empty, or the object is not a valid owner. This protects
    // from ending up with a previous owner containing invalid children.
    ChildrenChangedWithCleanLayout(owner);
    return false;
  }

  HeapVector<Member<AXObject>> owned_children;

  // We first check if the element has an explicitly set aria-owns association.
  // Explicitly set elements are validated when they are read (that they are in
  // a valid scope etc). The content attribute can contain ids that are not
  // legally ownable.
  if (!is_valid_owner) {
    DCHECK(force) << "Should not reach here except when an AXObject was "
                     "invalidated and is being refreshed: "
                  << owner;
  } else if (element && element->HasExplicitlySetAttrAssociatedElements(
                            html_names::kAriaOwnsAttr)) {
    // TODO (crbug.com/41469336): Also check ElementInternals here.
    UpdateAriaOwnsFromAttrAssociatedElementsWithCleanLayout(
        owner,
        *element->GetAttrAssociatedElementsResolvingReferenceTarget(
            html_names::kAriaOwnsAttr),
        owned_children, force);
  } else {
    // Figure out the ids that actually correspond to children that exist
    // and that we can legally own (not cyclical, not already owned, etc.) and
    // update the maps and |validated_owned_children_result| based on that.
    //
    // Figure out the children that are owned by this object and are in the
    // tree.
    TreeScope& scope = element->GetTreeScope();
    SpaceSplitString owned_id_vector(
        AXObject::AriaAttribute(*element, html_names::kAriaOwnsAttr));
    HeapVector<Member<Element>> valid_owned_child_elements;
    for (AtomicString id_name : owned_id_vector) {
      Element* child_element = scope.getElementById(id_name);
      if (!child_element ||
          !IsValidOwnsRelation(const_cast<AXObject*>(owner), *child_element)) {
        continue;
      }
      AXID future_child_axid = child_element->GetDomNodeId();
      HashMap<AXID, AXID>::const_iterator iter =
          aria_owned_child_to_owner_mapping_.find(future_child_axid);
      bool has_previous_owner =
          iter != aria_owned_child_to_owner_mapping_.end();
      if (has_previous_owner && owner->AXObjectID() != iter->value) {
        // Already has a different aria-owns parent.
        continue;
      }

      // Preemptively add the child to owner mapping to satisfy checks
      // that this child is owned, and therefore does not need to be added by
      // any other node who's subtree is eagerly updated during the
      // GetOrCreate() call, as this call recursively fills out subtrees.
      aria_owned_child_to_owner_mapping_.Set(future_child_axid,
                                             owner->AXObjectID());
      if (!has_previous_owner) {
        // Force UpdateAriaOwnerToChildrenMappingWithCleanLayout() to map
        // the new owner.
        force = true;
      }
      valid_owned_child_elements.emplace_back(child_element);
    }

    for (Element* child_element : valid_owned_child_elements) {
      AXObject* child = GetOrCreate(child_element, owner);
      if (child) {
        owned_children.push_back(child);
      }
    }
  }

  // Update the internal validated mapping of owned children. This will
  // fire an event if the mapping has changed.
  UpdateAriaOwnerToChildrenMappingWithCleanLayout(owner, owned_children, force);
  if (owner->IsDetached()) {
    return !previously_owned_child_ids.empty();
  }

  auto updated_mapping =
      aria_owner_to_children_mapping_.find(owner->AXObjectID());
  if (updated_mapping == aria_owner_to_children_mapping_.end()) {
    return !previously_owned_child_ids.empty();
  }
  return previously_owned_child_ids != updated_mapping->value;
}

void AXRelationCache::UpdateAriaOwnerToChildrenMappingWithCleanLayout(
    AXObject* owner,
    HeapVector<Member<AXObject>>& validated_owned_children_result,
    bool force) {
  DCHECK(owner);
  if (!owner->CanHaveChildren())
    return;

  Vector<AXID> validated_owned_child_axids;
  for (auto& child : validated_owned_children_result) {
    validated_owned_child_axids.push_back(child->AXObjectID());
  }

  // Compare this to the current list of owned children, and exit early if
  // there are no changes.
  Vector<AXID> previously_owned_child_ids;
  auto it = aria_owner_to_children_mapping_.find(owner->AXObjectID());
  if (it != aria_owner_to_children_mapping_.end()) {
    previously_owned_child_ids = it->value;
  }

  // Only force the refresh if there was or will be owned children; otherwise,
  // there is nothing to refresh even for a new AXObject replacing an old owner.
  if (previously_owned_child_ids == validated_owned_child_axids &&
      (!force || previously_owned_child_ids.empty())) {
    ChildrenChangedWithCleanLayout(owner);
    return;
  }

  // The list of owned children has changed. Even if they were just reordered,
  // to be safe and handle all cases we remove all of the current owned
  // children and add the new list of owned children.
  Vector<AXID> unparented_child_ids;
  UnmapOwnedChildrenWithCleanLayout(owner, previously_owned_child_ids,
                                    unparented_child_ids);

  // Update the mapping from the owner to the list of child IDs first, so that
  // if any child or its descendants are removed during
  // MapOwnedChildrenWithCleanLayout (e.g. via RemoveSubtree),
  // RemoveOwnedRelation() will find the owner in
  // aria_owner_to_children_mapping_.
  if (validated_owned_child_axids.empty()) {
    aria_owner_to_children_mapping_.erase(owner->AXObjectID());
  } else {
    aria_owner_to_children_mapping_.Set(owner->AXObjectID(),
                                        validated_owned_child_axids);
  }

  MapOwnedChildrenWithCleanLayout(owner, validated_owned_child_axids);

#if DCHECK_IS_ON()
  if (!owner->IsDetached()) {
    // Owned children must be in tree to avoid serialization issues.
    for (AXObject* child : validated_owned_children_result) {
      if (!child || child->IsDetached()) {
        continue;
      }
      DCHECK(IsAriaOwned(child));
      DCHECK(child->ComputeIsIgnoredButIncludedInTree())
          << "Owned child not in tree: " << child
          << "\nRecompute included in tree: "
          << child->ComputeIsIgnoredButIncludedInTree();
    }
  }
#endif

  // Ensure that objects that have lost their parent have one, or that their
  // subtree is pruned if there is no available parent.
  for (AXID unparented_child_id : unparented_child_ids) {
    if (validated_owned_child_axids.Contains(unparented_child_id)) {
      continue;
    }
    // Recompute the real parent and cache it.
    if (AXObject* ax_unparented = ObjectFromAXID(unparented_child_id)) {
      // Invalidating ensures that cached "included in tree" state is recomputed
      // on objects with changed ownership -- owned children must always be
      // included in the tree.
      ax_unparented->InvalidateCachedValues(TreeUpdateReason::kUpdateAriaOwns);

      // Find the unparented child's new parent, and reparent it to that
      // back to its real parent in the tree by finding  its current parent,
      // marking that dirty and detaching from that parent.
      AXObject* original_parent = ax_unparented->ParentObjectIfPresent();

      // Recompute the real parent .
      ax_unparented->DetachFromParentNoNotify();
      MaybeRestoreParentOfOwnedChild(unparented_child_id);

      // Mark everything dirty so that the serializer sees all changes.
      ChildrenChangedWithCleanLayout(original_parent);
      ChildrenChangedWithCleanLayout(ax_unparented->ParentObjectIfPresent());
      if (!ax_unparented->IsDetached()) {
        object_cache_->MarkAXObjectDirtyWithCleanLayout(ax_unparented);
      }
    }
  }

  if (!owner->IsDetached()) {
    ChildrenChangedWithCleanLayout(owner);
  }
}

bool AXRelationCache::MayHaveHTMLLabelViaForAttribute(
    const HTMLElement& labelable) {
  const AtomicString& id = labelable.GetIdAttribute();
  if (id.empty())
    return false;
  return all_previously_seen_label_target_ids_.Contains(id);
}

bool AXRelationCache::IsARIALabelOrDescription(Element& element) {
  // Labels and descriptions set by ariaLabelledByElements,
  // ariaDescribedByElements, interestForElement.
  if (!aria_text_relations_node_map_.empty()) {
    if (DOMNodeId node_id = DOMNodeIds::ExistingIdForNode(&element)) {
      if (aria_text_relations_node_map_.Contains(node_id)) {
        return true;
      }
    }
  }

  // Labels and descriptions set by aria-labelledby, aria-describedby,
  // interestfor.
  const AtomicString& id_value = element.GetIdAttribute();
  if (id_value.IsNull()) {
    return false;
  }

  return aria_text_relations_id_map_.Contains(id_value);
}

bool AXRelationCache::HasInterestInvoker(const Element& target) {
  // The reverse text relation maps are unvalidated, and also contain the
  // sources of aria-labelledby and aria-describedby, so check each candidate.
  Vector<DOMNodeId> candidates;
  const AtomicString& id_value = target.GetIdAttribute();
  if (!id_value.IsNull()) {
    auto it = aria_text_relations_id_map_.find(id_value);
    if (it != aria_text_relations_id_map_.end()) {
      candidates.append_range(it->value);
    }
  }
  if (DOMNodeId target_node_id = DOMNodeIds::ExistingIdForNode(&target)) {
    auto it = aria_text_relations_node_map_.find(target_node_id);
    if (it != aria_text_relations_node_map_.end()) {
      candidates.append_range(it->value);
    }
  }

  for (DOMNodeId candidate : candidates) {
    auto* source = DynamicTo<Element>(DOMNodeIds::NodeForId(candidate));
    if (source && source->InterestForElement(
                      Element::InterestForType::kExplicitOnly) == &target) {
      return true;
    }
  }
  return false;
}

// static
bool AXRelationCache::HasMatchingReverseRelationSource(
    const Element& target,
    const AtomicString& id_value,
    DOMNodeId source_id,
    base::span<const QualifiedName* const> attrs) {
  auto* source = DynamicTo<Element>(DOMNodeIds::NodeForId(source_id));
  if (!source || !source->isConnected()) {
    return false;
  }
  const bool is_same_scope_id_match =
      !id_value.empty() && source->GetTreeScope() == target.GetTreeScope();
  for (const QualifiedName* attr : attrs) {
    Vector<AtomicString> target_ids;
    HeapVector<Member<Element>> target_elements;
    GetRelationTargets(*source, *attr, target_ids, target_elements);
    if (target_elements.Contains(&target) ||
        (is_same_scope_id_match && target_ids.Contains(id_value))) {
      return true;
    }
  }
  return false;
}

// static
bool AXRelationCache::HasReverseRelationInMaps(
    const Element& target,
    const AtomicString& id_value,
    DOMNodeId target_node_id,
    const TargetIdToSourceNodeMap& id_map,
    const TargetNodeToSourceNodeMap& node_map,
    base::span<const QualifiedName* const> attrs) {
  auto MatchesSource = [&](DOMNodeId source_id) {
    return HasMatchingReverseRelationSource(target, id_value, source_id, attrs);
  };
  if (!id_value.empty()) {
    if (auto it = id_map.find(id_value);
        it != id_map.end() && std::ranges::any_of(it->value, MatchesSource)) {
      return true;
    }
  }
  if (target_node_id != kInvalidDOMNodeId) {
    if (auto it = node_map.find(target_node_id);
        it != node_map.end() && std::ranges::any_of(it->value, MatchesSource)) {
      return true;
    }
  }
  return false;
}

bool AXRelationCache::HasReverseAriaRelation(const Element& target) const {
  if (!target.isConnected()) {
    return false;
  }

  // Reverse relation maps are unvalidated and can retain stale entries after
  // attributes change, so validate each candidate inline per attribute group.
  const AtomicString& raw_id = target.GetIdAttribute();
  AtomicString target_id;
  if (!raw_id.empty() &&
      target.GetTreeScope().getElementById(raw_id) == &target) {
    target_id = raw_id;
  }
  const DOMNodeId target_node_id = DOMNodeIds::ExistingIdForNode(&target);

  const auto owns_attrs =
      std::to_array<const QualifiedName*>({&html_names::kAriaOwnsAttr});
  if (HasReverseRelationInMaps(target, target_id, target_node_id,
                               aria_owns_id_map_, aria_owns_node_map_,
                               owns_attrs)) {
    return true;
  }

  const auto text_attrs = std::to_array<const QualifiedName*>({
      &html_names::kAriaLabeledbyAttr,
      &html_names::kAriaLabelledbyAttr,
      &html_names::kAriaDescribedbyAttr,
  });
  if (HasReverseRelationInMaps(target, target_id, target_node_id,
                               aria_text_relations_id_map_,
                               aria_text_relations_node_map_, text_attrs)) {
    return true;
  }

  const auto other_attrs = std::to_array<const QualifiedName*>({
      &html_names::kAriaControlsAttr,
      &html_names::kAriaDetailsAttr,
  });
  return HasReverseRelationInMaps(target, target_id, target_node_id,
                                  aria_other_relations_id_map_,
                                  aria_other_relations_node_map_, other_attrs);
}

void AXRelationCache::MarkPopoverTextRelationTargetsDirty(
    const Element& source) {
  DOMNodeId source_id = DOMNodeIds::ExistingIdForNode(&source);
  if (!source_id) {
    return;
  }

  // Entries are never removed from the reverse text relation maps, so they
  // include targets that `source` no longer points to.
  HeapVector<Member<Element>> targets;
  TreeScope& scope = source.GetTreeScope();
  for (const auto& entry : aria_text_relations_id_map_) {
    if (entry.value.Contains(source_id)) {
      if (Element* target = scope.getElementById(entry.key)) {
        targets.push_back(target);
      }
    }
  }
  for (const auto& entry : aria_text_relations_node_map_) {
    if (entry.value.Contains(source_id)) {
      if (auto* target = DynamicTo<Element>(DOMNodeIds::NodeForId(entry.key))) {
        targets.push_back(target);
      }
    }
  }

  for (Element* target : targets) {
    if (auto* popover = DynamicTo<HTMLElement>(target);
        popover && popover->IsPopover()) {
      object_cache_->MarkElementDirty(popover);
    }
  }
}

// Fill source_objects with AXObjects for relations pointing to target.
void AXRelationCache::GetRelationSourcesById(
    const AtomicString& target_id_attr,
    TargetIdToSourceNodeMap& id_map,
    HeapVector<Member<AXObject>>& source_objects) {
  if (target_id_attr == g_null_atom || id_map.empty()) {
    return;
  }

  auto it = id_map.find(target_id_attr);
  if (it == id_map.end()) {
    return;
  }

  for (DOMNodeId source_node : it->value) {
    AXObject* source_object = Get(DOMNodeIds::NodeForId(source_node));
    if (source_object)
      source_objects.push_back(source_object);
  }
}

void AXRelationCache::GetRelationSourcesByElementReference(
    const DOMNodeId target_node,
    TargetNodeToSourceNodeMap& node_map,
    HeapVector<Member<AXObject>>& source_objects) {
  if (!target_node || node_map.empty()) {
    return;
  }

  auto it = node_map.find(target_node);
  if (it == node_map.end()) {
    return;
  }

  for (const DOMNodeId& source_node : it->value) {
    AXObject* source_object = Get(DOMNodeIds::NodeForId(source_node));
    if (source_object) {
      source_objects.push_back(source_object);
    }
  }
}

AXObject* AXRelationCache::GetOrCreateAriaOwnerFor(Node* node, AXObject* obj) {
  CHECK(object_cache_->lifecycle().StateAllowsImmediateTreeUpdates());

  Element* element = DynamicTo<Element>(node);
  if (!element) {
    return nullptr;
  }

#if DCHECK_IS_ON()
  if (obj)
    DCHECK(!obj->IsDetached());
  AXObject* obj_for_node = object_cache_->Get(node);
  DCHECK(!obj || obj_for_node == obj)
      << "Object and node did not match:"
      << "\n* node = " << node << "\n* obj = " << obj
      << "\n* obj_for_node = " << obj_for_node;
#endif

  // Look for any new aria-owns relations.
  // Schedule an update on any potential new owner.
  HeapVector<Member<AXObject>> related_sources;
  GetRelationSourcesById(element->GetIdAttribute(), aria_owns_id_map_,
                         related_sources);
  GetRelationSourcesByElementReference(DOMNodeIds::ExistingIdForNode(element),
                                       aria_owns_node_map_, related_sources);

  // First check for an existing aria-owns relation to the related AXObject.
  AXObject* ax_new_owner = nullptr;
  for (AXObject* related : related_sources) {
    if (related) {
      // Ensure that the candidate owner updates its children in its validity
      // as an owner is changing.
      owner_axids_to_update_.insert(related->AXObjectID());
      object_cache_->MarkAXObjectDirtyWithCleanLayout(related);
      related->SetNeedsToUpdateChildren();
      if (IsValidOwnsRelation(related, *node)) {
        if (!ax_new_owner) {
          ax_new_owner = related;
        }
        owner_axids_to_update_.insert(related->AXObjectID());
      }
    }
  }

  // Schedule an update on any previous owner. This owner takes priority over
  // any new owners.
  AXObject* related_target = obj ? obj : Get(node);
  if (related_target && IsAriaOwned(related_target)) {
    AXObject* ax_previous_owner = ValidatedAriaOwner(related_target);
    if (ax_previous_owner) {
      owner_axids_to_update_.insert(ax_previous_owner->AXObjectID());
      return ax_previous_owner;
    }
  }

  // Only the first aria-owns relation can be used.
  return ax_new_owner;
}

void AXRelationCache::UpdateRelatedTree(Node* node, AXObject* obj) {
  // This can happen if MarkAXObjectDirtyWithCleanLayout is
  // called and then UpdateRelatedTree is called on the same object,
  // e.g. in TextChangedWithCleanLayout.
  if (obj && obj->IsDetached()) {
    return;
  }

  if (GetOrCreateAriaOwnerFor(node, obj)) {
    // Ensure the aria-owns relation is processed, which in turn ensures that
    // both the owner and owned child exist, and that the parent-child
    // relations are correctly set on each.
    ProcessUpdatesWithCleanLayout();
  }

  // Update names and descriptions.
  UpdateRelatedText(node);
}

void AXRelationCache::UpdateRelatedTreeAfterChange(Element& element) {
  // aria-activedescendant requires special handling, because additional events
  // may be fired when it changes.
  // Check whether aria-activedescendant on the focused object points to
  // `element`. If so, fire activedescendantchanged event now. This is only for
  // ARIA active descendants, not in a native control like a listbox, which
  // has its own initial active descendant handling.
  MarkOldAndNewRelationSourcesDirty(element, aria_activedescendant_id_map_,
                                    aria_activedescendant_node_map_);
  Element* focused_element = element.GetDocument().FocusedElement();
  if (AXObject* ax_focus = Get(focused_element)) {
    if (AXObject::ElementFromAttributeOrInternals(
            focused_element, html_names::kAriaActivedescendantAttr) ==
        &element) {
      ax_focus->HandleActiveDescendantChanged();
    }
  }

  // aria-labelledby, aria-describedby and interestfor.
  // Additional processing occurs in UpdateRelatedTree() when any node within
  // the label or description subtree changes.
  MarkOldAndNewRelationSourcesDirty(element, aria_text_relations_id_map_,
                                    aria_text_relations_node_map_);

  // aria-controls, aria-details, aria-errormessage, aria-flowto, aria-actions,
  // commandfor, and popovertarget.
  MarkOldAndNewRelationSourcesDirty(element, aria_other_relations_id_map_,
                                    aria_other_relations_node_map_);
  UpdateReverseOtherRelations(element);

  // Finally, update the registered id attribute for this element.
  UpdateRegisteredIdAttribute(element);
}

void AXRelationCache::UpdateRegisteredIdAttribute(Element& element) {
  const auto& id_attr = element.GetIdAttribute();
  if (!element.isConnected() || id_attr == g_null_atom) {
    if (!registered_id_attributes_.empty()) {
      if (DOMNodeId node_id = DOMNodeIds::ExistingIdForNode(&element)) {
        registered_id_attributes_.erase(node_id);
      }
    }
  } else {
    registered_id_attributes_.Set(element.GetDomNodeId(), id_attr);
  }
}

void AXRelationCache::RemoveRegisteredIdAttribute(DOMNodeId node_id) {
  if (node_id && !registered_id_attributes_.empty()) {
    registered_id_attributes_.erase(node_id);
  }
}

void AXRelationCache::UpdateRelatedText(Node* node) {
  // Shortcut: used cached value to determine whether this node contributes to
  // a name or description. Return early if not.
  AXObject* obj = Get(node);
  if (!obj || !obj->IsUsedForLabelOrDescription()) {
    // Nothing to do, as this node is not part of a label or description.
    return;
  }

  // Walk up ancestor chain from node and refresh text of any related content.
  while ((obj = obj->ParentObjectIncludedInTree()) != nullptr &&
         obj->IsUsedForLabelOrDescription()) {
    Element* ancestor_element = obj->GetElement();
    if (!ancestor_element) {
      // Can occur in the CSS column case.
      continue;
    }
    // Reverse relations via aria-labelledby, aria-describedby, interestfor,
    // aria-owns.
    HeapVector<Member<AXObject>> related_sources;
    GetRelationSourcesById(ancestor_element->GetIdAttribute(),
                           aria_text_relations_id_map_, related_sources);
    GetRelationSourcesByElementReference(
        DOMNodeIds::ExistingIdForNode(ancestor_element),
        aria_text_relations_node_map_, related_sources);
    for (AXObject* related : related_sources) {
      if (related && related->IsIncludedInTree() &&
          !related->NeedsToUpdateChildren()) {
        object_cache_->MarkAXObjectDirtyWithCleanLayout(related);
      }
    }

    // The role of an interestfor target popover depends on whether its
    // contents are plain. See AXObject::HasRichHintMinimumRole().
    if (auto* popover = DynamicTo<HTMLElement>(ancestor_element);
        popover && popover->IsPopover() && !obj->NeedsToUpdateChildren() &&
        HasInterestInvoker(*popover)) {
      object_cache_->MarkAXObjectDirtyWithCleanLayout(obj);
    }

    // Ancestors that may derive their accessible name from descendant content
    // should also handle text changed events when descendant content changes.
    if ((!obj->IsIgnored() || obj->CanSetFocusAttribute()) &&
        obj->SupportsNameFromContents(/*recursive=*/false) &&
        !obj->NeedsToUpdateChildren()) {
      object_cache_->MarkAXObjectDirtyWithCleanLayout(obj);
    }

    // Forward relation via <label for="[id]">.
    if (HTMLLabelElement* label =
            DynamicTo<HTMLLabelElement>(ancestor_element)) {
      object_cache_->MarkElementDirtyWithCleanLayout(LabelChanged(*label));
    }
  }
}

void AXRelationCache::MarkOldAndNewRelationSourcesDirty(
    Element& element,
    TargetIdToSourceNodeMap& id_map,
    TargetNodeToSourceNodeMap& node_map) {
  HeapVector<Member<AXObject>> related_sources;
  const AtomicString& id_attr = element.GetIdAttribute();
  GetRelationSourcesById(id_attr, id_map, related_sources);

  if (const DOMNodeId dom_node_id = DOMNodeIds::ExistingIdForNode(&element)) {
    GetRelationSourcesByElementReference(dom_node_id, node_map,
                                         related_sources);

    // If the `id` attribute changed, also mark any old relation sources dirty.
    if (!registered_id_attributes_.empty()) {
      auto iter = registered_id_attributes_.find(dom_node_id);
      if (iter != registered_id_attributes_.end()) {
        const AtomicString& old_id_attr = iter->value;
        if (old_id_attr != id_attr) {
          GetRelationSourcesById(old_id_attr, id_map, related_sources);
        }
      }
    }
  }
  for (AXObject* related : related_sources) {
    object_cache_->MarkAXObjectDirtyWithCleanLayout(related);
  }
}

void AXRelationCache::UpdateCSSAnchorFor(Node* positioned_node) {
  // Remove existing mapping.
  AXID positioned_id = positioned_node->GetDomNodeId();
  if (positioned_obj_to_anchor_mapping_.Contains(positioned_id)) {
    AXID prev_anchor = positioned_obj_to_anchor_mapping_.at(positioned_id);
    anchor_to_positioned_obj_mapping_.erase(prev_anchor);
    positioned_obj_to_anchor_mapping_.erase(positioned_id);
    object_cache_->MarkAXObjectDirtyWithCleanLayout(
        ObjectFromAXID(prev_anchor));
  }

  LayoutBox* layout_box =
      DynamicTo<LayoutBox>(positioned_node->GetLayoutObject());
  if (!layout_box) {
    return;
  }

  Element* anchor = layout_box->AccessibilityAnchor();
  if (!anchor) {
    return;
  }

  // AccessibilityAnchor() only returns an anchor if there is one anchor, so
  // the map is only updated when there is a 1:1 anchor to positioned element
  // mapping.
  AXID anchor_id = anchor->GetDomNodeId();
  anchor_to_positioned_obj_mapping_.Set(anchor_id, positioned_id);
  positioned_obj_to_anchor_mapping_.Set(positioned_id, anchor_id);
  object_cache_->MarkElementDirtyWithCleanLayout(anchor);
}

AXObject* AXRelationCache::GetAnchorForPositionedObject(
    const AXObject* positioned_obj) {
  HashMap<AXID, AXID>::const_iterator iter =
      positioned_obj_to_anchor_mapping_.find(positioned_obj->AXObjectID());
  if (iter == positioned_obj_to_anchor_mapping_.end()) {
    return nullptr;
  }
  return ObjectFromAXID(iter->value);
}

void AXRelationCache::RemoveAXID(AXID obj_id) {
  owner_axids_to_update_.erase(obj_id);

  // Need to remove from maps.
  // There are maps from children to their owners, and owners to their children.
  // In addition, the removed id may be an owner, or be owned, or both.
  // |obj_id| owned others:
  if (aria_owner_to_children_mapping_.Contains(obj_id)) {
    // |obj_id| no longer owns anything.
    Vector<AXID> child_axids = aria_owner_to_children_mapping_.at(obj_id);
    aria_owned_child_to_owner_mapping_.RemoveAll(child_axids);
    // Owned children are no longer owned by |obj_id|
    aria_owner_to_children_mapping_.erase(obj_id);
    // When removing nodes in AXObjectCacheImpl::Dispose we do not need to
    // reparent (that could anyway fail trying to attach to an already removed
    // node.
    // TODO(jdapena@igalia.com): explore if we can skip all processing of the
    // mappings in AXRelationCache in dispose case.
    if (!object_cache_->IsDisposing()) {
      for (const auto& child_axid : child_axids) {
        if (AXObject* owned_child = ObjectFromAXID(child_axid)) {
          owned_child->DetachFromParentNoNotify();
          CHECK(object_cache_->lifecycle().StateAllowsReparentingAXObjects())
              << "Removing owned child at a bad time, which leads to "
                 "parentless objects at a bad time: "
              << owned_child;
        }
        if (object_cache_->lifecycle().StateAllowsImmediateTreeUpdates()) {
          // Defer parent restoration until the current removal completes so
          // that restoring or pruning a child during `Remove()` does not
          // synchronously mutate or rebuild ancestor subtrees mid-removal.
          child_axids_to_restore_parent_.insert(child_axid);
        } else {
          MaybeRestoreParentOfOwnedChild(child_axid);
        }
      }
    }
  }

  // Another id owned |obj_id|:
  RemoveOwnedRelation(obj_id);
}

void AXRelationCache::RemoveOwnedRelation(AXID obj_id) {
  // Another id owned |obj_id|.
  if (aria_owned_child_to_owner_mapping_.Contains(obj_id)) {
    CHECK(object_cache_->lifecycle().StateAllowsReparentingAXObjects());
    // Previous owner no longer relevant to this child.
    // Also, remove |obj_id| from previous owner's owned child list:
    AXID owner_id = aria_owned_child_to_owner_mapping_.Take(obj_id);
    if (aria_owner_to_children_mapping_.Contains(owner_id)) {
      const Vector<AXID>& owners_owned_children =
          aria_owner_to_children_mapping_.at(owner_id);
      for (wtf_size_t index = 0; index < owners_owned_children.size();
           index++) {
        if (owners_owned_children[index] == obj_id) {
          aria_owner_to_children_mapping_.at(owner_id).EraseAt(index);
          break;
        }
      }
    } else {
      // TODO(crbug.com/437579600) This is not a situation we expect, but it
      // also shouldn't cause a renderer crash. Once we have fixed the
      // underlying issue and verified that this dump does not exist in
      // telemetry, we should upgrade this to a NOTREACHED or remove the
      // `Contains(owner_id)` check above.
      // TODO(crbug.com/500774800): Keep this debug-only because the dump can
      // hang production users while this issue remains uninvestigated.
      DCHECK(false) << "Inconsistent aria-owns mapping: owner " << owner_id
                    << " not found";
    }
    if (AXObject* owner = ObjectFromAXID(owner_id)) {
      // The child is removed, so the owner needs to make sure its maps
      // are updated because it could point to something new or even back to the
      // same child if it's recreated, because it still has aria-owns markup.
      // The next call AXRelationCache::ProcessUpdatesWithCleanLayout()
      // will refresh this owner before the tree is frozen.
      owner_axids_to_update_.insert(owner_id);

      // Do not call `MarkAXObjectDirtyWithCleanLayout(owner)` during immediate
      // tree updates: recomputing the owner's cached values while `Remove()` is
      // on the stack can fire `ChildrenChangedOnAncestorOf(owner)` and mutate
      // ancestor subtrees mid-removal. `ProcessUpdatesWithCleanLayout()` will
      // update the owner and mark its children changed after removal finishes.
      if (!object_cache_->lifecycle().StateAllowsImmediateTreeUpdates()) {
        object_cache_->ChildrenChanged(owner);
      }
    }
    if (AXObject* owned_child = ObjectFromAXID(obj_id)) {
      owned_child->DetachFromParentNoNotify();
    }
  }
}

AXObject* AXRelationCache::ObjectFromAXID(AXID axid) const {
  return object_cache_->ObjectFromAXID(axid);
}

AXObject* AXRelationCache::Get(Node* node) {
  return object_cache_->Get(node);
}

AXObject* AXRelationCache::GetOrCreate(Node* node, const AXObject* owner) {
  return object_cache_->GetOrCreate(node, const_cast<AXObject*>(owner));
}

void AXRelationCache::ChildrenChangedWithCleanLayout(AXObject* object) {
  if (!object) {
    return;
  }
  object->ChildrenChangedWithCleanLayout();
  object_cache_->MarkAXObjectDirtyWithCleanLayout(object);
}

Node* AXRelationCache::LabelChanged(HTMLLabelElement& label) {
  const auto& id = label.FastGetAttribute(html_names::kForAttr);
  if (id.empty()) {
    return nullptr;
  }

  all_previously_seen_label_target_ids_.insert(id);
  return label.Control();
}

void AXRelationCache::MaybeRestoreParentOfOwnedChild(AXID removed_child_axid) {
  // This works because AXIDs are equal to the DOMNodeID for their DOM nodes.
  if (Node* child_node = DOMNodeIds::NodeForId(removed_child_axid)) {
    object_cache_->RestoreParentOrPrune(child_node);
    // Handle case where there were multiple elements aria-owns=|child|,
    // by making sure they are updated in the next round, in case one of them
    // can now own it because of the removal the old_parent.
    HeapVector<Member<AXObject>> other_potential_owners;
    if (Element* child_element = DynamicTo<Element>(child_node)) {
      GetRelationSourcesById(child_element->GetIdAttribute(), aria_owns_id_map_,
                             other_potential_owners);
      for (AXObject* other_potential_owner : other_potential_owners) {
        owner_axids_to_update_.insert(other_potential_owner->AXObjectID());
      }
    }
  }
}

}  // namespace blink
