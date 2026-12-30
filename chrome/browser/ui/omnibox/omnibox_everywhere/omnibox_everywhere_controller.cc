// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_controller.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/histogram_functions.h"
#include "base/task/single_thread_task_runner.h"
#include "build/build_config.h"
#include "chrome/browser/background/omnibox_everywhere/omnibox_everywhere_background_mode_manager.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/desktop_windows/desktop_window_service.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_prefs.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_taskbar_pin_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_ui_manager.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere_service_factory.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/profiles/profile_picker.h"
#include "chrome/common/chrome_switches.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/keep_alive_registry/scoped_keep_alive.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url_service.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/base_window.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_WIN)
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_shortcut_win.h"
#include "chrome/browser/win/taskbar_manager.h"
#endif  // BUILDFLAG(IS_WIN)

namespace omnibox_everywhere {

namespace {

void MarkNtpPromoCompleted(Profile* profile) {
  if (profile && profile->GetPrefs() &&
      profile->GetPrefs()->FindPreference(prefs::kNtpPromoCompleted)) {
    profile->GetPrefs()->SetBoolean(prefs::kNtpPromoCompleted, true);
  }
}

#if BUILDFLAG(IS_WIN)
void PinToTaskbarIfShortcutExists(base::OnceCallback<void(bool)> callback,
                                  bool shortcut_exists) {
  if (callback.IsCancelled()) {
    return;
  }
  // The shell only allows pinning an AUMI that has a Start Menu shortcut.
  if (!shortcut_exists) {
    std::move(callback).Run(false);
    return;
  }
  browser_util::PinAppToTaskbar(
      GetAppUserModelId(),
      browser_util::PinAppToTaskbarChannel::kOmniboxEverywhere,
      std::move(callback));
}
#endif  // BUILDFLAG(IS_WIN)

}  // namespace

OmniboxEverywhereController::OmniboxEverywhereController(
    OmniboxEverywhereUIManager::ContentsWrapperFactory contents_wrapper_factory,
    ui::GlobalAcceleratorListener* listener)
    : ui_manager_(std::make_unique<OmniboxEverywhereUIManager>(
          std::move(contents_wrapper_factory))),
      background_mode_manager_(
          std::make_unique<OmniboxEverywhereBackgroundModeManager>(
              base::BindRepeating(
                  &OmniboxEverywhereController::OnStatusIconClicked,
                  base::Unretained(this)),
              base::BindRepeating(&OmniboxEverywhereController::Close,
                                  base::Unretained(this)))),
      listener_(listener ? listener
                         : ui::GlobalAcceleratorListener::GetInstance()) {
  CHECK(base::FeatureList::IsEnabled(omnibox::kOmniboxEverywhere));
  if (base::FeatureList::IsEnabled(omnibox::kOmniboxEverywhereSmartChips)) {
    desktop_window_service_ = std::make_unique<DesktopWindowService>();
  }
  if (g_browser_process && g_browser_process->local_state()) {
    enabled_pref_member_.Init(
        prefs::kOmniboxEverywhereEnabled, g_browser_process->local_state(),
        base::BindRepeating(&OmniboxEverywhereController::OnEnabledPrefChanged,
                            base::Unretained(this)));
    hotkey_pref_member_.Init(
        prefs::kHotkeyEnabled, g_browser_process->local_state(),
        base::BindRepeating(
            &OmniboxEverywhereController::UpdateHotkeyRegistration,
            base::Unretained(this)));
    hotkey_string_pref_member_.Init(
        prefs::kOmniboxEverywhereHotkey, g_browser_process->local_state(),
        base::BindRepeating(
            &OmniboxEverywhereController::UpdateHotkeyRegistration,
            base::Unretained(this)));
    ClearUserDisabledBackgroundPrefsIfEnforced();
  }
  UpdateHotkeyRegistration();

  if (g_browser_process && g_browser_process->profile_manager()) {
    profile_manager_observation_.Observe(g_browser_process->profile_manager());
    for (auto* profile :
         g_browser_process->profile_manager()->GetLoadedProfiles()) {
      OnProfileAdded(profile);
    }
  }

#if BUILDFLAG(IS_WIN)
  if (g_browser_process && g_browser_process->local_state()) {
    taskbar_pin_controller_ =
        std::make_unique<OmniboxEverywhereTaskbarPinController>(
            *g_browser_process->local_state(),
            base::BindRepeating(
                &OmniboxEverywhereController::CheckShouldOfferPinToTaskbar,
                base::Unretained(this)),
            base::BindRepeating(&OmniboxEverywhereController::OfferPinToTaskbar,
                                base::Unretained(this)),
            ui_manager_.get());
    ui_manager_->set_taskbar_pin_controller(taskbar_pin_controller_.get());
  }
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kNoStartupWindow)) {
    MaybeLoadPersistedTargetProfile();
  }
