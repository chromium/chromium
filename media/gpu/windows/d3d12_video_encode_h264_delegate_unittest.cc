// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/gpu/windows/d3d12_video_encode_h264_delegate.h"

#include <algorithm>
#include <array>
#include <optional>
#include <utility>
#include <vector>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/strings/stringprintf.h"
#include "media/base/media_switches.h"
#include "media/base/win/d3d12_mocks.h"
#include "media/base/win/d3d12_video_mocks.h"
#include "media/gpu/windows/d3d12_video_encode_delegate_unittest.h"
#include "media/gpu/windows/mf_video_encoder_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/rect.h"

using testing::_;
using testing::Mock;
using testing::NiceMock;
using testing::Return;

namespace media {

class D3D12VideoEncodeH264ReferenceFrameManagerTest : public ::testing::Test {
 protected:
  void SetUp() override { device_ = MakeComPtr<NiceMock<D3D12DeviceMock>>(); }

  Microsoft::WRL::ComPtr<D3D12DeviceMock> device_;
};

class D3D12VideoEncodeH264DelegateTest
    : public D3D12VideoEncodeDelegateTestBase {
 protected:
  void SetUp() override {
    device_ = MakeComPtr<NiceMock<D3D12DeviceMock>>();
    video_device3_ = MakeComPtr<NiceMock<D3D12VideoDevice3Mock>>();
    ON_CALL(*video_device3_.Get(), QueryInterface(IID_ID3D12Device, _))
        .WillByDefault(SetComPointeeAndReturnOk<1>(device_.Get()));
    ON_CALL(*video_device3_.Get(), QueryInterface(IID_ID3D12VideoDevice1, _))
        .WillByDefault(SetComPointeeAndReturnOk<1>(video_device3_.Get()));
    ON_CALL(*video_device3_.Get(), CheckFeatureSupport)
        .WillByDefault([](D3D12_FEATURE_VIDEO feature, void*, UINT) {
          EXPECT_TRUE(false) << "Unexpected feature: " << feature;
          return E_INVALIDARG;
        });
    ON_CALL(
        *video_device3_.Get(),
        CheckFeatureSupport(
            D3D12_FEATURE_VIDEO_ENCODER_CODEC_PICTURE_CONTROL_SUPPORT, _, _))
        .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT size) {
          EXPECT_EQ(
              size,
              sizeof(
                  D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC_PICTURE_CONTROL_SUPPORT));
          if (size !=
              sizeof(
                  D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC_PICTURE_CONTROL_SUPPORT)) {
            return E_INVALIDARG;
          }
          auto* picture_control = static_cast<
              D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC_PICTURE_CONTROL_SUPPORT*>(
              data);
          EXPECT_EQ(picture_control->Codec, D3D12_VIDEO_ENCODER_CODEC_H264);
          picture_control->IsSupported =
              picture_control->Codec == D3D12_VIDEO_ENCODER_CODEC_H264;
          EXPECT_EQ(
              picture_control->PictureSupport.DataSize,
              sizeof(D3D12_VIDEO_ENCODER_CODEC_PICTURE_CONTROL_SUPPORT_H264));
          if (picture_control->PictureSupport.DataSize !=
              sizeof(D3D12_VIDEO_ENCODER_CODEC_PICTURE_CONTROL_SUPPORT_H264)) {
            return E_INVALIDARG;
          }
          picture_control->PictureSupport.pH264Support->MaxLongTermReferences =
              15;
          picture_control->PictureSupport.pH264Support->MaxL0ReferencesForP = 3;
          picture_control->PictureSupport.pH264Support->MaxDPBCapacity = 16;
          return S_OK;
        });
    ON_CALL(*video_device3_.Get(),
            CheckFeatureSupport(D3D12_FEATURE_VIDEO_ENCODER_CODEC, _, _))
        .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT size) {
          EXPECT_EQ(size, sizeof(D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC));
          if (size != sizeof(D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC)) {
            return E_INVALIDARG;
          }
          auto* codec =
              static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC*>(data);
          EXPECT_EQ(codec->Codec, D3D12_VIDEO_ENCODER_CODEC_H264);
          codec->IsSupported = codec->Codec == D3D12_VIDEO_ENCODER_CODEC_H264;
          return S_OK;
        });
    ON_CALL(
        *video_device3_.Get(),
        CheckFeatureSupport(D3D12_FEATURE_VIDEO_ENCODER_PROFILE_LEVEL, _, _))
        .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT size) {
          EXPECT_EQ(size,
                    sizeof(D3D12_FEATURE_DATA_VIDEO_ENCODER_PROFILE_LEVEL));
          if (size != sizeof(D3D12_FEATURE_DATA_VIDEO_ENCODER_PROFILE_LEVEL)) {
            return E_INVALIDARG;
          }
          auto* profile_level =
              static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_PROFILE_LEVEL*>(
                  data);
          EXPECT_EQ(profile_level->Codec, D3D12_VIDEO_ENCODER_CODEC_H264);
          EXPECT_EQ(profile_level->MinSupportedLevel.DataSize,
                    sizeof(D3D12_VIDEO_ENCODER_LEVELS_H264));
          EXPECT_EQ(profile_level->MaxSupportedLevel.DataSize,
                    sizeof(D3D12_VIDEO_ENCODER_LEVELS_H264));
          if (profile_level->MinSupportedLevel.DataSize !=
                  sizeof(D3D12_VIDEO_ENCODER_LEVELS_H264) ||
              profile_level->MaxSupportedLevel.DataSize !=
                  sizeof(D3D12_VIDEO_ENCODER_LEVELS_H264)) {
            return E_INVALIDARG;
          }
          profile_level->IsSupported =
              profile_level->Codec == D3D12_VIDEO_ENCODER_CODEC_H264;
          *profile_level->MinSupportedLevel.pH264LevelSetting =
              D3D12_VIDEO_ENCODER_LEVELS_H264_1;
          *profile_level->MaxSupportedLevel.pH264LevelSetting = kMaxLevel;
          return S_OK;
        });
    ON_CALL(*video_device3_.Get(),
            CheckFeatureSupport(
                D3D12_FEATURE_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT, _, _))
        .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT size) {
          EXPECT_EQ(
              size,
              sizeof(
                  D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT));
          if (size !=
              sizeof(
                  D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT)) {
            return E_INVALIDARG;
          }
          auto* config = static_cast<
              D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT*>(
              data);
          EXPECT_EQ(config->Codec, D3D12_VIDEO_ENCODER_CODEC_H264);
          config->IsSupported = config->Codec == D3D12_VIDEO_ENCODER_CODEC_H264;
          EXPECT_EQ(
              config->CodecSupportLimits.DataSize,
              sizeof(D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_H264));
          if (config->CodecSupportLimits.DataSize !=
              sizeof(D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_H264)) {
            return E_INVALIDARG;
          }
          config->CodecSupportLimits.pH264Support->SupportFlags =
              D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_H264_FLAG_NONE;
          config->CodecSupportLimits.pH264Support
              ->DisableDeblockingFilterSupportedModes =
              D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_SLICES_DEBLOCKING_MODE_FLAG_NONE;
          return S_OK;
        });
    ON_CALL(*video_device3_.Get(),
            CheckFeatureSupport(D3D12_FEATURE_VIDEO_ENCODER_SUPPORT, _, _))
        .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT size) {
          EXPECT_EQ(size, sizeof(D3D12_FEATURE_DATA_VIDEO_ENCODER_SUPPORT));
          if (size != sizeof(D3D12_FEATURE_DATA_VIDEO_ENCODER_SUPPORT)) {
            return E_INVALIDARG;
          }
          auto* support =
              static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_SUPPORT*>(data);
          if (support->SuggestedProfile.DataSize !=
                  sizeof(D3D12_VIDEO_ENCODER_PROFILE_H264) ||
              support->SuggestedLevel.DataSize !=
                  sizeof(D3D12_VIDEO_ENCODER_LEVELS_H264)) {
            return E_INVALIDARG;
          }
          EXPECT_EQ(support->Codec, D3D12_VIDEO_ENCODER_CODEC_H264);
          EXPECT_TRUE(support->InputFormat == DXGI_FORMAT_NV12 ||
                      support->InputFormat == DXGI_FORMAT_P010);
          support->SupportFlags =
              support->Codec == D3D12_VIDEO_ENCODER_CODEC_H264
                  ? D3D12_VIDEO_ENCODER_SUPPORT_FLAG_GENERAL_SUPPORT_OK |
                        D3D12_VIDEO_ENCODER_SUPPORT_FLAG_RECONSTRUCTED_FRAMES_REQUIRE_TEXTURE_ARRAYS
                  : D3D12_VIDEO_ENCODER_SUPPORT_FLAG_NONE;
          support->ValidationFlags =
              support->Codec != D3D12_VIDEO_ENCODER_CODEC_H264
                  ? D3D12_VIDEO_ENCODER_VALIDATION_FLAG_CODEC_NOT_SUPPORTED
                  : D3D12_VIDEO_ENCODER_VALIDATION_FLAG_NONE;
          *support->SuggestedProfile.pH264Profile =
              D3D12_VIDEO_ENCODER_PROFILE_H264_MAIN;
          *support->SuggestedLevel.pH264LevelSetting = kMaxLevel;
          return S_OK;
        });

    CreateEncoderDelegate();
  }

  void CreateEncoderDelegate() override {
    gpu::GpuDriverBugWorkarounds gpu_workarounds{};
    gpu_workarounds.disable_d3d12_h264_encoder_non_reference_frames = true;
    encoder_delegate_ = std::make_unique<D3D12VideoEncodeH264Delegate>(
        video_device3_, gpu_workarounds);
    encoder_delegate_->SetFactoriesForTesting(
        base::BindRepeating(&CreateVideoEncoderWrapper),
        base::BindRepeating(&CreateVideoProcessorWrapper));
  }

  static constexpr D3D12_VIDEO_ENCODER_LEVELS_H264 kMaxLevel =
      D3D12_VIDEO_ENCODER_LEVELS_H264_31;
  Microsoft::WRL::ComPtr<D3D12DeviceMock> device_;
  Microsoft::WRL::ComPtr<D3D12VideoDevice3Mock> video_device3_;
};

