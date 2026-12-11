// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"

#import <UIKit/UIKit.h>

#import <memory>
#import <optional>
#import <sstream>
#import <string>
#import <string_view>

#import "base/memory/raw_ptr.h"
#import "base/scoped_observation.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "components/optimization_guide/proto/features/common_quality_data.pb.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper_observer.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/chrome/browser/intelligence/actor/util/actor_test_utils.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/page_transition_types.h"
#import "url/gurl.h"

namespace {

using actor::ActorControlState;

constexpr char kHttpPopupUrl[] = "http://example.test/popup";
constexpr char kHttpsPopupUrl[] = "https://example.test/popup";
constexpr char kSecondHttpsPopupUrl[] = "https://example.test/other";
constexpr char kEmptyUrl[] = "";
constexpr char kInvalidNonEmptyUrl[] = "http://";
constexpr char kAboutBlankUrl[] = "about:blank";
constexpr char kAboutSrcdocUrl[] = "about:srcdoc";
constexpr char kJavaScriptVoidUrl[] = "javascript:void(0)";
constexpr char kChromeVersionUrl[] = "chrome://version";
constexpr char kFileTestUrl[] = "file:///tmp/test.html";

class FakeActorTabHelperObserver : public ActorTabHelperObserver {
 public:
  FakeActorTabHelperObserver() = default;
  FakeActorTabHelperObserver(const FakeActorTabHelperObserver&) = delete;
  FakeActorTabHelperObserver& operator=(const FakeActorTabHelperObserver&) =
      delete;
  FakeActorTabHelperObserver(FakeActorTabHelperObserver&&) = delete;
  FakeActorTabHelperObserver& operator=(FakeActorTabHelperObserver&&) = delete;

  // ActorTabHelperObserver:
  void OnControlStateChanged(ActorTabHelper* tab_helper,
                             web::WebState* web_state,
                             ActorControlState previous_control_state,
                             ActorControlState new_control_state) override;

  bool on_control_state_changed_called_ = false;
  raw_ptr<web::WebState> last_web_state_value_ = nullptr;
  ActorControlState last_previous_control_state_value_ =
      ActorControlState::kInactive;
  ActorControlState last_new_control_state_value_ =
      ActorControlState::kInactive;
};

void FakeActorTabHelperObserver::OnControlStateChanged(
    ActorTabHelper* tab_helper,
    web::WebState* web_state,
    ActorControlState previous_control_state,
    ActorControlState new_control_state) {
  on_control_state_changed_called_ = true;
  last_web_state_value_ = web_state;
  last_previous_control_state_value_ = previous_control_state;
  last_new_control_state_value_ = new_control_state;
}

// A `FakeWebState` subclass that records `SetKeepRenderProcessAlive` and
// `IsBeingDestroyed` state for `ActorTabHelperTest`.
class KeepAliveFakeWebState : public web::FakeWebState {
 public:
  void SetKeepRenderProcessAlive(bool keep_alive) override {
    keep_render_process_alive_ = keep_alive;
  }
  bool keep_render_process_alive() const { return keep_render_process_alive_; }

  bool IsBeingDestroyed() const override { return is_being_destroyed_; }
  void SetIsBeingDestroyed(bool is_being_destroyed) {
    is_being_destroyed_ = is_being_destroyed;
  }

 private:
  bool keep_render_process_alive_ = false;
  bool is_being_destroyed_ = false;
};

class ActorTabHelperTest : public PlatformTest {
 public:
  ActorTabHelperTest() = default;
  ActorTabHelperTest(const ActorTabHelperTest&) = delete;
  ActorTabHelperTest& operator=(const ActorTabHelperTest&) = delete;
  ActorTabHelperTest(ActorTabHelperTest&&) = delete;
  ActorTabHelperTest& operator=(ActorTabHelperTest&&) = delete;

 protected:
  // PlatformTest:
  void SetUp() override;
  void TearDown() override;

