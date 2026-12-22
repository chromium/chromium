// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/web/model/web_state_delegate_browser_agent.h"

#import <optional>

#import "base/feature_list.h"
#import "base/functional/callback_helpers.h"
#import "base/notimplemented.h"
#import "base/notreached.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/sequenced_task_runner.h"
#import "components/content_settings/core/browser/host_content_settings_map.h"
#import "components/content_settings/core/common/content_settings.h"
#import "components/enterprise/client_certificates/ios/certificate_provisioning_service_ios.h"
#import "components/enterprise/client_certificates/ios/client_identity_ios.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/app_launcher/model/app_launcher_tab_helper.h"
#import "ios/chrome/browser/content_settings/model/host_content_settings_map_factory.h"
#import "ios/chrome/browser/context_menu/ui_bundled/context_menu_configuration_provider.h"
#import "ios/chrome/browser/dialogs/ui_bundled/nsurl_protection_space_util.h"
#import "ios/chrome/browser/enterprise/client_certificates/client_certificates_service_ios.h"
#import "ios/chrome/browser/enterprise/client_certificates/client_certificates_service_ios_factory.h"
#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_tab_helper.h"
#import "ios/chrome/browser/enterprise/proxy/model/proxy_service_controller.h"
#import "ios/chrome/browser/enterprise/proxy/model/proxy_service_controller_factory.h"
#import "ios/chrome/browser/geolocation/model/geolocation_manager.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/util/actor_dialog_utils.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/overlays/model/public/overlay_callback_manager.h"
#import "ios/chrome/browser/overlays/model/public/overlay_modality.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_queue.h"
#import "ios/chrome/browser/overlays/model/public/overlay_response.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/http_auth_overlay.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/insecure_form_overlay.h"
#import "ios/chrome/browser/permissions/model/geolocation_system_permission_infobar_delegate.h"
#import "ios/chrome/browser/permissions/model/permissions_metrics.h"
#import "ios/chrome/browser/permissions/model/permissions_tab_helper.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_content_tab_helper.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/incognito_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/features/system_flags.h"
#import "ios/chrome/browser/snapshots/model/snapshot_tab_helper.h"
#import "ios/chrome/browser/supervised_user/model/supervised_user_capabilities.h"
#import "ios/chrome/browser/tab_insertion/model/tab_insertion_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/chrome/browser/url_loading/model/url_loading_util.h"
#import "ios/chrome/browser/web/model/blocked_popup_tab_helper.h"
#import "ios/chrome/browser/web/model/repost_form_tab_helper.h"
#import "ios/chrome/browser/web/model/web_state_container_view_provider.h"
#import "ios/components/security_interstitials/ios_blocking_page_tab_helper.h"
#import "ios/public/provider/chrome/browser/context_menu/context_menu_api.h"
#import "ios/web/public/permissions/permissions.h"
#import "ios/web/public/ui/context_menu_params.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"
#import "ui/base/mojom/window_open_disposition.mojom-shared.h"
#import "url/origin.h"