#endif

  if (GlobalBrowserCollection::GetInstance()) {
    browser_collection_observation_.Observe(
        GlobalBrowserCollection::GetInstance());
  }
}

OmniboxEverywhereController::~OmniboxEverywhereController() {
  // `taskbar_pin_controller_` is destroyed before `ui_manager_`.
  ui_manager_->set_taskbar_pin_controller(nullptr);
  browser_collection_observation_.Reset();
  if (listener_) {
    listener_->UnregisterAccelerators(this);
  }
}

void OmniboxEverywhereController::OnBrowserActivated(
    BrowserWindowInterface* browser) {
  if (browser) {
    SetTargetProfile(browser->GetProfile());
  }
}

void OmniboxEverywhereController::SetTargetProfile(Profile* profile) {
  if (profile) {
    if (profile->IsOffTheRecord()) {
      profile = profile->GetOriginalProfile();
    }
    if (!IsProfileEligible(profile)) {
      return;
    }
  }

  if (target_profile_ == profile) {
    return;
  }

  target_profile_ = profile;
  template_url_service_observation_.Reset();
  if (target_profile_) {
    if (TemplateURLService* template_url_service =
            TemplateURLServiceFactory::GetForProfile(target_profile_)) {
      template_url_service_observation_.Observe(template_url_service);
    }
  }
  background_mode_manager_->SetProfile(target_profile_);
  NotifyUIManagerDefaultSearchEngineChanged();

  if (target_profile_) {
    PersistTargetProfilePath(target_profile_->GetPath());
  }
}

void OmniboxEverywhereController::OnProfileAdded(Profile* profile) {
  if (target_profile_ || !IsProfileEligible(profile)) {
    return;
  }

  // TODO(crbug.com/532190282): Handle locked profiles (e.g. show profile picker
  // if locked) and deleted (or no longer eligible) profiles (e.g. clear the
  // persisted target profile pref).
  const base::FilePath persisted_path = GetPersistedTargetProfilePath();
  if (persisted_path.empty() || profile->GetPath() == persisted_path) {
    SetTargetProfile(profile);
  }
}

void OmniboxEverywhereController::OnProfileManagerDestroying() {
  profile_manager_observation_.Reset();
}

void OmniboxEverywhereController::OnTemplateURLServiceChanged() {
  background_mode_manager_->OnDefaultSearchEngineChanged();
  NotifyUIManagerDefaultSearchEngineChanged();
}

void OmniboxEverywhereController::NotifyUIManagerDefaultSearchEngineChanged() {
  if (!IsEnabled()) {
    return;
  }
  ui_manager_->OnDefaultSearchEngineChanged(
      template_url_service_observation_.GetSource());
}

void OmniboxEverywhereController::OnTemplateURLServiceShuttingDown() {
  template_url_service_observation_.Reset();
}

bool OmniboxEverywhereController::IsProfileEligible(Profile* profile) const {
  return omnibox::IsOmniboxEverywhereEligible(profile) &&
         OmniboxEverywhereServiceFactory::GetForProfile(profile);
}

namespace {

void RunOnLoadedIfEligible(
    base::WeakPtr<OmniboxEverywhereController> controller,
    Profile* profile,
    base::OnceCallback<void(Profile*)> on_loaded,
    base::OnceClosure on_ineligible) {
  if (controller && profile && controller->IsProfileEligible(profile)) {
    if (on_loaded) {
      std::move(on_loaded).Run(profile);
    }
  } else if (on_ineligible) {
    std::move(on_ineligible).Run();
  }
}

}  // namespace

