// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MOJO_PUBLIC_CPP_BINDINGS_TESTS_UNVERIFIED_UNITTEST_IMPORTED_MOJOM_TRAITS_H_
#define MOJO_PUBLIC_CPP_BINDINGS_TESTS_UNVERIFIED_UNITTEST_IMPORTED_MOJOM_TRAITS_H_

#include <stdint.h>

#include "mojo/public/cpp/bindings/struct_traits.h"
#include "mojo/public/cpp/bindings/tests/unverified_unittest_imported.test-mojom-shared.h"

namespace mojo {
namespace test::unverified {

struct ImportedForwardDeclared {
  int32_t value = 0;
};

}  // namespace test::unverified

template <>
struct StructTraits<
    test::unverified_imported::mojom::ImportedForwardDeclaredDataView,
    test::unverified::ImportedForwardDeclared> {
  static int32_t value(const test::unverified::ImportedForwardDeclared& in) {
    return in.value;
  }

  static bool Read(
      test::unverified_imported::mojom::ImportedForwardDeclaredDataView in,
      test::unverified::ImportedForwardDeclared* out) {
    out->value = in.value();
    return true;
  }
};

}  // namespace mojo

#endif  // MOJO_PUBLIC_CPP_BINDINGS_TESTS_UNVERIFIED_UNITTEST_IMPORTED_MOJOM_TRAITS_H_