namespace {
// TODO(crbug.com/593116907): When kDomainLevelSitePermissions is launched,
// remove this flag. Enables background-tab permission denial even when
// `kDomainLevelSitePermissions` is disabled
BASE_FEATURE(kDenyPermissionsInBackground, base::FEATURE_ENABLED_BY_DEFAULT);

// Callback for HTTP authentication dialogs. This callback is a standalone
// function rather than an instance method. This is to ensure that the callback
// can be executed regardless of whether the browser agent has been destroyed.
void OnHTTPAuthOverlayFinished(web::WebStateDelegate::HTTPAuthCallback callback,
                               OverlayResponse* response) {
  if (response) {
    HTTPAuthOverlayResponseInfo* auth_info =
        response->GetInfo<HTTPAuthOverlayResponseInfo>();
    if (auth_info) {
      std::move(callback).Run(base::SysUTF8ToNSString(auth_info->username()),
                              base::SysUTF8ToNSString(auth_info->password()));
      return;
    }
  }
  std::move(callback).Run(nil, nil);
}

void OnGetIdentityFinished(
    web::WebStateDelegate::ClientCertAuthCallback callback,
    std::unique_ptr<client_certificates::ClientIdentityIOS> result) {
  if (result) {
    std::move(callback).Run(result->identity_ref.get());
    return;
  }

  std::move(callback).Run(nullptr);
}

void OnInsecureFormWarningResponse(base::OnceCallback<void(bool)> callback,
                                   OverlayResponse* response) {
  if (response) {
    InsecureFormDialogResponse* info =
        response->GetInfo<InsecureFormDialogResponse>();
    if (info) {
      std::move(callback).Run(info->allow_send());
      return;
    }
  }
  std::move(callback).Run(false);
}

// Returns whether window open or close requests should be dropped because a
// system-prompted call launch (e.g. facetime:, tel:) is pending in
// `active_web_state`.
bool ShouldDropWindowRequests(web::WebState* active_web_state) {
  if (!active_web_state) {
    return false;
  }
  AppLauncherTabHelper* helper =
      AppLauncherTabHelper::FromWebState(active_web_state);
  return helper && helper->IsCallPromptLaunchPending();
}

// Returns true if a supervised user attempts to access the microphone or camera
// content setting when a parent has explicitly set site settings controls to
// block permissions.
bool IsMicOrCameraAccessSubjectToParentalControls(
    ProfileIOS* profile,
    NSArray<NSNumber*>* permissions) {
  if (!profile || !supervised_user::IsSubjectToParentalControls(profile)) {
    return false;
  }

  scoped_refptr<HostContentSettingsMap> host_content_settings_map =
      ios::HostContentSettingsMapFactory::GetForProfile(profile);
  CHECK(host_content_settings_map);

  ContentSetting default_mic_setting =
      host_content_settings_map->GetDefaultContentSetting(
          ContentSettingsType::MEDIASTREAM_MIC, /*provider_id=*/nullptr);
  ContentSetting default_camera_setting =
      host_content_settings_map->GetDefaultContentSetting(
          ContentSettingsType::MEDIASTREAM_CAMERA, /*provider_id=*/nullptr);

  return ([permissions containsObject:@(web::PermissionMicrophone)] &&
          default_mic_setting == ContentSetting::CONTENT_SETTING_BLOCK) ||
         ([permissions containsObject:@(web::PermissionCamera)] &&
          default_camera_setting == ContentSetting::CONTENT_SETTING_BLOCK);
}

// Helper to determine the permission decision based on domain settings.
// Returns std::nullopt if the decision should fall back to user prompt.
std::optional<web::PermissionDecision> DetermineDomainLevelDecision(
    HostContentSettingsMap* settings_map,
    const GURL& url,
    NSArray<NSNumber*>* permissions) {
  if (!settings_map || !url.is_valid()) {
    return std::nullopt;
  }

  bool has_explicit_allow = false;
  bool has_unconfigured = false;

  for (NSNumber* permission_number in permissions) {
    web::Permission permission =
        static_cast<web::Permission>(permission_number.unsignedIntegerValue);
    ContentSettingsType type = ContentSettingsTypeForPermission(permission);
    ContentSetting setting = settings_map->GetContentSetting(url, url, type);
    switch (setting) {
      case CONTENT_SETTING_BLOCK:
        // Any explicit block denies immediately.
        return web::PermissionDecisionDeny;
      case CONTENT_SETTING_ALLOW:
        has_explicit_allow = true;
        break;
      case CONTENT_SETTING_ASK:
      case CONTENT_SETTING_DEFAULT:
        has_unconfigured = true;
        break;
      case CONTENT_SETTING_SESSION_ONLY:
      case CONTENT_SETTING_NUM_SETTINGS:
        NOTREACHED();
    }
  }

  if (has_explicit_allow && !has_unconfigured) {
    return web::PermissionDecisionGrant;
  }

  return std::nullopt;
}

// Maps a `web::Permission` array to the corresponding
// `IOSDialogDuringActuation` bucket, or `std::nullopt` if none match.
std::optional<IOSDialogDuringActuation> DialogForPermissions(
    NSArray<NSNumber*>* permissions) {
  const bool has_camera = [permissions containsObject:@(web::PermissionCamera)];
  const bool has_microphone =
      [permissions containsObject:@(web::PermissionMicrophone)];
  if (has_camera && has_microphone) {
    return IOSDialogDuringActuation::kCameraAndMicrophonePermission;
  }
  if (has_camera) {
    return IOSDialogDuringActuation::kCameraPermission;
  }
  if (has_microphone) {
    return IOSDialogDuringActuation::kMicrophonePermission;
  }
  return std::nullopt;
}

// Asynchronously invokes the permission decision handler to prevent
// re-entrancy issues with WebKit.
void PostPermissionDecision(web::WebStatePermissionDecisionHandler handler,
                            web::PermissionDecision decision) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(handler, decision));
}

