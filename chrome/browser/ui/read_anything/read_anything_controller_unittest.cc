// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/read_anything/read_anything_controller.h"

#include <memory>
#include <optional>

#include "base/memory/weak_ptr.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/time/time.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/read_anything/read_anything_enums.h"
#include "chrome/browser/ui/read_anything/read_anything_immersive_activation_observer.h"
#include "chrome/browser/ui/read_anything/read_anything_lifecycle_observer.h"
#include "chrome/browser/ui/read_anything/read_anything_prefs.h"
#include "chrome/browser/ui/read_anything/read_anything_service_factory.h"
#include "chrome/browser/ui/side_panel/mock_side_panel_ui.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/webui/side_panel/read_anything/read_anything_untrusted_ui.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "chrome/common/read_anything/read_anything.mojom.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/visibility.h"
#include "content/public/test/scoped_web_ui_controller_factory_registration.h"
#include "pdf/buildflags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

using read_anything::mojom::ReadAnythingOpenTrigger;
using read_anything::mojom::ReadAnythingWebUiOwner;

namespace {

class MockReadAnythingImmersiveActivationObserver
    : public ReadAnythingImmersiveActivationObserver {
 public:
  MOCK_METHOD(void, OnShowImmersive, (ReadAnythingOpenTrigger), (override));
  MOCK_METHOD(void, OnCloseImmersive, (), (override));
};

class MockReadAnythingLifecycleObserver : public ReadAnythingLifecycleObserver {
 public:
  MOCK_METHOD(void,
              Activate,
              (bool active,
               ReadAnythingOpenTrigger trigger,
               std::optional<base::TimeDelta> completed_session_duration),
              (override));
  MOCK_METHOD(void, OnDestroyed, (), (override));
  MOCK_METHOD(void,
              OnPresentationTransitioned,
              (ReadAnythingOpenTrigger),
              (override));
};

}  // namespace

