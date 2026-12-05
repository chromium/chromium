// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_PUBLIC_GLIC_KEYED_SERVICE_H_
#define CHROME_BROWSER_GLIC_PUBLIC_GLIC_KEYED_SERVICE_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "build/build_config.h"
#include "chrome/browser/glic/common/local_hotkey_manager.h"
#include "chrome/browser/glic/glic_metrics.h"
#include "chrome/browser/glic/glic_warming_checks.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/glic_warming_scheduler.h"
#include "chrome/browser/glic/host/glic_web_client_access.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_passkeys.h"
#include "chrome/browser/glic/public/glic_window_invocation_tracker.h"
#include "chrome/common/actor.mojom-forward.h"
#include "chrome/common/actor_webui.mojom-forward.h"
#include "components/autofill/core/browser/integrators/actor/actor_form_filling_types.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "services/metrics/public/cpp/ukm_source_id.h"

class BrowserWindowInterface;
class Profile;
class ProfileManager;

namespace actor {
class ActorKeyedService;
}  // namespace actor

namespace signin {
class IdentityManager;
}  // namespace signin

namespace glic {

class AuthController;
class ContextualCueingService;
class GlicActivityManager;
class GlicActivityManagerImpl;
class LegacyGlicActivityManager;
class GlicActorPolicyChecker;
class GlicEnabling;
class GlicMetrics;
class GlicProfileManager;
class GlicProviderSpec;
class GlicShareImageHandler;
class GlicClientDataStorage;
class GlicTabDataObserver;
class GlicTabFaviconObserver;
class GlicInstanceCoordinator;
class GlicInstanceCoordinatorImpl;
class GlicExperimentalOptInController;
class GlicExperimentalTriggeringTransportHandlerFactory;
#if BUILDFLAG(IS_ANDROID)
class MicPermissionUi;
#else
class GlicDrivePickerManager;
#endif

enum class GlicPrewarmingChecksResult;

// The GlicKeyedService is created for each eligible (i.e. non-incognito,
// non-system, etc.) browser profile if Glic flags are enabled, regardless
// of whether the profile is enabled or disabled at runtime (currently
// possible via enterprise policy). This is required on disabled profiles
// since pieces of this service are the ones that monitor this runtime
// preference for changes and cause the UI to respond to it.
class GlicKeyedService : public KeyedService, public base::SupportsUserData {
 public:
  explicit GlicKeyedService(
      Profile* profile,
      signin::IdentityManager* identity_manager,
      ProfileManager* profile_manager,
      GlicProfileManager* glic_profile_manager,
      glic::ContextualCueingService* contextual_cueing_service,
      actor::ActorKeyedService* actor_keyed_service);
  GlicKeyedService(const GlicKeyedService&) = delete;
  GlicKeyedService& operator=(const GlicKeyedService&) = delete;
  ~GlicKeyedService() override;

  // Returns this profile's provider spec. Its values don't change for the
  // lifetime of the profile.
  const GlicProviderSpec& provider_spec() const;

#if BUILDFLAG(IS_ANDROID)
  // Returns a Java object of the type GlicKeyedService for the given
  // GlicKeyedService.
  static base::android::ScopedJavaLocalRef<jobject> GetJavaObject(
      GlicKeyedService* glic_keyed_service);
  bool IsGlicShortcutActive();
  bool IsBottomBarEnabled();

  class GlicNudgeController* GetOrCreateNudgeController(
      BrowserWindowInterface* browser);

  // Returns the microphone permission UI used by Glic panels.
  MicPermissionUi& GetMicPermissionUi();
  void SetMicPermissionUiForTesting(
      std::unique_ptr<MicPermissionUi> mic_permission_ui);
#endif  // BUILDFLAG(IS_ANDROID)

  // Convenience method, may return nullptr.
  static GlicKeyedService* Get(content::BrowserContext* context);

  // Returns whether NoWebview mode is enabled for `context`. Returns false if
  // `context` is null, ineligible for Glic, or has NoWebview disabled.
  static bool IsNoWebviewEnabled(content::BrowserContext* context);

