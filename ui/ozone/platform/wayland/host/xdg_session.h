// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_OZONE_PLATFORM_WAYLAND_HOST_XDG_SESSION_H_
#define UI_OZONE_PLATFORM_WAYLAND_HOST_XDG_SESSION_H_

#include <vector>

#include "base/containers/flat_set.h"
#include "base/memory/raw_ref.h"
#include "base/observer_list.h"
#include "base/scoped_observation.h"
#include "ui/ozone/platform/wayland/common/wayland_object.h"
#include "ui/ozone/platform/wayland/host/wayland_window_manager.h"
#include "ui/ozone/platform/wayland/host/wayland_window_observer.h"

namespace ui {

class WaylandToplevelWindow;
class XdgSessionManager;
class XdgToplevelSession;

class XdgSession final : public WaylandWindowObserver {
 public:
  enum class Action {
    kRestore,
    kAdd,
  };

  enum class State {
    kPending,
    kCreated,
    kRestored,
    kInert,
  };

  class Observer : public base::CheckedObserver {
   public:
    virtual void OnSessionDestroying() = 0;

   protected:
    ~Observer() override = default;
  };

  XdgSession(struct xdg_session_v1* session,
             XdgSessionManager* manager,
             const std::string& requested_id = {});
  XdgSession(struct xx_session_v1* session,
             XdgSessionManager* manager,
             const std::string& requested_id = {});
  XdgSession(const XdgSession&) = delete;
  XdgSession& operator=(const XdgSession&) = delete;
  ~XdgSession() final;

  State state() const { return state_; }
  std::string id() const { return id_; }

  // Associates a restored previous session with this fresh session. Restore
  // requests (Action::kRestore) are routed to `restore_session`, while new
  // toplevels (Action::kAdd) are added to this fresh session. On clean
  // shutdown, `restore_session` is removed from compositor storage.
  void SetRestoreSession(std::unique_ptr<XdgSession> restore_session);
  XdgSession* restore_session() const { return restore_session_.get(); }
  void ClearRestoreSession();

  // Removes this session from compositor persistent storage.
  void Remove();

  std::unique_ptr<XdgToplevelSession> TrackToplevel(
      WaylandToplevelWindow* toplevel,
      int32_t toplevel_id,
      Action action);
  void RemoveToplevel(int32_t toplevel_id);
  void RemoveToplevel(std::unique_ptr<XdgToplevelSession> toplevel_session,
                      int32_t toplevel_id);

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

 private:
  // WaylandWindowObserver:
  void OnWindowRemovedFromSession(WaylandWindow* window) final;

  XdgSession(XdgSessionManager* manager, const std::string& requested_id);

  // xdg_session_v1_listener and xx_session_v1_listener callbacks:
  template <typename T>
  static void OnCreated(void* data, T* session, const char* id);
  template <typename T>
  static void OnRestored(void* data, T* session);
  template <typename T>
  static void OnReplaced(void* data, T* session);

  // Exactly one of these is set.
  wl::Object<xdg_session_v1> session_;
  wl::Object<xx_session_v1> xx_session_;
  State state_ = State::kPending;
  std::string id_;

  // Toplevel names added or restored in this session and not removed since.
  // The compositor rejects adding or restoring such a name again.
  base::flat_set<int32_t> names_in_use_;

  // Previous session restored at startup, used only for Action::kRestore and
  // removed on clean shutdown.
  std::unique_ptr<XdgSession> restore_session_;

  std::vector<std::unique_ptr<WaylandWindow>> pending_removals_;
  base::ScopedObservation<WaylandWindowManager, WaylandWindowObserver>
      removal_observer_{this};

  // XdgSessionManager instance is guaranteed to outlive sessions and sessions
  // are always owned by a session manager, so it's safe to store this as a
  // reference rather than a pointer.
  const raw_ref<XdgSessionManager> manager_;

  base::ObserverList<Observer> observers_;
};

class XdgToplevelSession {
 public:
  XdgToplevelSession(wl::Object<xdg_toplevel_session_v1> session,
                     bool is_restored);
  XdgToplevelSession(wl::Object<xx_toplevel_session_v1> session,
                     bool is_restored);
  ~XdgToplevelSession();

  XdgToplevelSession(const XdgToplevelSession&) = delete;
  XdgToplevelSession& operator=(const XdgToplevelSession&) = delete;

  bool is_restored() const { return is_restored_; }
  void Remove();

 private:
  // Exactly one of these is set.
  wl::Object<xdg_toplevel_session_v1> toplevel_session_;
  wl::Object<xx_toplevel_session_v1> xx_toplevel_session_;
  const bool is_restored_;
};

}  // namespace ui

#endif  // UI_OZONE_PLATFORM_WAYLAND_HOST_XDG_SESSION_H_
