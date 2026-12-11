// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/gpu/windows/d3d12_video_encode_av1_delegate.h"

#include <algorithm>
#include <array>
#include <memory>
#include <new>
#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "base/memory/ptr_util.h"
#include "base/rand_util.h"
#include "gpu/config/gpu_driver_bug_workarounds.h"
#include "media/base/video_encoder.h"
#include "media/base/win/d3d12_mocks.h"
#include "media/base/win/d3d12_video_mocks.h"
#include "media/gpu/windows/d3d12_video_encode_delegate_unittest.h"
#include "media/gpu/windows/format_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/libgav1/src/src/buffer_pool.h"
#include "third_party/libgav1/src/src/decoder_state.h"
#include "third_party/libgav1/src/src/obu_parser.h"
#include "ui/gfx/geometry/rect.h"

using ::testing::_;
using ::testing::ElementsAreArray;
using ::testing::Mock;
using ::testing::NiceMock;
using ::testing::Return;

namespace media {

constexpr uint32_t kInputFrameWidth = 1280;
constexpr uint32_t kInputFrameHeight = 720;
constexpr VideoCodecProfile kAV1Profile = AV1PROFILE_PROFILE_MAIN;

// A minimal tile group OBU payload, so that the temporal unit the delegate
// packs around it is parseable by libgav1.
constexpr std::array<uint8_t, 2> kDummyTileGroupObu = {0x00, 0x80};

// Builds multi-tile AV1 metadata: output metadata header, `subregions`,
// `frame_tiles` and zeroed post encode values.
ScopedD3D12ResourceMap BuildMultiTileMetadataResourceMap(
    uint64_t bitstream_size,
    base::span<const D3D12_VIDEO_ENCODER_FRAME_SUBREGION_METADATA> subregions,
    const D3D12_VIDEO_ENCODER_AV1_PICTURE_CONTROL_SUBREGIONS_LAYOUT_DATA_TILES&
        frame_tiles = {}) {
  const size_t subregions_offset = sizeof(D3D12_VIDEO_ENCODER_OUTPUT_METADATA);
  const size_t post_encode_values_offset =
      subregions_offset +
      subregions.size() * sizeof(D3D12_VIDEO_ENCODER_FRAME_SUBREGION_METADATA) +
      sizeof(
          D3D12_VIDEO_ENCODER_AV1_PICTURE_CONTROL_SUBREGIONS_LAYOUT_DATA_TILES);
  const size_t total_size = post_encode_values_offset +
                            sizeof(D3D12_VIDEO_ENCODER_AV1_POST_ENCODE_VALUES);

  // Kept alive by the mock's Map()/Unmap() actions below.
  auto bytes = std::make_shared<std::vector<uint8_t>>(total_size, uint8_t{0});

  D3D12_VIDEO_ENCODER_OUTPUT_METADATA header = {};
  header.EncodedBitstreamWrittenBytesCount = bitstream_size;
  header.WrittenSubregionsCount = static_cast<UINT64>(subregions.size());
  base::span(*bytes)
      .first(sizeof(header))
      .copy_from(base::byte_span_from_ref(header));

  size_t offset = subregions_offset;
  for (const D3D12_VIDEO_ENCODER_FRAME_SUBREGION_METADATA& subregion :
       subregions) {
    base::span(*bytes)
        .subspan(offset, sizeof(subregion))
        .copy_from(base::byte_span_from_ref(subregion));
    offset += sizeof(subregion);
  }
  base::span(*bytes)
      .subspan(offset, sizeof(frame_tiles))
      .copy_from(base::byte_span_from_ref(frame_tiles));

  Microsoft::WRL::ComPtr<D3D12ResourceMock> resource =
      MakeComPtr<NiceMock<D3D12ResourceMock>>();
  ON_CALL(*resource.Get(), GetDesc())
      .WillByDefault(Return(D3D12_RESOURCE_DESC{
          .Dimension = D3D12_RESOURCE_DIMENSION_BUFFER,
          .Width = static_cast<UINT64>(total_size),
      }));
  ON_CALL(*resource.Get(), Map(0, _, _))
      .WillByDefault([bytes](UINT, const D3D12_RANGE*, void** data) {
        *data = bytes->data();
        return S_OK;
      });
  ON_CALL(*resource.Get(), Unmap(0, _))
      .WillByDefault([bytes](UINT, const D3D12_RANGE*) {});

  ScopedD3D12ResourceMap metadata_buffer;
  EXPECT_TRUE(metadata_buffer.Map(resource.Get(), 0, nullptr));
  return metadata_buffer;
}

class MockD3D12VideoEncodeAV1Delegate : public D3D12VideoEncodeAV1Delegate {
 public:
  explicit MockD3D12VideoEncodeAV1Delegate(
      Microsoft::WRL::ComPtr<ID3D12VideoDevice3> video_device,
      const gpu::GpuDriverBugWorkarounds& gpu_workarounds)
      : D3D12VideoEncodeAV1Delegate(std::move(video_device), gpu_workarounds) {}