  // KeyedService
  void Shutdown() override;

  // Show, summon or activate the panel. If `bwi` is non-null, attach the panel
  // to its Browser.
  virtual void ShowUI(BrowserWindowInterface* bwi,
                      mojom::InvocationSource source);

  // Show, summon or activate the panel, or close it if it's already active and
  // prevent_close is false. If `bwi` is non-null, attach the panel to its
  // Browser.
  // TODO(b:448888544): remove `prevent_close` in favor of ShowUI.

  virtual void ToggleUI(BrowserWindowInterface* bwi,
                        bool prevent_close,
                        mojom::InvocationSource source);

  // Returns whether `ToggleUI(bwi, /*prevent_close=*/false, ...)` would close a
  // panel rather than open one.
  virtual bool WouldToggleUIClose(BrowserWindowInterface* bwi) const;

  // Invokes Glic with the given options and automatically submits the prompt.
  // Access is restricted to authorized callers via InvokeWithAutoSubmitPasskey.
  // Virtual for testing.
  virtual GlicInvocationHandle InvokeWithAutoSubmit(
      InvokeWithAutoSubmitPasskey auto_submit_passkey,
      GlicInvokeOptions options);

  virtual GlicInvocationHandle InvokeWithAutoSubmit(
      InvokeWithAutoSubmitPasskey auto_submit_passkey,
      GlicInvokeOptions options,
      GlicInvokeWithAutoSubmitOptions auto_submit_options);

  virtual GlicInvocationHandle Invoke(GlicInvokeOptions options);

  // Close the active embedder and clear contents for an instance associated
  // with this render frame host.
  void CloseAndShutdown(content::RenderFrameHost* render_frame_host);

  // Cancels in-flight invocations and active actor tasks, closes all Glic UI
  // embedders and desktop `GlicModal` dialogs (including opt-in and Skills
  // dialogs), and hibernates all instances for locked fullscreen mode.
  void CloseAllForLockedFullscreen();

  // Registers a callback notified whenever `CloseAllForLockedFullscreen()` runs
  // on entering ChromeOS locked fullscreen mode.
  base::CallbackListSubscription AddCloseAllForLockedFullscreenCallback(
      base::RepeatingClosure callback);

  GlicEnabling& enabling() { return *enabling_.get(); }

  GlicMetrics* metrics() { return metrics_.get(); }

  virtual GlicExperimentalOptInController& opt_in_controller();

  virtual GlicInstanceCoordinator& instance_coordinator() const;

  // Return a `GlicActiveInstanceSharingManager` which tracks the sharing state
  // for whichever instance is active. Please prefer to use the sharing manager
  // on the `GlicInstance` if you don't need one that automatically tracks the
  // active instance.
  GlicSharingManagerInternal& active_instance_sharing_manager();

  // Returns true if `bwi` has a glic panel showing for its active tab. Virtual
  // for testing.
  virtual bool IsPanelShowingForBrowser(
      const BrowserWindowInterface& bwi) const;

  void SetContextAccessIndicator(bool show);

  // Callback for changes to the context access indicator status.
  using ContextAccessIndicatorChangedCallback =
      base::RepeatingCallback<void(bool)>;

  // Registers a callback to be called any time the context access indicator
  // status changes. This is used to update UI effects on the focused tab
  // depending on whether the client has requested the indicators or not.
  base::CallbackListSubscription AddContextAccessIndicatorStatusChangedCallback(
      ContextAccessIndicatorChangedCallback callback);

  // Returns whether the context access indicator should be shown for the web
  // contents. True iff the web contents is considered focused by
  // GlicFocusedTabManager and the web client has enabled the context access
  // indicator.
  bool IsContextAccessIndicatorShown(const content::WebContents* contents);

  bool is_context_access_indicator_enabled() const {
    return is_context_access_indicator_enabled_;
  }

