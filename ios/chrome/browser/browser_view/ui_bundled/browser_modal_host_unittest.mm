// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/browser_view/ui_bundled/browser_modal_host.h"

#import <PassKit/PassKit.h>
#import <UIKit/UIKit.h>

#import <optional>

#import "base/apple/foundation_util.h"
#import "base/functional/bind.h"
#import "base/ios/block_types.h"
#import "base/memory/raw_ptr.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "components/autofill/core/browser/suggestions/suggestion_type.h"
#import "components/autofill/ios/browser/form_suggestion.h"
#import "components/autofill/ios/form_util/form_activity_params.h"
#import "components/collaboration/test_support/mock_collaboration_service.h"
#import "components/data_sharing/public/group_data.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/keyed_service/core/keyed_service.h"
#import "components/profile_metrics/browser_profile_type.h"
#import "components/saved_tab_groups/public/saved_tab_group.h"
#import "components/saved_tab_groups/test_support/mock_tab_group_sync_service.h"
#import "components/send_tab_to_self/metrics_util.h"
#import "components/sync/base/collaboration_id.h"
#import "components/sync/service/sync_service.h"
#import "components/sync/test/mock_sync_service.h"
#import "components/tab_groups/tab_group_color.h"
#import "components/tab_groups/tab_group_id.h"
#import "components/tab_groups/tab_group_visual_data.h"
#import "components/test/ios/test_utils.h"
#import "components/trusted_vault/trusted_vault_client.h"
#import "components/trusted_vault/trusted_vault_server_constants.h"
#import "ios/chrome/browser/authentication/signin/non_modal_promo/coordinator/non_modal_signin_promo_coordinator.h"
#import "ios/chrome/browser/authentication/signin/non_modal_promo/coordinator/non_modal_signin_promo_types.h"
#import "ios/chrome/browser/authentication/trusted_vault_reauthentication/coordinator/trusted_vault_reauthentication_coordinator.h"
#import "ios/chrome/browser/authentication/trusted_vault_reauthentication/coordinator/trusted_vault_reauthentication_coordinator_delegate.h"
#import "ios/chrome/browser/authentication/ui_bundled/enterprise/enterprise_prompt/enterprise_prompt_coordinator.h"
#import "ios/chrome/browser/authentication/ui_bundled/enterprise/enterprise_prompt/enterprise_prompt_type.h"
#import "ios/chrome/browser/collaboration/model/collaboration_service_factory.h"
#import "ios/chrome/browser/default_browser/model/features.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/default_browser/model/utils_test_support.h"
#import "ios/chrome/browser/default_browser/promo/contextual/coordinator/contextual_default_browser_promo_coordinator.h"
#import "ios/chrome/browser/default_browser/promo/contextual/public/contextual_default_browser_promo_constants.h"
#import "ios/chrome/browser/default_browser/promo/generic/coordinator/default_browser_generic_promo_coordinator.h"
#import "ios/chrome/browser/default_browser/promo/generic/public/default_browser_generic_promo_commands.h"
#import "ios/chrome/browser/download/coordinator/download_list_coordinator.h"
#import "ios/chrome/browser/download/coordinator/pass_kit_coordinator.h"
#import "ios/chrome/browser/download/model/external_app_util.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/first_run/coordinator/deferred_first_run_coordinator.h"
#import "ios/chrome/browser/fullscreen/public/fullscreen_metrics.h"
#import "ios/chrome/browser/intelligence/actor/coordinator/actor_overlay_coordinator.h"
#import "ios/chrome/browser/omnibox/model/omnibox_focus/omnibox_focus_browser_agent.h"
#import "ios/chrome/browser/passwords/bottom_sheet/coordinator/credential_suggestion_bottom_sheet_coordinator.h"
#import "ios/chrome/browser/picture_in_picture/coordinator/picture_in_picture_coordinator.h"
#import "ios/chrome/browser/picture_in_picture/public/picture_in_picture_configuration.h"
#import "ios/chrome/browser/promos_manager/coordinator/promos_manager_coordinator.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager_factory.h"
#import "ios/chrome/browser/push_notification/coordinator/notifications_opt_in_coordinator.h"
#import "ios/chrome/browser/push_notification/model/constants.h"
#import "ios/chrome/browser/save_to_photos/ui_bundled/save_to_photos_coordinator.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_service.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_service_factory.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_sync_service_factory.h"
#import "ios/chrome/browser/send_tab_to_self/coordinator/send_tab_to_self_coordinator.h"
#import "ios/chrome/browser/settings/autofill/payments/coordinator/autofill_add_credit_card_coordinator.h"
#import "ios/chrome/browser/settings/clear_browsing_data/coordinator/quick_delete_coordinator.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_scene_agent.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_ui_provider.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/tab_group.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/activity_service_commands.h"
#import "ios/chrome/browser/shared/public/commands/actor_overlay_commands.h"
#import "ios/chrome/browser/shared/public/commands/actuation_form_suggestions_commands.h"
#import "ios/chrome/browser/shared/public/commands/autofill_commands.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/contextual_default_browser_promo_commands.h"
#import "ios/chrome/browser/shared/public/commands/contextual_panel_entrypoint_iph_commands.h"
#import "ios/chrome/browser/shared/public/commands/credential_bottom_sheet_commands.h"
#import "ios/chrome/browser/shared/public/commands/credential_provider_promo_commands.h"
#import "ios/chrome/browser/shared/public/commands/download_list_commands.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"
#import "ios/chrome/browser/shared/public/commands/non_modal_signin_promo_commands.h"
#import "ios/chrome/browser/shared/public/commands/notifications_opt_in_commands.h"
#import "ios/chrome/browser/shared/public/commands/picture_in_picture_commands.h"
#import "ios/chrome/browser/shared/public/commands/policy_change_commands.h"
#import "ios/chrome/browser/shared/public/commands/promos_manager_commands.h"
#import "ios/chrome/browser/shared/public/commands/quick_delete_commands.h"
#import "ios/chrome/browser/shared/public/commands/save_image_to_photos_command.h"
#import "ios/chrome/browser/shared/public/commands/save_to_photos_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_sign_in_commands.h"
#import "ios/chrome/browser/shared/public/commands/send_tab_to_self_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/shared_tab_group_last_tab_closed_alert_command.h"
#import "ios/chrome/browser/shared/public/commands/shared_tab_group_last_tab_closed_alert_commands.h"
#import "ios/chrome/browser/shared/public/commands/sync_presenter_commands.h"
#import "ios/chrome/browser/shared/public/commands/tab_picker_commands.h"
#import "ios/chrome/browser/shared/public/commands/web_content_commands.h"
#import "ios/chrome/browser/shared/public/commands/whats_new_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/sharing/ui_bundled/sharing_coordinator.h"
#import "ios/chrome/browser/sharing/ui_bundled/sharing_coordinator_delegate.h"
#import "ios/chrome/browser/sharing/ui_bundled/sharing_params.h"
#import "ios/chrome/browser/store_kit/model/store_kit_coordinator.h"
#import "ios/chrome/browser/store_kit/model/store_kit_coordinator_delegate.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/tab_picker/coordinator/tab_picker_coordinator.h"
#import "ios/chrome/browser/tab_picker/public/tab_picker_snackbar_presenter.h"
#import "ios/chrome/browser/whats_new/coordinator/whats_new_coordinator.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/thread/web_task_traits.h"
#import "ios/web/public/thread/web_thread.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"
#import "url/origin.h"

// View controller test double exposing a controllable `transitionCoordinator`
// to simulate an active UIKit presentation or dismissal transition.
@interface FakeTransitioningViewController : UIViewController

// Active transition coordinator returned by `-transitionCoordinator`.
@property(nonatomic) id<UIViewControllerTransitionCoordinator>
    fakeTransitionCoordinator;

// Number of transition completion blocks registered on the active transition.
@property(nonatomic, readonly) NSUInteger registeredCompletionCount;

// Installs a mock `transitionCoordinator` that records completion blocks
// registered via `-animateAlongsideTransition:completion:`.
- (void)beginFakeTransition;

// Clears `fakeTransitionCoordinator` and invokes all recorded completion
// blocks.
- (void)completeFakeTransition;

@end

@implementation FakeTransitioningViewController {
  NSMutableArray<void (^)(id<UIViewControllerTransitionCoordinatorContext>)>*
      _transitionCompletions;
}

- (NSUInteger)registeredCompletionCount {
  return _transitionCompletions.count;
}

- (void)beginFakeTransition {
  _transitionCompletions = [[NSMutableArray alloc] init];
  NSMutableArray<void (^)(id<UIViewControllerTransitionCoordinatorContext>)>*
      completions = _transitionCompletions;
  id mockTransitionCoordinator =
      OCMProtocolMock(@protocol(UIViewControllerTransitionCoordinator));
  OCMStub(
      [mockTransitionCoordinator
          animateAlongsideTransition:nil
                          completion:[OCMArg checkWithBlock:^BOOL(id block) {
                            if (block) {
                              [completions addObject:[block copy]];
                            }
                            return YES;
                          }]])
      .andReturn(YES);
  self.fakeTransitionCoordinator = mockTransitionCoordinator;
}

- (void)completeFakeTransition {
  NSArray<void (^)(id<UIViewControllerTransitionCoordinatorContext>)>*
      completions = [_transitionCompletions copy];
  _transitionCompletions = nil;
  self.fakeTransitionCoordinator = nil;
  for (void (^completion)(id<UIViewControllerTransitionCoordinatorContext>)
           in completions) {
    completion(nil);
  }
}

#pragma mark - UIViewController

- (id<UIViewControllerTransitionCoordinator>)transitionCoordinator {
  return self.fakeTransitionCoordinator;
}

@end

// Test fixture for BrowserModalHost testing.
class BrowserModalHostTest : public PlatformTest {
 protected:
  BrowserModalHostTest() : BrowserModalHostTest(TestProfileIOS::Builder()) {}

  // Creates the fixture with a profile built from `profile_builder`, so that
  // subclasses can install testing factories.
  explicit BrowserModalHostTest(TestProfileIOS::Builder profile_builder) {
    profile_ = std::move(profile_builder).Build();
    scene_state_ = [[SceneState alloc] init];
    LayoutGuideSceneAgent* layout_guide_scene_agent =
        [[LayoutGuideSceneAgent alloc] init];
    [scene_state_ addAgent:layout_guide_scene_agent];
    browser_ = std::make_unique<TestBrowser>(profile_.get(), scene_state_);
    base_view_controller_ = [[UIViewController alloc] init];
    modal_host_ = [[BrowserModalHost alloc] initWithBrowser:browser_.get()];
    [modal_host_ setBaseViewControllerForModals:base_view_controller_];
    [modal_host_ startHostingCommandProtocols];
  }

  ~BrowserModalHostTest() override {
    [modal_host_ stopHostingCommandProtocols];
  }

  void InsertWebState() {
    auto web_state = std::make_unique<web::FakeWebState>();
    browser_->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());
  }

  web::WebState* GetActiveWebState() {
    return browser_->GetWebStateList()->GetActiveWebState();
  }

  // Flushes tasks already queued on the UI thread task runner.
  void FlushUITaskRunner() {
    base::test::TestFuture<void> flush_future;
    web::GetUIThreadTaskRunner({})->PostTask(FROM_HERE,
                                             flush_future.GetCallback());
    EXPECT_TRUE(flush_future.Wait());
  }

  // Installs a `FakeTransitioningViewController` as the modal base view
  // controller with an active transition in progress, and returns it.
  FakeTransitioningViewController* InstallTransitioningBaseViewController() {
    FakeTransitioningViewController* transitioning_view_controller =
        [[FakeTransitioningViewController alloc] init];
    base_view_controller_ = transitioning_view_controller;
    [modal_host_ setBaseViewControllerForModals:transitioning_view_controller];
    [transitioning_view_controller beginFakeTransition];
    return transitioning_view_controller;
  }

  // Verifies that showing What's New starts a `WhatsNewCoordinator` with
  // `displayedAsPromo` set to `displayed_as_promo`, and that
  // `-dismissWhatsNew` stops it.
  void VerifyWhatsNewCoordinatorLifecycle(bool displayed_as_promo) {
    id class_mock = OCMStrictClassMock([WhatsNewCoordinator class]);
    [class_mock setExpectationOrderMatters:YES];
    WhatsNewCoordinator* mock_coordinator = class_mock;
    OCMExpect([class_mock alloc]).andReturn(class_mock);
    OCMExpect([mock_coordinator initWithBaseViewController:base_view_controller_
                                                   browser:browser_.get()])
        .andReturn(mock_coordinator);
    OCMExpect(
        [mock_coordinator setDisplayedAsPromo:displayed_as_promo ? YES : NO]);
    OCMExpect([mock_coordinator start]);

    id<WhatsNewCommands> handler =
        HandlerForProtocol(browser_->GetCommandDispatcher(), WhatsNewCommands);
    if (displayed_as_promo) {
      [handler showWhatsNewPromo];
    } else {
      [handler showWhatsNew];
    }
    EXPECT_OCMOCK_VERIFY(class_mock);

    OCMExpect([mock_coordinator stop]);
    [handler dismissWhatsNew];
    EXPECT_OCMOCK_VERIFY(class_mock);
    [class_mock stopMocking];
  }

  // Triggers `-showFullscreenSigninPromo` while `current_promo` is displayed
  // and returns the captured `SceneSignInCommands` completion callback.
  SigninCoordinatorCompletionCallback
  TriggerFullscreenSigninPromoWithCurrentPromo(
      promos_manager::Promo current_promo) {
    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
    id mock_scene_sign_in_handler =
        OCMStrictProtocolMock(@protocol(SceneSignInCommands));
    [dispatcher startDispatchingToTarget:mock_scene_sign_in_handler
                             forProtocol:@protocol(SceneSignInCommands)];

    __block SigninCoordinatorCompletionCallback completion_block = nil;
    OCMExpect([mock_scene_sign_in_handler
        showFullscreenSigninPromoWithCompletion:
            [OCMArg checkWithBlock:^BOOL(
                        SigninCoordinatorCompletionCallback callback) {
              completion_block = callback;
              return callback != nil;
            }]]);

    PromosManagerFactory::GetForProfile(profile_.get())
        ->ForcedPromoWillBeDisplayed(current_promo);

    id<PromosManagerCommands> promos_handler =
        HandlerForProtocol(dispatcher, PromosManagerCommands);
    [promos_handler showFullscreenSigninPromo];
    EXPECT_OCMOCK_VERIFY(mock_scene_sign_in_handler);
    return completion_block;
  }

  // Starts Quick Delete backed by `class_mock` (a `QuickDeleteCoordinator`
  // class mock), verifies it was started, and returns the `QuickDeleteCommands`
  // handler.
  id<QuickDeleteCommands> StartQuickDeleteWithMockCoordinator(id class_mock) {
    QuickDeleteCoordinator* mock_coordinator = class_mock;
    OCMExpect([class_mock alloc]).andReturn(class_mock);
    OCMExpect([[class_mock ignoringNonObjectArgs]
                     initWithBaseViewController:[OCMArg any]
                                        browser:browser_.get()
                  canPerformRadialWipeAnimation:YES])
        .andReturn(mock_coordinator);
    OCMExpect([mock_coordinator start]);

    id<QuickDeleteCommands> handler = HandlerForProtocol(
        browser_->GetCommandDispatcher(), QuickDeleteCommands);
    [handler showQuickDeleteAndCanPerformRadialWipeAnimation:YES];
    EXPECT_OCMOCK_VERIFY(class_mock);
    return handler;
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  SceneState* scene_state_;
  std::unique_ptr<TestBrowser> browser_;
  UIViewController* base_view_controller_;
  BrowserModalHost* modal_host_;
};

