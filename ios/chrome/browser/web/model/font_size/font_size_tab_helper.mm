// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/web/model/font_size/font_size_tab_helper.h"

#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

#import <ranges>
#import <string>
#import <string_view>
#import <utility>

#import "base/check.h"
#import "base/feature_list.h"
#import "base/functional/callback_helpers.h"
#import "base/metrics/user_metrics.h"
#import "base/metrics/user_metrics_action.h"
#import "base/strings/stringprintf.h"
#import "base/strings/sys_string_conversions.h"
#import "base/values.h"
#import "components/google/core/common/google_util.h"
#import "components/pref_registry/pref_registry_syncable.h"
#import "components/prefs/pref_service.h"
#import "components/prefs/scoped_user_pref_update.h"
#import "components/ukm/ios/ukm_url_recorder.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/web/model/features.h"
#import "ios/chrome/browser/web/model/font_size/font_size_java_script_feature.h"
#import "ios/components/ui_util/dynamic_type_util.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"
#import "services/metrics/public/cpp/ukm_builders.h"
#import "ui/base/device_form_factor.h"

namespace {

// Suffix appended to the host of Google AMP cache pages in the zoom pref keys.
constexpr std::string_view kAmpUrlKeySuffix = "/amp";

// Adds to `hosts` the hosts of the zoom levels in `zoom_levels`. Zoom levels
// are stored by dotted path, so a host like `www.example.com` is stored as
// nested dictionaries; `host_prefix` is the part of the host already visited.
void CollectZoomHosts(const base::DictValue& zoom_levels,
                      const std::string& host_prefix,
                      std::set<std::string>& hosts) {
  for (const auto [key, value] : zoom_levels) {
    std::string host = host_prefix.empty() ? key : host_prefix + "." + key;
    if (value.is_dict()) {
      CollectZoomHosts(value.GetDict(), host, hosts);
      continue;
    }
    if (host.ends_with(kAmpUrlKeySuffix)) {
      host.resize(host.size() - kAmpUrlKeySuffix.size());
    }
    hosts.insert(std::move(host));
  }
}

}  // namespace

FontSizeTabHelper::FontSizeTabHelper(web::WebState* web_state)
    : web_state_(web_state), weak_factory_(this) {
  CHECK(web_state_->IsRealized());
  web_state_->AddObserver(this);
  FontSizeJavaScriptFeature* feature = FontSizeJavaScriptFeature::GetInstance();
  feature->GetWebFramesManager(web_state_)->AddObserver(this);

  base::RepeatingCallback<void(NSNotification*)> callback =
      base::IgnoreArgs<NSNotification*>(
          base::BindRepeating(&FontSizeTabHelper::OnContentSizeCategoryChanged,
                              weak_factory_.GetWeakPtr()));

  notification_observer_ = [[NSNotificationCenter defaultCenter]
      addObserverForName:UIContentSizeCategoryDidChangeNotification
                  object:nil
                   queue:nil
              usingBlock:base::CallbackToBlock(callback)];
}

FontSizeTabHelper::~FontSizeTabHelper() {
  [[NSNotificationCenter defaultCenter] removeObserver:notification_observer_];
}

// static
void FontSizeTabHelper::RegisterProfilePrefs(
    user_prefs::PrefRegistrySyncable* registry) {
  registry->RegisterDictionaryPref(prefs::kIosUserZoomMultipliers);
}

// static
bool FontSizeTabHelper::IsTextZoomEnabled() {
  return ui::GetDeviceFormFactor() != ui::DEVICE_FORM_FACTOR_TABLET ||
         base::FeatureList::IsEnabled(web::kWebPageTextZoomIPad);
}

// static
void FontSizeTabHelper::SetTextZoomForWebState(web::WebState* web_state,
                                               int size) {
  if ([web_state->GetWebViewProxy() setZoomSize:size]) {
    return;
  }

  FontSizeJavaScriptFeature::GetInstance()->AdjustFontSize(web_state, size);
}

void FontSizeTabHelper::ClearUserZoomPrefs(PrefService* pref_service) {
  pref_service->ClearPref(prefs::kIosUserZoomMultipliers);
}

// static
std::set<std::string> FontSizeTabHelper::GetHostsWithUserZoom(
    const PrefService* pref_service) {
  std::set<std::string> hosts;
  for (const auto [content_size_category, zoom_levels] :
       pref_service->GetDict(prefs::kIosUserZoomMultipliers)) {
    if (zoom_levels.is_dict()) {
      CollectZoomHosts(zoom_levels.GetDict(), std::string(), hosts);
    }
  }
  return hosts;
}