// Tracks whether the geolocation system prompt was already shown during the
// current app process session when the bypass experimental flag is enabled.
bool g_geolocation_system_prompt_shown_this_session = false;

}  // namespace

WebStateDelegateBrowserAgent::WebStateDelegateBrowserAgent(Browser* browser)
    : BrowserUserData(browser),
      web_state_list_(browser->GetWebStateList()),
      browser_(browser) {
  // All the BrowserAgent are attached to the Browser during the creation,
  // the WebStateList must be empty at this point.
  DCHECK(web_state_list_->empty())
      << "WebStateDelegateBrowserAgent created for a Browser with a non-empty "
         "WebStateList.";

  StartObserving(browser);
}

WebStateDelegateBrowserAgent::~WebStateDelegateBrowserAgent() {
  StopObserving();
}

void WebStateDelegateBrowserAgent::SetUIProviders(
    ContextMenuConfigurationProvider* context_menu_provider,
    id<CRWResponderInputView> input_view_provider,
    id<WebStateContainerViewProvider> container_view_provider) {
  context_menu_provider_ = context_menu_provider;
  input_view_provider_ = input_view_provider;
  container_view_provider_ = container_view_provider;
}

void WebStateDelegateBrowserAgent::ClearUIProviders() {
  context_menu_provider_ = nil;
  input_view_provider_ = nil;
  container_view_provider_ = nil;
}

#pragma mark - TabsDependencyInstaller

void WebStateDelegateBrowserAgent::OnWebStateInserted(
    web::WebState* web_state) {
  DCHECK(web_state);
  DCHECK(web_state->IsRealized());
  // Reader mode content WebStates install their own restrictive
  // ReaderModeWebStateDelegate; do not overwrite it.
  if (ReaderModeContentTabHelper::FromWebState(web_state)) {
    return;
  }
  web_state->SetDelegate(this);
}

void WebStateDelegateBrowserAgent::OnWebStateRemoved(web::WebState* web_state) {
  DCHECK(web_state);
  DCHECK(web_state->IsRealized());
  if (web_state->GetDelegate() == this) {
    web_state->SetDelegate(nullptr);
  }
}

void WebStateDelegateBrowserAgent::OnWebStateDeleted(web::WebState* web_state) {
  // Nothing to do.
}

void WebStateDelegateBrowserAgent::OnActiveWebStateChanged(
    web::WebState* old_active,
    web::WebState* new_active) {
  // Nothing to do.
}

#pragma mark - WebStateDelegate

web::WebState* WebStateDelegateBrowserAgent::CreateNewWebState(
    web::WebState* source,
    const GURL& url,
    const GURL& opener_url,
    bool initiated_by_user) {
  // Under some circumstances, this callback may be triggered from WebKit
  // synchronously as part of handling some other WebStateList mutation
  // (typically deleting a WebState and then activating another as a side
  // effect). See crbug.com/988504 for details. In this case, the request to
  // create a new WebState is silently dropped.
  if (web_state_list_->IsMutating()) {
    return nullptr;
  }

  // Under certain circumstances, it is possible for this callback to be
  // called while the WebState has been removed from the WebStateList but
  // before the delegate could be updated. See crbug.com/520318841 for
  // details. In that case, the request to create a new WebState is
  // silently dropped.
  int index = web_state_list_->GetIndexOfWebState(source);
  if (index == WebStateList::kInvalidIndex) {
    return nullptr;
  }

  if (ShouldDropWindowRequests(web_state_list_->GetActiveWebState())) {
    return nullptr;
  }

  // Keep actor-controlled tabs bound to their tab by redirecting new-window
  // requests in-place instead of opening a new tab or blocking a popup.
  ActorTabHelper* actor_helper = ActorTabHelper::FromWebState(source);
  if (actor_helper && actor_helper->MaybeHandleNewTabRequest(url)) {
    return nullptr;
  }

  // Check if requested web state is a popup and block it if necessary.
  if (!initiated_by_user) {
    auto* helper = BlockedPopupTabHelper::FromWebState(source);
    if (helper->ShouldBlockPopup(opener_url)) {
      // It's possible for a page to inject a popup into a window created via
      // window.open before its initial load is committed.  Rather than relying
      // on the last committed or pending NavigationItem's referrer policy, just
      // use ReferrerPolicyDefault.
      // TODO(crbug.com/41317904): Update this to a more appropriate referrer
      // policy once referrer policies are correctly recorded in
      // NavigationItems.
      web::Referrer referrer(opener_url, web::ReferrerPolicyDefault);
      helper->HandlePopup(url, referrer);
      return nullptr;
    }
  }

  // Requested web state should not be blocked from opening.
  SnapshotTabHelper::FromWebState(source)->UpdateSnapshotWithCallback(nil);

  return tab_insertion_agent()->InsertWebStateOpenedByDOM(source);
}

