// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_BASE_KEY_SYSTEM_CAPABILITY_H_
#define MEDIA_BASE_KEY_SYSTEM_CAPABILITY_H_

#include <optional>

#include "base/types/expected.h"
#include "media/base/cdm_capability.h"
#include "media/base/media_export.h"

namespace media {

struct MEDIA_EXPORT KeySystemCapability {
  KeySystemCapability();
  KeySystemCapability(CdmCapabilityOrStatus sw_cdm_capability_or_status,
                      CdmCapabilityOrStatus hw_cdm_capability_or_status);

  KeySystemCapability(const KeySystemCapability& other);
  ~KeySystemCapability();

  friend MEDIA_EXPORT bool operator==(const KeySystemCapability& lhs,
                                      const KeySystemCapability& rhs);

  CdmCapabilityOrStatus sw_cdm_capability_or_status =
      base::unexpected(CdmCapabilityQueryStatus::kUnknown);
  CdmCapabilityOrStatus hw_cdm_capability_or_status =
      base::unexpected(CdmCapabilityQueryStatus::kUnknown);

  // Returns whether the capability query for either robustness is still in
  // progress, i.e. a later update will report its result.
  bool IsPending() const;
};

}  // namespace media

#endif  // MEDIA_BASE_KEY_SYSTEM_CAPABILITY_H_
