// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_ALERT_TAB_ALERT_CONTROLLER_H_
#define CHROME_BROWSER_UI_TABS_ALERT_TAB_ALERT_CONTROLLER_H_

#include <optional>
#include <set>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/enum_set.h"
#include "base/scoped_observation.h"
#include "chrome/browser/contextual_tasks/active_task_context_provider.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/ui/tabs/contents_observing_tab_feature.h"
#include "chrome/browser/vr/vr_tab_helper.h"
#include "components/tabs/public/tab_alert.h"
#include "components/tabs/public/tab_interface.h"
#include "extensions/buildflags/buildflags.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
namespace agents {
enum class TabActivityState;
}  // namespace agents
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

namespace content {
enum class WebContentsCapabilityType;
class WebContents;
}  // namespace content

namespace actor::ui {
enum class TabIndicatorStatus;
}  // namespace actor::ui

namespace tabs {

// Observes the corresponding web contents for the tab to keep track of all
// active alerts. Callers can subscribe and be notified when the tab alert that
// should be shown changes.
class TabAlertController
    : public tabs::ContentsObservingTabFeature,
      public MediaStreamCaptureIndicator::Observer,
      public vr::VrTabHelper::Observer,
      public contextual_tasks::ActiveTaskContextProvider::Observer {
 public:
  explicit TabAlertController(TabInterface& tab);
  TabAlertController(const TabAlertController&) = delete;
  TabAlertController& operator=(const TabAlertController&) = delete;
  ~TabAlertController() override;

  DECLARE_USER_DATA(TabAlertController);

  static const TabAlertController* From(const TabInterface* tab);
  static TabAlertController* From(TabInterface* tab);

  // Returns a localized string describing the `alert_state`.
  static std::u16string GetTabAlertStateText(const TabAlert alert_state);

  // Returns the corresponding string id for `alert_state`.
  static int GetAccessibleAlertStringId(const TabAlert alert_state);

  // Records metrics for when a tab is closed.
  static void RecordCloseTabMetrics(const TabAlert alert_state);

  using AlertToShowChangedCallback =
      base::RepeatingCallback<void(std::optional<TabAlert>)>;
  base::CallbackListSubscription AddAlertToShowChangedCallback(
      AlertToShowChangedCallback callback);

  // Notifies subscribers whenever the set of active alerts changes, even if
  // the highest-priority alert returned by `GetAlertToShow()` is unchanged.
  base::CallbackListSubscription AddActiveAlertsChangedCallback(
      base::RepeatingClosure callback);

  std::optional<TabAlert> GetAlertToShow() const;
  // Gets all active tab alerts that is sorted from highest priority
  // to lowest priority to be shown.
  std::vector<TabAlert> GetAllActiveAlerts() const;

  // Returns true if `alert` is currently active for this tab and false
  // otherwise.
  bool IsAlertActive(TabAlert alert) const;

  // WebContentsObserver:
  void OnDiscardContents(TabInterface* tab_interface,
                         content::WebContents* old_contents,
                         content::WebContents* new_contents) override;
  void OnCapabilityTypesChanged(
      content::WebContentsCapabilityType capability_type,
      bool used) override;
  void MediaPictureInPictureChanged(bool is_picture_in_picture) override;
  void DidUpdateAudioMutingState(bool muted) override;

  // MediaStreamCaptureIndicator::Observer:
  void OnIsCapturingVideoChanged(content::WebContents* contents,
                                 bool is_capturing_video) override;
  void OnIsCapturingAudioChanged(content::WebContents* contents,
                                 bool is_capturing_audio) override;
  void OnIsBeingMirroredChanged(content::WebContents* contents,
                                bool is_being_mirrored) override;
  void OnIsCapturingWindowChanged(content::WebContents* contents,
                                  bool is_capturing_window) override;
  void OnIsCapturingDisplayChanged(content::WebContents* contents,
                                   bool is_capturing_display) override;

  // VrTabHelper::Observer:
  void OnIsContentDisplayedInHeadsetChanged(bool state) override;

  // contextual_tasks::ActiveTaskContextProvider::Observer:
  void OnContextTabsChanged(
      const std::set<tabs::TabHandle>& context_tabs) override;
  void OnActiveTaskContextProviderDestroyed() override;

 private:
  class ScopedAlertNotifier;

  void OnGlicSharingStateChange(bool is_sharing);
  void OnGlicAccessingStateChange(bool is_accessing);

  void OnActorTabIndicatorStateChanged(
      actor::ui::TabIndicatorStatus tab_indicator_state);
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  void OnAgentActivityStateChanged(agents::TabActivityState activity_state);
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  void OnRecentlyAudibleStateChanged(bool was_audible);
  void OnChildAlertsStateChange();
  void MaybeObserveActiveTaskContextProvider();
  void OnTabWillDetach(TabInterface* tab_interface,
                       TabInterface::DetachReason reason);
  void OnTabDidInsert(TabInterface* tab_interface);

  // Adds `alert` to the set of already active alerts for this tab if it isn't
  // currently active. Otherwise, removes `alert` from the set and is considered
  // inactive.
  void UpdateAlertState(TabAlert alert, bool is_active);
  // Updates the set of active alerts with the currently active media alerts for
  // this tab.
  void UpdateMediaAlert();

  using AlertToShowChangedCallbackList =
      base::RepeatingCallbackList<void(std::optional<TabAlert>)>;
  AlertToShowChangedCallbackList alert_to_show_changed_callbacks_;
  base::RepeatingClosureList active_alerts_changed_callbacks_;

  // Maintains all active tab alerts for this tab.
  base::EnumSet<TabAlert> active_alerts_;

  // Observes the MediaStreamCaptureIndicator so the alert controller will be
  // notified when a media stream capture has changed.
  base::ScopedObservation<MediaStreamCaptureIndicator,
                          MediaStreamCaptureIndicator::Observer>
      media_stream_capture_indicator_observation_{this};

  // Observes the VrTabHelper so that the controller will be notified when a tab
  // is displaying content to a headset.
  base::ScopedObservation<vr::VrTabHelper, vr::VrTabHelper::Observer>
      vr_tab_helper_observation_{this};

  // Observes the ActiveTaskContextProvider so that the controller will be
  // notified when the tab is shared with AI Mode.
  base::ScopedObservation<contextual_tasks::ActiveTaskContextProvider,
                          contextual_tasks::ActiveTaskContextProvider::Observer>
      active_task_context_provider_observation_{this};

  // Subscriptions to be notified when an alert status has changed.
  base::CallbackListSubscription recently_audible_subscription_;
  std::vector<base::CallbackListSubscription> callback_subscriptions_;
  base::ScopedClosureRunner actor_tab_indicator_callback_runner_;

  ui::ScopedUnownedUserData<TabAlertController> scoped_unowned_user_data_;
};
}  // namespace tabs

#endif  // CHROME_BROWSER_UI_TABS_ALERT_TAB_ALERT_CONTROLLER_H_