// Tests that BrowserModalHost starts and stops the SaveToPhotosCoordinator
// properly when SaveToPhotosCommands are issued.
TEST_F(BrowserModalHostTest, StartsAndStopsSaveToPhotosCoordinator) {
  // Mock the SaveToPhotosCoordinator class.
  id mockSaveToPhotosCoordinator =
      OCMStrictClassMock([SaveToPhotosCoordinator class]);

  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  id<SaveToPhotosCommands> handler =
      HandlerForProtocol(dispatcher, SaveToPhotosCommands);

  // Insert a web state into the Browser.
  InsertWebState();

  GURL fakeImageURL("http://www.example.com/image.jpg");
  web::Referrer fakeImageReferrer;
  web::WebState* webState = GetActiveWebState();
  SaveImageToPhotosCommand* command = [[SaveImageToPhotosCommand alloc]
      initWithImageURL:fakeImageURL
              referrer:fakeImageReferrer
              webState:webState
               frameID:"fake_frame_id"
           frameOrigin:url::Origin::Create(GURL("http://chromium.test/"))];

  // Tests that -[BrowserModalHost saveImageToPhotos:] starts the
  // SaveToPhotosCoordinator.
  OCMExpect([mockSaveToPhotosCoordinator alloc])
      .andReturn(mockSaveToPhotosCoordinator);
  OCMExpect([[mockSaveToPhotosCoordinator ignoringNonObjectArgs]
                initWithBaseViewController:base_view_controller_
                                   browser:browser_.get()
                                  imageURL:command.imageURL
                                  referrer:command.referrer
                                  webState:command.webState.get()
                                   frameID:command.frameID
                               frameOrigin:command.frameOrigin])
      .andReturn(mockSaveToPhotosCoordinator);
  OCMExpect([(SaveToPhotosCoordinator*)mockSaveToPhotosCoordinator start]);
  [handler saveImageToPhotos:command];
  EXPECT_OCMOCK_VERIFY(mockSaveToPhotosCoordinator);

  // Tests that -[BrowserModalHost stopSaveToPhotos:] stops the
  // SaveToPhotosCoordinator.
  OCMExpect([mockSaveToPhotosCoordinator stop]);
  [handler stopSaveToPhotos];
  EXPECT_OCMOCK_VERIFY(mockSaveToPhotosCoordinator);
}

// Tests that `-showShareSheet` is leaving fullscreen and starting the share
// coordinator.
TEST_F(BrowserModalHostTest, ShowShareSheet) {
  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  id mock_fullscreen_handler =
      OCMStrictProtocolMock(@protocol(FullscreenCommands));
  [dispatcher startDispatchingToTarget:mock_fullscreen_handler
                           forProtocol:@protocol(FullscreenCommands)];
  OCMExpect([mock_fullscreen_handler
      exitFullscreenWithTrigger:FullscreenModeTransitionTrigger::kShareSheet
                       animated:YES]);

  UIView* source = [[UIView alloc] init];

  id classMock = OCMClassMock([SharingCoordinator class]);
  SharingCoordinator* mockSharingCoordinator = classMock;
  OCMExpect([classMock alloc]).andReturn(classMock);
  OCMExpect([[classMock ignoringNonObjectArgs]
                initWithBaseViewController:[OCMArg any]
                                   browser:browser_.get()
                                    params:[OCMArg any]
                                sourceItem:source])
      .andReturn(mockSharingCoordinator);
  OCMExpect([mockSharingCoordinator start]);

  id<ActivityServiceCommands> handler =
      HandlerForProtocol(dispatcher, ActivityServiceCommands);

  [handler showShareSheetFromShareButton:source];

  // Check that fullscreen is exited and `-start` has been called.
  EXPECT_OCMOCK_VERIFY(mock_fullscreen_handler);
  EXPECT_OCMOCK_VERIFY(classMock);
}

// Tests that `BrowserModalHost` stops and clears `SharingCoordinator` when the
// coordinator requests teardown via its delegate.
TEST_F(BrowserModalHostTest, ShowShareSheet_DelegateShouldStop) {
  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  id<FullscreenCommands> mock_fullscreen_handler =
      OCMProtocolMock(@protocol(FullscreenCommands));
  [dispatcher startDispatchingToTarget:mock_fullscreen_handler
                           forProtocol:@protocol(FullscreenCommands)];

  UIView* source = [[UIView alloc] init];

  OCMockObject* class_mock = OCMClassMock([SharingCoordinator class]);
  SharingCoordinator* mock_sharing_coordinator =
      static_cast<SharingCoordinator*>(class_mock);
  absl::Cleanup cleanup = [&] {
    [modal_host_ clearPresentedState];
    [class_mock stopMocking];
  };

  OCMExpect([static_cast<id>(class_mock) alloc])
      .andReturn(mock_sharing_coordinator);
  OCMExpect([mock_sharing_coordinator initWithBaseViewController:[OCMArg any]
                                                         browser:browser_.get()
                                                          params:[OCMArg any]
                                                      sourceItem:source])
      .ignoringNonObjectArgs()
      .andReturn(mock_sharing_coordinator);
  __block id<SharingCoordinatorDelegate> delegate = nil;
  OCMExpect(
      [mock_sharing_coordinator setDelegate:AssignValueToVariable(delegate)]);
  OCMExpect([mock_sharing_coordinator start]);

  id<ActivityServiceCommands> handler =
      HandlerForProtocol(dispatcher, ActivityServiceCommands);
  [handler showShareSheetFromShareButton:source];
  ASSERT_EQ(static_cast<id>(delegate), modal_host_);
  EXPECT_OCMOCK_VERIFY(class_mock);

  OCMExpect([mock_sharing_coordinator setDelegate:nil]);
  OCMExpect([mock_sharing_coordinator stop]);
  [delegate sharingCoordinatorShouldStop:mock_sharing_coordinator];
  EXPECT_OCMOCK_VERIFY(class_mock);

  // Verify the coordinator reference was cleared so subsequent teardown does
  // not stop it again.
  OCMReject([mock_sharing_coordinator stop]);
  [modal_host_ clearPresentedState];
  EXPECT_OCMOCK_VERIFY(class_mock);
}

// Tests that `-showShareSheetForChromeApp` is instantiating the
// SharingCoordinator with SharingParams where scenario is ShareChrome, leaving
// fullscreen and starting the share coordinator.
TEST_F(BrowserModalHostTest, ShowShareSheetForChromeApp) {
  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  id mock_fullscreen_handler =
      OCMStrictProtocolMock(@protocol(FullscreenCommands));
  [dispatcher startDispatchingToTarget:mock_fullscreen_handler
                           forProtocol:@protocol(FullscreenCommands)];
  OCMExpect([mock_fullscreen_handler
      exitFullscreenWithTrigger:FullscreenModeTransitionTrigger::kShareSheet
                       animated:YES]);

  id expectShareChromeScenarioArg =
      [OCMArg checkWithBlock:^BOOL(SharingParams* params) {
        return params.scenario == SharingScenario::ShareChrome;
      }];

  id classMock = OCMClassMock([SharingCoordinator class]);
  SharingCoordinator* mockSharingCoordinator = classMock;
  OCMExpect([classMock alloc]).andReturn(classMock);
  OCMExpect([[classMock ignoringNonObjectArgs]
                initWithBaseViewController:[OCMArg any]
                                   browser:browser_.get()
                                    params:expectShareChromeScenarioArg
                                sourceItem:[OCMArg any]])
      .andReturn(mockSharingCoordinator);
  OCMExpect([mockSharingCoordinator start]);

  id<ActivityServiceCommands> handler =
      HandlerForProtocol(dispatcher, ActivityServiceCommands);

  [handler showShareSheetForChromeApp];

  // Check that fullscreen is exited and `-start` has been called.
  EXPECT_OCMOCK_VERIFY(mock_fullscreen_handler);
  EXPECT_OCMOCK_VERIFY(classMock);
}

// Tests that `-showDownloadList` starts the DownloadListCoordinator.
TEST_F(BrowserModalHostTest, ShowDownloadList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kDownloadList);

  id classMock = OCMClassMock([DownloadListCoordinator class]);
  DownloadListCoordinator* mockCoordinator = classMock;
  OCMExpect([classMock alloc]).andReturn(classMock);
  OCMExpect([[classMock ignoringNonObjectArgs]
                initWithBaseViewController:base_view_controller_
                                   browser:browser_.get()])
      .andReturn(mockCoordinator);
  OCMExpect([mockCoordinator start]);

  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  id<DownloadListCommands> handler =
      HandlerForProtocol(dispatcher, DownloadListCommands);

  [handler showDownloadList];

  EXPECT_OCMOCK_VERIFY(classMock);
}

// Tests that `-showDownloadList` opens the Files app when the download list is
// disabled.
TEST_F(BrowserModalHostTest, ShowDownloadListOpensFilesAppWhenDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kDownloadList);
  base::HistogramTester histogram_tester;

  NSURL* url = GetFilesAppUrl();
  ASSERT_TRUE(url);

  UIApplication* shared_application = [UIApplication sharedApplication];
  ASSERT_TRUE([shared_application canOpenURL:url]);

  id classMock = OCMClassMock([DownloadListCoordinator class]);
  OCMReject([classMock alloc]);

  id shared_application_mock = OCMPartialMock(shared_application);
  OCMExpect([shared_application_mock openURL:url
                                     options:[OCMArg any]
                           completionHandler:nil]);

  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  id<DownloadListCommands> handler =
      HandlerForProtocol(dispatcher, DownloadListCommands);

  [handler showDownloadList];

  EXPECT_OCMOCK_VERIFY(shared_application_mock);
  EXPECT_OCMOCK_VERIFY(classMock);
  histogram_tester.ExpectUniqueSample(
      "Download.OpenDownloads.PerProfileType",
      profile_metrics::BrowserProfileType::kRegular, 1);
  [shared_application_mock stopMocking];
  [classMock stopMocking];
}

// Tests that `-showAddCreditCard` starts the AutofillAddCreditCardCoordinator
// and that `-clearPresentedState` stops it.
TEST_F(BrowserModalHostTest, StartsAndClearsAddCreditCardCoordinator) {
  id classMock = OCMClassMock([AutofillAddCreditCardCoordinator class]);
  AutofillAddCreditCardCoordinator* mockCoordinator = classMock;
  OCMExpect([classMock alloc]).andReturn(classMock);
  OCMExpect([[classMock ignoringNonObjectArgs]
                initWithBaseViewController:base_view_controller_
                                   browser:browser_.get()])
      .andReturn(mockCoordinator);
  OCMExpect([mockCoordinator setDelegate:[OCMArg isNotNil]]);
  OCMExpect([mockCoordinator start]);

  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  id<AutofillCommands> handler =
      HandlerForProtocol(dispatcher, AutofillCommands);

  [handler showAddCreditCard];

  EXPECT_OCMOCK_VERIFY(classMock);

  OCMExpect([mockCoordinator stop]);
  OCMExpect([mockCoordinator setDelegate:nil]);

  [modal_host_ clearPresentedState];

  EXPECT_OCMOCK_VERIFY(classMock);
  [classMock stopMocking];
}

// Tests that `-sendTabToSelfToDeviceWithURL:...` starts the
// SendTabToSelfCoordinator using the default base view controller when no scene
// UI provider is available.
TEST_F(BrowserModalHostTest,
       SendTabToSelfStartsCoordinatorWithDefaultBaseViewController) {
  id classMock = OCMClassMock([SendTabToSelfCoordinator class]);
  SendTabToSelfCoordinator* mockCoordinator = classMock;
  OCMExpect([classMock alloc]).andReturn(classMock);
  OCMExpect([[classMock ignoringNonObjectArgs]
                initWithBaseViewController:base_view_controller_
                                   browser:browser_.get()
                                       url:GURL("https://www.example.com")
                                     title:@"Example Title"
                     targetDeviceCacheGUID:@"target_guid"
                          targetDeviceName:@"Target Device"
                                entryPoint:send_tab_to_self::ShareEntryPoint::
                                               kShareSheet])
      .andReturn(mockCoordinator);
  __block base::test::TestFuture<void> start_future;
  OCMExpect([mockCoordinator start]).andDo(^(NSInvocation* invocation) {
    start_future.SetValue();
  });

  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  id<SendTabToSelfCommands> handler =
      HandlerForProtocol(dispatcher, SendTabToSelfCommands);

  [handler sendTabToSelfToDeviceWithURL:GURL("https://www.example.com")
                                  title:@"Example Title"
                               deviceID:@"target_guid"
                             deviceName:@"Target Device"
                             entryPoint:send_tab_to_self::ShareEntryPoint::
                                            kShareSheet];

  EXPECT_TRUE(start_future.Wait());
  EXPECT_OCMOCK_VERIFY(classMock);
}

// Tests that `-sendTabToSelfToDeviceWithURL:...` starts the
// SendTabToSelfCoordinator using the active view controller from the scene UI
// provider when available.
TEST_F(
    BrowserModalHostTest,
    SendTabToSelfStartsCoordinatorWithActiveViewControllerFromSceneUIProvider) {
  UIViewController* activeViewController = [[UIViewController alloc] init];
  id mockSceneUIProvider = OCMProtocolMock(@protocol(SceneUIProvider));
  OCMStub([mockSceneUIProvider activeViewController])
      .andReturn(activeViewController);
  scene_state_.controller = (SceneController*)mockSceneUIProvider;

  id classMock = OCMClassMock([SendTabToSelfCoordinator class]);
  SendTabToSelfCoordinator* mockCoordinator = classMock;
  OCMExpect([classMock alloc]).andReturn(classMock);
  OCMExpect([[classMock ignoringNonObjectArgs]
                initWithBaseViewController:activeViewController
                                   browser:browser_.get()
                                       url:GURL("https://www.example.com")
                                     title:@"Example Title"
                     targetDeviceCacheGUID:@"target_guid"
                          targetDeviceName:@"Target Device"
                                entryPoint:send_tab_to_self::ShareEntryPoint::
                                               kShareSheet])
      .andReturn(mockCoordinator);
  __block base::test::TestFuture<void> start_future;
  OCMExpect([mockCoordinator start]).andDo(^(NSInvocation* invocation) {
    start_future.SetValue();
  });

  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  id<SendTabToSelfCommands> handler =
      HandlerForProtocol(dispatcher, SendTabToSelfCommands);

  [handler sendTabToSelfToDeviceWithURL:GURL("https://www.example.com")
                                  title:@"Example Title"
                               deviceID:@"target_guid"
                             deviceName:@"Target Device"
                             entryPoint:send_tab_to_self::ShareEntryPoint::
                                            kShareSheet];

  EXPECT_TRUE(start_future.Wait());
  EXPECT_OCMOCK_VERIFY(classMock);
}