  MOCK_METHOD((base::expected<size_t, EncoderStatus>),
              GetEncodedBitstreamWrittenBytesCount,
              (const ScopedD3D12ResourceMap& metadata),
              (override));
};

class D3D12VideoEncodeAV1DelegateTest
    : public D3D12VideoEncodeDelegateTestBase {
 public:
  D3D12VideoEncodeAV1DelegateTest() = default;
  ~D3D12VideoEncodeAV1DelegateTest() override = default;

  void SetUp() override {
    device_ = MakeComPtr<NiceMock<D3D12DeviceMock>>();
    video_device3_ = MakeComPtr<NiceMock<D3D12VideoDevice3Mock>>();
    ON_CALL(*video_device3_.Get(), QueryInterface(IID_ID3D12Device, _))
        .WillByDefault(SetComPointeeAndReturnOk<1>(device_.Get()));
    ON_CALL(*video_device3_.Get(), QueryInterface(IID_ID3D12VideoDevice1, _))
        .WillByDefault(SetComPointeeAndReturnOk<1>(video_device3_.Get()));
    ON_CALL(*video_device3_.Get(), CheckFeatureSupport(_, _, _))
        .WillByDefault([this](D3D12_FEATURE_VIDEO feature,
                              void* pFeatureSupportData,
                              UINT FeatureSupportDataSize) -> HRESULT {
          if (feature == D3D12_FEATURE_VIDEO_ENCODER_CODEC) {
            auto* feature_data =
                static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC*>(
                    pFeatureSupportData);
            feature_data->IsSupported =
                feature_data->Codec == D3D12_VIDEO_ENCODER_CODEC_AV1;
          } else if (feature == D3D12_FEATURE_VIDEO_ENCODER_PROFILE_LEVEL) {
            auto* feature_data =
                static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_PROFILE_LEVEL*>(
                    pFeatureSupportData);
            CHECK_EQ(feature_data->Codec, D3D12_VIDEO_ENCODER_CODEC_AV1);
            CHECK(feature_data->Profile.pAV1Profile);
            feature_data->IsSupported = *feature_data->Profile.pAV1Profile ==
                                        D3D12_VIDEO_ENCODER_AV1_PROFILE_MAIN;
          } else if (feature == D3D12_FEATURE_VIDEO_ENCODER_INPUT_FORMAT) {
            auto* feature_data =
                static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_INPUT_FORMAT*>(
                    pFeatureSupportData);
            CHECK_EQ(feature_data->Codec, D3D12_VIDEO_ENCODER_CODEC_AV1);
            CHECK_EQ(*feature_data->Profile.pAV1Profile,
                     D3D12_VIDEO_ENCODER_AV1_PROFILE_MAIN);
            feature_data->IsSupported = true;
          } else if (feature ==
                     D3D12_FEATURE_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT) {
            auto* feature_data = static_cast<
                D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT*>(
                pFeatureSupportData);
            CHECK_EQ(feature_data->Codec, D3D12_VIDEO_ENCODER_CODEC_AV1);
            CHECK_EQ(*feature_data->Profile.pAV1Profile,
                     D3D12_VIDEO_ENCODER_AV1_PROFILE_MAIN);
            auto* av1_support = feature_data->CodecSupportLimits.pAV1Support;
            av1_support->SupportedInterpolationFilters =
                D3D12_VIDEO_ENCODER_AV1_INTERPOLATION_FILTERS_FLAG_EIGHTTAP;
            av1_support->SupportedFeatureFlags =
                D3D12_VIDEO_ENCODER_AV1_FEATURE_FLAG_CDEF_FILTERING |
                D3D12_VIDEO_ENCODER_AV1_FEATURE_FLAG_ORDER_HINT_TOOLS |
                D3D12_VIDEO_ENCODER_AV1_FEATURE_FLAG_LOOP_RESTORATION_FILTER |
                D3D12_VIDEO_ENCODER_AV1_FEATURE_FLAG_REDUCED_TX_SET;
            av1_support->RequiredFeatureFlags =
                D3D12_VIDEO_ENCODER_AV1_FEATURE_FLAG_LOOP_RESTORATION_FILTER;
            av1_support->PostEncodeValuesFlags = post_encode_values_flags_;
            feature_data->IsSupported = true;
          } else if (feature == D3D12_FEATURE_VIDEO_ENCODER_SUPPORT1) {
            auto* feature_data =
                static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_SUPPORT1*>(
                    pFeatureSupportData);
            CHECK_EQ(feature_data->Codec, D3D12_VIDEO_ENCODER_CODEC_AV1);
            support1_modes_.push_back(feature_data->SubregionFrameEncoding);
            if (multi_tile_rejection_ &&
                feature_data->SubregionFrameEncoding ==
                    D3D12_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_MODE_UNIFORM_GRID_PARTITION) {
              feature_data->SupportFlags =
                  D3D12_VIDEO_ENCODER_SUPPORT_FLAG_NONE;
              feature_data->ValidationFlags = *multi_tile_rejection_;
              return S_OK;
            }
            feature_data->SupportFlags =
                D3D12_VIDEO_ENCODER_SUPPORT_FLAG_GENERAL_SUPPORT_OK;
            // SuggestedLevel is an output parameter the delegate copies into
            // the sequence header's seq_level_idx. Report level 4.0 (index 8):
            // high enough that its MaxPicSize covers the 1280x720 test
            // resolution so the emitted stream stays libgav1-conformant, and
            // >7 so the seq_tier bit is exercised.
            if (feature_data->SuggestedLevel.pAV1LevelSetting) {
              *feature_data->SuggestedLevel.pAV1LevelSetting = {
                  .Level = D3D12_VIDEO_ENCODER_AV1_LEVELS_4_0,
                  .Tier = D3D12_VIDEO_ENCODER_AV1_TIER_MAIN};
            }
          } else if (
              feature ==
              D3D12_FEATURE_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_CONFIG) {
            // Multi-tile only. Configured by `layout_config_`.
            if (FAILED(layout_config_.hr)) {
              return layout_config_.hr;
            }
            auto* feature_data = static_cast<
                D3D12_FEATURE_DATA_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_CONFIG*>(
                pFeatureSupportData);
            CHECK(feature_data->CodecSupport.pAV1Support);
            auto& av1_support = *feature_data->CodecSupport.pAV1Support;
            EXPECT_GT(av1_support.TilesConfiguration.RowCount *
                          av1_support.TilesConfiguration.ColCount,
                      1u);
            feature_data->IsSupported = layout_config_.is_supported;
            av1_support.TileSizeBytesMinus1 =
                layout_config_.tile_size_bytes_minus_1;
            av1_support.Use128SuperBlocks = layout_config_.use_128_superblocks;
            if (layout_config_.adjusted_row_count) {
              av1_support.TilesConfiguration.RowCount =
                  *layout_config_.adjusted_row_count;
            }
            if (layout_config_.adjusted_context_update_tile_id) {
              av1_support.TilesConfiguration.ContextUpdateTileId =
                  *layout_config_.adjusted_context_update_tile_id;
            }
          }
          return S_OK;
        });

    const gpu::GpuDriverBugWorkarounds gpu_workarounds{};
    encoder_delegate_ = std::make_unique<MockD3D12VideoEncodeAV1Delegate>(
        video_device3_, gpu_workarounds);
    encoder_delegate_->SetFactoriesForTesting(
        base::BindRepeating(&CreateVideoEncoderWrapper),
        base::BindRepeating(&CreateVideoProcessorWrapper));

    buffer_pool_ = std::make_unique<libgav1::BufferPool>(
        /*on_frame_buffer_size_changed=*/nullptr,
        /*get_frame_buffer=*/nullptr,
        /*release_frame_buffer=*/nullptr,
        /*callback_private_data=*/nullptr);
    av1_decoder_state_ = std::make_unique<libgav1::DecoderState>();
  }

  MockD3D12VideoEncodeAV1Delegate* GetMockDelegate() {
    return static_cast<MockD3D12VideoEncodeAV1Delegate*>(
        encoder_delegate_.get());
  }

  VideoEncodeAccelerator::Config GetDefaultConfig() const {
    VideoEncodeAccelerator::Config vea_config(
        PIXEL_FORMAT_NV12, gfx::Size(kInputFrameWidth, kInputFrameHeight),
        kAV1Profile, Bitrate::ConstantBitrate(300000u),
        VideoEncodeAccelerator::kDefaultFramerate,
        VideoEncodeAccelerator::Config::StorageType::kShmem,
        VideoEncodeAccelerator::Config::ContentType::kCamera);
    vea_config.framerate = 30;
    vea_config.gop_length = 3000;
    return vea_config;
  }

  // Makes the mock driver report AV1 high profile support for both the 8 bit
  // AYUV and the 10 bit Y410 input formats.
  void AllowAV1HighProfile() {
    ON_CALL(*video_device3_.Get(), CheckFeatureSupport(_, _, _))
        .WillByDefault([](D3D12_FEATURE_VIDEO feature,
                          void* pFeatureSupportData,
                          UINT FeatureSupportDataSize) -> HRESULT {
          if (feature == D3D12_FEATURE_VIDEO_ENCODER_CODEC) {
            auto* feature_data =
                static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC*>(
                    pFeatureSupportData);
            feature_data->IsSupported =
                feature_data->Codec == D3D12_VIDEO_ENCODER_CODEC_AV1;
          } else if (feature == D3D12_FEATURE_VIDEO_ENCODER_PROFILE_LEVEL) {
            auto* feature_data =
                static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_PROFILE_LEVEL*>(
                    pFeatureSupportData);
            CHECK_EQ(feature_data->Codec, D3D12_VIDEO_ENCODER_CODEC_AV1);
            CHECK(feature_data->Profile.pAV1Profile);
            feature_data->IsSupported = (*feature_data->Profile.pAV1Profile ==
                                         D3D12_VIDEO_ENCODER_AV1_PROFILE_HIGH);
          } else if (feature == D3D12_FEATURE_VIDEO_ENCODER_INPUT_FORMAT) {
            auto* feature_data =
                static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_INPUT_FORMAT*>(
                    pFeatureSupportData);
            CHECK_EQ(feature_data->Codec, D3D12_VIDEO_ENCODER_CODEC_AV1);
            CHECK_EQ(*feature_data->Profile.pAV1Profile,
                     D3D12_VIDEO_ENCODER_AV1_PROFILE_HIGH);
            feature_data->IsSupported =
                feature_data->Format == DXGI_FORMAT_AYUV ||
                feature_data->Format == DXGI_FORMAT_Y410;
          } else if (feature ==
                     D3D12_FEATURE_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT) {
            auto* feature_data = static_cast<
                D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT*>(
                pFeatureSupportData);
            CHECK_EQ(feature_data->Codec, D3D12_VIDEO_ENCODER_CODEC_AV1);
            CHECK_LE(*feature_data->Profile.pAV1Profile,
                     D3D12_VIDEO_ENCODER_AV1_PROFILE_HIGH);
            auto* av1_support = feature_data->CodecSupportLimits.pAV1Support;
            av1_support->SupportedInterpolationFilters =
                D3D12_VIDEO_ENCODER_AV1_INTERPOLATION_FILTERS_FLAG_EIGHTTAP;
            av1_support->SupportedFeatureFlags =
                D3D12_VIDEO_ENCODER_AV1_FEATURE_FLAG_CDEF_FILTERING |
                D3D12_VIDEO_ENCODER_AV1_FEATURE_FLAG_ORDER_HINT_TOOLS |
                D3D12_VIDEO_ENCODER_AV1_FEATURE_FLAG_LOOP_RESTORATION_FILTER |
                D3D12_VIDEO_ENCODER_AV1_FEATURE_FLAG_REDUCED_TX_SET;
            av1_support->RequiredFeatureFlags =
                D3D12_VIDEO_ENCODER_AV1_FEATURE_FLAG_LOOP_RESTORATION_FILTER;
            feature_data->IsSupported = true;
          } else if (feature == D3D12_FEATURE_VIDEO_ENCODER_SUPPORT1) {
            auto* feature_data =
                static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_SUPPORT1*>(
                    pFeatureSupportData);
            CHECK_EQ(feature_data->Codec, D3D12_VIDEO_ENCODER_CODEC_AV1);
            feature_data->SupportFlags =
                D3D12_VIDEO_ENCODER_SUPPORT_FLAG_GENERAL_SUPPORT_OK;
            if (feature_data->SuggestedLevel.pAV1LevelSetting) {
              *feature_data->SuggestedLevel.pAV1LevelSetting = {
                  .Level = D3D12_VIDEO_ENCODER_AV1_LEVELS_4_0,
                  .Tier = D3D12_VIDEO_ENCODER_AV1_TIER_MAIN};
            }
          }
          return S_OK;
        });
  }

  // `D3D12VideoEncodeAV1DelegateTest` is a friend of the delegate, but the
  // TEST_F bodies are subclasses of it and are not, so private state has to be
  // reached through the fixture.
  const AV1BitstreamBuilder::SequenceHeader& GetSequenceHeader() {
    return GetMockDelegate()->sequence_header_;
  }

  uint32_t GetNumTiles() { return GetMockDelegate()->num_tiles_; }

  uint8_t GetTileSizeBytesMinus1() {
    return GetMockDelegate()->tile_size_bytes_minus_1_;
  }

  D3D12_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_MODE GetSelectedLayoutMode() {
    return GetMockDelegate()->selected_layout_mode_;
  }

  void UpdatePostEncodeValues(
      D3D12_VIDEO_ENCODER_AV1_POST_ENCODE_VALUES& post_encode_values,
      D3D12_VIDEO_ENCODER_AV1_POST_ENCODE_VALUES_FLAGS& post_encode_flags) {
    GetMockDelegate()->UpdateFrameHeaderPostEncode(
        post_encode_flags, post_encode_values, frame_header_);
  }

  // Encodes a single keyframe at `qindex` with external rate control, so that
  // the delegate takes the CQP path that estimates the loop filter level
  // itself, and returns the level it picked.
  int EncodeKeyFrameAndGetLoopFilterLevel(
      const VideoEncodeAccelerator::Config& config,
      const gfx::ColorSpace& color_space,
      int qindex) {
    auto input_frame = MakeComPtr<NiceMock<D3D12ResourceMock>>();
    EXPECT_CALL(*input_frame.Get(), GetDesc())
        .WillOnce(Return(D3D12_RESOURCE_DESC{
            .Width = static_cast<UINT64>(config.input_visible_size.width()),
            .Height = static_cast<UINT>(config.input_visible_size.height()),
            .Format = VideoPixelFormatToDxgiFormat(config.input_format),
        }));
    constexpr size_t kBufferSize = 4096;
    constexpr size_t kStreamSize = 3072;
    auto shared_memory = base::UnsafeSharedMemoryRegion::Create(kBufferSize);
    BitstreamBuffer bitstream_buffer(0, shared_memory.Duplicate(), kBufferSize);
    EXPECT_CALL(*GetVideoEncoderWrapper(), Encode)
        .WillOnce(Return(EncoderStatus::Codes::kOk));
    EXPECT_CALL(*GetVideoEncoderWrapper(), GetEncoderOutputMetadata)
        .WillRepeatedly(
            [&] { return GetEncoderOutputMetadataResourceMap(kStreamSize); });
    EXPECT_CALL(*GetMockDelegate(), GetEncodedBitstreamWrittenBytesCount(_))
        .WillRepeatedly(Return(kStreamSize));

    VideoEncoder::EncodeOptions options;
    options.quantizer = qindex;
    auto result = encoder_delegate_->Encode(
        {input_frame.Get()}, gfx::Rect(config.input_visible_size), color_space,
        bitstream_buffer, options);
    if (!result.has_value()) {
      ADD_FAILURE() << "Encode() failed: "
                    << std::move(result).error().message();
      return -1;
    }
    EXPECT_TRUE(std::move(result).value().metadata.key_frame);
    return base::span(
        GetMockDelegate()->picture_params_.LoopFilter.LoopFilterLevel)[0];
  }

  // Encodes a single key frame and returns the produced bitstream, which is a
  // complete temporal unit: the header OBUs the delegate packs, followed by
  // `kDummyTileGroupObu` as the encoder output.
  std::vector<uint8_t> EncodeKeyFrame(
      const VideoEncodeAccelerator::Config& config,
      const gfx::ColorSpace& color_space,
      const gfx::HDRMetadata& hdr_metadata,
      const VideoEncoder::EncodeOptions& options =
          VideoEncoder::EncodeOptions()) {
    auto input_frame =
        CreateResource(config.input_visible_size, config.input_format);
    // The metadata resource has to be large enough for the AV1 post encode
    // values, independently of how large the encoded bitstream is.
    constexpr size_t kMetadataSize = 4096;
    constexpr size_t kBufferSize = 1024;
    auto shared_memory = base::UnsafeSharedMemoryRegion::Create(kBufferSize);
    BitstreamBuffer bitstream_buffer(0, shared_memory.Duplicate(), kBufferSize);
    EXPECT_CALL(*GetVideoEncoderWrapper(), Encode)
        .WillOnce(Return(EncoderStatus::Codes::kOk));
    EXPECT_CALL(*GetVideoEncoderWrapper(), GetEncoderOutputMetadata)
        .WillRepeatedly(
            [&] { return GetEncoderOutputMetadataResourceMap(kMetadataSize); });
    EXPECT_CALL(*GetMockDelegate(), GetEncodedBitstreamWrittenBytesCount(_))
        .WillRepeatedly(Return(kDummyTileGroupObu.size()));
    EXPECT_CALL(*GetVideoEncoderWrapper(), ReadbackBitstream)
        .WillOnce([](base::span<uint8_t> buffer) {
          EXPECT_EQ(buffer.size(), kDummyTileGroupObu.size());
          buffer.copy_from(base::span(kDummyTileGroupObu));
          return EncoderStatus::Codes::kOk;
        });

    auto result = encoder_delegate_->Encode(
        {input_frame.Get()}, gfx::Rect(config.input_visible_size), color_space,
        bitstream_buffer, options, hdr_metadata);
    if (!result.has_value()) {
      ADD_FAILURE() << "Encode() failed: "
                    << std::move(result).error().message();
      return {};
    }
    BitstreamBufferMetadata metadata = std::move(result).value().metadata;
    EXPECT_TRUE(metadata.key_frame);
    base::WritableSharedMemoryMapping map = shared_memory.Map();
    base::span bitstream =
        map.GetMemoryAsSpan<uint8_t>().first(metadata.payload_size_bytes);
    return std::vector<uint8_t>(bitstream.begin(), bitstream.end());
  }

  // Parses `bitstream` as a single AV1 temporal unit. The parsed sequence
  // header is available afterwards through `parser_`.
  libgav1::StatusCode ParseTemporalUnit(base::span<const uint8_t> bitstream,
                                        libgav1::RefCountedBufferPtr* frame) {
    parser_ = base::WrapUnique(new (std::nothrow) libgav1::ObuParser(
        bitstream.data(), bitstream.size(), 0, buffer_pool_.get(),
        av1_decoder_state_.get()));
    return parser_->ParseOneFrame(frame);
  }

  Microsoft::WRL::ComPtr<D3D12DeviceMock> device_;
  Microsoft::WRL::ComPtr<D3D12VideoDevice3Mock> video_device3_;
  AV1BitstreamBuilder::FrameHeader frame_header_{};
  // Answer of the mocked FRAME_SUBREGION_LAYOUT_CONFIG query.
  struct LayoutConfigAnswer {
    HRESULT hr = S_OK;
    bool is_supported = true;
    UINT tile_size_bytes_minus_1 = 0;
    bool use_128_superblocks = false;
    std::optional<UINT64> adjusted_row_count;
    std::optional<UINT64> adjusted_context_update_tile_id;
  };
  LayoutConfigAnswer layout_config_;

  // PostEncodeValuesFlags reported by the mock.
  D3D12_VIDEO_ENCODER_AV1_POST_ENCODE_VALUES_FLAGS post_encode_values_flags_ =
      D3D12_VIDEO_ENCODER_AV1_POST_ENCODE_VALUES_FLAG_NONE;

  // If set, the mocked SUPPORT1 query rejects UNIFORM_GRID_PARTITION.
  std::optional<D3D12_VIDEO_ENCODER_VALIDATION_FLAGS> multi_tile_rejection_;
  // SubregionFrameEncoding of each SUPPORT1 query.
  std::vector<D3D12_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_MODE> support1_modes_;

  std::unique_ptr<libgav1::BufferPool> buffer_pool_;
  std::unique_ptr<libgav1::DecoderState> av1_decoder_state_;
  std::unique_ptr<libgav1::ObuParser> parser_;
};

TEST_F(D3D12VideoEncodeAV1DelegateTest, GetSupportedProfiles) {
  // Default mock leaves MaxSupportedLevel zero-initialized (Level 2.0).
  std::vector<D3D12VideoEncodeDelegate::SupportedProfileInfo>
      expected_profiles = {{AV1PROFILE_PROFILE_MAIN,
                            {PIXEL_FORMAT_NV12, PIXEL_FORMAT_P010LE},
                            {4423680ull, 147456ull, 2048u, 1152u}}};
  EXPECT_CALL(*video_device3_.Get(), CheckFeatureSupport).Times(6);
  auto profiles = D3D12VideoEncodeAV1Delegate::GetSupportedProfiles(
      video_device3_.Get(), gpu::GpuDriverBugWorkarounds());
  EXPECT_EQ(profiles, expected_profiles);
}

TEST_F(D3D12VideoEncodeAV1DelegateTest,
       GetSupportedProfiles_ReportsMaxDisplayRateFromLevel) {
  ON_CALL(*video_device3_.Get(), CheckFeatureSupport(_, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO feature, void* pFeatureSupportData,
                        UINT FeatureSupportDataSize) -> HRESULT {
        if (feature == D3D12_FEATURE_VIDEO_ENCODER_CODEC) {
          auto* feature_data =
              static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC*>(
                  pFeatureSupportData);
          feature_data->IsSupported =
              feature_data->Codec == D3D12_VIDEO_ENCODER_CODEC_AV1;
        } else if (feature == D3D12_FEATURE_VIDEO_ENCODER_PROFILE_LEVEL) {
          auto* feature_data =
              static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_PROFILE_LEVEL*>(
                  pFeatureSupportData);
          feature_data->IsSupported = (*feature_data->Profile.pAV1Profile ==
                                       D3D12_VIDEO_ENCODER_AV1_PROFILE_MAIN);
          feature_data->MaxSupportedLevel.pAV1LevelSetting->Level =
              D3D12_VIDEO_ENCODER_AV1_LEVELS_5_1;
        } else if (feature == D3D12_FEATURE_VIDEO_ENCODER_INPUT_FORMAT) {
          auto* feature_data =
              static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_INPUT_FORMAT*>(
                  pFeatureSupportData);
          feature_data->IsSupported = feature_data->Format == DXGI_FORMAT_NV12;
        }
        return S_OK;
      });
  auto profiles = D3D12VideoEncodeAV1Delegate::GetSupportedProfiles(
      video_device3_.Get(), gpu::GpuDriverBugWorkarounds());
  // AV1 Level 5.1 has MaxDisplayRate = 534,773,760, MaxPicSize = 8,912,896,
  // MaxHSize = 8192, MaxVSize = 4352.
  EXPECT_THAT(profiles, testing::ElementsAre(
                            D3D12VideoEncodeDelegate::SupportedProfileInfo{
                                AV1PROFILE_PROFILE_MAIN,
                                {PIXEL_FORMAT_NV12},
                                {534773760ull, 8912896ull, 8192u, 4352u}}));
}

TEST_F(D3D12VideoEncodeAV1DelegateTest,
       GetSupportedProfiles_IgnoresDraftLevel7x) {
  ON_CALL(*video_device3_.Get(), CheckFeatureSupport(_, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO feature, void* pFeatureSupportData,
                        UINT) -> HRESULT {
        if (feature == D3D12_FEATURE_VIDEO_ENCODER_CODEC) {
          auto* feature_data =
              static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC*>(
                  pFeatureSupportData);
          feature_data->IsSupported =
              feature_data->Codec == D3D12_VIDEO_ENCODER_CODEC_AV1;
        } else if (feature == D3D12_FEATURE_VIDEO_ENCODER_OUTPUT_RESOLUTION) {
          auto* output_resolution =
              static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_OUTPUT_RESOLUTION*>(
                  pFeatureSupportData);
          output_resolution->IsSupported = true;
          output_resolution->MinResolutionSupported = {1280, 720};
          output_resolution->MaxResolutionSupported = {3840, 2160};
        } else if (feature ==
                   D3D12_FEATURE_VIDEO_ENCODER_OUTPUT_RESOLUTION_RATIOS_COUNT) {
          static_cast<
              D3D12_FEATURE_DATA_VIDEO_ENCODER_OUTPUT_RESOLUTION_RATIOS_COUNT*>(
              pFeatureSupportData)
              ->ResolutionRatiosCount = 1;
        } else if (feature == D3D12_FEATURE_VIDEO_ENCODER_RATE_CONTROL_MODE) {
          static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_RATE_CONTROL_MODE*>(
              pFeatureSupportData)
              ->IsSupported = true;
        } else if (feature == D3D12_FEATURE_VIDEO_ENCODER_PROFILE_LEVEL) {
          auto* feature_data =
              static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_PROFILE_LEVEL*>(
                  pFeatureSupportData);
          feature_data->IsSupported = (*feature_data->Profile.pAV1Profile ==
                                       D3D12_VIDEO_ENCODER_AV1_PROFILE_MAIN);
          feature_data->MaxSupportedLevel.pAV1LevelSetting->Level =
              D3D12_VIDEO_ENCODER_AV1_LEVELS_7_0;
        } else if (feature == D3D12_FEATURE_VIDEO_ENCODER_INPUT_FORMAT) {
          auto* feature_data =
              static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_INPUT_FORMAT*>(
                  pFeatureSupportData);
          feature_data->IsSupported = feature_data->Format == DXGI_FORMAT_NV12;
        }
        return S_OK;
      });
  auto delegate_profiles = D3D12VideoEncodeAV1Delegate::GetSupportedProfiles(
      video_device3_.Get(), gpu::GpuDriverBugWorkarounds());
  EXPECT_THAT(
      delegate_profiles,
      testing::ElementsAre(D3D12VideoEncodeDelegate::SupportedProfileInfo{
          AV1PROFILE_PROFILE_MAIN,
          {PIXEL_FORMAT_NV12},
          D3D12VideoEncodeDelegate::LevelLimits{}}));

  auto supported_profiles = D3D12VideoEncodeDelegate::GetSupportedProfiles(
      video_device3_.Get(), gpu::GpuDriverBugWorkarounds{},
      {D3D12_VIDEO_ENCODER_CODEC_AV1});
  ASSERT_EQ(supported_profiles.size(), 1u);
  EXPECT_EQ(supported_profiles[0].max_resolution, gfx::Size(3840, 2160));
  EXPECT_EQ(supported_profiles[0].max_framerate_numerator, 30u);
}

TEST_F(D3D12VideoEncodeAV1DelegateTest,
       SupportedProfilesEnforceMaxVSizeForPortraitAndMaxResolution) {
  // AV1 Level 5.1 has MaxPicSize = 8,912,896, MaxHSize = 8192, MaxVSize =
  // 4352. 1920x4608 fits MaxPicSize (8,847,360 <= 8,912,896) and MaxHSize,
  // but exceeds MaxVSize, so it falls back to 30 fps.
  ON_CALL(*video_device3_.Get(), CheckFeatureSupport(_, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO feature, void* pFeatureSupportData,
                        UINT) -> HRESULT {
        if (feature == D3D12_FEATURE_VIDEO_ENCODER_CODEC) {
          auto* feature_data =
              static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC*>(
                  pFeatureSupportData);
          feature_data->IsSupported =
              feature_data->Codec == D3D12_VIDEO_ENCODER_CODEC_AV1;
        } else if (feature == D3D12_FEATURE_VIDEO_ENCODER_OUTPUT_RESOLUTION) {
          auto* output_resolution =
              static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_OUTPUT_RESOLUTION*>(
                  pFeatureSupportData);
          output_resolution->IsSupported = true;
          output_resolution->MinResolutionSupported = {1280, 720};
          output_resolution->MaxResolutionSupported = {1920, 4608};
        } else if (feature ==
                   D3D12_FEATURE_VIDEO_ENCODER_OUTPUT_RESOLUTION_RATIOS_COUNT) {
          static_cast<
              D3D12_FEATURE_DATA_VIDEO_ENCODER_OUTPUT_RESOLUTION_RATIOS_COUNT*>(
              pFeatureSupportData)
              ->ResolutionRatiosCount = 1;
        } else if (feature == D3D12_FEATURE_VIDEO_ENCODER_RATE_CONTROL_MODE) {
          static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_RATE_CONTROL_MODE*>(
              pFeatureSupportData)
              ->IsSupported = true;
        } else if (feature == D3D12_FEATURE_VIDEO_ENCODER_PROFILE_LEVEL) {
          auto* feature_data =
              static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_PROFILE_LEVEL*>(
                  pFeatureSupportData);
          feature_data->IsSupported = (*feature_data->Profile.pAV1Profile ==
                                       D3D12_VIDEO_ENCODER_AV1_PROFILE_MAIN);
          feature_data->MaxSupportedLevel.pAV1LevelSetting->Level =
              D3D12_VIDEO_ENCODER_AV1_LEVELS_5_1;
        } else if (feature == D3D12_FEATURE_VIDEO_ENCODER_INPUT_FORMAT) {
          auto* feature_data =
              static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_INPUT_FORMAT*>(
                  pFeatureSupportData);
          feature_data->IsSupported = feature_data->Format == DXGI_FORMAT_NV12;
        }
        return S_OK;
      });

  auto supported_profiles = D3D12VideoEncodeDelegate::GetSupportedProfiles(
      video_device3_.Get(), gpu::GpuDriverBugWorkarounds{},
      {D3D12_VIDEO_ENCODER_CODEC_AV1});
  std::vector<std::pair<gfx::Size, uint32_t>> tiers;
  for (const auto& supported_profile : supported_profiles) {
    tiers.emplace_back(supported_profile.max_resolution,
                       supported_profile.max_framerate_numerator);
  }
  EXPECT_THAT(tiers,
              testing::ElementsAre(std::make_pair(gfx::Size(1920, 1080), 257u),
                                   std::make_pair(gfx::Size(1920, 4608), 30u)));
}

TEST_F(D3D12VideoEncodeAV1DelegateTest, GetSupportedProfiles_HighProfile) {
  // Simulate only AV1 high profile is supported and only PIXEL_FORMAT_ABGR is
  // supported for it. Patch the mock to only support high profile and ABGR
  // format.
  ON_CALL(*video_device3_.Get(), CheckFeatureSupport(_, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO feature, void* pFeatureSupportData,
                        UINT FeatureSupportDataSize) -> HRESULT {
        if (feature == D3D12_FEATURE_VIDEO_ENCODER_CODEC) {
          auto* feature_data =
              static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC*>(
                  pFeatureSupportData);
          feature_data->IsSupported =
              feature_data->Codec == D3D12_VIDEO_ENCODER_CODEC_AV1;
        } else if (feature == D3D12_FEATURE_VIDEO_ENCODER_PROFILE_LEVEL) {
          auto* feature_data =
              static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_PROFILE_LEVEL*>(
                  pFeatureSupportData);
          CHECK_EQ(feature_data->Codec, D3D12_VIDEO_ENCODER_CODEC_AV1);
          CHECK(feature_data->Profile.pAV1Profile);
          feature_data->IsSupported = (*feature_data->Profile.pAV1Profile ==
                                       D3D12_VIDEO_ENCODER_AV1_PROFILE_HIGH);
        } else if (feature == D3D12_FEATURE_VIDEO_ENCODER_INPUT_FORMAT) {
          auto* feature_data =
              static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_INPUT_FORMAT*>(
                  pFeatureSupportData);
          CHECK_EQ(feature_data->Codec, D3D12_VIDEO_ENCODER_CODEC_AV1);
          CHECK_EQ(*feature_data->Profile.pAV1Profile,
                   D3D12_VIDEO_ENCODER_AV1_PROFILE_HIGH);
          feature_data->IsSupported = feature_data->Format == DXGI_FORMAT_AYUV;
        } else if (feature ==
                   D3D12_FEATURE_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT) {
          auto* feature_data = static_cast<
              D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT*>(
              pFeatureSupportData);
          CHECK_EQ(feature_data->Codec, D3D12_VIDEO_ENCODER_CODEC_AV1);
          CHECK_LE(*feature_data->Profile.pAV1Profile,
                   D3D12_VIDEO_ENCODER_AV1_PROFILE_HIGH);
          auto* av1_support = feature_data->CodecSupportLimits.pAV1Support;
          av1_support->SupportedInterpolationFilters =
              D3D12_VIDEO_ENCODER_AV1_INTERPOLATION_FILTERS_FLAG_EIGHTTAP;
          av1_support->SupportedFeatureFlags =
              D3D12_VIDEO_ENCODER_AV1_FEATURE_FLAG_CDEF_FILTERING |
              D3D12_VIDEO_ENCODER_AV1_FEATURE_FLAG_ORDER_HINT_TOOLS |
              D3D12_VIDEO_ENCODER_AV1_FEATURE_FLAG_LOOP_RESTORATION_FILTER |
              D3D12_VIDEO_ENCODER_AV1_FEATURE_FLAG_REDUCED_TX_SET;
          av1_support->RequiredFeatureFlags =
              D3D12_VIDEO_ENCODER_AV1_FEATURE_FLAG_LOOP_RESTORATION_FILTER;
          feature_data->IsSupported = true;
        } else if (feature == D3D12_FEATURE_VIDEO_ENCODER_SUPPORT1) {
          auto* feature_data =
              static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_SUPPORT1*>(
                  pFeatureSupportData);
          CHECK_EQ(feature_data->Codec, D3D12_VIDEO_ENCODER_CODEC_AV1);
          feature_data->SupportFlags =
              D3D12_VIDEO_ENCODER_SUPPORT_FLAG_GENERAL_SUPPORT_OK;
        }
        return S_OK;
      });
  std::vector<D3D12VideoEncodeDelegate::SupportedProfileInfo>
      expected_profiles = {{AV1PROFILE_PROFILE_HIGH,
                            {PIXEL_FORMAT_ABGR},
                            {4423680ull, 147456ull, 2048u, 1152u}}};
  auto profiles = D3D12VideoEncodeAV1Delegate::GetSupportedProfiles(
      video_device3_.Get(), gpu::GpuDriverBugWorkarounds());
  EXPECT_EQ(profiles, expected_profiles);
}

TEST_F(D3D12VideoEncodeAV1DelegateTest,
       GetSupportedProfiles_HighProfile10Bit444) {
  // Simulate a driver that supports AV1 high profile for both the 8 bit and
  // 10 bit 4:4:4 variants, accepting AYUV and Y410 inputs.
  ON_CALL(*video_device3_.Get(), CheckFeatureSupport(_, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO feature, void* pFeatureSupportData,
                        UINT FeatureSupportDataSize) -> HRESULT {
        if (feature == D3D12_FEATURE_VIDEO_ENCODER_CODEC) {
          auto* feature_data =
              static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC*>(
                  pFeatureSupportData);
          feature_data->IsSupported =
              feature_data->Codec == D3D12_VIDEO_ENCODER_CODEC_AV1;
        } else if (feature == D3D12_FEATURE_VIDEO_ENCODER_PROFILE_LEVEL) {
          auto* feature_data =
              static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_PROFILE_LEVEL*>(
                  pFeatureSupportData);
          CHECK_EQ(feature_data->Codec, D3D12_VIDEO_ENCODER_CODEC_AV1);
          CHECK(feature_data->Profile.pAV1Profile);
          feature_data->IsSupported = (*feature_data->Profile.pAV1Profile ==
                                       D3D12_VIDEO_ENCODER_AV1_PROFILE_HIGH);
        } else if (feature == D3D12_FEATURE_VIDEO_ENCODER_INPUT_FORMAT) {
          auto* feature_data =
              static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_INPUT_FORMAT*>(
                  pFeatureSupportData);
          CHECK_EQ(feature_data->Codec, D3D12_VIDEO_ENCODER_CODEC_AV1);
          CHECK_EQ(*feature_data->Profile.pAV1Profile,
                   D3D12_VIDEO_ENCODER_AV1_PROFILE_HIGH);
          feature_data->IsSupported =
              feature_data->Format == DXGI_FORMAT_AYUV ||
              feature_data->Format == DXGI_FORMAT_Y410;
        }
        return S_OK;
      });
  std::vector<D3D12VideoEncodeDelegate::SupportedProfileInfo>
      expected_profiles = {{AV1PROFILE_PROFILE_HIGH,
                            {PIXEL_FORMAT_P410LE},
                            {4423680ull, 147456ull, 2048u, 1152u}},
                           {AV1PROFILE_PROFILE_HIGH,
                            {PIXEL_FORMAT_ABGR},
                            {4423680ull, 147456ull, 2048u, 1152u}}};
  auto profiles = D3D12VideoEncodeAV1Delegate::GetSupportedProfiles(
      video_device3_.Get(), gpu::GpuDriverBugWorkarounds());
  EXPECT_EQ(profiles, expected_profiles);
}

// With the d3d12_encode_packed_format_dpb_sizing workaround active, the
// reference-only textures must match the recon layout the Intel driver
// allocates internally, like the HEVC delegates do. The fixture's coded size
// is 1280x720, which both dimensions 64-align to 1280x768; the height then
// grows by the format's chroma factor, so Y410 textures are 1280x1152, while
// AYUV textures stay 1280x720.
TEST_F(D3D12VideoEncodeAV1DelegateTest,
       ReferenceTextureSizingWithPackedFormatWorkaround) {
  AllowAV1HighProfile();

  // The delegate only commits the reference textures, so the captured
  // descriptors are exactly the DPB resources.
  std::vector<D3D12_RESOURCE_DESC> committed_resource_descs;
  ON_CALL(*device_.Get(), CreateCommittedResource)
      .WillByDefault([&](const D3D12_HEAP_PROPERTIES*, D3D12_HEAP_FLAGS,
                         const D3D12_RESOURCE_DESC* desc, D3D12_RESOURCE_STATES,
                         const D3D12_CLEAR_VALUE*, REFIID, void**) {
        committed_resource_descs.push_back(*desc);
        return S_OK;
      });

  gpu::GpuDriverBugWorkarounds gpu_workarounds;
  gpu_workarounds.d3d12_encode_packed_format_dpb_sizing = true;

  const struct {
    VideoPixelFormat input_format;
    DXGI_FORMAT reference_format;
    gfx::Size expected_reference_size;
  } kCases[] = {
      {PIXEL_FORMAT_ABGR, DXGI_FORMAT_AYUV, {1280, 720}},
      {PIXEL_FORMAT_P410LE, DXGI_FORMAT_Y410, {1280, 1152}},
  };
  for (const auto& test_case : kCases) {
    committed_resource_descs.clear();
    auto encoder_delegate = std::make_unique<MockD3D12VideoEncodeAV1Delegate>(
        video_device3_, gpu_workarounds);
    encoder_delegate->SetFactoriesForTesting(
        base::BindRepeating(&CreateVideoEncoderWrapper),
        base::BindRepeating(&CreateVideoProcessorWrapper));

    VideoEncodeAccelerator::Config config = GetDefaultConfig();
    config.output_profile = AV1PROFILE_PROFILE_HIGH;
    config.input_format = test_case.input_format;
    ASSERT_TRUE(encoder_delegate->Initialize(config).is_ok())
        << "input format: " << test_case.input_format;

    int reference_texture_count = 0;
    for (const D3D12_RESOURCE_DESC& desc : committed_resource_descs) {
      if (desc.Format != test_case.reference_format) {
        continue;
      }
      ++reference_texture_count;
      EXPECT_EQ(desc.Width,
                static_cast<UINT64>(test_case.expected_reference_size.width()));
      EXPECT_EQ(desc.Height,
                static_cast<UINT>(test_case.expected_reference_size.height()));
    }
    EXPECT_GT(reference_texture_count, 0)
        << "input format: " << test_case.input_format;
  }
}

TEST_F(D3D12VideoEncodeAV1DelegateTest, InitializeHighProfile10Bit444) {
  // The delegate picks Y410 for 10 bit 4:4:4 input and signals 10 bit in the
  // sequence header.
  AllowAV1HighProfile();
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.output_profile = AV1PROFILE_PROFILE_HIGH;
  config.input_format = PIXEL_FORMAT_P410LE;
  ASSERT_TRUE(encoder_delegate_->Initialize(config).is_ok());
  EXPECT_EQ(encoder_delegate_->GetInputFormat(), DXGI_FORMAT_Y410);
  EXPECT_EQ(GetSequenceHeader().bit_depth, 10u);
}

TEST_F(D3D12VideoEncodeAV1DelegateTest,
       InitializeHighProfile8Bit444WithSubsampledInput) {
  // A subsampled 8 bit input is upconverted to AYUV, the 8 bit 4:4:4 input
  // format, preserving the behavior from before 10 bit support was added.
  AllowAV1HighProfile();
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.output_profile = AV1PROFILE_PROFILE_HIGH;
  ASSERT_TRUE(encoder_delegate_->Initialize(config).is_ok());
  EXPECT_EQ(encoder_delegate_->GetInputFormat(), DXGI_FORMAT_AYUV);
  EXPECT_EQ(GetSequenceHeader().bit_depth, 8u);
}

// Resolutions within the AV1 spec's single-tile limits keep using FULL_FRAME.
TEST_F(D3D12VideoEncodeAV1DelegateTest,
       InitializeKeepsFullFrameForSmallResolution) {
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  ASSERT_TRUE(encoder_delegate_->Initialize(config).is_ok());
  EXPECT_EQ(GetNumTiles(), 1u);
  EXPECT_EQ(GetSelectedLayoutMode(),
            D3D12_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_MODE_FULL_FRAME);
  // The driver's level 4.0 already covers 1280x720.
  EXPECT_EQ(GetSequenceHeader().level[0],
            static_cast<uint8_t>(D3D12_VIDEO_ENCODER_AV1_LEVELS_4_0));
}

// 4096x4096 exceeds MAX_TILE_AREA as one tile.
TEST_F(D3D12VideoEncodeAV1DelegateTest,
       InitializeUsesMultiTileForLargeResolution) {
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.input_visible_size = gfx::Size(4096, 4096);
  ASSERT_TRUE(encoder_delegate_->Initialize(config).is_ok());
  EXPECT_GT(GetNumTiles(), 1u);
  EXPECT_EQ(
      GetSelectedLayoutMode(),
      D3D12_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_MODE_UNIFORM_GRID_PARTITION);
  // The mocked level 4.0 is too low for 4096x4096; 6.0 is the lowest that
  // covers it.
  EXPECT_EQ(GetSequenceHeader().level[0],
            static_cast<uint8_t>(D3D12_VIDEO_ENCODER_AV1_LEVELS_6_0));
}

TEST_F(D3D12VideoEncodeAV1DelegateTest,
       InitializeMultiTileUsesQueriedTileSizeBytes) {
  layout_config_.tile_size_bytes_minus_1 = 1;
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.input_visible_size = gfx::Size(4096, 4096);
  ASSERT_TRUE(encoder_delegate_->Initialize(config).is_ok());
  EXPECT_EQ(GetTileSizeBytesMinus1(), 1u);
}

// Without the queried TileSizeBytes there is no multi-tile fallback.
TEST_F(D3D12VideoEncodeAV1DelegateTest,
       InitializeMultiTileFailsWhenLayoutQueryFails) {
  layout_config_.hr = E_INVALIDARG;
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.input_visible_size = gfx::Size(4096, 4096);
  EXPECT_EQ(encoder_delegate_->Initialize(config).code(),
            EncoderStatus::Codes::kEncoderUnsupportedConfig);
}

TEST_F(D3D12VideoEncodeAV1DelegateTest,
       InitializeMultiTileFailsWhenLayoutRejected) {
  layout_config_.is_supported = false;
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.input_visible_size = gfx::Size(4096, 4096);
  EXPECT_EQ(encoder_delegate_->Initialize(config).code(),
            EncoderStatus::Codes::kEncoderUnsupportedConfig);
}

// tile_size_bytes_minus_1 is 2 bits.
TEST_F(D3D12VideoEncodeAV1DelegateTest,
       InitializeMultiTileFailsOnInvalidTileSizeBytes) {
  layout_config_.tile_size_bytes_minus_1 = 4;
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.input_visible_size = gfx::Size(4096, 4096);
  EXPECT_EQ(encoder_delegate_->Initialize(config).code(),
            EncoderStatus::Codes::kEncoderHardwareDriverError);
}

TEST_F(D3D12VideoEncodeAV1DelegateTest,
       InitializeMultiTileFailsWith128x128Superblocks) {
  layout_config_.use_128_superblocks = true;
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.input_visible_size = gfx::Size(4096, 4096);
  EXPECT_EQ(encoder_delegate_->Initialize(config).code(),
            EncoderStatus::Codes::kEncoderUnsupportedConfig);
}

TEST_F(D3D12VideoEncodeAV1DelegateTest,
       InitializeMultiTileFailsWhenDriverAdjustsGrid) {
  layout_config_.adjusted_row_count = 1;
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.input_visible_size = gfx::Size(4096, 4096);
  EXPECT_EQ(encoder_delegate_->Initialize(config).code(),
            EncoderStatus::Codes::kEncoderHardwareDriverError);
}

// No single-tile fallback when the driver rejects the tile grid.
TEST_F(D3D12VideoEncodeAV1DelegateTest,
       InitializeMultiTileFailsWhenTileGridRejected) {
  for (
      const D3D12_VIDEO_ENCODER_VALIDATION_FLAGS rejection :
      {D3D12_VIDEO_ENCODER_VALIDATION_FLAG_SUBREGION_LAYOUT_DATA_NOT_SUPPORTED,
       D3D12_VIDEO_ENCODER_VALIDATION_FLAG_SUBREGION_LAYOUT_MODE_NOT_SUPPORTED}) {
    SCOPED_TRACE(static_cast<uint32_t>(rejection));
    multi_tile_rejection_ = rejection;
    support1_modes_.clear();
    VideoEncodeAccelerator::Config config = GetDefaultConfig();
    config.input_visible_size = gfx::Size(4096, 4096);
    EXPECT_EQ(encoder_delegate_->Initialize(config).code(),
              EncoderStatus::Codes::kEncoderUnsupportedConfig);
    // No retry and no FULL_FRAME fallback.
    EXPECT_THAT(
        support1_modes_,
        ::testing::ElementsAre(
            D3D12_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_MODE_UNIFORM_GRID_PARTITION));
  }
}

// The emitted sequence header must signal 10 bit depth when encoding 10 bit
// 4:4:4 high profile content from a Y410 input frame.
TEST_F(D3D12VideoEncodeAV1DelegateTest, EncodeHighProfile10Bit444Frame) {
  AllowAV1HighProfile();
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.output_profile = AV1PROFILE_PROFILE_HIGH;
  config.input_format = PIXEL_FORMAT_P410LE;
  ASSERT_TRUE(encoder_delegate_->Initialize(config).is_ok());

  // A 10 bit 4:4:4 frame already in the encoder's Y410 input format needs no
  // video processor pass.
  auto input_frame = MakeComPtr<NiceMock<D3D12ResourceMock>>();
  EXPECT_CALL(*input_frame.Get(), GetDesc())
      .WillOnce(Return(D3D12_RESOURCE_DESC{
          .Width = static_cast<UINT64>(config.input_visible_size.width()),
          .Height = static_cast<UINT>(config.input_visible_size.height()),
          .Format = DXGI_FORMAT_Y410,
      }));
  constexpr size_t kBufferSize = 4096;
  constexpr size_t kStreamSize = 3072;
  auto shared_memory = base::UnsafeSharedMemoryRegion::Create(kBufferSize);
  BitstreamBuffer bitstream_buffer(0, shared_memory.Duplicate(), kBufferSize);
  EXPECT_CALL(*GetVideoEncoderWrapper(), Encode)
      .WillOnce(Return(EncoderStatus::Codes::kOk));
  EXPECT_CALL(*GetVideoEncoderWrapper(), GetEncoderOutputMetadata)
      .WillRepeatedly(
          [&] { return GetEncoderOutputMetadataResourceMap(kStreamSize); });
  EXPECT_CALL(*GetMockDelegate(), GetEncodedBitstreamWrittenBytesCount(_))
      .WillRepeatedly(Return(kStreamSize));

  auto result = encoder_delegate_->Encode(
      {input_frame.Get()}, gfx::Rect(config.input_visible_size),
      gfx::ColorSpace::CreateREC709(), bitstream_buffer,
      VideoEncoder::EncodeOptions());
  ASSERT_TRUE(result.has_value());
  auto [bitstream_buffer_id, metadata] = std::move(result).value();
  EXPECT_EQ(bitstream_buffer_id, bitstream_buffer.id());
  EXPECT_TRUE(metadata.key_frame);

  base::WritableSharedMemoryMapping map = shared_memory.Map();
  base::span bitstream =
      map.GetMemoryAsSpan<uint8_t>().first(metadata.payload_size_bytes);
  libgav1::RefCountedBufferPtr frame;
  ASSERT_EQ(ParseTemporalUnit(bitstream, &frame), libgav1::kStatusOk);
  ASSERT_NE(frame, nullptr);
  const libgav1::ColorConfig& color_config =
      parser_->sequence_header().color_config;
  EXPECT_EQ(color_config.bitdepth, 10);
}

TEST_F(D3D12VideoEncodeAV1DelegateTest,
       GetSupportedProfiles_WorkaroundLimitsToMain) {
  // Simulate a driver that supports all three AV1 profiles (Main, High, Pro).
  ON_CALL(*video_device3_.Get(), CheckFeatureSupport(_, _, _))
      .WillByDefault([](D3D12_FEATURE_VIDEO feature, void* pFeatureSupportData,
                        UINT FeatureSupportDataSize) -> HRESULT {
        if (feature == D3D12_FEATURE_VIDEO_ENCODER_CODEC) {
          auto* feature_data =
              static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC*>(
                  pFeatureSupportData);
          feature_data->IsSupported =
              feature_data->Codec == D3D12_VIDEO_ENCODER_CODEC_AV1;
        } else if (feature == D3D12_FEATURE_VIDEO_ENCODER_PROFILE_LEVEL) {
          auto* feature_data =
              static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_PROFILE_LEVEL*>(
                  pFeatureSupportData);
          CHECK_EQ(feature_data->Codec, D3D12_VIDEO_ENCODER_CODEC_AV1);
          // All profiles are supported by the driver.
          feature_data->IsSupported = true;
        } else if (feature == D3D12_FEATURE_VIDEO_ENCODER_INPUT_FORMAT) {
          auto* feature_data =
              static_cast<D3D12_FEATURE_DATA_VIDEO_ENCODER_INPUT_FORMAT*>(
                  pFeatureSupportData);
          CHECK_EQ(feature_data->Codec, D3D12_VIDEO_ENCODER_CODEC_AV1);
          feature_data->IsSupported = true;
        }
        return S_OK;
      });

  // With the workaround enabled, only Main profile should be returned even
  // though the driver claims to support all profiles.
  gpu::GpuDriverBugWorkarounds workarounds;
  workarounds.limit_d3d12_av1_profile_to_main = true;
  auto profiles = D3D12VideoEncodeAV1Delegate::GetSupportedProfiles(
      video_device3_.Get(), workarounds);
  ASSERT_EQ(profiles.size(), 1u);
  EXPECT_EQ(profiles[0].profile, AV1PROFILE_PROFILE_MAIN);
}

TEST_F(D3D12VideoEncodeAV1DelegateTest, UnsupportedProfile) {
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.output_profile = AV1PROFILE_PROFILE_HIGH;
  // P410LE selects the 10 bit 4:4:4 variant, so the request reaches the
  // profile gate and is rejected there; an input format that selects no
  // variant is rejected earlier as an unsupported config.
  config.input_format = PIXEL_FORMAT_P410LE;
  EXPECT_EQ(encoder_delegate_->Initialize(config).code(),
            EncoderStatus::Codes::kEncoderUnsupportedProfile);
}

TEST_F(D3D12VideoEncodeAV1DelegateTest, UnsupportedInputFormatForHighProfile) {
  // 10 bit 4:2:0 input selects no high profile variant and is rejected as an
  // unsupported config before the profile gate.
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.output_profile = AV1PROFILE_PROFILE_HIGH;
  config.input_format = PIXEL_FORMAT_P010LE;
  EXPECT_EQ(encoder_delegate_->Initialize(config).code(),
            EncoderStatus::Codes::kEncoderUnsupportedConfig);
}

TEST_F(D3D12VideoEncodeAV1DelegateTest, EncodeFrame) {
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  EXPECT_TRUE(encoder_delegate_->Initialize(config).is_ok());
  for (int i = 0; i < 3; i++) {
    auto input_frame = MakeComPtr<NiceMock<D3D12ResourceMock>>();
    EXPECT_CALL(*input_frame.Get(), GetDesc())
        .WillOnce(Return(D3D12_RESOURCE_DESC{
            .Width = static_cast<UINT64>(config.input_visible_size.width()),
            .Height = static_cast<UINT>(config.input_visible_size.height()),
            .Format = VideoPixelFormatToDxgiFormat(config.input_format),
        }));
    // AV1 output metadata includes post encode syntax values, so we need
    // larger buffer.
    constexpr size_t kBufferSize = 4096;
    constexpr size_t kStreamSize = 3072;
    auto shared_memory = base::UnsafeSharedMemoryRegion::Create(kBufferSize);
    BitstreamBuffer bitstream_buffer(
        base::RandIntInclusive(0, 7 /*MaxDPBSize - 1*/),
        shared_memory.Duplicate(), kBufferSize);
    EXPECT_CALL(*GetVideoEncoderWrapper(), Encode)
        .WillOnce(Return(EncoderStatus::Codes::kOk));
    EXPECT_CALL(*GetVideoEncoderWrapper(), GetEncoderOutputMetadata)
        .WillRepeatedly(
            [&] { return GetEncoderOutputMetadataResourceMap(kStreamSize); });
    EXPECT_CALL(*GetMockDelegate(), GetEncodedBitstreamWrittenBytesCount(_))
        .WillRepeatedly(Return(kStreamSize));

    auto result = encoder_delegate_->Encode(
        {input_frame.Get()}, gfx::Rect(config.input_visible_size),
        gfx::ColorSpace::CreateSRGB(), bitstream_buffer,
        VideoEncoder::EncodeOptions());
    EXPECT_EQ(result.has_value(), true);
    auto [bitstream_buffer_id, metadata] = std::move(result).value();
    EXPECT_EQ(bitstream_buffer_id, bitstream_buffer.id());
    // The first frame of the sequence is expected as a keyframe.
    EXPECT_EQ(metadata.key_frame, (i == 0));
    EXPECT_GT(metadata.payload_size_bytes, kStreamSize);
    EXPECT_LE(metadata.payload_size_bytes, kBufferSize);
    EXPECT_GT(metadata.qp, 0);
  }
}

// AV1 main profile covers both 8 and 10 bit, so a P010 input must be encoded at
// 10 bit rather than being converted down to NV12.
TEST_F(D3D12VideoEncodeAV1DelegateTest, EncodeFrameWith10BitInput) {
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.input_format = PIXEL_FORMAT_P010LE;
  ASSERT_TRUE(encoder_delegate_->Initialize(config).is_ok());
  EXPECT_EQ(encoder_delegate_->GetInputFormat(), DXGI_FORMAT_P010);
  EXPECT_EQ(GetSequenceHeader().bit_depth, 10);

  auto input_frame = MakeComPtr<NiceMock<D3D12ResourceMock>>();
  EXPECT_CALL(*input_frame.Get(), GetDesc())
      .WillOnce(Return(D3D12_RESOURCE_DESC{
          .Width = static_cast<UINT64>(config.input_visible_size.width()),
          .Height = static_cast<UINT>(config.input_visible_size.height()),
          .Format = VideoPixelFormatToDxgiFormat(config.input_format),
      }));
  constexpr size_t kBufferSize = 4096;
  constexpr size_t kStreamSize = 3072;
  auto shared_memory = base::UnsafeSharedMemoryRegion::Create(kBufferSize);
  BitstreamBuffer bitstream_buffer(0, shared_memory.Duplicate(), kBufferSize);
  EXPECT_CALL(*GetVideoEncoderWrapper(), Encode)
      .WillOnce(Return(EncoderStatus::Codes::kOk));
  EXPECT_CALL(*GetVideoEncoderWrapper(), GetEncoderOutputMetadata)
      .WillRepeatedly(
          [&] { return GetEncoderOutputMetadataResourceMap(kStreamSize); });
  EXPECT_CALL(*GetMockDelegate(), GetEncodedBitstreamWrittenBytesCount(_))
      .WillRepeatedly(Return(kStreamSize));

  auto result = encoder_delegate_->Encode(
      {input_frame.Get()}, gfx::Rect(config.input_visible_size),
      gfx::ColorSpace::CreateHDR10(), bitstream_buffer,
      VideoEncoder::EncodeOptions());
  ASSERT_TRUE(result.has_value());
  auto [bitstream_buffer_id, metadata] = std::move(result).value();
  EXPECT_EQ(bitstream_buffer_id, bitstream_buffer.id());
  EXPECT_TRUE(metadata.key_frame);
  EXPECT_GT(metadata.payload_size_bytes, kStreamSize);
  EXPECT_LE(metadata.payload_size_bytes, kBufferSize);
}

TEST_F(D3D12VideoEncodeAV1DelegateTest, EncodeHDR10Frame) {
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.input_format = PIXEL_FORMAT_P010LE;
  ASSERT_TRUE(encoder_delegate_->Initialize(config).is_ok());

  gfx::HDRMetadata hdr_metadata;
  skhdr::MasteringDisplayColorVolume mdcv;
  // BT.2020 primaries in R, G, B order, followed by the D65 white point.
  mdcv.fDisplayPrimaries = {0.708f, 0.292f, 0.170f,  0.797f,
                            0.131f, 0.046f, 0.3127f, 0.3290f};
  mdcv.fMaximumDisplayMasteringLuminance = 1000.0f;
  mdcv.fMinimumDisplayMasteringLuminance = 0.05f;
  hdr_metadata.SetMDCV(mdcv);
  hdr_metadata.SetCLLI(
      skhdr::ContentLightLevelInformation::MakeUint16(/*maxCLL=*/1000,
                                                      /*maxFALL=*/400));

  std::vector<uint8_t> bitstream =
      EncodeKeyFrame(config, gfx::ColorSpace::CreateHDR10(), hdr_metadata);
  ASSERT_FALSE(bitstream.empty());

  libgav1::RefCountedBufferPtr frame;
  ASSERT_EQ(ParseTemporalUnit(bitstream, &frame), libgav1::kStatusOk);
  ASSERT_NE(frame, nullptr);

  // The sequence header must signal 10 bit BT.2020 PQ.
  const libgav1::ColorConfig& color_config =
      parser_->sequence_header().color_config;
  EXPECT_EQ(color_config.bitdepth, 10);
  EXPECT_EQ(color_config.color_primary, kLibgav1ColorPrimaryBt2020);
  EXPECT_EQ(color_config.transfer_characteristics,
            kLibgav1TransferCharacteristicsSmpte2084);
  EXPECT_EQ(color_config.matrix_coefficients,
            kLibgav1MatrixCoefficientsBt2020Ncl);

  const libgav1::ObuMetadata* metadata = parser_->metadata();
  ASSERT_NE(metadata, nullptr);

  // The content light level metadata OBU.
  ASSERT_TRUE(metadata->hdr_cll_set);
  EXPECT_EQ(metadata->hdr_cll.max_cll, 1000u);
  EXPECT_EQ(metadata->hdr_cll.max_fall, 400u);

  // The mastering display colour volume metadata OBU. Chromaticities are 0.16
  // fixed point, the maximum luminance 24.8 and the minimum luminance 18.14.
  // Scaling by a power of two is exact in floating point, so the rounded
  // results are deterministic.
  ASSERT_TRUE(metadata->hdr_mdcv_set);
  const libgav1::ObuMetadataHdrMdcv parsed_mdcv = metadata->hdr_mdcv;
  EXPECT_THAT(parsed_mdcv.primary_chromaticity_x,
              ElementsAreArray({46399u, 11141u, 8585u}));  // R, G, B x
  EXPECT_THAT(parsed_mdcv.primary_chromaticity_y,
              ElementsAreArray({19137u, 52232u, 3015u}));  // R, G, B y
  EXPECT_EQ(parsed_mdcv.white_point_chromaticity_x, 20493u);
  EXPECT_EQ(parsed_mdcv.white_point_chromaticity_y, 21561u);
  EXPECT_EQ(parsed_mdcv.luminance_max, 1000u * 256u);
  EXPECT_EQ(parsed_mdcv.luminance_min, 819u);  // 0.05 * 16384 = 819.2
}

// HLG needs no metadata OBU: the sequence header carries all the signalling.
TEST_F(D3D12VideoEncodeAV1DelegateTest, EncodeHLGFrame) {
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.input_format = PIXEL_FORMAT_P010LE;
  ASSERT_TRUE(encoder_delegate_->Initialize(config).is_ok());

  gfx::ColorSpace hlg_color_space(
      gfx::ColorSpace::PrimaryID::BT2020, gfx::ColorSpace::TransferID::HLG,
      gfx::ColorSpace::MatrixID::BT2020_NCL, gfx::ColorSpace::RangeID::LIMITED);
  std::vector<uint8_t> bitstream =
      EncodeKeyFrame(config, hlg_color_space, gfx::HDRMetadata());
  ASSERT_FALSE(bitstream.empty());

  libgav1::RefCountedBufferPtr frame;
  ASSERT_EQ(ParseTemporalUnit(bitstream, &frame), libgav1::kStatusOk);
  ASSERT_NE(frame, nullptr);

  const libgav1::ColorConfig& color_config =
      parser_->sequence_header().color_config;
  EXPECT_EQ(color_config.bitdepth, 10);
  EXPECT_EQ(color_config.color_primary, kLibgav1ColorPrimaryBt2020);
  EXPECT_EQ(color_config.transfer_characteristics,
            kLibgav1TransferCharacteristicsHlg);
  EXPECT_EQ(color_config.matrix_coefficients,
            kLibgav1MatrixCoefficientsBt2020Ncl);
  EXPECT_EQ(parser_->metadata(), nullptr);
}

// An 8 bit stream still gets the colour description, but no HDR metadata, since
// HDR10 static metadata only makes sense for a 10 bit stream.
TEST_F(D3D12VideoEncodeAV1DelegateTest, EncodeHDRFrameWith8BitInput) {
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  ASSERT_TRUE(encoder_delegate_->Initialize(config).is_ok());

  gfx::HDRMetadata hdr_metadata;
  hdr_metadata.SetCLLI(
      skhdr::ContentLightLevelInformation::MakeUint16(/*maxCLL=*/1000,
                                                      /*maxFALL=*/400));
  std::vector<uint8_t> bitstream =
      EncodeKeyFrame(config, gfx::ColorSpace::CreateHDR10(), hdr_metadata);
  ASSERT_FALSE(bitstream.empty());

  libgav1::RefCountedBufferPtr frame;
  ASSERT_EQ(ParseTemporalUnit(bitstream, &frame), libgav1::kStatusOk);
  ASSERT_NE(frame, nullptr);

  const libgav1::ColorConfig& color_config =
      parser_->sequence_header().color_config;
  EXPECT_EQ(color_config.bitdepth, 8);
  EXPECT_EQ(color_config.transfer_characteristics,
            kLibgav1TransferCharacteristicsSmpte2084);
  EXPECT_EQ(parser_->metadata(), nullptr);
}

TEST_F(D3D12VideoEncodeAV1DelegateTest,
       EncodeFrameDoesNotSignalIdentityMatrix) {
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  ASSERT_TRUE(encoder_delegate_->Initialize(config).is_ok());

  gfx::ColorSpace identity_color_space(
      gfx::ColorSpace::PrimaryID::BT709, gfx::ColorSpace::TransferID::SRGB,
      gfx::ColorSpace::MatrixID::GBR, gfx::ColorSpace::RangeID::FULL);
  std::vector<uint8_t> bitstream =
      EncodeKeyFrame(config, identity_color_space, gfx::HDRMetadata());
  ASSERT_FALSE(bitstream.empty());

  libgav1::RefCountedBufferPtr frame;
  ASSERT_EQ(ParseTemporalUnit(bitstream, &frame), libgav1::kStatusOk);
  ASSERT_NE(frame, nullptr);

  const libgav1::ColorConfig& color_config =
      parser_->sequence_header().color_config;
  EXPECT_EQ(color_config.color_primary, kLibgav1ColorPrimaryBt709);
  EXPECT_EQ(color_config.transfer_characteristics,
            kLibgav1TransferCharacteristicsSrgb);
  EXPECT_EQ(color_config.matrix_coefficients,
            kLibgav1MatrixCoefficientsUnspecified);
  EXPECT_EQ(color_config.color_range, kLibgav1ColorRangeFull);
}

// The colour description and the HDR metadata are refreshed on every key frame,
// so a stream that stops carrying them must stop signalling them too.
TEST_F(D3D12VideoEncodeAV1DelegateTest, ColorDescriptionClearedOnNextKeyFrame) {
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.input_format = PIXEL_FORMAT_P010LE;
  ASSERT_TRUE(encoder_delegate_->Initialize(config).is_ok());

  gfx::HDRMetadata hdr_metadata;
  hdr_metadata.SetCLLI(
      skhdr::ContentLightLevelInformation::MakeUint16(/*maxCLL=*/1000,
                                                      /*maxFALL=*/400));
  ASSERT_FALSE(
      EncodeKeyFrame(config, gfx::ColorSpace::CreateHDR10(), hdr_metadata)
          .empty());
  ASSERT_TRUE(GetSequenceHeader().color_description_present_flag);

  // A colour space that carries nothing to signal, on a forced key frame.
  std::vector<uint8_t> bitstream =
      EncodeKeyFrame(config, gfx::ColorSpace(), gfx::HDRMetadata(),
                     VideoEncoder::EncodeOptions(/*key_frame=*/true));
  ASSERT_FALSE(bitstream.empty());
  EXPECT_FALSE(GetSequenceHeader().color_description_present_flag);

  libgav1::RefCountedBufferPtr frame;
  ASSERT_EQ(ParseTemporalUnit(bitstream, &frame), libgav1::kStatusOk);
  ASSERT_NE(frame, nullptr);
  const libgav1::ColorConfig& color_config =
      parser_->sequence_header().color_config;
  EXPECT_EQ(color_config.color_primary, kLibgav1ColorPrimaryUnspecified);
  EXPECT_EQ(color_config.transfer_characteristics,
            kLibgav1TransferCharacteristicsUnspecified);
  EXPECT_EQ(color_config.matrix_coefficients,
            kLibgav1MatrixCoefficientsUnspecified);
  EXPECT_EQ(parser_->metadata(), nullptr);
}

TEST_F(D3D12VideoEncodeAV1DelegateTest, ExternalRateControl) {
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.bitrate = Bitrate::ExternalRateControl();
  EXPECT_TRUE(encoder_delegate_->Initialize(config).is_ok());

  std::array<uint8_t, 3> quantizers = {56, 26, 10};
  for (size_t i = 0; i < quantizers.size(); i++) {
    auto input_frame = MakeComPtr<NiceMock<D3D12ResourceMock>>();
    EXPECT_CALL(*input_frame.Get(), GetDesc())
        .WillOnce(Return(D3D12_RESOURCE_DESC{
            .Width = static_cast<UINT64>(config.input_visible_size.width()),
            .Height = static_cast<UINT>(config.input_visible_size.height()),
            .Format = VideoPixelFormatToDxgiFormat(config.input_format),
        }));
    constexpr size_t kBufferSize = 4096;
    constexpr size_t kStreamSize = 3072;
    auto shared_memory = base::UnsafeSharedMemoryRegion::Create(kBufferSize);
    BitstreamBuffer bitstream_buffer(
        base::RandIntInclusive(0, 7 /*MaxDPBSize - 1*/),
        shared_memory.Duplicate(), kBufferSize);
    EXPECT_CALL(*GetVideoEncoderWrapper(), Encode)
        .WillOnce(Return(EncoderStatus::Codes::kOk));
    EXPECT_CALL(*GetVideoEncoderWrapper(), GetEncoderOutputMetadata)
        .WillRepeatedly(
            [&] { return GetEncoderOutputMetadataResourceMap(kStreamSize); });
    EXPECT_CALL(*GetMockDelegate(), GetEncodedBitstreamWrittenBytesCount(_))
        .WillRepeatedly(Return(kStreamSize));

    VideoEncoder::EncodeOptions options;
    options.quantizer = quantizers[i];
    auto result = encoder_delegate_->Encode(
        {input_frame.Get()}, gfx::Rect(config.input_visible_size),
        gfx::ColorSpace::CreateSRGB(), bitstream_buffer, options);
    EXPECT_EQ(result.has_value(), true);
    auto [bitstream_buffer_id, metadata] = std::move(result).value();
    EXPECT_EQ(metadata.qp, quantizers[i]);
  }
}

// qindex 128 maps to q = 176 in the 8 bit lookup, and the keyframe fit gives
// (176 * 17563 - 421574 + (1 << 17)) >> 18 = 10.
TEST_F(D3D12VideoEncodeAV1DelegateTest, LoopFilterLevelForCqp8Bit) {
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.bitrate = Bitrate::ExternalRateControl();
  ASSERT_TRUE(encoder_delegate_->Initialize(config).is_ok());
  ASSERT_EQ(GetSequenceHeader().bit_depth, 8);

  EXPECT_EQ(EncodeKeyFrameAndGetLoopFilterLevel(
                config, gfx::ColorSpace::CreateSRGB(), /*qindex=*/128),
            10);
}

// qindex 128 maps to q = 700 in the 10 bit lookup, and the 10 bit fit gives
// (700 * 20723 + 4060632 + (1 << 19)) >> 20 = 18.
TEST_F(D3D12VideoEncodeAV1DelegateTest, LoopFilterLevelForCqp10Bit) {
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.input_format = PIXEL_FORMAT_P010LE;
  config.bitrate = Bitrate::ExternalRateControl();
  ASSERT_TRUE(encoder_delegate_->Initialize(config).is_ok());
  ASSERT_EQ(GetSequenceHeader().bit_depth, 10);

  EXPECT_EQ(EncodeKeyFrameAndGetLoopFilterLevel(
                config, gfx::ColorSpace::CreateHDR10(), /*qindex=*/128),
            18);
}

// Test post encode update of frame header through
// UpdateFrameHeaderPostEncode() with every flag that is possible.
TEST_F(D3D12VideoEncodeAV1DelegateTest, UpdateFrameHeaderPostEncode) {
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  EXPECT_TRUE(encoder_delegate_->Initialize(config).is_ok());

  D3D12_VIDEO_ENCODER_AV1_POST_ENCODE_VALUES post_encode_values{};
  D3D12_VIDEO_ENCODER_AV1_POST_ENCODE_VALUES_FLAGS post_encode_flags =
      D3D12_VIDEO_ENCODER_AV1_POST_ENCODE_VALUES_FLAG_NONE;

  // CDEF
  constexpr std::array<uint8_t, 8> kCdefPriStrength = {9, 12, 0, 6, 2, 4, 1, 2};
  constexpr std::array<uint8_t, 8> kCdefSecStrength = {0, 2, 0, 0, 0, 1, 0, 1};
  post_encode_flags = D3D12_VIDEO_ENCODER_AV1_POST_ENCODE_VALUES_FLAG_CDEF_DATA;
  post_encode_values.CDEF.CdefBits = 3;
  post_encode_values.CDEF.CdefDampingMinus3 = 2;
  for (uint32_t i = 0; i < (1 << post_encode_values.CDEF.CdefBits); i++) {
    base::span(post_encode_values.CDEF.CdefYPriStrength)[i] =
        kCdefPriStrength[i];
    base::span(post_encode_values.CDEF.CdefUVPriStrength)[i] =
        kCdefPriStrength[i];
    base::span(post_encode_values.CDEF.CdefYSecStrength)[i] =
        kCdefSecStrength[i];
    base::span(post_encode_values.CDEF.CdefUVSecStrength)[i] =
        kCdefSecStrength[i];
  }
  UpdatePostEncodeValues(post_encode_values, post_encode_flags);
  EXPECT_EQ(frame_header_.cdef_damping_minus_3, 2);
  EXPECT_EQ(frame_header_.cdef_bits, 3);
  EXPECT_THAT(frame_header_.cdef_y_pri_strength,
              ::testing::ElementsAreArray(kCdefPriStrength));
  EXPECT_THAT(frame_header_.cdef_y_sec_strength,
              ::testing::ElementsAreArray(kCdefSecStrength));
  EXPECT_THAT(frame_header_.cdef_uv_pri_strength,
              ::testing::ElementsAreArray(kCdefPriStrength));
  EXPECT_THAT(frame_header_.cdef_uv_sec_strength,
              ::testing::ElementsAreArray(kCdefSecStrength));

  // Loop filter
  post_encode_flags =
      D3D12_VIDEO_ENCODER_AV1_POST_ENCODE_VALUES_FLAG_LOOP_FILTER;
  post_encode_values.LoopFilter.LoopFilterLevel[0] = 5;
  post_encode_values.LoopFilter.LoopFilterLevel[1] = 5;
  post_encode_values.LoopFilter.LoopFilterLevelU = 5;
  post_encode_values.LoopFilter.LoopFilterLevelV = 5;
  post_encode_values.LoopFilter.LoopFilterSharpnessLevel = 0;
  post_encode_values.LoopFilter.LoopFilterDeltaEnabled = true;
  post_encode_values.LoopFilter.UpdateRefDelta = true;
  constexpr std::array<int8_t, 8> kRefDeltas = {1, -1, 0, 0, 0, 0, 0, 0};
  for (size_t i = 0; i < kRefDeltas.size(); ++i) {
    base::span(post_encode_values.LoopFilter.RefDeltas)[i] = kRefDeltas[i];
  }
  post_encode_values.LoopFilter.UpdateModeDelta = true;
  constexpr std::array<int8_t, 2> kModeDeltas = {1, -1};
  for (size_t i = 0; i < kModeDeltas.size(); ++i) {
    base::span(post_encode_values.LoopFilter.ModeDeltas)[i] = kModeDeltas[i];
  }
  UpdatePostEncodeValues(post_encode_values, post_encode_flags);
  EXPECT_TRUE(frame_header_.loop_filter_delta_enabled);
  EXPECT_TRUE(frame_header_.loop_filter_delta_update);
  EXPECT_EQ(frame_header_.filter_level[0], 5u);
  EXPECT_EQ(frame_header_.filter_level[1], 5u);
  EXPECT_EQ(frame_header_.filter_level_u, 5u);
  EXPECT_EQ(frame_header_.filter_level_v, 5u);
  EXPECT_EQ(frame_header_.sharpness_level, 0u);
  EXPECT_THAT(frame_header_.loop_filter_ref_deltas,
              ::testing::ElementsAreArray(kRefDeltas));
  EXPECT_THAT(frame_header_.loop_filter_mode_deltas,
              ::testing::ElementsAreArray(kModeDeltas));

  // Loop filter delta
  post_encode_flags =
      D3D12_VIDEO_ENCODER_AV1_POST_ENCODE_VALUES_FLAG_LOOP_FILTER_DELTA;
  post_encode_values.LoopFilterDelta.DeltaLFPresent = true;
  post_encode_values.LoopFilterDelta.DeltaLFMulti = true;
  post_encode_values.LoopFilterDelta.DeltaLFRes = 1;
  UpdatePostEncodeValues(post_encode_values, post_encode_flags);
  EXPECT_TRUE(frame_header_.delta_lf_present);
  EXPECT_TRUE(frame_header_.delta_lf_multi);
  EXPECT_EQ(frame_header_.delta_lf_res, 1u);

  // Quantization
  post_encode_flags =
      D3D12_VIDEO_ENCODER_AV1_POST_ENCODE_VALUES_FLAG_QUANTIZATION;
  post_encode_values.Quantization.BaseQIndex = 100;
  post_encode_values.Quantization.YDCDeltaQ = 1;
  post_encode_values.Quantization.UDCDeltaQ = 2;
  post_encode_values.Quantization.UACDeltaQ = 3;
  post_encode_values.Quantization.VDCDeltaQ = 4;
  post_encode_values.Quantization.VACDeltaQ = 5;
  post_encode_values.Quantization.UsingQMatrix = true;
  post_encode_values.Quantization.QMY = 1;
  post_encode_values.Quantization.QMU = 2;
  post_encode_values.Quantization.QMV = 3;
  UpdatePostEncodeValues(post_encode_values, post_encode_flags);
  EXPECT_EQ(frame_header_.base_qindex,
            post_encode_values.Quantization.BaseQIndex);
  EXPECT_TRUE(GetSequenceHeader().separate_uv_delta_q);
  EXPECT_EQ(frame_header_.delta_q_y_dc,
            post_encode_values.Quantization.YDCDeltaQ);
  EXPECT_EQ(frame_header_.delta_q_u_dc,
            post_encode_values.Quantization.UDCDeltaQ);
  EXPECT_EQ(frame_header_.delta_q_u_ac,
            post_encode_values.Quantization.UACDeltaQ);
  EXPECT_EQ(frame_header_.delta_q_v_dc,
            post_encode_values.Quantization.VDCDeltaQ);
  EXPECT_EQ(frame_header_.delta_q_v_ac,
            post_encode_values.Quantization.VACDeltaQ);
  EXPECT_TRUE(frame_header_.using_qmatrix);
  EXPECT_EQ(frame_header_.qm_y, post_encode_values.Quantization.QMY);
  EXPECT_EQ(frame_header_.qm_u, post_encode_values.Quantization.QMU);
  EXPECT_EQ(frame_header_.qm_v, post_encode_values.Quantization.QMV);

  // Quantization delta
  post_encode_flags =
      D3D12_VIDEO_ENCODER_AV1_POST_ENCODE_VALUES_FLAG_QUANTIZATION_DELTA;
  post_encode_values.QuantizationDelta.DeltaQPresent = true;
  post_encode_values.QuantizationDelta.DeltaQRes = 1;
  UpdatePostEncodeValues(post_encode_values, post_encode_flags);
  EXPECT_TRUE(frame_header_.delta_q_present);
  EXPECT_EQ(frame_header_.delta_q_res,
            post_encode_values.QuantizationDelta.DeltaQRes);

  // Primary reference frame
  post_encode_flags =
      D3D12_VIDEO_ENCODER_AV1_POST_ENCODE_VALUES_FLAG_PRIMARY_REF_FRAME;
  post_encode_values.PrimaryRefFrame = 2;
  UpdatePostEncodeValues(post_encode_values, post_encode_flags);
  EXPECT_EQ(frame_header_.primary_ref_frame,
            post_encode_values.PrimaryRefFrame);

  // Reference indices
  constexpr std::array<uint8_t, 7> kReferenceIndices = {0, 1, 1, 2, 2, 3, 3};
  post_encode_flags =
      D3D12_VIDEO_ENCODER_AV1_POST_ENCODE_VALUES_FLAG_REFERENCE_INDICES;
  for (uint32_t i = 0; i < kReferenceIndices.size(); ++i) {
    base::span(post_encode_values.ReferenceIndices)[i] = kReferenceIndices[i];
  }
  UpdatePostEncodeValues(post_encode_values, post_encode_flags);
  EXPECT_THAT(frame_header_.ref_frame_idx,
              ::testing::ElementsAreArray(kReferenceIndices));

  // Compound prediction type
  post_encode_flags =
      D3D12_VIDEO_ENCODER_AV1_POST_ENCODE_VALUES_FLAG_COMPOUND_PREDICTION_MODE;
  post_encode_values.CompoundPredictionType = 1;
  UpdatePostEncodeValues(post_encode_values, post_encode_flags);
  EXPECT_EQ(frame_header_.reference_select,
            post_encode_values.CompoundPredictionType);
}

// NVIDIA-style payload: the size prefixes go into the `bStartOffset`
// bytes reserved before each tile but the last.
TEST_F(D3D12VideoEncodeAV1DelegateTest,
       EncodeMultiTileSplicesNvidiaStyleSizePrefixes) {
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.input_visible_size = gfx::Size(4096, 4096);
  ASSERT_TRUE(encoder_delegate_->Initialize(config).is_ok());
  const uint32_t num_tiles = GetNumTiles();
  ASSERT_GT(num_tiles, 1u);

  // 1 reserved byte (TileSizeBytesMinus1 = 0) + 9 payload bytes per tile.
  std::vector<D3D12_VIDEO_ENCODER_FRAME_SUBREGION_METADATA> subregions(
      num_tiles);
  size_t total_bitstream_size = 0;
  for (uint32_t i = 0; i + 1 < num_tiles; ++i) {
    subregions[i] = {.bSize = 10, .bStartOffset = 1};
    total_bitstream_size += 10;
  }
  subregions[num_tiles - 1] = {.bSize = 7, .bStartOffset = 0};
  total_bitstream_size += 7;

  auto input_frame = MakeComPtr<NiceMock<D3D12ResourceMock>>();
  EXPECT_CALL(*input_frame.Get(), GetDesc())
      .WillOnce(Return(D3D12_RESOURCE_DESC{
          .Width = static_cast<UINT64>(config.input_visible_size.width()),
          .Height = static_cast<UINT>(config.input_visible_size.height()),
          .Format = VideoPixelFormatToDxgiFormat(config.input_format),
      }));
  EXPECT_CALL(*GetVideoEncoderWrapper(), Encode)
      .WillOnce(Return(EncoderStatus::Codes::kOk));
  EXPECT_CALL(*GetVideoEncoderWrapper(), GetEncoderOutputMetadata)
      .WillRepeatedly([&] {
        return BuildMultiTileMetadataResourceMap(total_bitstream_size,
                                                 subregions);
      });
  EXPECT_CALL(*GetMockDelegate(), GetEncodedBitstreamWrittenBytesCount(_))
      .WillRepeatedly(Return(total_bitstream_size));
  EXPECT_CALL(*GetVideoEncoderWrapper(), ReadbackBitstream)
      .WillOnce([](base::span<uint8_t> buffer) {
        std::ranges::fill(buffer, uint8_t{0xAB});
        return EncoderStatus::Codes::kOk;
      });

  constexpr size_t kBufferSize = 4096;
  auto shared_memory = base::UnsafeSharedMemoryRegion::Create(kBufferSize);
  BitstreamBuffer bitstream_buffer(0, shared_memory.Duplicate(), kBufferSize);
  auto result = encoder_delegate_->Encode(
      {input_frame.Get()}, gfx::Rect(config.input_visible_size),
      gfx::ColorSpace::CreateREC709(), bitstream_buffer,
      VideoEncoder::EncodeOptions());
  if (!result.has_value()) {
    ADD_FAILURE() << "Encode() failed: " << std::move(result).error().message();
    return;
  }
  BitstreamBufferMetadata metadata = std::move(result).value().metadata;

  const size_t packed_header_size =
      metadata.payload_size_bytes - total_bitstream_size;
  base::WritableSharedMemoryMapping map = shared_memory.Map();
  base::span bitstream =
      map.GetMemoryAsSpan<uint8_t>().first(metadata.payload_size_bytes);

  // tile_size_minus_1 = 10 - 1 - 1 = 8.
  EXPECT_EQ(bitstream[packed_header_size], 8);
  EXPECT_EQ(bitstream[packed_header_size + 1], 0xAB);
  // The last tile has no prefix.
  EXPECT_EQ(bitstream[packed_header_size + 10 * (num_tiles - 1)], 0xAB);
}

// Size prefixes the driver wrote (`bStartOffset` 0) are kept unchanged.
TEST_F(D3D12VideoEncodeAV1DelegateTest,
       EncodeMultiTileKeepsDriverWrittenSizePrefixes) {
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.input_visible_size = gfx::Size(4096, 4096);
  ASSERT_TRUE(encoder_delegate_->Initialize(config).is_ok());
  const uint32_t num_tiles = GetNumTiles();
  ASSERT_GT(num_tiles, 1u);

  std::vector<D3D12_VIDEO_ENCODER_FRAME_SUBREGION_METADATA> subregions(
      num_tiles);
  // Each tile but the last: 1 byte tile_size_minus_1 (TileSizeBytesMinus1
  // = 0) + 7 payload bytes.
  constexpr size_t kTileSize = 8;
  const size_t total_bitstream_size = kTileSize * num_tiles;
  for (uint32_t i = 0; i < num_tiles; ++i) {
    subregions[i] = {.bSize = kTileSize, .bStartOffset = 0};
  }
  std::vector<uint8_t> driver_output(total_bitstream_size, uint8_t{0xCD});
  for (uint32_t i = 0; i + 1 < num_tiles; ++i) {
    driver_output[i * kTileSize] = static_cast<uint8_t>(kTileSize - 1 - 1);
  }

  auto input_frame = MakeComPtr<NiceMock<D3D12ResourceMock>>();
  EXPECT_CALL(*input_frame.Get(), GetDesc())
      .WillOnce(Return(D3D12_RESOURCE_DESC{
          .Width = static_cast<UINT64>(config.input_visible_size.width()),
          .Height = static_cast<UINT>(config.input_visible_size.height()),
          .Format = VideoPixelFormatToDxgiFormat(config.input_format),
      }));
  EXPECT_CALL(*GetVideoEncoderWrapper(), Encode)
      .WillOnce(Return(EncoderStatus::Codes::kOk));
  EXPECT_CALL(*GetVideoEncoderWrapper(), GetEncoderOutputMetadata)
      .WillRepeatedly([&] {
        return BuildMultiTileMetadataResourceMap(total_bitstream_size,
                                                 subregions);
      });
  EXPECT_CALL(*GetMockDelegate(), GetEncodedBitstreamWrittenBytesCount(_))
      .WillRepeatedly(Return(total_bitstream_size));
  EXPECT_CALL(*GetVideoEncoderWrapper(), ReadbackBitstream)
      .WillOnce([&](base::span<uint8_t> buffer) {
        buffer.copy_from(driver_output);
        return EncoderStatus::Codes::kOk;
      });

  constexpr size_t kBufferSize = 4096;
  auto shared_memory = base::UnsafeSharedMemoryRegion::Create(kBufferSize);
  BitstreamBuffer bitstream_buffer(0, shared_memory.Duplicate(), kBufferSize);
  auto result = encoder_delegate_->Encode(
      {input_frame.Get()}, gfx::Rect(config.input_visible_size),
      gfx::ColorSpace::CreateREC709(), bitstream_buffer,
      VideoEncoder::EncodeOptions());
  if (!result.has_value()) {
    ADD_FAILURE() << "Encode() failed: " << std::move(result).error().message();
    return;
  }
  BitstreamBufferMetadata metadata = std::move(result).value().metadata;

  const size_t packed_header_size =
      metadata.payload_size_bytes - total_bitstream_size;
  base::WritableSharedMemoryMapping map = shared_memory.Map();
  EXPECT_EQ(map.GetMemoryAsSpan<uint8_t>().subspan(packed_header_size,
                                                   total_bitstream_size),
            base::span(driver_output));
}

// A tile layout FinalizeAV1TileData() rejects fails the encode.
TEST_F(D3D12VideoEncodeAV1DelegateTest,
       EncodeMultiTileRejectsMalformedTileLayout) {
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.input_visible_size = gfx::Size(4096, 4096);
  ASSERT_TRUE(encoder_delegate_->Initialize(config).is_ok());
  const uint32_t num_tiles = GetNumTiles();
  ASSERT_GT(num_tiles, 1u);

  std::vector<D3D12_VIDEO_ENCODER_FRAME_SUBREGION_METADATA> subregions(
      num_tiles);
  subregions[0] = {.bSize = 1, .bStartOffset = 1};
  size_t total_bitstream_size = 1;
  for (uint32_t i = 1; i < num_tiles; ++i) {
    subregions[i] = {.bSize = 8, .bStartOffset = 0};
    total_bitstream_size += 8;
  }

  auto input_frame = MakeComPtr<NiceMock<D3D12ResourceMock>>();
  EXPECT_CALL(*input_frame.Get(), GetDesc())
      .WillOnce(Return(D3D12_RESOURCE_DESC{
          .Width = static_cast<UINT64>(config.input_visible_size.width()),
          .Height = static_cast<UINT>(config.input_visible_size.height()),
          .Format = VideoPixelFormatToDxgiFormat(config.input_format),
      }));
  EXPECT_CALL(*GetVideoEncoderWrapper(), Encode)
      .WillOnce(Return(EncoderStatus::Codes::kOk));
  EXPECT_CALL(*GetVideoEncoderWrapper(), GetEncoderOutputMetadata)
      .WillRepeatedly([&] {
        return BuildMultiTileMetadataResourceMap(total_bitstream_size,
                                                 subregions);
      });
  EXPECT_CALL(*GetMockDelegate(), GetEncodedBitstreamWrittenBytesCount(_))
      .WillRepeatedly(Return(total_bitstream_size));
  EXPECT_CALL(*GetVideoEncoderWrapper(), ReadbackBitstream)
      .WillOnce(Return(EncoderStatus::Codes::kOk));

  constexpr size_t kBufferSize = 4096;
  auto shared_memory = base::UnsafeSharedMemoryRegion::Create(kBufferSize);
  BitstreamBuffer bitstream_buffer(0, shared_memory.Duplicate(), kBufferSize);
  auto result = encoder_delegate_->Encode(
      {input_frame.Get()}, gfx::Rect(config.input_visible_size),
      gfx::ColorSpace::CreateREC709(), bitstream_buffer,
      VideoEncoder::EncodeOptions());
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(std::move(result).error().code(),
            EncoderStatus::Codes::kEncoderHardwareDriverError);
}

// With CONTEXT_UPDATE_TILE_ID, the frame header signals the driver's
// per-frame context update tile.
TEST_F(D3D12VideoEncodeAV1DelegateTest,
       EncodeMultiTileUsesDriverChosenContextUpdateTileId) {
  post_encode_values_flags_ =
      D3D12_VIDEO_ENCODER_AV1_POST_ENCODE_VALUES_FLAG_CONTEXT_UPDATE_TILE_ID;
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.input_visible_size = gfx::Size(4096, 4096);
  ASSERT_TRUE(encoder_delegate_->Initialize(config).is_ok());
  const uint32_t num_tiles = GetNumTiles();
  ASSERT_GT(num_tiles, 1u);

  std::vector<D3D12_VIDEO_ENCODER_FRAME_SUBREGION_METADATA> subregions(
      num_tiles);
  size_t total_bitstream_size = 0;
  for (uint32_t i = 0; i + 1 < num_tiles; ++i) {
    subregions[i] = {.bSize = 10, .bStartOffset = 1};
    total_bitstream_size += 10;
  }
  subregions[num_tiles - 1] = {.bSize = 7, .bStartOffset = 0};
  total_bitstream_size += 7;
  const D3D12_VIDEO_ENCODER_AV1_PICTURE_CONTROL_SUBREGIONS_LAYOUT_DATA_TILES
      frame_tiles{.ContextUpdateTileId = num_tiles - 1};

  auto input_frame = MakeComPtr<NiceMock<D3D12ResourceMock>>();
  EXPECT_CALL(*input_frame.Get(), GetDesc())
      .WillOnce(Return(D3D12_RESOURCE_DESC{
          .Width = static_cast<UINT64>(config.input_visible_size.width()),
          .Height = static_cast<UINT>(config.input_visible_size.height()),
          .Format = VideoPixelFormatToDxgiFormat(config.input_format),
      }));
  EXPECT_CALL(*GetVideoEncoderWrapper(), Encode)
      .WillOnce(Return(EncoderStatus::Codes::kOk));
  EXPECT_CALL(*GetVideoEncoderWrapper(), GetEncoderOutputMetadata)
      .WillRepeatedly([&] {
        return BuildMultiTileMetadataResourceMap(total_bitstream_size,
                                                 subregions, frame_tiles);
      });
  EXPECT_CALL(*GetMockDelegate(), GetEncodedBitstreamWrittenBytesCount(_))
      .WillRepeatedly(Return(total_bitstream_size));
  EXPECT_CALL(*GetVideoEncoderWrapper(), ReadbackBitstream)
      .WillOnce(Return(EncoderStatus::Codes::kOk));

  constexpr size_t kBufferSize = 4096;
  auto shared_memory = base::UnsafeSharedMemoryRegion::Create(kBufferSize);
  BitstreamBuffer bitstream_buffer(0, shared_memory.Duplicate(), kBufferSize);
  auto result = encoder_delegate_->Encode(
      {input_frame.Get()}, gfx::Rect(config.input_visible_size),
      gfx::ColorSpace::CreateREC709(), bitstream_buffer,
      VideoEncoder::EncodeOptions());
  if (!result.has_value()) {
    ADD_FAILURE() << "Encode() failed: " << std::move(result).error().message();
    return;
  }
  const size_t payload_size =
      std::move(result).value().metadata.payload_size_bytes;

  base::WritableSharedMemoryMapping map = shared_memory.Map();
  libgav1::RefCountedBufferPtr frame;
  ASSERT_EQ(ParseTemporalUnit(
                map.GetMemoryAsSpan<uint8_t>().first(payload_size), &frame),
            libgav1::kStatusOk);
  EXPECT_EQ(parser_->frame_header().tile_info.context_update_id,
            static_cast<int>(num_tiles - 1));
}

// context_update_tile_id must be < NumTiles (spec 6.8.14).
TEST_F(D3D12VideoEncodeAV1DelegateTest,
       EncodeMultiTileRejectsOutOfRangeContextUpdateTileId) {
  post_encode_values_flags_ =
      D3D12_VIDEO_ENCODER_AV1_POST_ENCODE_VALUES_FLAG_CONTEXT_UPDATE_TILE_ID;
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.input_visible_size = gfx::Size(4096, 4096);
  ASSERT_TRUE(encoder_delegate_->Initialize(config).is_ok());
  const uint32_t num_tiles = GetNumTiles();
  ASSERT_GT(num_tiles, 1u);

  const std::vector<D3D12_VIDEO_ENCODER_FRAME_SUBREGION_METADATA> subregions(
      num_tiles, {.bSize = 8, .bStartOffset = 0});
  const size_t total_bitstream_size = 8 * num_tiles;
  const D3D12_VIDEO_ENCODER_AV1_PICTURE_CONTROL_SUBREGIONS_LAYOUT_DATA_TILES
      frame_tiles{.ContextUpdateTileId = num_tiles};

  auto input_frame = MakeComPtr<NiceMock<D3D12ResourceMock>>();
  EXPECT_CALL(*input_frame.Get(), GetDesc())
      .WillOnce(Return(D3D12_RESOURCE_DESC{
          .Width = static_cast<UINT64>(config.input_visible_size.width()),
          .Height = static_cast<UINT>(config.input_visible_size.height()),
          .Format = VideoPixelFormatToDxgiFormat(config.input_format),
      }));
  EXPECT_CALL(*GetVideoEncoderWrapper(), Encode)
      .WillOnce(Return(EncoderStatus::Codes::kOk));
  EXPECT_CALL(*GetVideoEncoderWrapper(), GetEncoderOutputMetadata)
      .WillRepeatedly([&] {
        return BuildMultiTileMetadataResourceMap(total_bitstream_size,
                                                 subregions, frame_tiles);
      });
  EXPECT_CALL(*GetMockDelegate(), GetEncodedBitstreamWrittenBytesCount(_))
      .WillRepeatedly(Return(total_bitstream_size));

  constexpr size_t kBufferSize = 4096;
  auto shared_memory = base::UnsafeSharedMemoryRegion::Create(kBufferSize);
  BitstreamBuffer bitstream_buffer(0, shared_memory.Duplicate(), kBufferSize);
  auto result = encoder_delegate_->Encode(
      {input_frame.Get()}, gfx::Rect(config.input_visible_size),
      gfx::ColorSpace::CreateREC709(), bitstream_buffer,
      VideoEncoder::EncodeOptions());
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(std::move(result).error().code(),
            EncoderStatus::Codes::kEncoderHardwareDriverError);
}

// With CONTEXT_UPDATE_TILE_ID, the layout query may return another
// context update tile; without it, that is an error.
TEST_F(D3D12VideoEncodeAV1DelegateTest,
       InitializeMultiTileAllowsDriverChosenContextUpdateTile) {
  layout_config_.adjusted_context_update_tile_id = 1;
  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  config.input_visible_size = gfx::Size(4096, 4096);

  post_encode_values_flags_ =
      D3D12_VIDEO_ENCODER_AV1_POST_ENCODE_VALUES_FLAG_CONTEXT_UPDATE_TILE_ID;
  EXPECT_TRUE(encoder_delegate_->Initialize(config).is_ok());

  post_encode_values_flags_ =
      D3D12_VIDEO_ENCODER_AV1_POST_ENCODE_VALUES_FLAG_NONE;
  EXPECT_EQ(encoder_delegate_->Initialize(config).code(),
            EncoderStatus::Codes::kEncoderHardwareDriverError);
}

// The written subregion count must match the requested tile count. Uses
// a non-mock delegate to run the real
// GetEncodedBitstreamWrittenBytesCount().
TEST_F(D3D12VideoEncodeAV1DelegateTest,
       GetEncodedBitstreamWrittenBytesCountRejectsSubregionCountMismatch) {
  auto real_delegate = std::make_unique<D3D12VideoEncodeAV1Delegate>(
      video_device3_, gpu::GpuDriverBugWorkarounds());
  real_delegate->SetFactoriesForTesting(
      base::BindRepeating(&CreateVideoEncoderWrapper),
      base::BindRepeating(&CreateVideoProcessorWrapper));

  VideoEncodeAccelerator::Config config = GetDefaultConfig();
  ASSERT_TRUE(real_delegate->Initialize(config).is_ok());

  auto* video_encoder_wrapper = static_cast<MockD3D12VideoEncoderWrapper*>(
      real_delegate->GetVideoEncoderWrapperForTesting());

  constexpr std::array<D3D12_VIDEO_ENCODER_FRAME_SUBREGION_METADATA, 2>
      subregions = {
          {{.bSize = 5, .bStartOffset = 0}, {.bSize = 5, .bStartOffset = 0}}};
  EXPECT_CALL(*video_encoder_wrapper, GetEncoderOutputMetadata)
      .WillRepeatedly(
          [&] { return BuildMultiTileMetadataResourceMap(10, subregions); });
  EXPECT_CALL(*video_encoder_wrapper, Encode)
      .WillOnce(Return(EncoderStatus::Codes::kOk));

  auto input_frame =
      CreateResource(config.input_visible_size, config.input_format);
  constexpr size_t kBufferSize = 1024;
  auto shared_memory = base::UnsafeSharedMemoryRegion::Create(kBufferSize);
  BitstreamBuffer bitstream_buffer(0, shared_memory.Duplicate(), kBufferSize);
  auto result = real_delegate->Encode(
      {input_frame.Get()}, gfx::Rect(config.input_visible_size),
      gfx::ColorSpace::CreateREC709(), bitstream_buffer,
      VideoEncoder::EncodeOptions());
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(std::move(result).error().code(),
            EncoderStatus::Codes::kEncoderHardwareDriverError);
}

}  // namespace media