  web::FakeNavigationManager* navigation_manager() {
    return static_cast<web::FakeNavigationManager*>(
        web_state_->GetNavigationManager());
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<KeepAliveFakeWebState> web_state_;
  raw_ptr<ActorTabHelper> tab_helper_ = nullptr;
};

void ActorTabHelperTest::SetUp() {
  PlatformTest::SetUp();
  web_state_ = std::make_unique<KeepAliveFakeWebState>();
  web_state_->SetNavigationManager(
      std::make_unique<web::FakeNavigationManager>());
  ActorTabHelper::CreateForWebState(web_state_.get());
  tab_helper_ = ActorTabHelper::FromWebState(web_state_.get());
}

void ActorTabHelperTest::TearDown() {
  tab_helper_ = nullptr;
  if (web_state_) {
    web_state_->SetView(nil);
    web_state_->SetWebViewProxy(nil);
  }
  PlatformTest::TearDown();
}

// Test that the tab helper is created with control state set to kInactive by
// default.
TEST_F(ActorTabHelperTest, DefaultControlState) {
  ASSERT_NE(tab_helper_, nullptr);
  EXPECT_EQ(tab_helper_->GetControlState(), ActorControlState::kInactive);
}

// Test setting and getting the control state.
TEST_F(ActorTabHelperTest, SetAndGetControlState) {
  tab_helper_->SetControlState(ActorControlState::kUserControlled);
  EXPECT_EQ(tab_helper_->GetControlState(), ActorControlState::kUserControlled);

  tab_helper_->SetControlState(ActorControlState::kActorControlled);
  EXPECT_EQ(tab_helper_->GetControlState(),
            ActorControlState::kActorControlled);

  tab_helper_->SetControlState(ActorControlState::kUserControlled);
  EXPECT_EQ(tab_helper_->GetControlState(), ActorControlState::kUserControlled);

  tab_helper_->SetControlState(ActorControlState::kInactive);
  EXPECT_EQ(tab_helper_->GetControlState(), ActorControlState::kInactive);
}

// Test that observers are notified when the control state changes.
TEST_F(ActorTabHelperTest, ObserverNotification) {
  FakeActorTabHelperObserver observer;
  base::ScopedObservation<ActorTabHelper, ActorTabHelperObserver>
      scoped_observation(&observer);
  scoped_observation.Observe(tab_helper_);

  EXPECT_FALSE(observer.on_control_state_changed_called_);

  tab_helper_->SetControlState(ActorControlState::kActorControlled);
  EXPECT_TRUE(observer.on_control_state_changed_called_);
  EXPECT_EQ(observer.last_web_state_value_, web_state_.get());
  EXPECT_EQ(observer.last_previous_control_state_value_,
            ActorControlState::kInactive);
  EXPECT_EQ(observer.last_new_control_state_value_,
            ActorControlState::kActorControlled);

  observer.on_control_state_changed_called_ = false;
  tab_helper_->SetControlState(
      ActorControlState::kActorControlled);  // No change.
  EXPECT_FALSE(observer.on_control_state_changed_called_);

  tab_helper_->SetControlState(ActorControlState::kUserControlled);
  EXPECT_TRUE(observer.on_control_state_changed_called_);
  EXPECT_EQ(observer.last_web_state_value_, web_state_.get());
  EXPECT_EQ(observer.last_previous_control_state_value_,
            ActorControlState::kActorControlled);
  EXPECT_EQ(observer.last_new_control_state_value_,
            ActorControlState::kUserControlled);

  observer.on_control_state_changed_called_ = false;
  tab_helper_->SetControlState(
      ActorControlState::kUserControlled);  // No change.
  EXPECT_FALSE(observer.on_control_state_changed_called_);

  tab_helper_->SetControlState(ActorControlState::kInactive);
  EXPECT_TRUE(observer.on_control_state_changed_called_);
  EXPECT_EQ(observer.last_web_state_value_, web_state_.get());
  EXPECT_EQ(observer.last_previous_control_state_value_,
            ActorControlState::kUserControlled);
  EXPECT_EQ(observer.last_new_control_state_value_,
            ActorControlState::kInactive);
}

// Test that multiple observers can be registered, all of them are notified when
// the control state changes, and deregistering one stops its notifications
// while others still receive them.
TEST_F(ActorTabHelperTest, MultipleObserversAndDeregistration) {
  FakeActorTabHelperObserver observer1;
  FakeActorTabHelperObserver observer2;

  base::ScopedObservation<ActorTabHelper, ActorTabHelperObserver>
      scoped_observation1(&observer1);
  base::ScopedObservation<ActorTabHelper, ActorTabHelperObserver>
      scoped_observation2(&observer2);

  scoped_observation1.Observe(tab_helper_);
  scoped_observation2.Observe(tab_helper_);

  EXPECT_FALSE(observer1.on_control_state_changed_called_);
  EXPECT_FALSE(observer2.on_control_state_changed_called_);

  // 1. Both observers should be notified of the control state change.
  tab_helper_->SetControlState(ActorControlState::kActorControlled);
  EXPECT_TRUE(observer1.on_control_state_changed_called_);
  EXPECT_EQ(observer1.last_web_state_value_, web_state_.get());
  EXPECT_EQ(observer1.last_previous_control_state_value_,
            ActorControlState::kInactive);
  EXPECT_EQ(observer1.last_new_control_state_value_,
            ActorControlState::kActorControlled);
  EXPECT_TRUE(observer2.on_control_state_changed_called_);
  EXPECT_EQ(observer2.last_web_state_value_, web_state_.get());
  EXPECT_EQ(observer2.last_previous_control_state_value_,
            ActorControlState::kInactive);
  EXPECT_EQ(observer2.last_new_control_state_value_,
            ActorControlState::kActorControlled);

  // Reset indicators.
  observer1.on_control_state_changed_called_ = false;
  observer2.on_control_state_changed_called_ = false;

  // 2. Deregister `observer1`.
  scoped_observation1.Reset();

  // 3. Change control state: only `observer2` should receive the notification.
  tab_helper_->SetControlState(ActorControlState::kInactive);
  EXPECT_FALSE(observer1.on_control_state_changed_called_);
  EXPECT_TRUE(observer2.on_control_state_changed_called_);
  EXPECT_EQ(observer2.last_web_state_value_, web_state_.get());
  EXPECT_EQ(observer2.last_previous_control_state_value_,
            ActorControlState::kActorControlled);
  EXPECT_EQ(observer2.last_new_control_state_value_,
            ActorControlState::kInactive);
}

// Test that callbacks registered via `AddControlStateChangedCallback` are
// notified when the control state changes and that unregistering stops
// notifications.
TEST_F(ActorTabHelperTest, ControlStateChanges_NotifiesSubscriptions) {
  base::test::TestFuture<ActorControlState, ActorControlState> future1;
  base::test::TestFuture<ActorControlState, ActorControlState> future2;

  base::CallbackListSubscription subscription1 =
      tab_helper_->AddControlStateChangedCallback(
          future1.GetRepeatingCallback());
  base::CallbackListSubscription subscription2 =
      tab_helper_->AddControlStateChangedCallback(
          future2.GetRepeatingCallback());

  EXPECT_FALSE(future1.IsReady());
  EXPECT_FALSE(future2.IsReady());

  tab_helper_->SetControlState(ActorControlState::kActorControlled);
  ASSERT_TRUE(future1.IsReady());
  EXPECT_EQ(future1.Take(),
            std::make_tuple(ActorControlState::kInactive,
                            ActorControlState::kActorControlled));
  ASSERT_TRUE(future2.IsReady());
  EXPECT_EQ(future2.Take(),
            std::make_tuple(ActorControlState::kInactive,
                            ActorControlState::kActorControlled));

  // Duplicate state changes do not notify subscribers.
  tab_helper_->SetControlState(ActorControlState::kActorControlled);
  EXPECT_FALSE(future1.IsReady());
  EXPECT_FALSE(future2.IsReady());

  // Resetting `subscription1` stops its notifications while `subscription2`
  // remains active.
  subscription1 = {};

  tab_helper_->SetControlState(ActorControlState::kInactive);
  EXPECT_FALSE(future1.IsReady());
  ASSERT_TRUE(future2.IsReady());
  EXPECT_EQ(future2.Take(), std::make_tuple(ActorControlState::kActorControlled,
                                            ActorControlState::kInactive));
}

// Test streaming operator and string conversion for ActorControlState.
TEST_F(ActorTabHelperTest, ActorControlStateToStringAndStream) {
  EXPECT_EQ(actor::ActorControlStateToString(ActorControlState::kInactive),
            "kInactive");
  EXPECT_EQ(
      actor::ActorControlStateToString(ActorControlState::kActorControlled),
      "kActorControlled");
  EXPECT_EQ(
      actor::ActorControlStateToString(ActorControlState::kUserControlled),
      "kUserControlled");
  EXPECT_EQ(
      actor::ActorControlStateToString(static_cast<ActorControlState>(999)),
      "kUnknown");

  std::ostringstream oss;
  oss << ActorControlState::kActorControlled;
  EXPECT_EQ(oss.str(), "kActorControlled");

  std::ostringstream user_oss;
  user_oss << ActorControlState::kUserControlled;
  EXPECT_EQ(user_oss.str(), "kUserControlled");
}

// Tests that keep-alive is derived from the control state: enabled while the
// tab is active in a task (`kActorControlled` or `kUserControlled`) and
// disabled when it goes back to `kInactive`.
TEST_F(ActorTabHelperTest, KeepRenderProcessAliveFollowsControlState) {
  EXPECT_FALSE(web_state_->keep_render_process_alive());

  tab_helper_->SetControlState(ActorControlState::kUserControlled);
  EXPECT_TRUE(web_state_->keep_render_process_alive());

  tab_helper_->SetControlState(ActorControlState::kActorControlled);
  EXPECT_TRUE(web_state_->keep_render_process_alive());

  tab_helper_->SetControlState(ActorControlState::kUserControlled);
  EXPECT_TRUE(web_state_->keep_render_process_alive());

  tab_helper_->SetControlState(ActorControlState::kInactive);
  EXPECT_FALSE(web_state_->keep_render_process_alive());
}

// Tests that keep-alive is re-applied asynchronously after the `WebState` is
// hidden while in `kUserControlled`.
TEST_F(ActorTabHelperTest,
       KeepRenderProcessAliveReappliedAfterWasHiddenWhenUserControlled) {
  tab_helper_->SetControlState(ActorControlState::kUserControlled);
  ASSERT_TRUE(web_state_->keep_render_process_alive());

  web_state_->WasHidden();
  web_state_->SetKeepRenderProcessAlive(false);
  EXPECT_FALSE(web_state_->keep_render_process_alive());

  EXPECT_TRUE(base::test::RunUntil(
      [this]() { return web_state_->keep_render_process_alive(); }));
}

// Test that keep-alive is re-applied asynchronously after the WebState is
// hidden and the browser synchronously resets keep-alive, as long as the tab
// is still controlled.
TEST_F(ActorTabHelperTest, KeepRenderProcessAliveReappliedAfterWasHidden) {
  tab_helper_->SetControlState(ActorControlState::kActorControlled);
  ASSERT_TRUE(web_state_->keep_render_process_alive());

  // Mimic the browser hiding the tab then immediately dropping keep-alive.
  web_state_->WasHidden();
  web_state_->SetKeepRenderProcessAlive(false);
  EXPECT_FALSE(web_state_->keep_render_process_alive());

  EXPECT_TRUE(base::test::RunUntil(
      [this]() { return web_state_->keep_render_process_alive(); }));
}

// Test that keep-alive is not re-applied after the WebState is hidden when the
// tab is inactive.
TEST_F(ActorTabHelperTest, KeepRenderProcessAliveNotReappliedWhenInactive) {
  ASSERT_EQ(tab_helper_->GetControlState(), ActorControlState::kInactive);

  web_state_->WasHidden();
  web_state_->SetKeepRenderProcessAlive(false);
  actor::FlushCurrentSequence();
  EXPECT_FALSE(web_state_->keep_render_process_alive());
}

// Test that keep-alive is not re-applied if the tab stops being controlled
// between being hidden and the posted re-apply task running.
TEST_F(ActorTabHelperTest,
       KeepRenderProcessAliveNotReappliedWhenDeactivatedBeforeTaskRuns) {
  tab_helper_->SetControlState(ActorControlState::kActorControlled);

  web_state_->WasHidden();
  web_state_->SetKeepRenderProcessAlive(false);
  tab_helper_->SetControlState(ActorControlState::kInactive);
  actor::FlushCurrentSequence();
  EXPECT_FALSE(web_state_->keep_render_process_alive());
}

// Test that the posted re-apply task is a no-op (and does not crash) when the
// WebState is destroyed before it runs.
TEST_F(ActorTabHelperTest, WebStateDestroyedBeforeReapplyTaskRuns) {
  tab_helper_->SetControlState(ActorControlState::kActorControlled);

  web_state_->WasHidden();
  tab_helper_ = nullptr;
  web_state_.reset();
  actor::FlushCurrentSequence();
}

// Tests that setting control state updates `shouldSuppressInputViews` on the
// web view proxy, and calls `endEditing:YES` on the web state's view before
// lifting suppression when actuation ends.
TEST_F(ActorTabHelperTest,
       SetControlStateSuppressesInputViewsWhenFeatureEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kActorTools);

