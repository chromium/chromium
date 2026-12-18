// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/webapps/browser/android/shortcut_info.h"

#include <algorithm>
#include <optional>
#include <string>

#include "base/android/device_info.h"
#include "base/feature_list.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "build/android_buildflags.h"
#include "components/webapps/browser/android/webapps_icon_utils.h"
#include "components/webapps/browser/features.h"
#include "net/base/url_util.h"
#include "third_party/blink/public/common/manifest/manifest.h"
#include "third_party/blink/public/common/manifest/manifest_icon_selector.h"
#include "ui/gfx/geometry/size.h"
#include "url/url_constants.h"

namespace webapps {

namespace {

// The maximum number of shortcuts an Android launcher supports.
// https://developer.android.com/guide/topics/ui/shortcuts#shortcut-limitations
constexpr size_t kMaxShortcuts = 4;

bool IsWebApkDisplayMode(blink::mojom::DisplayMode display_mode) {
  return (display_mode == blink::mojom::DisplayMode::kStandalone ||
          display_mode == blink::mojom::DisplayMode::kFullscreen ||
          display_mode == blink::mojom::DisplayMode::kMinimalUi);
}

WebApkManifestFeatureSet CollectManifestOnlyFeatures(
    const blink::Manifest& manifest) {
  WebApkManifestFeatureSet features;
  if (manifest.has_custom_id()) {
    features.Put(WebApkManifestFeature::kExplicitManifestId);
  }
  if (!manifest.display_override().empty()) {
    features.Put(WebApkManifestFeature::kDisplayOverride);
    for (const auto& item : manifest.display_override()) {
      if (item.display() == blink::mojom::DisplayMode::kWindowControlsOverlay) {
        features.Put(WebApkManifestFeature::kDisplayOverrideWco);
      }
    }
  }
  if (manifest.launch_handler().has_value() &&
      manifest.launch_handler()->client_mode_valid_and_specified()) {
    features.Put(WebApkManifestFeature::kLaunchHandler);
  }
  if (!manifest.file_handlers().empty()) {
    features.Put(WebApkManifestFeature::kFileHandlers);
  }
  if (!manifest.protocol_handlers().empty()) {
    features.Put(WebApkManifestFeature::kProtocolHandlers);
  }
  for (const auto& icon : manifest.icons()) {
    if (std::ranges::contains(
            icon.purpose,
            blink::mojom::ManifestImageResource_Purpose::MONOCHROME)) {
      features.Put(WebApkManifestFeature::kMonochromeIcon);
    }
    if (std::ranges::contains(icon.sizes, gfx::Size(0, 0))) {
      features.Put(WebApkManifestFeature::kIconSizesAny);
    }
    if (icon.src.SchemeIs(url::kDataScheme)) {
      features.Put(WebApkManifestFeature::kIconDataUrl);
    }
  }
  return features;
}

WebApkManifestFeatureSet GetWebApkManifestFeatures(const ShortcutInfo& info) {
  WebApkManifestFeatureSet features = info.manifest_only_features;
  features.Put(WebApkManifestFeature::kTotal);

  if (!info.shortcut_items.empty()) {
    features.Put(WebApkManifestFeature::kShortcuts);
  }
  if (info.share_target.has_value()) {
    features.Put(WebApkManifestFeature::kShareTarget);
    if (!info.share_target->params.files.empty()) {
      features.Put(WebApkManifestFeature::kShareTargetFiles);
    }
    if (!info.share_target->params.url.empty()) {
      features.Put(WebApkManifestFeature::kShareTargetUrl);
    }
  }
  if (info.orientation != device::mojom::ScreenOrientationLockType::DEFAULT) {
    features.Put(WebApkManifestFeature::kOrientation);
  }
  if (info.is_primary_icon_maskable) {
    features.Put(WebApkManifestFeature::kMaskablePrimaryIcon);
  }
  if (info.splash_image_url.is_valid() &&
      info.splash_image_url != info.best_primary_icon_url) {
    features.Put(WebApkManifestFeature::kDistinctSplashIcon);
  }
  if (info.scope.is_valid() && info.scope.path().size() > 1) {
    features.Put(WebApkManifestFeature::kScopePathPrefix);
  }
  if (info.url.SchemeIs(url::kHttpScheme) && net::IsLocalhost(info.url)) {
    features.Put(WebApkManifestFeature::kLocalhostHttp);
  }

  return features;
}

}  // namespace

using blink::mojom::DisplayMode;

ShareTargetParamsFile::ShareTargetParamsFile() = default;

ShareTargetParamsFile::ShareTargetParamsFile(
    const ShareTargetParamsFile& other) = default;

ShareTargetParamsFile::~ShareTargetParamsFile() = default;

ShareTargetParams::ShareTargetParams() = default;

ShareTargetParams::ShareTargetParams(const ShareTargetParams& other) = default;

ShareTargetParams::~ShareTargetParams() = default;

ShareTarget::ShareTarget() = default;

ShareTarget::~ShareTarget() = default;

ShortcutInfo::ShortcutInfo(const GURL& shortcut_url)
    : url(shortcut_url),
      scope(shortcut_url.GetWithoutFilename()),
      manifest_id(shortcut_url) {}

ShortcutInfo::ShortcutInfo(const ShortcutInfo& other) = default;

ShortcutInfo::~ShortcutInfo() = default;

// static
std::unique_ptr<ShortcutInfo> ShortcutInfo::CreateShortcutInfo(
    const GURL& url,
    const GURL& manifest_url,
    const blink::Manifest& manifest,
    const mojom::WebPageMetadata& web_page_metadata,
    const GURL& primary_icon_url,
    bool primary_icon_maskable) {
  auto shortcut_info = std::make_unique<ShortcutInfo>(url);
  shortcut_info->UpdateFromWebPageMetadata(web_page_metadata);
  shortcut_info->UpdateFromManifest(manifest);
  shortcut_info->manifest_url = manifest_url;
  shortcut_info->best_primary_icon_url = primary_icon_url;
  shortcut_info->is_primary_icon_maskable = primary_icon_maskable;
  shortcut_info->UpdateBestSplashIcon(manifest);
  return shortcut_info;
}

std::map<GURL, std::unique_ptr<WebappIcon>> ShortcutInfo::GetWebApkIcons()
    const {
  std::map<GURL, std::unique_ptr<WebappIcon>> icons;
  if (best_primary_icon_url.is_valid()) {
    icons.emplace(best_primary_icon_url,
                  std::make_unique<WebappIcon>(best_primary_icon_url,
                                               is_primary_icon_maskable,
                                               webapk::Image::PRIMARY_ICON));
  }

  if (splash_image_url.is_valid()) {
    auto it = icons.find(splash_image_url);
    if (it != icons.end()) {
      it->second->AddUsage(webapk::Image::SPLASH_ICON);
    } else {
      icons.emplace(splash_image_url,
                    std::make_unique<WebappIcon>(splash_image_url,
                                                 is_splash_image_maskable,
                                                 webapk::Image::SPLASH_ICON));
    }
  }

  for (const auto& shortcut_icon_url : best_shortcut_icon_urls) {
    auto it = icons.find(shortcut_icon_url);
    if (it != icons.end()) {
      it->second->AddUsage(webapk::Image::SHORTCUT_ICON);
    } else {
      icons.emplace(shortcut_icon_url,
                    std::make_unique<WebappIcon>(shortcut_icon_url, false,
                                                 webapk::Image::SHORTCUT_ICON));
    }
  }

  return icons;
}

void ShortcutInfo::UpdateFromWebPageMetadata(
    const mojom::WebPageMetadata& metadata) {
  std::u16string title;
  base::TrimWhitespace(metadata.title, base::TrimPositions::TRIM_ALL, &title);
  if (!title.empty()) {
    user_title = title;
  }
  std::u16string app_name;
  base::TrimWhitespace(metadata.application_name, base::TrimPositions::TRIM_ALL,
                       &app_name);
  if (!app_name.empty()) {
    user_title = app_name;
  }
  short_name = user_title;
  name = user_title;

  if (!metadata.description.empty()) {
    description = metadata.description;
  }
  if (metadata.application_url.is_valid() &&
      url::IsSameOriginWith(metadata.application_url, url)) {
    url = metadata.application_url;
    scope = metadata.application_url.GetWithoutFilename();
  }
  if (metadata.mobile_capable == mojom::WebPageMobileCapable::ENABLED ||
      metadata.mobile_capable == mojom::WebPageMobileCapable::ENABLED_APPLE) {
    display = blink::mojom::DisplayMode::kStandalone;
  }
}

void ShortcutInfo::UpdateFromManifest(const blink::Manifest& manifest) {
  std::u16string s_name = manifest.short_name().value_or(std::u16string());
  std::u16string f_name = manifest.name().value_or(std::u16string());
  if (!s_name.empty() || !f_name.empty()) {
    short_name = s_name;
    name = f_name;
    if (short_name.empty())
      short_name = name;
    else if (name.empty())
      name = short_name;
    user_title = short_name;
  }

  if (manifest.description().has_value()) {
    description = manifest.description().value();
  }

  // Set the url based on the manifest value, if any.
  if (manifest.start_url().is_valid()) {
    url = manifest.start_url();
  }

  if (manifest.scope().is_valid()) {
    scope = manifest.scope();
  }

  if (manifest.id().is_valid()) {
    manifest_id = manifest.id();
  }

  // Set the display based on the manifest value, if any.
  if (manifest.display() != DisplayMode::kUndefined) {
    display = manifest.display();
  }

  for (const auto& item : manifest.display_override()) {
    if (item.display() == DisplayMode::kBrowser ||
        item.display() == DisplayMode::kMinimalUi ||
        item.display() == DisplayMode::kStandalone ||
        item.display() == DisplayMode::kFullscreen) {
      display = item.display();
      break;
    }
  }

  if (display == DisplayMode::kStandalone ||
      display == DisplayMode::kFullscreen ||
      display == DisplayMode::kMinimalUi) {
    // Set the orientation based on the manifest value, or ignore if the display
    // mode is different from 'standalone', 'fullscreen' or 'minimal-ui'.
    if (manifest.orientation() !=
        device::mojom::ScreenOrientationLockType::DEFAULT) {
      // TODO(mlamouri): Send a message to the developer console if we ignored
      // Manifest orientation because display property is not set.
      orientation = manifest.orientation();
    }
  }

  // Set the theme and background colors based on the manifest values, if any.
  theme_color = manifest.theme_color();
  background_color = manifest.background_color();

  // Set the icon urls based on the icons in the manifest, if any.
  icon_urls.clear();
  for (const auto& icon : manifest.icons()) {
    icon_urls.push_back(icon.src.spec());
  }

  // Set the screenshots urls based on the screenshots in the manifest, if any.
  screenshot_urls.clear();
  for (const auto& screenshot : manifest.screenshots()) {
    screenshot_urls.push_back(screenshot.image.src);
  }

  if (manifest.share_target()) {
    share_target = ShareTarget();
    share_target->action = manifest.share_target()->action;
    share_target->method = manifest.share_target()->method;
    share_target->enctype = manifest.share_target()->enctype;
    if (manifest.share_target()->params.text) {
      share_target->params.text = *manifest.share_target()->params.text;
    }
    if (manifest.share_target()->params.title) {
      share_target->params.title = *manifest.share_target()->params.title;
    }
    if (manifest.share_target()->params.url) {
      share_target->params.url = *manifest.share_target()->params.url;
    }

    for (blink::Manifest::FileFilter manifest_share_target_file :
         manifest.share_target()->params.files) {
      ShareTargetParamsFile share_target_params_file;
      share_target_params_file.name = manifest_share_target_file.name;
      share_target_params_file.accept = manifest_share_target_file.accept;
      share_target->params.files.push_back(share_target_params_file);
    }
  }

  shortcut_items = manifest.shortcuts();
  if (shortcut_items.size() > kMaxShortcuts)
    shortcut_items.resize(kMaxShortcuts);

  for (auto& shortcut_item : shortcut_items) {
    if (!shortcut_item.short_name || shortcut_item.short_name->empty())
      shortcut_item.short_name = shortcut_item.name;
  }

  // |best_shortcut_icon_urls| must stay parallel to |shortcut_items| (see
  // shortcut_info.h). |shortcut_items| was replaced above, so drop the URLs
  // chosen by any previous calls as well; otherwise repeated calls (e.g.
  // WebApkUpdateDataFetcher re-fetching after an in-scope navigation) keep
  // appending and the two vectors diverge. See https://crbug.com/571884672.
  best_shortcut_icon_urls.clear();

  int ideal_shortcut_icons_size_px =
      WebappsIconUtils::GetIdealShortcutIconSizeInPx();
  for (const auto& manifest_shortcut : shortcut_items) {
    blink::ManifestIconSelectorParams shortcut_params;
    shortcut_params.ideal_icon_size_in_px = ideal_shortcut_icons_size_px;
    shortcut_params.minimum_icon_size_in_px = ideal_shortcut_icons_size_px / 2;
    shortcut_params.purpose = blink::mojom::ManifestImageResource_Purpose::ANY;
    auto shortcut_result = blink::ManifestIconSelector::FindBestMatchingIcon(
        manifest_shortcut.icons, shortcut_params);
    GURL best_url = shortcut_result ? shortcut_result->icon_url : GURL();
    best_shortcut_icon_urls.push_back(std::move(best_url));
  }

  // Set the dark theme and dark background colors based on the manifest values,
  // if any.
  dark_theme_color = manifest.dark_theme_color();
  dark_background_color = manifest.dark_background_color();

  manifest_only_features = CollectManifestOnlyFeatures(manifest);
}

void ShortcutInfo::UpdateBestSplashIcon(const blink::Manifest& manifest) {
  ideal_splash_image_size_in_px =
      WebappsIconUtils::GetIdealSplashImageSizeInPx();
  minimum_splash_image_size_in_px =
      WebappsIconUtils::GetMinimumSplashImageSizeInPx();

  // Try fetching maskable icon for splash image first, if that fails, fallback
  // to ANY icon.
  blink::ManifestIconSelectorParams params;
  params.ideal_icon_size_in_px = ideal_splash_image_size_in_px;
  params.minimum_icon_size_in_px = minimum_splash_image_size_in_px;
  params.purpose = blink::mojom::ManifestImageResource_Purpose::MASKABLE;
  auto result = blink::ManifestIconSelector::FindBestMatchingIcon(
      manifest.icons(), params);
  if (!result) {
    params.purpose = blink::mojom::ManifestImageResource_Purpose::ANY;
    result = blink::ManifestIconSelector::FindBestMatchingIcon(manifest.icons(),
                                                               params);
  }
  if (result) {
    splash_image_url = result->icon_url;
    is_splash_image_maskable =
        result->icon_purpose ==
        blink::mojom::ManifestImageResource_Purpose::MASKABLE;
  } else {
    is_splash_image_maskable = false;
  }
}

void ShortcutInfo::UpdateDisplayMode(bool webapk_compatible) {
  if (webapk_compatible) {
    if (!IsWebApkDisplayMode(display)) {
      display = DisplayMode::kMinimalUi;
    }
  } else {
    if (IsWebApkDisplayMode(display)) {
      display = DisplayMode::kMinimalUi;
    } else {
      display = DisplayMode::kBrowser;
    }
  }
}

void ShortcutInfo::UpdateDisplayMode(AddToHomescreenParams::AppType app_type) {
  switch (app_type) {
    case AddToHomescreenParams::AppType::WEBAPK_DIY:
      if (!IsWebApkDisplayMode(display)) {
        display = base::android::device_info::is_desktop()
                      ? DisplayMode::kMinimalUi
                      : DisplayMode::kStandalone;
      }
      break;
    case AddToHomescreenParams::AppType::WEBAPK:
    case AddToHomescreenParams::AppType::TWA:
      UpdateDisplayMode(/*webapk_compatible=*/true);
      break;
    case AddToHomescreenParams::AppType::SHORTCUT:
    case AddToHomescreenParams::AppType::NATIVE:
      UpdateDisplayMode(/*webapk_compatible=*/false);
      break;
  }
}

void ShortcutInfo::RecordWebApkInstallManifestFeatures() const {
  for (WebApkManifestFeature feature : GetWebApkManifestFeatures(*this)) {
    base::UmaHistogramEnumeration("WebApk.Install.ManifestFeature", feature);
  }
}

}  // namespace webapps
