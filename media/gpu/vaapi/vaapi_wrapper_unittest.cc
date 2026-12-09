// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/gpu/vaapi/vaapi_wrapper.h"

#include <va/va.h>

#include "media/gpu/vaapi/vaapi_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/size.h"

using ::testing::_;
using ::testing::Invoke;
using ::testing::Return;

namespace media {
namespace {
VaapiWrapper::VABufferDescriptor CreateVABufferDescriptor() {
  constexpr static char kData[] = "vaBufferData";
  return VaapiWrapper::VABufferDescriptor{VAProcPipelineParameterBufferType,
                                          sizeof(kData), kData};
}

class MockVaapiWrapper : public VaapiWrapper {
 public:
  MockVaapiWrapper() : VaapiWrapper(VADisplayStateHandle(), kVideoProcess) {}
  MOCK_METHOD1(SubmitBuffer_Locked, bool(const VABufferDescriptor&));
  MOCK_METHOD0(DestroyPendingBuffers_Locked, void());

 protected:
  ~MockVaapiWrapper() override = default;
};
}  // namespace

class VaapiWrapperTest : public testing::Test {
 public:
  VaapiWrapperTest() = default;

  void SetUp() override {
    // Create a VaapiWrapper for testing.
    mock_vaapi_wrapper_ = base::MakeRefCounted<MockVaapiWrapper>();
    ASSERT_TRUE(mock_vaapi_wrapper_);

    ON_CALL(*mock_vaapi_wrapper_, SubmitBuffer_Locked)
        .WillByDefault(
            Invoke(this, &VaapiWrapperTest::DefaultSubmitBuffer_Locked));
    ON_CALL(*mock_vaapi_wrapper_, DestroyPendingBuffers_Locked)
        .WillByDefault(Invoke(
            this, &VaapiWrapperTest::DefaultDestroyPendingBuffers_Locked));
  }
  void TearDown() override {
    VAAPI_CHECK_CALLED_ON_VALID_SEQUENCE(
        mock_vaapi_wrapper_->sequence_checker_);
    // The VaapiWrapper destructor calls DestroyPendingBuffers_Locked(). Since
    // MockVaapiWrapper is a derived class,
    // MockVaapiWrapper::DestroyPendingBuffers_Locked() won't get called during
    // destruction even though it's a virtual function. Instead,
    // VaapiWrapper::DestroyPendingBuffers_Locked() will get called. Therefore,
    // we need to clear |pending_va_buffers_| before this happens so that
    // VaapiWrapper::DestroyPendingBuffers_Locked() doesn't call
    // vaDestroyBuffer().
    mock_vaapi_wrapper_->pending_va_buffers_.clear();
    mock_vaapi_wrapper_.reset();
  }

  bool DefaultSubmitBuffer_Locked(
      const VaapiWrapper::VABufferDescriptor& va_buffer)
      EXCLUSIVE_LOCKS_REQUIRED(mock_vaapi_wrapper_->va_lock_) {
    VAAPI_CHECK_CALLED_ON_VALID_SEQUENCE(
        mock_vaapi_wrapper_->sequence_checker_);
    if (va_buffer.data) {
      constexpr VABufferID kFakeBufferId = 1234;
      mock_vaapi_wrapper_->pending_va_buffers_.push_back(kFakeBufferId);
      return true;
    }
    // When |va_buffer|.data is null, the base method should return false and
    // no libva calls should be made.
    const bool submit_buffer_res =
        (*mock_vaapi_wrapper_).VaapiWrapper::SubmitBuffer_Locked(va_buffer);
    if (submit_buffer_res)
      ADD_FAILURE();
    return false;
  }

  void DefaultDestroyPendingBuffers_Locked()
      EXCLUSIVE_LOCKS_REQUIRED(mock_vaapi_wrapper_->va_lock_) {
    VAAPI_CHECK_CALLED_ON_VALID_SEQUENCE(
        mock_vaapi_wrapper_->sequence_checker_);
    mock_vaapi_wrapper_->pending_va_buffers_.clear();
  }

  size_t GetPendingBuffersSize() const {
    VAAPI_CHECK_CALLED_ON_VALID_SEQUENCE(
        mock_vaapi_wrapper_->sequence_checker_);
    return mock_vaapi_wrapper_->pending_va_buffers_.size();
  }