class ReadAnythingControllerUnitTest : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    // OnEntryShown() calls into ReadAnythingService, which loads extensions
    // that aren't available in unit tests. Use a null service instead.
    ReadAnythingServiceFactory::GetInstance()->SetTestingFactory(
        profile(), BrowserContextKeyedServiceFactory::TestingFactory());

    mock_browser_window_interface_ =
        std::make_unique<testing::NiceMock<MockBrowserWindowInterface>>();
    ON_CALL(*mock_browser_window_interface_, GetProfile())
        .WillByDefault(testing::Return(profile()));

    browser_window_features_ = std::make_unique<BrowserWindowFeatures>();
    ON_CALL(*mock_browser_window_interface_, GetFeatures())
        .WillByDefault(testing::ReturnRef(*browser_window_features_));

    mock_side_panel_ui_ = std::make_unique<testing::NiceMock<MockSidePanelUI>>(
        mock_browser_window_interface_->GetUnownedUserDataHost());
    ON_CALL(*mock_side_panel_ui_,
            Show(SidePanelEntryId::kReadAnything, testing::_, testing::_))
        .WillByDefault(
            [this]() { SetWebUiOwner(ReadAnythingWebUiOwner::kSidePanel); });
    ON_CALL(*mock_side_panel_ui_, Close).WillByDefault([this]() {
      SetWebUiOwner(ReadAnythingWebUiOwner::kController);
    });

    mock_tab_ = std::make_unique<tabs::MockTabInterface>();
    ON_CALL(*mock_tab_, GetContents())
        .WillByDefault(testing::Return(web_contents()));
    ON_CALL(*mock_tab_, IsInNormalWindow())
        .WillByDefault(testing::Return(true));
    ON_CALL(*mock_tab_, IsActivated()).WillByDefault(testing::Return(true));
    ON_CALL(*mock_tab_, GetBrowserWindowInterface())
        .WillByDefault(testing::Return(mock_browser_window_interface_.get()));
    ON_CALL(testing::Const(*mock_tab_), GetBrowserWindowInterface())
        .WillByDefault(testing::Return(mock_browser_window_interface_.get()));

    side_panel_registry_ = std::make_unique<SidePanelRegistry>(mock_tab_.get());

    controller_ = std::make_unique<ReadAnythingController>(
        mock_tab_.get(), side_panel_registry_.get());

    ON_CALL(mock_immersive_observer_, OnShowImmersive)
        .WillByDefault([this](ReadAnythingOpenTrigger trigger) {
          SetWebUiOwner(ReadAnythingWebUiOwner::kImmersiveOverlay);
        });
    ON_CALL(mock_immersive_observer_, OnCloseImmersive).WillByDefault([this]() {
      SetWebUiOwner(ReadAnythingWebUiOwner::kController);
    });

    controller_->AddImmersiveActivationObserver(&mock_immersive_observer_);
    controller_->AddObserver(&lifecycle_observer_);
  }

  void TearDown() override {
    if (controller_) {
      SetWebUiOwner(ReadAnythingWebUiOwner::kController);
      controller_->RemoveImmersiveActivationObserver(&mock_immersive_observer_);
      controller_->RemoveObserver(&lifecycle_observer_);
    }
    controller_.reset();
    side_panel_registry_.reset();
    mock_side_panel_ui_.reset();
    mock_tab_.reset();
    browser_window_features_.reset();
    mock_browser_window_interface_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  void ShowImmersiveUI(ReadAnythingOpenTrigger trigger) {
    controller_->ShowImmersiveUI(trigger);
  }
  void ShowInPreferredUI(ReadAnythingOpenTrigger trigger) {
    controller_->ShowInPreferredUI(trigger);
  }
  void ToggleUI(ReadAnythingOpenTrigger trigger) {
    controller_->ToggleUI(trigger);
  }
  void TogglePresentation(bool is_user_initiated) {
    controller_->TogglePresentation(is_user_initiated);
  }
  void SetWebUiOwner(ReadAnythingWebUiOwner new_owner) {
    controller_->set_web_ui_owner(new_owner);
  }
  void NotifyReadAnythingVisibilityChanged(content::Visibility visibility) {
    controller_->OnReadAnythingVisibilityChanged(visibility);
  }

  // Creates a WebUI wrapper, simulates it becoming visible and shown, and
  // returns ownership to the controller so the wrapper stays cached for reuse.
  base::WeakPtr<content::WebContents> CreateAndCacheShownWebUIWrapper(
      ReadAnythingWebUiOwner owner) {
    ReadAnythingContentsWrapper wrapper =
        controller_->GetOrCreateWebUIWrapper(owner);
    base::WeakPtr<content::WebContents> contents =
        wrapper->web_contents()->GetWeakPtr();
    NotifyReadAnythingVisibilityChanged(content::Visibility::VISIBLE);
    controller_->OnEntryShown(ReadAnythingOpenTrigger::kOmniboxChip);
    NotifyReadAnythingVisibilityChanged(content::Visibility::HIDDEN);
    controller_->TransferWebUiOwnership(std::move(wrapper), owner);
    controller_->OnEntryHidden();
    return contents;
  }

  void ExpectShowImmersiveOpensIn(ReadAnythingWebUiOwner expected) {
    base::HistogramTester histogram_tester;
    if (expected == ReadAnythingWebUiOwner::kSidePanel) {
      EXPECT_CALL(mock_immersive_observer_, OnShowImmersive).Times(0);
      EXPECT_CALL(*mock_side_panel_ui_,
                  Show(SidePanelEntryId::kReadAnything, testing::_, testing::_))
          .Times(1);
    } else {
      EXPECT_EQ(expected, ReadAnythingWebUiOwner::kImmersiveOverlay);
      EXPECT_CALL(mock_immersive_observer_,
                  OnShowImmersive(ReadAnythingOpenTrigger::kOmniboxChip))
          .Times(1);
      EXPECT_CALL(*mock_side_panel_ui_,
                  Show(SidePanelEntryId::kReadAnything, testing::_, testing::_))
          .Times(0);
    }
    ShowImmersiveUI(ReadAnythingOpenTrigger::kOmniboxChip);
    EXPECT_EQ(controller_->GetWebUiOwner(), expected);
    if (expected == ReadAnythingWebUiOwner::kSidePanel) {
      histogram_tester.ExpectUniqueSample(
          "Accessibility.ReadAnything.SidePanelTriggeredByEmptyState",
          ReadAnythingOpenTrigger::kOmniboxChip, 1);
    } else {
      histogram_tester.ExpectTotalCount(
          "Accessibility.ReadAnything.SidePanelTriggeredByEmptyState", 0);
    }
  }

  // Makes the hosts report to the controller when they show or hide Reading
  // Mode, like the real hosts. These tests only show the side panel by
  // switching presentations. Tests where a host fails to show override its
  // mock afterwards.
  void SimulateHostLifecycleEvents() {
    ON_CALL(*mock_side_panel_ui_,
            Show(SidePanelEntryId::kReadAnything, testing::_, testing::_))
        .WillByDefault([this]() {
          SetWebUiOwner(ReadAnythingWebUiOwner::kSidePanel);
          controller_->OnEntryShown(
              ReadAnythingOpenTrigger::kReadAnythingTogglePresentationButton);
        });
    ON_CALL(*mock_side_panel_ui_, Close).WillByDefault([this]() {
      SetWebUiOwner(ReadAnythingWebUiOwner::kController);
      controller_->OnEntryHidden();
    });
    ON_CALL(mock_immersive_observer_, OnShowImmersive)
        .WillByDefault([this](ReadAnythingOpenTrigger trigger) {
          SetWebUiOwner(ReadAnythingWebUiOwner::kImmersiveOverlay);
          controller_->OnEntryShown(trigger);
        });
    ON_CALL(mock_immersive_observer_, OnCloseImmersive).WillByDefault([this]() {
      SetWebUiOwner(ReadAnythingWebUiOwner::kController);
      controller_->OnEntryHidden();
    });
  }

  std::unique_ptr<testing::NiceMock<MockBrowserWindowInterface>>
      mock_browser_window_interface_;
  std::unique_ptr<BrowserWindowFeatures> browser_window_features_;
  std::unique_ptr<testing::NiceMock<MockSidePanelUI>> mock_side_panel_ui_;
  std::unique_ptr<tabs::MockTabInterface> mock_tab_;
  std::unique_ptr<SidePanelRegistry> side_panel_registry_;
  std::unique_ptr<ReadAnythingController> controller_;
  testing::NiceMock<MockReadAnythingImmersiveActivationObserver>
      mock_immersive_observer_;
  testing::NiceMock<MockReadAnythingLifecycleObserver> lifecycle_observer_;
};

