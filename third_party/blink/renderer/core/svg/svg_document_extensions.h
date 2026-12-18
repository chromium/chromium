/*
 * Copyright (C) 2006 Apple Inc. All rights reserved.
 * Copyright (C) 2006, 2008 Nikolas Zimmermann <zimmermann@kde.org>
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

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_SVG_SVG_DOCUMENT_EXTENSIONS_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_SVG_SVG_DOCUMENT_EXTENSIONS_H_

#include "base/dcheck_is_on.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_set.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/wtf/forward.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/vector2d_f.h"

namespace blink {

class Document;
class Element;
class LocalSVGResource;
class SVGSVGElement;
class SVGTreeScopeResources;

class CORE_EXPORT SVGDocumentExtensions final
    : public GarbageCollected<SVGDocumentExtensions> {
 public:
  explicit SVGDocumentExtensions(Document*);
  SVGDocumentExtensions(const SVGDocumentExtensions&) = delete;
  SVGDocumentExtensions& operator=(const SVGDocumentExtensions&) = delete;
  ~SVGDocumentExtensions();

  void AddTimeContainer(SVGSVGElement*);
  void RemoveTimeContainer(SVGSVGElement*);

  void SetContainsForeignObject() { may_contain_foreign_objects_ = true; }
  bool MayContainForeignObjects() const { return may_contain_foreign_objects_; }

  void ScheduleResourceInvalidation(LocalSVGResource&);
  void InvalidatePendingResources();
  bool HasPendingResourceInvalidations() const {
    return !resources_needing_invalidation_.empty();
  }

  void RegisterTreeScopeResources(SVGTreeScopeResources&);
  void UnregisterTreeScopeResources(SVGTreeScopeResources&);
  void NotifyDisplayLockChanged(const Element& element);

  // True if a SMIL animation frame is successfully scheduled.
  static bool ServiceSmilOnAnimationFrame(Document&);

  void StartAnimations();
  void PauseAnimations();
  bool HasSmilAnimations() const;
  // True if a SMIL animation frame is successfully scheduled.
  bool ServiceSmilAnimations();

  void DispatchSVGLoadEventToOutermostSVGElements();

  bool ZoomAndPanEnabled() const;

  void StartPan(const gfx::PointF& start);
  void UpdatePan(const gfx::PointF& pos) const;

  static SVGSVGElement* rootElement(const Document&);

  void Trace(Visitor*) const;

 private:
  Member<Document> document_;
  HeapHashSet<Member<SVGSVGElement>> time_containers_;
  // SVG resources ("resource elements") for which NotifyContentChanged() needs
  // to be called to notify any clients about a change in layout attachment
  // state. Populated during layout detach or style recalc, and flushed after
  // those operations.
  HeapHashSet<Member<LocalSVGResource>> resources_needing_invalidation_;
  // Per-TreeScope SVG resource maps belonging to `document_` (including
  // ShadowRoots), tracked so LocalSVGResource clients can be invalidated when
  // display-lock state changes.
  HeapHashSet<WeakMember<SVGTreeScopeResources>> tree_scope_resources_;
  gfx::Vector2dF translate_;
  // Set to true whenever a <foreignObject> is connected to the document. Does
  // not get reset if all <foreignObject>s are removed.
  bool may_contain_foreign_objects_ = false;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_SVG_SVG_DOCUMENT_EXTENSIONS_H_
