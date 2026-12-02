// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/fonts/font_global_context.h"

#include "base/feature_list.h"
#include "base/memory/ptr_util.h"
#include "base/memory_coordinator/memory_limit.h"
#include "base/memory_coordinator/traits.h"
#include "base/no_destructor.h"
#include "third_party/blink/renderer/platform/fonts/font_cache.h"
#include "third_party/blink/renderer/platform/fonts/font_unique_name_lookup.h"
#include "third_party/blink/renderer/platform/fonts/shaping/harfbuzz_face.h"
#include "third_party/blink/renderer/platform/fonts/unicode_range_set.h"
#include "third_party/blink/renderer/platform/wtf/thread_specific.h"

namespace blink {

// TODO(crbug.com/590420973): Remove after launch.
BASE_FEATURE(kFontCacheReleaseMemoryWithoutClientInvalidation,
             base::FEATURE_ENABLED_BY_DEFAULT);

ThreadSpecific<Persistent<FontGlobalContext>>&
GetThreadSpecificFontGlobalContextPool() {
  static base::NoDestructor<ThreadSpecific<Persistent<FontGlobalContext>>>
      thread_specific_pool;
  return *thread_specific_pool;
}

FontGlobalContext& FontGlobalContext::Get() {
  auto& thread_specific_pool = GetThreadSpecificFontGlobalContextPool();
  if (!*thread_specific_pool)
    *thread_specific_pool = MakeGarbageCollected<FontGlobalContext>(PassKey());
  return **thread_specific_pool;
}

namespace {

constexpr base::MemoryConsumerTraits kFontGlobalContextTraits(
    // Platform font metadata cache; footprint under 10MB.
    base::MemoryConsumerTraits::EstimatedMemoryUsage::kSmall,
    // Clearing the caches walks the containers and reads entries being freed.
    base::MemoryConsumerTraits::ReleaseMemoryDataAccess::kReads,
    // Data structures can be reconstructed from descriptions.
    base::MemoryConsumerTraits::InformationRetention::kLossless,
    // Synchronously clears maps inline.
    base::MemoryConsumerTraits::ExecutionType::kSynchronous,
    // No limit scaling implementation.
    base::MemoryConsumerTraits::SupportsMemoryLimit::kNo,
    // Low CPU overhead to recreate from system font handles.
    base::MemoryConsumerTraits::RecreateMemoryCost::kCheap,
    // TODO(crbug.com/441951621): Split into separate consumers for the Oilpan
    // font data cache (kV8Heap) and the native typeface cache (kNativeHeap).
    // Caches hold references to GC-managed objects.
    base::MemoryConsumerTraits::MemoryType::kV8Heap,
    // Performs a one-shot cache release under pressure.
    base::MemoryConsumerTraits::IsStateful::kNo);

}  // namespace

FontGlobalContext::FontGlobalContext(PassKey)
    : memory_consumer_registration_(
          "FontGlobalContext",
          kFontGlobalContextTraits,
          this,
          MemoryConsumerRegistration::CheckUnregister::kDisabled) {}

void FontGlobalContext::Dispose() {
  memory_consumer_registration_.Dispose();
}

FontGlobalContext::~FontGlobalContext() = default;

void FontGlobalContext::Trace(Visitor* visitor) const {
  visitor->Trace(font_cache_);
  visitor->Trace(harfbuzz_font_cache_);
  visitor->Trace(non_private_use_range_set_);
}

FontUniqueNameLookup* FontGlobalContext::GetFontUniqueNameLookup() {
  if (!Get().font_unique_name_lookup_) {
    Get().font_unique_name_lookup_ =
        FontUniqueNameLookup::GetPlatformUniqueNameLookup();
  }
  return Get().font_unique_name_lookup_.get();
}

const UnicodeRangeSet* FontGlobalContext::GetNonPrivateUseRangeSet() {
  if (!Get().non_private_use_range_set_) {
    HeapVector<UnicodeRange> ranges = {
        {0, uchar::kPrivateUseFirst - 1},
        {uchar::kPrivateUseLast + 1, uchar::kSupplementaryPrivateUseAFirst - 1},
        {uchar::kSupplementaryPrivateUseALast + 1,
         uchar::kSupplementaryPrivateUseBFirst - 1},
        {uchar::kSupplementaryPrivateUseBLast + 1, uchar::kMaxCodepoint},
    };
    Get().non_private_use_range_set_ =
        MakeGarbageCollected<UnicodeRangeSet>(std::move(ranges));
  }
  return Get().non_private_use_range_set_.Get();
}

// static
void FontGlobalContext::SetFontUniqueNameLookupForTesting(
    std::unique_ptr<FontUniqueNameLookup> font_unique_name_lookup) {
  Get().font_unique_name_lookup_ = std::move(font_unique_name_lookup);
}

void FontGlobalContext::Init() {
  DCHECK(IsMainThread());
  if (auto* name_lookup = FontGlobalContext::Get().GetFontUniqueNameLookup())
    name_lookup->Init();
  HarfBuzzFace::Init();
}

void FontGlobalContext::OnUpdateMemoryLimit() {}

void FontGlobalContext::OnReleaseMemory() {
  if (memory_limit() <= base::MemoryLimit::ModeratePressureThreshold()) {
    if (base::FeatureList::IsEnabled(
            kFontCacheReleaseMemoryWithoutClientInvalidation)) {
      font_cache_.ReleaseMemory();
    } else {
      font_cache_.Invalidate();
    }
  }
}

}  // namespace blink