TEST_F(ReadAnythingControllerUnitTest,
       OnEmptyStateChanged_EmptyInImmersive_TogglesToSidePanel) {
  base::HistogramTester histogram_tester;
  ShowImmersiveUI(ReadAnythingOpenTrigger::kOmniboxChip);
  EXPECT_EQ(controller_->GetWebUiOwner(),
            ReadAnythingWebUiOwner::kImmersiveOverlay);

  EXPECT_CALL(mock_immersive_observer_, OnCloseImmersive).Times(1);
  EXPECT_CALL(*mock_side_panel_ui_,
              Show(SidePanelEntryId::kReadAnything, testing::_, testing::_))
      .Times(1);
  controller_->OnEmptyStateChanged(/*is_empty=*/true);

  EXPECT_EQ(controller_->GetWebUiOwner(), ReadAnythingWebUiOwner::kSidePanel);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.SidePanelTriggeredByEmptyState",
      ReadAnythingOpenTrigger::kReadAnythingTogglePresentationButton, 1);
}

TEST_F(ReadAnythingControllerUnitTest,
       OnEmptyStateChanged_NotEmptyInImmersive_StaysImmersive) {
  ShowImmersiveUI(ReadAnythingOpenTrigger::kOmniboxChip);
  EXPECT_EQ(controller_->GetWebUiOwner(),
            ReadAnythingWebUiOwner::kImmersiveOverlay);

  EXPECT_CALL(mock_immersive_observer_, OnCloseImmersive).Times(0);
  EXPECT_CALL(*mock_side_panel_ui_,
              Show(SidePanelEntryId::kReadAnything, testing::_, testing::_))
      .Times(0);
  controller_->OnEmptyStateChanged(/*is_empty=*/false);

  EXPECT_EQ(controller_->GetWebUiOwner(),
            ReadAnythingWebUiOwner::kImmersiveOverlay);
}

