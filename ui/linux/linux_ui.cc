// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/linux/linux_ui.h"

#include <cstdio>
#include <utility>

#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/no_destructor.h"
#include "ui/linux/cursor_theme_manager_observer.h"
#include "ui/linux/linux_ui_getter.h"
#include "ui/linux/primary_paste_pref_observer.h"
#include "ui/linux/window_button_order_observer.h"

namespace ui {

namespace {

LinuxUi* g_linux_ui = nullptr;
bool g_has_portal_window_button_order = false;

base::RepeatingClosureList& GetAnimationsEnabledCallbackList() {
  static base::NoDestructor<base::RepeatingClosureList> s_callbacks;
  return *s_callbacks;
}

base::ObserverList<WindowButtonOrderObserver>::Unchecked&
GetWindowButtonOrderObservers() {
  static base::NoDestructor<
      base::ObserverList<WindowButtonOrderObserver>::Unchecked>
      s_observers;
  return *s_observers;
}

}  // namespace

// static
LinuxUi* LinuxUi::SetInstance(LinuxUi* instance) {
  LinuxUi* old_instance = std::exchange(g_linux_ui, instance);
  if (old_instance != instance) {
    GetAnimationsEnabledCallbackList().Notify();
  }
  return old_instance;
}

// static
base::CallbackListSubscription LinuxUi::RegisterAnimationsEnabledCallback(
    base::RepeatingClosure callback) {
  return GetAnimationsEnabledCallbackList().Add(std::move(callback));
}

// static
LinuxUi* LinuxUi::instance() {
  return g_linux_ui;
}

LinuxUi::LinuxUi() = default;

LinuxUi::~LinuxUi() = default;

LinuxUi::CmdLineArgs::CmdLineArgs() = default;

LinuxUi::CmdLineArgs::CmdLineArgs(CmdLineArgs&&) = default;

LinuxUi::CmdLineArgs& LinuxUi::CmdLineArgs::operator=(CmdLineArgs&&) = default;

LinuxUi::CmdLineArgs::~CmdLineArgs() = default;

void LinuxUi::AddDeviceScaleFactorObserver(
    DeviceScaleFactorObserver* observer) {
  device_scale_factor_observer_list_.AddObserver(observer);
}

void LinuxUi::RemoveDeviceScaleFactorObserver(
    DeviceScaleFactorObserver* observer) {
  device_scale_factor_observer_list_.RemoveObserver(observer);
}

void LinuxUi::AddCursorThemeObserver(CursorThemeManagerObserver* observer) {
  cursor_theme_observer_list_.AddObserver(observer);
  std::string name = GetCursorThemeName();
  if (!name.empty()) {
    observer->OnCursorThemeNameChanged(name);
  }
  int size = GetCursorThemeSize();
  if (size) {
    observer->OnCursorThemeSizeChanged(size);
  }
}

void LinuxUi::RemoveCursorThemeObserver(CursorThemeManagerObserver* observer) {
  cursor_theme_observer_list_.RemoveObserver(observer);
}

void LinuxUi::AddPrimaryPastePrefObserver(PrimaryPastePrefObserver* observer) {
  primary_paste_observer_list_.AddObserver(observer);
}

void LinuxUi::RemovePrimaryPastePrefObserver(
    PrimaryPastePrefObserver* observer) {
  primary_paste_observer_list_.RemoveObserver(observer);
}

void LinuxUi::AddWindowButtonOrderObserver(
    WindowButtonOrderObserver* observer) {
  GetWindowButtonOrderObservers().AddObserver(observer);
}

void LinuxUi::RemoveWindowButtonOrderObserver(
    WindowButtonOrderObserver* observer) {
  GetWindowButtonOrderObservers().RemoveObserver(observer);
}

// static
void LinuxUi::NotifyWindowButtonOrderChanged() {
  GetWindowButtonOrderObservers().Notify(
      &WindowButtonOrderObserver::OnWindowButtonOrderingChange);
}

// static
void LinuxUi::SetHasPortalWindowButtonOrder(bool has_portal_order) {
  g_has_portal_window_button_order = has_portal_order;
}

// static
bool LinuxUi::HasPortalWindowButtonOrder() {
  return g_has_portal_window_button_order;
}

void LinuxUi::NotifyAnimationsEnabledChanged() {
  GetAnimationsEnabledCallbackList().Notify();
}

void LinuxUi::SetPortalReducedMotion(bool reduced_motion) {
  if (portal_reduced_motion_ == reduced_motion) {
    return;
  }
  portal_reduced_motion_ = reduced_motion;
  NotifyAnimationsEnabledChanged();
}

LinuxUi::FontSettings LinuxUi::GetDefaultFontDescription() {
  if (!default_font_settings_.has_value()) {
    InitializeFontSettings();
  }
  return *default_font_settings_;
}

base::CallbackListSubscription LinuxUi::RegisterDefaultFontChangedCallback(
    base::RepeatingClosure callback) {
  return default_font_changed_callbacks_.Add(std::move(callback));
}

bool LinuxUi::UpdateDefaultFont() {
  std::optional<FontSettings> old_settings =
      std::exchange(default_font_settings_, std::nullopt);
  // Nothing has used the old font yet, so there is nothing to update.
  if (!old_settings.has_value()) {
    return false;
  }
  if (GetDefaultFontDescription() == *old_settings) {
    return false;
  }
  default_font_changed_callbacks_.Notify();
  return true;
}

// static
LinuxUi::CmdLineArgs LinuxUi::CopyCmdLine(
    const base::CommandLine& command_line) {
  const auto& argv = command_line.argv();
  size_t args_chars = 0;
  for (const auto& arg : argv) {
    args_chars += arg.size() + 1;
  }

  CmdLineArgs cmd_line;
  cmd_line.args = std::vector<char>(args_chars);
  base::span<char> dst = cmd_line.args;
  for (const auto& arg : argv) {
    cmd_line.argv.push_back(dst.data());
    base::span<const char> src_span(arg);
    dst.copy_prefix_from(src_span);
    dst[src_span.size()] = '\0';
    dst.take_first(src_span.size() + 1);
  }
  cmd_line.argc = cmd_line.argv.size();

  return cmd_line;
}

void LinuxUi::SetShutdownCb(base::OnceClosure shutdown_cb) {}

LinuxUiTheme::LinuxUiTheme() = default;

LinuxUiTheme::~LinuxUiTheme() = default;

// static
LinuxUiTheme* LinuxUiTheme::GetForWindow(aura::Window* window) {
  if (auto* getter = LinuxUiGetter::instance()) {
    return getter->GetForWindow(window);
  }
  return nullptr;
}

// static
LinuxUiTheme* LinuxUiTheme::GetDefault() {
  return GetForWindow(nullptr);
}

}  // namespace ui
