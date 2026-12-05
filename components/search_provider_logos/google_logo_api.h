// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SEARCH_PROVIDER_LOGOS_GOOGLE_LOGO_API_H_
#define COMPONENTS_SEARCH_PROVIDER_LOGOS_GOOGLE_LOGO_API_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/time/time.h"
#include "components/search_provider_logos/logo_common.h"
#include "url/gurl.h"

namespace search_provider_logos {

// Parsed response from a Google doodle /async/ddllog impression ping.
struct DoodleLogResponse {
  DoodleLogResponse();
  DoodleLogResponse(const DoodleLogResponse&);
  DoodleLogResponse(DoodleLogResponse&&) noexcept;
  DoodleLogResponse& operator=(const DoodleLogResponse&);
  DoodleLogResponse& operator=(DoodleLogResponse&&) noexcept;
  ~DoodleLogResponse();

  // Query parameters (e.g. "ved=...") to append to the doodle click URL.
  std::optional<std::string> target_url_params;

  // Resolved URL to ping when the doodle is clicked.
  std::optional<GURL> interaction_log_url;

  // Encoded event ID used for doodle share logging.
  std::optional<std::string> encoded_ei;
};

// Returns the URL where the Google doodle can be downloaded, e.g.
// https://www.google.com/async/ddljson. This depends on the user's
// Google domain.
GURL GetGoogleDoodleURL(const GURL& google_base_url);

// Implements AppendQueryparamsToLogoURL, defined in logo_common.h. Using this
// relies on the caller having prepared the |logo_url| by calling
// AppendPreliminaryParamsToDoodleURL().
GURL AppendFingerprintParamToDoodleURL(const GURL& logo_url,
                                       const std::string& fingerprint);

// Builds the reference URL for the current requested Doodle preset. This URL
// will have to be processed again to add the fingerprint before making the
// request to the server, see AppendFingerprintParamToDoodleURL().
GURL AppendPreliminaryParamsToDoodleURL(bool gray_background,
                                        bool for_webui_ntp,
                                        bool enable_animated_logo,
                                        const GURL& logo_url);

// Implements ParseLogoResponse, defined in logo_common.h, for Google or
// third-party doodles.
std::unique_ptr<EncodedLogo> ParseDoodleLogoResponse(const GURL& base_url,
                                                     std::string response,
                                                     base::Time response_time,
                                                     bool* parsing_failed);

// Parses the JSON response from /async/ddllog. Resolves relative URLs against
// `base_url` (an origin URL such as "https://www.google.com/"). Returns
// `std::nullopt` if the XSSI preamble is missing, the JSON is invalid, or the
// "ddllog" dictionary is missing.
std::optional<DoodleLogResponse> ParseDoodleLogResponse(
    const GURL& base_url,
    std::string_view response);

}  // namespace search_provider_logos

#endif  // COMPONENTS_SEARCH_PROVIDER_LOGOS_GOOGLE_LOGO_API_H_
