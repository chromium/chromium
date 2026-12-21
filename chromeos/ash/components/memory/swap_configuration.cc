// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/components/memory/swap_configuration.h"

#include <algorithm>
#include <cstdint>

#include "base/byte_size.h"
#include "base/logging.h"
#include "base/system/sys_info.h"
#include "chromeos/ash/components/dbus/resourced/resourced_client.h"

namespace ash {

namespace {

constexpr ResourcedClient::MemoryMargins kNonArcMargins = {
    .moderate_bps = 4000,
    .critical_bps = 1500,
    .critical_protected_bps = 750,
};

constexpr ResourcedClient::MemoryMargins kArcMargins = {
    .moderate_bps = 4000,
    .critical_bps = 800,
    .critical_protected_bps = 800,
};

}  // namespace

void ConfigureSwap(bool arc_enabled) {
  if (!ResourcedClient::Get()) {
    return;
  }

  // Limit the critical protected threshold to 600 MiB to avoid setting large
  // critical protected threshold on large RAM device. Setting Large threshold
  // could easily discard protected pages.
  constexpr int kProtectedThresholdLimitMb = 600;
  constexpr int kRatioToBps = 10000;
  // limit_bps = (limit_mb / total_mb) * ratio_to_bps, rearrange the
  // multiplication to avoid floating point arithmetic.
  const uint32_t protected_threshold_limit_bps = static_cast<uint32_t>(
      kProtectedThresholdLimitMb * kRatioToBps /
      base::SysInfo::AmountOfTotalPhysicalMemory().InMiB());

  ResourcedClient::MemoryMargins margins =
      arc_enabled ? kArcMargins : kNonArcMargins;
  margins.critical_protected_bps =
      std::min(protected_threshold_limit_bps, margins.critical_protected_bps);

  LOG(WARNING) << "Overriding memory thresholds with values "
               << (margins.critical_bps / 100.0) << "% and "
               << (margins.moderate_bps / 100.0) << "%";
  ResourcedClient::Get()->SetMemoryMargins(margins);
}

}  // namespace ash