bool OmniboxEverywhereController::LoadProfileAsync(
    const base::FilePath& profile_path,
    base::OnceCallback<void(Profile*)> on_loaded,
    base::OnceClosure on_ineligible) {
  if (!g_browser_process || !g_browser_process->profile_manager()) {
    return false;
  }

  ProfileManager* profile_manager = g_browser_process->profile_manager();
  if (Profile* profile = profile_manager->GetProfileByPath(profile_path)) {
    if (!IsProfileEligible(profile)) {
      return false;
    }
    if (on_loaded) {
      // Re-look up `profile_path` when the task runs instead of binding a raw
      // `Profile*` across `PostTask`, in case the profile is unloaded first.
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(
              [](base::WeakPtr<OmniboxEverywhereController> controller,
                 const base::FilePath& profile_path,
                 base::OnceCallback<void(Profile*)> on_loaded,
                 base::OnceClosure on_ineligible) {
                ProfileManager* pm = g_browser_process
                                         ? g_browser_process->profile_manager()
                                         : nullptr;
                Profile* loaded_profile =
                    pm ? pm->GetProfileByPath(profile_path) : nullptr;
                RunOnLoadedIfEligible(std::move(controller), loaded_profile,
                                      std::move(on_loaded),
                                      std::move(on_ineligible));
              },
              weak_factory_.GetWeakPtr(), profile_path, std::move(on_loaded),
              std::move(on_ineligible)));
    }
    return true;
  }

  // Check whether `profile_path` points to a valid Profile on disk.
  const bool is_valid_profile_path =
      profile_manager->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile_path) != nullptr;
  if (!is_valid_profile_path) {
    return false;
  }

  // Hold a browser keep-alive while we asynchronously load the profile.
  auto keep_alive = std::make_unique<ScopedKeepAlive>(
      KeepAliveOrigin::OMNIBOX_EVERYWHERE_STARTUP,
      KeepAliveRestartOption::DISABLED);

  profile_manager->CreateProfileAsync(
      profile_path,
      base::BindOnce(
          [](base::WeakPtr<OmniboxEverywhereController> controller,
             std::unique_ptr<ScopedKeepAlive> /*keep_alive*/,
             base::OnceCallback<void(Profile*)> on_loaded,
             base::OnceClosure on_ineligible, Profile* profile) {
            RunOnLoadedIfEligible(std::move(controller), profile,
                                  std::move(on_loaded),
                                  std::move(on_ineligible));
          },
          weak_factory_.GetWeakPtr(), std::move(keep_alive),
          std::move(on_loaded), std::move(on_ineligible)));
  return true;
}

bool OmniboxEverywhereController::InvokeForProfilePath(
    const base::FilePath& profile_path,
    InvocationSource source,
    gfx::NativeWindow context,
    base::OnceClosure on_ineligible) {
  views::Widget* widget =
      context ? views::Widget::GetWidgetForNativeWindow(context) : nullptr;
  base::WeakPtr<views::Widget> context_widget =
      widget ? widget->GetWeakPtr() : nullptr;

  return LoadProfileAsync(
      profile_path,
      base::BindOnce(
          [](base::WeakPtr<OmniboxEverywhereController> controller,
             base::WeakPtr<views::Widget> context_widget,
             InvocationSource source, Profile* profile) {
            if (controller) {
              gfx::NativeWindow safe_context =
                  context_widget ? context_widget->GetNativeWindow()
                                 : gfx::NativeWindow();
              controller->OnInvoke(source, profile, safe_context);
            }
          },
          weak_factory_.GetWeakPtr(), context_widget, source),
      std::move(on_ineligible));
}

