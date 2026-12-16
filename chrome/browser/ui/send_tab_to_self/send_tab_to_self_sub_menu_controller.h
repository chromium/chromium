// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_SEND_TAB_TO_SELF_SEND_TAB_TO_SELF_SUB_MENU_CONTROLLER_H_
#define CHROME_BROWSER_UI_SEND_TAB_TO_SELF_SEND_TAB_TO_SELF_SUB_MENU_CONTROLLER_H_

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "components/send_tab_to_self/entry_point_display_reason.h"
#include "components/send_tab_to_self/metrics_util.h"
#include "ui/base/models/image_model.h"
#include "url/gurl.h"

namespace content {
class WebContents;
}  // namespace content

namespace syncer {
struct RemoteDeviceInfo;
}  // namespace syncer

namespace send_tab_to_self {

// The maximum number of target devices listed in a Send Tab to Self submenu.
inline constexpr size_t kMaxDevices = 5;

// Decides whether a Send Tab to Self submenu is offered for a tab, snapshots
// the target devices it lists and describes its items, so that every desktop
// menu showing the submenu applies the same rules.
class SendTabToSelfSubMenuController {
 public:
  // A row of the submenu.
  struct Item {
    enum class Type {
      // Promo title.
      kHeader,
      // Opens the sign-in promo.
      kSignIn,
      // Sends to a target device.
      kDevice,
      kSeparator,
      // Opens the device management page.
      kManageDevices,
    };

    Item(Type type, std::u16string label, ui::ImageModel icon);
    Item(const Item&);
    Item& operator=(const Item&);
    Item(Item&&) noexcept;
    Item& operator=(Item&&) noexcept;
    ~Item();

    Type type;
    // Display text.
    std::u16string label;
    // Menu-sized leading icon, empty for `kHeader` and `kSeparator`. Each menu
    // decides which rows show it.
    ui::ImageModel icon;
  };

  // Returns nullptr if the submenu should not be shown for `web_contents` at
  // `entry_point`. `web_contents` may be null, in which case nullptr is
  // returned, and is not retained by the returned controller. A valid
  // `target_url` (e.g. a link) is checked instead of the tab's committed URL.
  static std::unique_ptr<SendTabToSelfSubMenuController> MaybeCreateForTab(
      content::WebContents* web_contents,
      ShareEntryPoint entry_point,
      const GURL& target_url = GURL());

  SendTabToSelfSubMenuController(const SendTabToSelfSubMenuController&) =
      delete;
  SendTabToSelfSubMenuController& operator=(
      const SendTabToSelfSubMenuController&) = delete;
  ~SendTabToSelfSubMenuController();

  EntryPointDisplayReason display_reason() const { return display_reason_; }

  // Target devices, capped at `kMaxDevices`. Non-empty if and only if
  // `display_reason()` is `EntryPointDisplayReason::kOfferFeature`.
  const std::vector<syncer::RemoteDeviceInfo>& devices() const {
    return devices_;
  }

  // Device items come first, in `devices()` order.
  const std::vector<Item>& items() const { return items_; }

 private:
  SendTabToSelfSubMenuController(EntryPointDisplayReason display_reason,
                                 std::vector<syncer::RemoteDeviceInfo> devices,
                                 ShareEntryPoint entry_point);

  const EntryPointDisplayReason display_reason_;
  const std::vector<syncer::RemoteDeviceInfo> devices_;
  const std::vector<Item> items_;
};

}  // namespace send_tab_to_self

#endif  // CHROME_BROWSER_UI_SEND_TAB_TO_SELF_SEND_TAB_TO_SELF_SUB_MENU_CONTROLLER_H_
