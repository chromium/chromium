// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DICTATION_DICTATION_KEYED_SERVICE_H_
#define CHROME_BROWSER_DICTATION_DICTATION_KEYED_SERVICE_H_

#include <memory>
#include <optional>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/dictation/connector_component_extension.h"
#include "chrome/browser/dictation/dictation_multiplexer.h"
#include "chrome/browser/dictation/dom_target.h"
#include "chrome/browser/dictation/hotkey_manager.h"
#include "chrome/browser/dictation/logging.h"
#include "chrome/browser/dictation/metrics.h"
#include "chrome/browser/dictation/on_device_model_manager.h"
#include "chrome/browser/dictation/onboarding_manager.h"
#include "chrome/browser/dictation/reviewing_page_status_ui_controller.h"
#include "chrome/browser/dictation/session_controller.h"
#include "chrome/browser/dictation/session_controller_delegate.h"
#include "chrome/browser/dictation/target.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_change_registrar.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "services/device/public/mojom/wake_lock_provider.mojom-forward.h"

class GURL;
class Profile;

namespace content {
class BrowserContext;
struct GlobalDOMNodeId;
}  // namespace content

namespace optimization_guide {
class OptimizationGuideDecider;
enum class PageContextEligibilityStatus;
}  // namespace optimization_guide

namespace tabs {
class TabInterface;
}

