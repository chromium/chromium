// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <utility>

#include "media/base/media_util.h"
#include "media/base/win/d3d11_mocks.h"
#include "media/base/win/d3d12_mocks.h"
#include "media/gpu/windows/av1_guids.h"
#include "media/gpu/windows/d3d_decoder_configurator.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::testing::_;
using ::testing::Combine;
using ::testing::DoAll;
using ::testing::Return;
using ::testing::SetArgPointee;
using ::testing::Values;

namespace media {

class D3DDecoderConfiguratorUnittest : public ::testing::Test {
 public:
  VideoDecoderConfig CreateDecoderConfig(VideoCodecProfile profile,
                                         gfx::Size size) {
    VideoDecoderConfig result;
    result.Initialize(VideoCodec::kUnknown,  // It doesn't matter because it
                                             // won't be used.
                      profile, VideoDecoderConfig::AlphaMode::kIsOpaque,
                      VideoColorSpace(), kNoTransformation, size, {}, {}, {},
                      EncryptionScheme::kUnencrypted);
    return result;
  }

  std::unique_ptr<D3DDecoderConfigurator> CreateWithDefaultGPUInfo(
      const VideoDecoderConfig& config,
      uint8_t bit_depth = 8) {
    VideoChromaSampling chroma_sampling = VideoChromaSampling::k420;
    auto media_log = std::make_unique<NullMediaLog>();
    return D3DDecoderConfigurator::CreateForD3D11(
        config, bit_depth, chroma_sampling, media_log.get(),
        MakeComPtr<D3D11DeviceMock>());
  }
};

TEST_F(D3DDecoderConfiguratorUnittest, VP9Profile0RightFormats) {
  auto configurator = CreateWithDefaultGPUInfo(
      CreateDecoderConfig(VP9PROFILE_PROFILE0, {0, 0}));

  EXPECT_EQ(configurator->DecoderGuid(),
            D3D11_DECODER_PROFILE_VP9_VLD_PROFILE0);
  EXPECT_EQ(configurator->D3D11DecoderDescriptor()->OutputFormat,
            DXGI_FORMAT_NV12);
}

TEST_F(D3DDecoderConfiguratorUnittest, VP9Profile2RightFormats) {
  auto configurator = CreateWithDefaultGPUInfo(
      CreateDecoderConfig(VP9PROFILE_PROFILE2, {0, 0}), 10);

  EXPECT_EQ(configurator->DecoderGuid(),
            D3D11_DECODER_PROFILE_VP9_VLD_10BIT_PROFILE2);
  EXPECT_EQ(configurator->D3D11DecoderDescriptor()->OutputFormat,
            DXGI_FORMAT_P010);
}

TEST_F(D3DDecoderConfiguratorUnittest, AV1ProfileRightFormats) {
  auto configurator = CreateWithDefaultGPUInfo(
      CreateDecoderConfig(AV1PROFILE_PROFILE_MAIN, {0, 0}), 8);
  EXPECT_EQ(configurator->DecoderGuid(), DXVA_ModeAV1_VLD_Profile0);
  EXPECT_EQ(configurator->D3D11DecoderDescriptor()->OutputFormat,
            DXGI_FORMAT_NV12);

  configurator = CreateWithDefaultGPUInfo(
      CreateDecoderConfig(AV1PROFILE_PROFILE_MAIN, {0, 0}), 10);
  EXPECT_EQ(configurator->DecoderGuid(), DXVA_ModeAV1_VLD_Profile0);
  EXPECT_EQ(configurator->D3D11DecoderDescriptor()->OutputFormat,
            DXGI_FORMAT_P010);
}

TEST_F(D3DDecoderConfiguratorUnittest, SupportsD3D11DeviceNoProfiles) {
  auto configurator = CreateWithDefaultGPUInfo(
      CreateDecoderConfig(VP9PROFILE_PROFILE0, {0, 0}));

  auto vd_mock = MakeComPtr<D3D11VideoDeviceMock>();
  EXPECT_CALL(*vd_mock.Get(), GetVideoDecoderProfileCount())
      .Times(1)
      .WillOnce(Return(0));

  EXPECT_FALSE(configurator->SupportsD3D11Device(vd_mock));
}

TEST_F(D3DDecoderConfiguratorUnittest, SupportsD3D11DeviceWrongProfiles) {
  auto configurator = CreateWithDefaultGPUInfo(
      CreateDecoderConfig(VP9PROFILE_PROFILE0, {0, 0}));

  auto vd_mock = MakeComPtr<D3D11VideoDeviceMock>();
  EXPECT_CALL(*vd_mock.Get(), GetVideoDecoderProfileCount())
      .Times(1)
      .WillOnce(Return(2));
  EXPECT_CALL(*vd_mock.Get(), GetVideoDecoderProfile(0, _))
      .Times(1)
      .WillOnce(DoAll(SetArgPointee<1>(D3D11_DECODER_PROFILE_HEVC_VLD_MAIN),
                      Return(S_OK)));
  EXPECT_CALL(*vd_mock.Get(), GetVideoDecoderProfile(1, _))
      .Times(1)
      .WillOnce(
          DoAll(SetArgPointee<1>(D3D11_DECODER_PROFILE_VC1_VLD), Return(S_OK)));

  EXPECT_FALSE(configurator->SupportsD3D11Device(vd_mock));
}

TEST_F(D3DDecoderConfiguratorUnittest, SupportsD3D11DeviceCorrectProfile) {
  auto configurator = CreateWithDefaultGPUInfo(
      CreateDecoderConfig(VP9PROFILE_PROFILE0, {0, 0}));

  auto vd_mock = MakeComPtr<D3D11VideoDeviceMock>();
  EXPECT_CALL(*vd_mock.Get(), GetVideoDecoderProfileCount())
      .Times(1)
      .WillOnce(Return(5));
  EXPECT_CALL(*vd_mock.Get(), GetVideoDecoderProfile(4, _))
      .Times(1)
      .WillOnce(DoAll(SetArgPointee<1>(D3D11_DECODER_PROFILE_VP9_VLD_PROFILE0),
                      Return(S_OK)));

  EXPECT_TRUE(configurator->SupportsD3D11Device(vd_mock));
}

// Test that CreateForD3D12 returns the correct decoder GUID and texture format
// for supported profiles, and returns false for unsupported profiles.
TEST_F(D3DDecoderConfiguratorUnittest, CreateForD3D12RightFormats) {
  NullMediaLog media_log;
  auto device = MakeComPtr<D3D12DeviceMock>();
  EXPECT_CALL(*device.Get(), GetAdapterLuid()).Times(0);
  auto configurator = D3DDecoderConfigurator::CreateForD3D12(
      CreateDecoderConfig(VP9PROFILE_PROFILE0, {1280, 720}), /*bit_depth=*/8,
      VideoChromaSampling::k420, &media_log, device);
  ASSERT_TRUE(configurator);
  EXPECT_EQ(configurator->DecoderGuid(), D3D12_VIDEO_DECODE_PROFILE_VP9);
  EXPECT_EQ(configurator->TextureFormat(), DXGI_FORMAT_NV12);

  configurator = D3DDecoderConfigurator::CreateForD3D12(
      CreateDecoderConfig(AV1PROFILE_PROFILE_HIGH, {1280, 720}),
      /*bit_depth=*/10, VideoChromaSampling::k444, &media_log, device);
  ASSERT_TRUE(configurator);
  EXPECT_EQ(configurator->DecoderGuid(),
            D3D12_VIDEO_DECODE_PROFILE_AV1_PROFILE1);
  EXPECT_EQ(configurator->TextureFormat(), DXGI_FORMAT_Y410);

  EXPECT_FALSE(D3DDecoderConfigurator::CreateForD3D12(
      CreateDecoderConfig(THEORAPROFILE_ANY, {1280, 720}), /*bit_depth=*/8,
      VideoChromaSampling::k420, &media_log, device));
}

}  // namespace media
