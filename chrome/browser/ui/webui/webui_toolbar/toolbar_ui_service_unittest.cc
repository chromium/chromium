// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/webui_toolbar/toolbar_ui_service.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/types/expected.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/webui/metrics_reporter/metrics_reporter_service.h"
#include "chrome/browser/ui/webui/metrics_reporter/mock_metrics_reporter.h"
#include "chrome/browser/ui/webui/webui_toolbar/adapters/toolbar_state_fetcher_impl.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_test_utils.h"
#include "chrome/test/base/testing_profile.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api.mojom.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/rect_f.h"

namespace toolbar_ui_api {

namespace {

using ::testing::_;
using ::testing::Return;

// Measurement marks.
constexpr char kChangeVisibleModeToLoadingStartMark[] =
    "ToolbarUI.ChangeVisibleModeToLoading.Start";
constexpr char kChangeVisibleModeToNotLoadingStartMark[] =
    "ToolbarUI.ChangeVisibleModeToNotLoading.Start";

class Observer : public mojom::ToolbarUIObserver {
 public:
  explicit Observer(ToolbarUIService* service) {
    base::RunLoop run_loop;
    service->GetInitialState(base::BindLambdaForTesting(
        [&](base::expected<mojom::InitialStatePtr, mojo_base::mojom::ErrorPtr>
                result) {
          ASSERT_TRUE(result.has_value());
          icons = std::move(result.value()->icons);
          state = std::move(result.value()->state);
          receiver_.Bind(std::move(result.value()->update_stream));
          run_loop.Quit();
        }));
    run_loop.Run();

    FlushForTesting();
  }

  ~Observer() override = default;

  Observer(const Observer&) = delete;
  Observer& operator=(const Observer&) = delete;

  void OnToolbarStateChanged(std::vector<mojom::IconUpdatePtr> icons_update,
                             mojom::ToolbarStatePtr changed) override {
    icons = std::move(icons_update);
    state = std::move(changed);
  }

  void OnFocusRequested(
      toolbar_ui_api::mojom::FocusRequestTarget target) override {}

  void ShowSplitTabsActionMenu() override {}

  void FlushForTesting() { receiver_.FlushForTesting(); }

  // Easily accessible for testing. Start with nullopt to easily differentiate
  // between uninitialized and unset.
  std::optional<std::vector<mojom::IconUpdatePtr>> icons;
  mojom::ToolbarStatePtr state;

 private:
  mojo::Receiver<mojom::ToolbarUIObserver> receiver_{this};
};

// This is really an integration test. We provide a faked environment so that we
// can have an easily predictable sealed environment to exercise the
// interactions between our service and dependencies. To validate our
// integration with "real" browser services, we should utilize browser tests.
class ToolbarUIServiceTest : public ::testing::Test {
 public:
  explicit ToolbarUIServiceTest(bool auto_add_observer = true)
      : auto_add_observer_(auto_add_observer) {}

  void SetUp() override {
    auto fetcher = std::make_unique<ToolbarStateFetcherImpl>(
        base::BindLambdaForTesting([&] { return toolbar_state().Clone(); }));
    auto icon_table_fetcher = std::make_unique<FakeIconTableFetcher>();
    icon_table_fetcher_ = icon_table_fetcher.get();
    service_ = std::make_unique<ToolbarUIService>(
        service_remote_.BindNewPipeAndPassReceiver(), std::move(fetcher),
        std::move(icon_table_fetcher), &metrics_reporter_, &delegate_);
    if (auto_add_observer_) {
      AddInitialObserver();
    }
  }

  void AddInitialObserver() {
    DCHECK(!observer_);
    observer_ = std::make_unique<Observer>(service_.get());
    observer_->FlushForTesting();
  }

  void TearDown() override {
    icon_table_fetcher_ = nullptr;
    service_remote_.reset();
    service_.reset();
  }

 protected:
  ::testing::NiceMock<MockMetricsReporter>& mock_metrics_reporter() {
    return metrics_reporter_;
  }

  mojom::ToolbarStatePtr& toolbar_state() { return toolbar_state_; }

  // Updates the service with the current navigation control state.
  void PushToolbarStateUpdate() {
    service_->OnToolbarStateChanged(*toolbar_state_);
    if (observer()) {
      observer()->FlushForTesting();
    }
  }

