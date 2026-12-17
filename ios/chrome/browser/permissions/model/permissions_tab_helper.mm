// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/permissions/model/permissions_tab_helper.h"

#import "base/check.h"
#import "base/not_fatal_until.h"
#import "base/task/sequenced_task_runner.h"
#import "base/timer/timer.h"
#import "components/content_settings/core/common/content_settings.h"
#import "ios/chrome/browser/content_settings/model/host_content_settings_map_factory.h"
#import "ios/chrome/browser/infobars/model/infobar_ios.h"
#import "ios/chrome/browser/infobars/model/infobar_manager_impl.h"
#import "ios/chrome/browser/infobars/model/overlays/infobar_overlay_request_inserter.h"
#import "ios/chrome/browser/infobars/model/overlays/infobar_overlay_util.h"
#import "ios/chrome/browser/overlays/model/public/infobar_banner/infobar_banner_placeholder_request_config.h"
#import "ios/chrome/browser/overlays/model/public/overlay_callback_manager.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_queue.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_queue_util.h"
#import "ios/chrome/browser/overlays/model/public/overlay_response.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/permissions_dialog_overlay.h"
#import "ios/chrome/browser/permissions/model/permissions_infobar_delegate.h"
#import "ios/chrome/browser/permissions/model/permissions_metrics.h"
#import "ios/chrome/browser/permissions/model/permissions_origin_util.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/web/public/navigation/navigation_context.h"

namespace {

// Returns true if `setting` and `setting_info` represent an explicit,
// non-wildcard per-site block.
bool IsExplicitBlock(ContentSetting setting,
                     const content_settings::SettingInfo& setting_info) {
  return setting == CONTENT_SETTING_BLOCK &&
         !setting_info.primary_pattern.MatchesAllHosts();
}

}  // namespace

ContentSettingsType ContentSettingsTypeForPermission(
    web::Permission permission) {
  switch (permission) {
    case web::PermissionCamera:
      return ContentSettingsType::MEDIASTREAM_CAMERA;
    case web::PermissionMicrophone:
      return ContentSettingsType::MEDIASTREAM_MIC;
  }
}

bool IsPermissionExplicitlyBlocked(HostContentSettingsMap* settings_map,
                                   const GURL& url,
                                   web::Permission permission) {
  if (!settings_map || !url.is_valid()) {
    return false;
  }
  content_settings::SettingInfo setting_info;
  ContentSetting setting = settings_map->GetContentSetting(
      url, url, ContentSettingsTypeForPermission(permission), &setting_info);
  return IsExplicitBlock(setting, setting_info);
}

void RecordExplicitlyBlockedPermissions(web::WebState& web_state,
                                        HostContentSettingsMap* settings_map,
                                        const GURL& url,
                                        NSArray<NSNumber*>* permissions) {
  if (!IsBlockedPermissionsBadgeEnabled() || !settings_map || !url.is_valid()) {
    return;
  }
  PermissionsTabHelper* tab_helper =
      PermissionsTabHelper::FromWebState(&web_state);
  if (!tab_helper) {
    return;
  }
  std::set<web::Permission> blocked_permissions;
  for (NSNumber* permission_number in permissions) {
    auto permission =
        static_cast<web::Permission>(permission_number.unsignedIntegerValue);
    if (IsPermissionExplicitlyBlocked(settings_map, url, permission)) {
      blocked_permissions.insert(permission);
    }
  }
  tab_helper->RecordDeniedPermissions(blocked_permissions);
}

namespace {

constexpr base::TimeDelta kTimeout = base::Milliseconds(250);

// Returns the `HostContentSettingsMap` for `web_state`, or nullptr if
// unavailable.
scoped_refptr<HostContentSettingsMap> GetHostContentSettingsMap(
    web::WebState& web_state) {
  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state.GetBrowserState());
  return profile ? ios::HostContentSettingsMapFactory::GetForProfile(profile)
                 : nullptr;
}

