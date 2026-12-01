// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/capture/video/video_capture_device_client.h"

#include <stddef.h>

#include <array>
#include <memory>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "components/viz/test/test_context_provider.h"
#include "media/base/limits.h"
#include "media/base/video_frame.h"
#include "media/base/video_types.h"
#include "media/capture/mojom/video_capture_buffer.mojom.h"
#include "media/capture/video/mock_video_frame_receiver.h"
#include "media/capture/video/video_capture_buffer_pool_impl.h"
#include "media/capture/video/video_capture_buffer_tracker.h"
#include "media/capture/video/video_capture_buffer_tracker_factory.h"
#include "media/capture/video/video_capture_buffer_tracker_factory_impl.h"
#include "media/capture/video/video_frame_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "media/capture/video/chromeos/video_capture_jpeg_decoder.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

using ::testing::_;
using ::testing::AtLeast;
using ::testing::Eq;
using ::testing::Field;
using ::testing::InSequence;
using ::testing::Mock;
using ::testing::NiceMock;
using ::testing::Optional;
using ::testing::Pointee;
using ::testing::SaveArg;

namespace media {

namespace {

// Setting some default usage in order to get a mappable shared image.
constexpr auto si_usage = gpu::SHARED_IMAGE_USAGE_CPU_WRITE_ONLY |
                          gpu::SHARED_IMAGE_USAGE_DISPLAY_READ;

#if BUILDFLAG(IS_CHROMEOS)
std::unique_ptr<VideoCaptureJpegDecoder> ReturnNullPtrAsJpecDecoder() {
  return nullptr;
}
#endif  // BUILDFLAG(IS_CHROMEOS)

class FakeVideoCaptureBufferHandle : public VideoCaptureBufferHandle {
 public:
  size_t mapped_size() const override { return 1024; }
  base::span<uint8_t> data() final { return {}; }
  base::span<const uint8_t> const_data() const override { return {}; }
};

class FakeVideoCaptureBufferTracker : public VideoCaptureBufferTracker {
 public:
  bool Init(const gfx::Size& dimensions,
            VideoPixelFormat format,
            const mojom::PlaneStridesPtr& strides,
            const gfx::ColorSpace& color_space) override {
    return true;
  }
  bool IsReusableForFormat(const gfx::Size& dimensions,
                           VideoPixelFormat format,
                           const mojom::PlaneStridesPtr& strides,
                           const gfx::ColorSpace& color_space) override {
    return true;
  }
  uint32_t GetMemorySizeInBytes() override { return 1024; }
  std::unique_ptr<VideoCaptureBufferHandle> GetMemoryMappedAccess() override {
    return std::make_unique<FakeVideoCaptureBufferHandle>();
  }
  base::UnsafeSharedMemoryRegion DuplicateAsUnsafeRegion() override {
    return base::UnsafeSharedMemoryRegion();
  }
  gfx::GpuMemoryBufferHandle GetGpuMemoryBufferHandle() override {
    return gfx::GpuMemoryBufferHandle();
  }
  VideoCaptureBufferType GetBufferType() override {
    return VideoCaptureBufferType::kGpuMemoryBuffer;
  }
};

class FakeVideoCaptureBufferTrackerFactory
    : public VideoCaptureBufferTrackerFactory {
 public:
  std::unique_ptr<VideoCaptureBufferTracker> CreateTracker(
      VideoCaptureBufferType buffer_type) override {
    return std::make_unique<FakeVideoCaptureBufferTracker>();
  }
  std::unique_ptr<VideoCaptureBufferTracker> CreateTrackerForExternalBuffer(
      CapturedExternalVideoBuffer buffer) override {
    return std::make_unique<FakeVideoCaptureBufferTracker>();
  }
};

template <typename T>
testing::Matcher<std::optional<T>> CreateOptionalMatcher(
    const std::optional<T>& expected) {
  if (expected.has_value()) {
    return Optional(Eq(expected.value()));
  } else {
    return Eq(std::nullopt);
  }
}

}  // namespace

// Test fixture for testing a unit consisting of an instance of
// VideoCaptureDeviceClient connected to a partly-mocked instance of
// VideoCaptureController, and an instance of VideoCaptureBufferPoolImpl
// as well as related threading glue that replicates how it is used in
// production.
class VideoCaptureDeviceClientTest : public ::testing::Test {
 public:
  void InitWithSharedMemoryBufferPool() {
    auto buffer_pool = base::MakeRefCounted<VideoCaptureBufferPoolImpl>(
        VideoCaptureBufferType::kSharedMemory, 2);
    Init(std::move(buffer_pool));
  }

