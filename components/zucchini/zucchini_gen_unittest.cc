// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/zucchini/zucchini_gen.h"

#include <stddef.h>
#include <stdint.h>

#include <deque>
#include <limits>
#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "base/numerics/safe_conversions.h"
#include "components/zucchini/buffer_view.h"
#include "components/zucchini/equivalence_map.h"
#include "components/zucchini/image_index.h"
#include "components/zucchini/image_utils.h"
#include "components/zucchini/patch_utils.h"
#include "components/zucchini/patch_writer.h"
#include "components/zucchini/test_disassembler.h"
#include "components/zucchini/test_utils.h"
#include "components/zucchini/version_info.h"
#include "components/zucchini/zucchini.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace zucchini {

namespace {

using OffsetVector = std::vector<offset_t>;

// In normal usage, 0.0 is an unrealistic similarity value for an
// EquivalenceCandiate. Since similarity doesn't affect results for various unit
// tests in this file, we use this dummy value for simplicity.
constexpr double kDummySim = 0.0;

// Helper function wrapping GenerateReferencesDelta().
std::vector<int32_t> GenerateReferencesDeltaTest(
    const std::vector<Reference>& old_references,
    const std::vector<Reference>& new_references,
    const std::deque<offset_t>& exp_old_targets,
    const std::deque<offset_t>& exp_projected_old_targets,
    const EquivalenceMap& equivalence_map) {
  // OffsetMapper needs image sizes for forward-projection overflow check. These
  // are tested elsewhere, so just use arbitrary large value.
  constexpr offset_t kOldImageSize = 1000000;
  constexpr offset_t kNewImageSize = 1001000;

  ReferenceDeltaSink reference_delta_sink;

  TargetPool old_targets;
  old_targets.InsertTargets(old_references);
  ReferenceSet old_refs({1, TypeTag(0), PoolTag(0)}, old_targets);
  old_refs.InitReferences(old_references);
  EXPECT_EQ(exp_old_targets, old_targets.targets());

  TargetPool new_targets;
  new_targets.InsertTargets(new_references);
  ReferenceSet new_refs({1, TypeTag(0), PoolTag(0)}, new_targets);
  new_refs.InitReferences(new_references);

  OffsetMapper offset_mapper(equivalence_map, kOldImageSize, kNewImageSize);
  TargetPool projected_old_targets = old_targets;
  projected_old_targets.FilterAndProject(offset_mapper);

  std::vector<offset_t> extra_target =
      FindExtraTargets(projected_old_targets, new_targets);
  projected_old_targets.InsertTargets(extra_target);
  EXPECT_EQ(exp_projected_old_targets, projected_old_targets.targets());

  GenerateReferencesDelta(old_refs, new_refs, projected_old_targets,
                          offset_mapper, equivalence_map,
                          &reference_delta_sink);

  // Serialize |reference_delta_sink| to patch format, and read it back as
  // std::vector<int32_t>.
  std::vector<uint8_t> buffer(reference_delta_sink.SerializedSize());
  BufferSink sink(buffer.data(), buffer.size());
  reference_delta_sink.SerializeInto(&sink);

  BufferSource source(buffer.data(), buffer.size());
  ReferenceDeltaSource reference_delta_source;
  EXPECT_TRUE(reference_delta_source.Initialize(&source));
  std::vector<int32_t> delta_vec;
  for (auto delta = reference_delta_source.GetNext(); delta.has_value();
       delta = reference_delta_source.GetNext()) {
    delta_vec.push_back(*delta);
  }
  EXPECT_TRUE(reference_delta_source.Done());
  return delta_vec;
}

}  // namespace

TEST(ZucchiniGenTest, FindExtraTargets) {
  EXPECT_EQ(OffsetVector(), FindExtraTargets({}, {}));
  EXPECT_EQ(OffsetVector(), FindExtraTargets(TargetPool({3}), {}));
  EXPECT_EQ(OffsetVector(), FindExtraTargets(TargetPool({3}), TargetPool({3})));
  EXPECT_EQ(OffsetVector({4}),
            FindExtraTargets(TargetPool({3}), TargetPool({4})));
  EXPECT_EQ(OffsetVector({4}),
            FindExtraTargets(TargetPool({3}), TargetPool({3, 4})));
  EXPECT_EQ(OffsetVector({4}),
            FindExtraTargets(TargetPool({2, 3}), TargetPool({3, 4})));
  EXPECT_EQ(OffsetVector({3, 5}),
            FindExtraTargets(TargetPool({2, 4}), TargetPool({3, 5})));
}

