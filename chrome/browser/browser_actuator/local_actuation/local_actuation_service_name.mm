// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/local_actuation/local_actuation_service_name.h"

#include <string>
#include <string_view>

#include "base/apple/foundation_util.h"
#include "base/files/file_path.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "crypto/hash.h"

namespace browser_actuator {

std::string GetLocalActuationInstallId(std::string_view base_bundle_id,
                                       const base::FilePath& user_data_dir) {
  const base::FilePath stripped = user_data_dir.StripTrailingSeparators();
  return base::StrCat(
      {base_bundle_id, ".local-actuation.",
       base::HexEncodeLower(crypto::hash::Sha256(stripped.value()))});
}

std::string GetLocalActuationInstallId(const base::FilePath& user_data_dir) {
  return GetLocalActuationInstallId(base::apple::BaseBundleID(), user_data_dir);
}

std::string GetLocalActuationProfileKey(std::string_view base_bundle_id,
                                        const base::FilePath& profile_path) {
  return base::StrCat(
      {GetLocalActuationInstallId(base_bundle_id, profile_path.DirName()), "/",
       profile_path.BaseName().value()});
}

std::string GetLocalActuationProfileKey(const base::FilePath& profile_path) {
  return GetLocalActuationProfileKey(base::apple::BaseBundleID(), profile_path);
}

}  // namespace browser_actuator
