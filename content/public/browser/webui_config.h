// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_PUBLIC_BROWSER_WEBUI_CONFIG_H_
#define CONTENT_PUBLIC_BROWSER_WEBUI_CONFIG_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

#include "content/common/content_export.h"
#include "url/gurl.h"

namespace content {

class BrowserContext;
class WebUIController;
class WebUI;

// Class that stores properties for a WebUI.
//
// Clients that implement WebUI pages subclass WebUIConfig, overload the
// relevant methods and add an instance of their subclass to WebUIConfigMap.
//
// WebUIConfig is used when navigating to chrome:// or chrome-untrusted://
// pages to create the WebUIController and register the URLDataSource for
// the WebUI.
//
// WebUI pages are currently being migrated to use WebUIConfig so not
// all existing WebUI pages use this.
class CONTENT_EXPORT WebUIConfig {
 public:
  // `process_lock_host`, if set, is the host of the shared process lock URL
  // (`chrome://<process_lock_host>/`) for this WebUI, e.g. "top-chrome".
  // Multiple `chrome://` WebUIs constructed with the same `process_lock_host`
  // can share a renderer process while keeping their own site URL
  // (`chrome://<host>/`), so their `WebUIType` remains distinct. Note that
  // WebUIs with the same `process_lock_host` are not process-isolated from each
  // other. Properties that the embedder decides per renderer process from a
  // site URL (e.g. `ContentBrowserClient::IsTopChromeWebUIURL()`) are
  // evaluated once when the process is created, so they must be the same for
  // all WebUIs with the same `process_lock_host`.
  //
  // CHECKs that `process_lock_host` is `std::nullopt` for any non-`chrome://`
  // scheme. `WebUIConfigMap` also CHECKs that it is not the host of a
  // registered `chrome://` WebUI. Defaults to `std::nullopt`, which locks the
  // renderer process to this WebUI's own site URL.
  explicit WebUIConfig(
      std::string_view scheme,
      std::string_view host,
      std::optional<std::string_view> process_lock_host = std::nullopt);
  virtual ~WebUIConfig();
  WebUIConfig(const WebUIConfig&) = delete;
  WebUIConfig& operator=(const WebUIConfig&) = delete;

  // Scheme for the WebUI.
  const std::string& scheme() const { return scheme_; }

  // Host the WebUI serves.
  const std::string& host() const { return host_; }

  // Host of the shared process lock URL (`chrome://<process_lock_host>/`), or
  // `std::nullopt` if the WebUI locks its renderer process to its own site URL.
  // See the constructor for details.
  const std::optional<std::string>& process_lock_host() const {
    return process_lock_host_;
  }

  // Returns whether the WebUI is enabled e.g. the necessary feature flags are
  // on/off, the WebUI is enabled in incognito, etc. Defaults to true.
  virtual bool IsWebUIEnabled(BrowserContext* browser_context);

  // Returns whether the WebUI should be used for the given |url|. Not all
  // WebUIs should be created for all requests to their host. Defaults to true.
  virtual bool ShouldHandleURL(const GURL& url);

  // Returns whether the browser should crash on javascript errors. Development
  // builds only. Defaults to false.
  virtual bool ShouldCrashOnJavascriptErrorInDevelopmentBuild() const;

  // Returns whether the WebUI should be kept marked as visible until the
  // first visually non-empty paint has occurred. Defaults to false.
  // The occlusion calculation can be expensive and block the first visually
  // non-empty paint. This config option is an optimization for that.
  virtual bool ShouldKeepVisibleUntilFirstVisuallyNonEmptyPaint();

  // Returns whether the WebUI supports in-process resource loading V2.
  // Defaults to false.
  // WARNING: WebUIs that opt-in to V2 MUST NOT dynamically update their
  // WebUIDataSource (e.g. via WebUIDataSource::Update() or ManagedUIHandler)
  // after the first navigation commits. Doing so will trigger a safety CHECK
  // crash, because V2 serializes and freezes resources during commit.
  virtual bool SupportsInProcessResourceLoadingV2() const;

  // Returns whether this WebUI is an initial WebUI, i.e. part of the browser's
  // own UI loaded in a dedicated `WebContents` created with
  // `WebContents::CreateParams::is_for_initial_webui`. Only enabled trusted
  // `chrome://` WebUIs (when `features::kInitialWebUI` is enabled) that also
  // support in-process resource loading V2
  // (`SupportsInProcessResourceLoadingV2() == true`) can be initial WebUIs.
  // Defaults to false.
  virtual bool IsInitialWebUI() const;

  // Returns a WebUIController for WebUI and GURL.
  //
  // URLDataSource is usually created in the constructor of WebUIController. The
  // URLDataSource should be the same as the one registered in
  // `RegisterURLDataSource()` or resources will fail to load.
  virtual std::unique_ptr<WebUIController> CreateWebUIController(
      WebUI* web_ui,
      const GURL& url) = 0;

  // This is called when registering or updating a Service Worker.
  //
  // The URLDataSource here should be the same as the one registered in
  // the WebUIController or resources will fail to load.
  virtual void RegisterURLDataSource(BrowserContext* browser_context) {}

 private:
  const std::string scheme_;
  const std::string host_;
  const std::optional<std::string> process_lock_host_;
};

// Templated class with an implementation for CreateWebUIController. Prefer
// to use this over WebUIConfig if the WebUIController can be created with
// a single WebUI argument.
template <typename T>
class CONTENT_EXPORT DefaultWebUIConfig : public WebUIConfig {
 public:
  explicit DefaultWebUIConfig(
      std::string_view scheme,
      std::string_view host,
      std::optional<std::string_view> process_lock_host = std::nullopt)
      : WebUIConfig(scheme, host, process_lock_host) {}
  ~DefaultWebUIConfig() override = default;

  std::unique_ptr<WebUIController> CreateWebUIController(
      WebUI* web_ui,
      const GURL& url) override {
    // Disallow dual constructibility.
    // The controller can be constructed either by T(WebUI*) or
    // T(WebUI*, const GURL&), ...
    static_assert(std::is_constructible_v<T, WebUI*> ||
                  std::is_constructible_v<T, WebUI*, const GURL&>);
    // ..., but not both.
    static_assert(!(std::is_constructible_v<T, WebUI*> &&
                    std::is_constructible_v<T, WebUI*, const GURL&>));
    if constexpr (std::is_constructible_v<T, WebUI*>) {
      return std::make_unique<T>(web_ui);
    }
    if constexpr (std::is_constructible_v<T, WebUI*, const GURL&>) {
      return std::make_unique<T>(web_ui, url);
    }
  }
};

}  // namespace content

#endif  // CONTENT_PUBLIC_BROWSER_WEBUI_CONFIG_H_