TEST_F(D3D12VideoEncodeH264ReferenceFrameManagerTest,
       ProcessMemoryManagementControlOperation) {
  // Initialization
  D3D12VideoEncodeH264ReferenceFrameManager reference_manager;
  ASSERT_TRUE(reference_manager.InitializeTextureResources(
      device_.Get(), {1280, 720}, DXGI_FORMAT_NV12, 4, true));
  EXPECT_EQ(reference_manager.GetMaxLongTermFrameIndexPlus1(), 0u);
  EXPECT_EQ(reference_manager.GetLongTermReferenceFrameResourceId(0),
            std::nullopt);
  EXPECT_EQ(reference_manager.ToReferencePictureDescriptors().size(), 0u);

  // IDR frame #0 with adaptive_ref_pic_marking_mode_flag = true
  D3D12_VIDEO_ENCODER_PICTURE_CONTROL_CODEC_DATA_H264 pic_params0{
      .FrameType = D3D12_VIDEO_ENCODER_FRAME_TYPE_H264_IDR_FRAME,
      .PictureOrderCountNumber = 0,
      .FrameDecodingOrderNumber = 0,
      .adaptive_ref_pic_marking_mode_flag = true,
  };
  reference_manager.ProcessMemoryManagementControlOperation(pic_params0);
  EXPECT_EQ(reference_manager.GetMaxLongTermFrameIndexPlus1(), 1u);
  EXPECT_NE(reference_manager.GetLongTermReferenceFrameResourceId(0),
            std::nullopt);
  base::span<D3D12_VIDEO_ENCODER_REFERENCE_PICTURE_DESCRIPTOR_H264>
      descriptors = reference_manager.ToReferencePictureDescriptors();
  ASSERT_EQ(descriptors.size(), 1u);
  EXPECT_TRUE(descriptors[0].IsLongTermReference);
  EXPECT_EQ(descriptors[0].LongTermPictureIdx, 0u);
  EXPECT_EQ(descriptors[0].ReconstructedPictureResourceIndex, 0u);
  EXPECT_EQ(descriptors[0].PictureOrderCountNumber,
            pic_params0.PictureOrderCountNumber);
  EXPECT_EQ(descriptors[0].FrameDecodingOrderNumber,
            pic_params0.FrameDecodingOrderNumber);

  // P frame #1 with mmco 4 and 6
  D3D12_VIDEO_ENCODER_PICTURE_CONTROL_CODEC_DATA_H264_REFERENCE_PICTURE_MARKING_OPERATION
  mmco1[] = {
      {.memory_management_control_operation = 4,
       .max_long_term_frame_idx_plus1 = 2},
      {.memory_management_control_operation = 6, .long_term_frame_idx = 1},
      {.memory_management_control_operation = 0},
  };
  D3D12_VIDEO_ENCODER_PICTURE_CONTROL_CODEC_DATA_H264 pic_params1{
      .FrameType = D3D12_VIDEO_ENCODER_FRAME_TYPE_H264_P_FRAME,
      .PictureOrderCountNumber = 2,
      .FrameDecodingOrderNumber = 1,
      .adaptive_ref_pic_marking_mode_flag = true,
      .RefPicMarkingOperationsCommandsCount = std::size(mmco1),
      .pRefPicMarkingOperationsCommands = mmco1,
  };
  reference_manager.ProcessMemoryManagementControlOperation(pic_params1);
  EXPECT_EQ(reference_manager.GetMaxLongTermFrameIndexPlus1(), 2u);
  EXPECT_NE(reference_manager.GetLongTermReferenceFrameResourceId(1),
            std::nullopt);
  descriptors = reference_manager.ToReferencePictureDescriptors();
  ASSERT_EQ(descriptors.size(), 2u);
  EXPECT_TRUE(descriptors[1].IsLongTermReference);
  EXPECT_EQ(descriptors[1].LongTermPictureIdx, 1u);
  EXPECT_EQ(descriptors[1].ReconstructedPictureResourceIndex, 1u);
  EXPECT_EQ(descriptors[1].PictureOrderCountNumber,
            pic_params1.PictureOrderCountNumber);
  EXPECT_EQ(descriptors[1].FrameDecodingOrderNumber,
            pic_params1.FrameDecodingOrderNumber);

  // P frame #2 with mmco 2
  D3D12_VIDEO_ENCODER_PICTURE_CONTROL_CODEC_DATA_H264_REFERENCE_PICTURE_MARKING_OPERATION
  mmco2[] = {
      {.memory_management_control_operation = 2, .long_term_pic_num = 0},
      {.memory_management_control_operation = 0},
  };
  D3D12_VIDEO_ENCODER_PICTURE_CONTROL_CODEC_DATA_H264 pic_params2{
      .FrameType = D3D12_VIDEO_ENCODER_FRAME_TYPE_H264_P_FRAME,
      .PictureOrderCountNumber = 4,
      .FrameDecodingOrderNumber = 2,
      .adaptive_ref_pic_marking_mode_flag = true,
      .RefPicMarkingOperationsCommandsCount = std::size(mmco2),
      .pRefPicMarkingOperationsCommands = mmco2,
  };
  reference_manager.ProcessMemoryManagementControlOperation(pic_params2);
  EXPECT_EQ(reference_manager.GetMaxLongTermFrameIndexPlus1(), 2u);
  EXPECT_EQ(reference_manager.GetLongTermReferenceFrameResourceId(0),
            std::nullopt);
  descriptors = reference_manager.ToReferencePictureDescriptors();
  ASSERT_EQ(descriptors.size(), 1u);
  EXPECT_EQ(descriptors[0].LongTermPictureIdx, 1u);
  EXPECT_EQ(descriptors[0].ReconstructedPictureResourceIndex, 0u);
  EXPECT_EQ(descriptors[0].PictureOrderCountNumber,
            pic_params1.PictureOrderCountNumber);
  EXPECT_EQ(descriptors[0].FrameDecodingOrderNumber,
            pic_params1.FrameDecodingOrderNumber);

  // P frame #3 with mmco 5
  D3D12_VIDEO_ENCODER_PICTURE_CONTROL_CODEC_DATA_H264_REFERENCE_PICTURE_MARKING_OPERATION
  mmco3[] = {
      {.memory_management_control_operation = 5},
      {.memory_management_control_operation = 0},
  };
  D3D12_VIDEO_ENCODER_PICTURE_CONTROL_CODEC_DATA_H264 pic_params3{
      .FrameType = D3D12_VIDEO_ENCODER_FRAME_TYPE_H264_P_FRAME,
      .PictureOrderCountNumber = 6,
      .FrameDecodingOrderNumber = 3,
      .adaptive_ref_pic_marking_mode_flag = true,
      .RefPicMarkingOperationsCommandsCount = std::size(mmco3),
      .pRefPicMarkingOperationsCommands = mmco3,
  };
  reference_manager.ProcessMemoryManagementControlOperation(pic_params3);
  EXPECT_EQ(reference_manager.GetMaxLongTermFrameIndexPlus1(), 0u);
  EXPECT_EQ(reference_manager.GetLongTermReferenceFrameResourceId(1),
            std::nullopt);
  descriptors = reference_manager.ToReferencePictureDescriptors();
  EXPECT_EQ(descriptors.size(), 0u);
}

