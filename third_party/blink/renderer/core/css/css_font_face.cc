/*
 * Copyright (C) 2007, 2008, 2011 Apple Inc. All rights reserved.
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

#include "third_party/blink/renderer/core/css/css_font_face.h"

#include <algorithm>
#include <optional>

#include "base/check.h"
#include "base/check_op.h"
#include "base/numerics/checked_math.h"
#include "base/trace_event/typed_macros.h"
#include "third_party/blink/renderer/core/css/css_font_face_source.h"
#include "third_party/blink/renderer/core/css/css_font_selector.h"
#include "third_party/blink/renderer/core/css/css_segmented_font_face.h"
#include "third_party/blink/renderer/core/css/font_face.h"
#include "third_party/blink/renderer/core/css/font_face_set_document.h"
#include "third_party/blink/renderer/core/css/font_face_set_worker.h"
#include "third_party/blink/renderer/core/css/font_size_functions.h"
#include "third_party/blink/renderer/core/css/remote_font_face_source.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/workers/worker_global_scope.h"
#include "third_party/blink/renderer/platform/fonts/font_custom_platform_data.h"
#include "third_party/blink/renderer/platform/fonts/font_description.h"
#include "third_party/blink/renderer/platform/fonts/simple_font_data.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_fetcher.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"

namespace blink {

class [[nodiscard]] CSSFontFace::SourcesIterationScope final {
  STACK_ALLOCATED();

 public:
  // `face` must be non-null and outlive this scope.
  explicit SourcesIterationScope(CSSFontFace* face) {
    CHECK(face);
    if (RuntimeEnabledFeatures::FontFaceContainerMutationChecksEnabled()) {
      face_ = face;
      face_->sources_iteration_count_ =
          base::CheckAdd(face_->sources_iteration_count_, 1).ValueOrDie();
    }
  }
  SourcesIterationScope(const SourcesIterationScope&) = delete;
  SourcesIterationScope& operator=(const SourcesIterationScope&) = delete;
  ~SourcesIterationScope() {
    if (face_) {
      CHECK_GT(face_->sources_iteration_count_, 0u);
      --face_->sources_iteration_count_;
    }
  }

 private:
  CSSFontFace* face_ = nullptr;
};

class [[nodiscard]] CSSFontFace::SegmentedFontFacesIterationScope final {
  STACK_ALLOCATED();

 public:
  // `face` must be non-null and outlive this scope.
  explicit SegmentedFontFacesIterationScope(const CSSFontFace* face) {
    CHECK(face);
    if (RuntimeEnabledFeatures::FontFaceContainerMutationChecksEnabled()) {
      face_ = face;
      face_->segmented_font_faces_iteration_count_ =
          base::CheckAdd(face_->segmented_font_faces_iteration_count_, 1)
              .ValueOrDie();
    }
  }
  SegmentedFontFacesIterationScope(const SegmentedFontFacesIterationScope&) =
      delete;
  SegmentedFontFacesIterationScope& operator=(
      const SegmentedFontFacesIterationScope&) = delete;
  ~SegmentedFontFacesIterationScope() {
    if (face_) {
      CHECK_GT(face_->segmented_font_faces_iteration_count_, 0u);
      --face_->segmented_font_faces_iteration_count_;
    }
  }

 private:
  const CSSFontFace* face_ = nullptr;
};

void CSSFontFace::CheckSourcesNotIterating() const {
  if (RuntimeEnabledFeatures::FontFaceContainerMutationChecksEnabled()) {
    CHECK_EQ(sources_iteration_count_, 0u);
  }
}

void CSSFontFace::CheckSegmentedFontFacesNotIterating() const {
  if (RuntimeEnabledFeatures::FontFaceContainerMutationChecksEnabled()) {
    CHECK_EQ(segmented_font_faces_iteration_count_, 0u);
  }
}

void CSSFontFace::AddSource(CSSFontFaceSource* source) {
  CheckSourcesNotIterating();
  sources_.push_back(source);
}

void CSSFontFace::AddSegmentedFontFace(
    CSSSegmentedFontFace* segmented_font_face) {
  CheckSegmentedFontFacesNotIterating();
  DCHECK(!segmented_font_faces_.Contains(segmented_font_face));
  segmented_font_faces_.insert(segmented_font_face);
}

void CSSFontFace::RemoveSegmentedFontFace(
    CSSSegmentedFontFace* segmented_font_face) {
  CheckSegmentedFontFacesNotIterating();
  DCHECK(segmented_font_faces_.Contains(segmented_font_face));
  segmented_font_faces_.erase(segmented_font_face);
}

void CSSFontFace::UpdateRanges(HeapVector<UnicodeRange>&& ranges) {
  ranges_ = MakeGarbageCollected<UnicodeRangeSet>(std::move(ranges));
}

void CSSFontFace::DidBeginLoad() {
  if (LoadStatus() == FontFace::kUnloaded) {
    SetLoadStatus(FontFace::kLoading);
  }
}

bool CSSFontFace::FontLoaded(CSSFontFaceSource* source) {
  if (!IsValid() || source != sources_.front()) {
    return false;
  }

  if (LoadStatus() == FontFace::kLoading) {
    if (source->IsValid()) {
      SetLoadStatus(FontFace::kLoaded);
    } else if (source->IsInFailurePeriod()) {
      CheckSourcesNotIterating();
      sources_.clear();
      SetLoadStatus(FontFace::kError);
    } else {
      CheckSourcesNotIterating();
      sources_.pop_front();
      Load();
    }
  }

  {
    SegmentedFontFacesIterationScope iteration_scope(this);
    for (CSSSegmentedFontFace* segmented_font_face : segmented_font_faces_) {
      segmented_font_face->FontFaceInvalidated();
    }
  }

  const FontCustomPlatformData* platform_data = source->GetCustomPlaftormData();
  if (LoadStatus() == FontFace::kLoaded && platform_data) {
    TRACE_EVENT("devtools.timeline", "RemoteFontLoaded", "url",
                source->GetURL(), "name",
                platform_data->GetPostScriptNameOrFamilyNameForInspector());
  }

  return true;
}

void CSSFontFace::SetDisplay(FontDisplay value) {
  SourcesIterationScope iteration_scope(this);
  for (auto& source : sources_) {
    source->SetDisplay(value);
  }
}

size_t CSSFontFace::ApproximateBlankCharacterCount() const {
  if (sources_.empty() || !sources_.front()->IsInBlockPeriod()) {
    return 0;
  }
  size_t approximate_character_count_ = 0;
  SegmentedFontFacesIterationScope iteration_scope(this);
  for (CSSSegmentedFontFace* segmented_font_face : segmented_font_faces_) {
    approximate_character_count_ +=
        segmented_font_face->ApproximateCharacterCount();
  }
  return approximate_character_count_;
}

bool CSSFontFace::FallbackVisibilityChanged(RemoteFontFaceSource* source) {
  if (!IsValid() || source != sources_.front()) {
    return false;
  }
  SegmentedFontFacesIterationScope iteration_scope(this);
  for (CSSSegmentedFontFace* segmented_font_face : segmented_font_faces_) {
    segmented_font_face->FontFaceInvalidated();
  }
  return true;
}

const SimpleFontData* CSSFontFace::GetFontData(
    const FontDescription& font_description) {
  if (!IsValid()) {
    return nullptr;
  }

  // Apply the 'size-adjust' descriptor before font selection.
  // https://drafts.csswg.org/css-fonts-5/#descdef-font-face-size-adjust
  FontDescription size_adjusted_description =
      font_face_->HasSizeAdjust()
          ? font_description.SizeAdjustedFontDescription(
                font_face_->GetSizeAdjust())
          : font_description;

  size_adjusted_description.MergeFontFeatureSettingsWithDescriptor(
      font_face_->GetFontFeatureSettings().get());
  size_adjusted_description.MergeFontVariationSettingsWithDescriptor(
      font_face_->GetFontVariationSettings().get());

  // Re-check `IsValid()` because evaluating descriptors with font-relative
  // units (e.g., `1ch`) above may synchronously fail a font load and clear
  // `sources_`. Evaluate capabilities and metrics overrides before iterating
  // `sources_` for the same reason.
  if (!IsValid() || sources_.front()->IsInFailurePeriod()) {
    return nullptr;
  }
  const FontSelectionCapabilities capabilities =
      font_face_->GetFontSelectionCapabilities();
  const std::optional<FontMetricsOverride> metrics_override =
      font_face_->HasFontMetricsOverride()
          ? std::optional<FontMetricsOverride>(
                font_face_->GetFontMetricsOverride())
          : std::nullopt;
  // `GetFontSelectionCapabilities()` and `GetFontMetricsOverride()` may also
  // clear `sources_` (see above).
  if (!IsValid()) {
    return nullptr;
  }

  // https://www.w3.org/TR/css-fonts-4/#src-desc
  // "When a font is needed the user agent iterates over the set of references
  // listed, using the first one it can successfully activate."
  CSSFontFaceSource* active_source = nullptr;
  const SimpleFontData* result = nullptr;
  while (!sources_.empty()) {
    CSSFontFaceSource* source = sources_.front();

    // Bail out if the first source is in the Failure period, causing fallback
    // to next font-family.
    if (source->IsInFailurePeriod()) {
      return nullptr;
    }

    {
      SourcesIterationScope iteration_scope(this);
      result = source->GetFontData(size_adjusted_description, capabilities);
      if (result) {
        // The font data here is created using the primary font's description.
        // We need to adjust the size of a fallback font with actual font
        // metrics if the description has font-size-adjust.
        if (size_adjusted_description.HasSizeAdjust()) {
          if (auto adjusted_size =
                  FontSizeFunctions::MetricsMultiplierAdjustedFontSize(
                      result, size_adjusted_description)) {
            size_adjusted_description.SetAdjustedSize(adjusted_size.value());
            result =
                source->GetFontData(size_adjusted_description, capabilities);
          }
        }
        active_source = source;
        break;
      }
    }
    CheckSourcesNotIterating();
    if (!sources_.empty() && sources_.front() == source) {
      sources_.pop_front();
    }
  }

  if (active_source) {
    if (result && metrics_override) {
      // TODO(xiaochengh): Try not to create a temporary
      // SimpleFontData.
      result = result->MetricsOverriddenFontData(*metrics_override);
    }
    // The active source may already be loading or loaded. Adjust our
    // FontFace status accordingly.
    if (LoadStatus() == FontFace::kUnloaded &&
        (active_source->IsLoading() || active_source->IsLoaded())) {
      SetLoadStatus(FontFace::kLoading);
    }
    if (LoadStatus() == FontFace::kLoading && active_source->IsLoaded()) {
      SetLoadStatus(FontFace::kLoaded);
    }
    return result;
  }

  // We ran out of source. Set the FontFace status to "error" and return.
  if (LoadStatus() == FontFace::kUnloaded) {
    SetLoadStatus(FontFace::kLoading);
  }
  if (LoadStatus() == FontFace::kLoading) {
    SetLoadStatus(FontFace::kError);
  }
  return nullptr;
}

bool CSSFontFace::MaybeLoadFont(const FontDescription& font_description,
                                const String& text) {
  // This is a fast path of loading web font in style phase. For speed, this
  // only checks if the first character of the text is included in the font's
  // unicode range. If this font is needed by subsequent characters, load is
  // kicked off in layout phase.
  UChar32 character = text.CodePointAtOrZero(0);
  if (ranges_->Contains(character)) {
    if (LoadStatus() == FontFace::kUnloaded) {
      Load(font_description);
    }
    return true;
  }
  return false;
}

bool CSSFontFace::MaybeLoadFont(const FontDescription& font_description,
                                const FontDataForRangeSet& range_set) {
  if (ranges_ == range_set.Ranges()) {
    if (LoadStatus() == FontFace::kUnloaded) {
      Load(font_description);
    }
    return true;
  }
  return false;
}

void CSSFontFace::Load() {
  FontDescription font_description;
  font_description.SetFamily(FontFamily(font_face_->familyNameUnquoted(),
                                        FontFamily::Type::kFamilyName));
  Load(font_description);
}

void CSSFontFace::Load(const FontDescription& font_description) {
  if (LoadStatus() == FontFace::kUnloaded) {
    SetLoadStatus(FontFace::kLoading);
  }
  DCHECK_EQ(LoadStatus(), FontFace::kLoading);

  while (!sources_.empty()) {
    CSSFontFaceSource* source = sources_.front();
    if (source->IsValid()) {
      if (source->IsLocalNonBlocking()) {
        if (source->IsLocalFontAvailable(font_description)) {
          SetLoadStatus(FontFace::kLoaded);
          return;
        }
      } else {
        if (!source->IsLoaded()) {
          source->BeginLoadIfNeeded();
        } else {
          SetLoadStatus(FontFace::kLoaded);
        }
        return;
      }
    }
    CheckSourcesNotIterating();
    sources_.pop_front();
  }
  SetLoadStatus(FontFace::kError);
}

void CSSFontFace::SetLoadStatus(FontFace::LoadStatusType new_status) {
  DCHECK(font_face_);
  if (LoadStatus() == new_status) {
    return;
  }
  if (new_status == FontFace::kError) {
    font_face_->SetError();
  } else {
    font_face_->SetLoadStatus(new_status);
  }

  if (!font_face_->GetExecutionContext()) {
    return;
  }

  if (new_status == FontFace::kLoaded && FrontSource() &&
      FrontSource()->IsLocalFont()) {
    if (Document* document = font_face_->GetDocument()) {
      if (ResourceFetcher* fetcher = document->Fetcher()) {
        fetcher->DidLoadResourceFromFontCache(
            FrontSource()->GetLocalFontName());
      }
    }
  }

  if (segmented_font_faces_.empty()) {
    return;
  }

  if (auto* window =
          DynamicTo<LocalDOMWindow>(font_face_->GetExecutionContext())) {
    if (new_status == FontFace::kLoading) {
      FontFaceSetDocument::From(*window->document())
          ->BeginFontLoading(font_face_);
    }
  } else if (auto* scope = DynamicTo<WorkerGlobalScope>(
                 font_face_->GetExecutionContext())) {
    if (new_status == FontFace::kLoading) {
      FontFaceSetWorker::From(*scope)->BeginFontLoading(font_face_);
    }
  }
}

bool CSSFontFace::UpdatePeriod() {
  if (LoadStatus() == FontFace::kLoaded) {
    return false;
  }
  bool changed = false;
  SourcesIterationScope iteration_scope(this);
  for (CSSFontFaceSource* source : sources_) {
    if (source->UpdatePeriod()) {
      changed = true;
    }
  }
  return changed;
}

void CSSFontFace::Trace(Visitor* visitor) const {
  visitor->Trace(segmented_font_faces_);
  visitor->Trace(sources_);
  visitor->Trace(ranges_);
  visitor->Trace(font_face_);
}

}  // namespace blink
