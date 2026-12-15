/*
 * Copyright (C) 2007 Eric Seidel <eric@webkit.org>
 * Copyright (C) 2008 Apple Inc. All rights reserved.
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

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_SVG_SVG_ANIMATE_MOTION_ELEMENT_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_SVG_SVG_ANIMATE_MOTION_ELEMENT_H_

#include "third_party/blink/renderer/core/svg/svg_animation_element.h"
#include "third_party/blink/renderer/platform/geometry/path.h"

namespace blink {

class SVGPoint;

class SVGAnimateMotionElement final : public SVGAnimationElement {
  DEFINE_WRAPPERTYPEINFO();

 public:
  explicit SVGAnimateMotionElement(Document&);
  ~SVGAnimateMotionElement() override;

  ElementType GetElementType() const final {
    return ElementType::kSVGAnimateMotionElement;
  }

  void ChildMPathChanged();

  void Trace(Visitor*) const override;

 private:
  bool HasValidAnimation() const override;
  void WillChangeAnimationTarget() override;
  void DidChangeAnimationTarget() override;

  void ParseAttribute(const AttributeModificationParams&) override;

  SMILAnimationValue CreateAnimationValue() const override;
  void ClearAnimationValue() override;
  void UpdateKeyframeValues(const Keyframe& keyframe) override;
  bool CalculateFromAndToValues(const String& from_string,
                                const String& to_string) override;
  bool CalculateFromAndByValues(const String& from_string,
                                const String& by_string) override;
  bool CalculateValues(const Vector<String>& values) override;
  wtf_size_t ValuesCount() const override {
    DCHECK_EQ(GetAnimationMode(), kValuesAnimation);
    return values_.size();
  }
  void CalculateAnimationValue(SMILAnimationValue&,
                               float percentage,
                               wtf_size_t repeat_count) const override;
  void ApplyResultsToTarget(const SMILAnimationValue&) override;
  float CalculateDistance(const Keyframe&) const override;
  wtf_size_t DiscretePathKeyframeCount() const override;
  bool CalculatePathValues() override;

  enum RotateMode { kRotateAngle, kRotateAuto, kRotateAutoReverse };
  RotateMode GetRotateMode() const;

  AnimationMode CalculateAnimationMode() override;
  void UpdateAnimationPath();

  // Note: we do not support percentage values for to/from coords as the spec
  // implies we should (opera doesn't either)
  Member<SVGPoint> from_point_;
  Member<SVGPoint> to_point_;

  HeapVector<Member<SVGPoint>> values_;

  Path path_;
  Path animation_path_;

  // Cached path segment points for discrete calcMode, computed once in
  // `CalculatePathValues()` to avoid per-frame path walks.
  Vector<gfx::PointF> discrete_points_;
  // Index into `discrete_points_`, set by `UpdateKeyframeValues()`.
  wtf_size_t discrete_path_index_ = 0;

  // The 'rotate' attribute parsed as a <number>, in degrees. Zero if the
  // attribute is missing or is not a <number> (including the keywords).
  float rotate_angle_ = 0;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_SVG_SVG_ANIMATE_MOTION_ELEMENT_H_