TEST_F(D3D12VideoEncodeH264DelegateTest, UnsupportedCodec) {
  ON_CALL(*video_device3_.Get(),
          CheckFeatureSupport(D3D12_FEATURE_VIDEO_ENCODER_CODEC, _, _))
      .WillByDefault(Return(S_OK));  // Not setting |IsSupported| flag.
  EXPECT_EQ(encoder_delegate_->Initialize(GetDefaultH264Config()).code(),
            EncoderStatus::Codes::kEncoderUnsupportedCodec);
}

TEST_F(D3D12VideoEncodeH264DelegateTest, UnsupportedProfile) {
  VideoEncodeAccelerator::Config config = GetDefaultH264Config();
  config.output_profile = H264PROFILE_HIGH422PROFILE;
  EXPECT_EQ(encoder_delegate_->Initialize(config).code(),
            EncoderStatus::Codes::kEncoderUnsupportedProfile);
}

TEST_F(D3D12VideoEncodeH264DelegateTest, UnsupportedLevel) {
  VideoEncodeAccelerator::Config config = GetDefaultH264Config();
  config.h264_output_level = H264SPS::H264LevelIDC::kLevelIDC4p2;
  EXPECT_EQ(encoder_delegate_->Initialize(config).code(),
            EncoderStatus::Codes::kEncoderUnsupportedConfig);
}

TEST_F(D3D12VideoEncodeH264DelegateTest, EncodeFrame) {
  VideoEncodeAccelerator::Config config = GetDefaultH264Config();
  ASSERT_TRUE(encoder_delegate_->Initialize(config).is_ok());

  auto input_frame =
      CreateResource(config.input_visible_size, config.input_format);
  constexpr size_t kBufferSize = 1024;
  constexpr size_t kStreamSize = 512;
  auto shared_memory = base::UnsafeSharedMemoryRegion::Create(kBufferSize);
  BitstreamBuffer bitstream_buffer(0, shared_memory.Duplicate(), kBufferSize);
  EXPECT_CALL(*GetVideoEncoderWrapper(), GetEncoderOutputMetadata())
      .WillOnce(Return(GetEncoderOutputMetadataResourceMap(kStreamSize)));
  bool is_key_frame;
  EXPECT_CALL(*GetVideoEncoderWrapper(), Encode)
      .WillOnce([&](const D3D12_VIDEO_ENCODER_ENCODEFRAME_INPUT_ARGUMENTS&
                        input_arguments,
                    const D3D12_VIDEO_ENCODER_RECONSTRUCTED_PICTURE&) {
        if (input_arguments.PictureControlDesc.PictureControlCodecData
                .DataSize !=
            sizeof(D3D12_VIDEO_ENCODER_PICTURE_CONTROL_CODEC_DATA_H264)) {
          return EncoderStatus::Codes::kSystemAPICallError;
        }
        is_key_frame = input_arguments.PictureControlDesc
                           .PictureControlCodecData.pH264PicData->FrameType ==
                       D3D12_VIDEO_ENCODER_FRAME_TYPE_H264_IDR_FRAME;
        return EncoderStatus::Codes::kOk;
      });
  auto result_or_error = encoder_delegate_->Encode(
      input_frame, gfx::Rect(config.input_visible_size),
      gfx::ColorSpace::CreateSRGB(), bitstream_buffer,
      VideoEncoder::EncodeOptions());
  ASSERT_TRUE(result_or_error.has_value());

  BitstreamBufferMetadata metadata =
      std::move(result_or_error).value().metadata;
  EXPECT_EQ(metadata.key_frame, is_key_frame);
  if (encoder_delegate_->ReportsAverageQp()) {
    EXPECT_GE(metadata.qp, 0);
    EXPECT_LE(metadata.qp, kH26xMaxQp);
  } else {
    EXPECT_EQ(metadata.qp, -1);
  }

  // Make sure we have written h264 SPS/PPS headers.
  ASSERT_GT(metadata.payload_size_bytes, kStreamSize);
  ASSERT_LE(metadata.payload_size_bytes, kBufferSize);
  H264Parser parser;
  base::WritableSharedMemoryMapping map = shared_memory.Map();
  parser.SetStream(map.data(), map.size());
  H264NALU nalu;
  ASSERT_EQ(parser.AdvanceToNextNALU(&nalu), H264Parser::Result::kOk);
  EXPECT_EQ(nalu.nal_unit_type, H264NALU::kSPS);
  ASSERT_EQ(parser.AdvanceToNextNALU(&nalu), H264Parser::Result::kOk);
  EXPECT_EQ(nalu.nal_unit_type, H264NALU::kPPS);
}

