// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/public/common/indexeddb/indexed_db_default_mojom_traits.h"

#include <limits>
#include <utility>
#include <vector>

#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/indexeddb/indexeddb_key.h"
#include "third_party/blink/public/common/indexeddb/indexeddb_key_path.h"
#include "third_party/blink/public/mojom/indexeddb/indexeddb.mojom.h"

namespace blink {
namespace {

TEST(IndexedDB, SerializeAndDeserializeValidKeypath) {
  IndexedDBKeyPath test_objects[] = {
      IndexedDBKeyPath(), IndexedDBKeyPath(u"id"), IndexedDBKeyPath(u"key.id"),
      IndexedDBKeyPath(std::vector<std::u16string>{u"id", u"key.id"})};

  for (auto& original : test_objects) {
    IndexedDBKeyPath copied;
    EXPECT_TRUE(mojo::test::SerializeAndDeserialize<mojom::IDBKeyPath>(original,
                                                                       copied));
    EXPECT_EQ(original, copied);
  }
}

TEST(IndexedDB, CannotDeserializeInvalidKeypath) {
  IndexedDBKeyPath test_objects[] = {
      IndexedDBKeyPath(u"space "), IndexedDBKeyPath(u" space"),
      IndexedDBKeyPath(std::vector<std::u16string>{u"valid", u"with space"})};

  for (auto& original : test_objects) {
    IndexedDBKeyPath copied;
    EXPECT_FALSE(mojo::test::SerializeAndDeserialize<mojom::IDBKeyPath>(
        original, copied));
  }
}

TEST(IndexedDB, CannotDeserializeInvalidKey) {
  constexpr double nan = std::numeric_limits<double>::quiet_NaN();
  constexpr double infinity = std::numeric_limits<double>::infinity();
  std::vector<IndexedDBKey> array;
  array.emplace_back(nan, mojom::IDBKeyType::Number);
  mojom::IDBKeyPtr invalid_keys[] = {
      mojom::IDBKey::NewNumber(nan),
      mojom::IDBKey::NewDate(nan),
      mojom::IDBKey::NewDate(infinity),
      mojom::IDBKey::NewDate(-infinity),
      mojom::IDBKey::NewKeyArray(std::move(array)),
  };

  for (mojom::IDBKeyPtr& original : invalid_keys) {
    IndexedDBKey copied;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<mojom::IDBKey>(original, copied));
  }
}

TEST(IndexedDB, CanDeserializeValidSpecialNumbersAndNone) {
  constexpr double infinity = std::numeric_limits<double>::infinity();
  mojom::IDBKeyPtr valid_keys[] = {
      mojom::IDBKey::NewNumber(infinity),
      mojom::IDBKey::NewNumber(-infinity),
      mojom::IDBKey::NewOtherNone(false),
  };

  for (mojom::IDBKeyPtr& original : valid_keys) {
    IndexedDBKey copied;
    EXPECT_TRUE(
        mojo::test::SerializeAndDeserialize<mojom::IDBKey>(original, copied));
  }
}

}  // namespace
}  // namespace blink
