// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_SEND_TAB_TO_SELF_SEND_TAB_TO_SELF_SUB_MENU_CONTROLLER_H_
#define CHROME_BROWSER_UI_SEND_TAB_TO_SELF_SEND_TAB_TO_SELF_SUB_MENU_CONTROLLER_H_

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "components/send_tab_to_self/entry_point_display_reason.h"
#include "components/send_tab_to_self/metrics_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"
#include "url/gurl.h"

class Profile;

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
// the target devices it lists, describes its items and runs their actions, so
// that every desktop menu showing the submenu applies the same rules.
class SendTabToSelfSubMenuController {
 public:
  using OpenManageDevicesPageCallback =
      base::RepeatingCallback<void(Profile*, ui::mojom::WindowOpenDisposition)>;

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

  // Single-tab flow. Returns nullptr if the submenu should not be shown for
  // `web_contents` at `entry_point`. `web_contents` may be null, in which case
  // nullptr is returned, and the returned controller only keeps a weak pointer
  // to it. A valid `target_url` (e.g. a link) is checked and sent instead of
  // the tab's committed URL, and a non-empty `target_title` (e.g. the link
  // text) is sent instead of the tab's title.
  static std::unique_ptr<SendTabToSelfSubMenuController> MaybeCreateForTab(
      content::WebContents* web_contents,
      ShareEntryPoint entry_point,
      const GURL& target_url = GURL(),
      const std::string& target_title = std::string());

  // Multi-tab flow (e.g. the tab strip context menu for several selected tabs).
  // Eligibility is checked for `primary_web_contents`, and every tab in
  // `web_contents_list` is sent with its own URL and title. Returns nullptr if
  // the submenu should not be shown or `primary_web_contents` is null. Null
  // entries in `web_contents_list` are skipped, and the returned controller
  // only keeps weak pointers to the tabs.
  static std::unique_ptr<SendTabToSelfSubMenuController>
  MaybeCreateForMultipleTabs(
      content::WebContents* primary_web_contents,
      base::span<content::WebContents* const> web_contents_list,
      ShareEntryPoint entry_point);

  SendTabToSelfSubMenuController(const SendTabToSelfSubMenuController&) =
      delete;
  SendTabToSelfSubMenuController& operator=(
      const SendTabToSelfSubMenuController&) = delete;
  ~SendTabToSelfSubMenuController();

  // Device items come first, in target device order.
  const std::vector<Item>& items() const { return items_; }

  // Runs the action of `items()[index]`. `index` must be less than
  // `items().size()`. `disposition` only applies to `kManageDevices`, where
  // `kCurrentTab` and `kUnknown` open a new foreground tab. Does nothing for
  // non-interactive items or once the primary tab is closed.
  void ExecuteItem(size_t index, ui::mojom::WindowOpenDisposition disposition);

  // Records the target device count when a device list is shown.
  void OnSubmenuWillShow();

  base::WeakPtr<SendTabToSelfSubMenuController> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  void SetOpenManageDevicesPageCallbackForTesting(
      OpenManageDevicesPageCallback callback);

 private:
  static std::unique_ptr<SendTabToSelfSubMenuController> MaybeCreate(
      content::WebContents* primary_web_contents,
      base::span<content::WebContents* const> web_contents_list,
      ShareEntryPoint entry_point,
      const GURL& target_url,
      const std::string& target_title);

  SendTabToSelfSubMenuController(
      content::WebContents* primary_web_contents,
      base::span<content::WebContents* const> web_contents_list,
      EntryPointDisplayReason display_reason,
      std::vector<syncer::RemoteDeviceInfo> devices,
      ShareEntryPoint entry_point,
      const GURL& target_url,
      const std::string& target_title);

  // Sends every tab of `web_contents_list_` that is still open to `device`.
  void SendToDevice(const syncer::RemoteDeviceInfo& device);

  const base::WeakPtr<content::WebContents> primary_web_contents_;
  const std::vector<base::WeakPtr<content::WebContents>> web_contents_list_;
  const EntryPointDisplayReason display_reason_;
  const std::vector<syncer::RemoteDeviceInfo> devices_;
  const ShareEntryPoint entry_point_;
  const GURL target_url_;
  const std::string target_title_;
  const std::vector<Item> items_;
  OpenManageDevicesPageCallback open_manage_devices_page_callback_;
  base::WeakPtrFactory<SendTabToSelfSubMenuController> weak_ptr_factory_{this};
};

}  // namespace send_tab_to_self

#endif  // CHROME_BROWSER_UI_SEND_TAB_TO_SELF_SEND_TAB_TO_SELF_SUB_MENU_CONTROLLER_H_