void WebStateDelegateBrowserAgent::CloseWebState(web::WebState* source) {
  int index = web_state_list_->GetIndexOfWebState(source);
  if (index != WebStateList::kInvalidIndex &&
      !ShouldDropWindowRequests(web_state_list_->GetActiveWebState())) {
    web_state_list_->CloseWebStateAt(index,
                                     WebStateList::ClosingReason::kUserAction);
  }
}

web::WebState* WebStateDelegateBrowserAgent::OpenURLFromWebState(
    web::WebState* source,
    const web::WebState::OpenURLParams& params) {
  web::NavigationManager::WebLoadParams load_params(params.url);
  load_params.referrer = params.referrer;
  load_params.transition_type = params.transition;
  load_params.is_renderer_initiated = params.is_renderer_initiated;
  load_params.virtual_url = params.virtual_url;
  load_params.internal_scroll_to_text_fragment =
      params.internal_scroll_to_text_fragment;

  TabInsertion::Params insertion_params;
  insertion_params.parent = source;

  switch (params.disposition) {
    case ui::mojom::WindowOpenDisposition::kNewForegroundTab:
    case ui::mojom::WindowOpenDisposition::kNewBackgroundTab:
    case ui::mojom::WindowOpenDisposition::kNewPopup: {
      // Under some circumstances, this callback may be triggered from WebKit
      // synchronously as part of handling some other WebStateList mutation
      // (typically deleting a WebState and then activating another as a side
      // effect). See crbug.com/988504 for details. In this case, the request to
      // create a new WebState is silently dropped.
      if (web_state_list_->IsMutating()) {
        return nullptr;
      }

      // Under certain circumstances, it is possible for this callback to be
      // called while the WebState has been removed from the WebStateList but
      // before the delegate could be updated. See crbug.com/520318841 for
      // details. In that case, the request to create a new WebState is
      // silently dropped.
      int index = web_state_list_->GetIndexOfWebState(source);
      if (index == WebStateList::kInvalidIndex) {
        return nullptr;
      }

      if (params.disposition == ui::mojom::WindowOpenDisposition::kNewPopup) {
        insertion_params.opened_by_dom = true;
      } else {
        insertion_params.in_background =
            params.disposition ==
            ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
      }
      return tab_insertion_agent()->InsertWebState(load_params,
                                                   insertion_params);
    }
    case ui::mojom::WindowOpenDisposition::kCurrentTab: {
      source->GetNavigationManager()->LoadURLWithParams(load_params);
      return source;
    }
    default:
      NOTIMPLEMENTED();
      return nullptr;
  }
}

void WebStateDelegateBrowserAgent::ShowRepostFormWarningDialog(
    web::WebState* source,
    web::FormWarningType warning_type,
    base::OnceCallback<void(bool)> callback) {
  CHECK_NE(warning_type, web::FormWarningType::kNone);
  if (!container_view_provider_) {
    // There's no way to show the dialog so treat it as if the user said no.
    std::move(callback).Run(false);
    return;
  }

  switch (warning_type) {
    case web::FormWarningType::kRepost:
      // TODO(crbug.com/40203973) : Clean up this API.
      RepostFormTabHelper::FromWebState(source)->PresentDialog(
          [container_view_provider_ dialogLocation], std::move(callback));
      return;

    case web::FormWarningType::kInsecureForm: {
      // Show the insecure form warning overlay.
      std::unique_ptr<OverlayRequest> request =
          OverlayRequest::CreateWithConfig<InsecureFormOverlayRequestConfig>();
      request->GetCallbackManager()->AddCompletionCallback(
          base::BindOnce(&OnInsecureFormWarningResponse, std::move(callback)));
      OverlayRequestQueue::FromWebState(source,
                                        OverlayModality::kWebContentArea)
          ->AddRequest(std::move(request));
      return;
    }

    case web::FormWarningType::kNone:
      NOTREACHED();
  }
}