  UIView* mock_view = OCMStrictClassMock([UIView class]);
  web_state_->SetView(mock_view);

  id<CRWWebViewProxy> mock_web_view_proxy =
      OCMStrictProtocolMock(@protocol(CRWWebViewProxy));
  web_state_->SetWebViewProxy(mock_web_view_proxy);

  OCMExpect([mock_web_view_proxy setShouldSuppressInputViews:YES]);
  tab_helper_->SetControlState(ActorControlState::kActorControlled);
  EXPECT_OCMOCK_VERIFY((id)mock_web_view_proxy);
  EXPECT_OCMOCK_VERIFY((id)mock_view);

  // Duplicate call should be a no-op and not re-trigger the proxy setter.
  tab_helper_->SetControlState(ActorControlState::kActorControlled);
  EXPECT_OCMOCK_VERIFY((id)mock_web_view_proxy);
  EXPECT_OCMOCK_VERIFY((id)mock_view);

  __block bool end_editing_called = false;
  __block bool end_editing_called_before_unsuppressing = false;
  OCMExpect([mock_view endEditing:YES]).andDo(^(NSInvocation* /*invocation*/) {
    end_editing_called = true;
  });
  OCMExpect([mock_web_view_proxy setShouldSuppressInputViews:NO])
      .andDo(^(NSInvocation* /*invocation*/) {
        end_editing_called_before_unsuppressing = end_editing_called;
      });
  tab_helper_->SetControlState(ActorControlState::kInactive);
  EXPECT_OCMOCK_VERIFY((id)mock_view);
  EXPECT_OCMOCK_VERIFY((id)mock_web_view_proxy);
  EXPECT_TRUE(end_editing_called_before_unsuppressing);
}

// Tests that leaving `kActorControlled` skips `endEditing:` when the `WebState`
// is unrealized or already being destroyed, while still resetting
// `shouldSuppressInputViews` on the proxy.
TEST_F(ActorTabHelperTest,
       SetControlStateSkipsEndEditingWhenUnrealizedOrBeingDestroyed) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kActorTools);

  UIView* mock_view = OCMStrictClassMock([UIView class]);
  web_state_->SetView(mock_view);

  id<CRWWebViewProxy> mock_web_view_proxy =
      OCMStrictProtocolMock(@protocol(CRWWebViewProxy));
  web_state_->SetWebViewProxy(mock_web_view_proxy);

  // Unrealized `WebState`: should not call `endEditing:` on the view.
  web_state_->SetIsRealized(false);
  OCMExpect([mock_web_view_proxy setShouldSuppressInputViews:YES]);
  tab_helper_->SetControlState(ActorControlState::kActorControlled);
  OCMExpect([mock_web_view_proxy setShouldSuppressInputViews:NO]);
  tab_helper_->SetControlState(ActorControlState::kInactive);
  EXPECT_OCMOCK_VERIFY((id)mock_web_view_proxy);
  EXPECT_OCMOCK_VERIFY((id)mock_view);

  // Realized `WebState` mid-destruction (e.g., `ActorTask::WebStateDestroyed`
  // running before `ActorTabHelper::WebStateDestroyed`): should not call
  // `endEditing:` on the view.
  web_state_->SetIsRealized(true);
  OCMExpect([mock_web_view_proxy setShouldSuppressInputViews:YES]);
  tab_helper_->SetControlState(ActorControlState::kActorControlled);
  web_state_->SetIsBeingDestroyed(true);
  OCMExpect([mock_web_view_proxy setShouldSuppressInputViews:NO]);
  tab_helper_->SetControlState(ActorControlState::kInactive);
  EXPECT_OCMOCK_VERIFY((id)mock_web_view_proxy);
  EXPECT_OCMOCK_VERIFY((id)mock_view);
}

