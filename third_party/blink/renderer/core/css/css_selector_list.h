/*
 * Copyright (C) 2008 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_CSS_CSS_SELECTOR_LIST_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_CSS_CSS_SELECTOR_LIST_H_

#include "base/compiler_specific.h"
#include "base/gtest_prod_util.h"
#include "base/types/pass_key.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/css/css_selector.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"

namespace blink {

// This class represents a CSS selector, i.e. a pattern of one or more
// simple selectors. https://www.w3.org/TR/css3-selectors/

// More specifically, a CSS selector is a chain of one or more sequences
// of simple selectors separated by combinators.
//
// For example, "div.c1 > span.c2 + .c3#ident" is represented as a
// CSSSelectorList that owns six CSSSelector instances.
//
// The simple selectors are stored in memory in the following order:
// .c3, #ident, span, .c2, div, .c1
// (See CSSSelector.h for more information.)
//
// First() and Next() can be used to traverse from right to left through
// the chain of sequences: .c3#ident then span.c2 then div.c1
//
// SelectorAt and IndexOfNextSelectorAfter provide an equivalent API:
// size_t index = 0;
// do {
//   const CSSSelector& sequence = selectorList.SelectorAt(index);
//   ...
//   index = IndexOfNextSelectorAfter(index);
// } while (index != kNotFound);
//
// Use CSSSelector::NextSimpleSelector() and
// CSSSelector::IsLastInComplexSelector() to traverse through each sequence of
// simple selectors, from .c3 to #ident; from span to .c2; from div to .c1
//
// StyleRule stores its selectors in an identical memory layout,
// but not as part of a CSSSelectorList (see its class comments).
// It reuses many of the exposed static member functions from CSSSelectorList
// to provide a subset of its API.
class CORE_EXPORT CSSSelectorList : public GarbageCollected<CSSSelectorList> {
 public:
  // Returns an empty selector list, for which IsValid() returns false.
  // This is a thread-local singleton shared by all callers; do not mutate
  // the object it points to.
  static CSSSelectorList* Empty();

  // Do not call; for Empty() only.
  explicit CSSSelectorList(base::PassKey<CSSSelectorList>) {
    first_selector_[0].SetMatch(CSSSelector::kInvalidList);
    first_selector_[0].SetLastInSelectorList(true);
  }

  // Do not call; for AdoptSelectorVector() and Copy() only. These populate
  // the trailing selector array inside the constructor: concurrent marking
  // may only trace an object once it is flagged as fully constructed, and
  // that flag is what orders the writes below before a marker's Trace().
  CSSSelectorList(base::PassKey<CSSSelectorList>,
                  base::span<CSSSelector> selector_vector) {
    AdoptSelectorVector(selector_vector, first_selector_);
  }
  CSSSelectorList(base::PassKey<CSSSelectorList>,
                  const CSSSelectorList& other,
                  unsigned length)
      : first_selector_{other.first_selector_[0]} {
    DCHECK_GT(length, 0u);
    for (unsigned i = 1; i < length; ++i) {
      UNSAFE_BUFFERS(new (&first_selector_[i])
                         CSSSelector(other.first_selector_[i]));
    }
  }

  ~CSSSelectorList();

  static CSSSelectorList* AdoptSelectorVector(
      base::span<CSSSelector> selector_vector);
  static void AdoptSelectorVector(base::span<CSSSelector> selector_vector,
                                  CSSSelector* selector_array);

  CSSSelectorList* Copy() const;
  static HeapVector<CSSSelector> Copy(const CSSSelector* selector_list);

  static bool IsValid(const CSSSelector& first) {
    return first.Match() != CSSSelector::kInvalidList;
  }
  bool IsValid() const { return IsValid(*first_selector_); }
  const CSSSelector* First() const {
    if (IsInvalidWithoutUnparsed()) {
      return nullptr;
    }
    return first_selector_->IsUnparsedInvalid() ? Next(*first_selector_)
                                                : first_selector_;
  }
  const CSSSelector* FirstIncludingUnparsedInvalid() const {
    return IsInvalidWithoutUnparsed() ? nullptr : first_selector_;
  }
  static const CSSSelector* Next(const CSSSelector&);
  static CSSSelector* Next(CSSSelector&);
  static const CSSSelector* NextIncludingUnparsedInvalid(const CSSSelector&);
  static CSSSelector* NextIncludingUnparsedInvalid(CSSSelector&);

  // Returns true when there is exactly one complex selector in the list,
  // and false otherwise.
  static bool IsSingleComplexSelector(const CSSSelector& first) {
    return IsValid(first) && !Next(first);
  }
  bool IsSingleComplexSelector() const {
    return IsSingleComplexSelector(*first_selector_);
  }
  const CSSSelector& SelectorAt(wtf_size_t index) const {
    DCHECK(!IsInvalidWithoutUnparsed());
    return UNSAFE_BUFFERS(first_selector_[index]);
  }

  wtf_size_t SelectorIndex(const CSSSelector& selector) const {
    DCHECK(!IsInvalidWithoutUnparsed());
    return static_cast<wtf_size_t>(&selector - first_selector_);
  }

  wtf_size_t IndexOfNextSelectorAfter(wtf_size_t index) const {
    const CSSSelector& current = SelectorAt(index);
    const CSSSelector* next = Next(current);
    if (!next) {
      return kNotFound;
    }
    return SelectorIndex(*next);
  }

  String SelectorsText() const {
    return SelectorsText(FirstIncludingUnparsedInvalid());
  }
  static String SelectorsText(const CSSSelector* first);

  // Selector lists don't know their length, computing it is O(n) and should be
  // avoided when possible. Instead iterate from first() and using next().
  unsigned ComputeLength() const;

  // Return the specificity of the selector with the highest specificity.
  unsigned MaximumSpecificity() const;

  // Re-nest each simple selector in `selector_list` into `result`,
  // falling back to the original simple selector when CSSSelector::Renest
  // returns no value, and returning 'true' if at least one simple selector
  // needed re-nesting.
  //
  // See also CSSSelector::Renest.
  static bool Renest(const CSSSelector* selector_list,
                     StyleRule* new_parent,
                     HeapVector<CSSSelector>& result);

  // Returns a re-nested selector list (see CSSSelector::Renest),
  // or `this` if no re-nested was required.
  CSSSelectorList* Renest(StyleRule* new_parent);
  const CSSSelectorList* Renest(StyleRule* new_parent) const;

  CSSSelectorList(const CSSSelectorList&) = delete;
  CSSSelectorList& operator=(const CSSSelectorList&) = delete;
  CSSSelectorList(CSSSelectorList&&) = delete;
  CSSSelectorList& operator=(CSSSelectorList&&) = delete;

  void Trace(Visitor* visitor) const;

 private:
  FRIEND_TEST_ALL_PREFIXES(CSSSelector, CopyUnparsedInvalidList);

  static bool IsInvalidWithoutUnparsed(const CSSSelector& first) {
    return !IsValid(first) && !first.IsUnparsedInvalid();
  }
  bool IsInvalidWithoutUnparsed() const {
    return IsInvalidWithoutUnparsed(*first_selector_);
  }

  // All of the remaining CSSSelector objects are allocated on
  // AdditionalBytes, and thus live immediately after this object. The length
  // is not stored explicitly anywhere: End of a multipart selector is
  // indicated by is_last_in_complexlector_ bit in the last item. End of the
  // array is indicated by is_last_in_selector_list_ bit in the last item.
  CSSSelector first_selector_[1];
};

inline const CSSSelector* CSSSelectorList::Next(const CSSSelector& current) {
  return Next(const_cast<CSSSelector&>(current));
}

inline CSSSelector* CSSSelectorList::Next(CSSSelector& current) {
  CSSSelector* next = &current;
  while ((next = NextIncludingUnparsedInvalid(*next))) {
    if (!next->IsUnparsedInvalid()) {
      return next;
    }
  }
  return nullptr;
}

inline const CSSSelector* CSSSelectorList::NextIncludingUnparsedInvalid(
    const CSSSelector& current) {
  return NextIncludingUnparsedInvalid(const_cast<CSSSelector&>(current));
}

inline CSSSelector* CSSSelectorList::NextIncludingUnparsedInvalid(
    CSSSelector& current) {
  // Skip subparts of compound selectors.
  CSSSelector* last = &current;
  while (!last->IsLastInComplexSelector()) {
    UNSAFE_BUFFERS(last++);
  }
  return last->IsLastInSelectorList() ? nullptr : UNSAFE_BUFFERS(last + 1);
}

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_CSS_CSS_SELECTOR_LIST_H_