// Tests that `-showTabPickerWithParams:...` and `-hideTabPicker` correctly
// start and stop the TabPickerCoordinator.
TEST_F(BrowserModalHostTest, StartsAndStopsTabPickerCoordinator) {
  id classMock = OCMClassMock([TabPickerCoordinator class]);
  TabPickerCoordinator* mockCoordinator = classMock;
  OCMExpect([classMock alloc]).andReturn(classMock);
  OCMExpect([[classMock ignoringNonObjectArgs]
                initWithBaseViewController:base_view_controller_
                                   browser:browser_.get()])
      .andReturn(mockCoordinator);
  __block base::test::TestFuture<void> start_future;
  OCMExpect([mockCoordinator start]).andDo(^(NSInvocation* invocation) {
    start_future.SetValue();
  });
  __block base::test::TestFuture<void> stop_future;
  OCMExpect([mockCoordinator stop]).andDo(^(NSInvocation* invocation) {
    stop_future.SetValue();
  });

  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  id<TabPickerCommands> handler =
      HandlerForProtocol(dispatcher, TabPickerCommands);

  id mockPresenter = OCMProtocolMock(@protocol(TabPickerSnackbarPresenter));
  TabPickerParams* params =
      [[TabPickerParams alloc] initWithSnackbarPresenter:mockPresenter];

  [handler showTabPickerWithParams:params completion:nil];

  EXPECT_TRUE(start_future.Wait());

  [handler hideTabPicker];

  EXPECT_TRUE(stop_future.Wait());
  EXPECT_OCMOCK_VERIFY(classMock);
}

// Tests that `-showNonModalSignInPromoWithType:` starts the
// NonModalSignInPromoCoordinator and delegate dismisses it.
TEST_F(BrowserModalHostTest, StartsAndDismissesNonModalSignInPromo) {
  id classMock = OCMClassMock([NonModalSignInPromoCoordinator class]);
  NonModalSignInPromoCoordinator* mockCoordinator = classMock;
  OCMExpect([classMock alloc]).andReturn(classMock);
  OCMExpect([[classMock ignoringNonObjectArgs]
                initWithBaseViewController:base_view_controller_
                                   browser:browser_.get()
                                 promoType:NonModalSignInPromoType::kBookmark])
      .andReturn(mockCoordinator);
  OCMExpect([(NonModalSignInPromoCoordinator*)mockCoordinator
      setDelegate:[OCMArg any]]);
  OCMExpect([mockCoordinator start]);

  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  id<NonModalSignInPromoCommands> handler =
      HandlerForProtocol(dispatcher, NonModalSignInPromoCommands);

  [handler showNonModalSignInPromoWithType:NonModalSignInPromoType::kBookmark];

  EXPECT_OCMOCK_VERIFY(classMock);

  id<NonModalSignInPromoCoordinatorDelegate> delegate =
      (id<NonModalSignInPromoCoordinatorDelegate>)modal_host_;
  OCMExpect([mockCoordinator stop]);
  OCMExpect([(NonModalSignInPromoCoordinator*)mockCoordinator setDelegate:nil]);
  [delegate dismissNonModalSignInPromo:mockCoordinator];

  EXPECT_OCMOCK_VERIFY(classMock);
}

// Tests that `-showNotificationsOptInFromAccessPoint:baseViewController:`
// starts the NotificationsOptInCoordinator on the given base view controller,
// and that `-clearPresentedState` stops it.
TEST_F(BrowserModalHostTest, StartsAndClearsNotificationsOptInCoordinator) {
  UIViewController* presentingViewController = [[UIViewController alloc] init];
  id classMock = OCMClassMock([NotificationsOptInCoordinator class]);
  NotificationsOptInCoordinator* mockCoordinator = classMock;
  OCMExpect([classMock alloc]).andReturn(classMock);
  OCMExpect([[classMock ignoringNonObjectArgs]
                initWithBaseViewController:presentingViewController
                                   browser:browser_.get()])
      .andReturn(mockCoordinator);
  OCMExpect(
      [mockCoordinator setAccessPoint:NotificationOptInAccessPoint::kTips]);
  OCMExpect([mockCoordinator start]);

  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  id<NotificationsOptInCommands> handler =
      HandlerForProtocol(dispatcher, NotificationsOptInCommands);

  [handler
      showNotificationsOptInFromAccessPoint:NotificationOptInAccessPoint::kTips
                         baseViewController:presentingViewController];

  EXPECT_OCMOCK_VERIFY(classMock);

  OCMExpect([mockCoordinator stop]);
  [modal_host_ clearPresentedState];

  EXPECT_OCMOCK_VERIFY(classMock);
}

// Tests that `-hideNotificationsOptIn` stops the NotificationsOptInCoordinator.
TEST_F(BrowserModalHostTest, HidesNotificationsOptInCoordinator) {
  id classMock = OCMClassMock([NotificationsOptInCoordinator class]);
  NotificationsOptInCoordinator* mockCoordinator = classMock;
  OCMStub([classMock alloc]).andReturn(classMock);
  OCMStub([[classMock ignoringNonObjectArgs]
              initWithBaseViewController:[OCMArg any]
                                 browser:browser_.get()])
      .andReturn(mockCoordinator);

  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  id<NotificationsOptInCommands> handler =
      HandlerForProtocol(dispatcher, NotificationsOptInCommands);
  [handler showNotificationsOptInFromAccessPoint:NotificationOptInAccessPoint::
                                                     kSetUpList
                              baseViewController:base_view_controller_];

  OCMExpect([mockCoordinator stop]);
  [handler hideNotificationsOptIn];

  EXPECT_OCMOCK_VERIFY(classMock);
}

// Tests that `-showAppStoreWithParameters:` clears presented state, starts the
// StoreKitCoordinator, and delegate stops it.
TEST_F(BrowserModalHostTest, StartsAndStopsStoreKitCoordinator) {
  id classMock = OCMClassMock([StoreKitCoordinator class]);
  StoreKitCoordinator* mockCoordinator = classMock;
  NSDictionary* parameters = @{@"id" : @"12345"};
  OCMExpect([classMock alloc]).andReturn(classMock);
  OCMExpect([[classMock ignoringNonObjectArgs]
                initWithBaseViewController:base_view_controller_
                                   browser:browser_.get()])
      .andReturn(mockCoordinator);
  OCMExpect([(StoreKitCoordinator*)mockCoordinator setDelegate:[OCMArg any]]);
  OCMExpect([(StoreKitCoordinator*)mockCoordinator
      setITunesProductParameters:parameters]);
  OCMExpect([mockCoordinator start]);

  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  id mockBrowserCoordinatorCommandsHandler =
      OCMProtocolMock(@protocol(BrowserCoordinatorCommands));
  [dispatcher startDispatchingToTarget:mockBrowserCoordinatorCommandsHandler
                           forProtocol:@protocol(BrowserCoordinatorCommands)];
  OCMExpect([mockBrowserCoordinatorCommandsHandler
                clearPresentedStateWithCompletion:[OCMArg any]
                                   dismissOmnibox:YES])
      .andDo(^(NSInvocation* invocation) {
        ProceduralBlock completion;
        [invocation getArgument:&completion atIndex:2];
        if (completion) {
          completion();
        }
      });

  id<WebContentCommands> handler =
      HandlerForProtocol(dispatcher, WebContentCommands);

  [handler showAppStoreWithParameters:parameters];

  EXPECT_OCMOCK_VERIFY(mockBrowserCoordinatorCommandsHandler);
  EXPECT_OCMOCK_VERIFY(classMock);

  id<StoreKitCoordinatorDelegate> delegate =
      (id<StoreKitCoordinatorDelegate>)modal_host_;
  OCMExpect([mockCoordinator stop]);
  OCMExpect([(StoreKitCoordinator*)mockCoordinator setDelegate:nil]);
  [delegate storeKitCoordinatorWantsToStop:mockCoordinator];

  EXPECT_OCMOCK_VERIFY(classMock);
}

// Tests that `-showAppStoreWithParameters:` does not clear presented state or
// start a new `StoreKitCoordinator` if one is already started.
TEST_F(BrowserModalHostTest, DoesNotStartStoreKitCoordinatorIfAlreadyStarted) {
  id classMock = OCMClassMock([StoreKitCoordinator class]);
  StoreKitCoordinator* mockCoordinator = classMock;
  NSDictionary* parameters = @{@"id" : @"12345"};
  OCMExpect([classMock alloc]).andReturn(classMock);
  OCMExpect([[classMock ignoringNonObjectArgs]
                initWithBaseViewController:base_view_controller_
                                   browser:browser_.get()])
      .andReturn(mockCoordinator);
  OCMExpect([mockCoordinator setDelegate:[OCMArg any]]);
  OCMExpect([mockCoordinator setITunesProductParameters:parameters]);
  OCMExpect([mockCoordinator start]);

  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  id mockBrowserCoordinatorCommandsHandler =
      OCMProtocolMock(@protocol(BrowserCoordinatorCommands));
  [dispatcher startDispatchingToTarget:mockBrowserCoordinatorCommandsHandler
                           forProtocol:@protocol(BrowserCoordinatorCommands)];
  OCMExpect([mockBrowserCoordinatorCommandsHandler
                clearPresentedStateWithCompletion:[OCMArg any]
                                   dismissOmnibox:YES])
      .andDo(^(NSInvocation* invocation) {
        __unsafe_unretained ProceduralBlock completion;
        [invocation getArgument:&completion atIndex:2];
        if (completion) {
          completion();
        }
      });

  id<WebContentCommands> handler =
      HandlerForProtocol(dispatcher, WebContentCommands);

  [handler showAppStoreWithParameters:parameters];

  EXPECT_OCMOCK_VERIFY(mockBrowserCoordinatorCommandsHandler);
  EXPECT_OCMOCK_VERIFY(classMock);

  // Calling `-showAppStoreWithParameters:` again while `StoreKitCoordinator` is
  // already started should early return without clearing presented state or
  // starting another coordinator.
  OCMReject([mockBrowserCoordinatorCommandsHandler
      clearPresentedStateWithCompletion:[OCMArg any]
                         dismissOmnibox:YES]);
  OCMReject([classMock alloc]);

  [handler showAppStoreWithParameters:parameters];

  EXPECT_OCMOCK_VERIFY(mockBrowserCoordinatorCommandsHandler);
  EXPECT_OCMOCK_VERIFY(classMock);
}

// Tests that `-showDialogForPassKitPasses:` starts the PassKitCoordinator.
TEST_F(BrowserModalHostTest, StartsPassKitCoordinator) {
  id classMock = OCMClassMock([PassKitCoordinator class]);
  PassKitCoordinator* mockCoordinator = classMock;
  NSArray<PKPass*>* passes = @[];
  OCMExpect([classMock alloc]).andReturn(classMock);
  OCMExpect([[classMock ignoringNonObjectArgs]
                initWithBaseViewController:base_view_controller_
                                   browser:browser_.get()])
      .andReturn(mockCoordinator);
  OCMExpect([(PassKitCoordinator*)mockCoordinator setPasses:passes]);
  OCMExpect([mockCoordinator start]);

  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  id<WebContentCommands> handler =
      HandlerForProtocol(dispatcher, WebContentCommands);

  [handler showDialogForPassKitPasses:passes];

  EXPECT_OCMOCK_VERIFY(classMock);
}

// Tests that `-showDialogForPassKitPasses:` does not start a new coordinator
// if one is already displaying passes.
TEST_F(BrowserModalHostTest,
       DoesNotStartPassKitCoordinatorIfPassesAlreadyDisplayed) {
  id classMock = OCMClassMock([PassKitCoordinator class]);
  PassKitCoordinator* mockCoordinator = classMock;
  NSArray<PKPass*>* passes = @[];
  OCMExpect([classMock alloc]).andReturn(classMock);
  OCMExpect([[classMock ignoringNonObjectArgs]
                initWithBaseViewController:base_view_controller_
                                   browser:browser_.get()])
      .andReturn(mockCoordinator);
  OCMExpect([(PassKitCoordinator*)mockCoordinator setPasses:passes]);
  OCMExpect([mockCoordinator start]);

  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  id<WebContentCommands> handler =
      HandlerForProtocol(dispatcher, WebContentCommands);

  [handler showDialogForPassKitPasses:passes];

  EXPECT_OCMOCK_VERIFY(classMock);

  // When passes are active on the existing coordinator, attempting to show
  // passes again should early return and not start another coordinator.
  OCMStub([mockCoordinator passes]).andReturn(passes);
  [handler showDialogForPassKitPasses:passes];

  EXPECT_OCMOCK_VERIFY(classMock);
}

// Tests that `-dismissContextualPanelEntrypointIPH:` can be invoked without
// crashing.
TEST_F(BrowserModalHostTest, DismissesContextualPanelEntrypointIPH) {
  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  id<ContextualPanelEntrypointIPHCommands> handler =
      HandlerForProtocol(dispatcher, ContextualPanelEntrypointIPHCommands);
  [handler dismissContextualPanelEntrypointIPH:NO];
}

// Tests that `-showQuickDeleteAndCanPerformRadialWipeAnimation:` starts
// QuickDeleteCoordinator and `-stopQuickDelete` stops it.
TEST_F(BrowserModalHostTest, StartsAndStopsQuickDeleteCoordinator) {
  id classMock = OCMClassMock([QuickDeleteCoordinator class]);
  QuickDeleteCoordinator* mockCoordinator = classMock;
  id<QuickDeleteCommands> handler =
      StartQuickDeleteWithMockCoordinator(classMock);

  OCMExpect([mockCoordinator stop]);
  [handler stopQuickDelete];
  EXPECT_OCMOCK_VERIFY(classMock);
}