// Commits the user's sticky permission decision to HostContentSettingsMap.
void CommitPermissionDecisionToHostContentSettingsMap(
    HostContentSettingsMap* settings_map,
    const GURL& url,
    NSArray<NSNumber*>* permissions,
    PermissionDialogDecision decision) {
  if (!settings_map || !url.is_valid()) {
    return;
  }

  ContentSetting content_setting = CONTENT_SETTING_DEFAULT;
  switch (decision) {
    case PermissionDialogDecision::kAlwaysAllow:
      content_setting = CONTENT_SETTING_ALLOW;
      break;
    case PermissionDialogDecision::kDontAllow:
      content_setting = CONTENT_SETTING_BLOCK;
      break;
    case PermissionDialogDecision::kAllowThisTime:
    case PermissionDialogDecision::kDismissed:
      // Temporary decision only.
      return;
  }

  for (NSNumber* permission_number in permissions) {
    web::Permission permission =
        static_cast<web::Permission>(permission_number.unsignedIntegerValue);
    ContentSettingsType type = ContentSettingsTypeForPermission(permission);
    settings_map->SetContentSettingDefaultScope(url, url, type,
                                                content_setting);
  }
}

// Completion callback for permissions alert overlay.
void HandlePermissionDialogResponse(
    base::WeakPtr<web::WebState> weak_web_state,
    const GURL& requesting_url,
    NSArray<NSNumber*>* permissions,
    web::WebStatePermissionDecisionHandler handler,
    OverlayResponse* response) {
  PermissionsDialogResponse* dialog_response =
      response ? response->GetInfo<PermissionsDialogResponse>() : nullptr;
  web::PermissionDecision decision = web::PermissionDecisionDeny;
  PermissionPromptAction prompt_action = PermissionPromptAction::kIgnored;
  if (dialog_response) {
    switch (dialog_response->decision()) {
      case PermissionDialogDecision::kAlwaysAllow:
        prompt_action = PermissionPromptAction::kGranted;
        break;
      case PermissionDialogDecision::kAllowThisTime:
        prompt_action = PermissionPromptAction::kGrantedOnce;
        break;
      case PermissionDialogDecision::kDontAllow:
        prompt_action = PermissionPromptAction::kDenied;
        break;
      case PermissionDialogDecision::kDismissed:
        prompt_action = PermissionPromptAction::kDismissed;
        break;
    }
    if (IsDomainLevelSitePermissionsEnabled() && weak_web_state) {
      scoped_refptr<HostContentSettingsMap> settings_map =
          GetHostContentSettingsMap(*weak_web_state);
      CommitPermissionDecisionToHostContentSettingsMap(
          settings_map.get(), requesting_url, permissions,
          dialog_response->decision());
      if (IsBlockedPermissionsBadgeEnabled() &&
          dialog_response->decision() == PermissionDialogDecision::kDontAllow &&
          requesting_url.is_valid() &&
          IsSameOriginOrSameURL(weak_web_state->GetLastCommittedURL(),
                                requesting_url)) {
        RecordExplicitlyBlockedPermissions(*weak_web_state, settings_map.get(),
                                           requesting_url, permissions);
      }
    }
    decision = dialog_response->capture_allow() ? web::PermissionDecisionGrant
                                                : web::PermissionDecisionDeny;
  }
  RecordPermissionPromptAction(permissions, prompt_action);

  // Post the decision handler asynchronously to prevent synchronous re-entrancy
  // and stack overflow if WebKit immediately initiates another permission
  // request upon decision completion (e.g., when permissions are repeatedly
  // requested in a recursion loop).
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(
                     [](web::WebStatePermissionDecisionHandler callback,
                        web::PermissionDecision permission_decision) {
                       callback(permission_decision);
                     },
                     handler, decision));
}

}  // namespace

void PermissionsTabHelper::Observer::DeniedPermissionsDidChange(
    PermissionsTabHelper* tab_helper) {}

