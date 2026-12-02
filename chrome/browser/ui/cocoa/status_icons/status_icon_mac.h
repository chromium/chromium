// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_COCOA_STATUS_ICONS_STATUS_ICON_MAC_H_
#define CHROME_BROWSER_UI_COCOA_STATUS_ICONS_STATUS_ICON_MAC_H_

#import <Cocoa/Cocoa.h>

#include <optional>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/status_icons/desktop_notification_balloon.h"
#include "chrome/browser/status_icons/status_icon.h"
#include "chrome/browser/status_icons/status_tray.h"

@class MenuControllerCocoa;
@class NSStatusItem;
@class StatusItemController;

class StatusIconMac : public StatusIcon, public StatusIconMenuModel::Observer {
 public:
  StatusIconMac();

  StatusIconMac(const StatusIconMac&) = delete;
  StatusIconMac& operator=(const StatusIconMac&) = delete;

  ~StatusIconMac() override;

  // Overridden from StatusIcon.
  void SetImage(const gfx::ImageSkia& image) override;
  void SetToolTip(const std::u16string& tool_tip) override;
  void DisplayBalloon(const gfx::ImageSkia& icon,
                      const std::u16string& title,
                      const std::u16string& contents,
                      const message_center::NotifierId& notifier_id) override;
  void SetOpenMenuWithSecondaryClick(
      bool open_menu_with_secondary_click) override;
  void SetImageTemplate(bool is_template) override;
  void SetVisible(bool visible);

  // StatusIconMenuModel::Observer overrides:
  void OnMenuStateChanged() override;

  bool HasStatusIconMenu();

  bool open_menu_with_secondary_click() {
    return open_menu_with_secondary_click_;
  }

  // Returns true when `open_menu_with_secondary_click_` should keep
  // `item_.menu` unset and build/open the menu lazily on secondary click.
  // Used on macOS 27+ where `NSSceneStatusItem` bypasses
  // `-[NSStatusBarButton mouseDown:]` when `item_.menu` is populated
  // (b/592288911).
  bool ShouldUseLazySecondaryClickMenu() const;

  // Builds `menu_` from `menu_model_`, pops it open via the status item button,
  // and clears `item_.menu` afterward. Used when
  // `ShouldUseLazySecondaryClickMenu()` is true.
  void CreateAndOpenMenu();

  // Posts a deferred `menu_` rebuild if a model state change arrived while
  // `menu_` was open.
  void OnMenuDidEndTracking();

  // Runs `open_menu_for_testing_` and returns true if a test intercepted
  // opening `item_.menu`.
  bool MaybeRunOpenMenuForTesting();

  NSStatusItem* GetItemForTesting() { return item(); }
  void SetOpenMenuForTesting(base::RepeatingClosure callback);
  void SetLazySecondaryClickMenuForTesting(bool use_lazy);

 protected:
  // Overridden from StatusIcon.
  void UpdatePlatformContextMenu(StatusIconMenuModel* model) override;

 private:
  void CreateMenu(ui::MenuModel* model);
  void FlushDeferredMenuRebuild();
  void UpdateSecondaryClickMode(bool was_lazy);

  // Getter for item_ that allows lazy initialization.
  NSStatusItem* item();
  NSStatusItem* __strong item_;

  // Notification balloon.
  DesktopNotificationBalloon notification_;

  // Status menu attached to `item_` when created by
  // `UpdatePlatformContextMenu` (or lazily by `CreateAndOpenMenu`).
  MenuControllerCocoa* __strong menu_;

  // Boolean which determines whether the menu should be opened with secondary
  // clicks. When true, plain left clicks dispatch a click event even if a menu
  // exists, while right clicks and control-clicks open the menu. On macOS <= 26
  // `item_.menu` stays populated so VoiceOver (AXPress) and Ctrl+F8 status menu
  // navigation open the menu natively; on macOS 27+ `item_.menu` stays nil so
  // plain left clicks are not intercepted by `NSSceneStatusItem` (b/592288911).
  bool open_menu_with_secondary_click_ = false;

  // Set when `OnMenuStateChanged` fires while `menu_` is actively tracking, so
  // `menu_` is rebuilt once tracking finishes instead of cancelling the open
  // menu.
  bool menu_needs_rebuild_ = false;

  // Not owned; cleared in `UpdatePlatformContextMenu(nullptr)`.
  raw_ptr<StatusIconMenuModel> menu_model_ = nullptr;

  std::optional<bool> lazy_secondary_click_menu_for_testing_;
  base::RepeatingClosure open_menu_for_testing_;

  base::ScopedObservation<StatusIconMenuModel, StatusIconMenuModel::Observer>
      observation_{this};

  base::WeakPtrFactory<StatusIconMac> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_COCOA_STATUS_ICONS_STATUS_ICON_MAC_H_
