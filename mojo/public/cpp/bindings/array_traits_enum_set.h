// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MOJO_PUBLIC_CPP_BINDINGS_ARRAY_TRAITS_ENUM_SET_H_
#define MOJO_PUBLIC_CPP_BINDINGS_ARRAY_TRAITS_ENUM_SET_H_

#include <cstddef>

#include "base/containers/enum_set.h"
#include "mojo/public/cpp/bindings/array_traits.h"

namespace mojo {

// This ArrayTraits specialization is used only for serialization.
template <typename E, E MinEnumValue, E MaxEnumValue>
struct ArrayTraits<base::EnumSet<E, MinEnumValue, MaxEnumValue>> {
  using Element = E;
  using ConstIterator =
      typename base::EnumSet<E, MinEnumValue, MaxEnumValue>::Iterator;

  static bool IsNull(
      const base::EnumSet<E, MinEnumValue, MaxEnumValue>& input) {
    // base::EnumSet<> is always converted to non-null mojom array.
    return false;
  }
  static size_t GetSize(
      const base::EnumSet<E, MinEnumValue, MaxEnumValue>& input) {
    return input.size();
  }
  static ConstIterator GetBegin(
      const base::EnumSet<E, MinEnumValue, MaxEnumValue>& input) {
    return input.begin();
  }
  static void AdvanceIterator(ConstIterator& iterator) { ++iterator; }
  static E GetValue(ConstIterator& iterator) { return *iterator; }
};

}  // namespace mojo

#endif  // MOJO_PUBLIC_CPP_BINDINGS_ARRAY_TRAITS_ENUM_SET_H_
