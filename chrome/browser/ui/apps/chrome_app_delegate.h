// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_APPS_CHROME_APP_DELEGATE_H_
#define CHROME_BROWSER_UI_APPS_CHROME_APP_DELEGATE_H_

#include <memory>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "build/build_config.h"
#include "chrome/browser/shell_integration.h"
#include "extensions/browser/app_window/app_delegate.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"
#include "ui/gfx/geometry/rect.h"

class GURL;
class Profile;
class ScopedKeepAlive;
class ScopedProfileKeepAlive;

namespace content {
class NavigationHandle;
struct OpenURLParams;
class WebContents;
}  // namespace content

#if BUILDFLAG(IS_CHROMEOS)
namespace policy {
class DlpContentTabHelper;
}  // namespace policy
#endif

class ChromeAppDelegate : public extensions::AppDelegate {
 public:
  // Params:
  //   keep_alive: Whether this object should keep the browser alive.
  explicit ChromeAppDelegate(Profile* profile, bool keep_alive);

  ChromeAppDelegate(const ChromeAppDelegate&) = delete;
  ChromeAppDelegate& operator=(const ChromeAppDelegate&) = delete;

  ~ChromeAppDelegate() override;

  static void DisableExternalOpenForTesting();

  // Invokes the post-default-browser-check URL handling with a test-supplied
  // default browser `state` and an `open_external_callback` invoked in place of
  // `platform_util::OpenExternal()`.
  static void OpenURLAfterCheckIsDefaultBrowserForTesting(
      std::unique_ptr<content::WebContents> source,
      const content::OpenURLParams& params,
      shell_integration::DefaultWebClientState state,
      base::OnceCallback<void(const GURL&)> open_external_callback);

  // Invokes `OnAppTerminating()` directly so tests can verify termination
  // handling without broadcasting `NotifyAppTerminating()` to the whole browser
  // process.
  void OnAppTerminatingForTesting();

 private:
  static void RelinquishKeepAliveAfterTimeout(
      const base::WeakPtr<ChromeAppDelegate>& chrome_app_delegate);

  class NewWindowContentsDelegate;

  // extensions::AppDelegate:
  void InitWebContents(content::WebContents* web_contents) override;
  void RenderFrameCreated(content::RenderFrameHost* frame_host) override;
  void ResizeWebContents(content::WebContents* web_contents,
                         const gfx::Size& size) override;
  content::WebContents* OpenURLFromTab(
      content::BrowserContext* context,
      content::WebContents* source,
      const content::OpenURLParams& params,
      base::OnceCallback<void(content::NavigationHandle&)>
          navigation_handle_callback) override;
  void AddNewContents(content::BrowserContext* context,
                      std::unique_ptr<content::WebContents> new_contents,
                      const GURL& target_url,
                      ui::mojom::WindowOpenDisposition disposition,
                      const blink::mojom::WindowFeatures& window_features,
                      bool user_gesture) override;
  void RunFileChooser(content::RenderFrameHost* render_frame_host,
                      scoped_refptr<content::FileSelectListener> listener,
                      const blink::mojom::FileChooserParams& params) override;
  void RequestMediaAccessPermission(
      content::WebContents* web_contents,
      const content::MediaStreamRequest& request,
      content::MediaResponseCallback callback,
      const extensions::Extension* extension) override;
  bool CheckMediaAccessPermission(
      content::RenderFrameHost* render_frame_host,
      const url::Origin& security_origin,
      blink::mojom::MediaStreamType type,
      const extensions::Extension* extension) override;
  int PreferredIconSize() const override;
  void SetWebContentsBlocked(content::WebContents* web_contents,
                             bool blocked) override;
  bool IsWebContentsVisible(content::WebContents* web_contents) override;
  void SetTerminatingCallback(base::OnceClosure callback) override;
  void OnHide() override;
  void OnShow() override;
  content::PictureInPictureResult EnterPictureInPicture(
      content::WebContents* web_contents) override;
  void ExitPictureInPicture() override;

  // Acquires browser and profile keep-alive handles when allowed by
  // `ShouldAcquireKeepAlive()`.
  void AcquireKeepAlive();

  // Releases both keep-alive handles safely via stack locals to avoid nested
  // double-reset if `~ScopedKeepAlive()` destroys `this`.
  void RelinquishKeepAlive();

  // Returns true if this delegate is allowed to acquire keep-alive handles
  // (false on ChromeOS once shutdown or session termination starts).
  bool ShouldAcquireKeepAlive() const;

  void OnAppTerminating();
#if BUILDFLAG(IS_CHROMEOS)
  // Updates `closing_all_browsers_` and releases keep-alive handles when
  // ChromeOS begins closing all browsers.
  void OnClosingAllBrowsers(bool closing);
#endif  // BUILDFLAG(IS_CHROMEOS)

  bool has_been_shown_;
  bool is_hidden_;
  const raw_ptr<Profile> profile_;
  std::unique_ptr<ScopedKeepAlive> keep_alive_;
  std::unique_ptr<ScopedProfileKeepAlive> profile_keep_alive_;
  std::unique_ptr<NewWindowContentsDelegate> new_window_contents_delegate_;
#if BUILDFLAG(IS_CHROMEOS)
  std::unique_ptr<policy::DlpContentTabHelper> dlp_content_tab_helper_;
#endif
  base::OnceClosure terminating_callback_;
  base::CallbackListSubscription subscription_;
#if BUILDFLAG(IS_CHROMEOS)
  bool closing_all_browsers_ = false;
  bool app_terminating_ = false;
  base::CallbackListSubscription closing_all_browsers_subscription_;
#endif  // BUILDFLAG(IS_CHROMEOS)
  base::WeakPtrFactory<ChromeAppDelegate> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_APPS_CHROME_APP_DELEGATE_H_
