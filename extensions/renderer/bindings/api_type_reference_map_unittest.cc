// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/renderer/bindings/api_type_reference_map.h"

#include <memory>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/test/gtest_util.h"
#include "extensions/renderer/bindings/api_signature.h"
#include "extensions/renderer/bindings/argument_spec.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace extensions {

namespace {

std::unique_ptr<APISignature> MakeEmptySignature() {
  return std::make_unique<APISignature>(
      std::vector<std::unique_ptr<ArgumentSpec>>(), nullptr);
}

}  // namespace

TEST(APITypeReferenceMapTest, DuplicateAddSpecCrashes) {
  APITypeReferenceMap map(base::DoNothing());
  map.AddSpec("foo.Type",
              std::make_unique<ArgumentSpec>(ArgumentType::INTEGER));
  EXPECT_CHECK_DEATH(map.AddSpec(
      "foo.Type", std::make_unique<ArgumentSpec>(ArgumentType::STRING)));
}

TEST(APITypeReferenceMapTest, DuplicateAddAPIMethodSignatureCrashes) {
  APITypeReferenceMap map(base::DoNothing());
  map.AddAPIMethodSignature("foo.bar", MakeEmptySignature());
  EXPECT_CHECK_DEATH(
      map.AddAPIMethodSignature("foo.bar", MakeEmptySignature()));
}

TEST(APITypeReferenceMapTest, DuplicateAddTypeMethodSignatureCrashes) {
  APITypeReferenceMap map(base::DoNothing());
  map.AddTypeMethodSignature("foo.Type.bar", MakeEmptySignature());
  EXPECT_CHECK_DEATH(
      map.AddTypeMethodSignature("foo.Type.bar", MakeEmptySignature()));
}

TEST(APITypeReferenceMapTest, DuplicateAddCustomSignatureCrashes) {
  APITypeReferenceMap map(base::DoNothing());
  map.AddCustomSignature("foo.custom", MakeEmptySignature());
  EXPECT_CHECK_DEATH(
      map.AddCustomSignature("foo.custom", MakeEmptySignature()));
}

TEST(APITypeReferenceMapTest, DuplicateAddEventSignatureCrashes) {
  APITypeReferenceMap map(base::DoNothing());
  map.AddEventSignature("foo.onBar", MakeEmptySignature());
  EXPECT_CHECK_DEATH(map.AddEventSignature("foo.onBar", MakeEmptySignature()));
}

}  // namespace extensions
