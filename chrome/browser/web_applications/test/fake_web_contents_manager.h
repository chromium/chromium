// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_WEB_APPLICATIONS_TEST_FAKE_WEB_CONTENTS_MANAGER_H_
#define CHROME_BROWSER_WEB_APPLICATIONS_TEST_FAKE_WEB_CONTENTS_MANAGER_H_

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_contents/web_app_data_retriever.h"
#include "chrome/browser/web_applications/web_contents/web_app_icon_downloader.h"
#include "chrome/browser/web_applications/web_contents/web_contents_manager.h"
#include "components/webapps/browser/installable/installable_logging.h"
#include "components/webapps/browser/web_contents/web_app_url_loader.h"
#include "components/webapps/common/web_page_metadata.mojom-forward.h"
#include "third_party/blink/public/common/manifest/manifest.h"
#include "url/gurl.h"

class GURL;
class SkBitmap;

namespace content {
class WebContents;
}

namespace web_app {

// This class facilities creating WebAppUrlLoaders and WebAppDataRetrievers that
// reflect a fake network state. This class can be re-used when creating a
// general dependency wrapper for the web contents system, see
// http://b/262606416.
class FakeWebContentsManager : public WebContentsManager {
 public:
  static constexpr std::string_view kBasicInstallIconUrl =
      "https://www.example.com/icon.png";
  static constexpr int kBasicInstallIconSize = 144;

  // Some helper methods.
  static webapps::mojom::WebPageMetadataPtr CreateMetadataWithTitle(
      std::u16string title);
  static webapps::mojom::WebPageMetadataPtr CreateMetadataWithIconAndTitle(
      std::u16string title,
      GURL document_icon_url,
      int32_t icon_size);

  // State used to represent a page at a url, which is retrieved through
  // `LoadUrl`, `GetWebAppInstallInfo`, and
  // `CheckInstallabilityAndRetrieveManifest`.
  struct FakePageState {
    FakePageState();
    ~FakePageState();
    FakePageState(FakePageState&&);
    FakePageState& operator=(FakePageState&&);

    // `WebAppUrlLoader::LoadUrl`:
    // If this is populated, then a redirection is always assumed. If the
    // redirection is allowed by the `LoadUrlComparison`, then `url_load_result`
    // will be given as the result. Otherwise,`kRedirectedUrlLoaded` is
    // returned.
    std::optional<GURL> redirection_url;
    webapps::WebAppUrlLoaderResult url_load_result =
        webapps::WebAppUrlLoaderResult::kFailedErrorPageLoaded;

    // `WebAppDataRetriever::GetWebAppInstallInfo`:
    bool return_null_info = false;
    std::optional<std::u16string> title;
    webapps::mojom::WebPageMetadataPtr opt_metadata;

    // `WebAppDataRetriever::CheckInstallabilityAndRetrieveManifest`:
    // Called when this call is executed.
    base::OnceClosure on_manifest_fetch;
    bool return_null_manifest = false;
    bool has_service_worker = false;
    // An empty url is considered an absent url.
    GURL manifest_url;
    bool valid_manifest_for_web_app = false;
    std::optional<blink::Manifest> opt_manifest;
    std::optional<blink::mojom::ManifestRequestResult> manifest_request_result;

    webapps::InstallableStatusCode error_code =
        webapps::InstallableStatusCode::NO_ERROR_DETECTED;
    GURL favicon_url;
    std::vector<SkBitmap> favicon;
    bool trigger_primary_page_changed_on_favicon_fetch = false;
  };

  // State used to represent an icon at a url, which is retrieved through
  // `GetIcons`.
  struct FakeIconState {
    FakeIconState();
    ~FakeIconState();
    FakeIconState(FakeIconState&&);
    FakeIconState& operator=(FakeIconState&&);

    int http_status_code = 200;
    std::vector<SkBitmap> bitmaps;

    // Runs whenever `WebAppIconDownloader::Start()` is called, can be used to
    // mimic things like system shutdown happening asynchronously.
    base::OnceClosure on_icon_fetched;

