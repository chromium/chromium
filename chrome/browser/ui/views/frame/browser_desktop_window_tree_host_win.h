// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_FRAME_BROWSER_DESKTOP_WINDOW_TREE_HOST_WIN_H_
#define CHROME_BROWSER_UI_VIEWS_FRAME_BROWSER_DESKTOP_WINDOW_TREE_HOST_WIN_H_

#include <shobjidl.h>

#include <wrl/client.h>

#include <memory>
#include <string>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/task/sequenced_task_runner.h"
#include "base/win/scoped_gdi_object.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/ui/views/frame/browser_desktop_window_tree_host.h"
#include "components/prefs/pref_change_registrar.h"
#include "ui/base/mojom/window_show_state.mojom-forward.h"
#include "ui/views/widget/desktop_aura/desktop_window_tree_host_win.h"

class BrowserWidget;
class BrowserView;
class BrowserWindowPropertyManager;
class VirtualDesktopHelper;

namespace tabs {
class VerticalTabStripStateController;
}  // namespace tabs

namespace views {
class DesktopNativeWidgetAura;
class NativeMenuWin;
}  // namespace views

class BrowserDesktopWindowTreeHostWin
    : public BrowserDesktopWindowTreeHost,
      public views::DesktopWindowTreeHostWin,
      public ProfileAttributesStorage::Observer,
      public agents::AgentService::Observer {
 public:
  BrowserDesktopWindowTreeHostWin(
      views::internal::NativeWidgetDelegate* native_widget_delegate,
      views::DesktopNativeWidgetAura* desktop_native_widget_aura,
      BrowserView* browser_view,
      BrowserWidget* browser_widget);
  BrowserDesktopWindowTreeHostWin(const BrowserDesktopWindowTreeHostWin&) =
      delete;
  BrowserDesktopWindowTreeHostWin& operator=(
      const BrowserDesktopWindowTreeHostWin&) = delete;
  ~BrowserDesktopWindowTreeHostWin() override;

 private:
  views::NativeMenuWin* GetSystemMenu();

  // Overridden from BrowserDesktopWindowTreeHost:
  DesktopWindowTreeHost* AsDesktopWindowTreeHost() override;
  void ShowCustomSystemMenu(const gfx::Point& screen_point) override;
  bool UsesNativeSystemMenu() const override;

  // Overridden from DesktopWindowTreeHostWin:
  void Init(const views::Widget::InitParams& params) override;
  void Show(ui::mojom::WindowShowState show_state,
            const gfx::Rect& restore_bounds) override;
  std::string GetWorkspace() const override;
  int GetInitialShowState() const override;
  bool GetClientAreaInsets(gfx::Insets* insets,
                           int frame_thickness) const override;
  bool GetDwmFrameInsetsInPixels(gfx::Insets* insets) const override;
  void HandleCreate() override;
  void HandleDestroying() override;
  void HandleMenuLoop(bool in_menu_loop) override;
  bool PreHandleMSG(UINT message,
                    WPARAM w_param,
                    LPARAM l_param,
                    LRESULT* result) override;
  void PostHandleMSG(UINT message, WPARAM w_param, LPARAM l_param) override;
  views::FrameMode GetFrameMode() const override;
  bool ShouldUseNativeFrame() const override;
  bool ShouldWindowContentsBeTransparent() const override;
  void HandleWindowMinimizedOrRestored(bool restored) override;
  void ClientDestroyedWidget() override;

  // ProfileAttributesStorage::Observer:
  void OnProfileAvatarChanged(const base::FilePath& profile_path) override;
  void OnProfileAdded(const base::FilePath& profile_path) override;
  void OnProfileWasRemoved(const base::FilePath& profile_path,
                           const std::u16string& profile_name) override;

  // agents::AgentService::Observer:
  void OnAgentsChanged() override;

  void OnVerticalTabStripModeChanged(
      tabs::VerticalTabStripStateController* controller);

  // Invalidates the cached native system menu (deferring until any active menu
  // loop exits so Win32 never loses a tracked HMENU).
  void InvalidateSystemMenu();

  // Kicks off an asynchronous update of |workspace_|, and notifies
  // WindowTreeHost of its value.
  void UpdateWorkspace();

  void SetWindowIcon(bool badged);

  // Shows the custom Views system menu at the default location (top left).
  void ShowViewsSystemMenuAtDefaultLocation();

  raw_ptr<BrowserView> browser_view_;
  raw_ptr<BrowserWidget> browser_widget_;

  std::unique_ptr<BrowserWindowPropertyManager>
      browser_window_property_manager_;

  // The wrapped system menu itself.
  std::unique_ptr<views::NativeMenuWin> system_menu_;
  bool in_system_menu_loop_ = false;
  bool system_menu_dirty_ = false;

  // This is used to monitor when the window icon needs to be updated because
  // the icon badge has changed (e.g., avatar icon changed).
  base::ScopedObservation<ProfileAttributesStorage,
                          ProfileAttributesStorage::Observer>
      profile_observation_{this};
  base::ScopedObservation<agents::AgentService, agents::AgentService::Observer>
      agent_service_observation_{this};
  PrefChangeRegistrar pref_change_registrar_;
  base::CallbackListSubscription vertical_tab_strip_subscription_;
  base::CallbackListSubscription glic_enabling_subscription_;

  // The badged window icon, which this window created and owns. Empty while
  // the window shows the shared app icon, which must never be destroyed.
  base::win::ScopedGDIObject<HICON> badged_icon_;

  scoped_refptr<VirtualDesktopHelper> virtual_desktop_helper_;

  base::WeakPtrFactory<BrowserDesktopWindowTreeHostWin> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_FRAME_BROWSER_DESKTOP_WINDOW_TREE_HOST_WIN_H_