  ToolbarUIService& service() { return *service_; }
  mojo::Remote<mojom::ToolbarUIService>& service_remote() {
    return service_remote_;
  }
  Observer* observer() { return observer_.get(); }
  MockToolbarUIServiceDelegate& delegate() { return delegate_; }
  FakeIconTableFetcher* fake_icon_table() { return icon_table_fetcher_.get(); }

 private:
  bool auto_add_observer_;
  content::BrowserTaskEnvironment task_environment_;
  ::testing::NiceMock<MockMetricsReporter> metrics_reporter_;
  mojo::Remote<mojom::ToolbarUIService> service_remote_;
  std::unique_ptr<ToolbarUIService> service_;
  raw_ptr<FakeIconTableFetcher> icon_table_fetcher_;  // owned by service_;
  std::unique_ptr<Observer> observer_;
  MockToolbarUIServiceDelegate delegate_;
  mojom::ToolbarStatePtr toolbar_state_ = CreateValidToolbarState();
};

class ToolbarUIServiceNoInitialObserverTest : public ToolbarUIServiceTest {
 public:
  ToolbarUIServiceNoInitialObserverTest()
      : ToolbarUIServiceTest(/*auto_add_observer=*/false) {}
};

// Tests that calling ShowContextMenu() opens the context menu.
TEST_F(ToolbarUIServiceTest, TestShowContextMenu) {
  EXPECT_CALL(delegate(), HandleContextMenu(::testing::_, ::testing::_,
                                            ::testing::_, ::testing::_));

  service().ShowContextMenu(mojom::ContextMenuType::kReload,
                            gfx::RectF(1, 2, 3, 4),
                            ui::mojom::MenuSourceType::kMouse, std::nullopt);
}

// Tests that calling OnToolbarStateChanged() calls the page with the
// correct state and records metrics when loading.
TEST_F(ToolbarUIServiceTest, TestOnNavigationStatusChangedLoading) {
  EXPECT_CALL(mock_metrics_reporter(),
              Mark(kChangeVisibleModeToLoadingStartMark))
      .Times(1);
  ASSERT_FALSE(observer()->state->reload_control_state->is_navigation_loading);

  toolbar_state()->reload_control_state->is_navigation_loading = true;
  PushToolbarStateUpdate();

  ASSERT_TRUE(observer()->state->reload_control_state->is_navigation_loading);
}

// Tests that calling OnToolbarStateChanged() calls the page with the
// correct state and records metrics when not loading.
TEST_F(ToolbarUIServiceTest, TestOnNavigationStatusChangedNotLoading) {
  EXPECT_CALL(mock_metrics_reporter(),
              Mark(kChangeVisibleModeToNotLoadingStartMark))
      .Times(1);

  toolbar_state()->reload_control_state->is_navigation_loading = false;
  PushToolbarStateUpdate();

  ASSERT_FALSE(observer()->state->reload_control_state->is_navigation_loading);
}

// Tests that calling OnToolbarStateChanged() calls the page with the
// correct state.
TEST_F(ToolbarUIServiceTest, TestOnCanShowMenuChangedToTrue) {
  ASSERT_FALSE(observer()->state->reload_control_state->can_show_menu);

  toolbar_state()->reload_control_state->can_show_menu = true;
  PushToolbarStateUpdate();

  ASSERT_TRUE(observer()->state->reload_control_state->can_show_menu);
}

// Tests that multiple observers receive updates.
TEST_F(ToolbarUIServiceTest, MultipleObserversReceiveUpdates) {
  Observer observer2(&service());

  EXPECT_CALL(mock_metrics_reporter(),
              Mark(kChangeVisibleModeToLoadingStartMark))
      .Times(1);

  ASSERT_FALSE(observer()->state->reload_control_state->is_navigation_loading);
  ASSERT_FALSE(observer2.state->reload_control_state->is_navigation_loading);

  toolbar_state()->reload_control_state->is_navigation_loading = true;
  PushToolbarStateUpdate();
  observer2.FlushForTesting();

  ASSERT_TRUE(observer()->state->reload_control_state->is_navigation_loading);
  ASSERT_TRUE(observer2.state->reload_control_state->is_navigation_loading);
}

// Test suite for SplitTabs-related tests.
using ToolbarUIServiceSplitTabsTest = ToolbarUIServiceTest;

// Tests that OnToolbarStateChanged calls the page with the correct
// state.
TEST_F(ToolbarUIServiceSplitTabsTest, TestOnTabSplitStatusChanged) {
  toolbar_state()->split_tabs_control_state->is_current_tab_split = true;
  toolbar_state()->split_tabs_control_state->location =
      toolbar_ui_api::mojom::SplitTabActiveLocation::kStart;
  PushToolbarStateUpdate();

  ASSERT_TRUE(
      observer()->state->split_tabs_control_state->is_current_tab_split);
  ASSERT_EQ(mojom::SplitTabActiveLocation::kStart,
            observer()->state->split_tabs_control_state->location);
}

// Tests that OnToolbarStateChanged calls the page with the correct
// state.
TEST_F(ToolbarUIServiceSplitTabsTest,
       TestOnSplitTabsButtonShouldBeShownChanged) {
  toolbar_state()->split_tabs_control_state->should_be_shown = true;
  PushToolbarStateUpdate();

  ASSERT_TRUE(observer()->state->split_tabs_control_state->should_be_shown);
}

// Tests that OnPageInitialized calls the delegate.
TEST_F(ToolbarUIServiceSplitTabsTest, TestOnPageInitializedDelegates) {
  // Delegate OnPageInitialized should be called.
  EXPECT_CALL(delegate(), OnPageInitialized()).Times(1);

  service().OnPageInitialized();
}

// Tests that calling InvokePinnedToolbarAction() calls the delegate.
TEST_F(ToolbarUIServiceTest, TestInvokePinnedToolbarAction) {
  EXPECT_CALL(delegate(),
              InvokePinnedToolbarAction(mojom::PinnedToolbarAction::kPrint));

  service().InvokePinnedToolbarAction(mojom::PinnedToolbarAction::kPrint);
}

TEST_F(ToolbarUIServiceTest, IconUpdates) {
  auto icon1 = mojom::IconUpdate::New(
      1u, "a.png", mojom::IconType::kFullColorUrl, /*color=*/std::nullopt);
  auto icon2 = mojom::IconUpdate::New(
      2u, "icon-set:puppy", mojom::IconType::kIconSet, /*color=*/std::nullopt);
  auto icon3 = mojom::IconUpdate::New(
      3u, "icon-set:kitten", mojom::IconType::kIconSet, /*color=*/std::nullopt);

  fake_icon_table()->AddUpdate(icon1.Clone());
  PushToolbarStateUpdate();
  ASSERT_TRUE(observer()->icons);
  EXPECT_THAT(*observer()->icons,
              testing::ElementsAre(MatchesIconUpdate(std::ref(icon1))));

  // Add a second observer. It should get the first icon as its initial state.
  Observer observer2(&service());
  ASSERT_TRUE(observer2.icons);
  EXPECT_THAT(*observer2.icons,
              testing::ElementsAre(MatchesIconUpdate(std::ref(icon1))));

  // Now add a couple more icons. Both observers should get them.
  // (But not 1 again, since it's not new).
  fake_icon_table()->AddUpdate(icon2.Clone());
  fake_icon_table()->AddUpdate(icon3.Clone());
  PushToolbarStateUpdate();

  ASSERT_TRUE(observer()->icons);
  EXPECT_THAT(*observer()->icons,
              testing::ElementsAre(MatchesIconUpdate(std::ref(icon2)),
                                   MatchesIconUpdate(std::ref(icon3))));

  ASSERT_TRUE(observer2.icons);
  EXPECT_THAT(*observer2.icons,
              testing::ElementsAre(MatchesIconUpdate(std::ref(icon2)),
                                   MatchesIconUpdate(std::ref(icon3))));
}

// Test with a second observer joining in between updates.
TEST_F(ToolbarUIServiceTest, IconUpdates2) {
  auto icon1 = mojom::IconUpdate::New(
      1u, "a.png", mojom::IconType::kFullColorUrl, /*color=*/std::nullopt);
  auto icon2 = mojom::IconUpdate::New(
      2u, "icon-set:puppy", mojom::IconType::kIconSet, /*color=*/std::nullopt);
  auto icon3 = mojom::IconUpdate::New(
      3u, "icon-set:kitten", mojom::IconType::kIconSet, /*color=*/std::nullopt);

  fake_icon_table()->AddUpdate(icon1.Clone());
  PushToolbarStateUpdate();
  ASSERT_TRUE(observer()->icons);
  EXPECT_THAT(*observer()->icons,
              testing::ElementsAre(MatchesIconUpdate(std::ref(icon1))));

  fake_icon_table()->AddUpdate(icon2.Clone());

  // Add a second observer. It should get the current state of the table as
  // its initial state, so two icons.
  Observer observer2(&service());
  ASSERT_TRUE(observer2.icons);
  EXPECT_THAT(*observer2.icons,
              testing::ElementsAre(MatchesIconUpdate(std::ref(icon1)),
                                   MatchesIconUpdate(std::ref(icon2))));

  // Now add the 3rd icon, and push an update.
  fake_icon_table()->AddUpdate(icon3.Clone());
  PushToolbarStateUpdate();

  // The update message includes both icons, though the second observer already
  // knows about `icon2`. This is OK since these are idempotent.
  ASSERT_TRUE(observer()->icons);
  EXPECT_THAT(*observer()->icons,
              testing::ElementsAre(MatchesIconUpdate(std::ref(icon2)),
                                   MatchesIconUpdate(std::ref(icon3))));

  ASSERT_TRUE(observer2.icons);
  EXPECT_THAT(*observer2.icons,
              testing::ElementsAre(MatchesIconUpdate(std::ref(icon2)),
                                   MatchesIconUpdate(std::ref(icon3))));
}

// Test for icon updates before connect.
TEST_F(ToolbarUIServiceNoInitialObserverTest, IconUpdatesBeforeConnect) {
  auto icon1 = mojom::IconUpdate::New(
      1u, "a.png", mojom::IconType::kFullColorUrl, /*color=*/std::nullopt);

  fake_icon_table()->AddUpdate(icon1.Clone());

  // No observer here yet, so this doesn't notify anyone.
  PushToolbarStateUpdate();

  AddInitialObserver();
  // Now observer gets the icon as initial state.
  ASSERT_TRUE(observer()->icons);
  EXPECT_THAT(*observer()->icons,
              testing::ElementsAre(MatchesIconUpdate(std::ref(icon1))));

  // Pushing doesn't re-send it.
  PushToolbarStateUpdate();
  ASSERT_TRUE(observer()->icons);
  EXPECT_THAT(*observer()->icons, testing::ElementsAre());
}

// Test for icon updates before connect. Variant where no push attempt
// was made.
TEST_F(ToolbarUIServiceNoInitialObserverTest, IconUpdatesBeforeConnect2) {
  auto icon1 = mojom::IconUpdate::New(
      1u, "a.png", mojom::IconType::kFullColorUrl, /*color=*/std::nullopt);

  fake_icon_table()->AddUpdate(icon1.Clone());

  AddInitialObserver();
  // The observer gets the icon as initial state.
  ASSERT_TRUE(observer()->icons);
  EXPECT_THAT(*observer()->icons,
              testing::ElementsAre(MatchesIconUpdate(std::ref(icon1))));

  // It gets redundantly re-sent with the first update, but that's not
  // a big deal since it's idempotent.
  PushToolbarStateUpdate();
  ASSERT_TRUE(observer()->icons);
  EXPECT_THAT(*observer()->icons,
              testing::ElementsAre(MatchesIconUpdate(std::ref(icon1))));
}

// Tests that calling ShowAvatarMenu() calls the delegate.
TEST_F(ToolbarUIServiceTest, TestShowAvatarMenu) {
  EXPECT_CALL(delegate(), ShowAvatarMenu());

  service().ShowAvatarMenu(base::DoNothing());
}

// Tests that calling OnGlicButtonClicked() calls the delegate.
TEST_F(ToolbarUIServiceTest, TestOnGlicButtonClicked) {
  EXPECT_CALL(delegate(), OnGlicButtonClicked());

  service().OnGlicButtonClicked();
}

// Tests that calling OnGlicActorTaskIconClicked() calls the delegate.
TEST_F(ToolbarUIServiceTest, TestOnGlicActorTaskIconClicked) {
  EXPECT_CALL(delegate(), OnGlicActorTaskIconClicked());

  service().OnGlicActorTaskIconClicked();
}

// Tests that GlicButtonState updates in ToolbarState are received.
TEST_F(ToolbarUIServiceTest, TestGlicButtonStateUpdate) {
  toolbar_state()->glic_button_state->open = true;
  toolbar_state()->glic_button_state->should_show = true;
  PushToolbarStateUpdate();

  ASSERT_TRUE(observer()->state->glic_button_state->open);
  ASSERT_TRUE(observer()->state->glic_button_state->should_show);
}

// Tests that GlicActorTaskIconState updates in ToolbarState are received.
TEST_F(ToolbarUIServiceTest, TestGlicActorTaskIconStateUpdate) {
  toolbar_state()->glic_button_state->is_split = true;
  toolbar_state()->glic_actor_task_icon_state->should_show = true;
  toolbar_state()->glic_actor_task_icon_state->is_pressed = true;
  toolbar_state()->glic_actor_task_icon_state->nudge_label = "Nudge";
  toolbar_state()->glic_actor_task_icon_state->tooltip = "Nudge";
  PushToolbarStateUpdate();

  ASSERT_TRUE(observer()->state->glic_button_state->is_split);
  ASSERT_TRUE(observer()->state->glic_actor_task_icon_state->should_show);
  ASSERT_TRUE(observer()->state->glic_actor_task_icon_state->is_pressed);
  ASSERT_EQ("Nudge",
            observer()->state->glic_actor_task_icon_state->nudge_label);
  ASSERT_EQ("Nudge", observer()->state->glic_actor_task_icon_state->tooltip);
}

TEST_F(ToolbarUIServiceTest, UpdateExtensionHoverCardValidCalls) {
  {
    testing::InSequence seq;
    EXPECT_CALL(delegate(), UpdateExtensionHoverCard(
                                std::optional<std::string>("ext_id"),
                                mojom::ExtensionHoverCardUpdateType::kHover));
    EXPECT_CALL(delegate(), UpdateExtensionHoverCard(
                                std::optional<std::string>(std::nullopt),
                                mojom::ExtensionHoverCardUpdateType::kHover));
    EXPECT_CALL(delegate(), UpdateExtensionHoverCard(
                                std::optional<std::string>("ext_id"),
                                mojom::ExtensionHoverCardUpdateType::kFocus));
    EXPECT_CALL(delegate(), UpdateExtensionHoverCard(
                                std::optional<std::string>(std::nullopt),
                                mojom::ExtensionHoverCardUpdateType::kFocus));
    EXPECT_CALL(delegate(), UpdateExtensionHoverCard(
                                std::optional<std::string>(std::nullopt),
                                mojom::ExtensionHoverCardUpdateType::kEvent));
  }

  service_remote()->UpdateExtensionHoverCard(
      "ext_id", mojom::ExtensionHoverCardUpdateType::kHover);
  service_remote()->UpdateExtensionHoverCard(
      std::nullopt, mojom::ExtensionHoverCardUpdateType::kHover);
  service_remote()->UpdateExtensionHoverCard(
      "ext_id", mojom::ExtensionHoverCardUpdateType::kFocus);
  service_remote()->UpdateExtensionHoverCard(
      std::nullopt, mojom::ExtensionHoverCardUpdateType::kFocus);
  service_remote()->UpdateExtensionHoverCard(
      std::nullopt, mojom::ExtensionHoverCardUpdateType::kEvent);
  service_remote().FlushForTesting();
}

TEST_F(ToolbarUIServiceTest, UpdateExtensionHoverCardEventWithIdIgnored) {
  EXPECT_CALL(delegate(), UpdateExtensionHoverCard(_, _)).Times(0);

  service_remote()->UpdateExtensionHoverCard(
      "ext_id", mojom::ExtensionHoverCardUpdateType::kEvent);
  service_remote().FlushForTesting();
}

TEST_F(ToolbarUIServiceTest, UpdateExtensionHoverCardEmptyIdIgnored) {
  EXPECT_CALL(delegate(), UpdateExtensionHoverCard(_, _)).Times(0);

  service_remote()->UpdateExtensionHoverCard(
      "", mojom::ExtensionHoverCardUpdateType::kHover);
  service_remote()->UpdateExtensionHoverCard(
      "", mojom::ExtensionHoverCardUpdateType::kFocus);
  service_remote().FlushForTesting();
}

}  // namespace

}  // namespace toolbar_ui_api