bool OmniboxEverywhereController::InvokeForStartup(InvocationSource source,
                                                   Profile* fallback_profile,
                                                   gfx::NativeWindow context) {
  if (!IsEnabled()) {
    return false;
  }

  if (auto* target_profile = GetTargetProfile()) {
    OnInvoke(source, target_profile, context);
    return true;
  }

  base::FilePath persisted_path =
      g_browser_process && g_browser_process->local_state()
          ? g_browser_process->local_state()->GetFilePath(
                prefs::kLastTargetProfileDir)
          : base::FilePath();
  if (!persisted_path.empty() &&
      InvokeForProfilePath(persisted_path, source, context)) {
    return true;
  }

  // Cannot invoke with the persisted profile so try invoking with
  // `fallback_profile`.
  if (IsProfileEligible(fallback_profile)) {
    OnInvoke(source, fallback_profile, context);
    return true;
  }

  return false;
}

base::FilePath OmniboxEverywhereController::GetPersistedTargetProfilePath()
    const {
  if (g_browser_process && g_browser_process->local_state()) {
    return g_browser_process->local_state()->GetFilePath(
        prefs::kLastTargetProfileDir);
  }
  return base::FilePath();
}

void OmniboxEverywhereController::PersistTargetProfilePath(
    const base::FilePath& path) {
  if (!g_browser_process || !g_browser_process->local_state()) {
    return;
  }

  if (path.empty()) {
    g_browser_process->local_state()->ClearPref(prefs::kLastTargetProfileDir);
  } else {
    g_browser_process->local_state()->SetFilePath(prefs::kLastTargetProfileDir,
                                                  path);
  }
}

bool OmniboxEverywhereController::IsEnabled() const {
  return !enabled_pref_member_.prefs() || enabled_pref_member_.GetValue();
}

void OmniboxEverywhereController::OnEnabledPrefChanged() {
  UpdateHotkeyRegistration();
  if (!IsEnabled()) {
    // `Close()` cancels open dialogs and hides the widget. `Shutdown()` then
    // destroys the widget and WebContents, so a screen picker that is still
    // open cannot reopen the widget when it closes. The next invocation after
    // re-enabling creates a new widget.
    Close();
    ui_manager_->Shutdown();
  } else {
    NotifyUIManagerDefaultSearchEngineChanged();
  }
  ClearUserDisabledBackgroundPrefsIfEnforced();
}

void OmniboxEverywhereController::ClearUserDisabledBackgroundPrefsIfEnforced() {
  if (!enabled_pref_member_.IsManaged() || !IsEnabled()) {
    return;
  }

  PrefService* local_state = g_browser_process->local_state();
  for (const char* pref_name : {prefs::kOmniboxEverywhereBackgroundMode,
                                prefs::kOmniboxEverywhereLaunchOnStartup}) {
    if (!local_state->GetBoolean(pref_name)) {
      local_state->ClearPref(pref_name);
    }
  }
}

bool OmniboxEverywhereController::IsHotkeyEnabled() const {
  return !hotkey_pref_member_.prefs() || hotkey_pref_member_.GetValue();
}

void OmniboxEverywhereController::MaybeLoadPersistedTargetProfile() {
  if (!IsEnabled() || target_profile_) {
    return;
  }

  if (!g_browser_process ||
      !prefs::IsBackgroundModeEnabled(g_browser_process->local_state())) {
    return;
  }

  base::FilePath profile_path = GetPersistedTargetProfilePath();
  if (!profile_path.empty()) {
    if (LoadProfileAsync(
            profile_path,
            base::BindOnce(&OmniboxEverywhereController::OnProfileAdded,
                           weak_factory_.GetWeakPtr()))) {
      return;
    }
  }

  if (g_browser_process && g_browser_process->profile_manager()) {
    base::FilePath last_used_path =
        g_browser_process->profile_manager()->GetLastUsedProfileDir();
    if (!last_used_path.empty() && last_used_path != profile_path) {
      LoadProfileAsync(
          last_used_path,
          base::BindOnce(&OmniboxEverywhereController::SetTargetProfile,
                         weak_factory_.GetWeakPtr()));
    }
  }
}

