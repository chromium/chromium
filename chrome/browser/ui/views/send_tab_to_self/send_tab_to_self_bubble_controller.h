// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_SEND_TAB_TO_SELF_SEND_TAB_TO_SELF_BUBBLE_CONTROLLER_H_
#define CHROME_BROWSER_UI_VIEWS_SEND_TAB_TO_SELF_SEND_TAB_TO_SELF_BUBBLE_CONTROLLER_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/ui/views/toolbar/pinned_toolbar_actions.h"
#include "components/send_tab_to_self/entry_point_display_reason.h"
#include "components/send_tab_to_self/metrics_util.h"
#include "components/sync_device_info/device_info.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "ui/views/widget/widget_observer.h"

class BrowserWindowInterface;
class LocationBarBubbleDelegateView;
class Profile;

namespace actions {
class ActionItem;
}

namespace views {
class BubbleAnchor;
class Widget;
}

namespace content {
class WebContents;
}  // namespace content

namespace ui {
class Event;
}  // namespace ui

namespace syncer {
struct RemoteDeviceInfo;
}  // namespace syncer

namespace send_tab_to_self {

class TargetDeviceListWaiter;

class SendTabToSelfBubbleController
    : public content::WebContentsUserData<SendTabToSelfBubbleController>,
      public content::WebContentsObserver,
      public views::WidgetObserver {
 public:
  SendTabToSelfBubbleController(const SendTabToSelfBubbleController&) = delete;
  SendTabToSelfBubbleController& operator=(
      const SendTabToSelfBubbleController&) = delete;

  ~SendTabToSelfBubbleController() override;

  // Hides send tab to self bubble.
  void HideBubble();
  // Displays send tab to self bubble.
  void ShowBubble(ShareEntryPoint entry_point);

  bool IsBubbleShown() const;

  // Returns nullptr if no bubble is currently shown.
  LocationBarBubbleDelegateView* send_tab_to_self_bubble_view() const;
  // Returns the list of valid target devices, sorted by recency.
  virtual std::vector<syncer::RemoteDeviceInfo> GetValidDevices();

  // Handles the action when the user clicks on one valid device. Sends tab to
  // the target device; `form_factor` is the target device's form factor used
  // to display the confirmation toast.
  // Virtual for testing.
  virtual void OnDeviceSelected(const std::string& target_device_guid,
                                const std::string& device_name,
                                syncer::DeviceInfo::FormFactor form_factor);

  // Handler for when user clicks the link to manage their available devices.
  void OnManageDevicesClicked(const ui::Event& event);

  std::optional<ShareEntryPoint> entry_point() const { return entry_point_; }

  base::WeakPtr<SendTabToSelfBubbleController> AsWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 protected:
  explicit SendTabToSelfBubbleController(content::WebContents* web_contents);

 private:
  friend class content::WebContentsUserData<SendTabToSelfBubbleController>;

  Profile* GetProfile();
  BrowserWindowInterface* FindBrowser();
  virtual std::optional<EntryPointDisplayReason> GetEntryPointDisplayReason();

  // Prepares the anchor and initiates showing the bubble for a specific reason.
  void ShowBubbleImpl(EntryPointDisplayReason reason);

  // Callback for `AvatarToolbarButtonInterface::RunWhenVisible()` that shows
  // the promo bubble anchored to the avatar pill once visible.
  void ShowBubbleWithAvatarAnchor(EntryPointDisplayReason requested_reason,
                                  base::WeakPtr<BrowserWindowInterface> browser,
                                  views::BubbleAnchor anchor,
                                  base::ScopedClosureRunner keep_visible);

  // Callback for GetBubbleAnchorAsync() that creates and shows the bubble once
  // the anchor is ready.
  void ShowBubbleWithAnchor(EntryPointDisplayReason reason,
                            base::WeakPtr<BrowserWindowInterface> browser,
                            BubbleAnchorResult anchor);

  // content::WebContentsObserver:
  void PrimaryPageChanged(content::Page& page) override;
  void OnVisibilityChanged(content::Visibility visibility) override;

  // views::WidgetObserver:
  void OnWidgetDestroying(views::Widget* widget) override;

  bool ShouldShowNoTargetDeviceQrBubble(EntryPointDisplayReason reason,
                                        BrowserWindowInterface* browser);
  void OnQrBubbleClosed();

  void ShowBubbleWhenTargetDeviceListReady();

  void StartWaitingForTargetDeviceList();

  // Weak reference. Will be nullptr if no bubble is currently shown.
  raw_ptr<LocationBarBubbleDelegateView> send_tab_to_self_bubble_view_ =
      nullptr;
  // True if the currently shown bubble was opened via the avatar-pill promo
  // path (including windows without a visible avatar button where the bubble
  // falls back to the toolbar or floats in the browser window), so it neither
  // ephemerally popped out `kActionSendTabToSelf` nor closes on same-tab
  // navigations.
  bool is_bubble_anchored_to_avatar_pill_ = false;
  // Keeps the avatar toolbar button popped out while a promo bubble is
  // anchored to it.
  base::ScopedClosureRunner keep_avatar_anchor_visible_;
  // True if the cross-device sign-in QR code bubble is currently shown.
  bool is_qr_bubble_showing_ = false;

  std::optional<ShareEntryPoint> entry_point_;

  raw_ptr<actions::ActionItem> send_tab_to_self_action_item_ = nullptr;

  base::ScopedObservation<views::Widget, views::WidgetObserver>
      widget_observation_{this};

  // Non-null while waiting for the target device list to be ready after
  // sign-in.
  std::unique_ptr<TargetDeviceListWaiter> target_device_list_waiter_;

  // General weak pointers (used by `AsWeakPtr()`, post-signin promo callbacks,
  // and `OnQrBubbleClosed()`) that must outlive `HideBubble()`.
  base::WeakPtrFactory<SendTabToSelfBubbleController> weak_ptr_factory_{this};
  // Dedicated exclusively to `AvatarToolbarButtonInterface::RunWhenVisible()`
  // callbacks: `HasWeakPtrs()` indicates an avatar-anchor request is in flight,
  // and `HideBubble()` invalidates this factory without breaking `AsWeakPtr()`.
  base::WeakPtrFactory<SendTabToSelfBubbleController>
      avatar_anchor_weak_ptr_factory_{this};

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

}  // namespace send_tab_to_self

#endif  // CHROME_BROWSER_UI_VIEWS_SEND_TAB_TO_SELF_SEND_TAB_TO_SELF_BUBBLE_CONTROLLER_H_
