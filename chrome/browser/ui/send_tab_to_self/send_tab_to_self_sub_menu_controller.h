// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_SEND_TAB_TO_SELF_SEND_TAB_TO_SELF_SUB_MENU_CONTROLLER_H_
#define CHROME_BROWSER_UI_SEND_TAB_TO_SELF_SEND_TAB_TO_SELF_SUB_MENU_CONTROLLER_H_

#include <cstddef>
#include <memory>
#include <vector>

#include "components/send_tab_to_self/entry_point_display_reason.h"
#include "components/send_tab_to_self/metrics_util.h"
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

// Decides whether a Send Tab to Self submenu is offered for a tab and
// snapshots the target devices it lists, so that every desktop menu showing
// the submenu applies the same rules.
class SendTabToSelfSubMenuController {
 public:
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

 private:
  SendTabToSelfSubMenuController(EntryPointDisplayReason display_reason,
                                 std::vector<syncer::RemoteDeviceInfo> devices);

  const EntryPointDisplayReason display_reason_;
  const std::vector<syncer::RemoteDeviceInfo> devices_;
};

}  // namespace send_tab_to_self

#endif  // CHROME_BROWSER_UI_SEND_TAB_TO_SELF_SEND_TAB_TO_SELF_SUB_MENU_CONTROLLER_H_
