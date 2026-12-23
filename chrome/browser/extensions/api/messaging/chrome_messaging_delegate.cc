// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/messaging/chrome_messaging_delegate.h"

#include <memory>

#include "base/check_op.h"
#include "base/functional/callback.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/api/messaging/incognito_connectability.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/profiles/profile.h"
#include "components/bidi_mapper/buildflags.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/api/messaging/native_message_host.h"
#include "extensions/browser/api/messaging/native_message_port.h"
#include "extensions/browser/pref_names.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/api/messaging/port_id.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_id.h"
#include "ui/gfx/native_ui_types.h"
#include "url/gurl.h"

#if BUILDFLAG(ENABLE_EXTENSIONS) && BUILDFLAG(ENABLE_BIDI_MAPPER)
#include "chrome/browser/extensions/api/driver/driver_connection_manager.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/extensions/api/messaging/android/native_message_android_port.h"
#else
#include "chrome/browser/performance_manager/public/extension_messaging_priority_policy.h"
#endif

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

namespace extensions {

ChromeMessagingDelegate::ChromeMessagingDelegate() = default;
ChromeMessagingDelegate::~ChromeMessagingDelegate() = default;

MessagingDelegate::PolicyPermission
ChromeMessagingDelegate::IsNativeMessagingHostAllowed(
    content::BrowserContext* browser_context,
    const std::string& native_host_name) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);

  PrefService* pref_service =
      Profile::FromBrowserContext(browser_context)->GetPrefs();

  PolicyPermission allow_result = PolicyPermission::ALLOW_ALL;
  if (pref_service->IsManagedPreference(
          pref_names::kNativeMessagingUserLevelHosts)) {
    if (!pref_service->GetBoolean(pref_names::kNativeMessagingUserLevelHosts)) {
      allow_result = PolicyPermission::ALLOW_SYSTEM_ONLY;
    }
  }

  // All native messaging hosts are allowed if there is no blocklist.
  if (!pref_service->IsManagedPreference(
          pref_names::kNativeMessagingBlocklist)) {
    return allow_result;
  }
  const base::ListValue& blocklist =
      pref_service->GetList(pref_names::kNativeMessagingBlocklist);

  // Check if the name or the wildcard is in the blocklist.
  if (!blocklist.contains(native_host_name) && !blocklist.contains("*")) {
    return allow_result;
  }

  // The native messaging host is blocklisted. Check the allowlist.
  if (pref_service->IsManagedPreference(
          pref_names::kNativeMessagingAllowlist)) {
    const base::ListValue& allowlist =
        pref_service->GetList(pref_names::kNativeMessagingAllowlist);
    if (allowlist.contains(native_host_name)) {
      return allow_result;
    }
  }

  return PolicyPermission::DISALLOW;
}

std::optional<base::DictValue> ChromeMessagingDelegate::MaybeGetTabInfo(
    content::WebContents* web_contents) {
  // Add info about the opener's tab (if it was a tab).
  if (web_contents && ExtensionTabUtil::GetTabId(web_contents) >= 0) {
    // Only the tab id is useful to platform apps for internal use. The
    // unnecessary bits will be stripped out in
    // MessagingBindings::DispatchOnConnect().
    // Note: We don't bother scrubbing the tab object, because this is only
    // reached as a result of a tab (or content script) messaging the extension.
    // We need the extension to see the sender so that it can validate if it
    // trusts it or not.
    // TODO(tjudkins): Adjust scrubbing behavior in this situation to not scrub
    // the last committed URL, but do scrub the pending URL based on
    // permissions.
    ExtensionTabUtil::ScrubTabBehavior scrub_tab_behavior = {
        ExtensionTabUtil::kDontScrubTab, ExtensionTabUtil::kDontScrubTab};
    return ExtensionTabUtil::CreateTabObject(web_contents, scrub_tab_behavior,
                                             nullptr)
        .ToValue();
  }
  return std::nullopt;
}

content::WebContents* ChromeMessagingDelegate::GetWebContentsByTabId(
    content::BrowserContext* browser_context,
    int tab_id) {
  content::WebContents* contents = nullptr;
  if (!ExtensionTabUtil::GetTabById(tab_id, browser_context,
                                    /*incognito_enabled=*/true, &contents)) {
    return nullptr;
  }
  return contents;
}

std::unique_ptr<MessagePort>
ChromeMessagingDelegate::CreateReceiverForNativeApp(
    content::BrowserContext* browser_context,
    base::WeakPtr<MessagePort::ChannelDelegate> channel_delegate,
    content::RenderFrameHost* source,
    const ExtensionId& extension_id,
    const PortId& receiver_port_id,
    const std::string& native_app_name,
    bool allow_user_level,
    const SigningCertificates& android_certificates,
    std::string* error_out) {
  CHECK(error_out);
#if BUILDFLAG(IS_ANDROID)
  // On Android, `native_app_name` represents the target package name.
  return NativeMessageAndroidPort::Create(
      Profile::FromBrowserContext(browser_context), channel_delegate,
      receiver_port_id, native_app_name, extension_id, android_certificates,
      error_out);
#else
  gfx::NativeView native_view =
      source ? source->GetNativeView() : gfx::NativeView();
  std::unique_ptr<NativeMessageHost> native_host =
      NativeMessageHost::Create(browser_context, native_view, extension_id,
                                native_app_name, allow_user_level, error_out);
  if (!native_host.get()) {
    return nullptr;
  }
  return std::make_unique<NativeMessagePort>(channel_delegate, receiver_port_id,
                                             std::move(native_host));
#endif  // BUILDFLAG(IS_ANDROID)
}

std::unique_ptr<MessagePort> ChromeMessagingDelegate::CreateReceiverForDriver(
    content::BrowserContext* source_context,
    base::WeakPtr<MessagePort::ChannelDelegate> channel_delegate,
    const ExtensionId& extension_id,
    const PortId& receiver_port_id,
    std::string* error_out) {
  CHECK(error_out);
#if BUILDFLAG(ENABLE_EXTENSIONS) && BUILDFLAG(ENABLE_BIDI_MAPPER)
  return DriverConnectionManager::CreateReceiverPort(
      source_context, std::move(channel_delegate), extension_id,
      receiver_port_id, error_out);
#else
  return nullptr;
#endif  // BUILDFLAG(ENABLE_EXTENSIONS) && BUILDFLAG(ENABLE_BIDI_MAPPER)
}

void ChromeMessagingDelegate::QueryIncognitoConnectability(
    content::BrowserContext* context,
    const Extension* target_extension,
    content::WebContents* source_contents,
    const GURL& source_url,
    base::OnceCallback<void(bool)> callback) {
  CHECK(context->IsOffTheRecord(), base::NotFatalUntil::M161);
  IncognitoConnectability::Get(context)->Query(
      target_extension, source_contents, source_url, std::move(callback));
}

void ChromeMessagingDelegate::OnFrameMessagedExtensionServiceWorker(
    const content::GlobalRenderFrameHostToken& source_frame_token,
    const base::UnguessableToken& target_browser_context_id,
    const ExtensionId& target_extension_id) {
#if !BUILDFLAG(IS_ANDROID)
  performance_manager::priority::OnFrameMessagedExtensionServiceWorker(
      source_frame_token, target_browser_context_id, target_extension_id);
#endif
}

}  // namespace extensions