// Tests that `-stopQuickDeleteAndOpenPasswordSettingsPage` dismisses from the
// active view controller rather than a detached base view controller, and only
// stops `QuickDeleteCoordinator` and opens Password Settings after dismissal
// completes.
TEST_F(BrowserModalHostTest,
       StopQuickDeleteAndOpenPasswordSettingsPageUsesActiveViewController) {
  UIViewController* active_view_controller = [[UIViewController alloc] init];
  id mock_scene_ui_provider = OCMProtocolMock(@protocol(SceneUIProvider));
  OCMStub([mock_scene_ui_provider activeViewController])
      .andReturn(active_view_controller);
  scene_state_.controller = mock_scene_ui_provider;

  id class_mock = OCMStrictClassMock([QuickDeleteCoordinator class]);
  QuickDeleteCoordinator* mock_coordinator = class_mock;
  id mock_base_view_controller = OCMPartialMock(base_view_controller_);
  id mock_active_view_controller = OCMPartialMock(active_view_controller);
  // Detaches mocks before fixture teardown, even if an `ASSERT_*` exits early.
  absl::Cleanup cleanup = [&] {
    OCMStub([mock_coordinator stop]);
    [modal_host_ clearPresentedState];
    [class_mock stopMocking];
    [mock_base_view_controller stopMocking];
    [mock_active_view_controller stopMocking];
    scene_state_.controller = nil;
  };

  id<QuickDeleteCommands> handler =
      StartQuickDeleteWithMockCoordinator(class_mock);

  id mock_settings_handler = OCMStrictProtocolMock(@protocol(SettingsCommands));
  [browser_->GetCommandDispatcher()
      startDispatchingToTarget:mock_settings_handler
                   forProtocol:@protocol(SettingsCommands)];

  OCMReject([mock_base_view_controller
      dismissViewControllerAnimated:YES
                         completion:[OCMArg any]]);
  __block ProceduralBlock captured_completion = nil;
  OCMExpect([mock_active_view_controller
      dismissViewControllerAnimated:YES
                         completion:[OCMArg checkWithBlock:^BOOL(
                                                ProceduralBlock block) {
                           captured_completion = [block copy];
                           return block != nil;
                         }]]);

  [handler stopQuickDeleteAndOpenPasswordSettingsPage];
  EXPECT_OCMOCK_VERIFY(mock_active_view_controller);
  EXPECT_OCMOCK_VERIFY(mock_base_view_controller);
  ASSERT_TRUE(captured_completion);

  OCMExpect([mock_coordinator stop]);
  OCMExpect([mock_settings_handler
      showPasswordSettingsFromViewController:active_view_controller]);
  captured_completion();

  EXPECT_OCMOCK_VERIFY(class_mock);
  EXPECT_OCMOCK_VERIFY(mock_settings_handler);
}

// Test that `-stopQuickDeleteForAnimationWithCompletion:` does not crash when
// `BrowserCoordinatorCommands` and `SceneCommands` are no longer dispatched
// during UI shutdown, and invokes them when they are dispatched.
TEST_F(BrowserModalHostTest, StopQuickDeleteForAnimationWithCompletion) {
  id mockBaseViewController = OCMPartialMock(base_view_controller_);
  UIViewController* presentedViewController = [[UIViewController alloc] init];
  OCMStub([mockBaseViewController presentedViewController])
      .andReturn(presentedViewController);
  OCMStub([mockBaseViewController
      dismissViewControllerAnimated:YES
                         completion:[OCMArg invokeBlock]]);

  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  id<QuickDeleteCommands> handler =
      HandlerForProtocol(dispatcher, QuickDeleteCommands);

  // When `BrowserCoordinatorCommands` and `SceneCommands` are not dispatched
  // (e.g. during shutdown), the completion block should still run without
  // crashing.
  __block base::test::TestFuture<void> first_completion;
  [handler stopQuickDeleteForAnimationWithCompletion:^{
    first_completion.SetValue();
  }];
  EXPECT_TRUE(first_completion.Wait());

  // When `BrowserCoordinatorCommands` and `SceneCommands` are dispatched, both
  // handlers should be invoked.
  id mockBrowserCoordinatorCommands =
      OCMProtocolMock(@protocol(BrowserCoordinatorCommands));
  [dispatcher startDispatchingToTarget:mockBrowserCoordinatorCommands
                           forProtocol:@protocol(BrowserCoordinatorCommands)];
  OCMExpect([mockBrowserCoordinatorCommands
      clearPresentedStateWithCompletion:nil
                         dismissOmnibox:YES]);

  id mockSceneCommands = OCMProtocolMock(@protocol(SceneCommands));
  [dispatcher startDispatchingToTarget:mockSceneCommands
                           forProtocol:@protocol(SceneCommands)];
  OCMExpect([mockSceneCommands dismissModalDialogsWithCompletion:nil]);

  __block base::test::TestFuture<void> second_completion;
  [handler stopQuickDeleteForAnimationWithCompletion:^{
    second_completion.SetValue();
  }];
  EXPECT_TRUE(second_completion.Wait());

  EXPECT_OCMOCK_VERIFY(mockBrowserCoordinatorCommands);
  EXPECT_OCMOCK_VERIFY(mockSceneCommands);
}

// Tests that `-showPictureInPictureWithConfig:` starts
// `PictureInPictureCoordinator` synchronously when no transition is active.
TEST_F(BrowserModalHostTest,
       ShowPictureInPictureStartsImmediatelyWithoutActiveTransition) {
  PictureInPictureConfiguration* config =
      [[PictureInPictureConfiguration alloc] init];
  id class_mock = OCMStrictClassMock([PictureInPictureCoordinator class]);
  PictureInPictureCoordinator* mock_coordinator = class_mock;
  // Detaches strict mocks before fixture teardown, even if an `ASSERT_*` exits
  // the test early.
  absl::Cleanup cleanup = [&] {
    OCMStub([mock_coordinator stop]);
    [modal_host_ clearPresentedState];
    [class_mock stopMocking];
  };

  OCMExpect([class_mock alloc]).andReturn(class_mock);
  OCMExpect([class_mock initWithConfiguration:config
                           baseViewController:base_view_controller_
                                      browser:browser_.get()])
      .andReturn(mock_coordinator);
  OCMExpect([mock_coordinator start]);

  id<PictureInPictureCommands> handler = HandlerForProtocol(
      browser_->GetCommandDispatcher(), PictureInPictureCommands);
  [handler showPictureInPictureWithConfig:config];
  EXPECT_OCMOCK_VERIFY(class_mock);

  OCMExpect([mock_coordinator stop]);
  [handler dismissPictureInPicture];
  EXPECT_OCMOCK_VERIFY(class_mock);
}

// Tests that `-showPictureInPictureWithConfig:` waits for an active dismissal
// or presentation transition on the base view controller to finish before
// starting `PictureInPictureCoordinator`.
TEST_F(BrowserModalHostTest,
       ShowPictureInPictureWaitsForActiveTransitionToComplete) {
  FakeTransitioningViewController* transitioning_view_controller =
      InstallTransitioningBaseViewController();
  PictureInPictureConfiguration* config =
      [[PictureInPictureConfiguration alloc] init];
  id class_mock = OCMStrictClassMock([PictureInPictureCoordinator class]);
  PictureInPictureCoordinator* mock_coordinator = class_mock;
  // Detaches strict mocks before fixture teardown, even if an `ASSERT_*` exits
  // the test early.
  absl::Cleanup cleanup = [&] {
    OCMStub([mock_coordinator stop]);
    [modal_host_ clearPresentedState];
    [class_mock stopMocking];
  };

  OCMExpect([class_mock alloc]).andReturn(class_mock);
  OCMExpect([class_mock initWithConfiguration:config
                           baseViewController:transitioning_view_controller
                                      browser:browser_.get()])
      .andReturn(mock_coordinator);

  id<PictureInPictureCommands> handler = HandlerForProtocol(
      browser_->GetCommandDispatcher(), PictureInPictureCommands);
  [handler showPictureInPictureWithConfig:config];
  FlushUITaskRunner();

  EXPECT_OCMOCK_VERIFY(class_mock);
  ASSERT_EQ(1u, transitioning_view_controller.registeredCompletionCount);

  // Completing the transition starts `PictureInPictureCoordinator`.
  __block base::test::TestFuture<void> start_future;
  OCMExpect([mock_coordinator start]).andDo(^(NSInvocation* invocation) {
    start_future.SetValue();
  });
  [transitioning_view_controller completeFakeTransition];

  EXPECT_TRUE(start_future.Wait());
  EXPECT_OCMOCK_VERIFY(class_mock);

  OCMExpect([mock_coordinator stop]);
  [handler dismissPictureInPicture];
  EXPECT_OCMOCK_VERIFY(class_mock);
}

// Tests that `-dismissPictureInPicture` while waiting for an active transition
// cancels the deferred `PictureInPictureCoordinator` `-start`.
TEST_F(BrowserModalHostTest,
       DismissPictureInPictureDuringActiveTransitionCancelsDeferredStart) {
  FakeTransitioningViewController* transitioning_view_controller =
      InstallTransitioningBaseViewController();
  PictureInPictureConfiguration* config =
      [[PictureInPictureConfiguration alloc] init];
  id class_mock = OCMStrictClassMock([PictureInPictureCoordinator class]);
  PictureInPictureCoordinator* mock_coordinator = class_mock;
  // Detaches strict mocks before fixture teardown, even if an `ASSERT_*` exits
  // the test early.
  absl::Cleanup cleanup = [&] {
    OCMStub([mock_coordinator stop]);
    [modal_host_ clearPresentedState];
    [class_mock stopMocking];
  };

  OCMExpect([class_mock alloc]).andReturn(class_mock);
  OCMExpect([class_mock initWithConfiguration:config
                           baseViewController:transitioning_view_controller
                                      browser:browser_.get()])
      .andReturn(mock_coordinator);

  id<PictureInPictureCommands> handler = HandlerForProtocol(
      browser_->GetCommandDispatcher(), PictureInPictureCommands);
  [handler showPictureInPictureWithConfig:config];
  ASSERT_EQ(1u, transitioning_view_controller.registeredCompletionCount);

  OCMExpect([mock_coordinator stop]);
  [handler dismissPictureInPicture];

  [transitioning_view_controller completeFakeTransition];
  FlushUITaskRunner();

  EXPECT_OCMOCK_VERIFY(class_mock);
}

// Tests that calling `-showPictureInPictureWithConfig:` a second time during an
// active transition stops the superseded coordinator and starts only the latest
// coordinator when the transition completes.
TEST_F(BrowserModalHostTest,
       ShowPictureInPictureDuringActiveTransitionSupersedesPendingCoordinator) {
  FakeTransitioningViewController* transitioning_view_controller =
      InstallTransitioningBaseViewController();
  PictureInPictureConfiguration* first_config =
      [[PictureInPictureConfiguration alloc] init];
  PictureInPictureConfiguration* second_config =
      [[PictureInPictureConfiguration alloc] init];
  id first_mock = OCMStrictClassMock([PictureInPictureCoordinator class]);
  id class_mock = OCMStrictClassMock([PictureInPictureCoordinator class]);
  PictureInPictureCoordinator* first_coordinator = first_mock;
  PictureInPictureCoordinator* second_coordinator = class_mock;
  // Detaches strict mocks before fixture teardown, even if an `ASSERT_*` exits
  // the test early.
  absl::Cleanup cleanup = [&] {
    OCMStub([first_coordinator stop]);
    OCMStub([second_coordinator stop]);
    [modal_host_ clearPresentedState];
    [first_mock stopMocking];
    [class_mock stopMocking];
  };

  OCMExpect([class_mock alloc]).andReturn(first_mock);
  OCMExpect([first_mock initWithConfiguration:first_config
                           baseViewController:transitioning_view_controller
                                      browser:browser_.get()])
      .andReturn(first_coordinator);

  id<PictureInPictureCommands> handler = HandlerForProtocol(
      browser_->GetCommandDispatcher(), PictureInPictureCommands);
  [handler showPictureInPictureWithConfig:first_config];
  ASSERT_EQ(1u, transitioning_view_controller.registeredCompletionCount);

  // Second request stops `first_coordinator` and replaces it with
  // `second_coordinator`.
  OCMExpect([first_coordinator stop]);
  OCMExpect([class_mock alloc]).andReturn(class_mock);
  OCMExpect([class_mock initWithConfiguration:second_config
                           baseViewController:transitioning_view_controller
                                      browser:browser_.get()])
      .andReturn(second_coordinator);
  [handler showPictureInPictureWithConfig:second_config];
  ASSERT_EQ(2u, transitioning_view_controller.registeredCompletionCount);
  EXPECT_OCMOCK_VERIFY(first_mock);
  EXPECT_OCMOCK_VERIFY(class_mock);

  // Completing the transition starts only `second_coordinator`.
  __block base::test::TestFuture<void> start_future;
  OCMExpect([second_coordinator start]).andDo(^(NSInvocation* invocation) {
    start_future.SetValue();
  });
  [transitioning_view_controller completeFakeTransition];
  EXPECT_TRUE(start_future.Wait());
  FlushUITaskRunner();

  EXPECT_OCMOCK_VERIFY(first_mock);
  EXPECT_OCMOCK_VERIFY(class_mock);

  OCMExpect([second_coordinator stop]);
  [handler dismissPictureInPicture];
  EXPECT_OCMOCK_VERIFY(class_mock);
}

// Tests that `PolicyChangeCommands` starts `EnterprisePromptCoordinator`
// immediately when no transition is active and stops it on
// `-hideEnterprisePrompt`.
TEST_F(BrowserModalHostTest, StartsAndStopsEnterprisePromptCoordinator) {
  id class_mock = OCMStrictClassMock([EnterprisePromptCoordinator class]);
  [class_mock setExpectationOrderMatters:YES];
  EnterprisePromptCoordinator* mock_coordinator = class_mock;
  absl::Cleanup cleanup = [&] {
    OCMStub([mock_coordinator stop]);
    [modal_host_ clearPresentedState];
    [class_mock stopMocking];
  };

  OCMExpect([class_mock alloc]).andReturn(class_mock);
  OCMExpect([mock_coordinator
                initWithBaseViewController:base_view_controller_
                                   browser:browser_.get()
                                promptType:EnterprisePromptTypeForceSignOut])
      .andReturn(mock_coordinator);
  OCMExpect([mock_coordinator start]);

  id<PolicyChangeCommands> handler = HandlerForProtocol(
      browser_->GetCommandDispatcher(), PolicyChangeCommands);
  [handler showForceSignedOutPrompt];
  EXPECT_OCMOCK_VERIFY(class_mock);

  OCMExpect([mock_coordinator stop]);
  [handler hideEnterprisePrompt];
  EXPECT_OCMOCK_VERIFY(class_mock);
}