TEST_F(D3D12VideoEncodeH264DelegateTest, EncodeKeyFrameSignalsVideoSignalType) {
  VideoEncodeAccelerator::Config config = GetDefaultH264Config();
  ASSERT_TRUE(encoder_delegate_->Initialize(config).is_ok());

  struct ColourDescription {
    int colour_primaries;
    int transfer_characteristics;
    int matrix_coefficients;
  };
  struct TestCase {
    const char* name;
    gfx::ColorSpace color_space;
    bool video_full_range_flag;
    std::optional<ColourDescription> colour_description;
  };
  const TestCase kTestCases[] = {
      // RGB input is converted to BT.709 YUV and keeps its full range.
      {"SRGB", gfx::ColorSpace::CreateSRGB(), true,
       ColourDescription{1, 13, 1}},
      {"REC709", gfx::ColorSpace::CreateREC709(), false,
       ColourDescription{1, 1, 1}},
      // Primaries without an H.264 code point are signalled as unspecified.
      {"AdobeRGBPrimaries",
       gfx::ColorSpace(gfx::ColorSpace::PrimaryID::ADOBE_RGB,
                       gfx::ColorSpace::TransferID::SRGB,
                       gfx::ColorSpace::MatrixID::BT709,
                       gfx::ColorSpace::RangeID::LIMITED),
       false, ColourDescription{2, 13, 1}},
      // Nothing here has a 4:2:0 H.264 code point, but full range must still
      // be signalled.
      {"FullRangeWithoutColourDescription",
       gfx::ColorSpace(gfx::ColorSpace::PrimaryID::ADOBE_RGB,
                       gfx::ColorSpace::TransferID::GAMMA24,
                       gfx::ColorSpace::MatrixID::GBR,
                       gfx::ColorSpace::RangeID::FULL),
       true, std::nullopt},
      {"Invalid", gfx::ColorSpace(), false, std::nullopt},
  };

  auto input_frame =
      CreateResource(config.input_visible_size, config.input_format);
  constexpr size_t kBufferSize = 1024;
  constexpr size_t kStreamSize = 512;
  EXPECT_CALL(*GetVideoEncoderWrapper(), GetEncoderOutputMetadata)
      .WillRepeatedly(
          [&] { return GetEncoderOutputMetadataResourceMap(kStreamSize); });
  for (const TestCase& test_case : kTestCases) {
    SCOPED_TRACE(test_case.name);
    auto shared_memory = base::UnsafeSharedMemoryRegion::Create(kBufferSize);
    BitstreamBuffer bitstream_buffer(0, shared_memory.Duplicate(), kBufferSize);
    VideoEncoder::EncodeOptions encode_opts;
    encode_opts.key_frame = true;
    auto result_or_error = encoder_delegate_->Encode(
        input_frame, gfx::Rect(config.input_visible_size),
        test_case.color_space, bitstream_buffer, encode_opts);
    ASSERT_TRUE(result_or_error.has_value());

    H264Parser parser;
    base::WritableSharedMemoryMapping map = shared_memory.Map();
    parser.SetStream(map.data(), map.size());
    H264NALU nalu;
    ASSERT_EQ(parser.AdvanceToNextNALU(&nalu), H264Parser::Result::kOk);
    ASSERT_EQ(nalu.nal_unit_type, H264NALU::kSPS);
    int sps_id;
    ASSERT_EQ(parser.ParseSPS(&sps_id), H264Parser::Result::kOk);
    const H264SPS* sps = parser.GetSPS(sps_id);
    ASSERT_TRUE(sps);

    const bool video_signal_type_present =
        test_case.video_full_range_flag ||
        test_case.colour_description.has_value();
    EXPECT_EQ(sps->vui_parameters_present_flag, video_signal_type_present);
    EXPECT_EQ(sps->video_signal_type_present_flag, video_signal_type_present);
    EXPECT_EQ(sps->video_full_range_flag, test_case.video_full_range_flag);
    EXPECT_EQ(sps->colour_description_present_flag,
              test_case.colour_description.has_value());
    if (test_case.colour_description) {
      EXPECT_EQ(sps->colour_primaries,
                test_case.colour_description->colour_primaries);
      EXPECT_EQ(sps->transfer_characteristics,
                test_case.colour_description->transfer_characteristics);
      EXPECT_EQ(sps->matrix_coefficients,
                test_case.colour_description->matrix_coefficients);
    }
  }
}

TEST_F(D3D12VideoEncodeH264DelegateTest, EncodeFramesAndVerifyKeyFrameFlag) {
  VideoEncodeAccelerator::Config config = GetDefaultH264Config();
  config.gop_length = 5;
  ASSERT_TRUE(encoder_delegate_->Initialize(config).is_ok());

  auto input_frame =
      CreateResource(config.input_visible_size, config.input_format);
  constexpr size_t kBufferSize = 1024;
  constexpr size_t kStreamSize = 512;
  auto shared_memory = base::UnsafeSharedMemoryRegion::Create(kBufferSize);
  BitstreamBuffer bitstream_buffer(0, shared_memory.Duplicate(), kBufferSize);
  for (uint32_t i = 0; i < config.gop_length.value() * 2; i++) {
    SCOPED_TRACE(base::StringPrintf("Frame #%u", i));
    bool should_be_key_frame = i % config.gop_length.value() == 0;
    EXPECT_CALL(*GetVideoEncoderWrapper(), GetEncoderOutputMetadata())
        .WillOnce(Return(GetEncoderOutputMetadataResourceMap(kStreamSize)));
    EXPECT_CALL(*GetVideoEncoderWrapper(), Encode)
        .WillOnce([&](const D3D12_VIDEO_ENCODER_ENCODEFRAME_INPUT_ARGUMENTS&
                          input_arguments,
                      const D3D12_VIDEO_ENCODER_RECONSTRUCTED_PICTURE&) {
          if (input_arguments.PictureControlDesc.PictureControlCodecData
                  .DataSize !=
              sizeof(D3D12_VIDEO_ENCODER_PICTURE_CONTROL_CODEC_DATA_H264)) {
            return EncoderStatus::Codes::kSystemAPICallError;
          }
          EXPECT_EQ(input_arguments.PictureControlDesc.PictureControlCodecData
                            .pH264PicData->FrameType ==
                        D3D12_VIDEO_ENCODER_FRAME_TYPE_H264_IDR_FRAME,
                    should_be_key_frame);
          return EncoderStatus::Codes::kOk;
        });
    auto result_or_error = encoder_delegate_->Encode(
        input_frame, gfx::Rect(config.input_visible_size),
        gfx::ColorSpace::CreateSRGB(), bitstream_buffer,
        VideoEncoder::EncodeOptions());
    ASSERT_TRUE(result_or_error.has_value());
    Mock::VerifyAndClearExpectations(GetVideoEncoderWrapper());
  }
}

