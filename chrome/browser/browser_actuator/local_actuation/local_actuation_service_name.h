// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BROWSER_ACTUATOR_LOCAL_ACTUATION_LOCAL_ACTUATION_SERVICE_NAME_H_
#define CHROME_BROWSER_BROWSER_ACTUATOR_LOCAL_ACTUATION_LOCAL_ACTUATION_SERVICE_NAME_H_

#include <string>
#include <string_view>

namespace base {
class FilePath;
}  // namespace base

namespace browser_actuator {

// Returns an ID for the Chrome install that has `base_bundle_id` and
// `user_data_dir`: `<base_bundle_id>.local-actuation.<sha256(user_data_dir)>`,
// where the hash is lowercase hex over the path with trailing separators
// stripped. It is also the launchd bootstrap name of that install's
// local-actuation Mach service.
std::string GetLocalActuationInstallId(std::string_view base_bundle_id,
                                       const base::FilePath& user_data_dir);

// As above, with `base::apple::BaseBundleID()` as `base_bundle_id`.
std::string GetLocalActuationInstallId(const base::FilePath& user_data_dir);

// Returns the `kSecAttrAccount` of the local-actuation Keychain items for the
// profile at `profile_path`: `<install ID>/<profile directory name>`, where
// the install ID is the one for `base_bundle_id` and the directory that
// contains `profile_path`.
std::string GetLocalActuationProfileKey(std::string_view base_bundle_id,
                                        const base::FilePath& profile_path);

// As above, with `base::apple::BaseBundleID()` as `base_bundle_id`.
std::string GetLocalActuationProfileKey(const base::FilePath& profile_path);

}  // namespace browser_actuator

#endif  // CHROME_BROWSER_BROWSER_ACTUATOR_LOCAL_ACTUATION_LOCAL_ACTUATION_SERVICE_NAME_H_
