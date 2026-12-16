// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_CLIENT_LOAD_ERROR_H_
#define CHROME_BROWSER_GLIC_HOST_CLIENT_LOAD_ERROR_H_

#include <optional>

#include "chrome/browser/glic/glic_enums.h"
#include "net/base/net_errors.h"

namespace glic {

// Details describing why the Glic web client failed to become usable.
struct ClientLoadError {
  ClientLoadErrorReason reason = ClientLoadErrorReason::kUnknown;
  // Network error code when the failure came from a committed guest navigation
  // error page.
  std::optional<net::Error> net_error;
  // HTTP status code when the failure came from a committed HTTP 4xx/5xx guest
  // navigation response.
  std::optional<int> http_response_code;
  // Coarse Google domain category when `reason` is
  // `ClientLoadErrorReason::kGuestOriginBlockedGoogleDomain`.
  std::optional<BlockedGoogleDomain> blocked_google_domain;

  bool operator==(const ClientLoadError&) const = default;
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_CLIENT_LOAD_ERROR_H_
