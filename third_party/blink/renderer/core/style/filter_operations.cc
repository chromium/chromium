/*
 * Copyright (C) 2011 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE COMPUTER, INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE COMPUTER, INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/core/style/filter_operations.h"

#include <algorithm>

#include "third_party/blink/renderer/platform/graphics/filters/filter.h"
#include "third_party/blink/renderer/platform/graphics/filters/filter_effect.h"

namespace blink {

FilterOperations::FilterOperations() = default;

void FilterOperations::Trace(Visitor* visitor) const {
  visitor->Trace(operations_);
}

bool FilterOperations::operator==(const FilterOperations& o) const {
  if (operations_.size() != o.operations_.size()) {
    return false;
  }

  unsigned s = operations_.size();
  for (unsigned i = 0; i < s; i++) {
    if (*operations_[i] != *o.operations_[i]) {
      return false;
    }
  }

  return true;
}

gfx::RectF FilterOperations::MapRect(
    const gfx::RectF& rect,
    const HeapVector<Member<Filter>>* reference_filters) const {
  wtf_size_t reference_index = 0;
  gfx::RectF mapped_rect = rect;
  for (const auto& operation : operations_) {
    if (operation->GetType() != FilterOperation::OperationType::kReference) {
      mapped_rect = operation->MapRect(mapped_rect);
      continue;
    }
    const Filter* filter =
        reference_filters && reference_index < reference_filters->size()
            ? (*reference_filters)[reference_index].Get()
            : nullptr;
    ++reference_index;
    if (const FilterEffect* last_effect =
            filter ? filter->LastEffect() : nullptr) {
      mapped_rect = last_effect->MapRect(mapped_rect);
    }
  }
  DCHECK(!reference_filters || reference_filters->empty() ||
         reference_filters->size() == reference_index);
  return mapped_rect;
}

bool FilterOperations::HasFilterThatMovesPixels() const {
  return std::ranges::any_of(operations_, [](const auto& operation) {
    return operation->MovesPixels();
  });
}

bool FilterOperations::HasReferenceFilter() const {
  return std::ranges::contains(operations_,
                               FilterOperation::OperationType::kReference,
                               &FilterOperation::GetType);
}

bool FilterOperations::UsesCurrentColor() const {
  return std::ranges::any_of(operations_, [](const auto& operation) {
    return operation->UsesCurrentColor();
  });
}

void FilterOperations::AddClient(SVGResourceClient& client) const {
  for (FilterOperation* operation : operations_) {
    if (operation->GetType() == FilterOperation::OperationType::kReference) {
      To<ReferenceFilterOperation>(*operation).AddClient(client);
    }
  }
}

void FilterOperations::RemoveClient(SVGResourceClient& client) const {
  for (FilterOperation* operation : operations_) {
    if (operation->GetType() == FilterOperation::OperationType::kReference) {
      To<ReferenceFilterOperation>(*operation).RemoveClient(client);
    }
  }
}

}  // namespace blink