// Tests that showing an enterprise prompt when an `EnterprisePromptCoordinator`
// is already active stops the existing coordinator before creating and starting
// a new one (both for the same prompt type and for a different prompt type).
TEST_F(BrowserModalHostTest,
       StopsExistingEnterprisePromptCoordinatorBeforeCreatingNewOne) {
  id first_mock = OCMStrictClassMock([EnterprisePromptCoordinator class]);
  id second_mock = OCMStrictClassMock([EnterprisePromptCoordinator class]);
  id class_mock = OCMStrictClassMock([EnterprisePromptCoordinator class]);
  EnterprisePromptCoordinator* first_coordinator = first_mock;
  EnterprisePromptCoordinator* second_coordinator = second_mock;
  EnterprisePromptCoordinator* third_coordinator = class_mock;
  absl::Cleanup cleanup = [&] {
    OCMStub([first_coordinator stop]);
    OCMStub([second_coordinator stop]);
    OCMStub([third_coordinator stop]);
    [modal_host_ clearPresentedState];
    [first_mock stopMocking];
    [second_mock stopMocking];
    [class_mock stopMocking];
  };

  OCMExpect([class_mock alloc]).andReturn(first_mock);
  OCMExpect([first_mock
                initWithBaseViewController:base_view_controller_
                                   browser:browser_.get()
                                promptType:EnterprisePromptTypeSyncDisabled])
      .andReturn(first_coordinator);
  OCMExpect([first_coordinator start]);

  id<PolicyChangeCommands> handler = HandlerForProtocol(
      browser_->GetCommandDispatcher(), PolicyChangeCommands);
  [handler showSyncDisabledPrompt];
  EXPECT_OCMOCK_VERIFY(first_mock);
  EXPECT_OCMOCK_VERIFY(class_mock);

  // Calling the same prompt command stops `first_coordinator` and starts
  // `second_coordinator`.
  OCMExpect([first_coordinator stop]);
  OCMExpect([class_mock alloc]).andReturn(second_mock);
  OCMExpect([second_mock
                initWithBaseViewController:base_view_controller_
                                   browser:browser_.get()
                                promptType:EnterprisePromptTypeSyncDisabled])
      .andReturn(second_coordinator);
  OCMExpect([second_coordinator start]);

  [handler showSyncDisabledPrompt];
  EXPECT_OCMOCK_VERIFY(first_mock);
  EXPECT_OCMOCK_VERIFY(second_mock);
  EXPECT_OCMOCK_VERIFY(class_mock);

  // Calling a different prompt command stops `second_coordinator` and starts
  // `third_coordinator` with the new prompt type.
  OCMExpect([second_coordinator stop]);
  OCMExpect([class_mock alloc]).andReturn(class_mock);
  OCMExpect(
      [third_coordinator
          initWithBaseViewController:base_view_controller_
                             browser:browser_.get()
                          promptType:
                              EnterprisePromptTypeRestrictAccountSignedOut])
      .andReturn(third_coordinator);
  OCMExpect([third_coordinator start]);

  [handler showRestrictAccountSignedOutPrompt];
  EXPECT_OCMOCK_VERIFY(second_mock);
  EXPECT_OCMOCK_VERIFY(class_mock);

  OCMExpect([third_coordinator stop]);
  [modal_host_ clearPresentedState];
  EXPECT_OCMOCK_VERIFY(class_mock);
}

// Tests that `PolicyChangeCommands` waits for an active UIKit transition to
// complete before starting `EnterprisePromptCoordinator`, and supersedes any
// pending coordinator if another prompt is requested mid-transition.
TEST_F(BrowserModalHostTest,
       EnterprisePromptWaitsForActiveTransitionAndSupersedesPending) {
  FakeTransitioningViewController* transitioning_view_controller =
      InstallTransitioningBaseViewController();
  id first_mock = OCMStrictClassMock([EnterprisePromptCoordinator class]);
  id class_mock = OCMStrictClassMock([EnterprisePromptCoordinator class]);
  EnterprisePromptCoordinator* first_coordinator = first_mock;
  EnterprisePromptCoordinator* second_coordinator = class_mock;
  absl::Cleanup cleanup = [&] {
    OCMStub([first_coordinator stop]);
    OCMStub([second_coordinator stop]);
    [modal_host_ clearPresentedState];
    [first_mock stopMocking];
    [class_mock stopMocking];
  };

  OCMExpect([class_mock alloc]).andReturn(first_mock);
  OCMExpect([first_mock
                initWithBaseViewController:transitioning_view_controller
                                   browser:browser_.get()
                                promptType:EnterprisePromptTypeSyncDisabled])
      .andReturn(first_coordinator);

  id<PolicyChangeCommands> handler = HandlerForProtocol(
      browser_->GetCommandDispatcher(), PolicyChangeCommands);
  [handler showSyncDisabledPrompt];
  ASSERT_EQ(1u, transitioning_view_controller.registeredCompletionCount);
  EXPECT_OCMOCK_VERIFY(first_mock);
  EXPECT_OCMOCK_VERIFY(class_mock);

  // Requesting another prompt while the transition is still active stops
  // `first_coordinator` and replaces it with `second_coordinator`.
  OCMExpect([first_coordinator stop]);
  OCMExpect([class_mock alloc]).andReturn(class_mock);
  OCMExpect([second_coordinator
                initWithBaseViewController:transitioning_view_controller
                                   browser:browser_.get()
                                promptType:EnterprisePromptTypeForceSignOut])
      .andReturn(second_coordinator);

  [handler showForceSignedOutPrompt];
  ASSERT_EQ(2u, transitioning_view_controller.registeredCompletionCount);
  EXPECT_OCMOCK_VERIFY(first_mock);
  EXPECT_OCMOCK_VERIFY(class_mock);

  __block base::test::TestFuture<void> start_future;
  OCMExpect([second_coordinator start]).andDo(^(NSInvocation* invocation) {
    start_future.SetValue();
  });
  [transitioning_view_controller completeFakeTransition];
  EXPECT_TRUE(start_future.Wait());
  FlushUITaskRunner();

  EXPECT_OCMOCK_VERIFY(first_mock);
  EXPECT_OCMOCK_VERIFY(class_mock);

  OCMExpect([second_coordinator stop]);
  [handler hideEnterprisePrompt];
  EXPECT_OCMOCK_VERIFY(class_mock);
}

// Tests that `-hideEnterprisePrompt` during an active transition cancels the
// deferred `EnterprisePromptCoordinator` `-start`.
TEST_F(BrowserModalHostTest,
       HideEnterprisePromptDuringActiveTransitionCancelsDeferredStart) {
  FakeTransitioningViewController* transitioning_view_controller =
      InstallTransitioningBaseViewController();
  id class_mock = OCMStrictClassMock([EnterprisePromptCoordinator class]);
  EnterprisePromptCoordinator* mock_coordinator = class_mock;
  absl::Cleanup cleanup = [&] {
    OCMStub([mock_coordinator stop]);
    [modal_host_ clearPresentedState];
    [class_mock stopMocking];
  };

  OCMExpect([class_mock alloc]).andReturn(class_mock);
  OCMExpect([mock_coordinator
                initWithBaseViewController:transitioning_view_controller
                                   browser:browser_.get()
                                promptType:EnterprisePromptTypeForceSignOut])
      .andReturn(mock_coordinator);

  id<PolicyChangeCommands> handler = HandlerForProtocol(
      browser_->GetCommandDispatcher(), PolicyChangeCommands);
  [handler showForceSignedOutPrompt];
  ASSERT_EQ(1u, transitioning_view_controller.registeredCompletionCount);

  OCMExpect([mock_coordinator stop]);
  [handler hideEnterprisePrompt];

  [transitioning_view_controller completeFakeTransition];
  FlushUITaskRunner();

  EXPECT_OCMOCK_VERIFY(class_mock);
}

// Tests that `-dismissCurrentPromo` stops PromosManagerCoordinator.
TEST_F(BrowserModalHostTest, DismissesCurrentPromo) {
  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  id mockSceneCommands = OCMProtocolMock(@protocol(SceneCommands));
  [dispatcher startDispatchingToTarget:mockSceneCommands
                           forProtocol:@protocol(SceneCommands)];
  id mockCredentialProviderPromoCommands =
      OCMProtocolMock(@protocol(CredentialProviderPromoCommands));
  [dispatcher
      startDispatchingToTarget:mockCredentialProviderPromoCommands
                   forProtocol:@protocol(CredentialProviderPromoCommands)];

  id classMock = OCMClassMock([PromosManagerCoordinator class]);
  PromosManagerCoordinator* mockCoordinator = classMock;
  OCMExpect([classMock alloc]).andReturn(classMock);
  OCMExpect([[classMock ignoringNonObjectArgs]
                initWithBaseViewController:base_view_controller_
                                   browser:browser_.get()
                              sceneHandler:[OCMArg any]])
      .andReturn(mockCoordinator);
  OCMExpect([mockCoordinator start]);

  id<PromosManagerCommands> handler =
      HandlerForProtocol(dispatcher, PromosManagerCommands);
  [handler showPromo];
  EXPECT_OCMOCK_VERIFY(classMock);

  OCMExpect([mockCoordinator stop]);
  [handler dismissCurrentPromo];
  EXPECT_OCMOCK_VERIFY(classMock);
}

// Tests that `-hidePromo` stops DefaultBrowserGenericPromoCoordinator.
TEST_F(BrowserModalHostTest, HidesDefaultBrowserPromo) {
  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  id<PromosManagerCommands> promosHandler =
      HandlerForProtocol(dispatcher, PromosManagerCommands);
  id<DefaultBrowserGenericPromoCommands> defaultBrowserHandler =
      HandlerForProtocol(dispatcher, DefaultBrowserGenericPromoCommands);

  id classMock = OCMClassMock([DefaultBrowserGenericPromoCoordinator class]);
  DefaultBrowserGenericPromoCoordinator* mockCoordinator = classMock;
  OCMExpect([classMock alloc]).andReturn(classMock);
  OCMExpect([[classMock ignoringNonObjectArgs]
                initWithBaseViewController:base_view_controller_
                                   browser:browser_.get()])
      .andReturn(mockCoordinator);
  OCMExpect([mockCoordinator
      setHandler:static_cast<id<DefaultBrowserGenericPromoCommands>>(
                     modal_host_)]);
  OCMExpect([mockCoordinator start]);

  [promosHandler showDefaultBrowserPromo];
  EXPECT_OCMOCK_VERIFY(classMock);

  OCMExpect([mockCoordinator stop]);
  [defaultBrowserHandler hidePromo];
  EXPECT_OCMOCK_VERIFY(classMock);
  [classMock stopMocking];
}

// Tests that `ActorOverlayCommands` starts `ActorOverlayCoordinator` with the
// initial `scrimVisible` value, updates `scrimVisible` in place without
// restarting the coordinator on subsequent show calls, and stops it on hide.
TEST_F(BrowserModalHostTest, StartsUpdatesAndStopsActorOverlayCoordinator) {
  id class_mock = OCMStrictClassMock([ActorOverlayCoordinator class]);
  [class_mock setExpectationOrderMatters:YES];
  ActorOverlayCoordinator* mock_coordinator = class_mock;
  OCMExpect([class_mock alloc]).andReturn(class_mock);
  OCMExpect([mock_coordinator initWithBaseViewController:base_view_controller_
                                                 browser:browser_.get()])
      .andReturn(mock_coordinator);
  OCMExpect([mock_coordinator setScrimVisible:NO]);
  OCMExpect([mock_coordinator start]);

  id<ActorOverlayCommands> handler = HandlerForProtocol(
      browser_->GetCommandDispatcher(), ActorOverlayCommands);
  [handler showActorOverlayWithoutScrim];
  EXPECT_OCMOCK_VERIFY(class_mock);

  // Calling `-showActorOverlayWithScrim` while already started updates
  // `scrimVisible` in place without re-allocating or re-starting.
  OCMExpect([mock_coordinator setScrimVisible:YES]);
  [handler showActorOverlayWithScrim];
  EXPECT_OCMOCK_VERIFY(class_mock);

  OCMExpect([mock_coordinator stop]);
  [handler hideActorOverlay];
  EXPECT_OCMOCK_VERIFY(class_mock);
}

// Tests that `-showDeferredFirstRunPromo` starts `DeferredFirstRunCoordinator`
// and ignores duplicate calls while active, and that
// `-hideDeferredFirstRunPromo` stops it.
TEST_F(BrowserModalHostTest, StartsAndDismissesDeferredFirstRunCoordinator) {
  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  id<PromosManagerCommands> promos_handler =
      HandlerForProtocol(dispatcher, PromosManagerCommands);

  id class_mock = OCMClassMock([DeferredFirstRunCoordinator class]);
  DeferredFirstRunCoordinator* mock_coordinator = class_mock;
  OCMExpect([class_mock alloc]).andReturn(class_mock);
  OCMExpect([[class_mock ignoringNonObjectArgs]
                initWithBaseViewController:base_view_controller_
                                   browser:browser_.get()])
      .andReturn(mock_coordinator);
  OCMExpect([mock_coordinator start]);

  [promos_handler showDeferredFirstRunPromo];
  EXPECT_OCMOCK_VERIFY(class_mock);

  // Calling `-showDeferredFirstRunPromo` while already active should be a
  // no-op.
  OCMReject([class_mock alloc]);
  [promos_handler showDeferredFirstRunPromo];
  EXPECT_OCMOCK_VERIFY(class_mock);

  OCMExpect([mock_coordinator stop]);
  [promos_handler hideDeferredFirstRunPromo];
  EXPECT_OCMOCK_VERIFY(class_mock);
  [class_mock stopMocking];
}

// Tests that the completion block of `-showFullscreenSigninPromo` reports the
// dismissal to the Promos Manager when `FullscreenSignin` is the current promo.
TEST_F(BrowserModalHostTest,
       FullscreenSigninPromoCompletionReportsDismissalToPromosManager) {
  SigninCoordinatorCompletionCallback completion_block =
      TriggerFullscreenSigninPromoWithCurrentPromo(
          promos_manager::Promo::FullscreenSignin);
  ASSERT_TRUE(completion_block);

  completion_block(nil,
                   base::unexpected(SigninCoordinatorResultCanceledByUser));

  EXPECT_FALSE(PromosManagerFactory::GetForProfile(profile_.get())
                   ->CurrentPromo()
                   .has_value());
}

// Tests that the completion block of `-showFullscreenSigninPromo` leaves
// another active promo intact if `FullscreenSignin` was already replaced.
TEST_F(BrowserModalHostTest,
       FullscreenSigninPromoCompletionKeepsAnotherCurrentPromo) {
  SigninCoordinatorCompletionCallback completion_block =
      TriggerFullscreenSigninPromoWithCurrentPromo(
          promos_manager::Promo::WhatsNew);
  ASSERT_TRUE(completion_block);

  completion_block(nil,
                   base::unexpected(SigninCoordinatorResultCanceledByUser));

  EXPECT_EQ(
      promos_manager::Promo::WhatsNew,
      PromosManagerFactory::GetForProfile(profile_.get())->CurrentPromo());
}

// Tests that the completion block of `-showFullscreenSigninPromo` safely does
// nothing if it runs after the modal host has stopped hosting commands.
TEST_F(BrowserModalHostTest,
       FullscreenSigninPromoCompletionDoesNothingAfterHostStops) {
  SigninCoordinatorCompletionCallback completion_block =
      TriggerFullscreenSigninPromoWithCurrentPromo(
          promos_manager::Promo::FullscreenSignin);
  ASSERT_TRUE(completion_block);

  // Keep the host alive while stopping it so the completion block exercises
  // the null `_browser` guard rather than messaging a nil `weakSelf`.
  __attribute__((objc_precise_lifetime)) BrowserModalHost* stopped_host =
      modal_host_;
  [stopped_host stopHostingCommandProtocols];
  modal_host_ = nil;

  completion_block(nil,
                   base::unexpected(SigninCoordinatorResultCanceledByUser));

  EXPECT_EQ(
      promos_manager::Promo::FullscreenSignin,
      PromosManagerFactory::GetForProfile(profile_.get())->CurrentPromo());
}

// Tests that `-showAccountSwitchingPromo` reports dismissal immediately when no
// target identity is available and `AccountSwitching` is the current promo.
TEST_F(BrowserModalHostTest,
       AccountSwitchingPromoWithoutTargetIdentityReportsDismissal) {
  PromosManager* promos_manager =
      PromosManagerFactory::GetForProfile(profile_.get());
  promos_manager->ForcedPromoWillBeDisplayed(
      promos_manager::Promo::AccountSwitching);

  id<PromosManagerCommands> promos_handler = HandlerForProtocol(
      browser_->GetCommandDispatcher(), PromosManagerCommands);
  [promos_handler showAccountSwitchingPromo];

  EXPECT_FALSE(promos_manager->CurrentPromo().has_value());
}