// Tests that setting control state does not update `shouldSuppressInputViews`
// or call `endEditing:` when `kActorToolsDisableInputDuringActuationParam` is
// disabled.
TEST_F(ActorTabHelperTest,
       SetControlStateDoesNotSuppressInputViewsWhenFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kActorTools, {{kActorToolsDisableInputDuringActuationParam, "false"}});

  UIView* mock_view = OCMStrictClassMock([UIView class]);
  web_state_->SetView(mock_view);

  id<CRWWebViewProxy> mock_web_view_proxy =
      OCMStrictProtocolMock(@protocol(CRWWebViewProxy));
  web_state_->SetWebViewProxy(mock_web_view_proxy);

  tab_helper_->SetControlState(ActorControlState::kActorControlled);
  EXPECT_OCMOCK_VERIFY((id)mock_web_view_proxy);
  EXPECT_OCMOCK_VERIFY((id)mock_view);

  tab_helper_->SetControlState(ActorControlState::kInactive);
  EXPECT_OCMOCK_VERIFY((id)mock_web_view_proxy);
  EXPECT_OCMOCK_VERIFY((id)mock_view);
}

// Tests that destroying `ActorTabHelper` while in `kActorControlled` resets
// `shouldSuppressInputViews` to `NO` on the web view proxy when
// `ActorDisablesInputDuringActuation()` is enabled.
TEST_F(ActorTabHelperTest, DestructorClearsInputViewSuppressionWhenActuating) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kActorTools);

  id mock_web_view_proxy = OCMStrictProtocolMock(@protocol(CRWWebViewProxy));
  web_state_->SetWebViewProxy(mock_web_view_proxy);

  OCMExpect([mock_web_view_proxy setShouldSuppressInputViews:YES]);
  tab_helper_->SetControlState(ActorControlState::kActorControlled);
  EXPECT_OCMOCK_VERIFY(mock_web_view_proxy);

  OCMExpect([mock_web_view_proxy setShouldSuppressInputViews:NO]);
  tab_helper_ = nullptr;
  ActorTabHelper::RemoveFromWebState(web_state_.get());
  EXPECT_OCMOCK_VERIFY(mock_web_view_proxy);
}

