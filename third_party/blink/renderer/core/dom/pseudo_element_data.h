// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_DOM_PSEUDO_ELEMENT_DATA_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_DOM_PSEUDO_ELEMENT_DATA_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

#include "base/notreached.h"
#include "third_party/blink/renderer/core/dom/column_pseudo_element.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/node_rare_data_field.h"
#include "third_party/blink/renderer/core/dom/transition_pseudo_element_data.h"
#include "third_party/blink/renderer/core/style/computed_style_constants.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/sparse_vector.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string_hash.h"

namespace blink {

class PseudoElementData final : public GarbageCollected<PseudoElementData>,
                                public NodeRareDataField {
 public:
  PseudoElementData() = default;
  PseudoElementData(const PseudoElementData&) = delete;
  PseudoElementData& operator=(const PseudoElementData&) = delete;

  void SetPseudoElement(PseudoId,
                        PseudoElement*,
                        const AtomicString& pseudo_argument = g_null_atom);
  PseudoElement* GetPseudoElement(
      PseudoId,
      const AtomicString& pseudo_argument = g_null_atom) const;

  bool HasScrollButtonOrMarkerGroupPseudos() const;
  bool HasAXIncludedPseudos() const;

  using PseudoElementVector = HeapVector<Member<PseudoElement>, 2>;
  PseudoElementVector GetPseudoElements() const;
  const ColumnPseudoElementsVector* GetColumnPseudoElements() const {
    return column_pseudo_elements_;
  }
  ColumnPseudoElement* GetColumnPseudoElement(wtf_size_t idx) const {
    if (!column_pseudo_elements_ || idx >= column_pseudo_elements_->size()) {
      return nullptr;
    }
    return column_pseudo_elements_->at(idx);
  }
  void AddColumnPseudoElement(ColumnPseudoElement& column_pseudo_element) {
    if (!column_pseudo_elements_) {
      column_pseudo_elements_ =
          MakeGarbageCollected<ColumnPseudoElementsVector>();
    }
    DCHECK(column_pseudo_elements_->Find(column_pseudo_element) == kNotFound);
    column_pseudo_elements_->push_back(column_pseudo_element);
    DCHECK(HasPseudoElements());
  }
  void ClearColumnPseudoElements(wtf_size_t to_keep) {
    if (!column_pseudo_elements_ ||
        to_keep >= column_pseudo_elements_->size()) {
      return;
    }
    // Remove the elements from the vector before disposing them, since
    // disposing can re-enter and modify the vector.
    HeapVector<Member<ColumnPseudoElement>> to_dispose;
    for (wtf_size_t i = to_keep; i < column_pseudo_elements_->size(); ++i) {
      to_dispose.push_back(column_pseudo_elements_->at(i));
    }
    if (to_keep) {
      column_pseudo_elements_->Shrink(to_keep);
    } else {
      column_pseudo_elements_->clear();
    }
    for (ColumnPseudoElement* column_pseudo_element : to_dispose) {
      column_pseudo_element->Dispose();
    }
  }

  // Must return true if any of the pseudo-element members below is set: layout
  // tree attachment, detachment and rebuilding skip all pseudo-element work for
  // elements where this returns false, so any new member must be added here
  // (enforced by DCHECKs in SetPseudoElement(), AddColumnPseudoElement(), and
  // GetPseudoElements()).
  bool HasPseudoElements() const;
  void ClearPseudoElements();
  void Trace(Visitor* visitor) const override {
    visitor->Trace(pseudo_elements_);
    visitor->Trace(transition_data_);
    visitor->Trace(column_pseudo_elements_);
    visitor->Trace(highlight_pseudo_elements_);
    NodeRareDataField::Trace(visitor);
  }

 private:
  enum class FieldId : uint8_t {
    // AX-included pseudo-elements are grouped first so HasAXIncludedPseudos()
    // and HasScrollButtonOrMarkerGroupPseudos() are O(1) bitmask checks.
    // ::before and ::after are placed first so the common 1-2 pseudo case
    // appends in O(1) without shifting.
    kFirstAXIncluded = 0,
    kBefore = kFirstAXIncluded,
    kAfter,
    kMarker,
    kScrollMarker,
    kFirstScrollButtonOrMarkerGroup,
    kScrollMarkerGroupBefore = kFirstScrollButtonOrMarkerGroup,
    kScrollMarkerGroupAfter,
    kScrollButtonBlockStart,
    kScrollButtonInlineStart,
    kScrollButtonInlineEnd,
    kScrollButtonBlockEnd,
    kLastScrollButtonOrMarkerGroup = kScrollButtonBlockEnd,
    kLastAXIncluded = kScrollButtonBlockEnd,
    kCheckMark,
    kExpandIcon,
    kPickerIcon,
    kInterestButton,
    kFirstLetter,
    kBackdrop,
    kOverscrollAreaParent,
    kSkeleton,
    kNumFields,
  };

  static constexpr auto kPseudoIdToFieldId = []() {
    std::array<FieldId, kAfterLastInternalPseudoId> table;
    table.fill(FieldId::kNumFields);
    table[kPseudoIdBefore] = FieldId::kBefore;
    table[kPseudoIdAfter] = FieldId::kAfter;
    table[kPseudoIdMarker] = FieldId::kMarker;
    table[kPseudoIdScrollMarker] = FieldId::kScrollMarker;
    table[kPseudoIdScrollMarkerGroupBefore] = FieldId::kScrollMarkerGroupBefore;
    table[kPseudoIdScrollMarkerGroupAfter] = FieldId::kScrollMarkerGroupAfter;
    table[kPseudoIdScrollButtonBlockStart] = FieldId::kScrollButtonBlockStart;
    table[kPseudoIdScrollButtonInlineStart] = FieldId::kScrollButtonInlineStart;
    table[kPseudoIdScrollButtonInlineEnd] = FieldId::kScrollButtonInlineEnd;
    table[kPseudoIdScrollButtonBlockEnd] = FieldId::kScrollButtonBlockEnd;
    table[kPseudoIdCheckMark] = FieldId::kCheckMark;
    table[kPseudoIdExpandIcon] = FieldId::kExpandIcon;
    table[kPseudoIdPickerIcon] = FieldId::kPickerIcon;
    table[kPseudoIdInterestButton] = FieldId::kInterestButton;
    table[kPseudoIdFirstLetter] = FieldId::kFirstLetter;
    table[kPseudoIdOverscrollAreaParent] = FieldId::kOverscrollAreaParent;
    table[kPseudoIdBackdrop] = FieldId::kBackdrop;
    table[kPseudoIdSkeleton] = FieldId::kSkeleton;
    return table;
  }();

  static constexpr FieldId PseudoIdToFieldId(PseudoId pseudo_id) {
    return static_cast<size_t>(pseudo_id) < kPseudoIdToFieldId.size()
               ? kPseudoIdToFieldId[pseudo_id]
               : FieldId::kNumFields;
  }

  // Inline capacity of 2 avoids a separate Oilpan backing allocation for the
  // common ::before / ::after cases while adding no extra size over inline
  // capacity of 1 under pointer compression (due to 8-byte Vector alignment).
  SparseVector<FieldId, Member<PseudoElement>, 2> pseudo_elements_;

  Member<TransitionPseudoElementData> transition_data_;

  // Column pseudo-elements are created once per column (fragmentainer)
  // with style specified with ::column. They live here as array, since there is
  // no Element for column (fragmentainer), and they should appear somewhere for
  // focus and a11y.
  Member<ColumnPseudoElementsVector> column_pseudo_elements_;

  using HighlightPseudoElementMap =
      GCedHeapHashMap<std::pair<PseudoId, AtomicString>, Member<PseudoElement>>;
  // Shared ownership does not make highlights pseudo-tree children.
  Member<HighlightPseudoElementMap> highlight_pseudo_elements_;
};

inline bool PseudoElementData::HasPseudoElements() const {
  return !pseudo_elements_.empty() || transition_data_ ||
         (column_pseudo_elements_ && !column_pseudo_elements_->empty()) ||
         (highlight_pseudo_elements_ && !highlight_pseudo_elements_->empty());
}

inline void PseudoElementData::ClearPseudoElements() {
  if (!pseudo_elements_.empty()) {
    // Remove elements before disposing them, since disposing can re-enter and
    // modify `pseudo_elements_`.
    PseudoElementVector to_dispose(
        pseudo_elements_, [](const auto& entry) { return entry.value; });
    pseudo_elements_.clear();
    for (PseudoElement* pseudo_element : to_dispose) {
      pseudo_element->Dispose();
    }
  }
  if (ColumnPseudoElementsVector* columns = column_pseudo_elements_.Release()) {
    for (ColumnPseudoElement* column_pseudo_element : *columns) {
      column_pseudo_element->Dispose();
    }
    columns->clear();
  }
  if (TransitionPseudoElementData* transition_data =
          transition_data_.Release()) {
    transition_data->ClearPseudoElements();
  }
  if (HighlightPseudoElementMap* highlights =
          highlight_pseudo_elements_.Release()) {
    for (auto& entry : *highlights) {
      entry.value->Dispose();
    }
    highlights->clear();
  }
}

inline void PseudoElementData::SetPseudoElement(
    PseudoId pseudo_id,
    PseudoElement* element,
    const AtomicString& pseudo_argument) {
  PseudoElement* previous_element = nullptr;
  if (FieldId field_id = PseudoIdToFieldId(pseudo_id);
      field_id != FieldId::kNumFields) {
    if (pseudo_elements_.HasField(field_id)) {
      previous_element = pseudo_elements_.GetField(field_id);
    }
    if (element) {
      pseudo_elements_.SetField(field_id, element);
    } else if (previous_element) {
      pseudo_elements_.EraseField(field_id);
    }
  } else if (IsHighlightPseudoElement(pseudo_id)) {
    previous_element = GetPseudoElement(pseudo_id, pseudo_argument);
    // Built-in highlights have a null argument, which cannot be hashed.
    auto key = std::pair(
        pseudo_id, pseudo_argument.IsNull() ? g_empty_atom : pseudo_argument);
    if (element) {
      if (!highlight_pseudo_elements_) {
        highlight_pseudo_elements_ =
            MakeGarbageCollected<HighlightPseudoElementMap>();
      }
      highlight_pseudo_elements_->Set(key, element);
    } else if (highlight_pseudo_elements_) {
      highlight_pseudo_elements_->erase(key);
    }
  } else if (IsTransitionPseudoElement(pseudo_id)) {
    if (element && !transition_data_) {
      transition_data_ = MakeGarbageCollected<TransitionPseudoElementData>();
    }
    if (transition_data_) {
      transition_data_->SetPseudoElement(pseudo_id, element, pseudo_argument);
      if (!transition_data_->HasPseudoElements()) {
        transition_data_ = nullptr;
      }
    }
  } else {
    NOTREACHED();
  }

  if (previous_element) {
    previous_element->Dispose();
  }
  DCHECK(!element || HasPseudoElements());
}

inline PseudoElement* PseudoElementData::GetPseudoElement(
    PseudoId pseudo_id,
    const AtomicString& pseudo_argument) const {
  if (FieldId field_id = PseudoIdToFieldId(pseudo_id);
      field_id != FieldId::kNumFields) {
    return pseudo_elements_.HasField(field_id)
               ? pseudo_elements_.GetField(field_id).Get()
               : nullptr;
  }
  if (IsTransitionPseudoElement(pseudo_id)) {
    return transition_data_
               ? transition_data_->GetPseudoElement(pseudo_id, pseudo_argument)
               : nullptr;
  }
  if (IsHighlightPseudoElement(pseudo_id) && highlight_pseudo_elements_) {
    auto it = highlight_pseudo_elements_->find(std::pair(
        pseudo_id, pseudo_argument.IsNull() ? g_empty_atom : pseudo_argument));
    return it == highlight_pseudo_elements_->end() ? nullptr : it->value.Get();
  }
  return nullptr;
}

inline bool PseudoElementData::HasScrollButtonOrMarkerGroupPseudos() const {
  // We exclude `kScrollMarker` because this would be a control nested under a
  // scroll marker group.
  return pseudo_elements_.HasFieldInRange(
      FieldId::kFirstScrollButtonOrMarkerGroup,
      FieldId::kLastScrollButtonOrMarkerGroup);
}

inline bool PseudoElementData::HasAXIncludedPseudos() const {
  return pseudo_elements_.HasFieldInRange(FieldId::kFirstAXIncluded,
                                          FieldId::kLastAXIncluded);
}

inline PseudoElementData::PseudoElementVector
PseudoElementData::GetPseudoElements() const {
  PseudoElementData::PseudoElementVector result(
      pseudo_elements_, [](const auto& entry) { return entry.value; });
  if (transition_data_) {
    transition_data_->AddPseudoElements(&result);
  }
  if (column_pseudo_elements_) {
    result.append_range(*column_pseudo_elements_);
  }
  if (highlight_pseudo_elements_) {
    result.append_range(highlight_pseudo_elements_->Values());
  }
  DCHECK(result.empty() || HasPseudoElements());
  return result;
}

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_DOM_PSEUDO_ELEMENT_DATA_H_