void PermissionsTabHelper::Observer::PermissionsTabHelperDestroyed(
    PermissionsTabHelper* tab_helper) {}

PermissionsTabHelper::PermissionsTabHelper(web::WebState* web_state)
    : web_state_(web_state) {
  DCHECK(web_state);
  permissions_to_state_ = [web_state->GetStatesForAllPermissions() mutableCopy];
  banner_queue_ = OverlayRequestQueue::FromWebState(
      web_state, OverlayModality::kInfobarBanner);
  inserter_ = InfobarOverlayRequestInserter::FromWebState(web_state);
  web_state_->AddObserver(this);
}

PermissionsTabHelper::~PermissionsTabHelper() {
  for (Observer& observer : observers_) {
    observer.PermissionsTabHelperDestroyed(this);
  }
}

void PermissionsTabHelper::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void PermissionsTabHelper::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void PermissionsTabHelper::RecordDeniedPermissions(
    const std::set<web::Permission>& permissions) {
  CHECK(IsBlockedPermissionsBadgeEnabled(), base::NotFatalUntil::M165);
  if (!IsBlockedPermissionsBadgeEnabled() || !web_state_ ||
      web_state_->IsBeingDestroyed() || permissions.empty()) {
    return;
  }
  EnsureObservingContentSettings();
  bool changed = false;
  for (web::Permission permission : permissions) {
    // Do not filter on `GetStateForPermission`: revoking an active or muted
    // permission via `WKWebView` completes asynchronously, so the state has not
    // necessarily transitioned to `PermissionStateNotAccessible` yet.
    changed |= denied_permissions_.insert(permission).second;
  }
  if (!changed) {
    return;
  }
  if (!infobar_) {
    AddInfoBar(@[], /*skip_banner=*/true);
  }
  NotifyDeniedPermissionsChanged();
}

void PermissionsTabHelper::
    PresentPermissionsDecisionDialogWithCompletionHandler(
        NSArray<NSNumber*>* permissions,
        web::WebStatePermissionDecisionHandler handler) {
  EnsureObservingContentSettings();
  RecordPermissionPromptShown(permissions);
  GURL requesting_url = web_state_->GetLastCommittedURL();
  std::unique_ptr<OverlayRequest> request =
      OverlayRequest::CreateWithConfig<PermissionsDialogRequest>(requesting_url,
                                                                 permissions);
  request->GetCallbackManager()->AddCompletionCallback(
      base::BindOnce(&HandlePermissionDialogResponse, web_state_->GetWeakPtr(),
                     requesting_url, permissions, handler));
  OverlayRequestQueue::FromWebState(web_state_,
                                    OverlayModality::kWebContentArea)
      ->AddRequest(std::move(request));
}

void PermissionsTabHelper::DidFinishNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  CHECK_EQ(web_state_, web_state);
  if (!navigation_context->HasCommitted() ||
      navigation_context->IsSameDocument() || denied_permissions_.empty()) {
    return;
  }
  denied_permissions_.clear();
  UpdateOrRemoveInfoBar();
  NotifyDeniedPermissionsChanged();
}

void PermissionsTabHelper::PermissionStateChanged(web::WebState* web_state,
                                                  web::Permission permission) {
  DCHECK_EQ(web_state_, web_state);
  web::PermissionState new_state =
      web_state_->GetStateForPermission(permission);
  // Removes infobar if no permission is accessible or denied.
  if (new_state == web::PermissionStateNotAccessible) {
    permissions_to_state_[@(permission)] = @(new_state);
    UpdateOrRemoveInfoBar();
    return;
  }
  EnsureObservingContentSettings();
  // Adds/replaces infobar if previous state was "NotAccessible".
  if (permissions_to_state_[@(permission)].unsignedIntegerValue ==
      web::PermissionStateNotAccessible) {
    // Delays infobar creation in case that multiple permissions are enabled
    // simultaneously to show one infobar with a message that says so, instead
    // of showing multiple infobar banners back to back.
    if (!timer_.IsRunning()) {
      recently_accessible_permissions_ = [NSMutableArray array];
      timer_.Start(FROM_HERE, kTimeout, this,
                   &PermissionsTabHelper::ShowInfoBar);
    }
    [recently_accessible_permissions_ addObject:@(permission)];
  }
  permissions_to_state_[@(permission)] = @(new_state);
  const bool removed_denied = denied_permissions_.erase(permission) > 0;
  if (infobar_ != nullptr) {
    UpdateIsInfoBarAccepted();
  }
  if (removed_denied) {
    NotifyDeniedPermissionsChanged();
  }
}