// Tests that destroying the `WebState` while in `kActorControlled` resets
// `shouldSuppressInputViews` to `NO` on the web view proxy when
// `ActorDisablesInputDuringActuation()` is enabled.
TEST_F(ActorTabHelperTest,
       WebStateDestroyedClearsInputViewSuppressionWhenActuating) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kActorTools);

  id mock_web_view_proxy = OCMStrictProtocolMock(@protocol(CRWWebViewProxy));
  web_state_->SetWebViewProxy(mock_web_view_proxy);

  OCMExpect([mock_web_view_proxy setShouldSuppressInputViews:YES]);
  tab_helper_->SetControlState(ActorControlState::kActorControlled);
  EXPECT_OCMOCK_VERIFY(mock_web_view_proxy);

  OCMExpect([mock_web_view_proxy setShouldSuppressInputViews:NO]);
  tab_helper_ = nullptr;
  web_state_.reset();
  EXPECT_OCMOCK_VERIFY(mock_web_view_proxy);
}

// Tests that `kUserControlled` does not suppress input views, transitioning
// from `kActorControlled` to `kUserControlled` calls `endEditing:YES` before
// unsuppressing input views, and tearing down while `kUserControlled` does not
// touch input view suppression.
TEST_F(ActorTabHelperTest,
       UserControlledDoesNotSuppressInputViewsAndUnsuppressesOnTransition) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kActorTools);

  UIView* mock_view = OCMStrictClassMock([UIView class]);
  web_state_->SetView(mock_view);

  id<CRWWebViewProxy> mock_web_view_proxy =
      OCMStrictProtocolMock(@protocol(CRWWebViewProxy));
  web_state_->SetWebViewProxy(mock_web_view_proxy);

  // `kInactive` -> `kUserControlled` does not suppress input views.
  tab_helper_->SetControlState(ActorControlState::kUserControlled);
  EXPECT_OCMOCK_VERIFY((id)mock_web_view_proxy);
  EXPECT_OCMOCK_VERIFY((id)mock_view);

  // `kUserControlled` -> `kActorControlled` enables input view suppression.
  OCMExpect([mock_web_view_proxy setShouldSuppressInputViews:YES]);
  tab_helper_->SetControlState(ActorControlState::kActorControlled);
  EXPECT_OCMOCK_VERIFY((id)mock_web_view_proxy);
  EXPECT_OCMOCK_VERIFY((id)mock_view);

  // `kActorControlled` -> `kUserControlled` ends editing before lifting
  // suppression so a previously actor-focused field does not pop the keyboard.
  __block bool end_editing_called = false;
  __block bool end_editing_called_before_unsuppressing = false;
  OCMExpect([mock_view endEditing:YES]).andDo(^(NSInvocation* /*invocation*/) {
    end_editing_called = true;
  });
  OCMExpect([mock_web_view_proxy setShouldSuppressInputViews:NO])
      .andDo(^(NSInvocation* /*invocation*/) {
        end_editing_called_before_unsuppressing = end_editing_called;
      });
  tab_helper_->SetControlState(ActorControlState::kUserControlled);
  EXPECT_OCMOCK_VERIFY((id)mock_view);
  EXPECT_OCMOCK_VERIFY((id)mock_web_view_proxy);
  EXPECT_TRUE(end_editing_called_before_unsuppressing);

  // `kUserControlled` -> `kInactive` does not touch the proxy or view.
  tab_helper_->SetControlState(ActorControlState::kInactive);
  EXPECT_OCMOCK_VERIFY((id)mock_view);
  EXPECT_OCMOCK_VERIFY((id)mock_web_view_proxy);

  // Destroying the `WebState` while `kUserControlled` does not touch the proxy
  // or view.
  tab_helper_->SetControlState(ActorControlState::kUserControlled);
  tab_helper_ = nullptr;
  web_state_.reset();
  EXPECT_OCMOCK_VERIFY((id)mock_view);
  EXPECT_OCMOCK_VERIFY((id)mock_web_view_proxy);
}

