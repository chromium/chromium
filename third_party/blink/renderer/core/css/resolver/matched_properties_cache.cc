/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 2004-2005 Allan Sandfeld Jensen (kde@carewolf.com)
 * Copyright (C) 2006, 2007 Nicholas Shanks (webkit@nickshanks.com)
 * Copyright (C) 2005, 2006, 2007, 2008, 2009, 2010, 2011, 2012, 2013 Apple Inc.
 * All rights reserved.
 * Copyright (C) 2007 Alexey Proskuryakov <ap@webkit.org>
 * Copyright (C) 2007, 2008 Eric Seidel <eric@webkit.org>
 * Copyright (C) 2008, 2009 Torch Mobile Inc. All rights reserved.
 * (http://www.torchmobile.com/)
 * Copyright (c) 2011, Code Aurora Forum. All rights reserved.
 * Copyright (C) Research In Motion Limited 2011. All rights reserved.
 * Copyright (C) 2013 Google Inc. All rights reserved.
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

#include "third_party/blink/renderer/core/css/resolver/matched_properties_cache.h"

#include <algorithm>
#include <array>
#include <ranges>
#include <utility>

#include "base/check_deref.h"
#include "base/metrics/histogram_functions.h"
#include "base/rand_util.h"
#include "third_party/blink/renderer/core/css/css_private_bindings.h"
#include "third_party/blink/renderer/core/css/css_property_value_set.h"
#include "third_party/blink/renderer/core/css/properties/css_property_ref.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver_state.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/heap/thread_state_scopes.h"
#include "third_party/blink/renderer/platform/heap/visitor.h"
#include "third_party/blink/renderer/platform/wtf/hash_functions_memory.h"

namespace blink {

namespace {

// Subsampling rate for recording MPC collision metrics (1%).
constexpr double kCollisionSamplingRate = 0.01;

}  // namespace

static uint32_t ComputeMatchedPropertiesHash(const MatchResult& result,
                                             uint32_t additional_hash) {
  DCHECK(result.IsCacheable());
  const MatchedPropertiesHashVector& hashes = result.GetMatchedPropertiesHash();
  DCHECK(!std::any_of(hashes.begin(), hashes.end(),
                      [](const MatchedPropertiesHash& hash) {
                        return hash.hash ==
                               HashTraits<unsigned>::DeletedValue();
                      }))
      << "This should have been checked in AddMatchedProperties()";
  uint32_t hash = HashMemory32(base::as_byte_span(hashes));
  return EnsureValidHash(HashInts(hash, additional_hash));
}

CachedMatchedProperties::CachedMatchedProperties(
    const ComputedStyle* style,
    const ComputedStyle* parent_style,
    const ComputedStyle* layout_parent_style,
    const ComputedStyle* originating_element_style,
    const MatchedPropertiesVector& properties,
    StyleAdjuster::ElementTypeForCache element_type,
    unsigned clock)
    : matched_properties(
          properties,
          [](const MatchedProperties& property) {
            return Key{property.properties, property.mixin_parameter_bindings,
                       property.css_private_bindings, property.data_};
          }),
      entries({Entry{style, parent_style, layout_parent_style,
                     originating_element_style, element_type, clock}}) {}

void CachedMatchedProperties::Clear() {
  matched_properties.clear();
  entries.clear();
}

MatchedPropertiesCache::MatchedPropertiesCache() = default;

MatchedPropertiesCache::Key::Key(const MatchResult& result,
                                 AdditionalHash additional_hash)
    : result_(result),
      hash_(result.IsCacheable()
                ? ComputeMatchedPropertiesHash(result, additional_hash.hash)
                : HashTraits<unsigned>::EmptyValue()) {}

MatchedPropertiesCache::Key::Key(const MatchResult& result, unsigned hash)
    : result_(result), hash_(hash) {}

MatchedPropertiesCache::FindResult MatchedPropertiesCache::Find(
    const Key& key,
    StyleAdjuster::ElementTypeForCache element_type,
    PseudoId style_type,
    const StyleResolverState& style_resolver_state) {
  // GC must not happen while we're holding iterators into the cache,
  // since our custom weakness callback can rewrite the data we're
  // looking at.
  ThreadState::GCForbiddenScope gc_forbidden(ThreadState::Current());

  Cache::iterator it = cache_.find(key.hash_);
  if (it == cache_.end()) {
    return {};
  }
  CachedMatchedProperties* cache_item = it->value.Get();
  if (!cache_item->CorrespondsTo(key.result_.GetMatchedProperties())) {
    // A hash collision (rare), or the key is not usable anymore.
    // Take out the existing entry entirely and start anew.
    // (We could possibly have reused its memory, but for simplicity,
    // we just treat it as a miss.)
    if (it->value) {
      cache_entries_ -= it->value->entries.size();
    }
    cache_.erase(it);
    return {};
  }

  // Scanning backwards to find the most recent entries first
  // seems to give faster hits than going from the front,
  // so we do that.
  for (auto it2 = cache_item->entries.rbegin();
       it2 != cache_item->entries.rend(); ++it2) {
    CachedMatchedProperties::Entry& entry = *it2;

    // If the stored style hasn't been through the StyleAdjuster, it can be used
    // for any element type. Otherwise, the types need to match.
    if (entry.HasRunStyleAdjuster() && element_type != entry.element_type) {
      continue;
    }

    // Highlight pseudo resolutions store a non-null
    // originating_element_computed_style; non-highlight resolutions store
    // nullptr. If the two resolve to the same hash (e.g., both have an empty
    // matched-properties list), they must not share cache entries, because
    // the highlight branch below dereferences
    // originating_element_computed_style unconditionally.  Allowing mixed
    // entries would not only crash but also produce the wrong computed
    // result.
    if (style_resolver_state.IsForHighlight() !=
        (entry.originating_element_computed_style != nullptr)) {
      continue;
    }

    if (style_resolver_state.IsForHighlight()) {
      // For highlight pseudos, inherited _and_ non-inherited data
      // comes from the parent, so both need to match.
      //
      // However, some properties come from the originating element,
      // which is not the same as the parent element, so we need
      // a special test for them.
      //
      // DarkColorScheme() is marked as custom_compare, and InsideLink()
      // is a special case (see comments in computed_style_extra_fields.json5),
      // so we need to add those comparisons manually.
      const ComputedStyle& originating_style =
          *style_resolver_state.OriginatingElementStyle();
      if (!style_resolver_state.ParentStyle()
               ->NonHighlightOriginatingElementDataEqual(
                   *entry.parent_computed_style) ||
          !originating_style.HighlightOriginatingElementDataEqual(
              *entry.originating_element_computed_style) ||
          originating_style.DarkColorScheme() !=
              entry.originating_element_computed_style->DarkColorScheme() ||
          originating_style.InsideLink() !=
              entry.originating_element_computed_style->InsideLink()) {
        continue;
      }
    } else {
      if (style_resolver_state.ParentStyle() != entry.parent_computed_style &&
          !style_resolver_state.ParentStyle()
               ->InheritedEqualIncludingInheritedVariables(
                   *entry.parent_computed_style)) {
        if (base::ShouldRecordSubsampledMetric(kCollisionSamplingRate)) {
          base::UmaHistogramSparse(
              "Blink.Style.MatchedPropertiesCache.InheritedCollisionReason",
              static_cast<int>(style_resolver_state.ParentStyle()
                                   ->FirstDifferingInheritedProperty(
                                       *entry.parent_computed_style)));
        }
        continue;
      }
      if (entry.HasRunStyleAdjuster() &&
          (style_type != entry.computed_style->StyleType() ||
           !StyleAdjuster::IsCacheCompatible(
               *style_resolver_state.ParentStyle(),
               *style_resolver_state.LayoutParentStyle(),
               *entry.parent_computed_style, *entry.layout_parent_style))) {
        continue;
      }

      // If explicit inheritance is used, even normally non-inherited properties
      // from the parent would influence the child's style. We don't track which
      // properties are set to “inherit”, but we can still use the MPC entry
      // if _all_ non-inherited properties from the two parents are the same
      // (for instance because they are the very same parent).
      if (entry.computed_style->HasExplicitInheritance() &&
          style_resolver_state.ParentStyle() != entry.parent_computed_style &&
          !style_resolver_state.ParentStyle()->NonInheritedEqual(
              *entry.parent_computed_style)) {
        if (base::ShouldRecordSubsampledMetric(kCollisionSamplingRate)) {
          base::UmaHistogramSparse(
              "Blink.Style.MatchedPropertiesCache.NonInheritedCollisionReason",
              static_cast<int>(style_resolver_state.ParentStyle()
                                   ->FirstDifferingNonInheritedProperty(
                                       *entry.parent_computed_style)));
        }
        continue;
      }
    }

    if (IsAtShadowBoundary(&style_resolver_state.GetElement()) &&
        entry.parent_computed_style->UserModify() !=
            ComputedStyleInitialValues::InitialUserModify()) {
      // An element at a shadow boundary will reset UserModify() back to its
      // initial value for inheritance. If the cached item was computed for an
      // element not at a shadow boundary, the cached computed style will not
      // have that reset, and we cannot use it as a cache hit unless the parent
      // UserModify() is the initial value.
      continue;
    }
    if (entry.HasRunStyleAdjuster() &&
        entry.computed_style->UserModify() !=
            ComputedStyleInitialValues::InitialUserModify() &&
        style_resolver_state.GetElement().IsInUserAgentShadowRoot()) {
      // Elements in a user-agent shadow root force UserModify() to kReadOnly
      // outside a text control's inner editor in StyleAdjuster. Do not reuse a
      // style-adjusted cache entry with non-initial UserModify() for a UA
      // shadow element.
      continue;
    }
    if (entry.parent_computed_style->IsEnsuredInDisplayNone() &&
        !style_resolver_state.ParentStyle()->IsEnsuredInDisplayNone()) {
      // If we cached a ComputedStyle in a display:none subtree, we would not
      // have triggered fetches for external resources and have
      // StylePendingImages in the ComputedStyle. Instead of having to inspect
      // the cached ComputedStyle for such resources, don't use a cached
      // ComputedStyle when it was cached in display:none but is now rendered.
      continue;
    }
    entry.last_used = clock_++;

    // Since we have a cache hit, refresh it using the most recent property
    // sets (in case they have differing pointers but same content); the key
    // is weak, and using more recently seen sets make it less likely that
    // they will go away and GC the entry.
    //
    // Ideally, we would not be using weak pointers in the MPC at all,
    // but CSSValues keep StyleImages alive (see
    // StyleImageCacheTest.WeakReferenceGC), so if we used regular pointers,
    // we'd need to find some other way of making sure these images do not
    // live forever in the cache.
    cache_item->RefreshKey(key.result_.GetMatchedProperties());

    return {entry.computed_style, entry.HasRunStyleAdjuster()};
  }
  return {};
}

bool CachedMatchedProperties::CorrespondsTo(
    const MatchedPropertiesVector& lookup_properties) const {
  if (lookup_properties.size() != matched_properties.size()) {
    return false;
  }

  for (const auto [lookup_it, cached_it] :
       std::views::zip(lookup_properties, matched_properties)) {
    CSSPropertyValueSet* cached_properties = cached_it.properties.Get();
    DCHECK(!lookup_it.properties->ModifiedSinceHashing())
        << "This should have been checked in AddMatchedProperties()";
    if (cached_properties->ModifiedSinceHashing()) {
      // These properties were mutated as some point after original
      // insertion, so it is not safe to use them in the MPC
      // (Equals() below would be comparing against the current state,
      // not the state it had when the ComputedStyle in the cache
      // was built). Note that this is very unlikely to actually
      // happen in practice, since even getting here would also require
      // a hash collision.
      return false;
    }
    if (!lookup_it.properties->Equals(*cached_properties)) {
      return false;
    }
    if (lookup_it.data_ != cached_it.data) {
      return false;
    }
    if (!base::ValuesEquivalent(lookup_it.mixin_parameter_bindings.Get(),
                                cached_it.mixin_parameter_bindings.Get())) {
      return false;
    }
    if (lookup_it.css_private_bindings != cached_it.css_private_bindings) {
      return false;
    }
  }
  return true;
}

void CachedMatchedProperties::RefreshKey(
    const MatchedPropertiesVector& lookup_properties) {
  DCHECK(CorrespondsTo(lookup_properties));
  for (auto [lookup_it, cached_it] :
       std::views::zip(lookup_properties, matched_properties)) {
    cached_it.properties = lookup_it.properties;
    cached_it.mixin_parameter_bindings = lookup_it.mixin_parameter_bindings;
    cached_it.css_private_bindings = lookup_it.css_private_bindings;
  }
}

void MatchedPropertiesCache::Add(
    const Key& key,
    StyleAdjuster::ElementTypeForCache element_type,
    const ComputedStyle* style,
    const ComputedStyle* parent_style,
    const ComputedStyle* layout_parent_style,
    const ComputedStyle* originating_element_style) {
  // See comment in `MatchedPropertiesCache::Find()`.
  ThreadState::GCForbiddenScope gc_forbidden(ThreadState::Current());

  Member<CachedMatchedProperties>& cache_item =
      cache_.insert(key.hash_, nullptr).stored_value->value;

  if (!cache_item) {
    cache_item = MakeGarbageCollected<CachedMatchedProperties>(
        style, parent_style, layout_parent_style, originating_element_style,
        key.result_.GetMatchedProperties(), element_type, clock_++);
  } else {
    cache_item->entries.emplace_back(style, parent_style, layout_parent_style,
                                     originating_element_style, element_type,
                                     clock_++);
  }
  ++cache_entries_;

  // Record the size of the bucket in which the item landed, subsampled to 1% of
  // writes.
  if (base::ShouldRecordSubsampledMetric(0.01)) {
    base::UmaHistogramCounts10000(
        "Blink.Style.MatchedPropertiesCache.BucketSize",
        static_cast<int>(cache_item->entries.size()));
  }
}

void MatchedPropertiesCache::Clear() {
  // See comment in `MatchedPropertiesCache::Find()`.
  //
  // The scope may not be strictly needed here, but it's added defensively
  // everywhere we access the cache.
  ThreadState::GCForbiddenScope gc_forbidden(ThreadState::Current());
  // MatchedPropertiesCache must be cleared promptly because some
  // destructors in the properties (e.g., ~FontFallbackList) expect that
  // the destructors are called promptly without relying on a GC timing.
  for (auto& cache_entry : cache_) {
    if (cache_entry.value) {
      cache_entry.value->Clear();
    }
  }
  cache_.clear();
  cache_entries_ = 0;
}

void MatchedPropertiesCache::ClearViewportDependent() {
  // See comment in `MatchedPropertiesCache::Find()`.
  //
  // The scope may not be strictly needed here, but it's added defensively
  // everywhere we access the cache.
  ThreadState::GCForbiddenScope gc_forbidden(ThreadState::Current());
  EraseEntriesIf([](const CachedMatchedProperties::Entry& entry) {
    return entry.computed_style->HasViewportUnits();
  });
}

bool MatchedPropertiesCache::IsStyleCacheable(
    const ComputedStyleBuilder& builder) {
  // Properties with attr() values depend on the attribute value of the
  // originating element, thus we cannot cache based on the matched properties
  // because the value of content is retrieved from the attribute at apply time.
  if (builder.HasAttrFunction()) {
    return false;
  }
  if (builder.Zoom() != ComputedStyleInitialValues::InitialZoom()) {
    return false;
  }
  if (builder.HasContainerRelativeValue()) {
    return false;
  }
  if (builder.HasAnchorFunctions()) {
    // The result of anchor() and anchor-size() functions can depend on
    // the 'anchor' attribute on the element.
    return false;
  }
  if (builder.HasSiblingFunctions()) {
    // The result of sibling-index() and sibling-count() depends on the
    // element's position in the DOM.
    return false;
  }
  // Functional media queries cause the style to depend directly on the current
  // MediaValues, without going through RuleSet invalidation. These values are
  // not captured by the MatchResult. Similarly, evaluation of if() functions
  // may be affected by navigation queries.
  if (builder.AffectedByFunctionalMedia() ||
      builder.AffectedByFunctionalNavigation()) {
    return false;
  }
  if (builder.HasElementDependentRandomFunctions()) {
    // The result of random() depends on the element's position in the DOM.
    return false;
  }
  return true;
}

bool MatchedPropertiesCache::IsCacheable(const StyleResolverState& state) {
  const ComputedStyle& parent_style = *state.ParentStyle();

  if (!IsStyleCacheable(state.StyleBuilder())) {
    return false;
  }

  // Matched properties can be equal for style resolves from elements in
  // different TreeScopes if StyleSheetContents is shared between stylesheets in
  // different trees. In those cases ScopedCSSNames need to be constructed with
  // the correct TreeScope and cannot be cached.
  //
  // We used to include TreeScope pointer hashes in the MPC key, but that
  // didn't allow for MPC cache hits across instances of the same web component.
  // That also caused an ever-growing cache because the TreeScopes were not
  // handled in CleanMatchedPropertiesCache().
  // See: https://crbug.com/1473836
  if (state.HasTreeScopedReference()) {
    return false;
  }

  // Do not cache computed styles for shadow root children or slotted elements
  // which have a different UserModify value than their flat-tree parent.
  //
  // UserModify is modified to not inherit from the shadow host for shadow root
  // children, and is inherited from the shadow host (rather than the <slot>
  // flat-tree parent) for slotted elements. That means that if we get a
  // MatchedPropertiesCache match for a style stored for such an element
  // against another element, we would end up with an incorrect match.
  if ((IsAtShadowBoundary(&state.GetElement()) ||
       (!state.GetElement().IsPseudoElement() &&
        state.GetElement().AssignedSlot())) &&
      state.StyleBuilder().UserModify() != parent_style.UserModify()) {
    return false;
  }

  if (state.HadUAShadowUserModifyClamped()) {
    return false;
  }

  if (!state.GetElement().GetCascadeFilter().IsEmpty()) {
    // The result of applying properties with the same matching declarations can
    // be different if the cascade filter is different.
    return false;
  }

  return true;
}

void MatchedPropertiesCache::Trace(Visitor* visitor) const {
  visitor->Trace(cache_);
  visitor->RegisterWeakCallbackMethod<
      MatchedPropertiesCache,
      &MatchedPropertiesCache::CleanMatchedPropertiesCache>(this);
}

static inline bool ShouldRemoveMPCEntry(CachedMatchedProperties& value,
                                        const LivenessBroker& info) {
  for (const auto& [properties, mixin_parameter_bindings, css_private_bindings,
                    metadata] : value.matched_properties) {
    if (!info.IsHeapObjectAlive(properties) ||
        !info.IsHeapObjectAlive(mixin_parameter_bindings) ||
        !info.IsHeapObjectAlive(css_private_bindings) ||
        properties->ModifiedSinceHashing()) {
      return true;
    }
  }
  return false;
}

// Erase all MPC entries where the given predicate returns true,
// and updates the counter. Removes all keys that have no entries left.
template <class Predicate>
void MatchedPropertiesCache::EraseEntriesIf(Predicate&& pred) {
  cache_.erase_if([inner_pred{std::forward<Predicate>(pred)},
                   this](const auto& entry_pair) {
    // Values start out as `nullptr` in `MatchedPropertiesCache::Add()`,
    // but we should never observe those due to `GCForbiddenScope`.
    HeapVector<CachedMatchedProperties::Entry, 4>& entries =
        CHECK_DEREF(entry_pair.value).entries;
    auto new_end = std::remove_if(entries.begin(), entries.end(), inner_pred);
    cache_entries_ -= entries.end() - new_end;
    if (new_end == entries.begin()) {
      return true;
    } else {
      entries.erase(new_end, entries.end());
      return false;
    }
  });
}

void MatchedPropertiesCache::CleanMatchedPropertiesCache(
    const LivenessBroker& info) {
  constexpr unsigned kCacheLimit = 500;
  constexpr unsigned kPruneCacheTarget = 300;

  if (cache_entries_ <= kCacheLimit) {
    // Fast path with no LRU pruning.
    cache_.erase_if([&info, this](const auto& entry_pair) {
      CachedMatchedProperties& value = CHECK_DEREF(entry_pair.value);
      if (ShouldRemoveMPCEntry(value, info)) {
        cache_entries_ -= value.entries.size();
        return true;
      }
      return false;
    });
    // Allocation of Oilpan memory is forbidden during executing weak callbacks,
    // so the data structure will not be rehashed here (ShouldShrink() internal
    // to the map returns false during such callbacks). The next
    // insertion/deletion from regular code will take care of shrinking
    // accordingly.
    return;
  }

  // Our MPC is larger than the cap; since GC happens when we are under
  // memory pressure and we are iterating over the entire map already,
  // this is a good time to enforce the cap and remove the entries that
  // are least recently used. In order not to have to do work for every
  // call, we don't prune down to the cap (500 entries), but a little
  // further (300 entries).

  Vector<unsigned> live_entries;
  live_entries.ReserveInitialCapacity(cache_entries_);
  cache_.erase_if([&info, &live_entries, this](const auto& entry_pair) {
    CachedMatchedProperties& value = CHECK_DEREF(entry_pair.value);
    if (ShouldRemoveMPCEntry(value, info)) {
      cache_entries_ -= value.entries.size();
      return true;
    } else {
      for (const auto& entry : value.entries) {
        live_entries.emplace_back(entry.last_used);
      }
      return false;
    }
  });

  DCHECK_EQ(live_entries.size(), cache_entries_);

  // If removals didn't take us back under the pruning limit,
  // remove everything older than the 300th newest LRU entry.
  if (live_entries.size() > kPruneCacheTarget) {
    unsigned cutoff_idx = live_entries.size() - kPruneCacheTarget - 1;
    // SAFETY: We just bounds-checked it above.
    std::nth_element(live_entries.begin(),
                     UNSAFE_BUFFERS(live_entries.begin() + cutoff_idx),
                     live_entries.end());
    unsigned min_last_used = live_entries[cutoff_idx];

    EraseEntriesIf(
        [min_last_used](const CachedMatchedProperties::Entry& entry) {
          return entry.last_used <= min_last_used;
        });
  }
}

std::ostream& operator<<(std::ostream& stream,
                         MatchedPropertiesCache::Key& key) {
  stream << "Key{";
  for (const MatchedProperties& matched_properties :
       key.result_.GetMatchedProperties()) {
    stream << matched_properties.properties->AsText();
    stream << ",";
  }
  stream << "}";
  return stream;
}

}  // namespace blink
