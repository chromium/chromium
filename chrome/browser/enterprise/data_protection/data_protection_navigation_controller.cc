// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/data_protection/data_protection_navigation_controller.h"

#include <algorithm>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/connectors/connectors_service.h"
#include "chrome/browser/enterprise/connectors/referrer_cache_utils.h"
#include "chrome/browser/enterprise/data_protection/data_protection_navigation_observer.h"
#include "chrome/browser/enterprise/data_protection/network_request_toast.h"
#include "chrome/browser/enterprise/watermark/settings.h"
#include "chrome/browser/enterprise/watermark/watermark_features.h"
#include "chrome/browser/profiles/profile.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/enterprise/connectors/core/reporting_constants.h"
#include "components/enterprise/data_protection/utils.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "extensions/buildflags/buildflags.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "url/gurl.h"

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) && \
    BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/enterprise/connectors/reporting/extension_actor_tracker.h"
#endif

#if BUILDFLAG(ENTERPRISE_WATERMARK)
#include "components/enterprise/watermarking/content/watermark_text_container.h"
#include "components/enterprise/watermarking/watermark.h"
#endif  // BUILDFLAG(ENTERPRISE_WATERMARK)

#if BUILDFLAG(IS_ANDROID)
#include "chrome/common/url_constants.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace enterprise_data_protection {

DEFINE_USER_DATA(DataProtectionNavigationController);

// static
DataProtectionNavigationController* DataProtectionNavigationController::From(
    tabs::TabInterface* tab) {
  return tab ? Get(tab->GetUnownedUserDataHost()) : nullptr;
}

// static
DataProtectionNavigationController*
DataProtectionNavigationController::FromWebContents(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return nullptr;
  }
  return From(tabs::TabInterface::MaybeGetFromContents(web_contents));
}

bool IsScreenShareBlocked(content::WebContents* web_contents) {
#if BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
  if (auto* controller =
          DataProtectionNavigationController::FromWebContents(web_contents)) {
    return !controller->screenshot_allowed();
  }
#endif  // BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
  return false;
}

DataProtectionNavigationController::DataProtectionNavigationController(
    tabs::TabInterface* tab_interface)
    : tab_interface_(tab_interface),
      scoped_unowned_user_data_(tab_interface->GetUnownedUserDataHost(),
                                *this) {
  Observe(tab_interface->GetContents());
  tab_subscriptions_.push_back(
      tab_interface_->RegisterWillDiscardContents(base::BindRepeating(
          &DataProtectionNavigationController::WillDiscardContents,
          weak_ptr_factory_.GetWeakPtr())));

  // Fetch the protection settings for the current page.
  enterprise_data_protection::DataProtectionNavigationObserver::
      ApplyDataProtectionSettings(
          Profile::FromBrowserContext(
              tab_interface_->GetContents()->GetBrowserContext()),
          tab_interface_->GetContents(),
          base::BindOnce(
              &DataProtectionNavigationController::ApplyDataProtectionSettings,
              weak_ptr_factory_.GetWeakPtr(),
              tab_interface_->GetContents()->GetWeakPtr()));

  // If there happens to be a navigation in process then that will be missed,
  // since DidStartNavigation does not trigger.
}

DataProtectionNavigationController::~DataProtectionNavigationController() =
    default;

#if BUILDFLAG(ENTERPRISE_WATERMARK)
base::CallbackListSubscription
DataProtectionNavigationController::RegisterWatermarkStringUpdatedCallback(
    WatermarkStringUpdatedCallback callback) {
  return watermark_string_updated_callbacks_.Add(std::move(callback));
}
#endif  // BUILDFLAG(ENTERPRISE_WATERMARK)

#if BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
base::CallbackListSubscription
DataProtectionNavigationController::RegisterScreenshotAllowedUpdatedCallback(
    ScreenshotAllowedUpdatedCallback callback) {
  return screenshot_allowed_updated_callbacks_.Add(std::move(callback));
}

void DataProtectionNavigationController::SetScreenshotAllowedForTesting(
    bool allowed) {
  screenshot_allowed_ = allowed;
  screenshot_allowed_updated_callbacks_.Notify(screenshot_allowed_);
}
#endif  // BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)

void DataProtectionNavigationController::ApplyDataProtectionSettings(
    base::WeakPtr<content::WebContents> expected_web_contents,
    const enterprise_data_protection::UrlSettings& settings) {
  // If the tab was discarded, do nothing.
  if (!expected_web_contents || web_contents() != expected_web_contents.get()) {
    return;
  }

#if BUILDFLAG(ENTERPRISE_WATERMARK)
  watermark_text_ = settings.watermark_text;
  watermark_string_updated_callbacks_.Notify(watermark_text_);
#endif  // BUILDFLAG(ENTERPRISE_WATERMARK)

#if BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
  screenshot_allowed_ = settings.allow_screenshots;
  screenshot_allowed_updated_callbacks_.Notify(screenshot_allowed_);
#endif  // BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
}

