// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_DATA_PROTECTION_DATA_PROTECTION_NAVIGATION_CONTROLLER_H_
#define CHROME_BROWSER_ENTERPRISE_DATA_PROTECTION_DATA_PROTECTION_NAVIGATION_CONTROLLER_H_

#include <memory>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/enterprise/data_protection/data_protection_navigation_observer.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/enterprise/data_protection/utils.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class GURL;

namespace content {
class WebContents;
}

namespace tabs {
class TabInterface;
}

namespace enterprise_data_protection {

// Returns true if screen share is blocked for `web_contents` by enterprise
// screenshot protection.
bool IsScreenShareBlocked(content::WebContents* web_contents);

// Observes navigations in order to correctly set that tab's Data Protection
// settings based on the SafeBrowsing verdict for said navigation.
// This class is unconditionally created and sets the set for data protection.
// This is used by the view controller to either show watermark or set the
// status of screenshot for the browser.
class DataProtectionNavigationController
    : public content::WebContentsObserver,
      public DataProtectionNavigationDelegate {
 public:
  DECLARE_USER_DATA(DataProtectionNavigationController);

  static DataProtectionNavigationController* From(tabs::TabInterface* tab);

  // Returns the DataProtectionNavigationController associated with
  // `web_contents`, or nullptr if `web_contents` is null or does not have an
  // associated tab.
  static DataProtectionNavigationController* FromWebContents(
      content::WebContents* web_contents);

  explicit DataProtectionNavigationController(
      tabs::TabInterface* tab_interface);
  ~DataProtectionNavigationController() override;
  DataProtectionNavigationController(
      const DataProtectionNavigationController&) = delete;
  DataProtectionNavigationController& operator=(
      const DataProtectionNavigationController&) = delete;

  // content::WebContentsObserver
  void DidStartNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DocumentOnLoadCompletedInPrimaryMainFrame() override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;

  // DataProtectionNavigationDelegate
  void Cleanup(int64_t navigation_id) override;

#if BUILDFLAG(ENTERPRISE_WATERMARK)
  std::string watermark_text() const { return watermark_text_; }

  // callback registration methods
  using WatermarkStringUpdatedCallback =
      base::RepeatingCallback<void(const std::string&)>;
  base::CallbackListSubscription RegisterWatermarkStringUpdatedCallback(
      WatermarkStringUpdatedCallback callback);
#endif  // BUILDFLAG(ENTERPRISE_WATERMARK)

#if BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
  bool screenshot_allowed() const { return screenshot_allowed_; }

  using ScreenshotAllowedUpdatedCallback = base::RepeatingCallback<void(bool)>;
  base::CallbackListSubscription RegisterScreenshotAllowedUpdatedCallback(
      ScreenshotAllowedUpdatedCallback callback);

  // Overrides the cached screenshot allowance as if a navigation verdict with
  // `allow_screenshots == allowed` had been applied.
  void SetScreenshotAllowedForTesting(bool allowed);

#if BUILDFLAG(IS_ANDROID)
  // Avoid storing the CallbackListSubscription in the java screenshot
  // protection controller.
  base::CallbackListSubscription current_callback_subscription_;
#endif  // BUILDFLAG(IS_ANDROID)
#endif  // BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)

  // Callback is invoked by ApplyDataProtectionSettingsOrDelayIfEmpty.
  void SetCallbackForTesting(base::OnceClosure closure);

 private:
  // Applies data protection settings if there are any to apply, otherwise
  // delay clearing the data protection settings until the page loads.
  //
  // This is called from a finish navigation event to handle the case where
  // the browser view is switching from a tab with data protections enabled to
  // one without. The observer passes `is_same_document` to this callback
  // because, since there is no document onload event for that case, the
  // original document is preserved, and the watermark is therefore cleared when
  // the navigation finishes. See `DocumentOnLoadCompletedInPrimaryMainFrame()`.
  void ApplyDataProtectionSettingsOrDelayIfEmpty(
      base::WeakPtr<content::WebContents> expected_web_contents,
      bool is_same_document,
      const enterprise_data_protection::UrlSettings& settings);

  // Applies data protection settings based on the verdict received by
  // safe-browsing's realtime to `watermark_view_`.
  void ApplyDataProtectionSettings(
      base::WeakPtr<content::WebContents> expected_web_contents,
      const enterprise_data_protection::UrlSettings& settings);

  // TabInterface subscriber. Called when the associated tab is going to be
  // discarded.
  void WillDiscardContents(tabs::TabInterface* tab,
                           content::WebContents* old_contents,
                           content::WebContents* new_contents);

  // TabInterface subscriber. Called when the associated tab becomes active.
  void OnTabDidActivate(tabs::TabInterface* tab);

  // Shows the network request monitoring toast once per browser session on the
  // first page that can trigger the OnNetworkRequestEnterpriseConnector policy.
  void MaybeShowNetworkRequestToastForNavigation(const GURL& url);

  raw_ptr<tabs::TabInterface> tab_interface_;
  ui::ScopedUnownedUserData<DataProtectionNavigationController>
      scoped_unowned_user_data_;

  // Holds subscriptions for TabInterface callbacks.
  std::vector<base::CallbackListSubscription> tab_subscriptions_;

  base::OnceClosure
      on_delay_apply_data_protection_settings_if_empty_called_for_testing_;

#if BUILDFLAG(ENTERPRISE_WATERMARK)
  // Clear data protections once the page loads.
  // TODO(b/330960313): These bools can be removed once FCP is used as the
  // signal to set the data protections for the current tab.
  bool clear_watermark_text_on_page_load_ = false;
  std::string watermark_text_;
#endif  // BUILDFLAG(ENTERPRISE_WATERMARK)

#if BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
  bool clear_screenshot_protection_on_page_load_ = false;
  bool screenshot_allowed_ = true;
#endif

  // Registered lazily when a navigation that can trigger the
  // OnNetworkRequestEnterpriseConnector policy commits while the tab is
  // inactive, so the toast is shown once the tab becomes active.
  base::CallbackListSubscription network_request_toast_activation_subscription_;

  // Maps navigation IDs to navigation observers. We take ownership of said
  // navigation observers here because, with added support for
  // same-document navigations, some verdicts arrive after the navigation
  // finishes, and we need the navigation observer to persist after this
  // happens.
  DataProtectionNavigationObserver::NavigationObservers navigation_observers_;

#if BUILDFLAG(ENTERPRISE_WATERMARK)
  base::RepeatingCallbackList<void(const std::string&)>
      watermark_string_updated_callbacks_;
#endif  // BUILDFLAG(ENTERPRISE_WATERMARK)

#if BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
  base::RepeatingCallbackList<void(bool)> screenshot_allowed_updated_callbacks_;
#endif

  mutable base::WeakPtrFactory<DataProtectionNavigationController>
      weak_ptr_factory_{this};
};

}  // namespace enterprise_data_protection

#endif  // CHROME_BROWSER_ENTERPRISE_DATA_PROTECTION_DATA_PROTECTION_NAVIGATION_CONTROLLER_H_