web::JavaScriptDialogPresenter*
WebStateDelegateBrowserAgent::GetJavaScriptDialogPresenter(
    web::WebState* source) {
  return &java_script_dialog_presenter_;
}

void WebStateDelegateBrowserAgent::HandlePermissionsDecisionRequest(
    web::WebState* source,
    NSArray<NSNumber*>* permissions,
    const url::Origin& origin,
    web::WebStatePermissionDecisionHandler handler) {
  ProfileIOS* profile = ProfileIOS::FromBrowserState(source->GetBrowserState());
  // For supervised users, sites can be denied permission to access camera or
  // mic by default. In this case, we do not show the dialog.
  if (IsMicOrCameraAccessSubjectToParentalControls(profile, permissions)) {
    RecordPermissionRequestResolution(
        permissions, IOSPermissionRequestResolution::kBlockedBySupervisedUser);
    handler(web::PermissionDecisionDeny);
    return;
  }

  // Deny requests that don't come from the committed document, e.g. from a
  // popup whose first navigation hasn't committed yet.
  if (!url::Origin::Create(source->GetLastCommittedURL())
           .IsSameOriginWith(origin)) {
    RecordPermissionRequestResolution(
        permissions, IOSPermissionRequestResolution::kDeniedOriginMismatch);
    PostPermissionDecision(handler, web::PermissionDecisionDeny);
    return;
  }

  if (!source->IsVisible() &&
      (base::FeatureList::IsEnabled(kDenyPermissionsInBackground) ||
       IsDomainLevelSitePermissionsEnabled())) {
    RecordPermissionRequestResolution(
        permissions, IOSPermissionRequestResolution::kDeniedInBackground);
    PostPermissionDecision(handler, web::PermissionDecisionDeny);
    return;
  }

  if (IsDomainLevelSitePermissionsEnabled()) {
    scoped_refptr<HostContentSettingsMap> settings_map =
        ios::HostContentSettingsMapFactory::GetForProfile(profile);
    GURL url = source->GetLastCommittedURL();

    std::optional<web::PermissionDecision> decision =
        DetermineDomainLevelDecision(settings_map.get(), url, permissions);
    if (decision) {
      if (*decision == web::PermissionDecisionGrant &&
          ShouldSuppressDialogDuringActuation(
              source, ActorSuppressedDialogType::kPermissions)) {
        // Deny previously-granted permissions while actuating without counting
        // them as dialog suppressions, since no prompt would have been shown.
        RecordPermissionRequestResolution(
            permissions,
            IOSPermissionRequestResolution::kDeniedDuringActuation);
        handler(web::PermissionDecisionDeny);
        return;
      }
      RecordPermissionRequestResolution(
          permissions,
          *decision == web::PermissionDecisionGrant
              ? IOSPermissionRequestResolution::kAllowedBySavedSetting
              : IOSPermissionRequestResolution::kDeniedBySavedSetting);
      PostPermissionDecision(handler, *decision);
      return;
    }
  }

  PermissionsTabHelper* permissions_tab_helper =
      PermissionsTabHelper::FromWebState(source);
  if (permissions_tab_helper) {
    if (ShouldSuppressDialogDuringActuation(
            source, ActorSuppressedDialogType::kPermissions)) {
      RecordPermissionRequestResolution(
          permissions, IOSPermissionRequestResolution::kDeniedDuringActuation);
      if (std::optional<IOSDialogDuringActuation> dialog =
              DialogForPermissions(permissions)) {
        RecordDialogSuppressedDuringActuation(*dialog);
      }
      handler(web::PermissionDecisionDeny);
      return;
    }
    RecordPermissionRequestResolution(
        permissions, IOSPermissionRequestResolution::kPromptShown);
    permissions_tab_helper
        ->PresentPermissionsDecisionDialogWithCompletionHandler(permissions,
                                                                handler);
    return;
  }

  handler(web::PermissionDecisionDeny);
}

