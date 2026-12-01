// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/graphics/paint/paint_chunk.h"

#include <optional>

#include "base/unguessable_token.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_frame_security_origin.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/testing/fake_display_item_client.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"

namespace blink {

TEST(PaintChunkTest, MatchesSame) {
  auto properties = PropertyTreeState::Root();
  FakeDisplayItemClient& client =
      *MakeGarbageCollected<FakeDisplayItemClient>();
  client.Validate();
  DisplayItem::Id id(client.Id(), DisplayItem::kDrawingFirst);
  EXPECT_TRUE(PaintChunk(0, 1, client, id, properties)
                  .Matches(PaintChunk(0, 1, client, id, properties)));
}

TEST(PaintChunkTest, MatchesEqual) {
  auto properties = PropertyTreeState::Root();
  FakeDisplayItemClient& client =
      *MakeGarbageCollected<FakeDisplayItemClient>();
  client.Validate();
  DisplayItem::Id id(client.Id(), DisplayItem::kDrawingFirst);
  DisplayItem::Id id_equal = id;
  EXPECT_TRUE(PaintChunk(0, 1, client, id, properties)
                  .Matches(PaintChunk(0, 1, client, id_equal, properties)));
  EXPECT_TRUE(PaintChunk(0, 1, client, id_equal, properties)
                  .Matches(PaintChunk(0, 1, client, id, properties)));
}

TEST(PaintChunkTest, IdNotMatches) {
  auto properties = PropertyTreeState::Root();
  FakeDisplayItemClient& client1 =
      *MakeGarbageCollected<FakeDisplayItemClient>();
  client1.Validate();
  DisplayItem::Id id1(client1.Id(), DisplayItem::kDrawingFirst);

  FakeDisplayItemClient& client2 =
      *MakeGarbageCollected<FakeDisplayItemClient>();
  client2.Validate();
  DisplayItem::Id id2(client2.Id(), DisplayItem::kDrawingFirst);
  EXPECT_FALSE(PaintChunk(0, 1, client2, id2, properties)
                   .Matches(PaintChunk(0, 1, client1, id1, properties)));
}

TEST(PaintChunkTest, IdNotMatchesUncacheable) {
  auto properties = PropertyTreeState::Root();
  FakeDisplayItemClient& client =
      *MakeGarbageCollected<FakeDisplayItemClient>();
  client.Invalidate(PaintInvalidationReason::kUncacheable);
  DisplayItem::Id id(client.Id(), DisplayItem::kDrawingFirst);
  EXPECT_FALSE(PaintChunk(0, 1, client, id, properties)
                   .Matches(PaintChunk(0, 1, client, id, properties)));
}

TEST(PaintChunkTest, IdNotMatchesJustCreated) {
  auto properties = PropertyTreeState::Root();
  FakeDisplayItemClient* client = MakeGarbageCollected<FakeDisplayItemClient>();
  EXPECT_TRUE(client->IsJustCreated());
  // Invalidation won't change the "just created" status.
  client->Invalidate();
  EXPECT_TRUE(client->IsJustCreated());

  DisplayItem::Id id(client->Id(), DisplayItem::kDrawingFirst);
  // A chunk of a newly created client doesn't match any chunk because it's
  // never cached.
  EXPECT_FALSE(PaintChunk(0, 1, *client, id, properties)
                   .Matches(PaintChunk(0, 1, *client, id, properties)));

  client->Validate();
  EXPECT_TRUE(PaintChunk(0, 1, *client, id, properties)
                  .Matches(PaintChunk(0, 1, *client, id, properties)));

  // Delete the current object and create a new object at the same address.
  client = MakeGarbageCollected<FakeDisplayItemClient>();
  EXPECT_TRUE(client->IsJustCreated());
  EXPECT_FALSE(PaintChunk(0, 1, *client, id, properties)
                   .Matches(PaintChunk(0, 1, *client, id, properties)));
}

TEST(PaintChunkTest, PaintFrameSecurityOriginEqualityAndCanReadBack) {
  const LocalFrameToken token_a1;
  const LocalFrameToken token_a2;
  const base::UnguessableToken cluster_1 = base::UnguessableToken::Create();
  const base::UnguessableToken cluster_2 = base::UnguessableToken::Create();
  auto origin_a = SecurityOrigin::CreateFromString("https://a.example.com")
                      ->GetOriginForAgentCluster(cluster_1);
  auto origin_a_copy = SecurityOrigin::CreateFromString("https://a.example.com")
                           ->GetOriginForAgentCluster(cluster_1);
  auto origin_a_other_cluster =
      SecurityOrigin::CreateFromString("https://a.example.com")
          ->GetOriginForAgentCluster(cluster_2);
  auto origin_b = SecurityOrigin::CreateFromString("https://b.example.com")
                      ->GetOriginForAgentCluster(cluster_1);

  const auto* frame_a1 =
      MakeGarbageCollected<PaintFrameSecurityOrigin>(origin_a, token_a1);
  const auto* frame_a1_same =
      MakeGarbageCollected<PaintFrameSecurityOrigin>(origin_a_copy, token_a1);
  const auto* frame_a1_other_cluster =
      MakeGarbageCollected<PaintFrameSecurityOrigin>(origin_a_other_cluster,
                                                     token_a1);
  // Simulates A1 -> B -> A2: same SecurityOrigin, different root frame token.
  const auto* frame_a2 =
      MakeGarbageCollected<PaintFrameSecurityOrigin>(origin_a, token_a2);
  const auto* frame_b =
      MakeGarbageCollected<PaintFrameSecurityOrigin>(origin_b, token_a1);

  EXPECT_EQ(*frame_a1, *frame_a1_same);
  EXPECT_NE(*frame_a1, *frame_a1_other_cluster);
  EXPECT_NE(*frame_a1, *frame_a2);
  EXPECT_NE(*frame_a1, *frame_b);

  EXPECT_TRUE(PaintFrameSecurityOrigin::CanReadBack(frame_a1, frame_a1_same));
  EXPECT_FALSE(
      PaintFrameSecurityOrigin::CanReadBack(frame_a1, frame_a1_other_cluster));
  EXPECT_FALSE(PaintFrameSecurityOrigin::CanReadBack(frame_a1, frame_a2));
  EXPECT_FALSE(PaintFrameSecurityOrigin::CanReadBack(frame_a1, frame_b));

  // Fails closed if either origin is null.
  EXPECT_FALSE(PaintFrameSecurityOrigin::CanReadBack(nullptr, nullptr));
  EXPECT_FALSE(PaintFrameSecurityOrigin::CanReadBack(frame_a1, nullptr));
  EXPECT_FALSE(PaintFrameSecurityOrigin::CanReadBack(nullptr, frame_a1));

  // HTML same-origin semantics ignore document.domain mutations: same-origin
  // origins remain equal under asymmetric document.domain mutation, while
  // cross-origin origins remain unequal when both relax document.domain.
  auto sub1 = SecurityOrigin::CreateFromString("https://sub1.example.com")
                  ->GetOriginForAgentCluster(cluster_1);
  auto sub1_relaxed =
      SecurityOrigin::CreateFromString("https://sub1.example.com")
          ->GetOriginForAgentCluster(cluster_1);
  auto sub2 = SecurityOrigin::CreateFromString("https://sub2.example.com")
                  ->GetOriginForAgentCluster(cluster_1);
  sub1_relaxed->SetDomainFromDOM("example.com");
  sub2->SetDomainFromDOM("example.com");
  const auto* frame_sub1 =
      MakeGarbageCollected<PaintFrameSecurityOrigin>(sub1, token_a1);
  const auto* frame_sub1_relaxed =
      MakeGarbageCollected<PaintFrameSecurityOrigin>(sub1_relaxed, token_a1);
  const auto* frame_sub2 =
      MakeGarbageCollected<PaintFrameSecurityOrigin>(sub2, token_a1);
  EXPECT_EQ(*frame_sub1, *frame_sub1_relaxed);
  EXPECT_TRUE(
      PaintFrameSecurityOrigin::CanReadBack(frame_sub1, frame_sub1_relaxed));
  EXPECT_NE(*frame_sub1_relaxed, *frame_sub2);
  EXPECT_FALSE(
      PaintFrameSecurityOrigin::CanReadBack(frame_sub1_relaxed, frame_sub2));
}

}  // namespace blink