void FontSizeTabHelper::SetPageFontSize(int size) {
  if (!CurrentPageSupportsTextZoom()) {
    return;
  }
  tab_helper_has_zoomed_ = true;

  SetTextZoomForWebState(web_state_, size);
}

void FontSizeTabHelper::UserZoom(Zoom zoom) {
  DCHECK(CurrentPageSupportsTextZoom());
  double new_zoom_multiplier = NewMultiplierAfterZoom(zoom).value_or(1);
  StoreCurrentUserZoomMultiplier(new_zoom_multiplier);

  LogZoomEvent(zoom);

  SetPageFontSize(GetFontSize());
}

void FontSizeTabHelper::LogZoomEvent(Zoom zoom) const {
  // Log when the user zooms to see if there are certain websites that are
  // broken when zooming.
  ui_util::IOSContentSizeCategory content_size_category =
      ui_util::GetPreferredContentSizeCategory();
  ukm::UkmRecorder* ukm_recorder = GetApplicationContext()->GetUkmRecorder();
  ukm::SourceId source_id = ukm::GetSourceIdForWebStateDocument(web_state_);
  ukm::builders::IOS_PageZoomChanged(source_id)
      .SetContentSizeCategory(static_cast<int>(content_size_category))
      .SetUserZoomLevel(GetCurrentUserZoomMultiplier() * 100)
      .SetOverallZoomLevel(GetFontSize())
      .Record(ukm_recorder);

  // Log a UserMetricsAction as well so the zoom events appear in breadcrumbs.
  switch (zoom) {
    case ZOOM_OUT:
      base::RecordAction(base::UserMetricsAction("IOS.PageZoom.ZoomOut"));
      break;
    case ZOOM_IN:
      base::RecordAction(base::UserMetricsAction("IOS.PageZoom.ZoomIn"));
      break;
    case ZOOM_RESET:
      base::RecordAction(base::UserMetricsAction("IOS.PageZoom.ZoomReset"));
      break;
  }
}

std::optional<double> FontSizeTabHelper::NewMultiplierAfterZoom(
    Zoom zoom) const {
  static const std::vector<double> kZoomMultipliers = {
      0.5, 2.0 / 3.0, 0.75, 0.8, 0.9, 1.0, 1.1, 1.25, 1.5, 1.75, 2.0, 2.5, 3.0,
  };
  switch (zoom) {
    case ZOOM_RESET:
      return 1;
    case ZOOM_IN: {
      double current_multiplier = GetCurrentUserZoomMultiplier();
      // Find first multiplier greater than current.
      for (double multiplier : kZoomMultipliers) {
        if (multiplier > current_multiplier) {
          return multiplier;
        }
      }
      return std::nullopt;
    }
    case ZOOM_OUT: {
      double current_multiplier = GetCurrentUserZoomMultiplier();
      // Find first multiplier less than current.
      for (double multiplier : std::views::reverse(kZoomMultipliers)) {
        if (multiplier < current_multiplier) {
          return multiplier;
        }
      }
      return std::nullopt;
    }
  }
}

bool FontSizeTabHelper::CanUserZoomIn() const {
  return NewMultiplierAfterZoom(ZOOM_IN).has_value();
}

bool FontSizeTabHelper::CanUserZoomOut() const {
  return NewMultiplierAfterZoom(ZOOM_OUT).has_value();
}

bool FontSizeTabHelper::CanUserResetZoom() const {
  std::optional<double> new_multiplier = NewMultiplierAfterZoom(ZOOM_RESET);
  return new_multiplier.has_value() &&
         new_multiplier.value() != GetCurrentUserZoomMultiplier();
}

bool FontSizeTabHelper::IsTextZoomUIActive() const {
  return text_zoom_ui_active_;
}

void FontSizeTabHelper::SetTextZoomUIActive(bool active) {
  text_zoom_ui_active_ = active;
}

bool FontSizeTabHelper::CurrentPageSupportsTextZoom() const {
  return web_state_->ContentIsHTML();
}

int FontSizeTabHelper::GetFontSize() const {
  // Multiply by 100 as the web property needs a percentage.
  return GetCurrentUserZoomMultiplier() * 100;
}

void FontSizeTabHelper::OnContentSizeCategoryChanged() {
  SetPageFontSize(GetFontSize());
}