// Tests that `-showAccountSwitchingPromo` without a target identity leaves
// another active promo intact.
TEST_F(BrowserModalHostTest,
       AccountSwitchingPromoWithoutTargetIdentityKeepsAnotherCurrentPromo) {
  PromosManager* promos_manager =
      PromosManagerFactory::GetForProfile(profile_.get());
  promos_manager->ForcedPromoWillBeDisplayed(promos_manager::Promo::WhatsNew);

  id<PromosManagerCommands> promos_handler = HandlerForProtocol(
      browser_->GetCommandDispatcher(), PromosManagerCommands);
  [promos_handler showAccountSwitchingPromo];

  EXPECT_EQ(promos_manager::Promo::WhatsNew, promos_manager->CurrentPromo());
}

// Tests that `-showWhatsNewPromo` starts `WhatsNewCoordinator` displayed as a
// promo, and that `-dismissWhatsNew` stops it.
TEST_F(BrowserModalHostTest,
       StartsAndStopsWhatsNewCoordinatorDisplayedAsPromo) {
  VerifyWhatsNewCoordinatorLifecycle(/*displayed_as_promo=*/true);
}

// Tests that `-showWhatsNew` starts `WhatsNewCoordinator` without displaying
// it as a promo, and that `-dismissWhatsNew` stops it.
TEST_F(BrowserModalHostTest,
       StartsAndStopsWhatsNewCoordinatorNotDisplayedAsPromo) {
  VerifyWhatsNewCoordinatorLifecycle(/*displayed_as_promo=*/false);
}

// Tests that `CredentialBottomSheetCommands` stops the active
// `CredentialSuggestionBottomSheetCoordinator` only once even when `-stop`
// re-entrantly dispatches `-dismissCredentialBottomSheet`.
TEST_F(BrowserModalHostTest,
       DismissesCredentialSuggestionBottomSheetReentrantly) {
  OmniboxFocusBrowserAgent::CreateForBrowser(browser_.get());

  id class_mock =
      OCMStrictClassMock([CredentialSuggestionBottomSheetCoordinator class]);
  [class_mock setExpectationOrderMatters:YES];
  CredentialSuggestionBottomSheetCoordinator* mock_coordinator = class_mock;
  absl::Cleanup cleanup = [&] {
    OCMStub([mock_coordinator stop]);
    [modal_host_ clearPresentedState];
    [class_mock stopMocking];
  };

  autofill::FormActivityParams params;
  OCMExpect([class_mock alloc]).andReturn(class_mock);
  OCMExpect([[class_mock ignoringNonObjectArgs]
                initWithBaseViewController:base_view_controller_
                                   browser:browser_.get()
                                    params:params])
      .andReturn(mock_coordinator);
  OCMExpect([mock_coordinator start]);

  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  id<AutofillCommands> autofill_handler =
      HandlerForProtocol(dispatcher, AutofillCommands);
  [autofill_handler showCredentialBottomSheet:params];
  EXPECT_OCMOCK_VERIFY(class_mock);

  id<CredentialBottomSheetCommands> credential_bottom_sheet_handler =
      HandlerForProtocol(dispatcher, CredentialBottomSheetCommands);
  __block int stop_call_count = 0;
  OCMExpect([mock_coordinator stop]).andDo(^(NSInvocation* invocation) {
    ++stop_call_count;
    [credential_bottom_sheet_handler dismissCredentialBottomSheet];
  });
  [credential_bottom_sheet_handler dismissCredentialBottomSheet];
  EXPECT_EQ(stop_call_count, 1);
  EXPECT_OCMOCK_VERIFY(class_mock);

  // Subsequent dismissal when no coordinator is active is a no-op.
  [credential_bottom_sheet_handler dismissCredentialBottomSheet];
  EXPECT_OCMOCK_VERIFY(class_mock);
}

namespace {

// Creates a password `FormSuggestion` for `username`.
FormSuggestion* CreatePasswordSuggestion(NSString* username) {
  return [FormSuggestion
      suggestionWithValue:username
       displayDescription:@"example.com"
                     icon:nil
                     type:autofill::SuggestionType::kPasswordEntry
                  payload:autofill::Suggestion::Payload()
           requiresReauth:NO];
}

}  // namespace

// Tests that `ActuationFormSuggestionsCommands` presents and dismisses
// `CredentialSuggestionBottomSheetCoordinator` with the given suggestions,
// active index, and completion block.
TEST_F(BrowserModalHostTest,
       PresentsAndDismissesActuatedCredentialSuggestions) {
  id class_mock =
      OCMStrictClassMock([CredentialSuggestionBottomSheetCoordinator class]);
  [class_mock setExpectationOrderMatters:YES];
  CredentialSuggestionBottomSheetCoordinator* mock_coordinator = class_mock;
  absl::Cleanup cleanup = [&] {
    OCMStub([mock_coordinator stop]);
    [modal_host_ clearPresentedState];
    [class_mock stopMocking];
  };

  NSArray<FormSuggestion*>* suggestions = @[
    CreatePasswordSuggestion(@"user1@example.com"),
    CreatePasswordSuggestion(@"user2@example.com"),
  ];
  __block bool completion_called = false;
  ActuationSuggestionSelectionCompletion completion =
      ^(std::optional<NSInteger> selected_index) {
        completion_called = true;
      };

  OCMExpect([class_mock alloc]).andReturn(class_mock);
  OCMExpect([mock_coordinator initWithBaseViewController:base_view_controller_
                                                 browser:browser_.get()
                                             suggestions:suggestions
                                             activeIndex:1
                                              completion:completion])
      .andReturn(mock_coordinator);
  OCMExpect([mock_coordinator start]);

  id<ActuationFormSuggestionsCommands> handler = HandlerForProtocol(
      browser_->GetCommandDispatcher(), ActuationFormSuggestionsCommands);
  [handler presentCredentialBottomSheetWithSuggestions:suggestions
                                           activeIndex:1
                                            completion:completion];
  EXPECT_FALSE(completion_called);
  EXPECT_OCMOCK_VERIFY(class_mock);

  OCMExpect([mock_coordinator stop]);
  [handler dismissActuationFormSuggestions];
  EXPECT_OCMOCK_VERIFY(class_mock);

  // Subsequent dismissal when no coordinator is active is a no-op.
  [handler dismissActuationFormSuggestions];
  EXPECT_OCMOCK_VERIFY(class_mock);
}

// Tests that presenting actuated credential suggestions while a
// `CredentialSuggestionBottomSheetCoordinator` is already active stops the
// existing coordinator before starting the replacement.
TEST_F(BrowserModalHostTest,
       PresentingActuatedCredentialSuggestionsReplacesExistingCoordinator) {
  id first_mock =
      OCMStrictClassMock([CredentialSuggestionBottomSheetCoordinator class]);
  [first_mock setExpectationOrderMatters:YES];
  CredentialSuggestionBottomSheetCoordinator* first_coordinator = first_mock;
  id second_mock = nil;
  CredentialSuggestionBottomSheetCoordinator* second_coordinator = nil;
  absl::Cleanup cleanup = [&] {
    OCMStub([first_coordinator stop]);
    if (second_coordinator) {
      OCMStub([second_coordinator stop]);
    }
    [modal_host_ clearPresentedState];
    [first_mock stopMocking];
    [second_mock stopMocking];
  };

  NSArray<FormSuggestion*>* first_suggestions = @[
    CreatePasswordSuggestion(@"user1@example.com"),
    CreatePasswordSuggestion(@"user2@example.com"),
  ];
  __block bool first_completion_called = false;
  ActuationSuggestionSelectionCompletion first_completion =
      ^(std::optional<NSInteger> selected_index) {
        first_completion_called = true;
      };

  OCMExpect([first_mock alloc]).andReturn(first_mock);
  OCMExpect([first_coordinator initWithBaseViewController:base_view_controller_
                                                  browser:browser_.get()
                                              suggestions:first_suggestions
                                              activeIndex:1
                                               completion:first_completion])
      .andReturn(first_coordinator);
  OCMExpect([first_coordinator start]);

  id<ActuationFormSuggestionsCommands> handler = HandlerForProtocol(
      browser_->GetCommandDispatcher(), ActuationFormSuggestionsCommands);
  [handler presentCredentialBottomSheetWithSuggestions:first_suggestions
                                           activeIndex:1
                                            completion:first_completion];
  EXPECT_FALSE(first_completion_called);
  EXPECT_OCMOCK_VERIFY(first_mock);

  // Creating `second_mock` transfers `+alloc` mocking from `first_mock` to
  // `second_mock` while `first_mock` continues verifying instance methods.
  second_mock =
      OCMStrictClassMock([CredentialSuggestionBottomSheetCoordinator class]);
  [second_mock setExpectationOrderMatters:YES];
  second_coordinator = second_mock;

  NSArray<FormSuggestion*>* second_suggestions = @[
    CreatePasswordSuggestion(@"other@example.com"),
  ];
  __block bool second_completion_called = false;
  ActuationSuggestionSelectionCompletion second_completion =
      ^(std::optional<NSInteger> selected_index) {
        second_completion_called = true;
      };
  OCMExpect([first_coordinator stop]);
  OCMExpect([second_mock alloc]).andReturn(second_mock);
  OCMExpect([second_coordinator initWithBaseViewController:base_view_controller_
                                                   browser:browser_.get()
                                               suggestions:second_suggestions
                                               activeIndex:0
                                                completion:second_completion])
      .andReturn(second_coordinator);
  OCMExpect([second_coordinator start]);
  [handler presentCredentialBottomSheetWithSuggestions:second_suggestions
                                           activeIndex:0
                                            completion:second_completion];
  EXPECT_FALSE(second_completion_called);
  EXPECT_OCMOCK_VERIFY(first_mock);
  EXPECT_OCMOCK_VERIFY(second_mock);

  OCMExpect([second_coordinator stop]);
  [handler dismissActuationFormSuggestions];
  EXPECT_OCMOCK_VERIFY(second_mock);
}

namespace {

// Returns a profile builder with a `MockSyncService`.
TestProfileIOS::Builder ProfileBuilderWithMockSyncService() {
  TestProfileIOS::Builder builder;
  builder.AddTestingFactory(
      SyncServiceFactory::GetInstance(),
      base::BindOnce(&std::make_unique<syncer::MockSyncService>));
  return builder;
}

}  // namespace

