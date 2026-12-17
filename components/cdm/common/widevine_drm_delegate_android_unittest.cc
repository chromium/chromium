// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/cdm/common/widevine_drm_delegate_android.h"

#include <stdint.h>

#include <array>
#include <string>
#include <vector>

#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/numerics/byte_conversions.h"
#include "base/version.h"
#include "media/base/eme_constants.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/widevine/cdm/widevine_cdm_common.h"

namespace cdm {

namespace {

constexpr uint8_t kOtherSystemId[16] = {0x10, 0x77, 0xef, 0xec, 0xc0, 0xb2,
                                        0x4d, 0x02, 0xac, 0xe3, 0x3c, 0x1e,
                                        0x52, 0xe2, 0xfb, 0x4b};

// Builds an ISO BMFF v0 'pssh' full box containing |system_id| and |data|.
std::vector<uint8_t> BuildPsshBox(base::span<const uint8_t> system_id,
                                  base::span<const uint8_t> data) {
  CHECK_EQ(system_id.size(), 16u);
  const uint32_t total_size = static_cast<uint32_t>(32u + data.size());
  std::vector<uint8_t> box;
  box.reserve(total_size);

  auto size_bytes = base::U32ToBigEndian(total_size);
  box.insert(box.end(), size_bytes.begin(), size_bytes.end());

  constexpr std::array<uint8_t, 4> kPsshFourCC = {'p', 's', 's', 'h'};
  box.insert(box.end(), kPsshFourCC.begin(), kPsshFourCC.end());

  // Version 0 + flags (4 zero bytes).
  box.insert(box.end(), 4u, 0u);

  box.insert(box.end(), system_id.begin(), system_id.end());

  auto data_size_bytes =
      base::U32ToBigEndian(static_cast<uint32_t>(data.size()));
  box.insert(box.end(), data_size_bytes.begin(), data_size_bytes.end());
  box.insert(box.end(), data.begin(), data.end());
  return box;
}

std::vector<uint8_t> Concat(base::span<const uint8_t> first,
                            base::span<const uint8_t> second) {
  std::vector<uint8_t> result;
  result.reserve(first.size() + second.size());
  result.insert(result.end(), first.begin(), first.end());
  result.insert(result.end(), second.begin(), second.end());
  return result;
}

}  // namespace

TEST(WidevineDrmDelegateAndroidTest, SupportsRawCencInitData_VersionMatrix) {
  WidevineDrmDelegateAndroid delegate;

  // Boundary and supported versions (>= 15.0.0 CDM).
  EXPECT_TRUE(delegate.SupportsRawCencInitData(base::Version("15.0.0")));
  EXPECT_TRUE(delegate.SupportsRawCencInitData(base::Version("15.1.0")));
  EXPECT_TRUE(delegate.SupportsRawCencInitData(base::Version("18.0.0")));

  // Legacy CDM versions must continue stripping to a single PSSH data field.
  EXPECT_FALSE(delegate.SupportsRawCencInitData(base::Version("14.9.9")));
  EXPECT_FALSE(delegate.SupportsRawCencInitData(base::Version("14.0.0")));
  EXPECT_FALSE(delegate.SupportsRawCencInitData(base::Version("5.1.0")));

  // Unparsable/empty CDM version must fall back safely.
  EXPECT_FALSE(delegate.SupportsRawCencInitData(base::Version()));
}

TEST(WidevineDrmDelegateAndroidTest,
     OnCreateSession_PassRawCencInitDataPreservesConcatenatedBoxes) {
  WidevineDrmDelegateAndroid delegate;

  // Multiple concatenated 'pssh' boxes for the same key system (e.g. for
  // embedded keys in the PSSH to support key rotation).
  const std::vector<uint8_t> first_payload = {0x12, 0x04, 0x0a,
                                              0x0b, 0x0c, 0x0d};
  const std::vector<uint8_t> second_payload = {0x08, 0x01, 0x12, 0x03,
                                               0x01, 0x02, 0x03};
  const std::vector<uint8_t> first_pssh =
      BuildPsshBox(kWidevineUuid, first_payload);
  const std::vector<uint8_t> second_pssh =
      BuildPsshBox(kWidevineUuid, second_payload);
  const std::vector<uint8_t> combined_init_data =
      Concat(first_pssh, second_pssh);

  // Without pass_raw_cenc_init_data (legacy behavior), only the first 'pssh'
  // box's data field is kept, dropping the second box.
  std::vector<uint8_t> legacy_init_data_out;
  std::vector<std::string> optional_params;
  EXPECT_TRUE(
      delegate.OnCreateSession(media::EmeInitDataType::CENC, combined_init_data,
                               /*pass_raw_cenc_init_data=*/false,
                               &legacy_init_data_out, &optional_params));
  EXPECT_EQ(legacy_init_data_out, first_payload);

  // With pass_raw_cenc_init_data enabled, OnCreateSession validates the
  // initData while leaving init_data_out empty so MediaDrmBridge sends all
  // boxes unmodified.
  std::vector<uint8_t> passthrough_init_data_out;
  EXPECT_TRUE(delegate.OnCreateSession(
      media::EmeInitDataType::CENC, combined_init_data,
      delegate.SupportsRawCencInitData(base::Version("18.0.0")),
      &passthrough_init_data_out, &optional_params));
  EXPECT_TRUE(passthrough_init_data_out.empty());
}

TEST(WidevineDrmDelegateAndroidTest, OnCreateSession_ValidatesInitData) {
  WidevineDrmDelegateAndroid delegate;
  std::vector<uint8_t> init_data_out;
  std::vector<std::string> optional_params;

  const std::vector<uint8_t> other_pssh =
      BuildPsshBox(kOtherSystemId, {0x01, 0x02});
  const std::vector<uint8_t> malformed = {0x00, 0x00, 0x00, 0x04};

  for (bool pass_raw : {false, true}) {
    init_data_out.clear();
    EXPECT_FALSE(delegate.OnCreateSession(media::EmeInitDataType::CENC,
                                          std::vector<uint8_t>(), pass_raw,
                                          &init_data_out, &optional_params));
    EXPECT_FALSE(delegate.OnCreateSession(media::EmeInitDataType::CENC,
                                          malformed, pass_raw, &init_data_out,
                                          &optional_params));

    // Non-CENC initData passes through unchanged regardless of
    // pass_raw_cenc_init_data.
    const std::vector<uint8_t> webm_key_id = {0xaa, 0xbb, 0xcc, 0xdd};
    init_data_out.clear();
    EXPECT_TRUE(delegate.OnCreateSession(media::EmeInitDataType::WEBM,
                                         webm_key_id, pass_raw, &init_data_out,
                                         &optional_params));
    EXPECT_TRUE(init_data_out.empty());
  }

  // Legacy path extracts the Widevine 'pssh' box, so non-matching system IDs
  // are rejected. Raw CENC path validates 'pssh' box framing via
  // ValidatePsshInput() and leaves system-ID filtering to MediaDrm.
  init_data_out.clear();
  EXPECT_FALSE(delegate.OnCreateSession(
      media::EmeInitDataType::CENC, other_pssh,
      /*pass_raw_cenc_init_data=*/false, &init_data_out, &optional_params));
  init_data_out.clear();
  EXPECT_TRUE(delegate.OnCreateSession(media::EmeInitDataType::CENC, other_pssh,
                                       /*pass_raw_cenc_init_data=*/true,
                                       &init_data_out, &optional_params));
  EXPECT_TRUE(init_data_out.empty());
}

TEST(WidevineDrmDelegateAndroidTest,
     ShouldUseGetKeyRequestForUpdate_DistinguishesPsshFromLicenseResponse) {
  WidevineDrmDelegateAndroid delegate;

  const std::vector<uint8_t> matching_pssh =
      BuildPsshBox(kWidevineUuid, {0x12, 0x04, 0x01, 0x02, 0x03, 0x04});
  const std::vector<uint8_t> other_pssh =
      BuildPsshBox(kOtherSystemId, {0xaa, 0xbb});
  const std::vector<uint8_t> multi_pssh = Concat(other_pssh, matching_pssh);

  // Valid PSSH box(es) for this key system should route to getKeyRequest().
  EXPECT_TRUE(delegate.ShouldUseGetKeyRequestForUpdate(matching_pssh));
  EXPECT_TRUE(delegate.ShouldUseGetKeyRequestForUpdate(multi_pssh));

  // Standard license responses, other key system PSSH boxes, empty spans, and
  // malformed boxes must continue using provideKeyResponse().
  const std::vector<uint8_t> license_response = {
      0x08, 0x01, 0x12, 0x08, 0xde, 0xad, 0xbe, 0xef, 0x01, 0x02, 0x03, 0x04};
  EXPECT_FALSE(delegate.ShouldUseGetKeyRequestForUpdate(license_response));
  EXPECT_FALSE(delegate.ShouldUseGetKeyRequestForUpdate(other_pssh));
  EXPECT_FALSE(delegate.ShouldUseGetKeyRequestForUpdate({}));
  EXPECT_FALSE(delegate.ShouldUseGetKeyRequestForUpdate(
      std::vector<uint8_t>{0x00, 0x01}));
}

}  // namespace cdm