    // This can be used to test the early-exit normally caused by the
    // WebContents closing or navigating away.
    bool trigger_primary_page_changed_if_fetched = false;
  };

  FakeWebContentsManager();
  ~FakeWebContentsManager() override;

  void SetUrlLoaded(content::WebContents* web_contents, const GURL& url);

  // WebContentsManager implementation:
  std::unique_ptr<webapps::WebAppUrlLoader> CreateUrlLoader() override;
  std::unique_ptr<WebAppDataRetriever> CreateDataRetriever() override;
  std::unique_ptr<WebAppIconDownloader> CreateIconDownloader() override;
  base::CallbackListSubscription GetPrimaryPageAllSpecifiedManifests(
      content::WebContents& web_contents,
      AllManifestsCallbackList::CallbackType callback) override;
  std::optional<webapps::AppId> GetAppIdForWebContents(
      content::WebContents* web_contents) const override;
  FakeWebContentsManager* AsFakeWebContentsManagerForTesting() override;

  // Set the behavior for calls to `GetIcons` from wrappers returned by this
  // fake class.
  void SetIconState(const GURL& icon_url, FakeIconState icon_state);
  FakeIconState& GetOrCreateIconState(const GURL& icon_url);
  void DeleteIconState(const GURL& icon_url);

  // Set the behavior for calls to `LoadUrl`, `GetWebAppInstallInfo`, and
  // `CheckInstallabilityAndRetrieveManifest` from wrappers returned by this
  // fake class.
  webapps::AppId CreateBasicInstallPageState(
      const GURL& install_url,
      const GURL& manifest_url,
      const GURL& start_url,
      std::u16string_view name = u"Basic app name");
  void SetPageState(const GURL& gurl, FakePageState page_state);
  FakePageState& GetOrCreatePageState(const GURL& gurl);
  void DeletePageState(const GURL& gurl);
  bool HasPageState(const GURL& gurl);

  using LoadUrlTracker = base::RepeatingCallback<void(
      content::NavigationController::LoadURLParams& load_url_params,
      content::WebContents* web_contents,
      webapps::WebAppUrlLoader::UrlComparison url_comparison)>;

  // Specify a `base::RepeatingCallback` that is invoked with the arguments
  // passed to `WebAppUrlLoader::LoadUrl` whenever it is called on one of the
  // `WebAppUrlLoader`s created by this class.
  void TrackLoadUrlCalls(LoadUrlTracker load_url_tracker);

  using PrepareForLoadCallback =
      base::RepeatingCallback<webapps::WebAppUrlLoaderResult(
          content::WebContents* web_contents)>;

  // Specify a `base::RepeatingCallback` that is invoked when
  // `WebAppUrlLoader::PrepareForLoad` is called on a loader created by this
  // class. Its return value is posted asynchronously to the caller's callback.
  void SetPrepareForLoadCallback(
      PrepareForLoadCallback prepare_for_load_callback);

  base::WeakPtr<FakeWebContentsManager> GetWeakPtr();

 private:
  class FakeUrlLoader;
  class FakeWebAppIconDownloader;
  class FakeWebAppDataRetriever;

  LoadUrlTracker load_url_tracker_ = base::DoNothing();
  PrepareForLoadCallback prepare_for_load_callback_;

  std::map<GURL, FakeIconState> icon_state_;
  std::map<GURL, FakePageState> page_state_;

  // This is a hack that can be removed once we centralize WebContents usage
  // through one wrapper class. This keeps track of the last loaded url for the
  // given web contents pointer, allowing the data retriver to know what the url
  // loader did.
  std::map<content::WebContents*, GURL> loaded_urls_;

  base::WeakPtrFactory<FakeWebContentsManager> weak_factory_{this};
};

}  // namespace web_app

#endif  // CHROME_BROWSER_WEB_APPLICATIONS_TEST_FAKE_WEB_CONTENTS_MANAGER_H_
