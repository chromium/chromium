/*
 * Copyright (C) 2006 Apple Inc. All rights reserved.
 * Copyright (C) 2006 Nikolas Zimmermann <zimmermann@kde.org>
 * Copyright (C) 2007 Rob Buis <buis@kde.org>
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
 */

#include "third_party/blink/renderer/core/svg/svg_document_extensions.h"

#include "base/auto_reset.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/flat_tree_traversal.h"
#include "third_party/blink/renderer/core/svg/animation/smil_time_container.h"
#include "third_party/blink/renderer/core/svg/svg_foreign_object_element.h"
#include "third_party/blink/renderer/core/svg/svg_resource.h"
#include "third_party/blink/renderer/core/svg/svg_svg_element.h"
#include "third_party/blink/renderer/core/svg/svg_tree_scope_resources.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"

namespace blink {

namespace {

const SVGForeignObjectElement* FindEnclosingForeignObject(
    const Element& element) {
  for (const Node& ancestor : FlatTreeTraversal::AncestorsOf(element)) {
    if (const auto* foreign_object =
            DynamicTo<SVGForeignObjectElement>(ancestor)) {
      return foreign_object;
    }
  }
  return nullptr;
}

}  // namespace

SVGDocumentExtensions::SVGDocumentExtensions(Document* document)
    : document_(document) {}

SVGDocumentExtensions::~SVGDocumentExtensions() = default;

void SVGDocumentExtensions::AddTimeContainer(SVGSVGElement* element) {
  time_containers_.insert(element);
}

void SVGDocumentExtensions::RemoveTimeContainer(SVGSVGElement* element) {
  time_containers_.erase(element);
}

void SVGDocumentExtensions::ScheduleResourceInvalidation(
    LocalSVGResource& resource) {
  DCHECK(document_->InStyleRecalc() ||
         document_->GetStyleEngine().InDetachLayoutTree());
  resources_needing_invalidation_.insert(&resource);
}

void SVGDocumentExtensions::InvalidatePendingResources() {
  if (resources_needing_invalidation_.empty()) {
    return;
  }
  HeapHashSet<Member<LocalSVGResource>> pending_resources;
  resources_needing_invalidation_.swap(pending_resources);
  for (LocalSVGResource* resource : pending_resources) {
    resource->NotifyContentChanged();
  }
  DCHECK(resources_needing_invalidation_.empty());
}

void SVGDocumentExtensions::RegisterTreeScopeResources(
    SVGTreeScopeResources& resources) {
  tree_scope_resources_.insert(&resources);
}

void SVGDocumentExtensions::UnregisterTreeScopeResources(
    SVGTreeScopeResources& resources) {
  tree_scope_resources_.erase(&resources);
}

void SVGDocumentExtensions::NotifyDisplayLockChanged(const Element& element) {
  if (document_->Lifecycle().GetState() >= DocumentLifecycle::kStopping ||
      tree_scope_resources_.empty()) {
    return;
  }
  // Among SVG elements, only outermost <svg> roots can be display-locked, so
  // `element` can only be a descendant of an SVG resource target if it has a
  // <foreignObject> flat-tree ancestor.
  const SVGForeignObjectElement* enclosing_foreign_object = nullptr;
  if (element.isConnected() && !document_->IsSlotAssignmentDirty()) {
    if (may_contain_foreign_objects_) {
      enclosing_foreign_object = FindEnclosingForeignObject(element);
    }
    // A childless non-SVG element outside <foreignObject> cannot be or contain
    // an SVG resource target.
    if (!enclosing_foreign_object && !element.IsSVGElement() &&
        !FlatTreeTraversal::HasChildren(element)) {
      return;
    }
  }
  HeapVector<Member<SVGTreeScopeResources>, 16> scope_resources(
      tree_scope_resources_);
  for (SVGTreeScopeResources* resources : scope_resources) {
    resources->NotifyDisplayLockChanged(element, enclosing_foreign_object);
  }
}

bool SVGDocumentExtensions::ServiceSmilOnAnimationFrame(Document& document) {
  if (!document.SvgExtensions())
    return false;
  return document.AccessSVGExtensions().ServiceSmilAnimations();
}

bool SVGDocumentExtensions::ServiceSmilAnimations() {
  bool did_schedule_animation_frame = false;
  HeapVector<Member<SVGSVGElement>> time_containers(time_containers_);
  for (const auto& container : time_containers) {
    did_schedule_animation_frame |=
        container->TimeContainer()->ServiceAnimations();
  }
  return did_schedule_animation_frame;
}

void SVGDocumentExtensions::StartAnimations() {
  // FIXME: Eventually every "Time Container" will need a way to latch on to
  // some global timer starting animations for a document will do this
  // "latching"
  // FIXME: We hold a ref pointers to prevent a shadow tree from getting removed
  // out from underneath us.  In the future we should refactor the use-element
  // to avoid this. See https://webkit.org/b/53704
  HeapVector<Member<SVGSVGElement>> time_containers(time_containers_);
  for (const auto& container : time_containers) {
    SMILTimeContainer* time_container = container->TimeContainer();
    if (!time_container->IsStarted())
      time_container->Start();
  }
}

void SVGDocumentExtensions::PauseAnimations() {
  for (SVGSVGElement* element : time_containers_)
    element->pauseAnimations();
}

bool SVGDocumentExtensions::HasSmilAnimations() const {
  for (SVGSVGElement* element : time_containers_) {
    if (element->TimeContainer()->HasAnimations())
      return true;
  }
  return false;
}

void SVGDocumentExtensions::DispatchSVGLoadEventToOutermostSVGElements() {
  HeapVector<Member<SVGSVGElement>> time_containers(time_containers_);
  for (const auto& container : time_containers) {
    SVGSVGElement* outer_svg = container.Get();
    if (!outer_svg->IsOutermostSVGSVGElement())
      continue;

    // Don't dispatch the load event document is not wellformed (for
    // XML/standalone svg).
    if (outer_svg->GetDocument().WellFormed() ||
        !outer_svg->GetDocument().IsSVGDocument())
      outer_svg->SendSVGLoadEventIfPossible();
  }
}

bool SVGDocumentExtensions::ZoomAndPanEnabled() const {
  SVGSVGElement* svg = rootElement(*document_);
  return !svg || svg->ZoomAndPanEnabled();
}

void SVGDocumentExtensions::StartPan(const gfx::PointF& start) {
  if (SVGSVGElement* svg = rootElement(*document_)) {
    translate_ = start.OffsetFromOrigin() - svg->CurrentTranslate();
  }
}

void SVGDocumentExtensions::UpdatePan(const gfx::PointF& pos) const {
  if (SVGSVGElement* svg = rootElement(*document_)) {
    svg->SetCurrentTranslate(pos.OffsetFromOrigin() - translate_);
  }
}

SVGSVGElement* SVGDocumentExtensions::rootElement(const Document& document) {
  return DynamicTo<SVGSVGElement>(document.documentElement());
}

void SVGDocumentExtensions::Trace(Visitor* visitor) const {
  visitor->Trace(document_);
  visitor->Trace(time_containers_);
  visitor->Trace(resources_needing_invalidation_);
  visitor->Trace(tree_scope_resources_);
}

}  // namespace blink