// Test fixture for the `SyncPresenterCommands` handled by BrowserModalHost.
class BrowserModalHostSyncPresenterTest : public BrowserModalHostTest {
 protected:
  BrowserModalHostSyncPresenterTest()
      : BrowserModalHostTest(ProfileBuilderWithMockSyncService()) {
    mock_scene_handler_ = OCMProtocolMock(@protocol(SceneCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_scene_handler_
                     forProtocol:@protocol(SceneCommands)];
  }

  // Returns the `SyncPresenterCommands` handler.
  id<SyncPresenterCommands> GetHandler() {
    return HandlerForProtocol(browser_->GetCommandDispatcher(),
                              SyncPresenterCommands);
  }

  id mock_scene_handler_;
};

// Tests that the completion callback for
// showTrustedVaultReauthForFetchKeysWithTrigger is called correctly.
TEST_F(BrowserModalHostSyncPresenterTest, TestTrustedVaultReauthCompletion) {
  trusted_vault::TrustedVaultUserActionTriggerForUMA trigger =
      trusted_vault::TrustedVaultUserActionTriggerForUMA::kSettings;
  TrustedVaultReauthenticationCoordinator* trusted_vault_mock =
      OCMStrictClassMock([TrustedVaultReauthenticationCoordinator class]);
  OCMExpect([((id)trusted_vault_mock) alloc]).andReturn(trusted_vault_mock);
  OCMExpect(
      [trusted_vault_mock
          initWithBaseViewController:base_view_controller_
                             browser:browser_.get()
                              intent:SigninTrustedVaultDialogIntentFetchKeys
                    securityDomainID:trusted_vault::SecurityDomainId::
                                         kChromeSync
                             trigger:trigger])
      .andReturn(trusted_vault_mock);

  __block id<TrustedVaultReauthenticationCoordinatorDelegate> delegate;
  OCMExpect([trusted_vault_mock setDelegate:AssignValueToVariable(delegate)]);
  OCMExpect([trusted_vault_mock start]);

  __block bool completion_was_called = false;
  [GetHandler() showTrustedVaultReauthForFetchKeysWithTrigger:trigger
                                                   completion:^() {
                                                     completion_was_called =
                                                         true;
                                                   }];
  EXPECT_OCMOCK_VERIFY((id)trusted_vault_mock);

  OCMExpect([trusted_vault_mock setDelegate:nil]);
  OCMExpect([trusted_vault_mock stop]);

  [delegate trustedVaultReauthenticationCoordinatorWantsToBeStopped:
                trusted_vault_mock];
  EXPECT_TRUE(completion_was_called);
  EXPECT_OCMOCK_VERIFY((id)trusted_vault_mock);
}

// Tests that a double tap on the trusted vault reauth errors button doesn't
// trigger two openings of the trusted vault reauth coordinator.
TEST_F(BrowserModalHostSyncPresenterTest, TestDoubleTapTrustedVaultReauth) {
  trusted_vault::TrustedVaultUserActionTriggerForUMA trigger =
      trusted_vault::TrustedVaultUserActionTriggerForUMA::kSettings;
  id<SyncPresenterCommands> handler = GetHandler();
  TrustedVaultReauthenticationCoordinator* trusted_vault_mock =
      OCMStrictClassMock([TrustedVaultReauthenticationCoordinator class]);
  OCMExpect([((id)trusted_vault_mock) alloc]).andReturn(trusted_vault_mock);
  OCMExpect(
      [trusted_vault_mock
          initWithBaseViewController:base_view_controller_
                             browser:browser_.get()
                              intent:SigninTrustedVaultDialogIntentFetchKeys
                    securityDomainID:trusted_vault::SecurityDomainId::
                                         kChromeSync
                             trigger:trigger])
      .andReturn(trusted_vault_mock);
  OCMExpect([trusted_vault_mock setDelegate:[OCMArg any]]);
  OCMExpect([trusted_vault_mock start]);
  [handler showTrustedVaultReauthForFetchKeysWithTrigger:trigger
                                              completion:nil];
  EXPECT_OCMOCK_VERIFY((id)trusted_vault_mock);

  // Checks that the second tap is ignored. No more
  // TrustedVaultReauthenticationCoordinator are allocated.
  OCMStub([((id)trusted_vault_mock) alloc]).andDo(^(NSInvocation* invocation) {
    ADD_FAILURE();
  });
  [handler showTrustedVaultReauthForFetchKeysWithTrigger:trigger
                                              completion:nil];
  [handler showTrustedVaultReauthForDegradedRecoverabilityWithTrigger:trigger
                                                           completion:nil];

  OCMExpect([trusted_vault_mock setDelegate:nil]);
  OCMExpect([trusted_vault_mock stop]);
  [modal_host_ clearPresentedState];

  EXPECT_OCMOCK_VERIFY((id)trusted_vault_mock);
}

// Tests that a double tap on the trusted vault degraded recoverability errors
// button doesn't trigger two openings of the trusted vault reauth coordinator.
TEST_F(BrowserModalHostSyncPresenterTest,
       TestDoubleTapTrustedVaultReauthForDegradedRecoverability) {
  trusted_vault::TrustedVaultUserActionTriggerForUMA trigger =
      trusted_vault::TrustedVaultUserActionTriggerForUMA::kSettings;
  id<SyncPresenterCommands> handler = GetHandler();
  TrustedVaultReauthenticationCoordinator* trusted_vault_mock =
      OCMStrictClassMock([TrustedVaultReauthenticationCoordinator class]);
  OCMExpect([((id)trusted_vault_mock) alloc]).andReturn(trusted_vault_mock);
  SigninTrustedVaultDialogIntent intent =
      SigninTrustedVaultDialogIntentDegradedRecoverability;
  OCMExpect([trusted_vault_mock
                initWithBaseViewController:base_view_controller_
                                   browser:browser_.get()
                                    intent:intent
                          securityDomainID:trusted_vault::SecurityDomainId::
                                               kChromeSync
                                   trigger:trigger])
      .andReturn(trusted_vault_mock);
  OCMExpect([trusted_vault_mock setDelegate:[OCMArg any]]);
  OCMExpect([trusted_vault_mock start]);
  [handler showTrustedVaultReauthForDegradedRecoverabilityWithTrigger:trigger
                                                           completion:nil];
  EXPECT_OCMOCK_VERIFY((id)trusted_vault_mock);

  // Checks that the second tap is ignored. No more
  // TrustedVaultReauthenticationCoordinator are allocated.
  OCMStub([((id)trusted_vault_mock) alloc]).andDo(^(NSInvocation* invocation) {
    ADD_FAILURE();
  });
  [handler showTrustedVaultReauthForFetchKeysWithTrigger:trigger
                                              completion:nil];
  [handler showTrustedVaultReauthForDegradedRecoverabilityWithTrigger:trigger
                                                           completion:nil];

  OCMExpect([trusted_vault_mock setDelegate:nil]);
  OCMExpect([trusted_vault_mock stop]);
  [modal_host_ clearPresentedState];

  EXPECT_OCMOCK_VERIFY((id)trusted_vault_mock);
}

// Tests that showBookmarksLimitExceededHelp acknowledges the error and opens
// the help URL.
TEST_F(BrowserModalHostSyncPresenterTest, ShowBookmarksLimitExceededHelp) {
  syncer::MockSyncService* mock_sync_service =
      static_cast<syncer::MockSyncService*>(
          SyncServiceFactory::GetForProfile(profile_.get()));
  EXPECT_CALL(*mock_sync_service,
              AcknowledgeBookmarksLimitExceededError(
                  syncer::SyncService::BookmarksLimitExceededHelpClickedSource::
                      kSyncErrorMessage));
  OCMExpect([mock_scene_handler_ closePresentedViewsAndOpenURL:[OCMArg any]]);

  [GetHandler() showBookmarksLimitExceededHelp];

  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
}

// Tests that clearing the presented state stops an active trusted vault reauth
// coordinator and runs its completion.
TEST_F(BrowserModalHostSyncPresenterTest,
       ClearPresentedStateStopsTrustedVaultReauth) {
  trusted_vault::TrustedVaultUserActionTriggerForUMA trigger =
      trusted_vault::TrustedVaultUserActionTriggerForUMA::kSettings;
  TrustedVaultReauthenticationCoordinator* trusted_vault_mock =
      OCMStrictClassMock([TrustedVaultReauthenticationCoordinator class]);
  OCMExpect([((id)trusted_vault_mock) alloc]).andReturn(trusted_vault_mock);
  OCMExpect(
      [trusted_vault_mock
          initWithBaseViewController:base_view_controller_
                             browser:browser_.get()
                              intent:SigninTrustedVaultDialogIntentFetchKeys
                    securityDomainID:trusted_vault::SecurityDomainId::
                                         kChromeSync
                             trigger:trigger])
      .andReturn(trusted_vault_mock);
  OCMExpect([trusted_vault_mock setDelegate:[OCMArg any]]);
  OCMExpect([trusted_vault_mock start]);

  __block bool completion_was_called = false;
  [GetHandler() showTrustedVaultReauthForFetchKeysWithTrigger:trigger
                                                   completion:^() {
                                                     completion_was_called =
                                                         true;
                                                   }];
  EXPECT_OCMOCK_VERIFY((id)trusted_vault_mock);
  EXPECT_FALSE(completion_was_called);

  OCMExpect([trusted_vault_mock stop]);
  OCMExpect([trusted_vault_mock setDelegate:nil]);
  [modal_host_ clearPresentedState];

  EXPECT_TRUE(completion_was_called);
  EXPECT_OCMOCK_VERIFY((id)trusted_vault_mock);
}

namespace {

// Returns a profile builder with a `TabGroupService`, which is otherwise only
// created when shared tab groups are enabled.
TestProfileIOS::Builder ProfileBuilderWithTabGroupService() {
  TestProfileIOS::Builder builder = ProfileBuilderWithMockSyncService();
  builder.AddTestingFactory(
      tab_groups::TabGroupSyncServiceFactory::GetInstance(),
      tab_groups::TabGroupSyncServiceFactory::GetDefaultFactory());
  builder.AddTestingFactory(
      TabGroupServiceFactory::GetInstance(),
      base::BindOnce([](ProfileIOS& profile) -> std::unique_ptr<KeyedService> {
        return std::make_unique<TabGroupService>(
            tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile),
            base::BindRepeating([]() -> std::unique_ptr<web::WebState> {
              std::unique_ptr<web::FakeWebState> web_state =
                  std::make_unique<web::FakeWebState>();
              web_state->SetNavigationManager(
                  std::make_unique<web::FakeNavigationManager>());
              return web_state;
            }));
      }));
  return builder;
}

// Returns a profile builder with a `TabGroupService` for which every group is
// shared, the user having `role` in it.
TestProfileIOS::Builder ProfileBuilderWithSharedGroups(
    data_sharing::MemberRole role) {
  TestProfileIOS::Builder builder = ProfileBuilderWithTabGroupService();
  builder.AddTestingFactory(
      tab_groups::TabGroupSyncServiceFactory::GetInstance(),
      base::BindOnce([]() -> std::unique_ptr<KeyedService> {
        auto service = std::make_unique<
            testing::NiceMock<tab_groups::MockTabGroupSyncService>>();
        tab_groups::SavedTabGroup saved_group(
            u"Group", tab_groups::TabGroupColorId::kGrey, /*urls=*/{},
            /*position=*/std::nullopt);
        saved_group.SetCollaborationId(
            syncer::CollaborationId("collaboration"));
        ON_CALL(*service,
                GetGroup(testing::An<const tab_groups::EitherGroupID&>()))
            .WillByDefault(testing::Return(saved_group));
        ON_CALL(*service,
                GetGroup(testing::An<const tab_groups::LocalTabGroupID&>()))
            .WillByDefault(testing::Return(saved_group));
        return service;
      }));
  builder.AddTestingFactory(
      collaboration::CollaborationServiceFactory::GetInstance(),
      base::BindOnce(
          [](data_sharing::MemberRole member_role)
              -> std::unique_ptr<KeyedService> {
            auto service = std::make_unique<
                testing::NiceMock<collaboration::MockCollaborationService>>();
            ON_CALL(*service, GetCurrentUserRoleForGroup(testing::_))
                .WillByDefault(testing::Return(member_role));
            return service;
          },
          role));
  return builder;
}

}  // namespace

// Test fixture for the `SharedTabGroupLastTabAlertCommands` handled by
// `BrowserModalHost`.
class BrowserModalHostLastTabAlertTest : public BrowserModalHostTest {
 protected:
  BrowserModalHostLastTabAlertTest()
      : BrowserModalHostLastTabAlertTest(ProfileBuilderWithTabGroupService()) {}

  // Creates the fixture with a profile built from `profile_builder`, which
  // must provide a `TabGroupService`.
  explicit BrowserModalHostLastTabAlertTest(
      TestProfileIOS::Builder profile_builder)
      : BrowserModalHostTest(std::move(profile_builder)) {}

  ~BrowserModalHostLastTabAlertTest() override {
    [modal_host_ clearPresentedState];
    [base_view_controller_mock_ stopMocking];
  }

  // Inserts a `FakeWebState` in `browser` and returns a new group containing
  // only that WebState.
  const TabGroup* InsertWebStateInNewGroup(Browser* browser) {
    WebStateList* web_state_list = browser->GetWebStateList();
    const int index = web_state_list->InsertWebState(
        std::make_unique<web::FakeWebState>(),
        WebStateList::InsertionParams::Automatic().Activate());
    return web_state_list->CreateGroup(
        {index},
        tab_groups::TabGroupVisualData(u"Group",
                                       tab_groups::TabGroupColorId::kGrey),
        tab_groups::TabGroupId::GenerateNew());
  }

  // Sends `-showLastTabInSharedGroupAlert:` for the last tab `tab_id` of
  // `group`, checks that the command is for `expected_role`, and returns the
  // alert presented on `base_view_controller_`. The presentation is stubbed so
  // that no UI is displayed.
  UIAlertController* ShowLastTabInSharedGroupAlert(
      const TabGroup* group,
      web::WebStateID tab_id,
      SharedTabGroupLastTabUserRole expected_role =
          SharedTabGroupLastTabUserRole::kUnknown,
      BOOL closing = YES) {
    base_view_controller_mock_ = OCMPartialMock(base_view_controller_);
    __block UIViewController* presented_view_controller = nil;
    OCMStub([base_view_controller_mock_
        presentViewController:[OCMArg checkWithBlock:^BOOL(
                                          UIViewController* view_controller) {
          presented_view_controller = view_controller;
          return YES;
        }]
                     animated:YES
                   completion:[OCMArg any]]);

    SharedTabGroupLastTabAlertCommand* command =
        [[SharedTabGroupLastTabAlertCommand alloc]
                 initWithTabID:tab_id
                       browser:browser_.get()
                         group:group
            baseViewController:base_view_controller_
                    sourceView:nil
                       closing:closing];
    EXPECT_EQ(expected_role, command.userRole);

    id<SharedTabGroupLastTabAlertCommands> handler = HandlerForProtocol(
        browser_->GetCommandDispatcher(), SharedTabGroupLastTabAlertCommands);
    [handler showLastTabInSharedGroupAlert:command];
    return base::apple::ObjCCast<UIAlertController>(presented_view_controller);
  }

  // Runs the handler of the action of `alert` at `index`, as if it was tapped.
  void TapAction(UIAlertController* alert, NSUInteger index) {
    ASSERT_GT(alert.actions.count, index);
    UIAlertAction* action = alert.actions[index];
    void (^handler)(UIAlertAction*) = [action valueForKey:@"handler"];
    ASSERT_TRUE(handler);
    handler(action);
  }

  // Partial mock of `base_view_controller_`, if any.
  id base_view_controller_mock_;
};

// Tests that keeping the group from the "last tab in shared group" alert
// replaces the last tab with a new tab in the same group.
TEST_F(BrowserModalHostLastTabAlertTest, KeepsGroup) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  const TabGroup* group = InsertWebStateInNewGroup(browser_.get());
  const web::WebStateID last_tab_id =
      web_state_list->GetWebStateAt(0)->GetUniqueIdentifier();

  UIAlertController* alert = ShowLastTabInSharedGroupAlert(group, last_tab_id);
  ASSERT_TRUE(alert);
  TapAction(alert, 0);

  ASSERT_EQ(1, web_state_list->count());
  EXPECT_NE(last_tab_id,
            web_state_list->GetWebStateAt(0)->GetUniqueIdentifier());
  EXPECT_TRUE(web_state_list->ContainsGroup(group));
  EXPECT_EQ(group, web_state_list->GetGroupOfWebStateAt(0));
}

// Tests that the "last tab in shared group" alert action is a no-op if the
// group was deleted while the alert was presented.
TEST_F(BrowserModalHostLastTabAlertTest, IgnoresDeletedGroup) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  const TabGroup* group = InsertWebStateInNewGroup(browser_.get());
  const web::WebStateID last_tab_id =
      web_state_list->GetWebStateAt(0)->GetUniqueIdentifier();

  UIAlertController* alert = ShowLastTabInSharedGroupAlert(group, last_tab_id);
  ASSERT_TRUE(alert);

  // Closing the only tab of the group deletes the group, as would happen if it
  // was deleted via Sync or from another window.
  web_state_list->CloseWebStateAt(0, WebStateList::ClosingReason::kUserAction);
  ASSERT_TRUE(web_state_list->empty());

  TapAction(alert, 0);
  EXPECT_TRUE(web_state_list->empty());
}

// Tests that the "last tab in shared group" alert action is a no-op if the
// group doesn't belong to the presenting browser.
TEST_F(BrowserModalHostLastTabAlertTest, IgnoresGroupFromOtherBrowser) {
  TestBrowser other_browser(profile_.get(), scene_state_);
  WebStateList* other_web_state_list = other_browser.GetWebStateList();
  const TabGroup* group = InsertWebStateInNewGroup(&other_browser);
  const web::WebStateID last_tab_id =
      other_web_state_list->GetWebStateAt(0)->GetUniqueIdentifier();

  UIAlertController* alert = ShowLastTabInSharedGroupAlert(group, last_tab_id);
  ASSERT_TRUE(alert);
  TapAction(alert, 0);

  EXPECT_TRUE(browser_->GetWebStateList()->empty());
  ASSERT_EQ(1, other_web_state_list->count());
  EXPECT_EQ(last_tab_id,
            other_web_state_list->GetWebStateAt(0)->GetUniqueIdentifier());
  EXPECT_TRUE(other_web_state_list->ContainsGroup(group));
}

// Test fixture for the `SharedTabGroupLastTabAlertCommands` handled by
// `BrowserModalHost`, for groups shared and owned by the user.
class BrowserModalHostOwnedSharedGroupLastTabAlertTest
    : public BrowserModalHostLastTabAlertTest {
 protected:
  BrowserModalHostOwnedSharedGroupLastTabAlertTest()
      : BrowserModalHostLastTabAlertTest(
            ProfileBuilderWithSharedGroups(data_sharing::MemberRole::kOwner)) {}

  // Returns the mock `CollaborationService` of the profile.
  collaboration::MockCollaborationService& collaboration_service() {
    return static_cast<collaboration::MockCollaborationService&>(
        *collaboration::CollaborationServiceFactory::GetForProfile(
            profile_.get()));
  }
};