void PermissionsTabHelper::WebStateDestroyed(web::WebState* web_state) {
  DCHECK_EQ(web_state_, web_state);
  DCHECK(banner_queue_);
  content_settings_scoped_observation_.Reset();
  web_state_->RemoveObserver(this);

  web_state_ = nullptr;
  banner_queue_ = nullptr;
  inserter_ = nullptr;
}

void PermissionsTabHelper::OnInfoBarRemoved(infobars::InfoBar* infobar,
                                            bool animate) {
  if (infobar == infobar_) {
    infobar_manager_scoped_observation_.Reset();
    infobar_ = nullptr;
    if (!denied_permissions_.empty()) {
      denied_permissions_.clear();
      NotifyDeniedPermissionsChanged();
    }
  }
}

void PermissionsTabHelper::OnManagerWillBeDestroyed(
    infobars::InfoBarManager* manager) {
  DCHECK(infobar_manager_scoped_observation_.IsObservingSource(manager));
  infobar_manager_scoped_observation_.Reset();
  infobar_ = nullptr;
}

void PermissionsTabHelper::OnContentSettingChanged(
    const ContentSettingsPattern& primary_pattern,
    const ContentSettingsPattern& secondary_pattern,
    ContentSettingsTypeSet content_type_set) {
  if (!web_state_) {
    return;
  }
  const GURL& url = web_state_->GetLastCommittedURL();
  if (!url.is_valid() || !primary_pattern.Matches(url)) {
    return;
  }
  scoped_refptr<HostContentSettingsMap> settings_map =
      content_settings_scoped_observation_.GetSource();
  if (!settings_map) {
    return;
  }

  static constexpr web::Permission kPermissions[] = {
      web::PermissionCamera,
      web::PermissionMicrophone,
  };
  bool denied_changed = false;
  for (web::Permission permission : kPermissions) {
    ContentSettingsType type = ContentSettingsTypeForPermission(permission);
    if (!content_type_set.Contains(type)) {
      continue;
    }
    content_settings::SettingInfo setting_info;
    ContentSetting setting =
        settings_map->GetContentSetting(url, url, type, &setting_info);
    if (setting != CONTENT_SETTING_ALLOW) {
      // Setting `PermissionStateNotAccessible` maps to
      // `WKMediaCaptureStateNone` on `WKWebView`, which calls
      // `WebPageProxy::stopMediaCapture` and
      // `UserMediaPermissionRequestManagerProxy::resetAccess` to revoke any
      // active or cached permission grant in WebKit.
      web_state_->SetStateForPermission(web::PermissionStateNotAccessible,
                                        permission);
    }
    if (!IsExplicitBlock(setting, setting_info)) {
      denied_changed |= denied_permissions_.erase(permission) > 0;
    }
  }
  if (denied_changed) {
    UpdateOrRemoveInfoBar();
    NotifyDeniedPermissionsChanged();
  }
}