void FontSizeTabHelper::WebStateDestroyed(web::WebState* web_state) {
  web_state->RemoveObserver(this);
  FontSizeJavaScriptFeature* feature = FontSizeJavaScriptFeature::GetInstance();
  feature->GetWebFramesManager(web_state)->RemoveObserver(this);
}

void FontSizeTabHelper::PageLoaded(
    web::WebState* web_state,
    web::PageLoadCompletionStatus load_completion_status) {
  DCHECK_EQ(web_state, web_state_);
  NewPageZoom();
}

void FontSizeTabHelper::DidFinishNavigation(web::WebState* web_state,
                                            web::NavigationContext* context) {
  // When navigating to a Google AMP Cached page, the navigation occurs via
  // Javascript, so handle that separately.
  if (IsGoogleCachedAMPPage()) {
    NewPageZoom();
  }
}

void FontSizeTabHelper::WebFrameBecameAvailable(
    web::WebFramesManager* web_frames_manager,
    web::WebFrame* web_frame) {
  // Make sure that any new web frame starts with the correct zoom level.
  int size = GetFontSize();
  // Prevent any zooming errors by only zooming when necessary. This is mostly
  // when size != 100, but if zooming has happened before, then zooming to 100
  // may be necessary to reset a previous page to the correct zoom level.
  if (!tab_helper_has_zoomed_ && size == 100) {
    return;
  }

  // Skip per-frame JavaScript zoom when view-level zoom is handled natively.
  if ([web_state_->GetWebViewProxy() setZoomSize:size]) {
    tab_helper_has_zoomed_ = true;
    return;
  }

  FontSizeJavaScriptFeature::GetInstance()->AdjustFontSize(web_frame, size);
}

void FontSizeTabHelper::NewPageZoom() {
  int size = GetFontSize();
  // Prevent any zooming errors by only zooming when necessary. This is mostly
  // when size != 100, but if zooming has happened before, then zooming to 100
  // may be necessary to reset a previous page to the correct zoom level.
  if (tab_helper_has_zoomed_ || size != 100) {
    SetPageFontSize(size);
  }
}

PrefService* FontSizeTabHelper::GetPrefService() const {
  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state_->GetBrowserState());
  return profile->GetPrefs();
}

std::string FontSizeTabHelper::GetCurrentUserZoomMultiplierKey() const {
  std::string content_size_category_key =
      base::SysNSStringToUTF8(UIContentSizeCategoryLarge);
  return base::StringPrintf("%s.%s", content_size_category_key.c_str(),
                            GetUserZoomMultiplierKeyUrlPart().c_str());
}

std::string FontSizeTabHelper::GetUserZoomMultiplierKeyUrlPart() const {
  if (IsGoogleCachedAMPPage()) {
    return web_state_->GetLastCommittedURL().GetHost().append(kAmpUrlKeySuffix);
  }

  return web_state_->GetLastCommittedURL().GetHost();
}

double FontSizeTabHelper::GetCurrentUserZoomMultiplier() const {
  const base::DictValue& pref =
      GetPrefService()->GetDict(prefs::kIosUserZoomMultipliers);

  return pref.FindDoubleByDottedPath(GetCurrentUserZoomMultiplierKey())
      .value_or(1);
}

void FontSizeTabHelper::StoreCurrentUserZoomMultiplier(double multiplier) {
  ScopedDictPrefUpdate update(GetPrefService(), prefs::kIosUserZoomMultipliers);

  // Don't bother to store all the ones. This helps keep the pref dict clean.
  if (multiplier == 1) {
    update->RemoveByDottedPath(GetCurrentUserZoomMultiplierKey());
  } else {
    update->SetByDottedPath(GetCurrentUserZoomMultiplierKey(), multiplier);
  }
}

bool FontSizeTabHelper::IsGoogleCachedAMPPage() const {
  // All google AMP pages have URL in the form "https://google_domain/amp/..."
  // This method checks that this is strictly the case.
  const GURL& url = web_state_->GetLastCommittedURL();
  if (!url.is_valid() || !url.SchemeIs(url::kHttpsScheme)) {
    return false;
  }
  if (!google_util::IsGoogleDomainUrl(
          url, google_util::DISALLOW_SUBDOMAIN,
          google_util::DISALLOW_NON_STANDARD_PORTS) ||
      url.GetPath().compare(0, 5, "/amp/") != 0) {
    return false;
  }

  return true;
}
