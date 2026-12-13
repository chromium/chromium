// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/mojo/mojom/cdm_capability_mojom_traits.h"

#include <stdint.h>

#include <utility>
#include <vector>

#include "base/version.h"
#include "media/base/audio_codecs.h"
#include "media/base/cdm_capability.h"
#include "media/base/content_decryption_module.h"
#include "media/base/encryption_scheme.h"
#include "media/base/video_codecs.h"
#include "media/mojo/mojom/key_system_support.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace media {

TEST(CdmCapabilityStructTraitsTest, RoundTrip) {
  CdmCapability input(
      {AudioCodec::kOpus, AudioCodec::kVorbis},
      {{VideoCodec::kVP9,
        VideoCodecInfo({VP9PROFILE_PROFILE0, VP9PROFILE_PROFILE2},
                       /*supports_clear_lead=*/false)}},
      {EncryptionScheme::kCenc, EncryptionScheme::kCbcs},
      {CdmSessionType::kTemporary, CdmSessionType::kPersistentLicense},
      base::Version("1.2.3.4"));

  std::vector<uint8_t> data = mojom::CdmCapability::Serialize(&input);
  CdmCapability output;
  ASSERT_TRUE(mojom::CdmCapability::Deserialize(std::move(data), &output));
  EXPECT_EQ(output, input);
  EXPECT_EQ(output.version, input.version);
}

TEST(CdmCapabilityStructTraitsTest, EmptyEncryptionSchemes) {
  CdmCapability input({AudioCodec::kOpus}, {}, EncryptionSchemeSet(),
                      {CdmSessionType::kTemporary}, base::Version("1.0.0.0"));

  std::vector<uint8_t> data = mojom::CdmCapability::Serialize(&input);
  CdmCapability output;
  ASSERT_TRUE(mojom::CdmCapability::Deserialize(std::move(data), &output));
  EXPECT_TRUE(output.encryption_schemes.empty());
  EXPECT_EQ(output, input);
}

TEST(CdmCapabilityStructTraitsTest, AllEncryptionSchemes) {
  CdmCapability input({AudioCodec::kOpus}, {}, EncryptionSchemeSet::All(),
                      {CdmSessionType::kTemporary}, base::Version("1.0.0.0"));

  std::vector<uint8_t> data = mojom::CdmCapability::Serialize(&input);
  CdmCapability output;
  ASSERT_TRUE(mojom::CdmCapability::Deserialize(std::move(data), &output));
  EXPECT_EQ(output.encryption_schemes, EncryptionSchemeSet::All());
  EXPECT_EQ(output, input);
}

TEST(CdmCapabilityStructTraitsTest, DuplicateEncryptionSchemes) {
  mojom::CdmCapabilityPtr mojom_input = mojom::CdmCapability::New();
  mojom_input->audio_codecs = {AudioCodec::kOpus};
  mojom_input->encryption_schemes = {EncryptionScheme::kCenc,
                                     EncryptionScheme::kCbcs,
                                     EncryptionScheme::kCenc};
  mojom_input->session_types = {CdmSessionType::kTemporary};
  mojom_input->version = base::Version("1.0.0.0");

  std::vector<uint8_t> data = mojom::CdmCapability::Serialize(&mojom_input);
  CdmCapability output;
  ASSERT_TRUE(mojom::CdmCapability::Deserialize(std::move(data), &output));
  EXPECT_EQ(
      output.encryption_schemes,
      EncryptionSchemeSet({EncryptionScheme::kCenc, EncryptionScheme::kCbcs}));
}

}  // namespace media
