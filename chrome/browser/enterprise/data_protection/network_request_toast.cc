// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/data_protection/network_request_toast.h"

#include <memory>

#include "base/supports_user_data.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/tabs/public/tab_interface.h"

#if BUILDFLAG(IS_ANDROID)
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/web_contents.h"
#include "ui/android/window_android.h"
#include "ui/base/l10n/l10n_util.h"
#elif BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#endif

namespace enterprise_data_protection {

namespace {

// Marker attached to a `Profile` once the network request monitoring toast has
// been displayed during the current browser session.
class NetworkRequestToastShownData : public base::SupportsUserData::Data {
 public:
  static const void* Key() {
    static constexpr int kKey = 0;
    return &kKey;
  }
};

void MarkNetworkRequestToastShown(Profile* profile) {
  if (profile) {
    profile->SetUserData(NetworkRequestToastShownData::Key(),
                         std::make_unique<NetworkRequestToastShownData>());
  }
}

bool ShowNetworkRequestToast(tabs::TabInterface* tab_interface) {
#if BUILDFLAG(IS_ANDROID)
  content::WebContents* contents = tab_interface->GetContents();
  if (!contents) {
    return false;
  }
  if (ui::WindowAndroid* window = contents->GetTopLevelNativeWindow()) {
    window->ShowToast(l10n_util::GetStringUTF8(
        IDS_ENTERPRISE_NETWORK_REQUEST_MONITORED_TOAST_BODY));
    return true;
  }
  return false;
#elif BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)
  if (auto* toast_controller =
          ToastController::MaybeGetForTabInterface(tab_interface)) {
    return toast_controller->MaybeShowToast(
        ToastParams(ToastId::kEnterpriseNetworkRequestMonitoringDisclaimer));
  }
  return false;
#else
  return false;
#endif
}

}  // namespace

bool HasShownNetworkRequestToast(Profile* profile) {
  return profile &&
         profile->GetUserData(NetworkRequestToastShownData::Key()) != nullptr;
}

bool MaybeShowNetworkRequestToast(tabs::TabInterface* tab_interface) {
  if (!tab_interface) {
    return false;
  }

  Profile* profile = tab_interface->GetProfile();
  if (!profile || HasShownNetworkRequestToast(profile)) {
    return false;
  }

  if (!ShowNetworkRequestToast(tab_interface)) {
    return false;
  }

  MarkNetworkRequestToastShown(profile);
  return true;
}

}  // namespace enterprise_data_protection