TEST_F(D3D12VideoEncodeH264DelegateTest,
       EncodeAtL1T3AndVerifyMaxNumOfRefFrames) {
  EnableFeature(kD3D12VideoEncodeAcceleratorL1T3);

  VideoEncodeAccelerator::Config config = GetDefaultH264Config();
  config.spatial_layers = {{
      .width = config.input_visible_size.width(),
      .height = config.input_visible_size.height(),
      .bitrate_bps = config.bitrate.target_bps(),
      .framerate = config.framerate,
      .num_of_temporal_layers = 3,
  }};

  ASSERT_TRUE(encoder_delegate_->Initialize(config).is_ok());
  // H.264 requires one extra DPB slot to be allocated for frame_num gap
  // handling; at the same time for the test, we disable non-reference
  // frames, so another DPB slot is reserved for storing the frame that
  // is not referenced.
  EXPECT_EQ(encoder_delegate_->GetMaxNumOfRefFrames(), 4u);

  constexpr uint32_t kFramesToEncode = 10;
  constexpr size_t kStreamSize = 512;
  constexpr size_t kBufferSize = 1024;
  auto input_frame =
      CreateResource(config.input_visible_size, config.input_format);
  auto shared_memory = base::UnsafeSharedMemoryRegion::Create(kBufferSize);
  BitstreamBuffer bitstream_buffer(0, shared_memory.Duplicate(), kBufferSize);
  for (uint32_t i = 0; i < kFramesToEncode; i++) {
    static const std::array<uint32_t, 4> layer_pattern = {0, 2, 1, 2};
    uint32_t temporal_idx = layer_pattern[i % layer_pattern.size()];
    EXPECT_CALL(*GetVideoEncoderWrapper(), GetEncoderOutputMetadata())
        .WillOnce(Return(GetEncoderOutputMetadataResourceMap(kStreamSize)));
    auto result_or_error = encoder_delegate_->Encode(
        input_frame, gfx::Rect(config.input_visible_size),
        gfx::ColorSpace::CreateSRGB(), bitstream_buffer,
        VideoEncoder::EncodeOptions());
    ASSERT_TRUE(result_or_error.has_value());

    BitstreamBufferMetadata metadata =
        std::move(result_or_error).value().metadata;
    ASSERT_TRUE(metadata.h264.has_value());
    ASSERT_EQ(metadata.h264->temporal_idx, temporal_idx);
  }
}

TEST_F(D3D12VideoEncodeH264DelegateTest, EncodeAtL1T3UsesSoftwareRateControl) {
  EnableFeature(kD3D12VideoEncodeAcceleratorL1T3);

  VideoEncodeAccelerator::Config config = GetDefaultH264Config();
  config.spatial_layers = {{
      .width = config.input_visible_size.width(),
      .height = config.input_visible_size.height(),
      .bitrate_bps = config.bitrate.target_bps(),
      .framerate = config.framerate,
      .num_of_temporal_layers = 3,
  }};
  std::vector<base::TimeDelta> timestamps;
  for (int i = 0; i < 8; ++i) {
    timestamps.push_back(i * base::Seconds(1) / config.framerate);
  }

  // The software rate controller picks the QP of every frame of every layer,
  // and the hardware encoder runs in CQP mode.
  std::vector<int> qps =
      InitializeAndEncodeFrames(config, /*frame_size=*/512, timestamps);
  ASSERT_EQ(qps.size(), timestamps.size());
  EXPECT_TRUE(encoder_delegate_->ReportsAverageQp());
  for (int qp : qps) {
    EXPECT_GE(qp, static_cast<int>(kH264MinQuantizer));
    EXPECT_LE(qp, static_cast<int>(kH264MaxQuantizer));
  }
}

TEST_F(D3D12VideoEncodeH264DelegateTest, EncodeWithManualReferenceControl) {
  VideoEncodeAccelerator::Config config = GetDefaultH264Config();
  config.manual_reference_buffer_control = true;
  ASSERT_TRUE(encoder_delegate_->Initialize(config).is_ok());

  auto input_frame =
      CreateResource(config.input_visible_size, config.input_format);
  constexpr size_t kBufferSize = 1024;
  constexpr size_t kStreamSize = 512;
  auto shared_memory = base::UnsafeSharedMemoryRegion::Create(kBufferSize);
  BitstreamBuffer bitstream_buffer(0, shared_memory.Duplicate(), kBufferSize);

  EXPECT_CALL(*GetVideoEncoderWrapper(), GetEncoderOutputMetadata)
      .WillRepeatedly(
          [&] { return GetEncoderOutputMetadataResourceMap(kStreamSize); });

  // Pass reference_buffers and update_buffer in EncodeOptions for emulation of
  // L1T2 encoding of 3 frames.
  VideoEncoder::EncodeOptions encode_opts;
  encode_opts.key_frame = true;
  encode_opts.reference_buffers = {};
  encode_opts.update_buffer = 0;
  auto result_or_error = encoder_delegate_->Encode(
      input_frame, gfx::Rect(config.input_visible_size),
      gfx::ColorSpace::CreateSRGB(), bitstream_buffer, encode_opts);
  ASSERT_TRUE(result_or_error.has_value());

  const std::array<
      D3D12_VIDEO_ENCODER_PICTURE_CONTROL_CODEC_DATA_H264_REFERENCE_PICTURE_MARKING_OPERATION,
      3>
      kExpectedMmcoOps = {{
          {.memory_management_control_operation = 4,
           .max_long_term_frame_idx_plus1 = 3},
          {.memory_management_control_operation = 6, .long_term_frame_idx = 2},
          {.memory_management_control_operation = 0},
      }};
  EXPECT_CALL(*GetVideoEncoderWrapper(), Encode)
      .Times(2)
      .WillRepeatedly([&](const D3D12_VIDEO_ENCODER_ENCODEFRAME_INPUT_ARGUMENTS&
                              input_arguments,
                          const D3D12_VIDEO_ENCODER_RECONSTRUCTED_PICTURE&) {
        const D3D12_VIDEO_ENCODER_PICTURE_CONTROL_CODEC_DATA_H264* pic_params =
            input_arguments.PictureControlDesc.PictureControlCodecData
                .pH264PicData;
        EXPECT_EQ(pic_params->FrameType,
                  D3D12_VIDEO_ENCODER_FRAME_TYPE_H264_P_FRAME);
        // SAFETY: |RefPicMarkingOperationsCommandsCount| bounds
        // |pRefPicMarkingOperationsCommands|.
        auto marking_ops = UNSAFE_BUFFERS(
            base::span(pic_params->pRefPicMarkingOperationsCommands,
                       pic_params->RefPicMarkingOperationsCommandsCount));
        EXPECT_EQ(marking_ops.size(), kExpectedMmcoOps.size());
        for (size_t i = 0;
             i < marking_ops.size() && i < kExpectedMmcoOps.size(); i++) {
          EXPECT_EQ(marking_ops[i].memory_management_control_operation,
                    kExpectedMmcoOps[i].memory_management_control_operation);
          EXPECT_EQ(marking_ops[i].max_long_term_frame_idx_plus1,
                    kExpectedMmcoOps[i].max_long_term_frame_idx_plus1);
          EXPECT_EQ(marking_ops[i].long_term_frame_idx,
                    kExpectedMmcoOps[i].long_term_frame_idx);
        }
        return EncoderStatus::Codes::kOk;
      });

  encode_opts.key_frame = false;
  encode_opts.reference_buffers = {0};
  encode_opts.update_buffer = 1;
  result_or_error = encoder_delegate_->Encode(
      input_frame, gfx::Rect(config.input_visible_size),
      gfx::ColorSpace::CreateSRGB(), bitstream_buffer, encode_opts);
  ASSERT_TRUE(result_or_error.has_value());

  // Encode the same frame again: MMCO 4 must still be sent even though the
  // long-term frame index does not grow past the tracked maximum.
  result_or_error = encoder_delegate_->Encode(
      input_frame, gfx::Rect(config.input_visible_size),
      gfx::ColorSpace::CreateSRGB(), bitstream_buffer, encode_opts);
  ASSERT_TRUE(result_or_error.has_value());
}

