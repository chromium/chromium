// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_WELL_KNOWN_CHANGE_PASSWORD_WELL_KNOWN_CHANGE_PASSWORD_UTIL_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_WELL_KNOWN_CHANGE_PASSWORD_WELL_KNOWN_CHANGE_PASSWORD_UTIL_H_

#include <optional>

class GURL;

namespace password_manager {

// Used to report UMAs and UKMs about the support for
// .well-known/change-password. These values are persisted to logs. Entries
// should not be renumbered and numeric values should never be reused.
// LINT.IfChange(WellKnownChangePasswordResult)
enum class WellKnownChangePasswordResult {
  kFallbackToOriginUrl = 0,
  kFallbackToOverrideUrl = 1,
  kUsedWellKnownChangePassword = 2,

  kMaxValue = kUsedWellKnownChangePassword,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/password/enums.xml:WellKnownChangePasswordResult)

// Path for Well-Known change password url
// Spec: https://wicg.github.io/change-password-url/
extern const char kWellKnownChangePasswordPath[];

// This path should return 404. This enables us to check whether
// we can trust the server's Well-Known response codes.
// https://wicg.github.io/change-password-url/response-code-reliability.html#iana
extern const char kWellKnownNotExistingResourcePath[];

// .well-known/change-password is a defined standard that points to the sites
// change password form.
// https://wicg.github.io/change-password-url/
// `scheme_is_http_or_https` could be optionally given to provide a
// precalculated scheme check result to avoid duplicated
// url.SchemeIsHTTPOrHTTPS() calls.
bool IsWellKnownChangePasswordUrl(
    const GURL& url,
    std::optional<bool> scheme_is_http_or_https = std::nullopt);

// Creates a change password URL from the origin of `url` with
// `kWellKnownChangePasswordPath` as its path. Returns `std::nullopt` if `url`
// is invalid or does not use an HTTP or HTTPS scheme.
std::optional<GURL> CreateChangePasswordUrl(const GURL& url);

// Creates a GURL for a given origin with |kWellKnownNotExistingResourcePath| as
// path.
GURL CreateWellKnownNonExistingResourceURL(const GURL& url);

}  // namespace password_manager

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_WELL_KNOWN_CHANGE_PASSWORD_WELL_KNOWN_CHANGE_PASSWORD_UTIL_H_
