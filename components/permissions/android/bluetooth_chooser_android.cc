// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/permissions/android/bluetooth_chooser_android.h"

#include "base/android/jni_android.h"
#include "base/android/jni_string.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "components/permissions/android/bluetooth_chooser_android_delegate.h"
#include "components/permissions/constants.h"
#include "components/permissions/permission_util.h"
#include "components/url_formatter/elide_url.h"
#include "content/public/browser/bluetooth_chooser.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/visibility.h"
#include "device/base/public/cpp/string_util.h"
#include "ui/android/window_android.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/permissions/android/jni_headers/BluetoothChooserDialog_jni.h"

using base::android::AttachCurrentThread;
using base::android::JavaRef;
using base::android::ScopedJavaLocalRef;

namespace permissions {

namespace {

BluetoothChooserAndroid::CreateJavaDialogCallback
GetCreateJavaBluetoothChooserDialogCallback() {
  return base::BindOnce(&Java_BluetoothChooserDialog_create);
}

}  // namespace

BluetoothChooserAndroid::BluetoothChooserAndroid(
    content::RenderFrameHost* frame,
    const EventHandler& event_handler,
    std::unique_ptr<BluetoothChooserAndroidDelegate> delegate,
    CreateJavaDialogCallback create_java_dialog_callback)
    : web_contents_(content::WebContents::FromRenderFrameHost(frame)),
      event_handler_(event_handler),
      delegate_(std::move(delegate)) {
  if (!web_contents_ ||
      web_contents_->GetVisibility() != content::Visibility::VISIBLE ||
      !web_contents_->GetNativeView() ||
      !web_contents_->GetNativeView()->GetWindowAndroid()) {
    return;
  }

  // Permission delegation means the permission request should be attributed to
  // the main frame.
  const url::Origin origin = url::Origin::Create(
      permissions::PermissionUtil::GetLastCommittedOriginAsURL(
          frame->GetMainFrame()));
  DCHECK(!origin.opaque());

  ScopedJavaLocalRef<jobject> window_android =
      web_contents_->GetNativeView()->GetWindowAndroid()->GetJavaObject();

  // Create (and show) the BluetoothChooser dialog.
  JNIEnv* env = AttachCurrentThread();
  java_dialog_.Reset(
      std::move(create_java_dialog_callback)
          .Run(env, window_android,
               url_formatter::FormatOriginForSecurityDisplay(origin),
               delegate_->GetSecurityLevel(web_contents_),
               delegate_->GetJavaObject(), reinterpret_cast<intptr_t>(this)));
}

BluetoothChooserAndroid::BluetoothChooserAndroid(
    content::RenderFrameHost* frame,
    const EventHandler& event_handler,
    std::unique_ptr<BluetoothChooserAndroidDelegate> delegate)
    : BluetoothChooserAndroid(frame,
                              event_handler,
                              std::move(delegate),
                              GetCreateJavaBluetoothChooserDialogCallback()) {}

BluetoothChooserAndroid::~BluetoothChooserAndroid() {
  if (!java_dialog_.is_null()) {
    Java_BluetoothChooserDialog_closeDialog(AttachCurrentThread(),
                                            java_dialog_);
  }
}

bool BluetoothChooserAndroid::CanAskForScanningPermission() {
  // Creating the dialog returns null if Chromium can't ask for permission to
  // scan for BT devices.
  return !java_dialog_.is_null();
}

void BluetoothChooserAndroid::SetAdapterPresence(AdapterPresence presence) {
  if (java_dialog_.is_null()) {
    return;
  }

  JNIEnv* env = AttachCurrentThread();
  switch (presence) {
    case AdapterPresence::POWERED_OFF:
      Java_BluetoothChooserDialog_notifyAdapterTurnedOff(env, java_dialog_);
      break;
    case AdapterPresence::POWERED_ON:
      Java_BluetoothChooserDialog_notifyAdapterTurnedOn(env, java_dialog_);
      break;
    case AdapterPresence::UNAUTHORIZED:
      Java_BluetoothChooserDialog_notifyAdapterUnauthorized(env, java_dialog_);
      break;
    default:
      NOTREACHED();
  }
}

void BluetoothChooserAndroid::ShowDiscoveryState(DiscoveryState state) {
  if (java_dialog_.is_null()) {
    return;
  }

  // These constants are used in BluetoothChooserDialog.notifyDiscoveryState.
  int java_state = -1;
  switch (state) {
    case DiscoveryState::FAILED_TO_START:
      java_state = 0;
      break;
    case DiscoveryState::DISCOVERING:
      java_state = 1;
      break;
    case DiscoveryState::IDLE:
      java_state = 2;
      break;
  }
  Java_BluetoothChooserDialog_notifyDiscoveryState(AttachCurrentThread(),
                                                   java_dialog_, java_state);
}

void BluetoothChooserAndroid::AddOrUpdateDevice(
    const std::string& device_id,
    bool should_update_name,
    const std::u16string& device_name,
    bool is_gatt_connected,
    bool is_paired,
    int signal_strength_level) {
  if (java_dialog_.is_null()) {
    return;
  }

  Java_BluetoothChooserDialog_addOrUpdateDevice(
      AttachCurrentThread(), java_dialog_, device_id,
      device::ContainStringForDisplay(device_name), is_gatt_connected,
      signal_strength_level);
}

void BluetoothChooserAndroid::OnDialogFinished(
    content::BluetoothChooserEvent event,
    const std::string& device_id) {
  switch (event) {
    case content::BluetoothChooserEvent::DENIED_PERMISSION:
    case content::BluetoothChooserEvent::CANCELLED:
      event_handler_.Run(event, "");
      return;
    case content::BluetoothChooserEvent::SELECTED:
      event_handler_.Run(event, device_id);
      return;
    default:
      NOTREACHED();
  }
}

void BluetoothChooserAndroid::RestartSearch() {
  event_handler_.Run(content::BluetoothChooserEvent::RESCAN, "");
}

void BluetoothChooserAndroid::RestartSearch(JNIEnv*) {
  RestartSearch();
}

void BluetoothChooserAndroid::ShowBluetoothOverviewLink() {
  OpenHelpLink(content::BluetoothChooserEvent::SHOW_OVERVIEW_HELP);
}

void BluetoothChooserAndroid::ShowBluetoothAdapterOffLink() {
  OpenHelpLink(content::BluetoothChooserEvent::SHOW_ADAPTER_OFF_HELP);
}

void BluetoothChooserAndroid::ShowNeedLocationPermissionLink() {
  OpenHelpLink(content::BluetoothChooserEvent::SHOW_NEED_LOCATION_HELP);
}

// static
std::unique_ptr<BluetoothChooserAndroid>
BluetoothChooserAndroid::CreateForTesting(
    content::RenderFrameHost* frame,
    const EventHandler& event_handler,
    std::unique_ptr<BluetoothChooserAndroidDelegate> delegate,
    CreateJavaDialogCallback create_java_dialog_callback) {
  // Using `new` to access a non-public constructor.
  return base::WrapUnique(
      new BluetoothChooserAndroid(frame, event_handler, std::move(delegate),
                                  std::move(create_java_dialog_callback)));
}

void BluetoothChooserAndroid::OpenHelpLink(
    content::BluetoothChooserEvent event) {
  base::WeakPtr<BluetoothChooserAndroid> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  web_contents_->OpenURL(
      content::OpenURLParams::CreateBrowserInitiated(
          GURL(kChooserBluetoothOverviewURL),
          ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui::PAGE_TRANSITION_AUTO_TOPLEVEL),
      /*navigation_handle_callback=*/{});
  // `OpenURL()` may synchronously navigate or close `web_contents_`,
  // destroying `this`.
  if (!weak_this) {
    return;
  }
  event_handler_.Run(event, "");
}

}  // namespace permissions

DEFINE_JNI(BluetoothChooserDialog)