TEST_F(D3D12VideoEncodeH264DelegateTest, DisplayContentCapsQp) {
  // The frames are far larger than the bitrate allows, so the rate controller
  // raises the QP as far as it can.
  constexpr size_t kFrameSize = 200000;
  VideoEncodeAccelerator::Config config = GetDefaultH264Config();
  config.bitrate = Bitrate::ConstantBitrate(100000u);
  std::vector<base::TimeDelta> timestamps;
  for (int i = 0; i < 30; ++i) {
    timestamps.push_back(i * base::Seconds(1) / config.framerate);
  }

  // Camera content may use the full H.264 QP range.
  config.content_type = VideoEncodeAccelerator::Config::ContentType::kCamera;
  std::vector<int> camera_qps =
      InitializeAndEncodeFrames(config, kFrameSize, timestamps);
  ASSERT_EQ(camera_qps.size(), timestamps.size());
  EXPECT_GT(std::ranges::max(camera_qps),
            static_cast<int>(kH264DesktopSWBRCMaxQuantizer));

  // Screen content is capped so that text stays readable.
  CreateEncoderDelegate();
  config.content_type = VideoEncodeAccelerator::Config::ContentType::kDisplay;
  std::vector<int> display_qps =
      InitializeAndEncodeFrames(config, kFrameSize, timestamps);
  ASSERT_EQ(display_qps.size(), timestamps.size());
  EXPECT_LE(std::ranges::max(display_qps),
            static_cast<int>(kH264DesktopSWBRCMaxQuantizer));
}

TEST_F(D3D12VideoEncodeH264DelegateTest, RateControlUsesFrameTimestamps) {
  // Static screen content can arrive at 1 fps while the encoder is configured
  // for 30 fps. Each frame then has a 30 times larger bit budget, so the same
  // frames must end up with a lower QP than when they arrive at 30 fps.
  VideoEncodeAccelerator::Config config = GetDefaultH264Config();
  config.bitrate = Bitrate::ConstantBitrate(1000000u);
  config.content_type = VideoEncodeAccelerator::Config::ContentType::kDisplay;
  auto [qp_at_1fps, qp_at_30fps] = GetLastQpAtIntervalAndAtConfigFramerate(
      config, /*frame_size=*/20000, /*num_frames=*/30, base::Seconds(1));
  EXPECT_LT(qp_at_1fps, qp_at_30fps);
}

TEST_F(D3D12VideoEncodeH264DelegateTest,
       SupportedProfilesReportMaxFramerateFromLevel) {
  ON_CALL(*video_device3_.Get(),
          CheckFeatureSupport(D3D12_FEATURE_VIDEO_ENCODER_PROFILE_LEVEL, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT) {
        auto* profile_level =
            static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_PROFILE_LEVEL*>(data);
        profile_level->IsSupported = *profile_level->Profile.pH264Profile ==
                                     D3D12_VIDEO_ENCODER_PROFILE_H264_HIGH;
        *profile_level->MinSupportedLevel.pH264LevelSetting =
            D3D12_VIDEO_ENCODER_LEVELS_H264_1;
        *profile_level->MaxSupportedLevel.pH264LevelSetting =
            D3D12_VIDEO_ENCODER_LEVELS_H264_52;
        return S_OK;
      });
  ON_CALL(*video_device3_.Get(),
          CheckFeatureSupport(D3D12_FEATURE_VIDEO_ENCODER_INPUT_FORMAT, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT) {
        auto* input_format =
            static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_INPUT_FORMAT*>(data);
        input_format->IsSupported = input_format->Format == DXGI_FORMAT_NV12;
        return S_OK;
      });
  ON_CALL(*video_device3_.Get(),
          CheckFeatureSupport(
              D3D12_FEATURE_VIDEO_ENCODER_OUTPUT_RESOLUTION_RATIOS_COUNT, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT) {
        static_cast<
            D3D12_FEATURE_DATA_VIDEO_ENCODER_OUTPUT_RESOLUTION_RATIOS_COUNT*>(
            data)
            ->ResolutionRatiosCount = 1;
        return S_OK;
      });
  ON_CALL(
      *video_device3_.Get(),
      CheckFeatureSupport(D3D12_FEATURE_VIDEO_ENCODER_OUTPUT_RESOLUTION, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT) {
        auto* output_resolution =
            static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_OUTPUT_RESOLUTION*>(
                data);
        output_resolution->IsSupported = true;
        output_resolution->MinResolutionSupported = {1280, 720};
        output_resolution->MaxResolutionSupported = {3840, 2160};
        return S_OK;
      });
  ON_CALL(
      *video_device3_.Get(),
      CheckFeatureSupport(D3D12_FEATURE_VIDEO_ENCODER_RATE_CONTROL_MODE, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT) {
        static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_RATE_CONTROL_MODE*>(data)
            ->IsSupported = true;
        return S_OK;
      });
  ON_CALL(*video_device3_.Get(),
          CheckFeatureSupport(D3D12_FEATURE_VIDEO_PROCESS_SUPPORT, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT) {
        static_cast<D3D12_FEATURE_DATA_VIDEO_PROCESS_SUPPORT*>(data)
            ->SupportFlags = D3D12_VIDEO_PROCESS_SUPPORT_FLAG_SUPPORTED;
        return S_OK;
      });

  auto supported_profiles = D3D12VideoEncodeDelegate::GetSupportedProfiles(
      video_device3_.Get(), gpu::GpuDriverBugWorkarounds{},
      {D3D12_VIDEO_ENCODER_CODEC_H264});

  std::vector<std::pair<gfx::Size, uint32_t>> tiers;
  for (const auto& supported_profile : supported_profiles) {
    EXPECT_EQ(supported_profile.profile, H264PROFILE_HIGH);
    EXPECT_EQ(supported_profile.max_framerate_denominator, 1u);
    tiers.emplace_back(supported_profile.max_resolution,
                       supported_profile.max_framerate_numerator);
  }
  // H.264 Level 5.2 has MaxMBPS = 2,073,600 (530,841,600 luma samples/sec)
  // and MaxFS = 36,864 (9,437,184 luma samples), capped at 172 fps for
  // levels <= 5.2 per ITU-T H.264 Table A-1.
  EXPECT_THAT(tiers,
              testing::ElementsAre(std::make_pair(gfx::Size(1920, 1080), 172u),
                                   std::make_pair(gfx::Size(3840, 2160), 64u)));
}