TEST(ZucchiniGenTest, GenerateReferencesDelta) {
  // No equivalences.
  EXPECT_EQ(std::vector<int32_t>(),
            GenerateReferencesDeltaTest({}, {}, {}, {}, EquivalenceMap()));
  EXPECT_EQ(std::vector<int32_t>(),
            GenerateReferencesDeltaTest({{10, 0}}, {{20, 0}}, {0}, {0},
                                        EquivalenceMap()));

  // Simple cases with one equivalence.
  EXPECT_EQ(
      std::vector<int32_t>({0}),  // {0 - 0}.
      GenerateReferencesDeltaTest(
          {{10, 3}}, {{20, 3}}, {3}, {3},
          EquivalenceMap({{{3, 3, 1}, kDummySim}, {{10, 20, 4}, kDummySim}})));
  EXPECT_EQ(
      std::vector<int32_t>({-1}),  // {0 - 1}.
      GenerateReferencesDeltaTest(
          {{10, 3}}, {{20, 3}}, {3}, {3, 4},
          EquivalenceMap({{{3, 4, 1}, kDummySim}, {{10, 20, 4}, kDummySim}})));
  EXPECT_EQ(
      std::vector<int32_t>({1}),  // {1 - 0}.
      GenerateReferencesDeltaTest(
          {{10, 3}}, {{20, 3}}, {3}, {2, 3},
          EquivalenceMap({{{3, 2, 1}, kDummySim}, {{10, 20, 4}, kDummySim}})));
  EXPECT_EQ(std::vector<int32_t>({1, -1}),  // {1 - 0, 0 - 1}.
            GenerateReferencesDeltaTest(
                {{10, 3}, {11, 4}}, {{20, 3}, {21, 4}}, {3, 4}, {2, 3, 4, 5},
                EquivalenceMap({{{3, 2, 1}, kDummySim},
                                {{4, 5, 1}, kDummySim},
                                {{10, 20, 4}, kDummySim}})));

  EXPECT_EQ(
      std::vector<int32_t>({0, 0}),  // {1 - 1, 2 - 2}.
      GenerateReferencesDeltaTest(
          {{10, 3}, {11, 4}, {12, 5}, {13, 6}},
          {{20, 3}, {21, 4}, {22, 5}, {23, 6}}, {3, 4, 5, 6}, {3, 4, 5, 6},
          EquivalenceMap({{{3, 3, 4}, kDummySim}, {{11, 21, 2}, kDummySim}})));

  // Multiple equivalences.
  EXPECT_EQ(std::vector<int32_t>({-1, 1}),  // {0 - 1, 1 - 0}.
            GenerateReferencesDeltaTest(
                {{10, 0}, {12, 1}}, {{10, 0}, {12, 1}}, {0, 1}, {0, 1},
                EquivalenceMap({{{0, 0, 2}, kDummySim},
                                {{12, 10, 2}, kDummySim},
                                {{10, 12, 2}, kDummySim}})));
  EXPECT_EQ(
      std::vector<int32_t>({0, 0}),  // {0 - 0, 1 - 1}.
      GenerateReferencesDeltaTest(
          {{0, 0}, {2, 2}}, {{0, 0}, {2, 2}}, {0, 2}, {0, 2},
          EquivalenceMap({{{2, 0, 2}, kDummySim}, {{0, 2, 2}, kDummySim}})));

  EXPECT_EQ(std::vector<int32_t>({-2, 2}),  // {0 - 2, 2 - 0}.
            GenerateReferencesDeltaTest(
                {{10, 0}, {12, 1}, {14, 2}}, {{10, 0}, {12, 1}, {14, 2}},
                {0, 1, 2}, {0, 1, 2},
                EquivalenceMap({{{0, 0, 3}, kDummySim},
                                {{14, 10, 2}, kDummySim},
                                {{10, 14, 2}, kDummySim}})));

  EXPECT_EQ(std::vector<int32_t>({-2, 2}),  // {0 - 2, 2 - 0}.
            GenerateReferencesDeltaTest(
                {{11, 0}, {14, 1}, {17, 2}}, {{11, 0}, {14, 1}, {17, 2}},
                {0, 1, 2}, {0, 1, 2},
                EquivalenceMap({{{0, 0, 3}, kDummySim},
                                {{16, 10, 3}, kDummySim},
                                {{10, 16, 3}, kDummySim}})));

  EXPECT_EQ(
      std::vector<int32_t>({-2, 2}),  // {0 - 2, 2 - 0}.
      GenerateReferencesDeltaTest({{10, 0}, {14, 2}, {16, 1}},
                                  {{10, 0}, {14, 2}}, {0, 1, 2}, {0, 1, 2},
                                  EquivalenceMap({{{0, 0, 3}, kDummySim},
                                                  {{14, 10, 2}, kDummySim},
                                                  {{12, 12, 2}, kDummySim},
                                                  {{10, 14, 2}, kDummySim}})));
}