// Tests that `SetControlState` keeps the tab in `kInactive`, does not suppress
// input views, and does not notify observers when `task_source_info` is `kTtc`.
TEST_F(ActorTabHelperTest, SetControlStateIgnoresActorControlForTtcTaskSource) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kActorTools);

  id mock_web_view_proxy = OCMStrictProtocolMock(@protocol(CRWWebViewProxy));
  web_state_->SetWebViewProxy(mock_web_view_proxy);

  FakeActorTabHelperObserver observer;
  base::ScopedObservation<ActorTabHelper, ActorTabHelperObserver> observation(
      &observer);
  observation.Observe(tab_helper_);

  const actor::TaskSourceInfo ttc_source(actor::TaskSourceInfo::Client::kTtc,
                                         /*id=*/std::nullopt);
  tab_helper_->SetControlState(ActorControlState::kActorControlled, ttc_source);
  EXPECT_EQ(ActorControlState::kInactive, tab_helper_->GetControlState());
  EXPECT_FALSE(web_state_->keep_render_process_alive());
  EXPECT_FALSE(observer.on_control_state_changed_called_);

  tab_helper_->SetControlState(ActorControlState::kUserControlled, ttc_source);
  EXPECT_EQ(ActorControlState::kInactive, tab_helper_->GetControlState());
  EXPECT_FALSE(web_state_->keep_render_process_alive());
  EXPECT_FALSE(observer.on_control_state_changed_called_);
  EXPECT_OCMOCK_VERIFY(mock_web_view_proxy);
}

// Tests that `MaybeHandleNewTabRequest` ignores requests while `kInactive` or
// `kUserControlled`, intercepts and redirects valid HTTP(S) URLs while
// `kActorControlled`, and stops intercepting once the tab leaves
// `kActorControlled`.
TEST_F(ActorTabHelperTest, MaybeHandleNewTabRequestFollowsControlState) {
  EXPECT_FALSE(tab_helper_->MaybeHandleNewTabRequest(GURL(kHttpsPopupUrl)));
  EXPECT_FALSE(navigation_manager()->LoadURLWithParamsWasCalled());

  tab_helper_->SetControlState(ActorControlState::kUserControlled);
  EXPECT_FALSE(tab_helper_->MaybeHandleNewTabRequest(GURL(kHttpsPopupUrl)));
  EXPECT_FALSE(navigation_manager()->LoadURLWithParamsWasCalled());

  tab_helper_->SetControlState(ActorControlState::kActorControlled);
  EXPECT_TRUE(tab_helper_->MaybeHandleNewTabRequest(GURL(kHttpsPopupUrl)));
  ASSERT_TRUE(navigation_manager()->LoadURLWithParamsWasCalled());
  EXPECT_EQ(GURL(kHttpsPopupUrl),
            navigation_manager()->GetLastLoadURLWithParams()->url);

  tab_helper_->SetControlState(ActorControlState::kUserControlled);
  EXPECT_FALSE(
      tab_helper_->MaybeHandleNewTabRequest(GURL(kSecondHttpsPopupUrl)));
  EXPECT_EQ(GURL(kHttpsPopupUrl),
            navigation_manager()->GetLastLoadURLWithParams()->url);

  tab_helper_->SetControlState(ActorControlState::kInactive);
  EXPECT_FALSE(
      tab_helper_->MaybeHandleNewTabRequest(GURL(kSecondHttpsPopupUrl)));
  EXPECT_EQ(GURL(kHttpsPopupUrl),
            navigation_manager()->GetLastLoadURLWithParams()->url);
}

struct NewTabUrlTestCase {
  std::string_view test_name;
  std::string_view url_spec;
  bool expect_in_place_load;
};

class ActorTabHelperNewTabUrlTest
    : public ActorTabHelperTest,
      public testing::WithParamInterface<NewTabUrlTestCase> {};