void PermissionsTabHelper::ShowInfoBar() {
  BOOL first_activation = infobar_ == nullptr;
  AddInfoBar(recently_accessible_permissions_, /*skip_banner=*/false);
  if (!infobar_) {
    return;
  }
  // Infobar replacement does not display the banner a second time, so use the
  // overlay inserter to show it again when present (non-standard-navigation
  // `WebState`s omit `InfobarOverlayRequestInserter`).
  if (!first_activation && banner_queue_ && inserter_) {
    size_t index = 0;
    bool request_found = GetInfobarOverlayRequestIndex(
        banner_queue_, static_cast<InfoBarIOS*>(infobar_), &index);
    if (request_found) {  // The new banner is already shown.
      return;
    }
    InsertParams params(static_cast<InfoBarIOS*>(infobar_));
    params.overlay_type = InfobarOverlayType::kBanner;
    params.insertion_index = banner_queue_->size();
    params.source = InfobarOverlayInsertionSource::kInfoBarDelegate;
    inserter_->InsertOverlayRequest(params);
  }
}

void PermissionsTabHelper::AddInfoBar(
    NSArray<NSNumber*>* recently_accessible_permissions,
    bool skip_banner) {
  infobars::InfoBarManager* infobar_manager =
      InfoBarManagerImpl::FromWebState(web_state_);
  CHECK(infobar_manager);
  if (!infobar_manager_scoped_observation_.IsObservingSource(infobar_manager)) {
    infobar_manager_scoped_observation_.Observe(infobar_manager);
  }

  auto delegate = std::make_unique<PermissionsInfobarDelegate>(
      recently_accessible_permissions, web_state_);
  auto infobar = std::make_unique<InfoBarIOS>(
      InfobarType::kInfobarTypePermissions, std::move(delegate), skip_banner);
  infobar_ = infobar_manager->AddInfoBar(std::move(infobar), true);

  UpdateIsInfoBarAccepted();
}

bool PermissionsTabHelper::HasAccessibleOrDeniedPermissions() const {
  if (!denied_permissions_.empty()) {
    return true;
  }
  for (NSNumber* permission_number in permissions_to_state_) {
    if (permissions_to_state_[permission_number].unsignedIntegerValue >
        web::PermissionStateNotAccessible) {
      return true;
    }
  }
  return false;
}

void PermissionsTabHelper::UpdateOrRemoveInfoBar() {
  if (!infobar_) {
    return;
  }
  if (HasAccessibleOrDeniedPermissions()) {
    UpdateIsInfoBarAccepted();
    return;
  }
  infobars::InfoBarManager* infobar_manager =
      InfoBarManagerImpl::FromWebState(web_state_);
  CHECK(infobar_manager);
  infobar_manager->RemoveInfoBar(infobar_);
}

void PermissionsTabHelper::UpdateIsInfoBarAccepted() {
  if (infobar_ == nullptr) {
    return;
  }
  BOOL accepted = NO;
  for (NSNumber* permission in permissions_to_state_) {
    if (permissions_to_state_[permission].unsignedIntegerValue ==
        web::PermissionStateAllowed) {
      accepted = YES;
      break;
    }
  }
  static_cast<InfoBarIOS*>(infobar_)->set_accepted(accepted);
}

void PermissionsTabHelper::NotifyDeniedPermissionsChanged() {
  if (!web_state_ || web_state_->IsBeingDestroyed()) {
    // `InfoBarManagerImpl` is attached before this helper and removes infobars
    // while `IsBeingDestroyed()` is true, before `WebStateDestroyed` clears
    // `web_state_`. Skip spurious change events right before destruction.
    return;
  }
  for (Observer& observer : observers_) {
    observer.DeniedPermissionsDidChange(this);
  }
}

void PermissionsTabHelper::EnsureObservingContentSettings() {
  if (!web_state_ || content_settings_scoped_observation_.IsObserving() ||
      !IsDomainLevelSitePermissionsEnabled()) {
    return;
  }
  if (scoped_refptr<HostContentSettingsMap> settings_map =
          GetHostContentSettingsMap(*web_state_)) {
    content_settings_scoped_observation_.Observe(settings_map.get());
  }
}
