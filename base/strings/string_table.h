// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_STRINGS_STRING_TABLE_H_
#define BASE_STRINGS_STRING_TABLE_H_

#include <stddef.h>

#include <algorithm>
#include <array>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <string_view>
#include <type_traits>

#include "base/check.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/memory/index_pointer.h"
#include "base/memory/stack_allocated.h"

// `base::StringTable` stores a compile-time table of strings packed
// contiguously in `.rodata` without storing pointers (avoiding `.data.rel.ro`
// relocations). Entries are indexed by an array of integer offsets (with a
// trailing sentinel offset).
//
// Usage:
//
// 1. C++ tables via `MakeStringTable()`:
//
//    namespace {
//    constexpr std::string_view kRawNames[] = {"Alice", "Bob", "Eve"};
//    constexpr auto kNames = base::MakeStringTable<kRawNames>();
//    }  // namespace
//
//    IMPORTANT: The raw input array (`kRawNames`) must not have external
//    linkage (use a namespace-scope `constexpr` array or a `static constexpr`
//    local in a non-`inline` function; avoid `inline`, `extern`, and
//    `static constexpr` class members) and must only be referenced during
//    `consteval`; otherwise the compiler must still emit the raw
//    `std::string_view[]` array into `.data.rel.ro`.
//
// 2. For use with codegen (direct construction):
//
//    constexpr base::StringTable<char, 11, 3, /*kIsSorted=*/true>
//        kNames("AliceBobEve", {0, 5, 8, 11});
//
// Lookup:
//
// `IndexOf()` performs binary search and is only available when `kIsSorted` is
// true (auto-detected by `MakeStringTable()`). For unsorted tables, use
// `std::ranges::find()`.
//
// See also `base::subtle::StringSlice` for individually addressed strings
// across a shared buffer, and `base::subtle::IndexPointer` for indexing into
// static arrays.

namespace base {

namespace strings_internal {

template <typename T>
struct StringTableCharType;

template <typename CharT>
struct StringTableCharType<std::basic_string_view<CharT>> {
  using Type = CharT;
};

// Extracts the character type `CharT` from the `std::basic_string_view<CharT>`
// returned by invoking `Proj` on an element of `kStrings`.
template <const auto& kStrings, auto Proj>
using StringTableCharT =
    typename StringTableCharType<std::remove_cvref_t<std::invoke_result_t<
        const decltype(Proj)&,
        std::ranges::range_reference_t<decltype(kStrings)>>>>::Type;

// Constrains `MakeStringTable()` to ranges whose elements (after applying
// `Proj`) produce a `std::basic_string_view<CharT>`.
template <const auto& kStrings, auto Proj>
concept StringTableRange =
    requires { typename StringTableCharT<kStrings, Proj>; };

// Shared binary-search helper for `StringTable::IndexOf()`, defined outside
// `StringTable` and parameterized only on `<CharT, OffsetType>` so tables of
// different sizes share one instantiation.
template <typename CharT, typename OffsetType>
constexpr std::optional<size_t> FindInStringTable(
    base::span<const OffsetType> offsets,
    std::basic_string_view<CharT> chars,
    std::basic_string_view<CharT> needle) {
  auto entry = [&](size_t index) {
    size_t start = offsets[index];
    size_t end = offsets[index + 1];
    return chars.substr(start, end - start);
  };
  // `offsets` always includes the trailing sentinel (`offsets.size() >= 1`).
  size_t string_count = offsets.size() - 1;
  // Manual binary search instead of `std::ranges::lower_bound` over
  // `std::views::zip` of `offsets` spans, which adds ~600 B of `.text` from
  // duplicated span iterator bounds checks.
  size_t lo = 0;
  size_t hi = string_count;
  while (lo < hi) {
    size_t mid = lo + (hi - lo) / 2;
    if (entry(mid) < needle) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  if (lo < string_count && entry(lo) == needle) {
    return lo;
  }
  return std::nullopt;
}

}  // namespace strings_internal

template <const auto& kStrings, auto Proj = std::identity{}>
  requires strings_internal::StringTableRange<kStrings, Proj>
consteval auto MakeStringTable();

// See top-of-file comment for overview and usage notes.
template <typename CharT,
          size_t kCharCount,
          size_t kStringCount,
          bool kIsSorted = false>
class StringTable {
 public:
  using OffsetType =
      typename memory_internal::IndexTypeForSize<kCharCount>::Type;
  using value_type = std::basic_string_view<CharT>;
  using size_type = size_t;
  using difference_type = ptrdiff_t;

  class Iterator {
    STACK_ALLOCATED();

   public:
    // `iterator_concept` is forward, while `iterator_category` is
    // `std::input_iterator_tag` because `operator*()` returns `value_type` by
    // value rather than a reference.
    using iterator_concept = std::forward_iterator_tag;
    using iterator_category = std::input_iterator_tag;
    using value_type = std::basic_string_view<CharT>;
    using difference_type = ptrdiff_t;

    constexpr Iterator() = default;

    constexpr value_type operator*() const {
      CHECK(table_);
      return (*table_)[index_];
    }

    constexpr Iterator& operator++() {
      CHECK(table_ && index_ < kStringCount);
      ++index_;
      return *this;
    }