namespace dictation {

// Created on a per-profile basis for any regular profile (i.e. excludes OTR,
// service, etc. profiles) and only when the Dictation base::Feature is enabled.
// Generally responsible for managing session lifetime and creation of concrete
// dictation objects.
class DictationKeyedService : public KeyedService,
                              public SessionControllerDelegate {
 public:
  // Null when profile doesn't support/enable Dictation.
  static DictationKeyedService* Get(content::BrowserContext* context);

  explicit DictationKeyedService(Profile* profile);
  DictationKeyedService(const DictationKeyedService&) = delete;
  DictationKeyedService& operator=(const DictationKeyedService&) = delete;
  ~DictationKeyedService() override;

  // KeyedService:
  void Shutdown() override;

  // SessionControllerDelegate:
  content::BrowserContext* GetBrowserContext() const override;
  std::unique_ptr<StreamProvider> CreateStreamProvider(
      SessionController& controller) const override;
  std::unique_ptr<SessionUi> CreateUi(
      SessionController& controller) const override;
  void BindWakeLockProvider(
      mojo::PendingReceiver<device::mojom::WakeLockProvider> receiver) override;
  // Destroys the session. Only called by
  // `SessionController::EndSessionSynchronously()`, once it is `kEnded`.
  void EndSession() override;

  // Returns true if the reviewing page status UI should be shown, and consumes
  // the show state (starting the 60-minute cooldown for the active document).
  bool ConsumeShowReviewingPageStatus() const;

  // Enables or disables reviewing page status for testing.
  void SetReviewingPageStatusEnabledForTesting(bool enabled);

  // Called when onboarding is completed. Starts a new session from the given
  // target and params. It's the caller's responsibility to ensure this is
  // never called while an existing session is in progress.
  void DidCompleteOnboarding(tabs::TabInterface& tab,
                             std::unique_ptr<Target> target,
                             SessionParams params);

  // Called when the Dictation Connector component extension finishes
  // installing.
  void DidInstallConnector();

  // If `target_details` has a null DOMNodeId, the focused element in the
  // specified Document is used.
  //
  // TODO(b/531049588): Update tests to always provide a valid target, remove
  // the "focused element" semantic, and CHECK that the provided target is
  // always non-null.
  //
  // TODO(amyasinghal): Update tests to call ContextMenuHandler or
  // ToggleHotkeyHandler and remove StartSessionForTesting.
  void StartSessionForTesting(tabs::TabInterface& tab,
                              const TargetDetails& target_details,
                              DictationSessionEntryPoint entry_point);

  bool ShouldShowContextMenuItem() const;

  // Returns true if the Dictation settings page should be shown (requires the
  // feature to be enabled/ready and FRE completed).
  bool ShouldShowSettingsPage() const;

  // Handles the context menu item click.
  void ContextMenuHandler(const TargetDetails& target_details);

  // Handles the dictation toggle hotkey press.
  virtual void ToggleHotkeyHandler();

  // Handles the dictation press-and-hold hotkey press (including when the
  // toggle and press-and-hold hotkeys are configured to the same shortcut).
  // Returns true if a dictation session stream was triggered.
  virtual bool PressAndHoldHotkeyHandler();

  // Returns null when no session is in progress.
  SessionController* session_controller() {
    return session_ ? &session_->controller_ : nullptr;
  }
  const SessionController* session_controller() const {
    return const_cast<DictationKeyedService*>(this)->session_controller();
  }

  DictationMultiplexer& multiplexer() { return multiplexer_; }

  // Updates audio level in the current session.
  void UpdateAudioLevel(float audio_level);

  bool IsEnabledAndReady() const;

  // Triggers a dictation session for `target`, starting a new session or
  // updating an existing compatible session to start a new stream. Ends any
  // incompatible active session first (e.g., when either session uses a custom
  // `SessionUiFactory`, or for selection-overlay/non-DOM sessions). Returns a
  // weak pointer to the active `SessionController`, or null if dictation is not
  // enabled and ready, `target->GetHostTab()` is null, on-device mode is
  // enabled and the model is not available, or onboarding was shown/failed
  // closed instead.
  base::WeakPtr<SessionController> TriggerSession(
      std::unique_ptr<Target> target,
      SessionParams params);

  // Registers a callback invoked whenever `IsEnabledAndReady()` changes (e.g.
  // connector extension installation or enterprise policy change). Not invoked
  // immediately upon registration.
  base::CallbackListSubscription AddAvailabilityChangedCallback(
      base::RepeatingCallback<void(bool)> callback);

  // Returns true if dictation streams should use the Web Speech API backend,
  // either via `kWebSpeechApiBackend` or the user opt-in pref when
  // `kDictationOnDeviceSetting` is enabled. Always returns false when
  // `kDictationEvalMode` is enabled, as eval mode is incompatible with the
  // on-device backend.
  bool ShouldUseOnDeviceBackend() const;

  // Returns true if partial transcriptions should be streamed into the target,
  // either via `kShowPartials` or the user opt-in pref when
  // `kDictationOnDeviceSetting` is enabled (unless `kDictationEvalMode`
  // disables the on-device path).
  bool ShouldShowPartials() const;

  // Checks the Optimization Guide's cached DICTATION_ELIGIBLE hint for `url`.
  // Returns `kEligible` if the hint is present and its DictationMetadata marks
  // the page eligible, `kUnknown` if the hint is not yet in the cache (e.g. a
  // navigation fetch is still in flight), or `kNotEligible` if the Optimization
  // Guide is unavailable, the hint is absent, or the metadata is missing or
  // marks the page ineligible. WebUI URLs are always treated as `kEligible`
  // since Optimization Guide does not fetch hints for them.
  optimization_guide::PageContextEligibilityStatus CheckOptimizationGuideHint(
      const GURL& url) const;

  HotkeyManager* hotkey_manager_for_testing() { return hotkey_manager_.get(); }
  bool is_hold_watcher_active() const {
    return hotkey_manager_ && hotkey_manager_->is_hold_watcher_active();
  }

  DictationLogBuffer& log_buffer() { return log_buffer_; }
  const DictationLogBuffer& log_buffer() const { return log_buffer_; }

  // Registers a callback invoked whenever the tab displaying the Dictation
  // session indicator changes. The callback is invoked immediately upon
  // registration with the current session tab (or nullptr).
  base::CallbackListSubscription AddDictationTabChangedCallback(
      base::RepeatingCallback<void(tabs::TabInterface*)> callback);

  // Returns the tab currently displaying the Dictation tab indicator, or
  // nullptr if no session is active or the active session's UI does not show a
  // tab indicator.
  tabs::TabInterface* GetActiveDictationTab() const;

  // Registers a callback invoked whenever a session ends, right before it and
  // its UI are destroyed. `target` is the field the session's latest stream was
  // started on; its page may be gone.
  base::CallbackListSubscription AddSessionEndedCallback(
      base::RepeatingCallback<void(const content::GlobalDOMNodeId& target)>
          callback);

 private:
  // If on-device mode is active and the model is not ready, ends any active
  // session, shows a toast (when using the default UI), and returns false.
  bool EnsureOnDeviceModelReady(tabs::TabInterface& tab,
                                const SessionParams& params);

  // Starts a new session for `target` and `params`. It's the caller's
  // responsibility to ensure this is never called while an existing session is
  // in progress.
  base::WeakPtr<SessionController> StartSession(tabs::TabInterface& tab,
                                                std::unique_ptr<Target> target,
                                                SessionParams params,
                                                base::TimeTicks trigger_time);

  void OnPrefChanged();
  void NotifyAvailabilityChangedIfNeeded();
  void NotifyDictationTabChanged(tabs::TabInterface* tab);
  void UpdateHotkeyManager();

  // Ends the session, if any, through its controller, so that it enters
  // `kEnded` like any other session end.
  void EndActiveSession(DictationStreamEndTrigger trigger);

  bool HasCompletedOnboarding() const;
  bool HasTabIndicator() const;
  bool IsDisabledByPolicy() const;
  void MaybeRegisterOptimizationTypes();

  // Forwards session state changes to `hotkey_manager_`, and notifies
  // `session_ended_callbacks_` when the session ends.
  void OnSessionStateChanged(dictation::SessionState state);

  // Tells User Education in `tab` that a session started from `entry_point`:
  // closes the IPH the user no longer needs, and records the invocation that
  // counts towards showing the hotkey IPH.
  void UpdateUserEducationForStartSession(
      tabs::TabInterface& tab,
      DictationSessionEntryPoint entry_point);

  // Toggles dictation on the active browser's focused editable field (or stops
  // an active stream). Returns true if a new stream was triggered.
  bool HandleHotkeyPressed();

  raw_ptr<Profile> profile_;

  // Null if the Optimization Guide is not available for `profile_`.
  raw_ptr<optimization_guide::OptimizationGuideDecider>
      optimization_guide_decider_;

  PrefChangeRegistrar pref_change_registrar_;

  ConnectorComponentExtension connector_extension_;

  OnDeviceModelManager on_device_model_manager_;

  DictationMultiplexer multiplexer_;

  OnboardingManager onboarding_manager_;

  DictationLogBuffer log_buffer_;

  ReviewingPageStatusUiController reviewing_page_status_ui_controller_;

  std::unique_ptr<HotkeyManager> hotkey_manager_;

  struct SessionState {
    SessionState(SessionControllerDelegate& delegate,
                 tabs::TabInterface& tab,
                 SessionParams params);
    ~SessionState();

    SessionController controller_;
    base::WeakPtr<tabs::TabInterface> tab_;
    // Subscription to `controller_`'s SessionState changes, used to register
    // the global hotkey only while listening and to report the session ending.
    // Declared after `controller_` so that it is destroyed first.
    base::CallbackListSubscription session_state_subscription_;
  };
  std::optional<SessionState> session_;

  base::RepeatingCallbackList<void(tabs::TabInterface*)>
      dictation_tab_changed_callbacks_;

  base::RepeatingCallbackList<void(const content::GlobalDOMNodeId&)>
      session_ended_callbacks_;

  base::RepeatingCallbackList<void(bool)> availability_changed_callbacks_;
  bool last_notified_availability_ = false;
  bool notifying_observers_ = false;
};

}  // namespace dictation

#endif  // CHROME_BROWSER_DICTATION_DICTATION_KEYED_SERVICE_H_
