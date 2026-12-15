// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SSL_SSL_ERROR_CONTROLLER_CLIENT_H_
#define CHROME_BROWSER_SSL_SSL_ERROR_CONTROLLER_CLIENT_H_

#include "build/build_config.h"
#include "components/security_interstitials/content/security_interstitial_controller_client.h"
#include "net/base/net_errors.h"
#include "net/ssl/ssl_info.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/memory/weak_ptr.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace content {
class WebContents;
}

namespace security_interstitials {
class SettingsPageHelper;
}

// Provides embedder-specific logic for the SSL error page controller.
class SSLErrorControllerClient final
    : public security_interstitials::SecurityInterstitialControllerClient {
 public:
  SSLErrorControllerClient(
      content::WebContents* web_contents,
      const net::SSLInfo& ssl_info,
      net::Error cert_error,
      const GURL& request_url,
      std::unique_ptr<security_interstitials::MetricsHelper> metrics_helper,
      std::unique_ptr<security_interstitials::SettingsPageHelper>
          settings_page_helper);

  SSLErrorControllerClient(const SSLErrorControllerClient&) = delete;
  SSLErrorControllerClient& operator=(const SSLErrorControllerClient&) = delete;

  ~SSLErrorControllerClient() override;

  // security_interstitials::ControllerClient overrides
  void GoBack() override;
  void Proceed() override;
  bool CanLaunchDateAndTimeSettings() override;
  void LaunchDateAndTimeSettings() override;
#if !BUILDFLAG(IS_ANDROID)
  void ShowCertificateViewer() override;
#endif

 private:
  const net::SSLInfo ssl_info_;
  const GURL request_url_;
  const net::Error cert_error_;
#if !BUILDFLAG(IS_ANDROID)
  base::WeakPtrFactory<SSLErrorControllerClient> weak_ptr_factory_{this};
#endif  // !BUILDFLAG(IS_ANDROID)
};

#endif  // CHROME_BROWSER_SSL_SSL_ERROR_CONTROLLER_CLIENT_H_
