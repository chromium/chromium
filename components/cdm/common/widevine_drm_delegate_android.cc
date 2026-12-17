// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/cdm/common/widevine_drm_delegate_android.h"

#include <iterator>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/version.h"
#include "media/cdm/cenc_utils.h"
#include "third_party/widevine/cdm/widevine_cdm_common.h"

namespace cdm {

namespace {

// Newer platform CDM versions (>= 15.0.0) parse full CENC initData
// (concatenated 'pssh' boxes) directly (e.g. for embedded keys in the PSSH to
// support key rotation).
constexpr char kMinRawCencInitDataCdmVersion[] = "15.0.0";

}  // namespace

WidevineDrmDelegateAndroid::WidevineDrmDelegateAndroid() = default;

WidevineDrmDelegateAndroid::~WidevineDrmDelegateAndroid() = default;

const std::vector<uint8_t> WidevineDrmDelegateAndroid::GetUUID() const {
  return std::vector<uint8_t>(std::begin(kWidevineUuid),
                              std::end(kWidevineUuid));
}

bool WidevineDrmDelegateAndroid::SupportsRawCencInitData(
    const base::Version& cdm_version) const {
  return cdm_version.IsValid() &&
         cdm_version >= base::Version(kMinRawCencInitDataCdmVersion);
}

bool WidevineDrmDelegateAndroid::ShouldUseGetKeyRequestForUpdate(
    base::span<const uint8_t> response) const {
  // Players may pass concatenated ISO BMFF 'pssh' box(es) (e.g. embedded
  // keys in the PSSH to support key rotation) to MediaKeySession.update().
  std::vector<uint8_t> ignored_pssh_data;
  return media::GetPsshData(response, GetUUID(), &ignored_pssh_data);
}

bool WidevineDrmDelegateAndroid::OnCreateSession(
    const media::EmeInitDataType init_data_type,
    const std::vector<uint8_t>& init_data,
    bool pass_raw_cenc_init_data,
    std::vector<uint8_t>* init_data_out,
    std::vector<std::string>* /* optional_parameters_out */) {
  if (init_data_type != media::EmeInitDataType::CENC)
    return true;

  if (pass_raw_cenc_init_data) {
    // Validate that |init_data| is non-empty and contains well-formed 'pssh'
    // box(es) (ValidatePsshInput() treats empty input as valid), leaving
    // |init_data_out| empty so MediaDrmBridge forwards the raw CENC initData
    // unmodified to MediaDrm.
    return !init_data.empty() && media::ValidatePsshInput(init_data);
  }

  // Legacy fallback for older Widevine MediaDrm plugins, which only accept the
  // "data" part of the first PSSH box as the init data when using MP4
  // container (newer plugins accept the full CENC initData above).
  return media::GetPsshData(init_data, GetUUID(), init_data_out);
}

}  // namespace cdm
