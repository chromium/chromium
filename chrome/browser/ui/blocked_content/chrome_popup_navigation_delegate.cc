// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/blocked_content/chrome_popup_navigation_delegate.h"

#include "build/build_config.h"
#include "chrome/browser/content_settings/chrome_content_settings_utils.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/common/chrome_render_frame.mojom.h"
#include "components/blocked_content/popup_navigation_delegate.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/permission_controller.h"
#include "content/public/browser/permission_descriptor_util.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom-shared.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/common/permissions/permission_utils.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#include "components/blocked_content/android/popup_blocked_message_delegate.h"
#include "components/messages/android/message_dispatcher_bridge.h"
#include "components/messages/android/messages_feature.h"
#endif

namespace {

// Returns whether a blocked popup being shown via `params` is still allowed to
// open as an always-on-top window. Because permission or permissions policy may
// change (or the initiating document may navigate or detach) while the popup is
// queued in the popup blocker, re-verify `window-management` against the
// original active initiator document and fail closed if anything has changed.
bool CanShowBlockedAlwaysOnTopPopup(const NavigateParams& params) {
  if (params.disposition != ui::mojom::WindowOpenDisposition::kNewPopup ||
      !params.initiator_frame_token.has_value()) {
    return false;
  }

  content::RenderFrameHost* initiator_rfh =
      content::RenderFrameHost::FromFrameToken(
          content::GlobalRenderFrameHostToken(params.initiator_process_id,
                                              *params.initiator_frame_token));
  if (!initiator_rfh || !initiator_rfh->IsActive() ||
      params.initiator_origin != initiator_rfh->GetLastCommittedOrigin()) {
    return false;
  }

  if (!initiator_rfh->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kWindowManagement)) {
    return false;
  }

  content::PermissionController* permission_controller =
      initiator_rfh->GetBrowserContext()->GetPermissionController();
  if (!permission_controller) {
    return false;
  }

  return permission_controller->GetPermissionStatusForCurrentDocument(
             content::PermissionDescriptorUtil::
                 CreatePermissionDescriptorForPermissionType(
                     blink::PermissionType::WINDOW_MANAGEMENT),
             initiator_rfh) == blink::mojom::PermissionStatus::GRANTED;
}

}  // namespace

ChromePopupNavigationDelegate::ChromePopupNavigationDelegate(
    NavigateParams params)
    : params_(std::move(params)),
      original_user_gesture_(params_.user_gesture) {}

content::RenderFrameHost* ChromePopupNavigationDelegate::GetOpener() {
  return params_.opener;
}

bool ChromePopupNavigationDelegate::GetOriginalUserGesture() {
  return original_user_gesture_;
}

GURL ChromePopupNavigationDelegate::GetURL() {
  return params_.url;
}

blocked_content::PopupNavigationDelegate::NavigateResult
ChromePopupNavigationDelegate::NavigateWithGesture(
    const blink::mojom::WindowFeatures& window_features,
    std::optional<ui::mojom::WindowOpenDisposition> updated_disposition) {
  params_.user_gesture = true;
  if (updated_disposition) {
    params_.disposition = updated_disposition.value();
  }
  blink::mojom::WindowFeatures effective_window_features = window_features;
  if ((params_.window_features.always_on_top ||
       effective_window_features.always_on_top) &&
      !CanShowBlockedAlwaysOnTopPopup(params_)) {
    params_.window_features.always_on_top = false;
    effective_window_features.always_on_top = false;
  }
#if BUILDFLAG(IS_ANDROID)
  TabModelList::HandlePopupNavigation(&params_);
#else
  ::Navigate(&params_);
#endif
  if (params_.navigated_or_inserted_contents &&
      params_.disposition == ui::mojom::WindowOpenDisposition::kNewPopup) {
    content::RenderFrameHost* host =
        params_.navigated_or_inserted_contents->GetPrimaryMainFrame();
    CHECK(host, base::NotFatalUntil::M162);
    mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame> client;
    host->GetRemoteAssociatedInterfaces()->GetInterface(&client);
    client->SetWindowFeatures(effective_window_features.Clone());
  }
  return NavigateResult{params_.navigated_or_inserted_contents,
                        params_.disposition};
}

void ChromePopupNavigationDelegate::OnPopupBlocked(
    content::WebContents* web_contents,
    int total_popups_blocked_on_page) {
#if BUILDFLAG(IS_ANDROID)
  bool is_created = false;
  messages::MessageDispatcherBridge* message_dispatcher_bridge =
      messages::MessageDispatcherBridge::Get();

  // It is possible that an initial navigation results in a blocked popup
  // before the //chrome-level initialization of the messages infrastructure
  // has run. Short-circuit out in that case to prevent a crash when
  // PopupBlockedMessageDelegate tries to map the resource ID via
  // MessageDispatcherBridge. crbug.com/40828937
  if (message_dispatcher_bridge->IsMessagesEnabledForEmbedder()) {
    blocked_content::PopupBlockedMessageDelegate::CreateForWebContents(
        web_contents);
    blocked_content::PopupBlockedMessageDelegate*
        popup_blocked_message_delegate =
            blocked_content::PopupBlockedMessageDelegate::FromWebContents(
                web_contents);
    is_created = popup_blocked_message_delegate->ShowMessage(
        total_popups_blocked_on_page,
        HostContentSettingsMapFactory::GetForProfile(
            web_contents->GetBrowserContext()),
        base::BindOnce(
            &content_settings::RecordPopupsAction,
            content_settings::POPUPS_ACTION_CLICKED_ALWAYS_SHOW_ON_MOBILE));
  }

  if (is_created) {
    content_settings::RecordPopupsAction(
        content_settings::POPUPS_ACTION_DISPLAYED_INFOBAR_ON_MOBILE);
  }
#endif
}
