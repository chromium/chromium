// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MOJO_PUBLIC_CPP_BINDINGS_TESTS_UNVERIFIED_UNITTEST_MOJOM_TRAITS_H_
#define MOJO_PUBLIC_CPP_BINDINGS_TESTS_UNVERIFIED_UNITTEST_MOJOM_TRAITS_H_

#include <stdint.h>

#include "mojo/public/cpp/bindings/default_construct_tag.h"
#include "mojo/public/cpp/bindings/struct_traits.h"
#include "mojo/public/cpp/bindings/tests/unverified_unittest.test-mojom-shared.h"

namespace mojo {
namespace test::unverified {

struct CopyableItem {
  int32_t code = 0;
  int32_t tag = 0;
};

class MoveOnlyMappedItem {
 public:
  MoveOnlyMappedItem() = default;
  explicit MoveOnlyMappedItem(int32_t token) : token_(token) {}
  MoveOnlyMappedItem(const MoveOnlyMappedItem&) = delete;
  MoveOnlyMappedItem& operator=(const MoveOnlyMappedItem&) = delete;
  MoveOnlyMappedItem(MoveOnlyMappedItem&&) = default;
  MoveOnlyMappedItem& operator=(MoveOnlyMappedItem&&) = default;

  int32_t token() const { return token_; }

 private:
  int32_t token_ = 0;
};

class NonDefaultConstructibleItem {
 public:
  explicit NonDefaultConstructibleItem(int32_t id) : id_(id) {}
  explicit NonDefaultConstructibleItem(DefaultConstruct::Tag) {}

  int32_t id() const { return id_; }

 private:
  int32_t id_ = 0;
};

struct NonConstRefItem {
  int32_t value = 0;
};

}  // namespace test::unverified

template <>
struct StructTraits<test::unverified::mojom::CopyableItemDataView,
                    test::unverified::CopyableItem> {
  static int32_t code(const test::unverified::CopyableItem& in) {
    return in.code;
  }
  static int32_t tag(const test::unverified::CopyableItem& in) {
    return in.tag;
  }

  static bool Read(test::unverified::mojom::CopyableItemDataView in,
                   test::unverified::CopyableItem* out) {
    out->code = in.code();
    out->tag = in.tag();
    return true;
  }
};

template <>
struct StructTraits<test::unverified::mojom::MoveOnlyMappedItemDataView,
                    test::unverified::MoveOnlyMappedItem> {
  static int32_t token(const test::unverified::MoveOnlyMappedItem& in) {
    return in.token();
  }

  static bool Read(test::unverified::mojom::MoveOnlyMappedItemDataView in,
                   test::unverified::MoveOnlyMappedItem* out) {
    *out = test::unverified::MoveOnlyMappedItem(in.token());
    return true;
  }
};

template <>
struct StructTraits<
    test::unverified::mojom::NonDefaultConstructibleItemDataView,
    test::unverified::NonDefaultConstructibleItem> {
  static int32_t id(const test::unverified::NonDefaultConstructibleItem& in) {
    return in.id();
  }

  static bool Read(
      test::unverified::mojom::NonDefaultConstructibleItemDataView in,
      test::unverified::NonDefaultConstructibleItem* out) {
    *out = test::unverified::NonDefaultConstructibleItem(in.id());
    return true;
  }
};

template <>
struct StructTraits<test::unverified::mojom::NonConstRefItemDataView,
                    test::unverified::NonConstRefItem> {
  static int32_t value(const test::unverified::NonConstRefItem& in) {
    return in.value;
  }

  static bool Read(test::unverified::mojom::NonConstRefItemDataView in,
                   test::unverified::NonConstRefItem* out) {
    out->value = in.value();
    return true;
  }
};

}  // namespace mojo

#endif  // MOJO_PUBLIC_CPP_BINDINGS_TESTS_UNVERIFIED_UNITTEST_MOJOM_TRAITS_H_
