/*
 * Copyright (C) 2006 Oliver Hunt <ojh16@student.canterbury.ac.nz>
 * Copyright (C) 2006 Apple Inc. All rights reserved.
 * Copyright (C) Research In Motion Limited 2010. All rights reserved.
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

#include "third_party/blink/renderer/core/layout/svg/layout_svg_inline.h"

#include "third_party/blink/renderer/core/layout/inline/inline_cursor.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/layout/svg/layout_svg_inline_text.h"
#include "third_party/blink/renderer/core/layout/svg/layout_svg_resource_container.h"
#include "third_party/blink/renderer/core/layout/svg/layout_svg_text.h"
#include "third_party/blink/renderer/core/layout/svg/svg_layout_support.h"
#include "third_party/blink/renderer/core/layout/svg/svg_resources.h"
#include "third_party/blink/renderer/core/paint/compositing/compositing_reason_finder.h"
#include "third_party/blink/renderer/core/paint/paint_info.h"
#include "third_party/blink/renderer/core/svg/svg_a_element.h"

namespace blink {

bool LayoutSVGInline::IsChildAllowed(LayoutObject* child,
                                     const ComputedStyle& style) const {
  NOT_DESTROYED();
  if (child->IsText())
    return svg_layout_support::IsLayoutableTextNode(*child);

  if (IsA<SVGAElement>(*GetNode())) {
    Node* child_node = child->GetNode();
    // Disallow direct descendant 'a'.
    if (child_node && IsA<SVGAElement>(*child_node))
      return false;
    // https://svgwg.org/svg2-draft/linking.html#AElement
    // any element or text allowed by its parent's content model, ...
    if (Parent()) {
      if (!Parent()->IsChildAllowed(child, style))
        return false;
    }
  }

  if (!child->IsSVGInline() && !child->IsSVGInlineText())
    return false;

  return LayoutInline::IsChildAllowed(child, style);
}

LayoutSVGInline::LayoutSVGInline(Element* element) : LayoutInline(element) {
  SetAlwaysCreateLineBoxes();
}

bool LayoutSVGInline::IsObjectBoundingBoxValid() const {
  if (IsInLayoutNGInlineFormattingContext()) {
    InlineCursor cursor;
    cursor.MoveToIncludingCulledInline(*this);
    return cursor.IsNotNull();
  }
  return false;
}

// static
void LayoutSVGInline::ObjectBoundingBoxForCursor(InlineCursor& cursor,
                                                 gfx::RectF& bounds) {
  for (; cursor; cursor.MoveToNextForSameLayoutObject()) {
    const FragmentItem& item = *cursor.CurrentItem();
    if (item.IsSvgText()) {
      bounds.Union(cursor.Current().ObjectBoundingBox(cursor));
    } else if (InlineCursor descendants = cursor.CursorForDescendants()) {
      for (; descendants; descendants.MoveToNext()) {
        const FragmentItem& descendant_item = *descendants.CurrentItem();
        if (descendant_item.IsSvgText()) {
          bounds.Union(descendants.Current().ObjectBoundingBox(cursor));
        }
      }
    }
  }
}

gfx::RectF LayoutSVGInline::ObjectBoundingBox() const {
  NOT_DESTROYED();
  if (needs_update_bounding_box_) {
    needs_update_bounding_box_ = false;
    bounding_box_ = gfx::RectF();
    if (IsInLayoutNGInlineFormattingContext()) {
      InlineCursor cursor;
      cursor.MoveToIncludingCulledInline(*this);
      ObjectBoundingBoxForCursor(cursor, bounding_box_);
    }
  }
  return bounding_box_;
}

gfx::RectF LayoutSVGInline::DecoratedBoundingBox() const {
  NOT_DESTROYED();
  if (!IsObjectBoundingBoxValid())
    return gfx::RectF();
  return svg_layout_support::ExtendTextBBoxWithStroke(*this,
                                                      ObjectBoundingBox());
}

gfx::RectF LayoutSVGInline::VisualRectInLocalSVGCoordinates() const {
  NOT_DESTROYED();
  if (!IsObjectBoundingBoxValid())
    return gfx::RectF();
  return svg_layout_support::ComputeVisualRectForText(*this,
                                                      ObjectBoundingBox());
}

void LayoutSVGInline::MapLocalToAncestor(const LayoutBoxModelObject* ancestor,
                                         TransformState& transform_state,
                                         MapCoordinatesFlags flags) const {
  NOT_DESTROYED();
  svg_layout_support::MapLocalToAncestor(*this, ancestor, transform_state,
                                         flags);
}

void LayoutSVGInline::QuadsInAncestorInternal(
    Vector<gfx::QuadF>& quads,
    const LayoutBoxModelObject* ancestor,
    MapCoordinatesFlags mode,
    BoxQuadType) const {
  NOT_DESTROYED();
  if (IsInLayoutNGInlineFormattingContext()) {
    InlineCursor cursor;
    for (cursor.MoveToIncludingCulledInline(*this); cursor;
         cursor.MoveToNextForSameLayoutObject()) {
      gfx::RectF bounds;
      bool has_bounds = false;
      const FragmentItem& item = *cursor.CurrentItem();
      if (item.IsSvgText()) {
        bounds = cursor.Current().ObjectBoundingBox(cursor);
        has_bounds = true;
      } else if (InlineCursor descendants = cursor.CursorForDescendants()) {
        for (; descendants; descendants.MoveToNext()) {
          const FragmentItem& descendant_item = *descendants.CurrentItem();
          if (descendant_item.IsSvgText()) {
            bounds.Union(descendants.Current().ObjectBoundingBox(cursor));
            has_bounds = true;
          }
        }
      }
      if (has_bounds) {
        quads.push_back(LocalToAncestorQuad(
            gfx::QuadF(
                svg_layout_support::ExtendTextBBoxWithStroke(*this, bounds)),
            ancestor, mode));
      }
    }
  }
  if (quads.empty() && IsObjectBoundingBoxValid()) {
    quads.push_back(LocalToAncestorQuad(gfx::QuadF(DecoratedBoundingBox()),
                                        ancestor, mode));
  }
}

void LayoutSVGInline::AddOutlineRects(OutlineRectCollector& collector,
                                      OutlineInfo* info,
                                      const PhysicalOffset& additional_offset,
                                      OutlineType outline_type) const {
  if (!IsInLayoutNGInlineFormattingContext()) {
    LayoutInline::AddOutlineRects(collector, nullptr, additional_offset,
                                  outline_type);
  } else {
    auto rect = PhysicalRect::EnclosingRect(ObjectBoundingBox());
    rect.Move(additional_offset);
    collector.AddRect(rect);
  }
  if (info)
    *info = OutlineInfo::GetUnzoomedFromStyle(Style());
}

void LayoutSVGInline::Paint(const PaintInfo& paint_info) const {
  NOT_DESTROYED();

  // Inlines should paint from their ancestor <text>. An exception is made if
  // directly painting an inline SVG reference (e.g., `<feImage href=tspan>`),
  // in which case the inline should render "according to the behavior of the
  // use element", which is nothing for a standalone tspan.
  CHECK(paint_info.IsRenderingResourceSubtree());
}

void LayoutSVGInline::WillBeDestroyed(const ComputedStyle* style) {
  NOT_DESTROYED();
  svg_resources::ClearEffects(*this, style);
  svg_resources::ClearPaints(*this, style);
  LayoutInline::WillBeDestroyed(style);
}

void LayoutSVGInline::StyleDidChange(
    StyleDifference diff,
    const ComputedStyle* old_style,
    const ComputedStyle& new_style,
    const StyleChangeContext& style_change_context) {
  NOT_DESTROYED();
  if (diff.HasDifference()) {
    if (auto* svg_text = LayoutSVGText::LocateLayoutSVGTextAncestor(this)) {
      if (svg_text->NeedsTextMetricsUpdate())
        diff.SetNeedsFullLayout();
    }
  }
  LayoutInline::StyleDidChange(diff, old_style, new_style,
                               style_change_context);

  if (diff.NeedsFullLayout()) {
    // The boundaries affect mask clip and clip path mask/clip.
    if (new_style.HasMask() || new_style.HasClipPath()) {
      SetNeedsPaintPropertyUpdate();
    }
  }

  svg_resources::UpdateEffects(*this, diff, old_style);
  svg_resources::UpdatePaints(*this, old_style, new_style);

  if (!Parent())
    return;
  if (diff.HasDifference())
    LayoutSVGResourceContainer::StyleChanged(*this, diff);
}

void LayoutSVGInline::AddChild(LayoutObject* child,
                               LayoutObject* before_child) {
  NOT_DESTROYED();
  LayoutInline::AddChild(child, before_child);
  LayoutSVGText::NotifySubtreeStructureChanged(
      this, layout_invalidation_reason::kChildChanged);
}

void LayoutSVGInline::RemoveChild(LayoutObject* child) {
  NOT_DESTROYED();
  LayoutSVGText::NotifySubtreeStructureChanged(
      this, layout_invalidation_reason::kChildChanged);
  LayoutInline::RemoveChild(child);
}

void LayoutSVGInline::InsertedIntoTree() {
  NOT_DESTROYED();
  LayoutInline::InsertedIntoTree();
  LayoutSVGResourceContainer::MarkForLayoutAndParentResourceInvalidation(*this,
                                                                         false);
  if (Style().HasSVGEffect()) {
    SetNeedsPaintPropertyUpdate();
  }
}

void LayoutSVGInline::WillBeRemovedFromTree() {
  NOT_DESTROYED();
  LayoutSVGResourceContainer::MarkForLayoutAndParentResourceInvalidation(*this,
                                                                         false);
  if (Style().HasSVGEffect()) {
    SetNeedsPaintPropertyUpdate();
  }
  LayoutInline::WillBeRemovedFromTree();
}

}  // namespace blink