void WebStateDelegateBrowserAgent::RequestGeolocationPermission(
    web::WebState* source,
    const GURL& origin,
    web::WebStatePermissionDecisionHandler handler) {
  CLAuthorizationStatus status =
      [GeolocationManager sharedInstance].authorizationStatus;

  if (status == kCLAuthorizationStatusRestricted) {
    handler(web::PermissionDecisionDeny);
    return;
  }

  if (status != kCLAuthorizationStatusDenied) {
    if (ShouldSuppressDialogDuringActuation(
            source, ActorSuppressedDialogType::kPermissions)) {
      RecordDialogSuppressedDuringActuation(
          IOSDialogDuringActuation::kGeolocationPermission);
      handler(web::PermissionDecisionDeny);
      return;
    }
    handler(web::PermissionDecisionShowDefaultPrompt);
    return;
  }

  // TODO(crbug.com/544803863): Clean up this bypass logic once the exact
  // frequency and conditions for prompting the user are finalized.
  if (experimental_flags::ShouldBypassGeolocationPromptRestriction()) {
    if (g_geolocation_system_prompt_shown_this_session) {
      handler(web::PermissionDecisionDeny);
      return;
    }
    if (ShouldSuppressDialogDuringActuation(
            source, ActorSuppressedDialogType::kPermissions)) {
      RecordDialogSuppressedDuringActuation(
          IOSDialogDuringActuation::kGeolocationPermission);
      handler(web::PermissionDecisionDeny);
      return;
    }
    g_geolocation_system_prompt_shown_this_session = true;
  } else {
    PrefService* local_state = GetApplicationContext()->GetLocalState();
    const base::Time shown =
        local_state->GetTime(prefs::kIosGeolocationSystemPromptLastShownTime);

    if (!shown.is_null()) {
      handler(web::PermissionDecisionDeny);
      return;
    }
    if (ShouldSuppressDialogDuringActuation(
            source, ActorSuppressedDialogType::kPermissions)) {
      RecordDialogSuppressedDuringActuation(
          IOSDialogDuringActuation::kGeolocationPermission);
      handler(web::PermissionDecisionDeny);
      return;
    }
    local_state->SetTime(prefs::kIosGeolocationSystemPromptLastShownTime,
                         base::Time::Now());
  }

  GeolocationSystemPermissionInfoBarDelegate::Create(source, handler);
}

void WebStateDelegateBrowserAgent::OnProxyAuthChallenge(
    web::WebState* source,
    NSURLProtectionSpace* protection_space,
    NSURLCredential* proposed_credential,
    NSURLResponse* failure_response,
    web::WebStateDelegate::ProxyAuthCallback callback) {
  auto [proxy_callback, fallback_callback] =
      base::SplitOnceCallback(std::move(callback));
  ProfileIOS* profile = ProfileIOS::FromBrowserState(source->GetBrowserState());
  ProxyServiceController* proxy_service_controller =
      ProxyServiceControllerFactory::GetForProfile(profile);
  if (proxy_service_controller &&
      proxy_service_controller->MaybeHandleProxyAuthChallenge(
          source, protection_space, proposed_credential, failure_response,
          std::move(proxy_callback))) {
    return;
  }
  // If enterprise proxy logic does not handle the challenge (e.g., for
  // non-managed profiles or non-enterprise proxies), delegate to the base
  // `WebStateDelegate::OnProxyAuthChallenge` implementation, which handles
  // forwarding the challenge to `OnAuthRequired`.
  web::WebStateDelegate::OnProxyAuthChallenge(
      source, protection_space, proposed_credential, failure_response,
      std::move(fallback_callback));
}

void WebStateDelegateBrowserAgent::OnAuthRequired(
    web::WebState* source,
    NSURLProtectionSpace* protection_space,
    NSURLCredential* proposed_credential,
    web::WebStateDelegate::HTTPAuthCallback callback) {
  std::string message = base::SysNSStringToUTF8(
      nsurlprotectionspace_util::MessageForHTTPAuth(protection_space));
  std::string default_username;
  if (proposed_credential.user) {
    default_username = base::SysNSStringToUTF8(proposed_credential.user);
  }
  std::unique_ptr<OverlayRequest> request =
      OverlayRequest::CreateWithConfig<HTTPAuthOverlayRequestConfig>(
          nsurlprotectionspace_util::RequesterOrigin(protection_space), message,
          default_username);
  request->GetCallbackManager()->AddCompletionCallback(
      base::BindOnce(&OnHTTPAuthOverlayFinished, std::move(callback)));
  OverlayRequestQueue::FromWebState(source, OverlayModality::kWebContentArea)
      ->AddRequest(std::move(request));
}