// Tests that `MaybeHandleNewTabRequest` redirects valid HTTP(S) URLs into a
// renderer-initiated same-tab link navigation with an unset referrer, while
// suppressing empty, invalid, and non-HTTP(S) URLs without overwriting the
// opener `WebState`.
TEST_P(ActorTabHelperNewTabUrlTest, HandlesNewTabRequestWhenActorControlled) {
  tab_helper_->SetControlState(ActorControlState::kActorControlled);

  const GURL target_url(GetParam().url_spec);
  EXPECT_TRUE(tab_helper_->MaybeHandleNewTabRequest(target_url));

  if (!GetParam().expect_in_place_load) {
    EXPECT_FALSE(navigation_manager()->LoadURLWithParamsWasCalled());
    return;
  }

  ASSERT_TRUE(navigation_manager()->LoadURLWithParamsWasCalled());
  std::optional<web::NavigationManager::WebLoadParams> load_params =
      navigation_manager()->GetLastLoadURLWithParams();
  ASSERT_TRUE(load_params.has_value());
  EXPECT_EQ(target_url, load_params->url);
  EXPECT_TRUE(load_params->referrer.url.is_empty());
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(load_params->transition_type,
                                           ui::PAGE_TRANSITION_LINK));
  EXPECT_TRUE(load_params->is_renderer_initiated);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ActorTabHelperNewTabUrlTest,
    testing::Values(NewTabUrlTestCase{"Http", kHttpPopupUrl, true},
                    NewTabUrlTestCase{"Https", kHttpsPopupUrl, true},
                    NewTabUrlTestCase{"Empty", kEmptyUrl, false},
                    NewTabUrlTestCase{"InvalidNonEmpty", kInvalidNonEmptyUrl,
                                      false},
                    NewTabUrlTestCase{"AboutBlank", kAboutBlankUrl, false},
                    NewTabUrlTestCase{"AboutSrcdoc", kAboutSrcdocUrl, false},
                    NewTabUrlTestCase{"JavaScript", kJavaScriptVoidUrl, false},
                    NewTabUrlTestCase{"ChromeWebUI", kChromeVersionUrl, false},
                    NewTabUrlTestCase{"File", kFileTestUrl, false}),
    [](const testing::TestParamInfo<NewTabUrlTestCase>& info) {
      return std::string(info.param.test_name);
    });

// Tests that `IsActorControlled` and `ObserveControlState` handle null,
// unrealized, helper-less, and realized web states.
TEST_F(ActorTabHelperTest, IsActorControlledAndObserveControlStateHelpers) {
  EXPECT_FALSE(ActorTabHelper::IsActorControlled(nullptr));

  web::FakeWebState web_state_without_helper;
  EXPECT_FALSE(ActorTabHelper::IsActorControlled(&web_state_without_helper));

  int callback_count = 0;
  auto increment =
      base::BindRepeating([](int* count) { ++(*count); }, &callback_count);
  EXPECT_FALSE(ActorTabHelper::ObserveControlState(nullptr, increment));
  EXPECT_FALSE(ActorTabHelper::ObserveControlState(&web_state_without_helper,
                                                   increment));

  web_state_->SetIsRealized(false);
  EXPECT_FALSE(ActorTabHelper::IsActorControlled(web_state_.get()));
  EXPECT_FALSE(
      ActorTabHelper::ObserveControlState(web_state_.get(), increment));
  web_state_->SetIsRealized(true);

  base::CallbackListSubscription subscription =
      ActorTabHelper::ObserveControlState(web_state_.get(), increment);
  EXPECT_TRUE(subscription);
  EXPECT_FALSE(ActorTabHelper::IsActorControlled(web_state_.get()));

  tab_helper_->SetControlState(ActorControlState::kActorControlled);
  EXPECT_TRUE(ActorTabHelper::IsActorControlled(web_state_.get()));
  EXPECT_EQ(1, callback_count);

  tab_helper_->SetControlState(ActorControlState::kUserControlled);
  EXPECT_FALSE(ActorTabHelper::IsActorControlled(web_state_.get()));
  EXPECT_EQ(2, callback_count);

  tab_helper_->SetControlState(ActorControlState::kInactive);
  EXPECT_FALSE(ActorTabHelper::IsActorControlled(web_state_.get()));
  EXPECT_EQ(3, callback_count);
}

// Tests that `DidObserveContent` caches actionable `AnnotatedPageContent`
// snapshots and replaces older snapshots with newer actionable ones.
TEST_F(ActorTabHelperTest, DidObserveContentCachesAndReplacesActionable) {
  using optimization_guide::proto::
      ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS;

  EXPECT_EQ(tab_helper_->GetLastObservedPageContent(), nullptr);

  tab_helper_->DidObserveContent(actor::BuildAnnotatedPageContent(
      "doc-1", ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS));
  const optimization_guide::proto::AnnotatedPageContent* cached =
      tab_helper_->GetLastObservedPageContent();
  ASSERT_NE(cached, nullptr);
  EXPECT_EQ(cached->mode(), ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS);
  EXPECT_EQ(cached->main_frame_data().document_identifier().serialized_token(),
            "doc-1");

  tab_helper_->DidObserveContent(actor::BuildAnnotatedPageContent(
      "doc-2", ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS));
  cached = tab_helper_->GetLastObservedPageContent();
  ASSERT_NE(cached, nullptr);
  EXPECT_EQ(cached->main_frame_data().document_identifier().serialized_token(),
            "doc-2");
}

