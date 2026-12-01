// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/context_hub/record_replay/record_replay_side_panel_coordinator.h"

#include <memory>
#include <utility>

#include "base/callback_list.h"
#include "base/check_deref.h"
#include "base/memory/raw_ref.h"
#include "base/strings/strcat.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/context_hub/record_replay/record_replay_side_panel_coordinator_factory.h"
#include "chrome/browser/context_hub/record_replay/skill_recording_service.h"
#include "chrome/browser/context_hub/record_replay/skill_recording_service_factory.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"
#include "chrome/browser/ui/browser_manager_service.h"
#include "chrome/browser/ui/browser_manager_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/side_panel/mock_side_panel_ui.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom-features.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/browser/visibility.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/speech/cros_speech_recognition_service_factory.h"  // nogncheck
#else
#include "chrome/browser/speech/speech_recognition_service_factory.h"
#endif

namespace context_hub {
namespace {

using ::testing::_;
using ::testing::NiceMock;
using ::testing::Return;

void DisableSpeechRecognitionForTest(TestingProfile& profile) {
#if BUILDFLAG(IS_CHROMEOS)
  CrosSpeechRecognitionServiceFactory::GetInstanceForTest()->SetTestingFactory(
      &profile, ProfileKeyedServiceFactory::TestingFactory());
#else
  SpeechRecognitionServiceFactory::GetInstanceForTest()->SetTestingFactory(
      &profile, ProfileKeyedServiceFactory::TestingFactory());
#endif
}

class ScopedCoordinatorTestWindow {
 public:
  // `profile` must be non-null and must outlive this helper.
  explicit ScopedCoordinatorTestWindow(
      Profile* profile,
      BrowserWindowInterface::Type type =
          BrowserWindowInterface::Type::TYPE_NORMAL,
      bool register_with_manager = true)
      : profile_(CHECK_DEREF(profile)),
        tab_strip_model_(&tab_strip_delegate_, profile),
        registry_(&mock_bwi_),
        side_panel_ui_(mock_bwi_.GetUnownedUserDataHost()) {
    ON_CALL(mock_bwi_, GetProfile()).WillByDefault(Return(&profile_.get()));
    ON_CALL(mock_bwi_, GetType()).WillByDefault(Return(type));
    ON_CALL(mock_bwi_, IsDeleteScheduled()).WillByDefault([this]() {
      return delete_scheduled_;
    });
    ON_CALL(mock_bwi_, GetTabStripModel())
        .WillByDefault(Return(&tab_strip_model_));
    ON_CALL(mock_bwi_, RegisterDidBecomeActive(_))
        .WillByDefault(
            [this](BrowserWindowInterface::DidBecomeActiveCallback cb) {
              return active_callbacks_.Add(std::move(cb));
            });
    ON_CALL(mock_bwi_, RegisterBrowserDidClose(_))
        .WillByDefault(
            [this](BrowserWindowInterface::BrowserDidCloseCallback cb) {
              return close_callbacks_.Add(std::move(cb));
            });
    ON_CALL(side_panel_ui_, IsSidePanelEntryShowing(_, _))
        .WillByDefault(Return(false));

    if (register_with_manager) {
      BrowserManagerServiceFactory::GetForProfile(&profile_.get())
          ->AddBrowserForTesting(&mock_bwi_);
    }
  }

  ScopedCoordinatorTestWindow(const ScopedCoordinatorTestWindow&) = delete;
  ScopedCoordinatorTestWindow& operator=(const ScopedCoordinatorTestWindow&) =
      delete;

  ~ScopedCoordinatorTestWindow() {
    tab_strip_model_.CloseAllTabs();
    close_callbacks_.Notify(&mock_bwi_);
  }

  BrowserWindowInterface* bwi() { return &mock_bwi_; }
  SidePanelRegistry& registry() { return registry_; }
  NiceMock<MockSidePanelUI>& side_panel_ui() { return side_panel_ui_; }

  void Activate() { active_callbacks_.Notify(&mock_bwi_); }
  void CloseAllTabs() { tab_strip_model_.CloseAllTabs(); }
  void set_delete_scheduled(bool scheduled) { delete_scheduled_ = scheduled; }