TEST_F(D3D12VideoEncodeH264DelegateTest,
       SupportedProfilesRespectLevelMaxPictureSizeAnd30FpsFloor) {
  // H.264 Level 4.2 has MaxMBPS = 522,240 (133,693,440 luma samples/sec) and
  // MaxFS = 8,704 (2,228,224 luma samples): sustains 1080p@64, while 3840x2160
  // exceeds MaxFS and stays at the baseline 30 fps floor.
  ON_CALL(*video_device3_.Get(),
          CheckFeatureSupport(D3D12_FEATURE_VIDEO_ENCODER_PROFILE_LEVEL, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT) {
        auto* profile_level =
            static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_PROFILE_LEVEL*>(data);
        profile_level->IsSupported = *profile_level->Profile.pH264Profile ==
                                     D3D12_VIDEO_ENCODER_PROFILE_H264_HIGH;
        *profile_level->MinSupportedLevel.pH264LevelSetting =
            D3D12_VIDEO_ENCODER_LEVELS_H264_1;
        *profile_level->MaxSupportedLevel.pH264LevelSetting =
            D3D12_VIDEO_ENCODER_LEVELS_H264_42;
        return S_OK;
      });
  ON_CALL(*video_device3_.Get(),
          CheckFeatureSupport(D3D12_FEATURE_VIDEO_ENCODER_INPUT_FORMAT, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT) {
        auto* input_format =
            static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_INPUT_FORMAT*>(data);
        input_format->IsSupported = input_format->Format == DXGI_FORMAT_NV12;
        return S_OK;
      });
  ON_CALL(*video_device3_.Get(),
          CheckFeatureSupport(
              D3D12_FEATURE_VIDEO_ENCODER_OUTPUT_RESOLUTION_RATIOS_COUNT, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT) {
        static_cast<
            D3D12_FEATURE_DATA_VIDEO_ENCODER_OUTPUT_RESOLUTION_RATIOS_COUNT*>(
            data)
            ->ResolutionRatiosCount = 1;
        return S_OK;
      });
  ON_CALL(
      *video_device3_.Get(),
      CheckFeatureSupport(D3D12_FEATURE_VIDEO_ENCODER_OUTPUT_RESOLUTION, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT) {
        auto* output_resolution =
            static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_OUTPUT_RESOLUTION*>(
                data);
        output_resolution->IsSupported = true;
        output_resolution->MinResolutionSupported = {1280, 720};
        output_resolution->MaxResolutionSupported = {3840, 2160};
        return S_OK;
      });
  ON_CALL(
      *video_device3_.Get(),
      CheckFeatureSupport(D3D12_FEATURE_VIDEO_ENCODER_RATE_CONTROL_MODE, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT) {
        static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_RATE_CONTROL_MODE*>(data)
            ->IsSupported = true;
        return S_OK;
      });
  ON_CALL(*video_device3_.Get(),
          CheckFeatureSupport(D3D12_FEATURE_VIDEO_PROCESS_SUPPORT, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT) {
        static_cast<D3D12_FEATURE_DATA_VIDEO_PROCESS_SUPPORT*>(data)
            ->SupportFlags = D3D12_VIDEO_PROCESS_SUPPORT_FLAG_SUPPORTED;
        return S_OK;
      });

  auto supported_profiles = D3D12VideoEncodeDelegate::GetSupportedProfiles(
      video_device3_.Get(), gpu::GpuDriverBugWorkarounds{},
      {D3D12_VIDEO_ENCODER_CODEC_H264});

  std::vector<std::pair<gfx::Size, uint32_t>> tiers;
  for (const auto& supported_profile : supported_profiles) {
    tiers.emplace_back(supported_profile.max_resolution,
                       supported_profile.max_framerate_numerator);
  }
  EXPECT_THAT(tiers,
              testing::ElementsAre(std::make_pair(gfx::Size(1920, 1080), 64u),
                                   std::make_pair(gfx::Size(3840, 2160), 30u)));
}