// Tests that `DidObserveContent` ignores non-actionable `AnnotatedPageContent`
// snapshots both when the cache is empty and when an actionable snapshot is
// already cached.
TEST_F(ActorTabHelperTest, DidObserveContentIgnoresNonActionable) {
  using optimization_guide::proto::
      ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS;
  using optimization_guide::proto::ANNOTATED_PAGE_CONTENT_MODE_DEFAULT;

  tab_helper_->DidObserveContent(actor::BuildAnnotatedPageContent(
      "doc-default-initial", ANNOTATED_PAGE_CONTENT_MODE_DEFAULT));
  EXPECT_EQ(tab_helper_->GetLastObservedPageContent(), nullptr);

  tab_helper_->DidObserveContent(actor::BuildAnnotatedPageContent(
      "doc-1", ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS));
  tab_helper_->DidObserveContent(actor::BuildAnnotatedPageContent(
      "doc-default-later", ANNOTATED_PAGE_CONTENT_MODE_DEFAULT));

  const optimization_guide::proto::AnnotatedPageContent* cached =
      tab_helper_->GetLastObservedPageContent();
  ASSERT_NE(cached, nullptr);
  EXPECT_EQ(cached->main_frame_data().document_identifier().serialized_token(),
            "doc-1");
}

// Tests that `ClearLastObservedPageContent` clears the cached observation while
// allowing subsequent actionable observations to be cached again.
TEST_F(ActorTabHelperTest, ClearLastObservedPageContentClearsCache) {
  using optimization_guide::proto::
      ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS;

  tab_helper_->DidObserveContent(actor::BuildAnnotatedPageContent(
      "doc-1", ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS));
  ASSERT_NE(tab_helper_->GetLastObservedPageContent(), nullptr);

  tab_helper_->ClearLastObservedPageContent();
  EXPECT_EQ(tab_helper_->GetLastObservedPageContent(), nullptr);

  tab_helper_->DidObserveContent(actor::BuildAnnotatedPageContent(
      "doc-2", ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS));
  const optimization_guide::proto::AnnotatedPageContent* cached =
      tab_helper_->GetLastObservedPageContent();
  ASSERT_NE(cached, nullptr);
  EXPECT_EQ(cached->main_frame_data().document_identifier().serialized_token(),
            "doc-2");
}

// Tests that `WebStateDestroyed` clears the cached observation and causes later
// `DidObserveContent` updates to be ignored.
TEST_F(ActorTabHelperTest,
       WebStateDestroyedClearsObservedContentAndIgnoresUpdates) {
  using optimization_guide::proto::
      ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS;

  const optimization_guide::proto::AnnotatedPageContent content =
      actor::BuildAnnotatedPageContent(
          "doc-1", ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS);
  tab_helper_->DidObserveContent(content);
  ASSERT_NE(tab_helper_->GetLastObservedPageContent(), nullptr);

  tab_helper_->WebStateDestroyed(web_state_.get());
  EXPECT_EQ(tab_helper_->GetLastObservedPageContent(), nullptr);

  tab_helper_->DidObserveContent(content);
  EXPECT_EQ(tab_helper_->GetLastObservedPageContent(), nullptr);
}

// Tests that `is_showing_error_page` tracks committed non-same-document
// navigations and ignores uncommitted or same-document navigations.
TEST_F(ActorTabHelperTest, TracksCommittedErrorPageState) {
  EXPECT_FALSE(tab_helper_->is_showing_error_page());

  // Uncommitted error navigation does not mark the tab as showing an error.
  web::FakeNavigationContext uncommitted_error;
  uncommitted_error.SetHasCommitted(false);
  uncommitted_error.SetError([NSError
      errorWithDomain:NSURLErrorDomain
                 code:NSURLErrorNotConnectedToInternet
             userInfo:nil]);
  web_state_->OnNavigationFinished(&uncommitted_error);
  EXPECT_FALSE(tab_helper_->is_showing_error_page());

  // Committed error navigation marks the tab as showing an error page.
  web::FakeNavigationContext committed_error;
  committed_error.SetHasCommitted(true);
  committed_error.SetError([NSError
      errorWithDomain:NSURLErrorDomain
                 code:NSURLErrorNotConnectedToInternet
             userInfo:nil]);
  web_state_->OnNavigationFinished(&committed_error);
  EXPECT_TRUE(tab_helper_->is_showing_error_page());

  // Same-document navigation preserves the error-page state.
  web::FakeNavigationContext same_document;
  same_document.SetHasCommitted(true);
  same_document.SetIsSameDocument(true);
  web_state_->OnNavigationFinished(&same_document);
  EXPECT_TRUE(tab_helper_->is_showing_error_page());

  // Uncommitted non-error navigation preserves the error-page state.
  web::FakeNavigationContext uncommitted_ok;
  uncommitted_ok.SetHasCommitted(false);
  web_state_->OnNavigationFinished(&uncommitted_ok);
  EXPECT_TRUE(tab_helper_->is_showing_error_page());

  // Subsequent committed non-error navigation clears the error-page state.
  web::FakeNavigationContext committed_ok;
  committed_ok.SetHasCommitted(true);
  web_state_->OnNavigationFinished(&committed_ok);
  EXPECT_FALSE(tab_helper_->is_showing_error_page());
}

}  // namespace
