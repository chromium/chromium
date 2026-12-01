// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXT_HUB_RECORD_REPLAY_RECORD_REPLAY_SIDE_PANEL_COORDINATOR_H_
#define CHROME_BROWSER_CONTEXT_HUB_RECORD_REPLAY_RECORD_REPLAY_SIDE_PANEL_COORDINATOR_H_

#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/sequence_checker.h"
#include "chrome/browser/context_hub/record_replay/skill_recording_service.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_observer.h"
#include "components/keyed_service/core/keyed_service.h"

class BrowserWindowInterface;
class Profile;
class ProfileBrowserCollection;
class SidePanelEntry;
enum class SidePanelEntryHideReason;

namespace context_hub {

struct RecordingArtifacts;

// Profile-scoped `KeyedService` that registers the Record & Replay
// `SidePanelEntry` on normal browser windows and manages its visibility across
// active recording sessions.
class RecordReplaySidePanelCoordinator final
    : public KeyedService,
      public SkillRecordingService::Observer,
      public BrowserCollectionObserver,
      public SidePanelEntryObserver {
 public:
  // `profile` and `skill_recording_service` must be non-null and must outlive
  // this coordinator (or notify via `Shutdown()` /
  // `OnSkillRecordingServiceShuttingDown()` before destruction).
  RecordReplaySidePanelCoordinator(
      Profile* profile,
      SkillRecordingService* skill_recording_service);
  RecordReplaySidePanelCoordinator(const RecordReplaySidePanelCoordinator&) =
      delete;
  RecordReplaySidePanelCoordinator& operator=(
      const RecordReplaySidePanelCoordinator&) = delete;
  ~RecordReplaySidePanelCoordinator() override;

  // KeyedService:
  void Shutdown() override;

  // Clears any user dismissal for the current session and opens the Record &
  // Replay side panel in `browser`. `browser` may be null; if non-null and a
  // normal browser window belonging to `profile_`, it is retained until
  // `browser` closes.
  void ShowForBrowser(BrowserWindowInterface* browser);

  // Closes the Record & Replay side panel if currently showing in `browser`
  // and marks the current recording session dismissed. `browser` may be null.
  void CloseForBrowser(BrowserWindowInterface* browser,
                       bool suppress_animations = false);

  // SkillRecordingService::Observer:
  void OnRecordingStarted() override;
  void OnRecordingStopped(const RecordingArtifacts& artifacts) override;
  void OnSkillRecordingServiceShuttingDown() override;

  // BrowserCollectionObserver:
  void OnBrowserActivated(BrowserWindowInterface* browser) override;

  // SidePanelEntryObserver:
  void OnEntryWillHide(SidePanelEntry* entry,
                       SidePanelEntryHideReason reason) override;

 private:
  struct ObservedEntry {
    ObservedEntry(base::WeakPtr<SidePanelEntry> entry,
                  base::CallbackListSubscription browser_close_subscription);
    ObservedEntry(ObservedEntry&&);
    ObservedEntry& operator=(ObservedEntry&&);
    ~ObservedEntry();

    base::WeakPtr<SidePanelEntry> entry;
    base::CallbackListSubscription browser_close_subscription;
  };

  // `browser` may be null; if non-null and a normal browser window belonging to
  // `profile_`, it is retained in `observed_entries_` until `browser` closes.
  // When `force_show` is true, `SidePanelUI::Show()` is called even if the
  // entry currently reports showing (e.g. to cancel an in-flight close
  // animation).
  void EnsureRegisteredAndShow(BrowserWindowInterface* browser,
                               bool force_show);
  void OnTrackedBrowserClosed(BrowserWindowInterface* browser);
  void ClearObservedEntries();
  bool ShouldAutoShow() const;
  void MarkDismissedForCurrentSession();

  SEQUENCE_CHECKER(sequence_checker_);

  const raw_ref<Profile> profile_;
  raw_ptr<SkillRecordingService> skill_recording_service_ = nullptr;
  bool is_shut_down_ = false;
  bool is_dismissed_for_current_session_ = false;
  base::flat_map<raw_ptr<BrowserWindowInterface>, ObservedEntry>
      observed_entries_;

  base::ScopedObservation<ProfileBrowserCollection, BrowserCollectionObserver>
      browser_collection_observation_{this};
  base::ScopedObservation<SkillRecordingService,
                          SkillRecordingService::Observer>
      service_observation_{this};
};

}  // namespace context_hub

#endif  // CHROME_BROWSER_CONTEXT_HUB_RECORD_REPLAY_RECORD_REPLAY_SIDE_PANEL_COORDINATOR_H_