 protected:
  scoped_refptr<MockVaapiWrapper> mock_vaapi_wrapper_;
};

// This test ensures SubmitBuffer() calls SubmitBuffer_Locked().
TEST_F(VaapiWrapperTest, SubmitBuffer) {
  constexpr size_t kNumBuffers = 3;
  auto va_buffer = CreateVABufferDescriptor();

  EXPECT_CALL(*mock_vaapi_wrapper_, SubmitBuffer_Locked(_)).Times(kNumBuffers);
  for (size_t i = 0; i < kNumBuffers; ++i) {
    EXPECT_TRUE(mock_vaapi_wrapper_->SubmitBuffer(
        va_buffer.type, va_buffer.size, va_buffer.data));
  }
  EXPECT_EQ(GetPendingBuffersSize(), kNumBuffers);
}

// This test ensures SubmitBuffers() calls SubmitBuffer_Locked() as many times
// as the number of passed buffers.
TEST_F(VaapiWrapperTest, SubmitBuffers) {
  constexpr size_t kNumBuffers = 3;
  auto va_buffer = CreateVABufferDescriptor();
  std::vector<VaapiWrapper::VABufferDescriptor> buffers(kNumBuffers, va_buffer);

  EXPECT_CALL(*mock_vaapi_wrapper_, SubmitBuffer_Locked(_)).Times(kNumBuffers);
  EXPECT_TRUE(mock_vaapi_wrapper_->SubmitBuffers(buffers));
  EXPECT_EQ(GetPendingBuffersSize(), kNumBuffers);
}

// This test ensures DestroyPendingBuffers_Locked() is executed on a failure of
// SubmitBuffer().
TEST_F(VaapiWrapperTest, FailOnSubmitBuffer) {
  auto va_buffer = CreateVABufferDescriptor();

  ::testing::InSequence s;
  EXPECT_CALL(*mock_vaapi_wrapper_, SubmitBuffer_Locked(_)).Times(2);
  EXPECT_CALL(*mock_vaapi_wrapper_, DestroyPendingBuffers_Locked);
  EXPECT_TRUE(mock_vaapi_wrapper_->SubmitBuffer(va_buffer.type, va_buffer.size,
                                                va_buffer.data));
  EXPECT_FALSE(mock_vaapi_wrapper_->SubmitBuffer(va_buffer.type, va_buffer.size,
                                                 /*data=*/nullptr));
  EXPECT_EQ(GetPendingBuffersSize(), 0u);
}

// This test ensures DestroyPendingBuffers_Locked() is executed on a failure of
// SubmitBuffers().
TEST_F(VaapiWrapperTest, FailOnSubmitBuffers) {
  constexpr size_t kNumBuffers = 3;
  auto va_buffer = CreateVABufferDescriptor();
  std::vector<VaapiWrapper::VABufferDescriptor> buffers(kNumBuffers, va_buffer);
  // Set data to nullptr so that VaapiWrapper::SubmitBuffer_Locked() fails.
  buffers[1].data = nullptr;

  ::testing::InSequence s;
  EXPECT_CALL(*mock_vaapi_wrapper_, SubmitBuffer_Locked(_))
      .Times(kNumBuffers - 1);
  EXPECT_CALL(*mock_vaapi_wrapper_, DestroyPendingBuffers_Locked);
  EXPECT_FALSE(mock_vaapi_wrapper_->SubmitBuffers(buffers));
  EXPECT_EQ(GetPendingBuffersSize(), 0u);
}

TEST(VaapiEncodeFramerateTest, FallsBackToDefaultWhenProcessingRateZero) {
  const gfx::Size min_res(321, 241);
  const gfx::Size max_res(4096, 4096);
  const auto tiers = GetEncodeFramerateAndResolutions(
      min_res, max_res, /*max_processing_rate=*/0);
  EXPECT_THAT(tiers, testing::ElementsAre(EncodeFramerateAndResolution{
                         max_res, kDefaultMaxEncoderFramerate}));
}

TEST(VaapiEncodeFramerateTest, FallsBackToDefaultWhenProcessingRateTooLow) {
  const gfx::Size min_res(321, 241);
  const gfx::Size max_res(4096, 4096);
  // 100 macroblocks/sec is below 1 fps for every candidate resolution.
  const auto tiers = GetEncodeFramerateAndResolutions(min_res, max_res, 100);
  EXPECT_THAT(tiers, testing::ElementsAre(EncodeFramerateAndResolution{
                         max_res, kDefaultMaxEncoderFramerate}));
}

TEST(VaapiEncodeFramerateTest, ComputesTiersFor1080p60Hardware) {
  const gfx::Size min_res(321, 241);
  const gfx::Size max_res(1920, 1080);
  // 1920x1080 = 120 * 68 = 8,160 macroblocks/frame; 60 fps = 489,600 MB/s.
  // 1280x800 = 80 * 50 = 4,000 macroblocks/frame -> 122 fps.
  // 1280x720 = 80 * 45 = 3,600 macroblocks/frame -> 136 fps.
  const auto tiers = GetEncodeFramerateAndResolutions(min_res, max_res, 489600);
  EXPECT_THAT(tiers,
              testing::ElementsAre(
                  EncodeFramerateAndResolution{gfx::Size(1280, 720), 136},
                  EncodeFramerateAndResolution{gfx::Size(1280, 800), 122},
                  EncodeFramerateAndResolution{gfx::Size(1920, 1080), 60}));
}

TEST(VaapiEncodeFramerateTest,
     Preserves30FpsFloorAnd16x10TiersWith4KMaxResolution) {
  const gfx::Size min_res(321, 241);
  const gfx::Size max_res(4096, 4096);
  // 489,600 MB/s sustains 1080p@60, 1920x1200@54, and 2560x1440@34, while
  // larger resolutions up to 4096x4096 keep the baseline 30 fps floor instead
  // of dropping to 3840x2160@15 or 4096x4096@7.
  const auto tiers = GetEncodeFramerateAndResolutions(min_res, max_res, 489600);
  EXPECT_THAT(tiers,
              testing::ElementsAre(
                  EncodeFramerateAndResolution{gfx::Size(1280, 720), 136},
                  EncodeFramerateAndResolution{gfx::Size(720, 1280), 136},
                  EncodeFramerateAndResolution{gfx::Size(1280, 800), 122},
                  EncodeFramerateAndResolution{gfx::Size(800, 1280), 122},
                  EncodeFramerateAndResolution{gfx::Size(1920, 1080), 60},
                  EncodeFramerateAndResolution{gfx::Size(1080, 1920), 60},
                  EncodeFramerateAndResolution{gfx::Size(1920, 1200), 54},
                  EncodeFramerateAndResolution{gfx::Size(1200, 1920), 54},
                  EncodeFramerateAndResolution{gfx::Size(2560, 1440), 34},
                  EncodeFramerateAndResolution{gfx::Size(1440, 2560), 34},
                  EncodeFramerateAndResolution{gfx::Size(4096, 4096), 30}));
}

TEST(VaapiEncodeFramerateTest, ComputesTiersFor4K60WithSquareMaxResolution) {
  const gfx::Size min_res(321, 241);
  const gfx::Size max_res(4096, 4096);
  // 3840x2160 = 240 * 135 = 32,400 macroblocks/frame; 60 fps = 1,944,000 MB/s.
  // Both 1280x720 (540 fps) and 1280x800 (486 fps) hit kMaxEncoderFramerateCap,
  // so 1280x800 dominates 1280x720. 4096x4096 (29 fps raw) stays at the 30 fps
  // baseline floor.
  const auto tiers =
      GetEncodeFramerateAndResolutions(min_res, max_res, 1944000);
  EXPECT_THAT(tiers,
              testing::ElementsAre(
                  EncodeFramerateAndResolution{gfx::Size(1280, 800),
                                               kMaxEncoderFramerateCap},
                  EncodeFramerateAndResolution{gfx::Size(800, 1280),
                                               kMaxEncoderFramerateCap},
                  EncodeFramerateAndResolution{gfx::Size(1920, 1080), 238},
                  EncodeFramerateAndResolution{gfx::Size(1080, 1920), 238},
                  EncodeFramerateAndResolution{gfx::Size(1920, 1200), 216},
                  EncodeFramerateAndResolution{gfx::Size(1200, 1920), 216},
                  EncodeFramerateAndResolution{gfx::Size(2560, 1440), 135},
                  EncodeFramerateAndResolution{gfx::Size(1440, 2560), 135},
                  EncodeFramerateAndResolution{gfx::Size(2560, 1600), 121},
                  EncodeFramerateAndResolution{gfx::Size(1600, 2560), 121},
                  EncodeFramerateAndResolution{gfx::Size(3840, 2160), 60},
                  EncodeFramerateAndResolution{gfx::Size(2160, 3840), 60},
                  EncodeFramerateAndResolution{gfx::Size(3840, 2400), 54},
                  EncodeFramerateAndResolution{gfx::Size(2400, 3840), 54},
                  EncodeFramerateAndResolution{gfx::Size(4096, 4096), 30}));
}

TEST(VaapiEncodeFramerateTest, PrunesDominatedTiersWhenCapped) {
  const gfx::Size min_res(321, 241);
  const gfx::Size max_res(4096, 4096);
  // Large enough that even 4096x4096 hits kMaxEncoderFramerateCap, dominating
  // every smaller tier.
  const auto tiers =
      GetEncodeFramerateAndResolutions(min_res, max_res, 25000000);
  EXPECT_THAT(tiers, testing::ElementsAre(EncodeFramerateAndResolution{
                         max_res, kMaxEncoderFramerateCap}));
}

TEST(VaapiEncodeFramerateTest, SupportsMaxResolutionBelow720p) {
  const gfx::Size min_res(16, 16);
  const gfx::Size max_res(640, 480);
  // 640x480 = 40 * 30 = 1,200 macroblocks/frame; 90,000 / 1,200 = 75 fps.
  const auto tiers = GetEncodeFramerateAndResolutions(min_res, max_res, 90000);
  EXPECT_THAT(tiers, testing::ElementsAre(EncodeFramerateAndResolution{
                         gfx::Size(640, 480), 75}));
}
}  // namespace media
