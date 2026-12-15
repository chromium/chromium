// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/theme_colors_source_manager.h"

#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/check_is_test.h"
#include "base/debug/dump_without_crashing.h"
#include "base/feature_list.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/webui/theme_source.h"
#include "chrome/common/chrome_features.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/url_utils.h"
#include "net/base/url_util.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_version.h"
#include "services/network/public/cpp/cors/cors.h"
#include "third_party/blink/public/mojom/loader/local_resource_loader_config.mojom.h"
#include "ui/base/ui_base_types.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_provider_manager.h"
#include "ui/native_theme/native_theme.h"
#include "url/gurl.h"
#include "url/origin.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/views/frame/browser_view.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace {

constexpr char kThemeColorsCssUrl[] =
    "chrome://theme/colors.css?sets=ui,chrome";

}  // namespace

ThemeColorsSourceManager::ThemeColorsSourceManager(Profile* profile)
    : profile_(profile) {}

ThemeColorsSourceManager::~ThemeColorsSourceManager() = default;

void ThemeColorsSourceManager::PopulateLocalResourceLoaderConfig(
    blink::mojom::LocalResourceLoaderConfig* config,
    const url::Origin& requesting_origin,
    content::WebContents* web_contents,
    bool use_versioned_url) {
  if (use_versioned_url) {
    CHECK(web_contents && web_contents->IsForInitialWebUI());
  }

  const ui::ColorProvider* color_provider = nullptr;
  if (color_provider_for_testing_) {
    CHECK_IS_TEST();
    color_provider = color_provider_for_testing_.get();
  } else {
#if !BUILDFLAG(IS_ANDROID)
    // Use the Widget's ColorProvider to ensure matching the window's theme.
    // TODO(crbug.com/457618790): Explore making the browser early via
    // webui::GetBrowserWindowInterface().
    auto* browser_window =
        BrowserWindow::FindBrowserWindowWithWebContents(web_contents);
    if (browser_window) {
      color_provider = browser_window->GetColorProvider();
    }
#else
    // `BrowserWindow` is desktop-only. On Android, the embedder attaches the
    // `WindowAndroid` (the WebContents' `ColorProviderSource`, which supplies
    // the Activity's Java `Context` for dynamic theme colors) before starting
    // the navigation, so the WebContents' `ColorProvider` reflects the window's
    // theme.
    if (web_contents) {
      color_provider = &web_contents->GetColorProvider();
    }
#endif  // !BUILDFLAG(IS_ANDROID)

    // Fallback to ThemeService if we couldn't get the ColorProvider from the
    // BrowserWindow or prewarming sequence. We prioritize the BrowserWindow's
    // ColorProvider to ensure consistency with the native window's theme, but
    // during early platform initialization, e.g. before the native view is
    // fully attached, it might not be available yet.
    if (!color_provider) {
      auto* theme_service = ThemeServiceFactory::GetForProfile(profile_);
      ui::ColorProviderKey key = theme_service->GetColorProviderKey(
          ui::NativeTheme::GetInstanceForNativeUi()->GetColorProviderKey(
              nullptr),
          profile_);
      color_provider = ui::ColorProviderManager::Get().GetColorProviderFor(key);
    }
  }
  CHECK(color_provider);

  PopulateLocalResourceLoaderConfigInternal(config, requesting_origin,
                                            *color_provider, use_versioned_url);
}

// static
void ThemeColorsSourceManager::PopulateLocalResourceLoaderConfig(
    blink::mojom::LocalResourceLoaderConfig* config,
    const url::Origin& requesting_origin,
    const ui::ColorProvider& color_provider) {
  PopulateLocalResourceLoaderConfigInternal(
      config, requesting_origin, color_provider, /*use_versioned_url=*/false);
}

// static
void ThemeColorsSourceManager::PopulateLocalResourceLoaderConfigInternal(
    blink::mojom::LocalResourceLoaderConfig* config,
    const url::Origin& requesting_origin,
    const ui::ColorProvider& color_provider,
    bool use_versioned_url) {
  GURL theme_url(kThemeColorsCssUrl);

  std::optional<std::string> css_content =
      ThemeSource::GenerateColorsCss(color_provider, theme_url);

  if (!css_content) {
    return;
  }

  std::string version;
  if (use_versioned_url) {
    version = base::NumberToString(color_provider.unique_id());
    theme_url = net::AppendQueryParameter(theme_url, "version", version);
  }

  // Add the generated CSS to the config.
  url::Origin theme_origin = url::Origin::Create(theme_url);
  auto& source = config->sources[theme_origin];
  if (source.is_null()) {
    source = blink::mojom::LocalResourceSource::New();
  }

  // Allow the requesting origin to access this resource.
  // Since the resource is served from `chrome://theme/`, we must explicitly
  // allow the `requesting_origin` via Access-Control-Allow-Origin if it
  // differs. Keep `serialized_origin` alive until `Build()` copies header
  // views.
  net::HttpResponseHeaders::Builder headers_builder(net::HttpVersion(1, 1),
                                                    "200 OK");
  std::string serialized_origin;
  if (!requesting_origin.IsSameOriginWith(theme_origin)) {
    serialized_origin = requesting_origin.Serialize();
    headers_builder.AddHeader(
        network::cors::header_names::kAccessControlAllowOrigin,
        serialized_origin);
    headers_builder.AddHeader(net::HttpResponseHeaders::kVary,
                              net::HttpRequestHeaders::kOrigin);
  }
  source->headers = headers_builder.Build()->raw_headers();

  auto resource_path = std::string(theme_url.path());
  if (!resource_path.empty() && resource_path[0] == '/') {
    resource_path = resource_path.substr(1);
  }

  std::string canonical_query = content::GetCanonicalQuery(theme_url);
  if (!canonical_query.empty()) {
    base::StrAppend(&resource_path, {"?", canonical_query});
  }

  source->path_to_resource_map[resource_path] =
      blink::mojom::LocalResourceValue::NewResponseBody(
          std::move(*css_content));

  if (use_versioned_url) {
    auto it = config->sources.find(requesting_origin);
    CHECK(it != config->sources.end() && it->second);
    it->second->replacement_strings[kColorsCssVersionParamKey] =
        base::StrCat({"&version=", version});
  }
}

void ThemeColorsSourceManager::SetColorProviderForTesting(
    const ui::ColorProvider* color_provider) {
  color_provider_for_testing_ = color_provider;
}