void OmniboxEverywhereController::UpdateHotkeyRegistration() {
  // `GlobalAcceleratorListener::GetInstance()` may return null on platforms
  // where global accelerators are not supported or unavailable (e.g. Wayland).
  if (!listener_) {
    return;
  }

  // When the user enters a new shortcut in the settings WebUI,
  // <cr-shortcut-input> suspends global shortcut handling via
  // SetShortcutHandlingSuspended(true) so that typing key combinations in
  // the input field does not trigger global listeners or native system
  // actions.
  //
  // However, `GlobalAcceleratorListener::RegisterAccelerator()` rejects new
  // registrations while suspended (it returns false if
  // `IsShortcutHandlingSuspended()` is true). To ensure the hotkey is
  // cleanly unregistered and re-registered while the user is still
  // interacting with the settings UI, we temporarily restore the suspension
  // state to false for the registration updates, and then immediately reinstate
  // the original suspension state until the user finishes key capture.
  const bool shortcut_handling_suspended =
      listener_->IsShortcutHandlingSuspended();
  listener_->SetShortcutHandlingSuspended(false);

  listener_->UnregisterAccelerators(this);

  if (IsEnabled() && IsHotkeyEnabled()) {
    PrefService* local_state =
        g_browser_process ? g_browser_process->local_state() : nullptr;
    const ui::Accelerator hotkey =
        prefs::GetOmniboxEverywhereHotkey(local_state);
    if (!hotkey.IsEmpty()) {
      listener_->RegisterAccelerator(hotkey, this);
    }
  }

  listener_->SetShortcutHandlingSuspended(shortcut_handling_suspended);
}

void OmniboxEverywhereController::OnInvoke(InvocationSource source,
                                           Profile* profile,
                                           gfx::NativeWindow context) {
  if (!IsEnabled()) {
    return;
  }

  if (!IsProfileEligible(profile)) {
    return;
  }

  // Disabling the global hotkey in settings causes `UpdateHotkeyRegistration()`
  // to unregister the accelerator with the OS listener. This check provides a
  // defensive guard against in-flight keypress events queued right as the
  // preference is toggled, as well as direct programmatic/test invocations.
  if (source == InvocationSource::kGlobalHotkey) {
    if (!IsHotkeyEnabled()) {
      return;
    }
  }

  // If Chrome's default desktop media picker is open, invoking cancels the
  // picker and restores the widget (preventing persistent mode from getting
  // trapped if another window occludes the picker). Invocations while the
  // native OS screen picker or region selection overlay owns the screen
  // continue to be ignored.
  if (ui_manager_->IsScreenshareCaptureInProgress()) {
    if (!ui_manager_->CancelChromeDefaultPicker(profile)) {
      return;
    }

    base::UmaHistogramEnumeration("OmniboxEverywhere.InvocationSource", source);
    if (ui_manager_->profile() != profile) {
      SetTargetProfile(profile);
      ui_manager_->ShowForProfile(profile, context);
    }
    return;
  }

  SetTargetProfile(profile);
  switch (source) {
    // Mark the NTP promo completed when the user invokes Omnibox Everywhere
    // directly via hotkey, status tray, or command line. Invocations from
    // `kNtpPromo` leave this unset until the user actually navigates in
    // `OmniboxEverywhereService::NavigateInBrowserWindow()`.
    case InvocationSource::kGlobalHotkey:
    case InvocationSource::kStatusTrayIcon:
      MarkNtpPromoCompleted(profile);
      if (ui_manager_->profile() == profile) {
        const bool should_dismiss = prefs::IsEphemeralModelEnabled()
                                        ? ui_manager_->IsVisible()
                                        : ui_manager_->IsActive();
        if (should_dismiss) {
          Hide();
          return;
        }
      }
      break;
    case InvocationSource::kCommandLine:
      MarkNtpPromoCompleted(profile);
      break;
    case InvocationSource::kProfilePicker:
    case InvocationSource::kNtpPromo:
      break;
  }

  // Enable background mode/launch on startup the first time this is invoked.
  if (g_browser_process && g_browser_process->local_state()) {
    PrefService* local_state = g_browser_process->local_state();
    const PrefService::Preference* bg_mode_pref =
        local_state->FindPreference(prefs::kOmniboxEverywhereBackgroundMode);
    if (bg_mode_pref && bg_mode_pref->IsDefaultValue()) {
      local_state->SetBoolean(prefs::kOmniboxEverywhereBackgroundMode, true);
    }
    const PrefService::Preference* launch_on_startup_pref =
        local_state->FindPreference(prefs::kOmniboxEverywhereLaunchOnStartup);
    if (launch_on_startup_pref && launch_on_startup_pref->IsDefaultValue()) {
      local_state->SetBoolean(prefs::kOmniboxEverywhereLaunchOnStartup, true);
    }
  }

  base::UmaHistogramEnumeration("OmniboxEverywhere.InvocationSource", source);

  ui_manager_->ShowForProfile(profile, context);
}

