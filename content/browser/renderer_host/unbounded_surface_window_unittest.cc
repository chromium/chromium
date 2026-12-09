// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/unbounded_surface_window.h"

#include <stdint.h>

#include "base/test/scoped_feature_list.h"
#include "base/unguessable_token.h"
#include "cc/base/features.h"
#include "components/viz/common/surfaces/local_surface_id.h"
#include "components/viz/common/surfaces/parent_local_surface_id_allocator.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace content {
namespace {

using ActivatedSurfaceId = UnboundedSurfaceWindow::ActivatedSurfaceId;

// Tests `UnboundedSurfaceWindow::MergeActivatedSurfaceId()`, with and without
// TreesInViz.
class UnboundedSurfaceWindowMergeTest : public testing::TestWithParam<bool> {
 public:
  UnboundedSurfaceWindowMergeTest() {
    feature_list_.InitWithFeatureState(::features::kTreesInViz, GetParam());
    allocator_.GenerateId();
  }

 protected:
  bool trees_in_viz() const { return GetParam(); }

  // Returns an id in the allocator's current allocation group.
  viz::LocalSurfaceId Id(uint32_t parent_sequence_number,
                         uint32_t child_sequence_number) const {
    return viz::LocalSurfaceId(parent_sequence_number, child_sequence_number,
                               allocator_.GetEmbedToken());
  }

  ActivatedSurfaceId Merge(const viz::LocalSurfaceId& activated_id) {
    return UnboundedSurfaceWindow::MergeActivatedSurfaceId(allocator_,
                                                           activated_id);
  }

  viz::LocalSurfaceId current_id() const {
    return allocator_.GetCurrentLocalSurfaceId();
  }

  base::test::ScopedFeatureList feature_list_;
  viz::ParentLocalSurfaceIdAllocator allocator_;
};

INSTANTIATE_TEST_SUITE_P(All, UnboundedSurfaceWindowMergeTest, testing::Bool());

TEST_P(UnboundedSurfaceWindowMergeTest, NewerChildIdIsAdopted) {
  ASSERT_EQ(Id(1, 1), current_id());
  EXPECT_EQ(ActivatedSurfaceId::kNewChildId, Merge(Id(1, 2)));
  EXPECT_EQ(Id(1, 2), current_id());

  // A child id that was allocated before the frame sink got the latest parent
  // id is merged with it.
  allocator_.GenerateId();
  EXPECT_EQ(ActivatedSurfaceId::kNewChildId, Merge(Id(1, 3)));
  EXPECT_EQ(Id(2, 3), current_id());
}

TEST_P(UnboundedSurfaceWindowMergeTest, SurfacesThatAreNotNewerAreIgnored) {
  ASSERT_EQ(ActivatedSurfaceId::kNewChildId, Merge(Id(1, 3)));
  allocator_.GenerateId();
  const viz::LocalSurfaceId id = current_id();
  ASSERT_EQ(Id(2, 3), id);

  // The embedded id itself.
  EXPECT_EQ(ActivatedSurfaceId::kNone, Merge(id));
  // Surfaces submitted before the frame sink got the latest parent id.
  EXPECT_EQ(ActivatedSurfaceId::kNone, Merge(Id(1, 3)));
  EXPECT_EQ(ActivatedSurfaceId::kNone, Merge(Id(1, 2)));
  // Invalid ids, and ids of another allocation group.
  EXPECT_EQ(ActivatedSurfaceId::kNone, Merge(viz::LocalSurfaceId()));
  EXPECT_EQ(ActivatedSurfaceId::kNone,
            Merge(viz::LocalSurfaceId(2, 4, base::UnguessableToken::Create())));
  EXPECT_EQ(ActivatedSurfaceId::kNone,
            Merge(viz::LocalSurfaceId(2, 1, base::UnguessableToken::Create())));
  EXPECT_EQ(id, current_id());
}

TEST_P(UnboundedSurfaceWindowMergeTest, OlderChildIdUnderCurrentParentId) {
  ASSERT_EQ(ActivatedSurfaceId::kNewChildId, Merge(Id(1, 3)));
  const viz::LocalSurfaceId id = current_id();

  const ActivatedSurfaceId result = Merge(Id(1, 1));
  if (!trees_in_viz()) {
    // The renderer's allocator lives as long as its frame sink, so its ids
    // don't go back.
    EXPECT_EQ(ActivatedSurfaceId::kNone, result);
    EXPECT_EQ(id, current_id());
    return;
  }

  // The frame sink restarted from an older id, so the window starts a new
  // allocation group, with sequence numbers that are still ahead.
  EXPECT_EQ(ActivatedSurfaceId::kNewAllocationGroup, result);
  const viz::LocalSurfaceId new_id = current_id();
  EXPECT_TRUE(new_id.is_valid());
  EXPECT_NE(id.embed_token(), new_id.embed_token());
  EXPECT_EQ(2u, new_id.parent_sequence_number());
  EXPECT_EQ(3u, new_id.child_sequence_number());

  // Surfaces of the previous allocation group no longer matter.
  EXPECT_EQ(ActivatedSurfaceId::kNone,
            Merge(viz::LocalSurfaceId(1, 2, id.embed_token())));
  EXPECT_EQ(ActivatedSurfaceId::kNone,
            Merge(viz::LocalSurfaceId(1, 4, id.embed_token())));
  EXPECT_EQ(new_id, current_id());

  // The frame sink carries on in the new allocation group.
  EXPECT_EQ(ActivatedSurfaceId::kNone, Merge(new_id));
  EXPECT_EQ(ActivatedSurfaceId::kNewChildId, Merge(Id(2, 4)));
  EXPECT_EQ(Id(2, 4), current_id());
}

}  // namespace
}  // namespace content
