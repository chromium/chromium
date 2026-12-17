// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_PERMISSIONS_MODEL_PERMISSIONS_TAB_HELPER_H_
#define IOS_CHROME_BROWSER_PERMISSIONS_MODEL_PERMISSIONS_TAB_HELPER_H_

#import <Foundation/Foundation.h>

#import <set>

#import "base/memory/raw_ptr.h"
#import "base/observer_list.h"
#import "base/observer_list_types.h"
#import "base/scoped_observation.h"
#import "base/timer/timer.h"
#import "components/content_settings/core/browser/content_settings_observer.h"
#import "components/content_settings/core/browser/content_settings_type_set.h"
#import "components/content_settings/core/browser/host_content_settings_map.h"
#import "components/content_settings/core/common/content_settings_pattern.h"
#import "components/content_settings/core/common/content_settings_types.h"
#import "components/infobars/core/confirm_infobar_delegate.h"
#import "components/infobars/core/infobar.h"
#import "components/infobars/core/infobar_manager.h"
#import "ios/web/public/permissions/permissions.h"
#import "ios/web/public/web_state_observer.h"
#import "ios/web/public/web_state_user_data.h"

class GURL;
class InfobarOverlayRequestInserter;
class OverlayRequestQueue;

namespace base {
class OneShotTimer;
}  // namespace base

// Returns the corresponding ContentSettingsType for `permission`.
ContentSettingsType ContentSettingsTypeForPermission(
    web::Permission permission);

// Returns true if `permission` is explicitly blocked for `url` via a
// non-wildcard per-site content setting (excluding global-default blocks).
// Returns false if `settings_map` is null or `url` is invalid.
bool IsPermissionExplicitlyBlocked(HostContentSettingsMap* settings_map,
                                   const GURL& url,
                                   web::Permission permission);

// Records any permissions in `permissions` (boxed `web::Permission` values)
// that are explicitly blocked for `url` on `web_state`'s
// `PermissionsTabHelper`. No-op if `IsBlockedPermissionsBadgeEnabled()` is
// false, `settings_map` is null, `url` is invalid, or `web_state` has no
// `PermissionsTabHelper`.
void RecordExplicitlyBlockedPermissions(web::WebState& web_state,
                                        HostContentSettingsMap* settings_map,
                                        const GURL& url,
                                        NSArray<NSNumber*>* permissions);