void DataProtectionNavigationController::
    DocumentOnLoadCompletedInPrimaryMainFrame() {
  // It is possible for `clear_watermark_text_on_page_load_` to be set to false
  // even when the watermark should be cleared.  However, in this case there
  // is a queued call to `ApplyDataProtectionSettings()` which will correctly
  // reset the watermark.  The scenario is as followed:
  //
  // 1/ User is viewing a page in Tab A that is watermarked.
  // 2/ User loads a page that should not be watermarked into Tab A.
  // 3/ `DelayApplyDataProtectionSettingsIfEmpty()` is called at navigation
  //     finish time which sets clear_watermark_text_on_page_load_=true.
  //    `DocumentOnLoadCompletedInPrimaryMainFrame()` will be called later.
  // 4/ User switches to Tab B, which may or may not be watermarked.
  //    This calls `ApplyDataProtectionSettings()` setting the watermark
  //    appropriate to Tab B and sets clear_watermark_text_on_page_load_=false.
  // 5/ User switches back to Tab A (which shows a page that should not be
  //    watermarked, as described in step 2 above). This also calls
  //    `ApplyDataProtectionSettings()` setting the watermark
  //    appropriate to Tab A (i.e. clears the watermark) and sets
  //    clear_watermark_text_on_page_load_=false.
  // 6/ `DocumentOnLoadCompletedInPrimaryMainFrame()` is eventually called
  //    which does nothing because clear_watermark_text_on_page_load_==false.
  //    However, the watermark is already cleared in step #5.
  //
  // Note that steps #5 and #6 are racy but the final outcome is correct
  // regardless of the order in which they execute.

#if BUILDFLAG(ENTERPRISE_WATERMARK)
  if (clear_watermark_text_on_page_load_) {
    watermark_text_ = std::string();
    clear_watermark_text_on_page_load_ = false;
    watermark_string_updated_callbacks_.Notify(watermark_text_);
  }
#endif  // BUILDFLAG(ENTERPRISE_WATERMARK)

#if BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
  if (clear_screenshot_protection_on_page_load_) {
    screenshot_allowed_ = true;
    clear_screenshot_protection_on_page_load_ = false;
    screenshot_allowed_updated_callbacks_.Notify(screenshot_allowed_);
  }
#endif
}

void DataProtectionNavigationController::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  // The referrer chain should stay the same in the cache for as long as the
  // main document doesn't change.
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      !navigation_handle->HasCommitted() ||
      navigation_handle->IsSameDocument()) {
    return;
  }

  // Only cache referrer chain data if a policy that uses it has been enabled.
  if (enterprise_connectors::IsReferrerChainNeededForEnterprise(
          navigation_handle->GetWebContents()->GetBrowserContext())) {
    enterprise_connectors::SetReferrerChain(
        navigation_handle->GetURL(), *navigation_handle->GetWebContents());
  }

  network_request_toast_activation_subscription_ = {};
  if (!navigation_handle->IsErrorPage()) {
    MaybeShowNetworkRequestToastForNavigation(navigation_handle->GetURL());
  }
}

void DataProtectionNavigationController::
    ApplyDataProtectionSettingsOrDelayIfEmpty(
        base::WeakPtr<content::WebContents> expected_web_contents,
        bool is_same_document,
        const enterprise_data_protection::UrlSettings& settings) {
  // If discarded, do nothing.
  if (!expected_web_contents || expected_web_contents.get() != web_contents()) {
    return;
  }

#if BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
  clear_screenshot_protection_on_page_load_ =
      settings.allow_screenshots && !is_same_document;

  if (!clear_screenshot_protection_on_page_load_) {
    screenshot_allowed_ = settings.allow_screenshots;
    screenshot_allowed_updated_callbacks_.Notify(screenshot_allowed_);
  }
#endif  // BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)

#if BUILDFLAG(ENTERPRISE_WATERMARK)
  // Attach the watermark as web contents user data, even when it is empty, so
  // that other browser process code can draw watermarks outside of the context
  // of a navigation (ex. when printing). An empty watermark clears any
  // previously attached one.
  auto* watermark_text_container =
      enterprise_watermark::WatermarkTextContainer::GetOrCreateForWebContents(
          expected_web_contents.get());
  if (settings.watermark_text.empty() &&
      base::FeatureList::IsEnabled(
          enterprise_watermark::kEnableSkipEmptyWatermark)) {
    watermark_text_container->SetWatermarkText(nullptr, 0, 0);
  } else {
    Profile* profile =
        Profile::FromBrowserContext(expected_web_contents->GetBrowserContext());
    enterprise_watermark::WatermarkBlock block =
        enterprise_watermark::DrawWatermarkToPaintRecord(
            settings.watermark_text,
            enterprise_watermark::GetFillColor(profile->GetPrefs()),
            enterprise_watermark::GetOutlineColor(profile->GetPrefs()),
            enterprise_watermark::GetFontSize(profile->GetPrefs()));
    watermark_text_container->SetWatermarkText(
        block.record.ToSkPicture(SkRect::MakeWH(block.width, block.height)),
        block.width, block.height);
  }

  // For same document navigations, watermark clearing has to happen here,
  // because there is no document onload event that is invoked.
  clear_watermark_text_on_page_load_ =
      settings.watermark_text.empty() && !is_same_document;

  if (!clear_watermark_text_on_page_load_) {
    watermark_text_ = settings.watermark_text;
    watermark_string_updated_callbacks_.Notify(watermark_text_);
  }
#endif  // BUILDFLAG(ENTERPRISE_WATERMARK)

  if (!on_delay_apply_data_protection_settings_if_empty_called_for_testing_
           .is_null()) {
    std::move(
        on_delay_apply_data_protection_settings_if_empty_called_for_testing_)
        .Run();
  }
}