// Tests that the "leave or delete" action of the "last tab in shared group"
// alert is a no-op if the group was deleted while the alert was presented.
TEST_F(BrowserModalHostOwnedSharedGroupLastTabAlertTest,
       LeaveOrDeleteIgnoresDeletedGroup) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  const TabGroup* group = InsertWebStateInNewGroup(browser_.get());
  const web::WebStateID last_tab_id =
      web_state_list->GetWebStateAt(0)->GetUniqueIdentifier();

  UIAlertController* alert = ShowLastTabInSharedGroupAlert(
      group, last_tab_id, SharedTabGroupLastTabUserRole::kOwner);
  ASSERT_TRUE(alert);

  web_state_list->CloseWebStateAt(0, WebStateList::ClosingReason::kUserAction);
  ASSERT_TRUE(web_state_list->empty());

  EXPECT_CALL(collaboration_service(), StartLeaveOrDeleteFlow).Times(0);
  TapAction(alert, 0);
}

// Tests that keeping the group from the "last tab in shared group" alert shown
// to the owner replaces the last tab with a new tab in the same group.
TEST_F(BrowserModalHostOwnedSharedGroupLastTabAlertTest, KeepsGroup) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  const TabGroup* group = InsertWebStateInNewGroup(browser_.get());
  const web::WebStateID last_tab_id =
      web_state_list->GetWebStateAt(0)->GetUniqueIdentifier();

  UIAlertController* alert = ShowLastTabInSharedGroupAlert(
      group, last_tab_id, SharedTabGroupLastTabUserRole::kOwner);
  ASSERT_TRUE(alert);
  // Delete, Keep and Cancel.
  ASSERT_EQ(3u, alert.actions.count);
  TapAction(alert, 1);

  ASSERT_EQ(1, web_state_list->count());
  EXPECT_NE(last_tab_id,
            web_state_list->GetWebStateAt(0)->GetUniqueIdentifier());
  EXPECT_EQ(group, web_state_list->GetGroupOfWebStateAt(0));
}

// Tests that cancelling the "last tab in shared group" alert leaves the group
// and tab untouched and does not start a leave/delete flow.
TEST_F(BrowserModalHostOwnedSharedGroupLastTabAlertTest, CancelDoesNothing) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  const TabGroup* group = InsertWebStateInNewGroup(browser_.get());
  const web::WebStateID last_tab_id =
      web_state_list->GetWebStateAt(0)->GetUniqueIdentifier();

  UIAlertController* alert = ShowLastTabInSharedGroupAlert(
      group, last_tab_id, SharedTabGroupLastTabUserRole::kOwner);
  ASSERT_TRUE(alert);
  // Delete, Keep and Cancel.
  ASSERT_EQ(3u, alert.actions.count);
  EXPECT_CALL(collaboration_service(), StartLeaveOrDeleteFlow).Times(0);
  TapAction(alert, 2);

  ASSERT_EQ(1, web_state_list->count());
  EXPECT_EQ(last_tab_id,
            web_state_list->GetWebStateAt(0)->GetUniqueIdentifier());
  EXPECT_EQ(group, web_state_list->GetGroupOfWebStateAt(0));
}

// Tests that keeping the group from the "last tab in shared group" alert shown
// when the last tab is moved, not closed, doesn't replace the tab (moving the
// last tab out of a shared group already inserts a replacement NTP via
// `TabGroupService::WebStateToAddToEmptyGroup()`).
TEST_F(BrowserModalHostOwnedSharedGroupLastTabAlertTest,
       KeepDoesNotReplaceMovedTab) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  const TabGroup* group = InsertWebStateInNewGroup(browser_.get());
  const web::WebStateID last_tab_id =
      web_state_list->GetWebStateAt(0)->GetUniqueIdentifier();

  UIAlertController* alert = ShowLastTabInSharedGroupAlert(
      group, last_tab_id, SharedTabGroupLastTabUserRole::kOwner,
      /*closing=*/NO);
  ASSERT_TRUE(alert);
  // Delete and Keep, as the move can't be cancelled.
  ASSERT_EQ(2u, alert.actions.count);
  TapAction(alert, 1);

  ASSERT_EQ(1, web_state_list->count());
  EXPECT_EQ(last_tab_id,
            web_state_list->GetWebStateAt(0)->GetUniqueIdentifier());
}

// Test fixture for the `SharedTabGroupLastTabAlertCommands` handled by
// `BrowserModalHost`, for groups shared with the user as a member.
class BrowserModalHostMemberSharedGroupLastTabAlertTest
    : public BrowserModalHostLastTabAlertTest {
 protected:
  BrowserModalHostMemberSharedGroupLastTabAlertTest()
      : BrowserModalHostLastTabAlertTest(
            ProfileBuilderWithSharedGroups(data_sharing::MemberRole::kMember)) {
  }
};

// Tests that a member of the group is offered to leave the group.
TEST_F(BrowserModalHostMemberSharedGroupLastTabAlertTest, OffersToLeaveGroup) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  const TabGroup* group = InsertWebStateInNewGroup(browser_.get());
  const web::WebStateID last_tab_id =
      web_state_list->GetWebStateAt(0)->GetUniqueIdentifier();

  UIAlertController* alert = ShowLastTabInSharedGroupAlert(
      group, last_tab_id, SharedTabGroupLastTabUserRole::kMember);
  ASSERT_TRUE(alert);
  ASSERT_GT(alert.actions.count, 0u);
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_CONTENT_CONTEXT_LEAVESHAREDGROUP),
              alert.actions[0].title);
}

// Test fixture for the contextual default browser promo readiness checks in
// `BrowserModalHost`.
class BrowserModalHostContextualPromoTest : public PlatformTest {
 protected:
  BrowserModalHostContextualPromoTest() {
    ClearDefaultBrowserPromoData();
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<
                testing::NiceMock<feature_engagement::test::MockTracker>>));
    profile_ = std::move(builder).Build();
    mock_tracker_ =
        static_cast<testing::NiceMock<feature_engagement::test::MockTracker>*>(
            feature_engagement::TrackerFactory::GetForProfile(profile_.get()));

    scene_state_ = [[SceneState alloc] init];
    browser_.emplace(profile_.get(), scene_state_);
    modal_host_ = [[BrowserModalHost alloc] initWithBrowser:&browser_.value()];
    SetBaseViewController([[UIViewController alloc] init]);
    [modal_host_ startHostingCommandProtocols];
    contextual_default_browser_promo_handler_ =
        HandlerForProtocol(browser_->GetCommandDispatcher(),
                           ContextualDefaultBrowserPromoCommands);
  }

  ~BrowserModalHostContextualPromoTest() override {
    [modal_host_ stopHostingCommandProtocols];
    ClearDefaultBrowserPromoData();
  }

  // Sets `view_controller` as the base view controller for modals and installs
  // it in the key window so that it can present.
  void SetBaseViewController(UIViewController* view_controller) {
    base_view_controller_ = view_controller;
    scoped_key_window_.Get().rootViewController = view_controller;
    [modal_host_ setBaseViewControllerForModals:view_controller];
  }

  // Expects that the Feature Engagement Tracker is never asked to trigger the
  // promo, i.e. no impression is consumed.
  void ExpectNoPromoTrigger() {
    EXPECT_CALL(*mock_tracker_, ShouldTriggerHelpUI(testing::_)).Times(0);
  }

  base::test::ScopedFeatureList feature_list_{
      kIOSDefaultBrowserContextualPromo};
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  raw_ptr<testing::NiceMock<feature_engagement::test::MockTracker>>
      mock_tracker_ = nullptr;
  ScopedKeyWindow scoped_key_window_;
  UIViewController* base_view_controller_ = nil;
  SceneState* scene_state_ = nil;
  std::optional<TestBrowser> browser_;
  BrowserModalHost* modal_host_ = nil;
  id<ContextualDefaultBrowserPromoCommands>
      contextual_default_browser_promo_handler_ = nil;
};

// Tests that the promo is shown when the base view controller can present it.
TEST_F(BrowserModalHostContextualPromoTest, ShowsPromoWhenPresentable) {
  EXPECT_CALL(*mock_tracker_,
              ShouldTriggerHelpUI(testing::Ref(
                  feature_engagement::
                      kIPHiOSPromoContextualDefaultBrowserGeminiFeature)))
      .WillOnce(testing::Return(true));

  id class_mock =
      OCMClassMock([ContextualDefaultBrowserPromoCoordinator class]);
  ContextualDefaultBrowserPromoCoordinator* mock_coordinator = class_mock;
  OCMExpect([class_mock alloc]).andReturn(class_mock);
  OCMExpect([class_mock
                initWithBaseViewController:base_view_controller_
                                   browser:&browser_.value()
                                 promoType:ContextualDefaultBrowserPromoType::
                                               kGemini])
      .andReturn(mock_coordinator);
  OCMExpect([mock_coordinator start]);

  [contextual_default_browser_promo_handler_
      maybeShowContextualDefaultBrowserPromo];

  EXPECT_OCMOCK_VERIFY(class_mock);
  OCMStub([mock_coordinator stop]);
  [contextual_default_browser_promo_handler_ hideContextualDefaultBrowserPromo];
  [class_mock stopMocking];
}

// Tests that no promo impression is consumed when the base view controller is
// not in a window (e.g. the Tab Grid is visible).
TEST_F(BrowserModalHostContextualPromoTest, SkipsPromoWhenNotInWindow) {
  scoped_key_window_.Get().rootViewController = nil;
  ASSERT_FALSE(base_view_controller_.viewIfLoaded.window);
  ExpectNoPromoTrigger();

  [contextual_default_browser_promo_handler_
      maybeShowContextualDefaultBrowserPromo];
}

// Tests that no promo impression is consumed while the base view controller is
// already presenting another view controller.
TEST_F(BrowserModalHostContextualPromoTest, SkipsPromoWhenPresenting) {
  ASSERT_TRUE(base_view_controller_.viewIfLoaded.window);
  id mock_base_view_controller = OCMPartialMock(base_view_controller_);
  OCMStub([mock_base_view_controller presentedViewController])
      .andReturn([[UIViewController alloc] init]);
  ExpectNoPromoTrigger();

  [contextual_default_browser_promo_handler_
      maybeShowContextualDefaultBrowserPromo];
  [mock_base_view_controller stopMocking];
}

// Tests that no promo impression is consumed while an active transition is in
// progress on the base view controller.
TEST_F(BrowserModalHostContextualPromoTest, SkipsPromoDuringActiveTransition) {
  FakeTransitioningViewController* transitioning_view_controller =
      [[FakeTransitioningViewController alloc] init];
  SetBaseViewController(transitioning_view_controller);
  [transitioning_view_controller beginFakeTransition];
  ASSERT_TRUE(transitioning_view_controller.viewIfLoaded.window);
  ASSERT_TRUE(transitioning_view_controller.transitionCoordinator);
  ExpectNoPromoTrigger();

  [contextual_default_browser_promo_handler_
      maybeShowContextualDefaultBrowserPromo];
  EXPECT_EQ(0u, transitioning_view_controller.registeredCompletionCount);
}

// Tests that `-showDefaultBrowserPromoAfterRemindMeLater` shows the default
// browser promo when Chrome is not likely the default browser.
TEST_F(BrowserModalHostTest,
       ShowsDefaultBrowserPromoAfterRemindMeLaterWhenNotDefault) {
  ClearDefaultBrowserPromoData();
  id<PromosManagerCommands> handler = HandlerForProtocol(
      browser_->GetCommandDispatcher(), PromosManagerCommands);

  id class_mock = OCMClassMock([DefaultBrowserGenericPromoCoordinator class]);
  DefaultBrowserGenericPromoCoordinator* mock_coordinator = class_mock;
  absl::Cleanup cleanup = [&] {
    OCMStub([mock_coordinator stop]);
    [modal_host_ clearPresentedState];
    [class_mock stopMocking];
  };
  OCMExpect([class_mock alloc]).andReturn(class_mock);
  OCMExpect([[class_mock ignoringNonObjectArgs]
                initWithBaseViewController:base_view_controller_
                                   browser:browser_.get()])
      .andReturn(mock_coordinator);
  OCMExpect([mock_coordinator setPromoWasFromRemindMeLater:YES]);
  OCMExpect([mock_coordinator start]);

  [handler showDefaultBrowserPromoAfterRemindMeLater];
  EXPECT_OCMOCK_VERIFY(class_mock);
}

// Tests that `-showDefaultBrowserPromoAfterRemindMeLater` does not show the
// default browser promo, and reports the dismissal to the Promos Manager, when
// Chrome became likely the default browser after the reminder was scheduled.
TEST_F(BrowserModalHostTest,
       SkipsDefaultBrowserPromoAfterRemindMeLaterWhenDefault) {
  ClearDefaultBrowserPromoData();
  LogOpenHTTPURLFromExternalURL();

  PromosManager* promos_manager =
      PromosManagerFactory::GetForProfile(profile_.get());
  promos_manager->ForcedPromoWillBeDisplayed(
      promos_manager::Promo::DefaultBrowserRemindMeLater);

  id generic_promo_class_mock =
      OCMClassMock([DefaultBrowserGenericPromoCoordinator class]);
  OCMReject([generic_promo_class_mock alloc]);

  id<PromosManagerCommands> handler = HandlerForProtocol(
      browser_->GetCommandDispatcher(), PromosManagerCommands);
  [handler showDefaultBrowserPromoAfterRemindMeLater];
  EXPECT_OCMOCK_VERIFY(generic_promo_class_mock);
  EXPECT_FALSE(promos_manager->CurrentPromo().has_value());

  [generic_promo_class_mock stopMocking];
  ClearDefaultBrowserPromoData();
}

// Tests that `-showDefaultBrowserPromoAfterRemindMeLater` stops any existing
// default browser promo coordinator before skipping when Chrome became likely
// the default browser.
TEST_F(BrowserModalHostTest,
       StopsExistingPromoBeforeSkippingRemindMeLaterWhenDefault) {
  ClearDefaultBrowserPromoData();
  id<PromosManagerCommands> handler = HandlerForProtocol(
      browser_->GetCommandDispatcher(), PromosManagerCommands);

  id class_mock = OCMClassMock([DefaultBrowserGenericPromoCoordinator class]);
  DefaultBrowserGenericPromoCoordinator* mock_coordinator = class_mock;
  OCMExpect([class_mock alloc]).andReturn(class_mock);
  OCMExpect([[class_mock ignoringNonObjectArgs]
                initWithBaseViewController:base_view_controller_
                                   browser:browser_.get()])
      .andReturn(mock_coordinator);
  OCMExpect([mock_coordinator setPromoWasFromRemindMeLater:YES]);
  OCMExpect([mock_coordinator start]);

  [handler showDefaultBrowserPromoAfterRemindMeLater];
  EXPECT_OCMOCK_VERIFY(class_mock);

  PromosManager* promos_manager =
      PromosManagerFactory::GetForProfile(profile_.get());
  promos_manager->ForcedPromoWillBeDisplayed(
      promos_manager::Promo::DefaultBrowserRemindMeLater);
  LogOpenHTTPURLFromExternalURL();

  OCMExpect([mock_coordinator stop]);
  OCMReject([class_mock alloc]);

  [handler showDefaultBrowserPromoAfterRemindMeLater];
  EXPECT_OCMOCK_VERIFY(class_mock);
  EXPECT_FALSE(promos_manager->CurrentPromo().has_value());

  [class_mock stopMocking];
  ClearDefaultBrowserPromoData();
}