TEST_F(ReadAnythingControllerUnitTest,
       OnEmptyStateChanged_EmptyInSidePanel_StaysInSidePanel) {
  base::HistogramTester histogram_tester;
  SetWebUiOwner(ReadAnythingWebUiOwner::kSidePanel);

  EXPECT_CALL(mock_immersive_observer_, OnCloseImmersive).Times(0);
  controller_->OnEmptyStateChanged(/*is_empty=*/true);

  EXPECT_EQ(controller_->GetWebUiOwner(), ReadAnythingWebUiOwner::kSidePanel);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.SidePanelTriggeredByEmptyState", 0);
}

TEST_F(ReadAnythingControllerUnitTest,
       OnEmptyStateChanged_OpenWithEmptyState_OpensInSidePanel) {
  base::HistogramTester histogram_tester;
  SetWebUiOwner(ReadAnythingWebUiOwner::kController);

  controller_->OnEmptyStateChanged(/*is_empty=*/true);

  // Opening immersive when in the empty state should redirect to side panel
  // without notifying the immersive activation observer.
  EXPECT_CALL(mock_immersive_observer_, OnShowImmersive).Times(0);
  EXPECT_CALL(mock_immersive_observer_, OnCloseImmersive).Times(0);
  EXPECT_CALL(*mock_side_panel_ui_,
              Show(SidePanelEntryId::kReadAnything, testing::_, testing::_))
      .Times(1);
  ShowImmersiveUI(ReadAnythingOpenTrigger::kOmniboxChip);

  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.SidePanelTriggeredByEmptyState",
      ReadAnythingOpenTrigger::kOmniboxChip, 1);
}

TEST_F(ReadAnythingControllerUnitTest, PrimaryPageChanged_ResetsEmptyState) {
  NavigateAndCommit(GURL("https://a.test/"));
  SetWebUiOwner(ReadAnythingWebUiOwner::kController);
  controller_->OnEmptyStateChanged(/*is_empty=*/true);

  // The new page hasn't been distilled yet, so the previous page's empty state
  // shouldn't redirect Reading Mode to the side panel.
  NavigateAndCommit(GURL("https://b.test/"));

  ExpectShowImmersiveOpensIn(ReadAnythingWebUiOwner::kImmersiveOverlay);
}

TEST_F(ReadAnythingControllerUnitTest,
       OnSoftNavigation_IgnoresEmptyStateUntilRecreated) {
  SetWebUiOwner(ReadAnythingWebUiOwner::kSidePanel);
  controller_->OnSoftNavigation();

  // The doomed WebUI stays alive in the side panel until replaced; if it
  // reports empty state before closing, reopening should still open immersive
  // because a fresh WebUI will be created.
  controller_->OnEmptyStateChanged(/*is_empty=*/true);
  SetWebUiOwner(ReadAnythingWebUiOwner::kController);

  ExpectShowImmersiveOpensIn(ReadAnythingWebUiOwner::kImmersiveOverlay);
}

TEST_F(ReadAnythingControllerUnitTest,
       GetOrCreateWebUIWrapper_ResetsEmptyState) {
  content::ScopedWebUIConfigRegistration config_registration(
      std::make_unique<ReadAnythingUIUntrustedConfig>());

  base::WeakPtr<content::WebContents> original_contents =
      CreateAndCacheShownWebUIWrapper(ReadAnythingWebUiOwner::kSidePanel);
  ASSERT_TRUE(original_contents);

  controller_->RecreateWebUIWrapper();
  controller_->OnEmptyStateChanged(/*is_empty=*/true);

  // Creating a fresh WebUI replaces the cached wrapper, clears
  // should_recreate_web_ui_, and must also clear the old WebUI's empty state so
  // closing and reopening doesn't inherit it.
  ReadAnythingContentsWrapper replacement =
      controller_->GetOrCreateWebUIWrapper(
          ReadAnythingWebUiOwner::kImmersiveOverlay);
  EXPECT_FALSE(original_contents);

  SetWebUiOwner(ReadAnythingWebUiOwner::kController);
  ExpectShowImmersiveOpensIn(ReadAnythingWebUiOwner::kImmersiveOverlay);
}