void OmniboxEverywhereController::Close() {
  ui_manager_->Close();
}

void OmniboxEverywhereController::Hide() {
  if (prefs::IsEphemeralModelEnabled()) {
    Close();
  } else {
    ui_manager_->Demote();
  }
}

bool OmniboxEverywhereController::IsVisible() const {
  return ui_manager_->IsVisible();
}

void OmniboxEverywhereController::ShowProfilePicker() {
  Close();

#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)
  // TODO(crbug.com/527183107): Filter out or disallow selecting profiles where
  // Google is not the default search engine (DSE) in the Profile Picker.
  ProfilePicker::Show(ProfilePicker::Params::ForOmniboxEverywhere(
      base::BindOnce(&OmniboxEverywhereController::OnProfilePicked,
                     weak_factory_.GetWeakPtr())));
#endif
}

void OmniboxEverywhereController::InvokeForActiveBrowserProfile(
    InvocationSource source) {
  Profile* target_profile = GetTargetProfile();
  if (target_profile) {
    OnInvoke(source, target_profile, gfx::NativeWindow());
  }
}

void OmniboxEverywhereController::OnStatusIconClicked() {
  InvokeForActiveBrowserProfile(InvocationSource::kStatusTrayIcon);
}

void OmniboxEverywhereController::OnProfilePicked(Profile* new_profile) {
  if (!new_profile) {
    return;
  }
  SetTargetProfile(new_profile);
  OnInvoke(InvocationSource::kProfilePicker, new_profile);
}

void OmniboxEverywhereController::ShutdownForProfile(Profile* profile) {
  if (profile == target_profile_) {
    SetTargetProfile(nullptr);
  }
  if (profile == ui_manager_->profile()) {
    ui_manager_->Shutdown();
  }
}

Profile* OmniboxEverywhereController::GetTargetProfile() const {
  if (target_profile_ && IsProfileEligible(target_profile_)) {
    return target_profile_;
  }
  return nullptr;
}

void OmniboxEverywhereController::ExitBackgroundMode() {
  if (background_mode_manager_) {
    background_mode_manager_->ExitBackgroundMode();
  }
}

void OmniboxEverywhereController::OnKeyPressed(
    const ui::Accelerator& accelerator) {
  InvokeForActiveBrowserProfile(InvocationSource::kGlobalHotkey);
}

void OmniboxEverywhereController::ExecuteCommand(
    const std::string& accelerator_group_id,
    const std::string& command_id) {}

void OmniboxEverywhereController::OnQueryCompleted() {
  if (taskbar_pin_controller_) {
    taskbar_pin_controller_->OnQueryCompleted();
  }
}

void OmniboxEverywhereController::CheckShouldOfferPinToTaskbar(
    base::OnceCallback<void(bool)> callback) {
#if BUILDFLAG(IS_WIN)
  browser_util::ShouldOfferToPin(
      GetAppUserModelId(),
      browser_util::PinAppToTaskbarChannel::kOmniboxEverywhere,
      /*check_if_profiles_pinned=*/false, std::move(callback));
#else
  std::move(callback).Run(false);
#endif
}

void OmniboxEverywhereController::OfferPinToTaskbar(
    base::OnceCallback<void(bool)> callback) {
#if BUILDFLAG(IS_WIN)
  ui_manager_->CreateStartMenuShortcut(
      base::BindOnce(&PinToTaskbarIfShortcutExists, std::move(callback)));
#else
  std::move(callback).Run(false);
#endif
}

}  // namespace omnibox_everywhere
