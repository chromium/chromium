// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_BASE_ANDROID_MEDIA_DRM_BRIDGE_DELEGATE_H_
#define MEDIA_BASE_ANDROID_MEDIA_DRM_BRIDGE_DELEGATE_H_

#include <stdint.h>

#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/version.h"
#include "media/base/android/media_drm_bridge_client.h"
#include "media/base/eme_constants.h"
#include "media/base/media_export.h"

namespace media {

// Allows embedders to modify the Android MediaDrm flow. Delegates are
// registered to a specific key system.
class MEDIA_EXPORT MediaDrmBridgeDelegate {
 public:
  MediaDrmBridgeDelegate();

  MediaDrmBridgeDelegate(const MediaDrmBridgeDelegate&) = delete;
  MediaDrmBridgeDelegate& operator=(const MediaDrmBridgeDelegate&) = delete;

  virtual ~MediaDrmBridgeDelegate();

  // Returns the UUID of the DRM scheme that this delegate applies to.
  virtual const UUID GetUUID() const = 0;

  // Returns whether this delegate supports passing raw CENC initData
  // (concatenated 'pssh' boxes) directly to MediaDrm in CreateSession and
  // UpdateSession, given the platform CDM's |cdm_version|.
  virtual bool SupportsRawCencInitData(const base::Version& cdm_version) const;

  // Returns whether UpdateSession should route |response| to
  // MediaDrm.getKeyRequest() instead of MediaDrm.provideKeyResponse() (used
  // when |response| carries raw 'pssh' box(es) with embedded keys for key
  // rotation). Only called when SupportsRawCencInitData() returns true.
  virtual bool ShouldUseGetKeyRequestForUpdate(
      base::span<const uint8_t> response) const;

  // Invoked from CreateSession.
  // If |init_data_out| is filled, it replaces |init_data| to send to the
  // MediaDrm instance.
  // If |optional_parameters_out| is filled, it is expected to be an
  // even-length list of (key, value) pairs to send to the MediaDrm instance.
  // If |pass_raw_cenc_init_data| is true, delegates may validate |init_data|
  // while leaving |init_data_out| empty so the raw CENC initData (concatenated
  // 'pssh' boxes) is passed to MediaDrm.
  // Returns false if the request should be rejected.
  virtual bool OnCreateSession(
      const EmeInitDataType init_data_type,
      const std::vector<uint8_t>& init_data,
      bool pass_raw_cenc_init_data,
      std::vector<uint8_t>* init_data_out,
      std::vector<std::string>* optional_parameters_out);
};

}  // namespace media

#endif  // MEDIA_BASE_ANDROID_MEDIA_DRM_BRIDGE_DELEGATE_H_