// The disable_d3d12_h264_l1t3_encoding workaround drops L1T3 from the H.264
// profiles and keeps L1T1 and L1T2.
TEST_F(D3D12VideoEncodeH264DelegateTest,
       SupportedProfilesDropL1T3WithWorkaround) {
  EnableFeature(kD3D12VideoEncodeAcceleratorL1T3);

  ON_CALL(*video_device3_.Get(),
          CheckFeatureSupport(D3D12_FEATURE_VIDEO_ENCODER_PROFILE_LEVEL, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT) {
        auto* profile_level =
            static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_PROFILE_LEVEL*>(data);
        profile_level->IsSupported = *profile_level->Profile.pH264Profile ==
                                     D3D12_VIDEO_ENCODER_PROFILE_H264_HIGH;
        *profile_level->MinSupportedLevel.pH264LevelSetting =
            D3D12_VIDEO_ENCODER_LEVELS_H264_1;
        *profile_level->MaxSupportedLevel.pH264LevelSetting =
            D3D12_VIDEO_ENCODER_LEVELS_H264_42;
        return S_OK;
      });
  ON_CALL(*video_device3_.Get(),
          CheckFeatureSupport(D3D12_FEATURE_VIDEO_ENCODER_INPUT_FORMAT, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT) {
        auto* input_format =
            static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_INPUT_FORMAT*>(data);
        input_format->IsSupported = input_format->Format == DXGI_FORMAT_NV12;
        return S_OK;
      });
  ON_CALL(*video_device3_.Get(),
          CheckFeatureSupport(
              D3D12_FEATURE_VIDEO_ENCODER_OUTPUT_RESOLUTION_RATIOS_COUNT, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT) {
        static_cast<
            D3D12_FEATURE_DATA_VIDEO_ENCODER_OUTPUT_RESOLUTION_RATIOS_COUNT*>(
            data)
            ->ResolutionRatiosCount = 1;
        return S_OK;
      });
  ON_CALL(
      *video_device3_.Get(),
      CheckFeatureSupport(D3D12_FEATURE_VIDEO_ENCODER_OUTPUT_RESOLUTION, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT) {
        auto* output_resolution =
            static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_OUTPUT_RESOLUTION*>(
                data);
        output_resolution->IsSupported = true;
        output_resolution->MinResolutionSupported = {1280, 720};
        output_resolution->MaxResolutionSupported = {3840, 2160};
        return S_OK;
      });
  ON_CALL(
      *video_device3_.Get(),
      CheckFeatureSupport(D3D12_FEATURE_VIDEO_ENCODER_RATE_CONTROL_MODE, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT) {
        static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_RATE_CONTROL_MODE*>(data)
            ->IsSupported = true;
        return S_OK;
      });
  ON_CALL(*video_device3_.Get(),
          CheckFeatureSupport(D3D12_FEATURE_VIDEO_PROCESS_SUPPORT, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT) {
        static_cast<D3D12_FEATURE_DATA_VIDEO_PROCESS_SUPPORT*>(data)
            ->SupportFlags = D3D12_VIDEO_PROCESS_SUPPORT_FLAG_SUPPORTED;
        return S_OK;
      });

  auto supported_profiles = D3D12VideoEncodeDelegate::GetSupportedProfiles(
      video_device3_.Get(), gpu::GpuDriverBugWorkarounds{},
      {D3D12_VIDEO_ENCODER_CODEC_H264});
  ASSERT_FALSE(supported_profiles.empty());
  for (const auto& supported_profile : supported_profiles) {
    EXPECT_THAT(supported_profile.scalability_modes,
                testing::ElementsAre(SVCScalabilityMode::kL1T1,
                                     SVCScalabilityMode::kL1T2,
                                     SVCScalabilityMode::kL1T3));
  }

  gpu::GpuDriverBugWorkarounds gpu_workarounds;
  gpu_workarounds.disable_d3d12_h264_l1t3_encoding = true;
  supported_profiles = D3D12VideoEncodeDelegate::GetSupportedProfiles(
      video_device3_.Get(), gpu_workarounds, {D3D12_VIDEO_ENCODER_CODEC_H264});
  ASSERT_FALSE(supported_profiles.empty());
  for (const auto& supported_profile : supported_profiles) {
    EXPECT_THAT(supported_profile.scalability_modes,
                testing::ElementsAre(SVCScalabilityMode::kL1T1,
                                     SVCScalabilityMode::kL1T2));
  }
}

TEST_F(D3D12VideoEncodeH264DelegateTest,
       SupportedProfilesUse300FpsCapForLevel6x) {
  // H.264 Level 6.2 has MaxMBPS = 16,711,680 (4,278,190,080 samples/sec) and
  // MaxFS = 139,264 (35,651,584 luma samples), using the 300 fps cap. Both
  // 1920x1080 and 3840x2160 hit 300 fps, so 3840x2160 dominates 1920x1080.
  ON_CALL(*video_device3_.Get(),
          CheckFeatureSupport(D3D12_FEATURE_VIDEO_ENCODER_PROFILE_LEVEL, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT) {
        auto* profile_level =
            static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_PROFILE_LEVEL*>(data);
        profile_level->IsSupported = *profile_level->Profile.pH264Profile ==
                                     D3D12_VIDEO_ENCODER_PROFILE_H264_HIGH;
        *profile_level->MinSupportedLevel.pH264LevelSetting =
            D3D12_VIDEO_ENCODER_LEVELS_H264_1;
        *profile_level->MaxSupportedLevel.pH264LevelSetting =
            D3D12_VIDEO_ENCODER_LEVELS_H264_62;
        return S_OK;
      });
  ON_CALL(*video_device3_.Get(),
          CheckFeatureSupport(D3D12_FEATURE_VIDEO_ENCODER_INPUT_FORMAT, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT) {
        auto* input_format =
            static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_INPUT_FORMAT*>(data);
        input_format->IsSupported = input_format->Format == DXGI_FORMAT_NV12;
        return S_OK;
      });
  ON_CALL(*video_device3_.Get(),
          CheckFeatureSupport(
              D3D12_FEATURE_VIDEO_ENCODER_OUTPUT_RESOLUTION_RATIOS_COUNT, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT) {
        static_cast<
            D3D12_FEATURE_DATA_VIDEO_ENCODER_OUTPUT_RESOLUTION_RATIOS_COUNT*>(
            data)
            ->ResolutionRatiosCount = 1;
        return S_OK;
      });
  ON_CALL(
      *video_device3_.Get(),
      CheckFeatureSupport(D3D12_FEATURE_VIDEO_ENCODER_OUTPUT_RESOLUTION, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT) {
        auto* output_resolution =
            static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_OUTPUT_RESOLUTION*>(
                data);
        output_resolution->IsSupported = true;
        output_resolution->MinResolutionSupported = {1280, 720};
        output_resolution->MaxResolutionSupported = {7680, 4320};
        return S_OK;
      });
  ON_CALL(
      *video_device3_.Get(),
      CheckFeatureSupport(D3D12_FEATURE_VIDEO_ENCODER_RATE_CONTROL_MODE, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT) {
        static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_RATE_CONTROL_MODE*>(data)
            ->IsSupported = true;
        return S_OK;
      });
  ON_CALL(*video_device3_.Get(),
          CheckFeatureSupport(D3D12_FEATURE_VIDEO_PROCESS_SUPPORT, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO, void* data, UINT) {
        static_cast<D3D12_FEATURE_DATA_VIDEO_PROCESS_SUPPORT*>(data)
            ->SupportFlags = D3D12_VIDEO_PROCESS_SUPPORT_FLAG_SUPPORTED;
        return S_OK;
      });

  auto supported_profiles = D3D12VideoEncodeDelegate::GetSupportedProfiles(
      video_device3_.Get(), gpu::GpuDriverBugWorkarounds{},
      {D3D12_VIDEO_ENCODER_CODEC_H264});

  std::vector<std::pair<gfx::Size, uint32_t>> tiers;
  for (const auto& supported_profile : supported_profiles) {
    tiers.emplace_back(supported_profile.max_resolution,
                       supported_profile.max_framerate_numerator);
  }
  EXPECT_THAT(
      tiers, testing::ElementsAre(std::make_pair(gfx::Size(3840, 2160), 300u),
                                  std::make_pair(gfx::Size(2160, 3840), 300u),
                                  std::make_pair(gfx::Size(7680, 4320), 128u)));
}

}  // namespace media