  void InitWithGmbBufferPool() {
    auto buffer_pool = base::MakeRefCounted<VideoCaptureBufferPoolImpl>(
        VideoCaptureBufferType::kSharedMemory, 2,
        std::make_unique<FakeVideoCaptureBufferTrackerFactory>());
    Init(std::move(buffer_pool));
  }

  void Cleanup() {
    receiver_ = nullptr;
    device_client_.reset();
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  scoped_refptr<gpu::TestSharedImageInterface> test_sii_;
  // Must outlive `receiver_`.
  std::unique_ptr<VideoCaptureDeviceClient> device_client_;
  raw_ptr<NiceMock<MockVideoFrameReceiver>> receiver_;

 private:
  void Init(scoped_refptr<VideoCaptureBufferPoolImpl> buffer_pool) {
    auto controller = std::make_unique<NiceMock<MockVideoFrameReceiver>>();
    receiver_ = controller.get();
    test_sii_ = base::MakeRefCounted<gpu::TestSharedImageInterface>();
#if BUILDFLAG(IS_CHROMEOS)
    device_client_ = std::make_unique<VideoCaptureDeviceClient>(
        std::move(controller), buffer_pool,
        base::BindRepeating(&ReturnNullPtrAsJpecDecoder));
#else
    device_client_ = std::make_unique<VideoCaptureDeviceClient>(
        std::move(controller), buffer_pool);
#endif  // BUILDFLAG(IS_CHROMEOS)
  }
};

using ScratchpadBuffer = std::array<uint8_t, 400>;

// A small test for reference and to verify VideoCaptureDeviceClient is
// minimally functional.
TEST_F(VideoCaptureDeviceClientTest, Minimal) {
  InitWithSharedMemoryBufferPool();
  ScratchpadBuffer data = {};
  const VideoCaptureFormat kFrameFormat(gfx::Size(10, 10), 30.0f /*frame_rate*/,
                                        PIXEL_FORMAT_I420);
  const gfx::ColorSpace kColorSpace = gfx::ColorSpace::CreateREC601();
  DCHECK(device_client_.get());
  {
    InSequence s;
    const int expected_buffer_id = 0;
    EXPECT_CALL(*receiver_, OnLog(_));
    EXPECT_CALL(*receiver_, MockOnNewBufferHandle(expected_buffer_id));
    EXPECT_CALL(*receiver_,
                MockOnFrameReadyInBuffer(
                    Field(&ReadyFrameInBuffer::buffer_id, expected_buffer_id)));
  }
  device_client_->VideoCaptureDevice::Client::OnIncomingCapturedData(
      data, kFrameFormat, kColorSpace, 0 /* clockwise rotation */,
      false /* flip_y */, base::TimeTicks(), base::TimeDelta(),
      /*capture_begin_timestamp=*/std::nullopt,
      /*metadata=*/std::nullopt);

  const gfx::Size kBufferDimensions(10, 10);
  const VideoCaptureFormat kFrameFormatNV12(
      kBufferDimensions, 30.0f /*frame_rate*/, PIXEL_FORMAT_NV12);

  auto shared_image = test_sii_->CreateSharedImage(
      {viz::MultiPlaneFormat::kNV12, kBufferDimensions, gfx::ColorSpace(),
       gpu::SharedImageUsageSet(si_usage), "VideoCaptureDeviceClientTest"},
      gpu::kNullSurfaceHandle,
      gfx::BufferUsage::VEA_READ_CAMERA_AND_CPU_READ_WRITE);

  {
    InSequence s;
    const int expected_buffer_id = 0;
    EXPECT_CALL(*receiver_, OnLog(_));
    EXPECT_CALL(*receiver_,
                MockOnFrameReadyInBuffer(
                    Field(&ReadyFrameInBuffer::buffer_id, expected_buffer_id)));
    EXPECT_CALL(*receiver_, OnBufferRetired(expected_buffer_id));
  }

  device_client_->VideoCaptureDevice::Client::OnIncomingCapturedImage(
      std::move(shared_image), kFrameFormatNV12, 0 /*clockwise rotation*/,
      base::TimeTicks(), base::TimeDelta(),
      /*capture_begin_timestamp=*/std::nullopt, kFrameFormatNV12.frame_size,
      /*metadata=*/std::nullopt);

  Cleanup();
}

TEST_F(VideoCaptureDeviceClientTest,
       MetadataPassthroughOnIncomingCapturedData) {
  const std::array<std::optional<EffectInfo>, 3> kEffectVariants{
      EffectInfo{.enabled = true},
      EffectInfo{.enabled = false},
      {std::nullopt},
  };
  VideoFrameMetadata metadata;

  InitWithSharedMemoryBufferPool();
  ScratchpadBuffer data = {};
  const VideoCaptureFormat kFrameFormat(gfx::Size(10, 10), 30.0f /*frame_rate*/,
                                        PIXEL_FORMAT_I420);
  const gfx::ColorSpace kColorSpace = gfx::ColorSpace::CreateREC601();

  for (const auto& effect_variant : kEffectVariants) {
    metadata.background_blur = effect_variant;
    CHECK(device_client_.get());
    EXPECT_CALL(
        *receiver_,
        MockOnFrameReadyInBuffer(Field(
            &ReadyFrameInBuffer::frame_info,
            Pointee(Field(&mojom::VideoFrameInfo::metadata,
                          Field(&media::VideoFrameMetadata::background_blur,
                                CreateOptionalMatcher(effect_variant)))))));
    device_client_->VideoCaptureDevice::Client::OnIncomingCapturedData(
        data, kFrameFormat, kColorSpace, 0 /* clockwise rotation */,
        false /* flip_y */, base::TimeTicks(), base::TimeDelta(),
        /*capture_begin_timestamp=*/std::nullopt, metadata);
    Mock::VerifyAndClearExpectations(receiver_);
  }

  Cleanup();
}

TEST_F(VideoCaptureDeviceClientTest,
       MetadataPassthroughOnIncomingCapturedGfxBuffer) {
  const std::array<std::optional<EffectInfo>, 3> kEffectVariants{
      EffectInfo{.enabled = true},
      EffectInfo{.enabled = false},
      {std::nullopt},
  };
  VideoFrameMetadata metadata;

  InitWithSharedMemoryBufferPool();
  const gfx::Size kBufferDimensions(10, 10);
  const VideoCaptureFormat kFrameFormatNV12(
      kBufferDimensions, 30.0f /*frame_rate*/, PIXEL_FORMAT_NV12);

  for (const auto& effect_variant : kEffectVariants) {
    metadata.background_blur = effect_variant;

    auto shared_image = test_sii_->CreateSharedImage(
        {viz::MultiPlaneFormat::kNV12, kBufferDimensions, gfx::ColorSpace(),
         gpu::SharedImageUsageSet(si_usage), "VideoCaptureDeviceClientTest"},
        gpu::kNullSurfaceHandle,
        gfx::BufferUsage::VEA_READ_CAMERA_AND_CPU_READ_WRITE);

    EXPECT_CALL(
        *receiver_,
        MockOnFrameReadyInBuffer(Field(
            &ReadyFrameInBuffer::frame_info,
            Pointee(Field(&mojom::VideoFrameInfo::metadata,
                          Field(&media::VideoFrameMetadata::background_blur,
                                CreateOptionalMatcher(effect_variant)))))));
    device_client_->VideoCaptureDevice::Client::OnIncomingCapturedImage(
        std::move(shared_image), kFrameFormatNV12, 0 /*clockwise rotation*/,
        base::TimeTicks(), base::TimeDelta(),
        /*capture_begin_timestamp=*/std::nullopt, kFrameFormatNV12.frame_size,
        metadata);
    Mock::VerifyAndClearExpectations(receiver_);
  }

  Cleanup();
}

TEST_F(VideoCaptureDeviceClientTest,
       ProgressesCaptureBeginTimestampsForOnIncomingCapturedData) {
  InitWithSharedMemoryBufferPool();
  auto expected_timestamp = base::TimeTicks() + base::Seconds(66);
  EXPECT_CALL(
      *receiver_,
      MockOnFrameReadyInBuffer(Field(
          &ReadyFrameInBuffer::frame_info,
          Pointee(Field(&mojom::VideoFrameInfo::metadata,
                        Field(&media::VideoFrameMetadata::capture_begin_time,
                              Optional(expected_timestamp)))))));
  ScratchpadBuffer data = {};
  device_client_->VideoCaptureDevice::Client::OnIncomingCapturedData(
      data, VideoCaptureFormat(gfx::Size(10, 10), 30.0f, PIXEL_FORMAT_I420),
      gfx::ColorSpace::CreateREC601(), 0, false, base::TimeTicks(),
      base::TimeDelta(), expected_timestamp, /*metadata=*/std::nullopt);

  Cleanup();
}

TEST_F(VideoCaptureDeviceClientTest,
       ProgressesCaptureBeginTimestampsForOnIncomingCapturedGfxBuffer) {
  InitWithSharedMemoryBufferPool();
  auto expected_timestamp = base::TimeTicks() + base::Seconds(77);
  EXPECT_CALL(
      *receiver_,
      MockOnFrameReadyInBuffer(Field(
          &ReadyFrameInBuffer::frame_info,
          Pointee(Field(&mojom::VideoFrameInfo::metadata,
                        Field(&media::VideoFrameMetadata::capture_begin_time,
                              Optional(expected_timestamp)))))));
  auto resolution = gfx::Size(32, 32);

  auto shared_image = test_sii_->CreateSharedImage(
      {viz::MultiPlaneFormat::kNV12, resolution, gfx::ColorSpace(),
       gpu::SharedImageUsageSet(si_usage), "VideoCaptureDeviceClientTest"},
      gpu::kNullSurfaceHandle, gfx::BufferUsage::SCANOUT_CAMERA_READ_WRITE);
  device_client_->VideoCaptureDevice::Client::OnIncomingCapturedImage(
      std::move(shared_image),
      VideoCaptureFormat(resolution, 30.0f, PIXEL_FORMAT_NV12), 0,
      base::TimeTicks(), base::TimeDelta(), expected_timestamp, resolution,
      /*metadata=*/std::nullopt);

  Cleanup();
}

TEST_F(VideoCaptureDeviceClientTest,
       ProgressesCaptureBeginTimestampsForOnIncomingCapturedExternalBuffer) {
  InitWithGmbBufferPool();
  auto expected_timestamp = base::TimeTicks() + base::Seconds(88);
  EXPECT_CALL(
      *receiver_,
      MockOnFrameReadyInBuffer(Field(
          &ReadyFrameInBuffer::frame_info,
          Pointee(Field(&mojom::VideoFrameInfo::metadata,
                        Field(&media::VideoFrameMetadata::capture_begin_time,
                              Optional(expected_timestamp)))))));
  auto resolution = gfx::Size(32, 32);
  device_client_->OnIncomingCapturedExternalBuffer(
      CapturedExternalVideoBuffer(
          gfx::GpuMemoryBufferHandle(),
          VideoCaptureFormat(resolution, 30, PIXEL_FORMAT_NV12),
          gfx::ColorSpace::CreateREC601()),
      base::TimeTicks(), base::TimeDelta(), expected_timestamp,
      gfx::Rect(resolution), resolution, /*metadata=*/std::nullopt);

  Cleanup();
}

// Tests that we fail silently if no available buffers to use.
TEST_F(VideoCaptureDeviceClientTest, DropsFrameIfNoBuffer) {
  InitWithSharedMemoryBufferPool();
  ScratchpadBuffer data = {};
  const VideoCaptureFormat kFrameFormat(gfx::Size(10, 10), 30.0f /*frame_rate*/,
                                        PIXEL_FORMAT_I420);
  const gfx::ColorSpace kColorSpace = gfx::ColorSpace::CreateREC601();
  EXPECT_CALL(*receiver_, OnLog(_)).Times(1);
  // Simulate that receiver still holds |buffer_read_permission| for the first
  // two buffers when the third call to OnIncomingCapturedData comes in.
  // Since we set up the buffer pool to max out at 2 buffer, this should cause
  // |device_client_| to drop the frame.
  std::vector<std::unique_ptr<
      VideoCaptureDevice::Client::Buffer::ScopedAccessPermission>>
      read_permission;
  EXPECT_CALL(*receiver_, MockOnFrameReadyInBuffer)
      .Times(2)
      .WillRepeatedly([&read_permission](ReadyFrameInBuffer frame) {
        read_permission.push_back(std::move(frame.buffer_read_permission));
      });
  // Pass three frames. The third will be dropped.
  device_client_->VideoCaptureDevice::Client::OnIncomingCapturedData(
      data, kFrameFormat, kColorSpace, 0 /* clockwise rotation */,
      false /* flip_y */, base::TimeTicks(), base::TimeDelta(),
      /*capture_begin_timestamp=*/std::nullopt,
      /*metadata=*/std::nullopt);
  device_client_->VideoCaptureDevice::Client::OnIncomingCapturedData(
      data, kFrameFormat, kColorSpace, 0 /* clockwise rotation */,
      false /* flip_y */, base::TimeTicks(), base::TimeDelta(),
      /*capture_begin_timestamp=*/std::nullopt,
      /*metadata=*/std::nullopt);
  device_client_->VideoCaptureDevice::Client::OnIncomingCapturedData(
      data, kFrameFormat, kColorSpace, 0 /* clockwise rotation */,
      false /* flip_y */, base::TimeTicks(), base::TimeDelta(),
      /*capture_begin_timestamp=*/std::nullopt,
      /*metadata=*/std::nullopt);
  Mock::VerifyAndClearExpectations(receiver_);

  Cleanup();
}

// Tests that buffer-based capture API accepts some memory-backed pixel formats.
TEST_F(VideoCaptureDeviceClientTest, DataCaptureGoodPixelFormats) {
  InitWithSharedMemoryBufferPool();
  // The usual ReserveOutputBuffer() -> OnIncomingCapturedVideoFrame() cannot
  // be used since it does not accept all pixel formats. The memory backed
  // buffer OnIncomingCapturedData() is used instead, with a dummy scratchpad
  // buffer.
  ScratchpadBuffer data = {};
  const gfx::Size kCaptureResolution(10, 10);
  ASSERT_GE(data.size(), kCaptureResolution.GetArea() * 4u)
      << "Scratchpad is too small to hold the largest pixel format (ARGB).";

  VideoCaptureParams params;
  params.requested_format =
      VideoCaptureFormat(kCaptureResolution, 30.0f, PIXEL_FORMAT_UNKNOWN);

  // Only use the VideoPixelFormats that we know supported. Do not add
  // PIXEL_FORMAT_MJPEG since it would need a real JPEG header.
  const VideoPixelFormat kSupportedFormats[] = {
    PIXEL_FORMAT_I420,
    PIXEL_FORMAT_YV12,
    PIXEL_FORMAT_NV12,
    PIXEL_FORMAT_NV21,
    PIXEL_FORMAT_YUY2,
    PIXEL_FORMAT_UYVY,
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
    PIXEL_FORMAT_RGB24,
#endif
    PIXEL_FORMAT_ARGB,
    PIXEL_FORMAT_Y16,
  };
  const gfx::ColorSpace kColorSpace = gfx::ColorSpace::CreateSRGB();

  for (VideoPixelFormat format : kSupportedFormats) {
    params.requested_format.pixel_format = format;

    EXPECT_CALL(*receiver_, OnLog(_)).Times(1);
    EXPECT_CALL(*receiver_, MockOnFrameReadyInBuffer).Times(1);
    device_client_->VideoCaptureDevice::Client::OnIncomingCapturedData(
        data, params.requested_format, kColorSpace, 0 /* clockwise_rotation */,
        false /* flip_y */, base::TimeTicks(), base::TimeDelta(),
        /*capture_begin_timestamp=*/std::nullopt,
        /*metadata=*/std::nullopt);
    Mock::VerifyAndClearExpectations(receiver_);
  }

  Cleanup();
}

// Test that we receive the expected resolution for a given captured frame
// resolution and rotation. Odd resolutions are also cropped.
TEST_F(VideoCaptureDeviceClientTest, CheckRotationsAndCrops) {
  InitWithSharedMemoryBufferPool();
  const struct SizeAndRotation {
    gfx::Size input_resolution;
    int rotation;
    gfx::Size output_resolution;
  } kSizeAndRotations[] = {{{6, 4}, 0, {6, 4}},   {{6, 4}, 90, {4, 6}},
                           {{6, 4}, 180, {6, 4}}, {{6, 4}, 270, {4, 6}},
                           {{7, 4}, 0, {6, 4}},   {{7, 4}, 90, {4, 6}},
                           {{7, 4}, 180, {6, 4}}, {{7, 4}, 270, {4, 6}}};

  // The usual ReserveOutputBuffer() -> OnIncomingCapturedVideoFrame() cannot
  // be used since it does not resolve rotations or crops. The memory backed
  // buffer OnIncomingCapturedData() is used instead, with a dummy scratchpad
  // buffer.
  ScratchpadBuffer data = {};

  EXPECT_CALL(*receiver_, OnLog(_)).Times(1);

  VideoCaptureParams params;
  for (const auto& size_and_rotation : kSizeAndRotations) {
    ASSERT_GE(data.size(), size_and_rotation.input_resolution.GetArea() * 4u)
        << "Scratchpad is too small to hold the largest pixel format (ARGB).";
    params.requested_format = VideoCaptureFormat(
        size_and_rotation.input_resolution, 30.0f, PIXEL_FORMAT_ARGB);
    gfx::Size coded_size;
    EXPECT_CALL(*receiver_, MockOnFrameReadyInBuffer)
        .Times(1)
        .WillOnce([&coded_size](ReadyFrameInBuffer frame) {
          coded_size = frame.frame_info->coded_size;
        });
    device_client_->VideoCaptureDevice::Client::OnIncomingCapturedData(
        data, params.requested_format, gfx::ColorSpace(),
        size_and_rotation.rotation, false /* flip_y */, base::TimeTicks(),
        base::TimeDelta(),
        /*capture_begin_timestamp=*/std::nullopt,
        /*metadata=*/std::nullopt);

    EXPECT_EQ(coded_size.width(), size_and_rotation.output_resolution.width());
    EXPECT_EQ(coded_size.height(),
              size_and_rotation.output_resolution.height());

    Mock::VerifyAndClearExpectations(receiver_);
  }

  SizeAndRotation kSizeAndRotationsNV12[] = {{{6, 4}, 0, {6, 4}},
                                             {{6, 4}, 90, {4, 6}},
                                             {{6, 4}, 180, {6, 4}},
                                             {{6, 4}, 270, {4, 6}}};
  EXPECT_CALL(*receiver_, OnLog(_)).Times(1);

  for (const auto& size_and_rotation : kSizeAndRotationsNV12) {
    params.requested_format = VideoCaptureFormat(
        size_and_rotation.input_resolution, 30.0f, PIXEL_FORMAT_NV12);
    auto shared_image = test_sii_->CreateSharedImage(
        {viz::MultiPlaneFormat::kNV12, size_and_rotation.input_resolution,
         gfx::ColorSpace(), gpu::SharedImageUsageSet(si_usage),
         "VideoCaptureDeviceClientTest"},
        gpu::kNullSurfaceHandle, gfx::BufferUsage::SCANOUT_CAMERA_READ_WRITE);

    gfx::Size coded_size;
    EXPECT_CALL(*receiver_, MockOnFrameReadyInBuffer)
        .Times(1)
        .WillOnce([&coded_size](ReadyFrameInBuffer frame) {
          coded_size = frame.frame_info->coded_size;
        });
    device_client_->VideoCaptureDevice::Client::OnIncomingCapturedImage(
        std::move(shared_image), params.requested_format,
        size_and_rotation.rotation, base::TimeTicks(), base::TimeDelta(),
        /*capture_begin_timestamp=*/std::nullopt,
        params.requested_format.frame_size,
        /*metadata=*/std::nullopt);

    EXPECT_EQ(coded_size.width(), size_and_rotation.output_resolution.width());
    EXPECT_EQ(coded_size.height(),
              size_and_rotation.output_resolution.height());

    Mock::VerifyAndClearExpectations(receiver_);
  }

  Cleanup();
}

// Verifies that RGB frames converted to I420 via libyuv preserve sRGB
// primaries/transfer (rather than Rec601/SMPTE170M primaries) when no input
// color space is specified, and preserve an explicit RGB color space when one
// is provided.
TEST_F(VideoCaptureDeviceClientTest, RgbToI420PreservesRgbPrimaries) {
  InitWithSharedMemoryBufferPool();
  ScratchpadBuffer data = {};
  const VideoCaptureFormat kArgbFormat(gfx::Size(10, 10), 30.0f,
                                       PIXEL_FORMAT_ARGB);

  const gfx::ColorSpace kExpectedSrgbI601 =
      gfx::ColorSpace::CreateSRGB().GetWithMatrixAndRange(
          gfx::ColorSpace::MatrixID::SMPTE170M,
          gfx::ColorSpace::RangeID::LIMITED);
  EXPECT_CALL(*receiver_, OnLog(_)).Times(1);
  EXPECT_CALL(*receiver_, MockOnFrameReadyInBuffer(Field(
                              &ReadyFrameInBuffer::frame_info,
                              Pointee(Field(&mojom::VideoFrameInfo::color_space,
                                            Eq(kExpectedSrgbI601))))));
  device_client_->VideoCaptureDevice::Client::OnIncomingCapturedData(
      data, kArgbFormat, gfx::ColorSpace(), 0 /* clockwise_rotation */,
      false /* flip_y */, base::TimeTicks(), base::TimeDelta(),
      /*capture_begin_timestamp=*/std::nullopt, /*metadata=*/std::nullopt);
  Mock::VerifyAndClearExpectations(receiver_);

  const gfx::ColorSpace kDisplayP3 = gfx::ColorSpace::CreateDisplayP3D65();
  const gfx::ColorSpace kExpectedP3I601 = kDisplayP3.GetWithMatrixAndRange(
      gfx::ColorSpace::MatrixID::SMPTE170M, gfx::ColorSpace::RangeID::LIMITED);
  EXPECT_CALL(*receiver_, MockOnFrameReadyInBuffer(Field(
                              &ReadyFrameInBuffer::frame_info,
                              Pointee(Field(&mojom::VideoFrameInfo::color_space,
                                            Eq(kExpectedP3I601))))));
  device_client_->VideoCaptureDevice::Client::OnIncomingCapturedData(
      data, kArgbFormat, kDisplayP3, 0 /* clockwise_rotation */,
      false /* flip_y */, base::TimeTicks(), base::TimeDelta(),
      /*capture_begin_timestamp=*/std::nullopt, /*metadata=*/std::nullopt);
  Mock::VerifyAndClearExpectations(receiver_);

  const VideoCaptureFormat kBgraFormat(gfx::Size(10, 10), 30.0f,
                                       PIXEL_FORMAT_BGRA);
  EXPECT_CALL(*receiver_, OnLog(_)).Times(1);
  EXPECT_CALL(*receiver_, MockOnFrameReadyInBuffer(Field(
                              &ReadyFrameInBuffer::frame_info,
                              Pointee(Field(&mojom::VideoFrameInfo::color_space,
                                            Eq(kExpectedSrgbI601))))));
  device_client_->VideoCaptureDevice::Client::OnIncomingCapturedData(
      data, kBgraFormat, gfx::ColorSpace(), 0 /* clockwise_rotation */,
      false /* flip_y */, base::TimeTicks(), base::TimeDelta(),
      /*capture_begin_timestamp=*/std::nullopt, /*metadata=*/std::nullopt);
  Mock::VerifyAndClearExpectations(receiver_);

  Cleanup();
}

}  // namespace media