  void AddOpenTab() {
    std::unique_ptr<content::WebContents> web_contents =
        content::WebContentsTester::CreateTestWebContents(&profile_.get(),
                                                          nullptr);
    tab_strip_model_.AppendWebContents(std::move(web_contents),
                                       /*foreground=*/true);
  }

 private:
  const raw_ref<Profile> profile_;
  bool delete_scheduled_ = false;
  TestTabStripModelDelegate tab_strip_delegate_;
  TabStripModel tab_strip_model_;
  NiceMock<MockBrowserWindowInterface> mock_bwi_;
  base::RepeatingCallbackList<void(BrowserWindowInterface*)> active_callbacks_;
  base::RepeatingCallbackList<void(BrowserWindowInterface*)> close_callbacks_;
  SidePanelRegistry registry_;
  NiceMock<MockSidePanelUI> side_panel_ui_;
};

class RecordReplaySidePanelCoordinatorTest : public testing::Test {
 public:
  RecordReplaySidePanelCoordinatorTest()
      : feature_list_(browser::context_hub::mojom::kRecordReplay) {
    DisableSpeechRecognitionForTest(profile_);
  }

  RecordReplaySidePanelCoordinatorTest(
      const RecordReplaySidePanelCoordinatorTest&) = delete;
  RecordReplaySidePanelCoordinatorTest& operator=(
      const RecordReplaySidePanelCoordinatorTest&) = delete;
  ~RecordReplaySidePanelCoordinatorTest() override = default;

 protected:
  static SidePanelEntryKey RecordReplayKey() {
    return SidePanelEntryKey(SidePanelEntryId::kRecordReplay);
  }

  RecordReplaySidePanelCoordinator& coordinator() {
    return CHECK_DEREF(
        RecordReplaySidePanelCoordinatorFactory::GetForProfile(&profile_));
  }

  SkillRecordingService& service() {
    return CHECK_DEREF(SkillRecordingServiceFactory::GetForProfile(&profile_));
  }