  // CreateTab is used by both the FRE page and the glic web client to open a
  // URL in a new tab. The source is the RenderFrameHost of the Glic
  // instance that is requesting the navigation - this gets set as the
  // navigation handle's opener param.
  tabs::TabInterface* CreateTab(
      const ::GURL& url,
      bool open_in_background,
      const std::optional<int32_t>& window_id,
      glic::mojom::WebClientHandler::CreateTabCallback callback);

  // Called when an instance is shown, to record profile-level invocation and
  // onboarding metrics. `source_id` is the UKM source of the tab it was
  // invoked on.
  void OnInstanceInvoked(mojom::InvocationSource source,
                         ukm::SourceId source_id);

  // Called when the FRE opt-in content is rendered to the user, to record the
  // profile-level onboarding funnel step.
  void OnFreOptInShown(ukm::SourceId source_id);

  // Called when the user accepts the consumer FRE to record profile-level
  // FRE-to-first-query metrics. Routed here so callers don't depend on
  // GlicMetrics directly.
  void OnFreAccepted();

  // Called when the web client reports submitted user input, to record
  // profile-level metrics and notify the user-input-submitted callbacks.
  // `source_id` is the UKM source of the focused tab.
  void OnUserInputSubmitted(glic::mojom::WebClientMode mode,
                            ukm::SourceId source_id);

  // Called when the web client reports a response stopped, to record
  // profile-level first-response-after-FRE metrics.
  void OnResponseStopped(mojom::ResponseStopCause cause);

  // Registers a callback to be called any time user input is submitted in the
  // client. This is used to update UI effects on tabs that are being shared
  // with glic.
  base::CallbackListSubscription AddUserInputSubmittedCallback(
      base::RepeatingClosure callback);

  // Fetches the image for the context menu item (if possible, and potentially
  // scaling and reencoding) and sends the result to the web client as
  // additional data.
  void ShareContextImage(tabs::TabInterface* tab,
                         content::RenderFrameHost* frame,
                         const ::GURL& src_url);

  // Returns whether NoWebview mode is enabled for this profile.
  bool IsNoWebviewEnabled() const;

  // Null when IsNoWebviewEnabled() is true.
  AuthController* GetAuthController() { return auth_controller_.get(); }

  void AddPreloadCallback(base::OnceCallback<void()> callback);

  virtual void TryPreload(GlicWarmingTrigger trigger);
  void TryPreloadAfterDelay(GlicWarmingTrigger trigger);
  void Reload(content::RenderFrameHost* render_frame_host);
  // Archive the active embedder for an instance associated with this render
  // frame host.
  void Archive(content::RenderFrameHost* outermost_render_frame_host);
  Profile* profile() const { return profile_; }

  // Used only for testing purposes.
  void reset_profile_for_test() { profile_ = nullptr; }
  void ShowExperimentalOptInDialogForTesting(
      content::WebContents* web_contents);
  GlicWarmingScheduler& GetColdWarmingSchedulerForTesting() {
    return cold_warming_scheduler_;
  }

  base::WeakPtr<GlicKeyedService> GetWeakPtr();

  // Get the GlicInstance associated with the given browser's active tab, or
  // null if there is none. `bwi` can be null if preloaded with no browser open.
  GlicInstance* GetInstanceForActiveTab(BrowserWindowInterface* bwi);

  // Get the GlicInstance for a provided tab, or null if there is none.
  virtual GlicInstance* GetInstanceForTab(tabs::TabInterface* tab);

  GlicTabDataObserver& tab_data_observer() { return *tab_data_observer_; }
  GlicTabFaviconObserver& tab_favicon_observer() {
    return *tab_favicon_observer_;
  }
  GlicClientDataStorage& client_data_storage() { return *client_data_storage_; }

  using ActOnWebCapabilityChangedCallback = base::RepeatingCallback<void(bool)>;
  base::CallbackListSubscription AddActOnWebCapabilityChangedCallback(
      ActOnWebCapabilityChangedCallback callback);

  // Virtual for testing.
  virtual GlicActorPolicyChecker& actor_policy_checker();

