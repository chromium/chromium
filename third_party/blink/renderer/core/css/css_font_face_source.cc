/*
 * Copyright (C) 2007, 2008, 2010, 2011 Apple Inc. All rights reserved.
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

#include "third_party/blink/renderer/core/css/css_font_face_source.h"

#include "base/check.h"
#include "third_party/blink/renderer/core/css/css_font_face.h"
#include "third_party/blink/renderer/platform/fonts/font_cache_key.h"
#include "third_party/blink/renderer/platform/fonts/font_description.h"
#include "third_party/blink/renderer/platform/fonts/font_face_creation_params.h"
#include "third_party/blink/renderer/platform/fonts/simple_font_data.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"

namespace blink {

CSSFontFaceSource::~CSSFontFaceSource() = default;

class [[nodiscard]] CSSFontFaceSource::
    FontDataTableMutationForbiddenScope final {
  STACK_ALLOCATED();

 public:
  // `source` must be non-null and outlive this scope.
  explicit FontDataTableMutationForbiddenScope(CSSFontFaceSource* source) {
    CHECK(source);
    source->CheckFontDataTableMutationAllowed();
    if (RuntimeEnabledFeatures::FontFaceContainerMutationChecksEnabled()) {
      source_ = source;
      source_->is_font_data_table_mutation_forbidden_ = true;
    }
  }
  FontDataTableMutationForbiddenScope(
      const FontDataTableMutationForbiddenScope&) = delete;
  FontDataTableMutationForbiddenScope& operator=(
      const FontDataTableMutationForbiddenScope&) = delete;
  ~FontDataTableMutationForbiddenScope() {
    if (source_) {
      CHECK(source_->is_font_data_table_mutation_forbidden_);
      source_->is_font_data_table_mutation_forbidden_ = false;
    }
  }

 private:
  CSSFontFaceSource* source_ = nullptr;
};

const SimpleFontData* CSSFontFaceSource::GetFontData(
    const FontDescription& font_description,
    const FontSelectionCapabilities& font_selection_capabilities) {
  // If the font hasn't loaded or an error occurred, then we've got nothing.
  if (!IsValid()) {
    ReportFontLookup(font_description);
    return nullptr;
  }

  if (IsLocalNonBlocking()) {
    // We're local. Just return a SimpleFontData from the normal cache.
    return CreateFontData(font_description, font_selection_capabilities);
  }

  bool is_unique_match = false;
  FontCacheKey key =
      font_description.CacheKey(FontFaceCreationParams(), is_unique_match);

  auto it = font_data_table_.find(key);
  if (it != font_data_table_.end()) {
    return it->value;
  }

  const SimpleFontData* font_data;
  {
    FontDataTableMutationForbiddenScope forbid_mutation(this);
    font_data = CreateFontData(font_description, font_selection_capabilities);
  }
  font_data_table_.Set(key, font_data);
  return font_data;
}

void CSSFontFaceSource::ClearTable() {
  CheckFontDataTableMutationAllowed();
  font_data_table_.clear();
}

void CSSFontFaceSource::CheckFontDataTableMutationAllowed() const {
  if (RuntimeEnabledFeatures::FontFaceContainerMutationChecksEnabled()) {
    CHECK(!is_font_data_table_mutation_forbidden_);
  }
}

}  // namespace blink