    constexpr Iterator operator++(int) {
      Iterator copy = *this;
      ++(*this);
      return copy;
    }

    friend constexpr bool operator==(const Iterator& lhs, const Iterator& rhs) {
      CHECK(lhs.table_ == rhs.table_);
      return lhs.index_ == rhs.index_;
    }

   private:
    friend class StringTable;

    constexpr Iterator(const StringTable* table, size_t index)
        : table_(table), index_(index) {}

    const StringTable* table_ = nullptr;
    size_t index_ = 0;
  };

  using iterator = Iterator;
  using const_iterator = Iterator;

  consteval StringTable(const CharT (&pool)[kCharCount + 1],
                        const size_t (&offsets)[kStringCount + 1]) {
    base::span<const size_t, kStringCount + 1> offsets_span(offsets);
    CHECK(offsets_span.front() == 0);
    CHECK(offsets_span.back() == kCharCount);
    // Offsets must be non-decreasing so `offsets_[i + 1] - offsets_[i]` never
    // underflows.
    CHECK(std::ranges::is_sorted(offsets_span));
    for (size_t i = 0; i <= kStringCount; ++i) {
      offsets_[i] = static_cast<OffsetType>(offsets_span[i]);
    }
    base::span<const CharT, kCharCount + 1> pool_span(pool);
    // `pool` has length `kCharCount + 1` to accept a string literal directly;
    // require a trailing NUL so a non-NUL-terminated array does not have its
    // last character silently dropped when copying into `chars_`.
    CHECK(pool_span[kCharCount] == CharT{0});
    std::copy_n(pool_span.data(), kCharCount, chars_.begin());
    if constexpr (kIsSorted) {
      CHECK(std::ranges::is_sorted(*this));
    }
  }

  static constexpr size_t size() { return kStringCount; }
  static constexpr bool empty() { return kStringCount == 0; }

  constexpr std::basic_string_view<CharT> operator[](size_t index) const
      LIFETIME_BOUND {
    CHECK(index < kStringCount);
    size_t start = offsets_[index];
    size_t end = offsets_[index + 1];
    return std::basic_string_view<CharT>(chars_).substr(start, end - start);
  }

  // Returns the index of the first entry equal to `needle` via binary search,
  // or `std::nullopt` if not present. Only available when `kIsSorted` is true;
  // use `std::ranges::find()` for unsorted tables.
  constexpr std::optional<size_t> IndexOf(
      std::basic_string_view<CharT> needle) const
    requires(kIsSorted)
  {
    return strings_internal::FindInStringTable<CharT, OffsetType>(
        offsets_, std::basic_string_view<CharT>(chars_), needle);
  }

  constexpr Iterator begin() const LIFETIME_BOUND { return Iterator(this, 0); }
  constexpr Iterator end() const LIFETIME_BOUND {
    return Iterator(this, kStringCount);
  }
  constexpr Iterator cbegin() const LIFETIME_BOUND { return begin(); }
  constexpr Iterator cend() const LIFETIME_BOUND { return end(); }

 private:
  template <const auto& kStrings, auto Proj>
    requires strings_internal::StringTableRange<kStrings, Proj>
  friend consteval auto MakeStringTable();

  consteval StringTable() = default;

  // Put `offsets_` before `chars_` to eliminate internal padding whenever
  // `alignof(OffsetType) >= alignof(CharT)`.
  std::array<OffsetType, kStringCount + 1> offsets_{};
  std::array<CharT, kCharCount> chars_{};
};

// Builds a `StringTable` from the elements of `kStrings`, projecting each
// element through `Proj` to `std::basic_string_view<CharT>`.
template <const auto& kStrings, auto Proj>
  requires strings_internal::StringTableRange<kStrings, Proj>
consteval auto MakeStringTable() {
  using CharT = strings_internal::StringTableCharT<kStrings, Proj>;
  struct Layout {
    size_t char_count = 0;
    size_t string_count = 0;
    bool is_sorted = true;
  };
  constexpr Layout kLayout = []() consteval {
    Layout layout;
    std::basic_string_view<CharT> prev;
    for (const auto& elem : kStrings) {
      std::basic_string_view<CharT> s = std::invoke(Proj, elem);
      if (layout.is_sorted) {
        if (layout.string_count > 0 && s < prev) {
          layout.is_sorted = false;
        }
        prev = s;
      }
      layout.char_count += s.size();
      ++layout.string_count;
    }
    return layout;
  }();

  using Table = StringTable<CharT, kLayout.char_count, kLayout.string_count,
                            kLayout.is_sorted>;
  using OffsetType = typename Table::OffsetType;

  Table table;
  auto out = table.chars_.begin();
  size_t string_index = 0;
  for (const auto& elem : kStrings) {
    std::basic_string_view<CharT> s = std::invoke(Proj, elem);
    table.offsets_[string_index++] =
        static_cast<OffsetType>(out - table.chars_.begin());
    out = std::copy_n(s.data(), s.size(), out);
  }
  table.offsets_[string_index] =
      static_cast<OffsetType>(out - table.chars_.begin());
  CHECK(out == table.chars_.end());
  CHECK(string_index == kLayout.string_count);
  return table;
}

}  // namespace base

#endif  // BASE_STRINGS_STRING_TABLE_H_