  bool HasActorPolicyChecker() const { return !!actor_policy_checker_; }

  GlicActivityManager& activity_manager();
  LegacyGlicActivityManager& legacy_activity_manager();

#if !BUILDFLAG(IS_ANDROID)
  // Null when Drive picker is disabled by feature flag or provider spec.
  GlicDrivePickerManager* drive_picker_manager() {
    return drive_picker_manager_.get();
  }
#endif

 private:
  // A helper function to route GetZeroStateSuggestionsForFocusedTabCallback
  // callbacks.
  void OnZeroStateSuggestionsFetched(
      glic::mojom::ZeroStateSuggestionsPtr suggestions,
      glic::mojom::WebClientHandler::
          GetZeroStateSuggestionsForFocusedTabCallback callback,
      std::vector<std::string> returned_suggestions);

  void InitializeAfterConstruction();

  void FinishPreload(GlicWarmingTrigger trigger,
                     GlicPrewarmingChecksResult reason);

  void OnExperimentalTriggeringStateChanged();

#if BUILDFLAG(IS_ANDROID)
  void OnBrowserWindowClosed(BrowserWindowInterface* browser);
#endif

  // List of callbacks to be notified when the client requests a change to the
  // context access indicator status.
  base::RepeatingCallbackList<void(bool)>
      context_access_indicator_callback_list_;
  // The state of the context access indicator as set by the client.
  bool is_context_access_indicator_enabled_ = false;

  // List of callbacks to be notified when user input has been submitted.
  base::RepeatingClosureList user_input_submitted_callback_list_;

  // List of callbacks to be notified when entering ChromeOS locked fullscreen.
  base::RepeatingClosureList close_all_for_locked_fullscreen_callback_list_;

  raw_ptr<Profile> profile_;

  // Never null - GlicActorTaskManager, GlicInstanceCoordinatorImpl and
  // GlicEnabling hold a reference to this so it must be destroyed after them.
  std::unique_ptr<GlicActorPolicyChecker> actor_policy_checker_;

  std::unique_ptr<GlicEnabling> enabling_;
  std::unique_ptr<GlicMetrics> metrics_;
  std::unique_ptr<GlicExperimentalOptInController> opt_in_controller_;
  std::unique_ptr<GlicClientDataStorage> client_data_storage_;
  std::unique_ptr<GlicInstanceCoordinatorImpl> instance_coordinator_;
  std::unique_ptr<GlicActivityManagerImpl> activity_manager_;
  std::unique_ptr<LegacyGlicActivityManager> legacy_activity_manager_;
  std::unique_ptr<GlicShareImageHandler> share_image_handler_;

  const bool is_no_webview_enabled_;
  std::unique_ptr<AuthController> auth_controller_;

  GlicWarmingScheduler cold_warming_scheduler_;
  GlicWarmingScheduler gemini_web_warming_scheduler_;

  base::OnceCallback<void()> preload_callback_;

  std::unique_ptr<GlicTabDataObserver> tab_data_observer_;
  std::unique_ptr<GlicTabFaviconObserver> tab_favicon_observer_;
  std::unique_ptr<GlicExperimentalTriggeringTransportHandlerFactory>
      experimental_triggering_transport_handler_factory_;

  base::CallbackListSubscription experimental_triggering_state_subscription_;

#if !BUILDFLAG(IS_ANDROID)
  std::unique_ptr<GlicDrivePickerManager> drive_picker_manager_;
#endif

#if BUILDFLAG(IS_ANDROID)
  base::flat_map<BrowserWindowInterface*,
                 std::unique_ptr<class GlicSplitButtonController>>
      button_controllers_;
  base::flat_map<BrowserWindowInterface*, base::CallbackListSubscription>
      window_close_subscriptions_;
  std::unique_ptr<MicPermissionUi> mic_permission_ui_;
#endif

  base::WeakPtrFactory<GlicKeyedService> weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_PUBLIC_GLIC_KEYED_SERVICE_H_
