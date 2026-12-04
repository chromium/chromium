// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_WEB_APPLICATIONS_COMMANDS_FETCH_INSTALLABILITY_FOR_CHROME_MANAGEMENT_H_
#define CHROME_BROWSER_WEB_APPLICATIONS_COMMANDS_FETCH_INSTALLABILITY_FOR_CHROME_MANAGEMENT_H_

#include <memory>
#include <optional>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/values.h"
#include "chrome/browser/web_applications/commands/web_app_command.h"
#include "chrome/browser/web_applications/locks/noop_lock.h"
#include "chrome/browser/web_applications/scheduler/fetch_installability_for_chrome_management_result.h"
#include "components/webapps/browser/installable/installable_logging.h"
#include "components/webapps/common/web_app_id.h"
#include "third_party/blink/public/common/manifest/manifest.h"
#include "url/gurl.h"

namespace content {
class WebContents;
}

namespace webapps {
class WebAppUrlLoader;
enum class WebAppUrlLoaderResult;
}  // namespace webapps

namespace web_app {

class AppLock;
class WebAppDataRetriever;

// Given a url and web contents, this command determines if the given url is
// installable, what the webapps::AppId is, and if it is already installed.
class FetchInstallabilityForChromeManagement
    : public WebAppCommand<NoopLock,
                           InstallableCheckResult,
                           std::optional<webapps::AppId>> {
 public:
  FetchInstallabilityForChromeManagement(
      const GURL& url,
      base::WeakPtr<content::WebContents> web_contents,
      std::unique_ptr<webapps::WebAppUrlLoader> url_loader,
      std::unique_ptr<WebAppDataRetriever> data_retriever,
      FetchInstallabilityForChromeManagementCallback callback);
  ~FetchInstallabilityForChromeManagement() override;

  // WebAppCommand:
  void StartWithLock(std::unique_ptr<NoopLock>) override;

 private:
  void OnUrlLoadedCheckInstallability(webapps::WebAppUrlLoaderResult result);
  void OnWebAppInstallabilityChecked(
      std::optional<blink::Manifest> opt_manifest,
      bool valid_manifest_for_web_app,
      webapps::InstallableStatusCode error_code,
      std::optional<blink::mojom::ManifestRequestResult>
          manifest_request_result);
  void OnAppLockGranted();

  bool IsWebContentsDestroyed();

  std::unique_ptr<AppLock> app_lock_;
  std::unique_ptr<NoopLock> noop_lock_;

  const GURL url_;
  webapps::AppId app_id_;

  base::WeakPtr<content::WebContents> web_contents_;
  const std::unique_ptr<webapps::WebAppUrlLoader> url_loader_;
  const std::unique_ptr<WebAppDataRetriever> data_retriever_;

  base::WeakPtrFactory<FetchInstallabilityForChromeManagement> weak_factory_{
      this};
};

}  // namespace web_app

#endif  // CHROME_BROWSER_WEB_APPLICATIONS_COMMANDS_FETCH_INSTALLABILITY_FOR_CHROME_MANAGEMENT_H_