// Tab helper that observes changes to web permissions and creates/replaces the
// respective infobar accordingly.
class PermissionsTabHelper
    : public content_settings::Observer,
      public infobars::InfoBarManager::Observer,
      public web::WebStateObserver,
      public web::WebStateUserData<PermissionsTabHelper> {
 public:
  // Observer interface for changes to denied permissions tracked by this tab
  // helper.
  class Observer : public base::CheckedObserver {
   public:
    // Called when the set of denied permissions for `tab_helper` changes.
    virtual void DeniedPermissionsDidChange(PermissionsTabHelper* tab_helper);

    // Called when `tab_helper` is being destroyed. Observers must remove
    // themselves in response to this callback.
    virtual void PermissionsTabHelperDestroyed(
        PermissionsTabHelper* tab_helper);
  };

  explicit PermissionsTabHelper(web::WebState* web_state);

  PermissionsTabHelper(const PermissionsTabHelper&) = delete;
  PermissionsTabHelper& operator=(const PermissionsTabHelper&) = delete;
  ~PermissionsTabHelper() override;

  // Adds and removes observers.
  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  // Records `permissions` as denied on the current document and ensures a
  // badge-only (`skip_banner = true`) permissions infobar exists when none is
  // currently attached (an existing infobar is kept without replacement).
  // `IsBlockedPermissionsBadgeEnabled()` must be true. Calls that are empty,
  // contain only already-recorded permissions, or arrive while the `WebState`
  // is being destroyed or after `WebStateDestroyed` are no-ops.
  // `Observer::DeniedPermissionsDidChange` is notified only when
  // `denied_permissions()` actually changes.
  void RecordDeniedPermissions(const std::set<web::Permission>& permissions);

  // Returns the permissions currently recorded as denied on this document.
  const std::set<web::Permission>& denied_permissions() const {
    return denied_permissions_;
  }

  // Present a dialog that asks the user whether the web state is allowed to
  // access `permissions` on the device.
  void PresentPermissionsDecisionDialogWithCompletionHandler(
      NSArray<NSNumber*>* permissions,
      web::WebStatePermissionDecisionHandler handler);

  // web::WebStateObserver implementation.
  void DidFinishNavigation(web::WebState* web_state,
                           web::NavigationContext* navigation_context) override;
  void PermissionStateChanged(web::WebState* web_state,
                              web::Permission permission) override;

  void WebStateDestroyed(web::WebState* web_state) override;

  // infobars::InfoBarManager::Observer implementation.
  void OnInfoBarRemoved(infobars::InfoBar* infobar, bool animate) override;
  void OnManagerWillBeDestroyed(infobars::InfoBarManager* manager) override;

  // content_settings::Observer implementation.
  void OnContentSettingChanged(
      const ContentSettingsPattern& primary_pattern,
      const ContentSettingsPattern& secondary_pattern,
      ContentSettingsTypeSet content_type_set) override;

 private:
  friend class web::WebStateUserData<PermissionsTabHelper>;

  // Adds/replaces the infobar and show the banner.
  void ShowInfoBar();

  // Adds or replaces the permissions infobar (suppressing the banner when
  // `skip_banner` is true), observing the `InfoBarManager` and refreshing the
  // accepted state.
  void AddInfoBar(NSArray<NSNumber*>* recently_accessible_permissions,
                  bool skip_banner);

  // Returns true if any permission is accessible, muted, or recorded as denied.
  bool HasAccessibleOrDeniedPermissions() const;

  // Updates `infobar_`'s accepted state, or removes it if no permission is
  // accessible, muted, or denied.
  void UpdateOrRemoveInfoBar();

  // Update the acceptance of the infobar.
  void UpdateIsInfoBarAccepted();

  // Notifies observers that `denied_permissions()` changed, skipping teardown
  // (when `web_state_` is null or `web_state_->IsBeingDestroyed()` is true).
  void NotifyDeniedPermissionsChanged();

  // Starts observing `HostContentSettingsMap` if not already observing.
  void EnsureObservingContentSettings();

  // The WebState that this object is attached to.
  raw_ptr<web::WebState> web_state_ = nullptr;

  // The currently displayed infobar.
  raw_ptr<infobars::InfoBar, DanglingUntriaged> infobar_ = nullptr;

  // Permissions that have changed its state from NotAccessible to Allowed
  // within a given timeout period.
  NSMutableArray<NSNumber*>* recently_accessible_permissions_ =
      [NSMutableArray array];

  // Timer used to for recently_accessible_permissions_.
  base::OneShotTimer timer_;

  // A mapping of current permissions to their states used to detect changes.
  NSMutableDictionary<NSNumber*, NSNumber*>* permissions_to_state_;

  // Permissions denied on the current document (via explicit per-site block or
  // "Never allow") that should surface a blocked-permission badge.
  std::set<web::Permission> denied_permissions_;

  // Observers notified when `denied_permissions_` changes or on destruction.
  base::ObserverList<Observer, /*check_empty=*/true> observers_;

  // Scoped observer that facilitates observing the infobar manager.
  base::ScopedObservation<infobars::InfoBarManager,
                          infobars::InfoBarManager::Observer>
      infobar_manager_scoped_observation_{this};

  // Scoped observer that facilitates observing `HostContentSettingsMap`.
  base::ScopedObservation<HostContentSettingsMap, content_settings::Observer>
      content_settings_scoped_observation_{this};

  // Banner queue for the TabHelper's WebState;
  raw_ptr<OverlayRequestQueue, DanglingUntriaged> banner_queue_ = nullptr;

  // Request inserter for the TabHelper's WebState;
  raw_ptr<InfobarOverlayRequestInserter, DanglingUntriaged> inserter_ = nullptr;
};

#endif  // IOS_CHROME_BROWSER_PERMISSIONS_MODEL_PERMISSIONS_TAB_HELPER_H_
