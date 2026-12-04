// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CONTEXTUAL_SEARCH_CONSENT_KIT_CONSENT_KIT_URL_BUILDER_H_
#define COMPONENTS_CONTEXTUAL_SEARCH_CONSENT_KIT_CONSENT_KIT_URL_BUILDER_H_

#include <string>
#include <vector>

#include "base/i18n/language_tag.h"
#include "url/gurl.h"

namespace drive {

// Utility to construct URLs for the ConsentKit embedded UI.
class ConsentKitUrlBuilder {
 public:
  ConsentKitUrlBuilder();
  ~ConsentKitUrlBuilder();

  // Not copyable or movable
  ConsentKitUrlBuilder(const ConsentKitUrlBuilder&) = delete;
  ConsentKitUrlBuilder& operator=(const ConsentKitUrlBuilder&) = delete;

  // Sets the user's session index (e.g., 0, 1).
  void SetSessionIndex(int session_index);

  // Sets the locale (e.g., "en-US").
  void SetLocale(const base::i18n::LanguageTag& locale);

  void SetFlowId(int32_t flow_id);
  void SetProductId(int32_t product_id);
  void SetProductSurface(int32_t product_surface);
  void SetEntrypointId(const std::string& entrypoint_id);
  // Sets the allowed host origins for the handshake. Ignored when
  // SetUseWebViewEndpoint(true) is set.
  void SetHostOrigins(std::vector<std::string> host_origins);
  // Sets whether the dialog should render in dark mode.
  void SetDarkMode(bool is_dark_mode);
  // Selects the mobile endpoint, which is loaded top-level in a WebView.
  void SetUseWebViewEndpoint(bool use_web_view_endpoint);

  // Builds the ConsentKit URL. Returns an invalid GURL on serialization
  // failure.
  GURL Build();

 private:
  int session_index_ = 0;
  base::i18n::LanguageTag locale_ = base::i18n::GetKnownLanguageTag("en-US");
  int32_t flow_id_ = 0;
  int32_t product_id_ = 0;
  int32_t product_surface_ = 0;
  std::string entrypoint_id_;
  bool is_dark_mode_ = false;
  bool use_web_view_endpoint_ = false;
  std::vector<std::string> host_origins_ = {
      "chrome-untrusted://drive-picker-host", "chrome://drive-picker-host"};
};

}  // namespace drive

#endif  // COMPONENTS_CONTEXTUAL_SEARCH_CONSENT_KIT_CONSENT_KIT_URL_BUILDER_H_
