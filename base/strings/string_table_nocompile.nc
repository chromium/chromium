// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// This is a "No Compile Test" suite.
// http://dev.chromium.org/developers/testing/no-compile-tests

#include "base/strings/string_table.h"

#include <string_view>

namespace base {
namespace {

// First offset must be 0.
auto kNonZeroStart = StringTable<char, 3, 1>("abc", {1, 3});  // expected-error {{call to consteval function 'base::StringTable<char, 3, 1>::StringTable' is not a constant expression}}

// Last sentinel offset must equal the pool character count.
auto kMismatchedSentinel = StringTable<char, 3, 1>("abc", {0, 2});  // expected-error {{call to consteval function 'base::StringTable<char, 3, 1>::StringTable' is not a constant expression}}

// Offsets must be monotonically non-decreasing.
auto kNonMonotonic = StringTable<char, 3, 3>("abc", {0, 3, 2, 3});  // expected-error {{call to consteval function 'base::StringTable<char, 3, 3>::StringTable' is not a constant expression}}

// Negative offsets fail to narrow to `size_t`.
auto kNegativeOffset = StringTable<char, 3, 1>(  // expected-error {{call to consteval function 'base::StringTable<char, 3, 1>::StringTable' is not a constant expression}}
    "abc", {-1, 3});  // expected-error {{cannot be narrowed to type 'size_t'}}

// Literal constructor requires a trailing NUL terminator at `pool[kCharCount]`.
constexpr char kMissingNul[4] = {'a', 'b', 'c', 'd'};
auto kNoNul = StringTable<char, 3, 1>(kMissingNul, {0, 3});  // expected-error {{call to consteval function 'base::StringTable<char, 3, 1>::StringTable' is not a constant expression}}

// Explicit `kIsSorted = true` requires entries to be sorted.
auto kUnsortedLiteral = StringTable<char, 6, 2, true>("baaaaa", {0, 3, 6});  // expected-error {{call to consteval function 'base::StringTable<char, 6, 2, true>::StringTable' is not a constant expression}}

// `IndexOf()` is only available when `kIsSorted` is true.
constexpr std::string_view kRawUnsorted[] = {"zoo", "ant"};
constexpr auto kUnsortedTable = MakeStringTable<kRawUnsorted>();
auto kUnsortedLookup = kUnsortedTable.IndexOf("ant");  // expected-error {{invalid reference to function 'IndexOf': constraints not satisfied}}

// `MakeStringTable` requires a range of `std::basic_string_view<CharT>`.
static constexpr int kInts[] = {1, 2};
auto kNonStringRange = MakeStringTable<kInts>();  // expected-error {{no matching function for call to 'MakeStringTable'}}

// Views must not outlive a temporary StringTable.
std::string_view DanglingView() {
  return StringTable<char, 3, 1>("abc", {0, 3})[0];  // expected-error {{returning address of local temporary object}}
}

}  // namespace
}  // namespace base
