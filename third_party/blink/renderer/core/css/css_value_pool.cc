/*
 * Copyright (C) 2011, 2012 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/core/css/css_value_pool.h"

#include "base/no_destructor.h"
#include "third_party/blink/renderer/core/css/css_border_image_slice_value.h"
#include "third_party/blink/renderer/core/css/css_quad_value.h"
#include "third_party/blink/renderer/core/css/css_repeat_style_value.h"
#include "third_party/blink/renderer/core/css/css_value_pair.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/wtf/leak_annotations.h"
#include "third_party/blink/renderer/platform/wtf/thread_specific.h"

namespace blink {

CSSValuePool& CssValuePool() {
  static base::NoDestructor<ThreadSpecific<Persistent<CSSValuePool>>>
      thread_specific_pool;
  Persistent<CSSValuePool>& pool_handle = **thread_specific_pool;
  if (!pool_handle) {
    pool_handle = MakeGarbageCollected<CSSValuePool>();
    LEAK_SANITIZER_IGNORE_OBJECT(&pool_handle);
  }
  return *pool_handle;
}

CSSValuePool::CSSValuePool()
    : inherited_value_(MakeGarbageCollected<CSSInheritedValue>()),
      initial_value_(MakeGarbageCollected<CSSInitialValue>()),
      unset_value_(MakeGarbageCollected<CSSUnsetValue>(PassKey())),
      revert_value_(MakeGarbageCollected<CSSRevertValue>(PassKey())),
      revert_layer_value_(MakeGarbageCollected<CSSRevertLayerValue>(PassKey())),
      revert_rule_value_(MakeGarbageCollected<CSSRevertRuleValue>(PassKey())),
      invalid_variable_value_(MakeGarbageCollected<CSSInvalidVariableValue>()),
      cyclic_variable_value_(
          MakeGarbageCollected<CSSCyclicVariableValue>(PassKey())),
      initial_color_value_(
          MakeGarbageCollected<CSSInitialColorValue>(PassKey())),
      mixin_parameter_value_(MakeGarbageCollected<CSSMixinParameterValue>()),
      color_transparent_(
          MakeGarbageCollected<cssvalue::CSSColor>(Color::kTransparent)),
      color_white_(MakeGarbageCollected<cssvalue::CSSColor>(Color::kWhite)),
      color_black_(MakeGarbageCollected<cssvalue::CSSColor>(Color::kBlack)) {
  identifier_value_cache_.resize(kNumCSSValueKeywords);
  pixel_value_cache_.resize(kMaximumCacheableIntegerValue + 1);
  percent_value_cache_.resize(kMaximumCacheableIntegerValue + 1);
  number_value_cache_.resize(kMaximumCacheableIntegerValue + 1);
}

const CSSValue* CSSValuePool::RepeatStyleInitialValue() {
  if (!repeat_style_initial_value_) [[unlikely]] {
    repeat_style_initial_value_ = MakeGarbageCollected<CSSRepeatStyleValue>(
        CSSIdentifierValue::Create(CSSValueID::kRepeat));
  }
  return repeat_style_initial_value_.Get();
}

const CSSValue* CSSValuePool::BorderImageOutsetInitialValue() {
  if (!border_image_outset_initial_value_) [[unlikely]] {
    border_image_outset_initial_value_ = MakeGarbageCollected<CSSQuadValue>(
        CSSNumericLiteralValue::Create(0,
                                       CSSPrimitiveValue::UnitType::kInteger),
        CSSQuadValue::kSerializeAsQuad);
  }
  return border_image_outset_initial_value_.Get();
}

const CSSValue* CSSValuePool::BorderImageRepeatInitialValue() {
  if (!border_image_repeat_initial_value_) [[unlikely]] {
    border_image_repeat_initial_value_ = MakeGarbageCollected<CSSValuePair>(
        CSSIdentifierValue::Create(CSSValueID::kStretch),
        CSSIdentifierValue::Create(CSSValueID::kStretch),
        CSSValuePair::kDropIdenticalValues);
  }
  return border_image_repeat_initial_value_.Get();
}

const CSSValue* CSSValuePool::BorderImageSliceInitialValue() {
  if (!border_image_slice_initial_value_) [[unlikely]] {
    border_image_slice_initial_value_ =
        MakeGarbageCollected<cssvalue::CSSBorderImageSliceValue>(
            MakeGarbageCollected<CSSQuadValue>(
                CSSNumericLiteralValue::Create(
                    100, CSSPrimitiveValue::UnitType::kPercentage),
                CSSQuadValue::kSerializeAsQuad),
            /*fill=*/false);
  }
  return border_image_slice_initial_value_.Get();
}

const CSSValue* CSSValuePool::BorderImageWidthInitialValue() {
  if (!border_image_width_initial_value_) [[unlikely]] {
    border_image_width_initial_value_ = MakeGarbageCollected<CSSQuadValue>(
        CSSNumericLiteralValue::Create(1,
                                       CSSPrimitiveValue::UnitType::kInteger),
        CSSQuadValue::kSerializeAsQuad);
  }
  return border_image_width_initial_value_.Get();
}

void CSSValuePool::Trace(Visitor* visitor) const {
  visitor->Trace(inherited_value_);
  visitor->Trace(initial_value_);
  visitor->Trace(unset_value_);
  visitor->Trace(revert_value_);
  visitor->Trace(revert_layer_value_);
  visitor->Trace(revert_rule_value_);
  visitor->Trace(invalid_variable_value_);
  visitor->Trace(cyclic_variable_value_);
  visitor->Trace(initial_color_value_);
  visitor->Trace(mixin_parameter_value_);
  visitor->Trace(color_transparent_);
  visitor->Trace(color_white_);
  visitor->Trace(color_black_);
  visitor->Trace(repeat_style_initial_value_);
  visitor->Trace(border_image_outset_initial_value_);
  visitor->Trace(border_image_repeat_initial_value_);
  visitor->Trace(border_image_slice_initial_value_);
  visitor->Trace(border_image_width_initial_value_);
  visitor->Trace(zero_seconds_value_);
  visitor->Trace(identifier_value_cache_);
  visitor->Trace(pixel_value_cache_);
  visitor->Trace(percent_value_cache_);
  visitor->Trace(number_value_cache_);
  visitor->Trace(color_value_cache_);
  visitor->Trace(font_face_value_cache_);
  visitor->Trace(font_family_value_cache_);
}

}  // namespace blink
