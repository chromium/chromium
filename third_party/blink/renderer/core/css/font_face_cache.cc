/*
 * Copyright (C) 2007, 2008, 2011 Apple Inc. All rights reserved.
 * Copyright (C) 2013 Google Inc. All rights reserved.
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

#include "third_party/blink/renderer/core/css/font_face_cache.h"

#include <numeric>

#include "base/check.h"
#include "base/check_op.h"
#include "base/numerics/checked_math.h"
#include "third_party/blink/renderer/core/css/css_segmented_font_face.h"
#include "third_party/blink/renderer/core/css/css_value_list.h"
#include "third_party/blink/renderer/core/css/font_face.h"
#include "third_party/blink/renderer/core/css/style_rule.h"
#include "third_party/blink/renderer/core/loader/resource/font_resource.h"
#include "third_party/blink/renderer/platform/font_family_names.h"
#include "third_party/blink/renderer/platform/fonts/font_description.h"
#include "third_party/blink/renderer/platform/fonts/font_selection_algorithm.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_fetcher.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"

namespace blink {

FontFaceCache::FontFaceCache() = default;

FontFaceCache::MutationForbiddenScope::MutationForbiddenScope(
    FontFaceCache* cache) {
  CHECK(cache);
  if (RuntimeEnabledFeatures::FontFaceContainerMutationChecksEnabled()) {
    cache_ = cache;
    cache_->mutation_forbidden_count_ =
        base::CheckAdd(cache_->mutation_forbidden_count_, 1).ValueOrDie();
  }
}

FontFaceCache::MutationForbiddenScope::~MutationForbiddenScope() {
  if (cache_) {
    CHECK_GT(cache_->mutation_forbidden_count_, 0u);
    --cache_->mutation_forbidden_count_;
  }
}

void FontFaceCache::CheckMutationAllowed() const {
  if (RuntimeEnabledFeatures::FontFaceContainerMutationChecksEnabled()) {
    CHECK_EQ(mutation_forbidden_count_, 0u);
  }
}

void FontFaceCache::Add(const StyleRuleFontFace* font_face_rule,
                        FontFace* font_face) {
  CheckMutationAllowed();
  if (!style_rule_to_font_face_.insert(font_face_rule, font_face)
           .is_new_entry) {
    return;
  }
  AddFontFaceInternal(font_face, true);
}

FontFace* FontFaceCache::Get(const StyleRuleFontFace* rule) const {
  const auto it = style_rule_to_font_face_.find(rule);
  return it == style_rule_to_font_face_.end() ? nullptr : it->value.Get();
}

void FontFaceCache::SegmentedFacesByFamily::AddFontFace(FontFace* font_face,
                                                        bool css_connected) {
  const auto result = map_.insert(font_face->familyNameUnquoted(), nullptr);
  if (result.is_new_entry) {
    result.stored_value->value = MakeGarbageCollected<CapabilitiesSet>();
  }

  CapabilitiesSet* family_faces = result.stored_value->value;
  family_faces->AddFontFace(font_face, css_connected);
}

void FontFaceCache::SegmentedFacesByFamily::AddFontFace(
    FontFace* font_face,
    const AtomicString& family,
    const FontSelectionCapabilities& capabilities,
    bool css_connected) {
  const auto result = map_.insert(family, nullptr);
  if (result.is_new_entry) {
    result.stored_value->value = MakeGarbageCollected<CapabilitiesSet>();
  }

  CapabilitiesSet* family_faces = result.stored_value->value;
  family_faces->AddFontFace(font_face, capabilities, css_connected);
  const auto key_result =
      face_keys_.insert(font_face, StoredFaceKey{family, capabilities});
  DCHECK(key_result.is_new_entry);
}

void FontFaceCache::AddFontFace(FontFace* font_face, bool css_connected) {
  CheckMutationAllowed();
  AddFontFaceInternal(font_face, css_connected);
}

void FontFaceCache::AddFontFaceInternal(FontFace* font_face,
                                        bool css_connected) {
  MutationForbiddenScope forbid_mutation(this);
  if (RuntimeEnabledFeatures::FontFaceCacheStoredKeysEnabled()) {
    // Evaluate capabilities before mutating or acquiring iterators into
    // internal maps, as resolving font-relative units may trigger font loading.
    const FontSelectionCapabilities capabilities =
        font_face->GetFontSelectionCapabilities();
    DCHECK(capabilities.IsValid());
    DCHECK(!capabilities.IsHashTableDeletedValue());
    if (RuntimeEnabledFeatures::FontFaceCapabilitiesRangeValidationEnabled()) {
      DCHECK(capabilities != FontSelectionCapabilities());
    }

    if (std::optional<AtomicString> previous_family =
            segmented_faces_.RemoveFontFaceByStoredKey(font_face)) {
      font_selection_query_cache_.Remove(*previous_family);
    }

    const AtomicString& family = font_face->familyNameUnquoted();
    segmented_faces_.AddFontFace(font_face, family, capabilities,
                                 css_connected);

    if (css_connected) {
      css_connected_font_faces_.insert(font_face);
    }

    font_selection_query_cache_.Remove(family);
    return;
  }

  if (RuntimeEnabledFeatures::FontFaceCapabilitiesRangeValidationEnabled()) {
    const FontSelectionCapabilities capabilities =
        font_face->GetFontSelectionCapabilities();
    DCHECK(capabilities.IsValid() && !capabilities.IsHashTableDeletedValue() &&
           capabilities != FontSelectionCapabilities());
  } else {
    DCHECK(
        font_face->GetFontSelectionCapabilities().IsValid() &&
        !font_face->GetFontSelectionCapabilities().IsHashTableDeletedValue());
  }

  segmented_faces_.AddFontFace(font_face, css_connected);

  if (css_connected) {
    css_connected_font_faces_.insert(font_face);
  }

  font_selection_query_cache_.Remove(font_face->familyNameUnquoted());
}

void FontFaceCache::FontSelectionQueryCache::Remove(
    const AtomicString& family) {
  map_.erase(family);
}

void FontFaceCache::CapabilitiesSet::AddFontFace(FontFace* font_face,
                                                 bool css_connected) {
  if (RuntimeEnabledFeatures::FontFaceCapabilitiesRangeValidationEnabled()) {
    const FontSelectionCapabilities capabilities =
        font_face->GetFontSelectionCapabilities();
    AddFontFace(font_face, capabilities, css_connected);
    return;
  }

  const auto result =
      map_.insert(font_face->GetFontSelectionCapabilities(), nullptr);
  if (result.is_new_entry) {
    result.stored_value->value = MakeGarbageCollected<CSSSegmentedFontFace>(
        font_face->GetFontSelectionCapabilities());
  }

  result.stored_value->value->AddFontFace(font_face, css_connected);
}

void FontFaceCache::CapabilitiesSet::AddFontFace(
    FontFace* font_face,
    const FontSelectionCapabilities& capabilities,
    bool css_connected) {
  if (RuntimeEnabledFeatures::FontFaceCapabilitiesRangeValidationEnabled()) {
    CHECK(capabilities != FontSelectionCapabilities());
  }

  const auto result = map_.insert(capabilities, nullptr);
  if (result.is_new_entry) {
    result.stored_value->value =
        MakeGarbageCollected<CSSSegmentedFontFace>(capabilities);
  }

  result.stored_value->value->AddFontFace(font_face, css_connected);
}

void FontFaceCache::Remove(const StyleRuleFontFace* font_face_rule) {
  CheckMutationAllowed();
  MutationForbiddenScope forbid_mutation(this);
  if (FontFace* font_face = style_rule_to_font_face_.Take(font_face_rule)) {
    RemoveFontFaceInternal(font_face, true);
  }
}

bool FontFaceCache::SegmentedFacesByFamily::RemoveFontFace(
    FontFace* font_face) {
  auto it = map_.find(font_face->familyNameUnquoted());
  if (it == map_.end()) {
    // The font face's family may have changed after a descriptor update
    // (e.g., setFamily), so the current family name no longer matches the key
    // under which it was stored. Search all entries.
    for (it = map_.begin(); it != map_.end(); ++it) {
      if (it->value->RemoveFontFace(font_face)) {
        if (it->value->IsEmpty()) {
          map_.erase(it);
        }
        return true;
      }
    }
    return false;
  }

  CapabilitiesSet* family_segmented_faces = it->value;
  if (!family_segmented_faces->RemoveFontFace(font_face)) {
    return false;
  }
  if (family_segmented_faces->IsEmpty()) {
    map_.erase(it);
  }
  return true;
}

std::optional<AtomicString>
FontFaceCache::SegmentedFacesByFamily::RemoveFontFaceByStoredKey(
    FontFace* font_face) {
  auto key_it = face_keys_.find(font_face);
  if (key_it == face_keys_.end()) {
    return std::nullopt;
  }
  StoredFaceKey stored_key = std::move(key_it->value);
  face_keys_.erase(key_it);

  auto it = map_.find(stored_key.family);
  DCHECK(it != map_.end());
  if (it == map_.end()) {
    return std::nullopt;
  }

  CapabilitiesSet* family_segmented_faces = it->value;
  const bool removed = family_segmented_faces->RemoveFontFace(
      font_face, stored_key.capabilities);
  DCHECK(removed);
  if (!removed) {
    return std::nullopt;
  }
  if (family_segmented_faces->IsEmpty()) {
    map_.erase(it);
  }
  return stored_key.family;
}

bool FontFaceCache::RemoveFontFace(FontFace* font_face, bool css_connected) {
  CheckMutationAllowed();
  MutationForbiddenScope forbid_mutation(this);
  return RemoveFontFaceInternal(font_face, css_connected);
}

bool FontFaceCache::RemoveFontFaceInternal(FontFace* font_face,
                                           bool css_connected) {
  if (RuntimeEnabledFeatures::FontFaceCacheStoredKeysEnabled()) {
    std::optional<AtomicString> stored_family =
        segmented_faces_.RemoveFontFaceByStoredKey(font_face);
    if (!stored_family) {
      return false;
    }

    font_selection_query_cache_.Remove(*stored_family);
    const AtomicString& current_family = font_face->familyNameUnquoted();
    DCHECK(!current_family.IsNull());
    if (*stored_family != current_family) {
      font_selection_query_cache_.Remove(current_family);
    }
  } else {
    if (!segmented_faces_.RemoveFontFace(font_face)) {
      return false;
    }

    font_selection_query_cache_.Remove(font_face->familyNameUnquoted());
  }

  if (css_connected) {
    css_connected_font_faces_.erase(font_face);
  }
  return true;
}

bool FontFaceCache::CapabilitiesSet::RemoveFontFace(FontFace* font_face) {
  Map::iterator it = map_.find(font_face->GetFontSelectionCapabilities());
  if (it == map_.end() || !it->value->RemoveFontFace(font_face)) {
    // The capabilities may have changed after a descriptor update (e.g., weight
    // swap between two faces in the same family), so the current key no longer
    // matches the stored one.
    for (it = map_.begin(); it != map_.end(); ++it) {
      if (it->value->RemoveFontFace(font_face)) {
        break;
      }
    }
    if (it == map_.end()) {
      return false;
    }
  }

  if (it->value->IsEmpty()) {
    map_.erase(it);
  }
  return true;
}

bool FontFaceCache::CapabilitiesSet::RemoveFontFace(
    FontFace* font_face,
    const FontSelectionCapabilities& capabilities) {
  Map::iterator it = map_.find(capabilities);
  if (it == map_.end() || !it->value->RemoveFontFace(font_face)) {
    return false;
  }

  if (it->value->IsEmpty()) {
    map_.erase(it);
  }
  return true;
}

bool FontFaceCache::ClearCSSConnected() {
  CheckMutationAllowed();
  if (style_rule_to_font_face_.empty()) {
    return false;
  }
  MutationForbiddenScope forbid_mutation(this);
  StyleRuleToFontFace rules;
  rules.swap(style_rule_to_font_face_);
  for (const auto& item : rules) {
    RemoveFontFaceInternal(item.value, true);
  }
  return true;
}

void FontFaceCache::ClearAll() {
  CheckMutationAllowed();
  if (segmented_faces_.IsEmpty() && style_rule_to_font_face_.empty() &&
      css_connected_font_faces_.empty()) {
    return;
  }

  MutationForbiddenScope forbid_mutation(this);
  segmented_faces_.Clear();
  font_selection_query_cache_.Clear();
  style_rule_to_font_face_.clear();
  css_connected_font_faces_.clear();
}

void FontFaceCache::SegmentedFacesByFamily::Clear() {
  map_.clear();
  face_keys_.clear();
}

void FontFaceCache::FontSelectionQueryCache::Clear() {
  map_.clear();
}

FontFaceCache::CapabilitiesSet* FontFaceCache::SegmentedFacesByFamily::Find(
    const AtomicString& family) const {
  const auto it = map_.find(family);
  if (it == map_.end()) {
    return nullptr;
  }
  return it->value.Get();
}

CSSSegmentedFontFace* FontFaceCache::Get(
    const FontDescription& font_description,
    const AtomicString& family) {
  MutationForbiddenScope forbid_mutation(this);
  CapabilitiesSet* family_faces = segmented_faces_.Find(family);
  if (!family_faces) {
    return nullptr;
  }

  return font_selection_query_cache_.GetOrCreate(
      font_description.GetFontSelectionRequest(), family, family_faces);
}

CSSSegmentedFontFace* FontFaceCache::FontSelectionQueryCache::GetOrCreate(
    const FontSelectionRequest& request,
    const AtomicString& family,
    CapabilitiesSet* family_faces) {
  const auto result = map_.insert(family, nullptr);
  if (result.is_new_entry) {
    result.stored_value->value =
        MakeGarbageCollected<FontSelectionQueryResult>();
  }
  return result.stored_value->value->GetOrCreate(request, *family_faces);
}

CSSSegmentedFontFace* FontFaceCache::FontSelectionQueryResult::GetOrCreate(
    const FontSelectionRequest& request,
    const CapabilitiesSet& family_faces) {
  const auto face_entry = map_.insert(request, nullptr);
  if (!face_entry.is_new_entry) {
    return face_entry.stored_value->value.Get();
  }

  // If we don't have a previously cached result for this request, we now need
  // to iterate over all entries in the CapabilitiesSet for one family and
  // extract the best CSSSegmentedFontFace from those.

  // The FontSelectionAlgorithm needs to know the boundaries of stretch, style,
  // range for all the available faces in order to calculate distances
  // correctly.
  FontSelectionCapabilities all_faces_boundaries;
  for (const auto& item : family_faces) {
    all_faces_boundaries.Expand(item.value->GetFontSelectionCapabilities());
  }

  FontSelectionAlgorithm font_selection_algorithm(request,
                                                  all_faces_boundaries);
  for (const auto& item : family_faces) {
    const FontSelectionCapabilities& candidate_key = item.key;
    CSSSegmentedFontFace* candidate_value = item.value;
    if (!face_entry.stored_value->value ||
        font_selection_algorithm.IsBetterMatchForRequest(
            candidate_key,
            face_entry.stored_value->value->GetFontSelectionCapabilities())) {
      face_entry.stored_value->value = candidate_value;
    }
  }
  return face_entry.stored_value->value.Get();
}

size_t FontFaceCache::GetNumSegmentedFacesForTesting() {
  return segmented_faces_.GetNumSegmentedFacesForTesting();
}

size_t FontFaceCache::SegmentedFacesByFamily::GetNumSegmentedFacesForTesting()
    const {
  return std::accumulate(
      map_.begin(), map_.end(), 0,
      [](size_t sum, const auto& entry) { return sum + entry.value->size(); });
}

void FontFaceCache::Trace(Visitor* visitor) const {
  visitor->Trace(segmented_faces_);
  visitor->Trace(font_selection_query_cache_);
  visitor->Trace(style_rule_to_font_face_);
  visitor->Trace(css_connected_font_faces_);
}

void FontFaceCache::CapabilitiesSet::Trace(Visitor* visitor) const {
  visitor->Trace(map_);
}

void FontFaceCache::FontSelectionQueryCache::Trace(Visitor* visitor) const {
  visitor->Trace(map_);
}

void FontFaceCache::FontSelectionQueryResult::Trace(Visitor* visitor) const {
  visitor->Trace(map_);
}

void FontFaceCache::SegmentedFacesByFamily::Trace(Visitor* visitor) const {
  visitor->Trace(map_);
  visitor->Trace(face_keys_);
}

}  // namespace blink
