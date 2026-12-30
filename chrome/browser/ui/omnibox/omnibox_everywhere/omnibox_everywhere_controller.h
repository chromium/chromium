// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_CONTROLLER_H_
#define CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_CONTROLLER_H_

#include <memory>
#include <string>

#include "base/functional/callback_forward.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_manager_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_ui_manager.h"
#include "components/prefs/pref_member.h"
#include "components/search_engines/template_url_service_observer.h"
#include "ui/base/accelerators/global_accelerator_listener/global_accelerator_listener.h"
#include "ui/gfx/native_ui_types.h"

class Profile;
class ScopedKeepAlive;
class TemplateURLService;

namespace omnibox_everywhere {

class DesktopWindowService;
class OmniboxEverywhereBackgroundModeManager;
class OmniboxEverywhereTaskbarPinController;

// The source of the Omnibox Everywhere invocation.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(OmniboxEverywhereInvocationSource)
enum class InvocationSource {
  // Triggered by a global system hotkey registration.
  kGlobalHotkey = 0,
  // Triggered from the status tray/menu bar icon.
  kStatusTrayIcon = 1,
  // Triggered by the profile picker.
  kProfilePicker = 2,
  // Triggered by command-line switch or OS shortcut.
  kCommandLine = 3,
  // Triggered from a New Tab Page promo.
  kNtpPromo = 4,
  kMaxValue = kNtpPromo,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/enums.xml:OmniboxEverywhereInvocationSource)

// Coordinator class that manages the Omnibox Everywhere desktop feature.
// Exists as a process-global singleton owned by GlobalFeatures.
class OmniboxEverywhereController
    : public ui::GlobalAcceleratorListener::Observer,
      public ProfileManagerObserver,
      public BrowserCollectionObserver,
      public TemplateURLServiceObserver {
 public:
  explicit OmniboxEverywhereController(
      OmniboxEverywhereUIManager::ContentsWrapperFactory
          contents_wrapper_factory = {},
      ui::GlobalAcceleratorListener* listener = nullptr);
  OmniboxEverywhereController(const OmniboxEverywhereController&) = delete;
  OmniboxEverywhereController& operator=(const OmniboxEverywhereController&) =
      delete;
  ~OmniboxEverywhereController() override;

  // Called when the Omnibox Everywhere is invoked via one of the entry points.
  void OnInvoke(InvocationSource source,
                Profile* profile,
                gfx::NativeWindow context = gfx::NativeWindow());

  // Launches Omnibox Everywhere triggered during startup.
  // Loads profile asynchronously if not yet loaded in memory and holds a
  // ScopedKeepAlive during initialization.
  // Returns true if launch was initiated/handled, false if Omnibox Everywhere
  // is disabled or no eligible profile exists.
  bool InvokeForStartup(InvocationSource source,
                        Profile* fallback_profile,
                        gfx::NativeWindow context = gfx::NativeWindow());

  OmniboxEverywhereUIManager* ui_manager() { return ui_manager_.get(); }
  const OmniboxEverywhereUIManager* ui_manager() const {
    return ui_manager_.get();
  }

  OmniboxEverywhereBackgroundModeManager* background_mode_manager() {
    return background_mode_manager_.get();
  }

  // Null unless smart chips are enabled.
  DesktopWindowService* desktop_window_service() {
    return desktop_window_service_.get();
  }

  // Non-null on Windows when local state is available; manages the taskbar
  // pinning nudge state machine.
  OmniboxEverywhereTaskbarPinController* taskbar_pin_controller() {
    return taskbar_pin_controller_.get();
  }
  const OmniboxEverywhereTaskbarPinController* taskbar_pin_controller() const {
    return taskbar_pin_controller_.get();
  }

  // Records a successful query completion from Omnibox Everywhere.
  void OnQueryCompleted();

  // Dismisses the Omnibox Everywhere widget according to the active persistence
  // model:
  // - In ephemeral mode: Closes and hides the widget synchronously.
  // - In persistent mode: Demotes the widget to normal Z-order at HWND_BOTTOM
  //   and deactivates it without closing/destroying it, keeping it visible
  //   on the desktop background layer.
  void Hide();

  // Returns true if the Omnibox Everywhere widget is visible.
  bool IsVisible() const;

  // Returns true if the `prefs::kOmniboxEverywhereEnabled` Local State pref
  // (controlled by the user setting or the SearchFromDesktopEnabled policy)
  // is on. Unlike `omnibox::IsOmniboxEverywhereEnabled()`, this does not check
  // whether a specific profile is eligible.
  bool IsEnabled() const;

  // Shows Chrome's native Profile Picker to switch profiles for Omnibox
  // Everywhere.
  void ShowProfilePicker();

  // Invokes UI for the provided profile path.
  // Returns true if launch was initiated/handled, false if the path didn't
  // resolve into a valid profile. If asynchronous loading completes with an
  // ineligible profile, `on_ineligible` is invoked if provided.
  bool InvokeForProfilePath(const base::FilePath& profile_path,
                            InvocationSource source,
                            gfx::NativeWindow context = gfx::NativeWindow(),
                            base::OnceClosure on_ineligible = {});

  // Returns true if `profile` is eligible to be set as the target profile.
  bool IsProfileEligible(Profile* profile) const;

  // Called during profile teardown to synchronously close the widget.
  void ShutdownForProfile(Profile* profile);

  // Stops the background mode.
  void ExitBackgroundMode();

  // Sets the current target profile for Omnibox Everywhere and notifies the
  // background mode manager.
  void SetTargetProfile(Profile* profile);

  // Offers to pin Omnibox Everywhere to the Windows taskbar via Windows
  // ITaskbarManager, which checks eligibility and prompts the user with the
  // native OS confirmation dialog. `callback` reports whether the app was
  // pinned, and always receives false on other platforms.
  void OfferPinToTaskbar(
      base::OnceCallback<void(bool)> callback = base::DoNothing());

  // Checks asynchronously whether Omnibox Everywhere can be offered for Windows
  // taskbar pinning (Start Menu shortcut exists, pinning is allowed, and the
  // app is not already pinned). Always receives false on other platforms.
  void CheckShouldOfferPinToTaskbar(base::OnceCallback<void(bool)> callback);

  // Returns the current target profile.
  Profile* target_profile() const { return target_profile_; }

  // ProfileManagerObserver:
  void OnProfileAdded(Profile* profile) override;
  void OnProfileManagerDestroying() override;

  // BrowserCollectionObserver:
  void OnBrowserActivated(BrowserWindowInterface* browser) override;

  // TemplateURLServiceObserver:
  void OnTemplateURLServiceChanged() override;
  void OnTemplateURLServiceShuttingDown() override;

  // ui::GlobalAcceleratorListener::Observer:
  void OnKeyPressed(const ui::Accelerator& accelerator) override;
  void ExecuteCommand(const std::string& accelerator_group_id,
                      const std::string& command_id) override;

 private:
  void OnStatusIconClicked();
  void OnProfilePicked(Profile* new_profile);
  void InvokeForActiveBrowserProfile(InvocationSource source);

  // Closes and hides the Omnibox Everywhere widget synchronously.
  void Close();

  // Returns the current target profile for Omnibox Everywhere.
  Profile* GetTargetProfile() const;

  // Reads the persisted profile path from Local State preferences.
  base::FilePath GetPersistedTargetProfilePath() const;

  // Persists or clears the target profile path in Local State preferences.
  void PersistTargetProfilePath(const base::FilePath& path);

  // Handles changes to `prefs::kOmniboxEverywhereEnabled`. Updates the hotkey
  // registration, tears down the UI when disabled, and calls
  // `ClearUserDisabledBackgroundPrefsIfEnforced()`.
  void OnEnabledPrefChanged();

  // When policy enforces `prefs::kOmniboxEverywhereEnabled` on, clears
  // user-set `false` values of the background mode and launch on startup
  // prefs. Turning the setting off in chrome://settings writes those values,
  // and `OnInvoke()` only turns the prefs on while they hold their defaults.
  void ClearUserDisabledBackgroundPrefsIfEnforced();

  // Returns true if the Omnibox Everywhere global hotkey pref is enabled.
  bool IsHotkeyEnabled() const;

  // Registers or unregisters the global hotkey accelerator according to feature
  // flag and preference settings.
  void UpdateHotkeyRegistration();

  // Asynchronously loads the profile at `profile_path` and runs `on_loaded` on
  // success while holding a startup ScopedKeepAlive. `on_loaded` is always
  // invoked asynchronously. If `CreateProfileAsync` finishes with a null or
  // ineligible profile, `on_ineligible` is invoked if provided.
  // Returns true if profile exists and loading/invocation was initiated.
  bool LoadProfileAsync(const base::FilePath& profile_path,
                        base::OnceCallback<void(Profile*)> on_loaded,
                        base::OnceClosure on_ineligible = {});

  // Asynchronously loads the persisted target profile when in background mode
  // and no target profile is currently loaded.
  void MaybeLoadPersistedTargetProfile();

  // Notifies `ui_manager_` of the target profile's default search engine when
  // the feature is enabled.
  void NotifyUIManagerDefaultSearchEngineChanged();

  BooleanPrefMember enabled_pref_member_;
  BooleanPrefMember hotkey_pref_member_;
  StringPrefMember hotkey_string_pref_member_;
  // Declared before `ui_manager_` so that it outlives the Loomnibox WebUI,
  // which keeps a reference to it.
  std::unique_ptr<DesktopWindowService> desktop_window_service_;
  std::unique_ptr<OmniboxEverywhereUIManager> ui_manager_;
  std::unique_ptr<OmniboxEverywhereTaskbarPinController>
      taskbar_pin_controller_;
  std::unique_ptr<OmniboxEverywhereBackgroundModeManager>
      background_mode_manager_;
  raw_ptr<Profile> target_profile_ = nullptr;
  base::ScopedObservation<ProfileManager, ProfileManagerObserver>
      profile_manager_observation_{this};
  base::ScopedObservation<GlobalBrowserCollection, BrowserCollectionObserver>
      browser_collection_observation_{this};
  base::ScopedObservation<TemplateURLService, TemplateURLServiceObserver>
      template_url_service_observation_{this};
  raw_ptr<ui::GlobalAcceleratorListener> listener_ = nullptr;

  base::WeakPtrFactory<OmniboxEverywhereController> weak_factory_{this};
};

}  // namespace omnibox_everywhere

#endif  // CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_CONTROLLER_H_
