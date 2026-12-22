// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/public/common/frame/frame_name_digest_mojom_traits.h"

#include <optional>
#include <utility>

#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/frame/frame_name_digest.h"
#include "third_party/blink/public/mojom/frame/frame_name_digest.mojom.h"
#include "third_party/blink/public/mojom/frame/frame_owner_properties.mojom.h"

namespace blink {
namespace {

FrameNameDigest MakeDigest(uint8_t seed) {
  FrameNameDigest digest;
  for (size_t i = 0; i < digest.size(); ++i) {
    digest[i] = static_cast<uint8_t>(seed + i);
  }
  return digest;
}

TEST(FrameNameDigestMojomTraitsTest, RoundTrip) {
  for (uint8_t seed : {0, 1, 0x80, 0xFF}) {
    FrameNameDigest original = MakeDigest(seed);
    FrameNameDigest copied = {};
    ASSERT_TRUE(mojo::test::SerializeAndDeserialize<mojom::FrameNameDigest>(
        original, copied));
    EXPECT_EQ(original, copied);
  }
}

TEST(FrameNameDigestMojomTraitsTest, AllZeroAndAllOnesRoundTrip) {
  FrameNameDigest zeros = {};
  FrameNameDigest ones;
  ones.fill(0xFF);
  for (const FrameNameDigest& original : {zeros, ones}) {
    FrameNameDigest copied = MakeDigest(7);
    ASSERT_TRUE(mojo::test::SerializeAndDeserialize<mojom::FrameNameDigest>(
        original, copied));
    EXPECT_EQ(original, copied);
  }
}

TEST(FrameNameDigestMojomTraitsTest, FrameOwnerPropertiesWithDigest) {
  mojom::FrameOwnerPropertiesPtr original = mojom::FrameOwnerProperties::New();
  original->name_digest = MakeDigest(3);

  mojom::FrameOwnerPropertiesPtr copied;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<mojom::FrameOwnerProperties>(
      original, copied));
  ASSERT_TRUE(copied);
  ASSERT_TRUE(copied->name_digest);
  EXPECT_EQ(MakeDigest(3), *copied->name_digest);
}

TEST(FrameNameDigestMojomTraitsTest, FrameOwnerPropertiesWithoutDigest) {
  mojom::FrameOwnerPropertiesPtr original = mojom::FrameOwnerProperties::New();
  ASSERT_FALSE(original->name_digest);

  // Start with a digest so that a null one must overwrite it.
  mojom::FrameOwnerPropertiesPtr copied = mojom::FrameOwnerProperties::New();
  copied->name_digest = MakeDigest(9);
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<mojom::FrameOwnerProperties>(
      original, copied));
  ASSERT_TRUE(copied);
  EXPECT_FALSE(copied->name_digest);
}

}  // namespace
}  // namespace blink