void WebStateDelegateBrowserAgent::OnAuthRequired(
    web::WebState* source,
    NSURLProtectionSpace* protection_space,
    web::WebStateDelegate::ClientCertAuthCallback callback) {
  ProfileIOS* profile = ProfileIOS::FromBrowserState(source->GetBrowserState());

  client_certificates::ClientCertificatesServiceIOS* service =
      client_certificates::ClientCertificatesServiceIOSFactory::GetForProfile(
          profile);
  if (service) {
    service->GetAutoSelectedIdentity(
        nsurlprotectionspace_util::RequesterOrigin(protection_space),
        base::BindOnce(&OnGetIdentityFinished, std::move(callback)));
  } else {
    std::move(callback).Run(nullptr);
  }
}

UIView* WebStateDelegateBrowserAgent::GetWebViewContainer(
    web::WebState* source) {
  return [container_view_provider_ containerView];
}

void WebStateDelegateBrowserAgent::ContextMenuConfiguration(
    web::WebState* source,
    const web::ContextMenuParams& params,
    void (^completion_handler)(UIContextMenuConfiguration*)) {
  if (IsPageActionMenuEnabled()) {
    id<GeminiCommands> geminiHandler =
        HandlerForProtocol(browser_->GetCommandDispatcher(), GeminiCommands);
    [geminiHandler
        hideFloatyIfInvokedAnimated:YES
                         fromSource:gemini::FloatyUpdateSource::WebContextMenu];
  }

  UIContextMenuConfiguration* configuration =
      [context_menu_provider_ contextMenuConfigurationForWebState:source
                                                           params:params];
  completion_handler(configuration);
}

UIContextMenuConfiguration*
WebStateDelegateBrowserAgent::GetCustomContextMenuConfiguration() {
  return ios::provider::GetDefaultContextMenuConfiguration();
}

void WebStateDelegateBrowserAgent::ContextMenuConfigurationLoaded(
    UIContextMenuConfiguration* configuration,
    UIContextMenuConfiguration* update) {
  ios::provider::UpdateContextMenuConfiguration(configuration, update);
}

void WebStateDelegateBrowserAgent::ContextMenuWillCommitWithAnimator(
    web::WebState* source,
    id<UIContextMenuInteractionCommitAnimating> animator) {
  GURL url_to_load = [context_menu_provider_ URLToLoad];
  if (!url_to_load.is_valid() || IsChromeBrowserCrashURL(url_to_load)) {
    return;
  }

  UrlLoadParams params = UrlLoadParams::InCurrentTab(url_to_load);
  UrlLoadingBrowserAgent::FromBrowser(browser_)->Load(params);
}

id<CRWResponderInputView> WebStateDelegateBrowserAgent::GetResponderInputView(
    web::WebState* source) {
  return input_view_provider_;
}

void WebStateDelegateBrowserAgent::OnNewWebViewCreated(web::WebState* source) {
  if (browser_->type() == Browser::Type::kIncognito &&
      browser_->GetSceneState().incognitoState.authenticationRequired) {
    return;
  }
  // Focusing a newly-created web view allows it to request auth-based API. See
  // crbug.com/369996712.
  [source->GetWebViewProxy() becomeFirstResponder];
}

void WebStateDelegateBrowserAgent::ShouldAllowCopy(
    web::WebState* source,
    base::OnceCallback<void(bool)> callback) {
  data_controls::DataControlsTabHelper::FromWebState(source)->ShouldAllowCopy(
      std::move(callback));
}

void WebStateDelegateBrowserAgent::ShouldAllowPaste(
    web::WebState* source,
    base::OnceCallback<void(bool)> callback) {
  data_controls::DataControlsTabHelper::FromWebState(source)->ShouldAllowPaste(
      std::move(callback));
}

void WebStateDelegateBrowserAgent::ShouldAllowCut(
    web::WebState* source,
    base::OnceCallback<void(bool)> callback) {
  data_controls::DataControlsTabHelper::FromWebState(source)->ShouldAllowCut(
      std::move(callback));
}

void WebStateDelegateBrowserAgent::DidFinishClipboardRead(
    web::WebState* source) {
  data_controls::DataControlsTabHelper::FromWebState(source)
      ->DidFinishClipboardRead();
}

TabInsertionBrowserAgent* WebStateDelegateBrowserAgent::tab_insertion_agent() {
  return TabInsertionBrowserAgent::FromBrowser(browser_);
}