// TODO(huangs): Add more tests.

class ZucchiniGenOversizedImageTest
    : public ::testing::TestWithParam<uint64_t> {};

TEST_P(ZucchiniGenOversizedImageTest, GenerateBufferRejectsOversizedImages) {
  const uint64_t size = GetParam();
  if (size > std::numeric_limits<size_t>::max()) {
    GTEST_SKIP() << "Size exceeds addressable memory on this platform: "
                 << size;
  }
  std::optional<ScopedVirtualBuffer> oversized =
      ScopedVirtualBuffer::Create(base::checked_cast<size_t>(size));
  if (!oversized) {
    GTEST_SKIP() << "Failed to reserve virtual address space of size " << size;
  }
  ConstBufferView oversized_image = oversized->as_const_view();

  static constexpr PatchHeader kDummyHeader = {.magic = PatchHeader::kMagic,
                                               .major_version = kMajorVersion,
                                               .minor_version = kMinorVersion};
  EnsemblePatchWriter patch_writer(kDummyHeader);
  const size_t baseline_serialized_size = patch_writer.SerializedSize();
  const std::vector<uint8_t> small_bytes(16, 0);
  ConstBufferView small_image(base::as_byte_span(small_bytes));

  EXPECT_EQ(status::kStatusInvalidOldImage,
            GenerateBuffer(oversized_image, small_image, GenerateOptions{},
                           &patch_writer));
  EXPECT_EQ(baseline_serialized_size, patch_writer.SerializedSize());
  EXPECT_EQ(status::kStatusInvalidOldImage,
            GenerateBuffer(oversized_image, small_image, &patch_writer));
  EXPECT_EQ(baseline_serialized_size, patch_writer.SerializedSize());
  EXPECT_EQ(status::kStatusInvalidOldImage,
            GenerateBufferRaw(oversized_image, small_image, &patch_writer));
  EXPECT_EQ(baseline_serialized_size, patch_writer.SerializedSize());
  EXPECT_EQ(status::kStatusInvalidOldImage,
            GenerateBufferImposed(oversized_image, small_image, "0+1=0+1",
                                  &patch_writer));
  EXPECT_EQ(baseline_serialized_size, patch_writer.SerializedSize());

  EXPECT_EQ(status::kStatusInvalidNewImage,
            GenerateBuffer(small_image, oversized_image, GenerateOptions{},
                           &patch_writer));
  EXPECT_EQ(baseline_serialized_size, patch_writer.SerializedSize());
  EXPECT_EQ(status::kStatusInvalidNewImage,
            GenerateBuffer(small_image, oversized_image, &patch_writer));
  EXPECT_EQ(baseline_serialized_size, patch_writer.SerializedSize());
  EXPECT_EQ(status::kStatusInvalidNewImage,
            GenerateBufferRaw(small_image, oversized_image, &patch_writer));
  EXPECT_EQ(baseline_serialized_size, patch_writer.SerializedSize());
  EXPECT_EQ(status::kStatusInvalidNewImage,
            GenerateBufferImposed(small_image, oversized_image, "0+1=0+1",
                                  &patch_writer));
  EXPECT_EQ(baseline_serialized_size, patch_writer.SerializedSize());

  // Old image is validated before new image.
  EXPECT_EQ(status::kStatusInvalidOldImage,
            GenerateBuffer(oversized_image, oversized_image, &patch_writer));
  EXPECT_EQ(baseline_serialized_size, patch_writer.SerializedSize());
}

INSTANTIATE_TEST_SUITE_P(All,
                         ZucchiniGenOversizedImageTest,
                         ::testing::Values(uint64_t{kOffsetBound} + 1,
                                           uint64_t{1} << 32,
                                           (uint64_t{1} << 32) + 4096));

}  // namespace zucchini