  // Must be initialized before `task_environment_` (and destroyed after) to
  // avoid racing with ThreadPool workers reading the global `FeatureList`.
  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  tabs::TabModel::PreventFeatureInitializationForTesting prevent_tab_features_;
  TestingProfile profile_;
};

TEST_F(RecordReplaySidePanelCoordinatorTest,
       RegistersEntryAndRespectsUserDismissalAcrossWindows) {
  TestingProfile other_profile;
  DisableSpeechRecognitionForTest(other_profile);

  ScopedCoordinatorTestWindow window1(&profile_);
  ScopedCoordinatorTestWindow window2(&profile_);
  ScopedCoordinatorTestWindow popup_window(
      &profile_, BrowserWindowInterface::Type::TYPE_POPUP);
  ScopedCoordinatorTestWindow other_profile_window(&other_profile);
  window1.AddOpenTab();
  window2.AddOpenTab();
  window1.Activate();

  const SidePanelEntryKey key = RecordReplayKey();

  // Starting recording registers the entry and opens the side panel only on the
  // active window (`window1`).
  EXPECT_CALL(window1.side_panel_ui(), Show(key, _, _)).Times(1);
  EXPECT_CALL(window2.side_panel_ui(), Show(key, _, _)).Times(0);
  service().StartRecording();
  testing::Mock::VerifyAndClearExpectations(&window1.side_panel_ui());
  testing::Mock::VerifyAndClearExpectations(&window2.side_panel_ui());

  SidePanelEntry* entry1 = window1.registry().GetEntryForKey(key);
  ASSERT_NE(entry1, nullptr);
  EXPECT_EQ(entry1->type(), SidePanelType::kToolbar);
  EXPECT_FALSE(entry1->should_show_header());
  EXPECT_FALSE(entry1->should_show_ephemerally_in_toolbar());

  // Popups, other profiles, and closing windows are rejected.
  EXPECT_CALL(popup_window.side_panel_ui(), Show(key, _, _)).Times(0);
  EXPECT_CALL(other_profile_window.side_panel_ui(), Show(key, _, _)).Times(0);
  coordinator().ShowForBrowser(popup_window.bwi());
  coordinator().ShowForBrowser(other_profile_window.bwi());
  window2.set_delete_scheduled(true);
  EXPECT_CALL(window2.side_panel_ui(), Show(key, _, _)).Times(0);
  coordinator().ShowForBrowser(window2.bwi());
  window2.set_delete_scheduled(false);
  testing::Mock::VerifyAndClearExpectations(&popup_window.side_panel_ui());
  testing::Mock::VerifyAndClearExpectations(
      &other_profile_window.side_panel_ui());
  testing::Mock::VerifyAndClearExpectations(&window2.side_panel_ui());

  // Calling `CloseForBrowser()` when the entry is not showing (or on null /
  // another profile) must not dismiss the session.
  EXPECT_CALL(window2.side_panel_ui(), Close(_, _)).Times(0);
  EXPECT_CALL(other_profile_window.side_panel_ui(), Close(_, _)).Times(0);
  coordinator().CloseForBrowser(nullptr);
  coordinator().CloseForBrowser(other_profile_window.bwi());
  coordinator().CloseForBrowser(window2.bwi());

  // Focusing `window2` while recording still opens the side panel in `window2`.
  EXPECT_CALL(window2.side_panel_ui(), Show(key, _, _)).Times(1);
  window2.Activate();
  testing::Mock::VerifyAndClearExpectations(&window2.side_panel_ui());

  // Replacing the entry or hiding during window teardown does not mark the
  // session dismissed.
  entry1->OnEntryWillHide(SidePanelEntryHideReason::kReplaced);
  window1.set_delete_scheduled(true);
  entry1->OnEntryWillHide(SidePanelEntryHideReason::kSidePanelClosed);
  window1.set_delete_scheduled(false);
  EXPECT_CALL(window2.side_panel_ui(), Show(key, _, _)).Times(1);
  window2.Activate();
  testing::Mock::VerifyAndClearExpectations(&window2.side_panel_ui());

  // User-initiated hide (`kSidePanelClosed` while window is open with tabs)
  // marks the session dismissed.
  entry1->OnEntryWillHide(SidePanelEntryHideReason::kSidePanelClosed);
  EXPECT_CALL(window2.side_panel_ui(), Show(key, _, _)).Times(0);
  window2.Activate();
  testing::Mock::VerifyAndClearExpectations(&window2.side_panel_ui());

  // Explicitly calling `ShowForBrowser()` on an ineligible browser does not
  // clear dismissal; calling it on a valid browser clears dismissal and shows.
  coordinator().ShowForBrowser(popup_window.bwi());
  EXPECT_CALL(window2.side_panel_ui(), Show(key, _, _)).Times(0);
  window2.Activate();
  testing::Mock::VerifyAndClearExpectations(&window2.side_panel_ui());

  EXPECT_CALL(window2.side_panel_ui(), Show(key, _, _)).Times(1);
  coordinator().ShowForBrowser(window2.bwi());
  testing::Mock::VerifyAndClearExpectations(&window2.side_panel_ui());

  // Closing the side panel via `CloseForBrowser()` when showing closes it and
  // marks the session dismissed again.
  ON_CALL(window2.side_panel_ui(),
          IsSidePanelEntryShowing(key, /*for_tab=*/false))
      .WillByDefault(Return(true));
  EXPECT_CALL(window2.side_panel_ui(),
              Close(SidePanelEntryHideReason::kSidePanelClosed,
                    /*suppress_animations=*/false))
      .Times(1);
  coordinator().CloseForBrowser(window2.bwi());
  testing::Mock::VerifyAndClearExpectations(&window2.side_panel_ui());

  EXPECT_CALL(window2.side_panel_ui(),
              Close(SidePanelEntryHideReason::kSidePanelClosed,
                    /*suppress_animations=*/true))
      .Times(1);
  coordinator().CloseForBrowser(window2.bwi(), /*suppress_animations=*/true);
  testing::Mock::VerifyAndClearExpectations(&window2.side_panel_ui());

  EXPECT_CALL(window1.side_panel_ui(), Show(key, _, _)).Times(0);
  window1.Activate();
  testing::Mock::VerifyAndClearExpectations(&window1.side_panel_ui());

  // Starting a new recording session clears dismissal and opens the panel.
  service().StopRecording();
  EXPECT_CALL(window1.side_panel_ui(), Show(key, _, _)).Times(1);
  service().StartRecording();
  service().StopRecording();
}

TEST_F(RecordReplaySidePanelCoordinatorTest,
       CreateSidePanelWebViewSetsBrowserWindowInterface) {
  ScopedCoordinatorTestWindow window(&profile_);
  const SidePanelEntryKey key = RecordReplayKey();

  EXPECT_CALL(window.side_panel_ui(), Show(key, _, _)).Times(1);
  coordinator().ShowForBrowser(window.bwi());

  SidePanelEntry* entry = window.registry().GetEntryForKey(key);
  ASSERT_NE(entry, nullptr);

  std::unique_ptr<views::View> content = entry->GetContent();
  views::WebView* web_view = views::AsViewClass<views::WebView>(content.get());
  ASSERT_NE(web_view, nullptr);
  content::WebContents* web_contents = web_view->GetWebContents();
  ASSERT_NE(web_contents, nullptr);
  EXPECT_EQ(webui::GetBrowserWindowInterface(web_contents), window.bwi());
  EXPECT_EQ(web_contents->GetVisibleURL(),
            GURL(base::StrCat({chrome::kChromeUIContextHubURL,
                               "?side_panel=1#record-replay"})));

  // Attaching, removing, and re-attaching the cached view updates WebContents
  // visibility via `RecordReplaySidePanelWebView::ViewHierarchyChanged()`.
  views::View parent;
  views::View* added = parent.AddChildView(std::move(content));
  EXPECT_EQ(web_contents->GetVisibility(), content::Visibility::VISIBLE);
  std::unique_ptr<views::View> removed = parent.RemoveChildViewT(added);
  EXPECT_EQ(web_contents->GetVisibility(), content::Visibility::HIDDEN);
  parent.AddChildView(std::move(removed));
  EXPECT_EQ(web_contents->GetVisibility(), content::Visibility::VISIBLE);
}

TEST_F(RecordReplaySidePanelCoordinatorTest,
       ShutdownPreventsPostShutdownReobservation) {
  ScopedCoordinatorTestWindow window(&profile_);
  window.Activate();

  const SidePanelEntryKey key = RecordReplayKey();
  EXPECT_CALL(window.side_panel_ui(), Show(key, _, _)).Times(1);
  service().StartRecording();
  testing::Mock::VerifyAndClearExpectations(&window.side_panel_ui());

  service().Shutdown();

  // Late calls after service shutdown must be ignored rather than re-observing
  // or showing entries after `browser_collection_observation_` was reset.
  EXPECT_CALL(window.side_panel_ui(), Show(key, _, _)).Times(0);
  EXPECT_CALL(window.side_panel_ui(), Close(_, _)).Times(0);
  coordinator().ShowForBrowser(window.bwi());
  coordinator().CloseForBrowser(window.bwi());
}

TEST_F(RecordReplaySidePanelCoordinatorTest,
       HandlesEntryDeregistrationBeforeBrowserCloseWithoutDangling) {
  ScopedCoordinatorTestWindow window(&profile_);
  const SidePanelEntryKey key = RecordReplayKey();

  EXPECT_CALL(window.side_panel_ui(), Show(key, _, _)).Times(1);
  coordinator().ShowForBrowser(window.bwi());
  ASSERT_NE(window.registry().GetEntryForKey(key), nullptr);

  // Deregistering and destroying the `SidePanelEntry` before browser close or
  // service shutdown must not leave a dangling pointer in the coordinator.
  EXPECT_TRUE(window.registry().Deregister(key));
  EXPECT_EQ(window.registry().GetEntryForKey(key), nullptr);
}

TEST_F(RecordReplaySidePanelCoordinatorTest,
       OnRecordingStartedFallsBackToNormalBrowserWhenPopupIsActive) {
  ScopedCoordinatorTestWindow normal_window(&profile_);
  ScopedCoordinatorTestWindow popup_window(
      &profile_, BrowserWindowInterface::Type::TYPE_POPUP);
  normal_window.Activate();
  popup_window.Activate();

  const SidePanelEntryKey key = RecordReplayKey();
  EXPECT_CALL(normal_window.side_panel_ui(), Show(key, _, _)).Times(1);
  EXPECT_CALL(popup_window.side_panel_ui(), Show(key, _, _)).Times(0);
  service().StartRecording();
  service().StopRecording();
}

TEST_F(RecordReplaySidePanelCoordinatorTest,
       OnEntryWillHideIgnoredWhenTabStripIsEmptyDuringTeardown) {
  ScopedCoordinatorTestWindow window1(&profile_);
  ScopedCoordinatorTestWindow window2(&profile_);
  window1.AddOpenTab();
  window2.AddOpenTab();
  window1.Activate();

  const SidePanelEntryKey key = RecordReplayKey();
  EXPECT_CALL(window1.side_panel_ui(), Show(key, _, _)).Times(1);
  service().StartRecording();
  testing::Mock::VerifyAndClearExpectations(&window1.side_panel_ui());

  SidePanelEntry* entry1 = window1.registry().GetEntryForKey(key);
  ASSERT_NE(entry1, nullptr);

  // Closing all tabs in `window1` before `IsDeleteScheduled()` is set causes
  // `kSidePanelClosed` during teardown, which must not dismiss the session.
  window1.CloseAllTabs();
  entry1->OnEntryWillHide(SidePanelEntryHideReason::kSidePanelClosed);

  EXPECT_CALL(window2.side_panel_ui(), Show(key, _, _)).Times(1);
  window2.Activate();
  service().StopRecording();
}

TEST_F(RecordReplaySidePanelCoordinatorTest,
       ExplicitShowOverridesShowingStateToCancelCloseAnimation) {
  ScopedCoordinatorTestWindow window(&profile_);
  window.Activate();

  const SidePanelEntryKey key = RecordReplayKey();
  // Simulate an entry that still reports showing (e.g. while a close animation
  // is in progress in `SidePanelCoordinator`).
  ON_CALL(window.side_panel_ui(),
          IsSidePanelEntryShowing(key, /*for_tab=*/false))
      .WillByDefault(Return(true));

  // Explicit `OnRecordingStarted()` and `ShowForBrowser()` must still call
  // `Show(key)` so `SidePanelCoordinator` cancels any in-flight close.
  EXPECT_CALL(window.side_panel_ui(), Show(key, _, _)).Times(1);
  service().StartRecording();
  testing::Mock::VerifyAndClearExpectations(&window.side_panel_ui());

  EXPECT_CALL(window.side_panel_ui(), Show(key, _, _)).Times(1);
  coordinator().ShowForBrowser(window.bwi());
  testing::Mock::VerifyAndClearExpectations(&window.side_panel_ui());

  // Passive `OnBrowserActivated()` should not call `Show(key)` again when the
  // entry is already showing.
  EXPECT_CALL(window.side_panel_ui(), Show(key, _, _)).Times(0);
  window.Activate();
  service().StopRecording();
}

TEST_F(RecordReplaySidePanelCoordinatorTest,
       CleansUpUnregisteredBrowserOnCloseWithoutDangling) {
  const SidePanelEntryKey key = RecordReplayKey();
  {
    // Not registered in `BrowserManagerService` / `ProfileBrowserCollection`.
    ScopedCoordinatorTestWindow unregistered_window(
        &profile_, BrowserWindowInterface::Type::TYPE_NORMAL,
        /*register_with_manager=*/false);
    EXPECT_CALL(unregistered_window.side_panel_ui(), Show(key, _, _)).Times(1);
    coordinator().ShowForBrowser(unregistered_window.bwi());
    ASSERT_NE(unregistered_window.registry().GetEntryForKey(key), nullptr);
  }
  // `unregistered_window`'s destructor fires `RegisterBrowserDidClose`;
  // shutting down the coordinator afterwards must not touch a dangling pointer.
  coordinator().Shutdown();
}

}  // namespace
}  // namespace context_hub