TEST_F(ReadAnythingControllerUnitTest,
       GetOrCreateWebUIWrapper_PreservesEmptyStateOnReuse) {
  content::ScopedWebUIConfigRegistration config_registration(
      std::make_unique<ReadAnythingUIUntrustedConfig>());

  base::WeakPtr<content::WebContents> original_contents =
      CreateAndCacheShownWebUIWrapper(
          ReadAnythingWebUiOwner::kImmersiveOverlay);
  ASSERT_TRUE(original_contents);

  controller_->OnEmptyStateChanged(/*is_empty=*/true);

  // Reusing the existing WebUI wrapper must preserve is_showing_empty_state_.
  ReadAnythingContentsWrapper reused_wrapper =
      controller_->GetOrCreateWebUIWrapper(ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_EQ(reused_wrapper->web_contents(), original_contents.get());
  controller_->TransferWebUiOwnership(std::move(reused_wrapper),
                                      ReadAnythingWebUiOwner::kSidePanel);

  ExpectShowImmersiveOpensIn(ReadAnythingWebUiOwner::kSidePanel);
}

TEST_F(ReadAnythingControllerUnitTest, AutomaticToggleDoesNotUpdatePreference) {
  PrefService* prefs = profile()->GetPrefs();
  // Initial state should be immersive.
  EXPECT_EQ(prefs->GetInteger(
                prefs::kAccessibilityReadAnythingLastOpenedPresentationState),
            static_cast<int>(ReadAnythingWebUiOwner::kImmersiveOverlay));

  ShowImmersiveUI(ReadAnythingOpenTrigger::kOmniboxChip);
  EXPECT_EQ(controller_->GetWebUiOwner(),
            ReadAnythingWebUiOwner::kImmersiveOverlay);

  controller_->OnEmptyStateChanged(/*is_empty=*/true);

  EXPECT_EQ(prefs->GetInteger(
                prefs::kAccessibilityReadAnythingLastOpenedPresentationState),
            static_cast<int>(ReadAnythingWebUiOwner::kImmersiveOverlay));
}

TEST_F(ReadAnythingControllerUnitTest,
       TogglePresentation_UpdatesPreferenceWhenUserInitiated) {
  PrefService* prefs = profile()->GetPrefs();
  ShowImmersiveUI(ReadAnythingOpenTrigger::kOmniboxChip);
  EXPECT_EQ(controller_->GetWebUiOwner(),
            ReadAnythingWebUiOwner::kImmersiveOverlay);

  TogglePresentation(/*is_user_initiated=*/true);

  EXPECT_EQ(prefs->GetInteger(
                prefs::kAccessibilityReadAnythingLastOpenedPresentationState),
            static_cast<int>(ReadAnythingWebUiOwner::kSidePanel));

  SetWebUiOwner(ReadAnythingWebUiOwner::kSidePanel);

  TogglePresentation(/*is_user_initiated=*/true);

  EXPECT_EQ(prefs->GetInteger(
                prefs::kAccessibilityReadAnythingLastOpenedPresentationState),
            static_cast<int>(ReadAnythingWebUiOwner::kImmersiveOverlay));
}

TEST_F(ReadAnythingControllerUnitTest, ShowInPreferredUI_RespectsPreference) {
  PrefService* prefs = profile()->GetPrefs();
  prefs->SetInteger(
      prefs::kAccessibilityReadAnythingLastOpenedPresentationState,
      static_cast<int>(ReadAnythingWebUiOwner::kSidePanel));

  SetWebUiOwner(ReadAnythingWebUiOwner::kController);
  EXPECT_CALL(mock_immersive_observer_, OnShowImmersive).Times(0);
  EXPECT_CALL(*mock_side_panel_ui_,
              Show(SidePanelEntryId::kReadAnything, testing::_, testing::_))
      .Times(1);
  ShowInPreferredUI(ReadAnythingOpenTrigger::kAppMenu);

  prefs->SetInteger(
      prefs::kAccessibilityReadAnythingLastOpenedPresentationState,
      static_cast<int>(ReadAnythingWebUiOwner::kImmersiveOverlay));

  EXPECT_CALL(mock_immersive_observer_,
              OnShowImmersive(ReadAnythingOpenTrigger::kAppMenu))
      .Times(1);
  EXPECT_CALL(*mock_side_panel_ui_,
              Show(SidePanelEntryId::kReadAnything, testing::_, testing::_))
      .Times(0);
  ShowInPreferredUI(ReadAnythingOpenTrigger::kAppMenu);
}

TEST_F(ReadAnythingControllerUnitTest, ToggleUI_TogglesAndRespectsPreference) {
  PrefService* prefs = profile()->GetPrefs();

  // Preference is Side Panel -> ToggleUI opens Side Panel.
  prefs->SetInteger(
      prefs::kAccessibilityReadAnythingLastOpenedPresentationState,
      static_cast<int>(ReadAnythingWebUiOwner::kSidePanel));
  EXPECT_CALL(*mock_side_panel_ui_,
              Show(SidePanelEntryId::kReadAnything, testing::_, testing::_))
      .Times(1);
  ToggleUI(ReadAnythingOpenTrigger::kOmniboxChip);
  EXPECT_EQ(controller_->GetWebUiOwner(), ReadAnythingWebUiOwner::kSidePanel);

  // ToggleUI when open in Side Panel -> closes Side Panel with animation.
  EXPECT_CALL(*mock_side_panel_ui_,
              Close(SidePanelEntryHideReason::kSidePanelClosed,
                    /*suppress_animations=*/false))
      .Times(1);
  ToggleUI(ReadAnythingOpenTrigger::kOmniboxChip);
  EXPECT_EQ(controller_->GetWebUiOwner(), ReadAnythingWebUiOwner::kController);

  // Preference is Immersive -> ToggleUI opens Immersive.
  prefs->SetInteger(
      prefs::kAccessibilityReadAnythingLastOpenedPresentationState,
      static_cast<int>(ReadAnythingWebUiOwner::kImmersiveOverlay));
  EXPECT_CALL(mock_immersive_observer_,
              OnShowImmersive(ReadAnythingOpenTrigger::kOmniboxChip))
      .Times(1);
  ToggleUI(ReadAnythingOpenTrigger::kOmniboxChip);
  EXPECT_EQ(controller_->GetWebUiOwner(),
            ReadAnythingWebUiOwner::kImmersiveOverlay);

  // ToggleUI when open in Immersive -> closes Immersive.
  EXPECT_CALL(mock_immersive_observer_, OnCloseImmersive).Times(1);
  ToggleUI(ReadAnythingOpenTrigger::kOmniboxChip);
  EXPECT_EQ(controller_->GetWebUiOwner(), ReadAnythingWebUiOwner::kController);
}

TEST_F(ReadAnythingControllerUnitTest,
       ShowImmersiveUI_FromSidePanel_ClosesSidePanelWithoutAnimation) {
  SetWebUiOwner(ReadAnythingWebUiOwner::kSidePanel);

  EXPECT_CALL(*mock_side_panel_ui_,
              Close(SidePanelEntryHideReason::kSidePanelClosed,
                    /*suppress_animations=*/true))
      .Times(1);
  EXPECT_CALL(mock_immersive_observer_, OnShowImmersive).Times(1);
  ShowImmersiveUI(ReadAnythingOpenTrigger::kOmniboxChip);
  EXPECT_EQ(controller_->GetWebUiOwner(),
            ReadAnythingWebUiOwner::kImmersiveOverlay);
}

TEST_F(ReadAnythingControllerUnitTest,
       TogglePresentation_WhileShown_MovesSession) {
  SimulateHostLifecycleEvents();
  SetWebUiOwner(ReadAnythingWebUiOwner::kSidePanel);
  controller_->OnEntryShown(ReadAnythingOpenTrigger::kAppMenu);

  // Switching presentations moves the session to the immersive overlay,
  // without ending it and starting a new one.
  EXPECT_CALL(lifecycle_observer_, Activate).Times(0);
  EXPECT_CALL(
      lifecycle_observer_,
      OnPresentationTransitioned(
          ReadAnythingOpenTrigger::kReadAnythingTogglePresentationButton))
      .Times(1);
  TogglePresentation(/*is_user_initiated=*/true);
  EXPECT_EQ(controller_->GetWebUiOwner(),
            ReadAnythingWebUiOwner::kImmersiveOverlay);
}

TEST_F(ReadAnythingControllerUnitTest,
       TogglePresentation_AfterSoftNavigation_StartsNewSession) {
  SimulateHostLifecycleEvents();
  SetWebUiOwner(ReadAnythingWebUiOwner::kSidePanel);
  controller_->OnEntryShown(ReadAnythingOpenTrigger::kAppMenu);

  // A soft navigation recreates the WebUI the next time it's used, so
  // switching presentations closes the side panel and opens a new session in
  // the immersive overlay.
  controller_->OnSoftNavigation();
  EXPECT_CALL(lifecycle_observer_, OnPresentationTransitioned).Times(0);
  {
    testing::InSequence sequence;
    EXPECT_CALL(lifecycle_observer_, Activate(false, testing::_, testing::_));
    EXPECT_CALL(
        lifecycle_observer_,
        Activate(true,
                 ReadAnythingOpenTrigger::kReadAnythingTogglePresentationButton,
                 testing::_));
  }
  TogglePresentation(/*is_user_initiated=*/true);
  EXPECT_EQ(controller_->GetWebUiOwner(),
            ReadAnythingWebUiOwner::kImmersiveOverlay);
}

TEST_F(ReadAnythingControllerUnitTest,
       EmptyStateSwitch_WhenSidePanelUnavailable_EndsSession) {
  SimulateHostLifecycleEvents();
  ShowImmersiveUI(ReadAnythingOpenTrigger::kOmniboxChip);

  // The side panel only shows Reading Mode for the active tab (e.g. not for a
  // split view's inactive tab), so switching to it because the content is empty
  // closes Reading Mode instead.
  ON_CALL(*mock_tab_, IsActivated()).WillByDefault(testing::Return(false));
  EXPECT_CALL(lifecycle_observer_, OnPresentationTransitioned).Times(0);
  EXPECT_CALL(lifecycle_observer_, Activate(false, testing::_, testing::_));
  EXPECT_CALL(*mock_side_panel_ui_,
              Show(SidePanelEntryId::kReadAnything, testing::_, testing::_))
      .Times(0);
  controller_->OnEmptyStateChanged(/*is_empty=*/true);
  EXPECT_EQ(controller_->GetWebUiOwner(), ReadAnythingWebUiOwner::kController);
  testing::Mock::VerifyAndClearExpectations(&lifecycle_observer_);

  // Opening Reading Mode again later starts a new session.
  controller_->OnEmptyStateChanged(/*is_empty=*/false);
  EXPECT_CALL(lifecycle_observer_, OnPresentationTransitioned).Times(0);
  EXPECT_CALL(lifecycle_observer_,
              Activate(true, ReadAnythingOpenTrigger::kAppMenu, testing::_));
  ShowImmersiveUI(ReadAnythingOpenTrigger::kAppMenu);
  EXPECT_EQ(controller_->GetWebUiOwner(),
            ReadAnythingWebUiOwner::kImmersiveOverlay);
}

TEST_F(ReadAnythingControllerUnitTest,
       EmptyStateSwitch_WhileOverlayLoading_StartsNewSession) {
  base::HistogramTester histogram_tester;
  SimulateHostLifecycleEvents();
  // The immersive overlay closes before it finishes loading, so it never calls
  // OnEntryShown().
  ON_CALL(mock_immersive_observer_, OnShowImmersive)
      .WillByDefault([this](ReadAnythingOpenTrigger trigger) {
        SetWebUiOwner(ReadAnythingWebUiOwner::kImmersiveOverlay);
      });
  ShowImmersiveUI(ReadAnythingOpenTrigger::kOmniboxChip);

  EXPECT_CALL(lifecycle_observer_, OnPresentationTransitioned).Times(0);
  {
    testing::InSequence sequence;
    EXPECT_CALL(lifecycle_observer_, Activate(false, testing::_, testing::_));
    EXPECT_CALL(
        lifecycle_observer_,
        Activate(true,
                 ReadAnythingOpenTrigger::kReadAnythingTogglePresentationButton,
                 testing::_));
  }
  controller_->OnEmptyStateChanged(/*is_empty=*/true);
  EXPECT_EQ(controller_->GetWebUiOwner(), ReadAnythingWebUiOwner::kSidePanel);
  testing::Mock::VerifyAndClearExpectations(&lifecycle_observer_);

  // Closing the side panel records one shown session (for the side panel) and
  // one early close (for the loading overlay).
  EXPECT_CALL(lifecycle_observer_, Activate(false, testing::_, testing::_));
  SetWebUiOwner(ReadAnythingWebUiOwner::kController);
  controller_->OnEntryHidden();
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.ShownDurationMax1Day", 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.ReadAnything.HiddenBeforeShown", true, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.ReadAnything.HiddenBeforeShown", false, 1);
}

TEST_F(ReadAnythingControllerUnitTest,
       TogglePresentation_SidePanelDoesNotTakeWebUI_EndsSession) {
  base::HistogramTester histogram_tester;
  SimulateHostLifecycleEvents();
  // The side panel doesn't open Reading Mode (e.g. it's still closing).
  ON_CALL(*mock_side_panel_ui_,
          Show(SidePanelEntryId::kReadAnything, testing::_, testing::_))
      .WillByDefault([]() {});
  ShowImmersiveUI(ReadAnythingOpenTrigger::kOmniboxChip);

  // The overlay's session ends instead of waiting for the side panel.
  EXPECT_CALL(lifecycle_observer_, OnPresentationTransitioned).Times(0);
  EXPECT_CALL(lifecycle_observer_,
              Activate(false, testing::_, testing::Optional(testing::_)));
  TogglePresentation(/*is_user_initiated=*/true);
  EXPECT_EQ(controller_->GetWebUiOwner(), ReadAnythingWebUiOwner::kController);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.ShownDurationMax1Day", 1);
  testing::Mock::VerifyAndClearExpectations(&lifecycle_observer_);

  // Opening Reading Mode again starts a new session.
  EXPECT_CALL(lifecycle_observer_, OnPresentationTransitioned).Times(0);
  EXPECT_CALL(lifecycle_observer_,
              Activate(true, ReadAnythingOpenTrigger::kAppMenu, testing::_));
  ShowImmersiveUI(ReadAnythingOpenTrigger::kAppMenu);
}

#if BUILDFLAG(ENABLE_PDF)
TEST(ReadAnythingControllerPdfUrlTest, GetPdfUrlWithFitToWidth) {
  // No fragment: appends the view param.
  EXPECT_EQ(GetPdfUrlWithFitToWidth(GURL("https://example.com/test.pdf")),
            GURL("https://example.com/test.pdf#view=FitH"));

  // Existing view param is replaced.
  EXPECT_EQ(
      GetPdfUrlWithFitToWidth(GURL("https://example.com/test.pdf#view=fit")),
      GURL("https://example.com/test.pdf#view=FitH"));

  // Bare view key is replaced.
  EXPECT_EQ(GetPdfUrlWithFitToWidth(GURL("https://example.com/test.pdf#view")),
            GURL("https://example.com/test.pdf#view=FitH"));

  // Other params are preserved when replacing.
  EXPECT_EQ(GetPdfUrlWithFitToWidth(
                GURL("https://example.com/test.pdf#page=2&view=fit")),
            GURL("https://example.com/test.pdf#page=2&view=FitH"));

  // Other params are preserved when appending.
  EXPECT_EQ(GetPdfUrlWithFitToWidth(
                GURL("https://example.com/test.pdf#page=2&zoom=100")),
            GURL("https://example.com/test.pdf#page=2&zoom=100&view=FitH"));

  // Multiple view params collapse into a single one.
  EXPECT_EQ(GetPdfUrlWithFitToWidth(GURL(
                "https://example.com/test.pdf#view=fit&page=2&view=FitV")),
            GURL("https://example.com/test.pdf#page=2&view=FitH"));
  EXPECT_EQ(GetPdfUrlWithFitToWidth(
                GURL("https://example.com/test.pdf#view=FitH&view=FitH")),
            GURL("https://example.com/test.pdf#view=FitH"));

  // Keys that merely end in "view" are not treated as the view param.
  EXPECT_EQ(
      GetPdfUrlWithFitToWidth(GURL("https://example.com/test.pdf#preview=foo")),
      GURL("https://example.com/test.pdf#preview=foo&view=FitH"));
}
#endif  // BUILDFLAG(ENABLE_PDF)