void DataProtectionNavigationController::DidStartNavigation(
    content::NavigationHandle* navigation_handle) {
#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) && \
    BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  // Update the extension actor before the lookup below reads it.
  if (base::FeatureList::IsEnabled(
          enterprise_connectors::kEnterpriseExtensionActorAttribution)) {
    if (auto* tracker =
            enterprise_connectors::ExtensionActorTracker::FromWebContents(
                web_contents())) {
      tracker->DidStartNavigation(navigation_handle);
    }
  }
#endif

  auto navigation_observer = enterprise_data_protection::
      DataProtectionNavigationObserver::CreateForNavigationIfNeeded(
          this, tab_interface_->GetProfile(), navigation_handle,
          base::BindOnce(&DataProtectionNavigationController::
                             ApplyDataProtectionSettingsOrDelayIfEmpty,
                         weak_ptr_factory_.GetWeakPtr(),
                         web_contents()->GetWeakPtr(),
                         navigation_handle->IsSameDocument()));

  if (navigation_observer) {
    navigation_observers_.emplace(navigation_handle->GetNavigationId(),
                                  std::move(navigation_observer));
  }
}

void DataProtectionNavigationController::Cleanup(int64_t navigation_id) {
  // Not all navigation IDs passed to this cleanup will have been added to the
  // map, DataProtectionNavigationObserver tracks all navigations that happen
  // during its lifetime.
  navigation_observers_.erase(navigation_id);
}

void DataProtectionNavigationController::WillDiscardContents(
    tabs::TabInterface* tab,
    content::WebContents* old_contents,
    content::WebContents* new_contents) {
  network_request_toast_activation_subscription_ = {};
  WebContentsObserver::Observe(new_contents);
}

void DataProtectionNavigationController::OnTabDidActivate(
    tabs::TabInterface* tab) {
  network_request_toast_activation_subscription_ = {};

  if (web_contents() && web_contents()->GetPrimaryMainFrame() &&
      !web_contents()->GetPrimaryMainFrame()->IsErrorDocument()) {
    MaybeShowNetworkRequestToastForNavigation(
        web_contents()->GetLastCommittedURL());
  }
}

void DataProtectionNavigationController::
    MaybeShowNetworkRequestToastForNavigation(const GURL& url) {
  if (!base::FeatureList::IsEnabled(
          enterprise_connectors::kEnableAuditOnlyNetworkRequestConnector)) {
    return;
  }

#if BUILDFLAG(IS_ANDROID)
  if (url.SchemeIs(chrome::kChromeNativeScheme)) {
    return;
  }
#endif  // BUILDFLAG(IS_ANDROID)

  Profile* profile = tab_interface_->GetProfile();
  if (!profile || HasShownNetworkRequestToast(profile)) {
    return;
  }

  auto* connectors_service =
      enterprise_connectors::ConnectorsServiceFactory::GetForBrowserContext(
          profile);
  if (!connectors_service ||
      !connectors_service->CanTabTriggerNetworkRequestAnalysis(url)) {
    return;
  }

  if (!tab_interface_->IsActivated()) {
    network_request_toast_activation_subscription_ =
        tab_interface_->RegisterDidActivate(base::BindRepeating(
            &DataProtectionNavigationController::OnTabDidActivate,
            weak_ptr_factory_.GetWeakPtr()));
    return;
  }

  MaybeShowNetworkRequestToast(tab_interface_);
}

void DataProtectionNavigationController::SetCallbackForTesting(
    base::OnceClosure closure) {
  on_delay_apply_data_protection_settings_if_empty_called_for_testing_ =
      std::move(closure);
}

}  // namespace enterprise_data_protection
