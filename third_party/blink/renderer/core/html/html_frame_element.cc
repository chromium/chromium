/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2000 Simon Hausmann (hausmann@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004, 2006, 2009 Apple Inc. All rights reserved.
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

#include "third_party/blink/renderer/core/html/html_frame_element.h"

#include <utility>

#include "base/no_destructor.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy_declaration.h"
#include "third_party/blink/public/mojom/permissions_policy/policy_value.mojom-blink-forward.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom-blink.h"
#include "third_party/blink/renderer/core/html/frame_edge_info.h"
#include "third_party/blink/renderer/core/html/html_frame_set_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/layout/layout_frame.h"
#include "third_party/blink/renderer/core/trustedtypes/trusted_types_names.h"
#include "third_party/blink/renderer/core/trustedtypes/trusted_types_util.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/string_to_number.h"

namespace blink {

HTMLFrameElement::HTMLFrameElement(Document& document)
    : HTMLFrameElementBase(html_names::kFrameTag, document),
      frame_border_(true),
      frame_border_set_(false) {}

const AttrNameToTrustedType& HTMLFrameElement::GetCheckedAttributeTypes()
    const {
  static const base::NoDestructor<AttrNameToTrustedType> attribute_map(
      {{AtomicString::FromLiteral<"srcdoc">(),
        std::pair{SpecificTrustedType::kHTML,
                  trusted_types_names::kHTMLFrameElement}}});
  return *attribute_map;
}

bool HTMLFrameElement::LayoutObjectIsNeeded(const DisplayStyle&) const {
  // For compatibility, frames render even when display: none is set.
  return ContentFrame();
}

LayoutObject* HTMLFrameElement::CreateLayoutObject(const ComputedStyle& style) {
  if (IsA<HTMLFrameSetElement>(parentNode()))
    return MakeGarbageCollected<LayoutFrame>(this);
  return LayoutObject::CreateObject(this, style);
}

bool HTMLFrameElement::HasFrameBorder() const {
  if (!frame_border_set_) {
    if (const auto* frame_set = DynamicTo<HTMLFrameSetElement>(parentNode()))
      return frame_set->HasFrameBorder();
  }
  return frame_border_;
}

bool HTMLFrameElement::NoResize() const {
  return FastHasAttribute(html_names::kNoresizeAttr);
}

FrameEdgeInfo HTMLFrameElement::EdgeInfo() const {
  return FrameEdgeInfo(NoResize(), HasFrameBorder());
}

void HTMLFrameElement::ParseAttribute(
    const AttributeModificationParams& params) {
  if (params.name == html_names::kFrameborderAttr) {
    frame_border_ = StringToIntLoose(params.new_value).value_or(0);
    frame_border_set_ = !params.new_value.IsNull();
    if (auto* frame_set = DynamicTo<HTMLFrameSetElement>(parentNode()))
      frame_set->DirtyEdgeInfoAndFullPaintInvalidation();
  } else if (params.name == html_names::kNoresizeAttr) {
    if (auto* frame_set = DynamicTo<HTMLFrameSetElement>(parentNode()))
      frame_set->DirtyEdgeInfo();
  } else {
    if (params.name == html_names::kSrcdocAttr && !params.new_value.IsNull()) {
      UseCounter::Count(GetDocument(), WebFeature::kHTMLFrameElementSrcdoc);
    }
    HTMLFrameElementBase::ParseAttribute(params);
  }
}

network::ParsedPermissionsPolicy HTMLFrameElement::ConstructContainerPolicy()
    const {
  return GetLegacyFramePolicies();
}

}  // namespace blink
