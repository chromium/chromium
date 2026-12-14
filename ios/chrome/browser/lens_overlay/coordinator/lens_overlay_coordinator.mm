// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/lens_overlay/coordinator/lens_overlay_coordinator.h"

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/ios/block_types.h"
#import "base/memory/raw_ptr.h"
#import "base/metrics/user_metrics.h"
#import "base/metrics/user_metrics_action.h"
#import "base/strings/sys_string_conversions.h"
#import "components/feature_engagement/public/feature_list.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/app/application_delegate/app_state.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/browser/context_menu/ui_bundled/context_menu_configuration_provider.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/fullscreen/public/fullscreen_metrics.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_controller.h"
#import "ios/chrome/browser/lens/ui_bundled/lens_entrypoint.h"
#import "ios/chrome/browser/lens_overlay/coordinator/lens_omnibox_client.h"
#import "ios/chrome/browser/lens_overlay/coordinator/lens_omnibox_client_delegate.h"
#import "ios/chrome/browser/lens_overlay/coordinator/lens_overlay_mediator.h"
#import "ios/chrome/browser/lens_overlay/coordinator/lens_overlay_mediator_delegate.h"
#import "ios/chrome/browser/lens_overlay/coordinator/lens_overlay_tab_change_audience.h"
#import "ios/chrome/browser/lens_overlay/coordinator/lens_result_page_mediator.h"
#import "ios/chrome/browser/lens_overlay/model/lens_overlay_configuration_factory.h"
#import "ios/chrome/browser/lens_overlay/model/lens_overlay_metrics_recorder.h"
#import "ios/chrome/browser/lens_overlay/model/lens_overlay_overflow_menu_delegate.h"
#import "ios/chrome/browser/lens_overlay/model/lens_overlay_overflow_menu_factory.h"
#import "ios/chrome/browser/lens_overlay/model/lens_overlay_pan_tracker.h"
#import "ios/chrome/browser/lens_overlay/model/lens_overlay_presentation_type.h"
#import "ios/chrome/browser/lens_overlay/model/lens_overlay_snapshot_controller.h"
#import "ios/chrome/browser/lens_overlay/model/lens_overlay_tab_helper.h"
#import "ios/chrome/browser/lens_overlay/model/snapshot_cover_view_controller.h"
#import "ios/chrome/browser/lens_overlay/public/lens_overlay_availability.h"
#import "ios/chrome/browser/lens_overlay/public/lens_overlay_entrypoint.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_overlay_consent_presenter.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_overlay_consent_view_controller.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_overlay_container_presenter.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_overlay_container_view_controller.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_overlay_network_issue_alert_presenter.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_overlay_results_page_presenter.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_overlay_results_page_presenter_delegate.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_result_page_consumer.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_result_page_view_controller.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_toolbar_consumer.h"
#import "ios/chrome/browser/menu/ui_bundled/browser_action_factory.h"
#import "ios/chrome/browser/omnibox/coordinator/omnibox_coordinator.h"
#import "ios/chrome/browser/omnibox/model/chrome_omnibox_client_ios.h"
#import "ios/chrome/browser/omnibox/public/omnibox_presentation_context.h"
#import "ios/chrome/browser/omnibox/ui/omnibox_focus_delegate.h"
#import "ios/chrome/browser/overlays/model/public/overlay_presentation_context.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/lens_overlay_state_notifier.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_layout_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"
#import "ios/chrome/browser/shared/public/commands/lens_commands.h"
#import "ios/chrome/browser/shared/public/commands/lens_overlay_commands.h"
#import "ios/chrome/browser/shared/public/commands/open_lens_input_selection_command.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/page_side_swipe_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/commands/toolbar_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/omnibox_util.h"
#import "ios/chrome/browser/shared/ui/util/rtl_geometry.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/snapshots/model/snapshot_tab_helper.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/web/model/web_state_delegate_browser_agent.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/common/ui/util/ui_util.h"
#import "ios/public/provider/chrome/browser/lens/lens_configuration.h"
#import "ios/public/provider/chrome/browser/lens/lens_image_metadata.h"
#import "ios/public/provider/chrome/browser/lens/lens_image_source.h"
#import "ios/public/provider/chrome/browser/lens/lens_overlay_api.h"
#import "ios/public/provider/chrome/browser/lens/lens_overlay_result.h"
#import "ios/web/public/navigation/referrer.h"
#import "ios/web/public/web_state.h"
#import "ui/base/device_form_factor.h"
#import "url/gurl.h"

namespace {

// The expected number of animations happening at the same time when exiting.
const int kExpectedExitAnimationCount = 2;

// TODO(crbug.com/399297003): Use the value provided by the dynamic framework.
// The amount of padding needed to compensate for the top header.
const CGFloat kTopHeaderPadding = 52;

// The delay for showing the search with camera tooltip hint.
const base::TimeDelta kSearchWithCameraTooltipHintDelay = base::Seconds(2.0);

}  // namespace

@interface LensOverlayCoordinator () <LensOverlayCommands,
                                      LensOverlayConsentPresenterDelegate,
                                      LensOverlayConsentViewControllerDelegate,
                                      LensOverlayContainerPresenterDelegate,
                                      LensOverlayMediatorDelegate,
                                      LensOverlayNetworkIssuePresenterDelegate,
                                      LensOverlayOverflowMenuDelegate,
                                      LensOverlayResultConsumer,
                                      LensOverlayResultsPagePresenterDelegate,
                                      LensOverlayTabChangeAudience,
                                      SceneLayoutStateObserver>

/// Whether the `_containerViewController` is currently presented.
@property(nonatomic, assign, readonly, getter=isLensOverlayVisible)
    BOOL lensOverlayVisible;

/// Whether the UI is created.
@property(nonatomic, assign, readonly) BOOL isUICreated;

/// Indicates the Lens Overlay is in the exit flow.
@property(nonatomic, getter=isExiting) BOOL exiting;

/// Indicates this coordinator has received the `stop` call.
@property(nonatomic, getter=isStopped) BOOL stopped;

/// Whether the coordinator is suspended, either momentarily by being in the
/// exit flow or having received the stop call.
@property(nonatomic, readonly, getter=isSuspended) BOOL suspended;

@end

@implementation LensOverlayCoordinator {
  /// Container view controller.
  /// Hosts all of lens UI: contains the selection UI, presents the results UI
  /// modally.
  LensOverlayContainerViewController* _containerViewController;

  /// The mediator for lens overlay.
  LensOverlayMediator* _mediator;

  /// The view controller for lens results.
  LensResultPageViewController* _resultViewController;
  /// The mediator for lens results.
  LensResultPageMediator* _resultMediator;
  /// The context menu configuration provider for the result page.
  ContextMenuConfigurationProvider* _resultContextMenuProvider;

  /// The tab helper associated with the current UI.
  base::WeakPtr<LensOverlayTabHelper> _associatedTabHelper;

  /// Coordinator of the omnibox.
  OmniboxCoordinator* _omniboxCoordinator;

  LensOverlayConsentViewController* _consentViewController;

  UIViewController<ChromeLensOverlay>* _selectionViewController;

  /// This auxiliary window is used while restoring the sheet state when
  /// returning to the tab where Lens Overlay is active.
  UIWindow* _restorationWindow;

  /// A helper object that provides a central point for recording metrics.
  LensOverlayMetricsRecorder* _metricsRecorder;

  /// Consent dialog presenter.
  LensOverlayConsentPresenter* _lensOverlayConsentPresenter;

  /// Network issue presenter.
  LensOverlayNetworkIssuePresenter* _networkIssuePresenter;

  /// Presenter for the results page.
  id<LensOverlayResultsPagePresenting> _resultsPagePresenter;

  /// Presenter for the lens container.
  LensOverlayContainerPresenter* _containerPresenter;

  /// Bottom constraint for `visibleAreaLayoutGuide`.
  NSLayoutConstraint* _bottomVisibleAreaConstraint;

  // The entrypoint associated with the current session.
  LensOverlayEntrypoint _entrypoint;

  // The view controller that serves as the base of the presentation.
  __weak UIViewController* _presentationBaseViewController;

  // A factory for creating the results page presenter.
  LensResultsPresenterFactory _presenterFactory;

  // Accumulates the callbacks that are to be run once the overlay is destroyed.
  NSMutableArray<ProceduralBlock>* _runOnDestroy;
}

#pragma mark - public

- (UIViewController*)viewController {
  return _containerViewController;
}

#pragma mark - Helpers

// Returns whether the UI was created succesfully.
- (BOOL)createUIWithImageSource:(LensImageSource*)imageSource {
  [self createContainerViewController];
  [self createSelectionUIWithImageSource:imageSource];
  if (!_selectionViewController) {
    return NO;
  }

  [self createMediator];

  // Wire up consumers and delegates
  _containerViewController.selectionViewController = _selectionViewController;
  [_selectionViewController setLensOverlayDelegate:_mediator];
  _mediator.lensHandler = _selectionViewController;
  _mediator.commandsHandler = self;
  _mediator.delegate = self;

  [self.browser->GetSceneState().layoutState addObserver:self];
  [self refreshVisibleAreaBottomConstraint];
  // The mediator might destroy lens UI if the search engine doesn't support
  // lens.
  _mediator.templateURLService =
      ios::TemplateURLServiceFactory::GetForProfile(self.profile);

  _networkIssuePresenter = [[LensOverlayNetworkIssuePresenter alloc]
      initWithBaseViewController:_containerViewController];
  _networkIssuePresenter.delegate = self;

  return YES;
}

- (void)createSelectionUIWithImageSource:(LensImageSource*)imageSource {
  if (_selectionViewController) {
    return;
  }

  LensOverlayConfigurationFactory* lensConfigurationFactory =
      [[LensOverlayConfigurationFactory alloc] init];
  LensConfiguration* config =
      [lensConfigurationFactory configurationForEntrypoint:_entrypoint
                                                   profile:self.profile];

  LensOverlayOverflowMenuFactory* overflowMenuFactory =
      [[LensOverlayOverflowMenuFactory alloc] initWithBrowser:self.browser
                                         overflowMenuDelegate:self];

  config.useTrailingDismissButton = ![self shouldShowEscapeHatch];

  __weak __typeof(self) weakSelf = self;
  UIAction* searchWithCameraAction =
      [overflowMenuFactory searchWithCameraActionWithHandler:^{
        [weakSelf didRequestSearchWithCamera];
      }];
  NSArray<UIAction*>* precedingMenuItems =
      [self shouldShowEscapeHatch] ? @[ searchWithCameraAction ] : @[];

  NSArray<UIAction*>* additionalMenuItems = @[
    [overflowMenuFactory openUserActivityAction],
    [overflowMenuFactory learnMoreAction],
  ];

  _selectionViewController = ios::provider::NewChromeLensOverlay(
      imageSource, config, precedingMenuItems, additionalMenuItems);
}

- (void)createContainerViewController {
  if (_containerViewController) {
    return;
  }
  _containerViewController = [[LensOverlayContainerViewController alloc]
      initWithLensOverlayCommandsHandler:self];
}

- (void)createMediator {
  if (_mediator) {
    return;
  }
  Browser* browser = self.browser;
  _mediator = [[LensOverlayMediator alloc]
      initWithWebStateList:browser->GetWebStateList()
              profilePrefs:browser->GetProfile()->GetPrefs()];
  _mediator.sceneHandler =
      HandlerForProtocol(browser->GetCommandDispatcher(), SceneCommands);
  _mediator.metricsRecorder = _metricsRecorder;

  // Results UI is lazily initialized; see comment in LensOverlayResultConsumer
  // section.
  _mediator.resultConsumer = self;
}

- (BOOL)createConsentViewController {
  _consentViewController = [[LensOverlayConsentViewController alloc] init];
  _consentViewController.delegate = self;

  return YES;
}

#pragma mark - ChromeCoordinator

- (void)start {
  [super start];

  Browser* browser = self.browser;
  CHECK(browser);

  [browser->GetCommandDispatcher()
      startDispatchingToTarget:self
                   forProtocol:@protocol(LensOverlayCommands)];

  _runOnDestroy = [[NSMutableArray alloc] init];
}

- (void)stop {
  if (self.stopped) {
    return;
  }
  self.stopped = YES;

  if (Browser* browser = self.browser) {
    [browser->GetCommandDispatcher() stopDispatchingToTarget:self];
  }
  [self destroyLensUI:NO reason:lens::LensOverlayDismissalSource::kTabClosed];

  [super stop];
}

#pragma mark - LensOverlayCommands

- (void)searchWithLensImageMetadata:(id<LensImageMetadata>)metadata
                         entrypoint:(LensOverlayEntrypoint)entrypoint
            initialPresentationBase:(UIViewController*)initialPresentationBase
                         completion:(void (^)(BOOL))completion {
  BOOL success = [self prepareOverlayWithEntrypoint:entrypoint];
  if (!success) {
    if (completion) {
      completion(NO);
    }

    return;
  }
  _presentationBaseViewController = initialPresentationBase;

  base::RecordAction(
      base::UserMetricsAction("Mobile.LensOverlay.CameraSearch.Performed"));
  // Even if the image is already prepared at this point, the snapshotting
  // infrastructure still needs to be built to allow the restoration window to
  // be displayed when exiting and re-entering the experience.
  [self prepareSnapshotCapturingInfrastructure];
  // C2PA: LensImageMetadata provides its own C2PA support. b/541315801
  LensImageSource* imageSource =
      [[LensImageSource alloc] initWithImageMetadata:metadata];
  [self handleOverlayImageSourceFound:imageSource
                             animated:YES
                           completion:completion];
}

- (void)searchImageWithLens:(UIImage*)image
               rawImageData:(NSData*)rawImageData
                 entrypoint:(LensOverlayEntrypoint)entrypoint
    initialPresentationBase:(UIViewController*)initialPresentationBase
    resultsPresenterFactory:(LensResultsPresenterFactory)presenterFactory
                 completion:(void (^)(BOOL))completion {
  _presentationBaseViewController = initialPresentationBase;
  _presenterFactory = presenterFactory;
  BOOL success = [self prepareOverlayWithEntrypoint:entrypoint];
  if (!success) {
    if (completion) {
      completion(NO);
    }
    return;
  }
  // Even if the image is already prepared at this point, the snapshotting
  // infrastructure still needs to be built to allow the restoration window to
  // be displayed when exiting and re-entering the experience.
  [self prepareSnapshotCapturingInfrastructure];
  LensImageSource* imageSource =
      rawImageData ? [[LensImageSource alloc] initWithRawImageData:rawImageData]
                   : [[LensImageSource alloc] initWithSnapshot:image];
  [self handleOverlayImageSourceFound:imageSource
                             animated:YES
                           completion:completion];
}

- (void)createAndShowLensUI:(BOOL)animated
                 entrypoint:(LensOverlayEntrypoint)entrypoint
                 completion:(void (^)(BOOL))completion {
  CHECK(IsLensOverlayAllowedByPolicy(self.profile->GetPrefs()));
  BOOL success = [self prepareOverlayWithEntrypoint:entrypoint];
  if (!success) {
    if (completion) {
      completion(NO);
    }
    return;
  }
  __weak __typeof(self) weakSelf = self;
  [self captureSnapshotWithCompletion:^(UIImage* snapshot) {
    LensImageSource* imageSource =
        [[LensImageSource alloc] initWithSnapshot:snapshot];
    // C2PA: Snapshots should not have C2PA metadata. b/541315801
    [weakSelf handleOverlayImageSourceFound:imageSource
                                   animated:animated
                                 completion:completion];
  }];
}

// Handles presenting the base image to be used in the overlay.
- (void)handleOverlayImageSourceFound:(LensImageSource*)imageSource
                             animated:(BOOL)animated
                           completion:(void (^)(BOOL))completion {
  if (!imageSource.isValid) {
    if (_associatedTabHelper) {
      _associatedTabHelper->ReleaseSnapshotAuxiliaryWindows();
    }

    if (completion) {
      completion(NO);
    }
    return;
  }

  BOOL success = [self createUIWithImageSource:imageSource];
  if (success) {
    // For metadata associated with translate requests, start the selection
    // UI early to improve the perceived translation speed, as no other results
    // are expected to arrive.
    // TODO(crbug.com/400523059): Remove check once roll is complete.
    if ([imageSource.imageMetadata
            respondsToSelector:@selector(translateFilterActive)]) {
      if (imageSource.imageMetadata.translateFilterActive) {
        [_selectionViewController start];
      }
    }

    [self showLensUI:animated completion:completion];
  } else {
    [self destroyLensUI:NO
                 reason:lens::LensOverlayDismissalSource::
                            kErrorScreenshotCreationFailed];
    if (completion) {
      completion(NO);
    }
  }
}

- (void)showLensUI:(BOOL)animated {
  [self showLensUI:animated completion:nil];
}

- (void)showLensUI:(BOOL)animated completion:(void (^)(BOOL))completion {
  if (!self.isUICreated || self.lensOverlayVisible) {
    return;
  }

  [_selectionViewController setTopIconsHidden:self.shouldShowConsentFlow];
  if (self.shouldShowConsentFlow) {
    [_selectionViewController updateGuidanceViewVisibility:NO animated:YES];
  }

  if (_entrypoint == LensOverlayEntrypoint::kFREPromo) {
    [_selectionViewController setHUDViewHidden:YES];
    [_selectionViewController setGuidanceViewHidden:YES];
  }

  [_metricsRecorder setLensOverlayInForeground:YES];

  [self showRestorationWindowIfNeeded];

  UIViewController* containerBase =
      _presentationBaseViewController ?: self.baseViewController;
  // Once consumed, the presentation base can be reset.
  _presentationBaseViewController = nil;

  _containerPresenter = [[LensOverlayContainerPresenter alloc]
      initWithBaseViewController:containerBase
         containerViewController:_containerViewController];
  _containerPresenter.delegate = self;

  [_containerPresenter presentContainerAnimated:animated
                                     sceneState:self.browser->GetSceneState()
                                     completion:^{
                                       if (completion) {
                                         completion(YES);
                                       }
                                     }];
  // Refresh now that the container is in the window, before `-viewDidAppear:`.
  [self refreshVisibleAreaBottomConstraint];
}

- (void)presentConsentFlow {
  [self createConsentViewController];
  [_metricsRecorder recordLensOverlayConsentShown];
  [self disableSelectionInteraction:YES];

  _lensOverlayConsentPresenter = [[LensOverlayConsentPresenter alloc]
      initWithPresentingViewController:_containerViewController
        presentedConsentViewController:_consentViewController];
  _lensOverlayConsentPresenter.delegate = self;
  [_lensOverlayConsentPresenter showConsentViewController];

  [_metricsRecorder recordPermissionRequestedToBeShown];
}

- (void)hideLensUI:(BOOL)animated completion:(void (^)())completion {
  if (!self.isUICreated) {
    return;
  }

  _resultsPagePresenter.delegate = nil;
  [_metricsRecorder setLensOverlayInForeground:NO];
  if (_associatedTabHelper) {
    _associatedTabHelper->UpdateSnapshotStorage();
  }

  [self dismissRestorationWindow];
  __weak id<LensCommands> weakCommands =
      HandlerForProtocol(self.browser->GetCommandDispatcher(), LensCommands);
  [weakCommands lensOverlayWillDismissWithCause:
                    LensOverlayDismissalCauseExternalNavigation];
  __weak __typeof(self) weakSelf = self;
  auto dismissLensOverlayContainer = ^{
    [weakSelf
        dismissLensOverlayAnimated:animated
                        completion:^{
                          [weakCommands
                              lensOverlayDidDismissWithCause:
                                  LensOverlayDismissalCauseExternalNavigation];
                          if (completion) {
                            completion();
                          }
                        }];
  };

  if (_resultsPagePresenter.isResultPageVisible) {
    [_resultsPagePresenter
        dismissResultsPageAnimated:animated
                        completion:dismissLensOverlayContainer];
  } else {
    dismissLensOverlayContainer();
  }
}

- (void)destroyLensUI:(BOOL)animated
               reason:(lens::LensOverlayDismissalSource)dismissalSource {
  [self destroyLensUI:animated reason:dismissalSource completion:nil];
}

- (void)destroyLensUI:(BOOL)animated
               reason:(lens::LensOverlayDismissalSource)dismissalSource
           completion:(ProceduralBlock)completion {
  // All completions are stored and ran toghether once the overlay is fully
  // dismissed.
  if (completion) {
    [_runOnDestroy addObject:completion];
  }

  // If there is nothing to be destroyed, immediatelly complete and exit.
  if (!self.isUICreated) {
    [self cleanupAssociatedTabHelper];
    [self completeLensOverlayDestroy];
    return;
  }

  [self prepareForLensOverlayDestroyWithReason:dismissalSource];

  // If the destroy command is invoked on the stopped coordinator, immediately
  // destroy all dependencies even if another exit flow is in progress.
  if (self.stopped) {
    [self dismissLensOverlayAnimated:NO completion:nil];
    [self exitFullscreenAnimated:NO];
    [self completeLensOverlayDestroy];
    return;
  }

  if (self.exiting) {
    return;
  }
  self.exiting = YES;

  // Since the coordinator is likely to be dereferenced right afterward, we
  // must ensure all its dependencies are synchronously cleaned up first.
  BOOL shouldAnimate = animated && !self.stopped;
  __weak __typeof(self) weakSelf = self;
  [self exitAnimated:shouldAnimate
          completion:^{
            if (!weakSelf.isStopped) {
              [weakSelf completeLensOverlayDestroy];
            }
          }];
}

#pragma mark - Exit animations

- (void)exitAnimated:(BOOL)animated completion:(ProceduralBlock)completion {
  __weak __typeof(self) weakSelf = self;

  auto onExitComplete = ^{
    if (weakSelf.isStopped) {
      return;
    }
    if (!animated) {
      [weakSelf exitFullscreenAnimated:NO];
    }
    if (completion) {
      completion();
    }
  };

  auto dismissLensOverlay = ^{
    if (weakSelf.isStopped) {
      return;
    }
    [weakSelf dismissLensOverlayAnimated:animated completion:onExitComplete];
  };

  if (!animated) {
    dismissLensOverlay();
    return;
  }

  [self executeExitAnimationFlowWithCompletion:dismissLensOverlay];
}

- (void)executeExitAnimationFlowWithCompletion:(ProceduralBlock)completion {
  __block int completionCount = 0;
  void (^onAnimationFinished)() = ^{
    completionCount++;
    if (completionCount == kExpectedExitAnimationCount) {
      if (completion) {
        completion();
      }
    }
  };

  [self animateBottomSheetExitWithCompletion:onAnimationFinished];
  [self animateSelectionUIExitWithCompletion:onAnimationFinished];
}

- (void)animateBottomSheetExitWithCompletion:(ProceduralBlock)completion {
  if (_lensOverlayConsentPresenter.isConsentVisible) {
    [_lensOverlayConsentPresenter
        dismissConsentViewControllerAnimated:YES
                                  completion:completion];
    return;
  }

  if (_resultsPagePresenter.isResultPageVisible) {
    [_resultsPagePresenter dismissResultsPageAnimated:YES
                                           completion:completion];
    return;
  }

  if (completion) {
    completion();
  }
}

- (void)animateSelectionUIExitWithCompletion:(ProceduralBlock)completion {
  __weak __typeof(self) weakSelf = self;
  __weak LensOverlayContainerPresenter* weakContainerPresenter =
      _containerPresenter;

  void (^onSelectionExitPositionSettled)() = ^{
    if (weakSelf.isStopped) {
      return;
    }
    [weakSelf exitFullscreenAnimated:YES];
    if (!weakContainerPresenter) {
      if (completion) {
        completion();
      }

      return;
    }
    [weakContainerPresenter fadeSelectionUIWithCompletion:completion];
  };

  if (self.shouldResetSelectionToInitialPositionOnExit) {
    [_selectionViewController
        resetSelectionAreaToInitialPosition:onSelectionExitPositionSettled];
  } else {
    onSelectionExitPositionSettled();
  }
}

- (void)dismissLensOverlayAnimated:(BOOL)animated
                        completion:(ProceduralBlock)completion {
  if (!_containerPresenter) {
    if (completion) {
      completion();
    }
    return;
  }
  [_containerPresenter dismissContainerAnimated:animated completion:completion];
}

#pragma mark - Destroy lifecycle

// Called before a Lens Overlay UI destroy is started. Subsequent calls until
// destroy is complete will not invoke this method.
- (void)prepareForLensOverlayDestroyWithReason:
    (lens::LensOverlayDismissalSource)dismissalSource {
  // The destroy preparations should only be called once per exit.
  if (self.isExiting) {
    return;
  }

  [self monitorMemoryWarnings:NO];
  [_metricsRecorder recordDismissalMetricsWithSource:dismissalSource];

  // The reason the UI is destroyed can be that Omnient gets associated to a
  // different tab. In this case mark the stale tab helper as not shown.
  [self cleanupAssociatedTabHelper];

  __weak id<LensCommands> weakCommands =
      HandlerForProtocol(self.browser->GetCommandDispatcher(), LensCommands);
  LensOverlayDismissalCause dismissalCause =
      [self dismissalCauseForSource:dismissalSource];
  [weakCommands lensOverlayWillDismissWithCause:dismissalCause];
  // The dismiss confirmation event should be the first to be called when
  // destroyed.
  [_runOnDestroy
      insertObject:^{
        [weakCommands lensOverlayDidDismissWithCause:dismissalCause];
      }
           atIndex:0];
}

// Called before a destroy flow is finalized.
- (void)completeLensOverlayDestroy {
  [self destroyViewControllersAndMediators];
  [self notifyDestroyCompleted];
  self.exiting = NO;
}

#pragma mark - Exit helpers

// Disconnect and destroy all of the owned view controllers.
- (void)destroyViewControllersAndMediators {
  if (self.browser) {
    [self.browser->GetSceneState().layoutState removeObserver:self];
  }
  [self stopResultPage];
  _bottomVisibleAreaConstraint.active = NO;
  _bottomVisibleAreaConstraint = nil;
  _containerViewController = nil;
  [_mediator disconnect];
  _selectionViewController = nil;
  _mediator = nil;
  _consentViewController = nil;
  _associatedTabHelper = nullptr;
  _metricsRecorder = nil;
  _containerPresenter = nil;
  _resultsPagePresenter = nil;
  _lensOverlayConsentPresenter = nil;
  _networkIssuePresenter = nil;
}

- (void)cleanupAssociatedTabHelper {
  if (!_associatedTabHelper) {
    return;
  }

  _associatedTabHelper->SetLensOverlayUIAttachedAndAlive(false);
  _associatedTabHelper->SetSnapshotController(nullptr);
  _associatedTabHelper->SetLensOverlayCommandsHandler(nil);
  _associatedTabHelper->RecordSheetDimensionState(SheetDimensionState::kHidden);
  _associatedTabHelper->ClearViewportSnapshot();
  _associatedTabHelper->UpdateSnapshot();
  if (self.browser &&
      IsLensOverlaySameTabNavigationEnabled(self.profile->GetPrefs())) {
    _associatedTabHelper->ClearInvocationNavigationId();
  }
}

- (LensOverlayDismissalCause)dismissalCauseForSource:
    (lens::LensOverlayDismissalSource)dismissalSource {
  BOOL dismissedWithSwipeDown =
      dismissalSource ==
      lens::LensOverlayDismissalSource::kBottomSheetDismissed;

  if (dismissedWithSwipeDown) {
    BOOL isInTranslate = _selectionViewController.translateFilterActive;
    return isInTranslate ? LensOverlayDismissalCauseSwipeDownFromTranslate
                         : LensOverlayDismissalCauseSwipeDownFromSelection;
  }

  return LensOverlayDismissalCauseDismissButton;
}

#pragma mark - LensOverlayNetworkIssuePresenterDelegate

- (void)lensOverlayNetworkIssuePresenterWillShowAlert:
    (LensOverlayNetworkIssuePresenter*)presenter {
  // Only one view controller may be presented at a time, so dismiss the bottom
  // sheet.
  [self stopResultPage];
}

- (void)lensOverlayNetworkIssuePresenterDidAcknowledgeAlert:
    (LensOverlayNetworkIssuePresenter*)presenter {
  [self destroyLensUI:YES
               reason:lens::LensOverlayDismissalSource::kNetworkIssue];
}

#pragma mark - LensOverlayContainerPresenterDelegate

- (void)lensOverlayContainerPresenterWillBeginPresentation:
    (LensOverlayContainerPresenter*)containerPresenter {
  [self setInfobarBannerOverlaysEnabled:NO];
  [self.browser->GetSceneState()
          .lensOverlayStateNotifier lensOverlayWillAppear];
}

- (void)lensOverlayContainerPresenterWillDismissPresentation:
    (LensOverlayContainerPresenter*)containerPresenter {
  [self setInfobarBannerOverlaysEnabled:YES];
  [self.browser->GetSceneState()
          .lensOverlayStateNotifier lensOverlayWillDisappear];
  [self indicateLensOverlayVisible:NO];
}

- (void)lensOverlayContainerPresenterDidDismissPresentation:
    (LensOverlayContainerPresenter*)containerPresenter {
  [self.browser->GetSceneState()
          .lensOverlayStateNotifier lensOverlayDidDisappear];
}

- (void)lensOverlayContainerPresenterDidCompletePresentation:
            (LensOverlayContainerPresenter*)containerPresenter
                                                    animated:(BOOL)animated {
  // The auxiliary window should be retained until the container is confirmed
  // presented to avoid visual flickering when swapping back the main window.
  if (_associatedTabHelper) {
    _associatedTabHelper->ReleaseSnapshotAuxiliaryWindows();
  }

  // In some situations this coordinator shouldn't do anything because it's
  // already being torn down. Just do minimal clean up and return.
  if (self.suspended) {
    return;
  }

  [self refreshVisibleAreaBottomConstraint];

  if (!lens::IsLVFEntrypoint(_entrypoint)) {
    PrefService* local_state = GetApplicationContext()->GetLocalState();
    local_state->SetTime(prefs::kLensOverlayLastPresented, base::Time::Now());
  }

  [self indicateLensOverlayVisible:YES];

  if (self.shouldShowConsentFlow) {
    if (self.isResultsBottomSheetCreated) {
      [self stopResultPage];
    }
    [self presentConsentFlow];
  } else {
    // Start the selection UI only when the container is presented. This avoids
    // results being reported before the container is fully shown.
    [_selectionViewController start];

    if (self.isResultsBottomSheetCreated) {
      [self buildResultsBottomSheetPresentation];
      [self showResultsPageAnimated:animated];
    } else if (_selectionViewController.translateFilterActive) {
      [self startResultPage];
      [_resultsPagePresenter
          showInfoMessage:LensOverlayBottomSheetInfoMessageType::
                              kImageTranslatedIndication];
    } else if (lens::IsLVFEntrypoint(_entrypoint)) {
      // As autoselection is enabled for LVF, pre-emptively start the results
      // page for potential results.
      [self startResultPage];
    } else {
      [self scheduleTooltipHintDisplayIfNecessary];
    }
  }

  // If the results bottom sheet hasn't been created yet, dismiss the
  // restoration window. Otherwise, keep the restoration window until the
  // results bottom sheet is presented.
  if (!self.isResultsBottomSheetCreated) {
    [self dismissRestorationWindow];
  }
}

- (void)lensOverlayContainerPresenterDidReadjustPresentation:
    (LensOverlayContainerPresenter*)containerPresenter {
  [self refreshVisibleAreaBottomConstraint];

  if (UseCustomLensOverlayBottomSheet() && IsChromeNextIaEnabled() &&
      _resultsPagePresenter.isResultPageVisible) {
    // When the bottom sheet is embedded in the container, we need to collapse
    // the toolbar.
    BOOL usesBottomSheet =
        lens::ResultPagePresentationFor(self.baseViewController) ==
        lens::ResultPagePresentationType::kEdgeAttachedBottomSheet;
    if (usesBottomSheet) {
      [self enterFullscreen];
    } else {
      [self exitFullscreenAnimated:NO];
    }
  }

  [_resultsPagePresenter readjustPresentationIfNeeded];
  [self.browser->GetSceneState()
          .lensOverlayStateNotifier lensOverlayDidReadjustPresentation];
}

- (NSDirectionalEdgeInsets)lensOverlayContainerPresenterInsetsForPresentation:
    (LensOverlayContainerPresenter*)containerPresenter {
  return self.presentationEnvironment.presentationInsetsForLensOverlay;
}

#pragma mark - LensOverlayResultsPagePresenterDelegate

- (void)lensOverlayResultsPagePresenterWillInitiateGestureDrivenDismiss:
    (LensOverlayResultsPagePresenter*)presenter {
  [self destroyLensUI:YES
               reason:lens::LensOverlayDismissalSource::kBottomSheetDismissed];
}

- (void)lensOverlayResultsPagePresenter:
            (id<LensOverlayResultsPagePresenting>)presenter
    animateAttachedUIDismissWithCompletion:(ProceduralBlock)completion {
  [self animateSelectionUIExitWithCompletion:completion];
}

- (void)lensOverlayResultsPagePresenter:
            (LensOverlayResultsPagePresenter*)presenter
                didUpdateDimensionState:(SheetDimensionState)state {
  if (_associatedTabHelper) {
    _associatedTabHelper->RecordSheetDimensionState(state);
  }

  switch (state) {
    case SheetDimensionState::kHidden:
      [self destroyLensUI:YES
                   reason:lens::LensOverlayDismissalSource::
                              kBottomSheetDismissed];
      break;
    case SheetDimensionState::kLarge:
      [_selectionViewController disableFlyoutMenu:YES];
      break;
    case SheetDimensionState::kConsent:
      break;
    default:
      [_selectionViewController disableFlyoutMenu:NO];
      [_mediator defocusOmnibox];
      break;
  }
}

- (void)lensOverlayResultsPagePresenter:
            (LensOverlayResultsPagePresenter*)presenter
          updateVerticalOcclusionOffset:(CGFloat)offsetNeeded {
  CGFloat topOffset =
      kTopHeaderPadding + _containerViewController.view.safeAreaInsets.top;
  [_selectionViewController
      setOcclusionInsets:UIEdgeInsetsMake(topOffset, 0, offsetNeeded, 0)
              reposition:YES
                animated:YES];
}

- (void)lensOverlayResultsPagePresenter:
            (id<LensOverlayResultsPagePresenting>)presenter
        updateHorizontalOcclusionOffset:(CGFloat)horizontalOffset {
  // The top and bottom insets are set to zero when the side panel is
  // displayed since there is no Chrome UI intersecting the lens overlay.
  // The horizontal inset is just used as layout padding.
  UIEdgeInsets horizontalOcclusionInsets =
      UIEdgeInsetsMake(0, horizontalOffset, 0, horizontalOffset);
  [_selectionViewController setOcclusionInsets:horizontalOcclusionInsets
                                    reposition:YES
                                      animated:YES];
}

- (void)lensOverlayResultsPagePresenter:
            (id<LensOverlayResultsPagePresenting>)presenter
        didAdjustVisibleAreaLayoutGuide:(UILayoutGuide*)visibleAreaLayoutGuide {
  BOOL shouldTrackResultsSheet = ![self usesSidePanelPresentation] &&
                                 [self isResultsBottomSheetCreated] &&
                                 visibleAreaLayoutGuide != nil;
  NSLayoutYAxisAnchor* targetAnchor =
      shouldTrackResultsSheet ? visibleAreaLayoutGuide.bottomAnchor
                              : [self defaultVisibleAreaBottomAnchor];
  [self updateBottomVisibleAreaConstraintWithAnchor:targetAnchor];
}

- (void)lensOverlayResultsPagePresenter:
            (id<LensOverlayResultsPagePresenting>)presenter
                shouldZoomImageToCenter:(UIEdgeInsets)edgeInsets {
  [_selectionViewController zoomImageToCenter:edgeInsets];
}

#pragma mark - LensOverlayMediatorDelegate

- (void)lensOverlayMediatorDidOpenOverlayMenu:(LensOverlayMediator*)mediator {
  // Capture the viewport snapshot before potential
  // navigation (e.g., user taps the "Learn More" button) to preserve the
  // current state.
  if (_associatedTabHelper) {
    _associatedTabHelper->RecordViewportSnapshot();
  }
  [_metricsRecorder recordOverflowMenuOpened];
}

- (void)lensOverlayMediatorOpenURLInNewTabRequested:(GURL)URL {
  // Take a snapshot of the current tab before opening the URL in a new tab.
  // A side effect of opening a new tab is that the snapshot storage associated
  // to the current web state is updated. This snapshot would not include the
  // bottom sheet in the view hierarchy. Refrain from commiting it to
  // the storage until the web state is marked hidden, as by that point all
  // other updates should be issued.
  if (_associatedTabHelper) {
    _associatedTabHelper->RecordViewportSnapshot();
    _associatedTabHelper->RecordSheetDimensionState(
        _resultsPagePresenter.sheetDimension);
  }
  if (IsLensOverlaySameTabNavigationEnabled(self.profile->GetPrefs())) {
    [self openURLInSameTab:URL];
  } else {
    [self openURLInNewTab:URL];
    [self showRestorationWindowIfNeeded];
  }
}

- (void)lensOverlayMediatorDidFailDetectingTranslatableText {
  [self startResultPage];
  [_resultsPagePresenter showInfoMessage:LensOverlayBottomSheetInfoMessageType::
                                             kNoTranslatableTextWarning];
}

- (void)prepareLensUIForBackgroundTabChange {
  if (!_associatedTabHelper || !self.isUICreated) {
    return;
  }

  _associatedTabHelper->RecordViewportSnapshot();
  _associatedTabHelper->RecordSheetDimensionState(
      _resultsPagePresenter.sheetDimension);
  _associatedTabHelper->UpdateSnapshotStorage();
}

#pragma mark - LensOverlayTabChangeAudience

- (void)backgroundTabWillBecomeActive {
  [self prepareLensUIForBackgroundTabChange];
}

#pragma mark - LensOverlayResultConsumer

// This coordinator acts as a proxy consumer to the result consumer to implement
// lazy initialization of the result UI.
- (void)loadResultsURL:(GURL)url
           httpHeaders:(NSDictionary<NSString*, NSString*>*)httpHeaders {
  [_metricsRecorder
      recordResultLoadedWithTextSelection:_mediator.currentLensResult
                                              .isTextSelection];
  [self startResultPage];
  [_resultMediator loadResultsURL:url httpHeaders:httpHeaders];
}

- (void)handleSearchRequestStarted {
  [_resultMediator handleSearchRequestStarted];
}

- (void)handleSearchRequestErrored {
  if (_resultMediator) {
    [_resultMediator handleSearchRequestErrored];
  } else {
    [_networkIssuePresenter showNoInternetAlert];
  }
}

- (void)handleSlowRequestHasStarted {
  [self startResultPage];
  [_resultMediator handleSlowRequestHasStarted];
}

#pragma mark - LensOverlayConsentViewControllerDelegate

- (void)didTapPrimaryActionButton {
  self.profile->GetPrefs()->SetBoolean(prefs::kLensOverlayConditionsAccepted,
                                       true);
  _consentViewController = nil;
  [_metricsRecorder recordPermissionsAccepted];

  __weak __typeof(self) weakSelf = self;
  [_lensOverlayConsentPresenter
      dismissConsentViewControllerAnimated:YES
                                completion:^{
                                  [weakSelf
                                      handleConsentViewControllerDismissed];
                                }];
}

- (void)didTapSecondaryActionButton {
  [_metricsRecorder recordPermissionsDenied];
  [self destroyLensUI:YES
               reason:lens::LensOverlayDismissalSource::kLensPermissionsDenied];
}

- (void)didPressLearnMore {
  [_metricsRecorder recordPermissionsLinkOpen];
  [self openURLInNewTab:GURL(kLearnMoreLensURL)];
}

- (void)didRequestSearchWithCamera {
  [_metricsRecorder recordSearchWithCameraTapped];
  __weak __typeof(self) weakSelf = self;
  __weak id<LensCommands> weakLensHandler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(), LensCommands);
  [self
      hideLensUI:YES
      completion:^{
        OpenLensInputSelectionCommand* command =
            [[OpenLensInputSelectionCommand alloc]
                    initWithEntryPoint:LensEntrypoint::LensOverlayLvfEscapeHatch
                     presentationStyle:LensInputSelectionPresentationStyle::
                                           SlideFromRight
                presentationCompletion:^{
                  [weakSelf destroyLensUI:NO
                                   reason:lens::LensOverlayDismissalSource::
                                              kSearchWithCameraRequested];
                }];

        [weakLensHandler openLensInputSelection:command];
      }];
}

- (BOOL)shouldShowTooltipHint {
  if (self.suspended || ![self shouldShowEscapeHatch]) {
    return NO;
  }

  if (_entrypoint != LensOverlayEntrypoint::kLocationBar) {
    return NO;
  }

  ProfileIOS* profile = self.profile;
  if (!profile) {
    return NO;
  }

  feature_engagement::Tracker* engagementTracker =
      feature_engagement::TrackerFactory::GetForProfile(profile);
  if (!engagementTracker) {
    return NO;
  }

  return engagementTracker->ShouldTriggerHelpUI(
      feature_engagement::kIPHiOSLensOverlayEscapeHatchTipFeature);
}

- (void)didShowTooltipHint {
  if (self.suspended) {
    return;
  }

  ProfileIOS* profile = self.profile;
  if (!profile) {
    return;
  }

  feature_engagement::Tracker* engagementTracker =
      feature_engagement::TrackerFactory::GetForProfile(profile);
  if (!engagementTracker) {
    return;
  }

  engagementTracker->Dismissed(
      feature_engagement::kIPHiOSLensOverlayEscapeHatchTipFeature);
}

- (void)scheduleTooltipHintDisplayIfNecessary {
  if (self.suspended || ![self shouldShowTooltipHint]) {
    return;
  }

  __weak __typeof(self) weakSelf = self;
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, base::BindOnce(^{
        [weakSelf onTooltipScheduledDisplayDelayElapsed];
      }),
      kSearchWithCameraTooltipHintDelay);
}

- (void)onTooltipScheduledDisplayDelayElapsed {
  if (self.suspended) {
    return;
  }

  BOOL hadInteraction = self.isResultsBottomSheetCreated;
  if (!hadInteraction) {
    [_selectionViewController requestShowOverflowMenuTooltip];
    [self didShowTooltipHint];
  }
}

#pragma mark - LensOverlayConsentPresenterDelegate

- (void)requestDismissalOfConsentDialog:
    (LensOverlayConsentPresenter*)presenter {
  [self destroyLensUI:YES
               reason:lens::LensOverlayDismissalSource::kBottomSheetDismissed];
}

- (void)lensOverlayConsentPresenterWillShowConsent:
    (LensOverlayConsentPresenter*)presented {
  if (IsRegularXRegularSizeClass(self.baseViewController)) {
    [_containerPresenter setContainerHidden:YES animated:NO];
  }
}

- (void)lensOverlayConsentPresenterWillDismissConsent:
    (LensOverlayConsentPresenter*)presented {
  [_containerPresenter setContainerHidden:NO animated:YES];
}

#pragma mark - LensOverlayOverflowMenuDelegate

- (void)openActionURL:(GURL)URL {
  [self openURLInSameTab:URL];
}

#pragma mark - private

// Temporarily disables the infobar banners that might overlap the Lens UI
// during it's presentation.
- (void)setInfobarBannerOverlaysEnabled:(BOOL)enabled {
  OverlayPresentationContext* infobarBannerContext =
      OverlayPresentationContext::FromBrowser(self.browser,
                                              OverlayModality::kInfobarBanner);
  if (infobarBannerContext) {
    infobarBannerContext->SetUIDisabled(!enabled);
  }
}

// Prepares the lens overlay for display from the given entrypoint.
- (BOOL)prepareOverlayWithEntrypoint:(LensOverlayEntrypoint)entrypoint {
  if (self.exiting) {
    return NO;
  }

  if (self.isUICreated) {
    // The UI is probably associated with the non-active tab. Destroy it with no
    // animation.
    [self destroyLensUI:NO
                 reason:lens::LensOverlayDismissalSource::kNewLensInvocation];
  }

  [self monitorMemoryWarnings:YES];
  _entrypoint = entrypoint;

  LensOverlayTabHelper* tabHelper = [self tabHelperForActiveWebState];
  if (!tabHelper) {
    return NO;
  }
  _associatedTabHelper = tabHelper->GetWeakPtr();

  _metricsRecorder = [[LensOverlayMetricsRecorder alloc]
      initWithEntrypoint:entrypoint
      associatedWebState:_associatedTabHelper->GetWebState()];

  // The instance that creates the Lens UI designates itself as the command
  // handler for the associated tab.
  _associatedTabHelper->SetLensOverlayCommandsHandler(self);
  _associatedTabHelper->SetLensOverlayUIAttachedAndAlive(true);

  [self.browser->GetSceneState()
          .lensOverlayStateNotifier lensOverlayDidPrepare];
  return YES;
}

// Opens a given URL in a new tab.
- (void)openURLInNewTab:(GURL)URL {
  OpenNewTabCommand* command =
      [[OpenNewTabCommand alloc] initWithURL:URL
                                    referrer:web::Referrer()
                                 inIncognito:self.isOffTheRecord
                                inBackground:NO
                                    appendTo:OpenPosition::kLastTab];

  [HandlerForProtocol(self.browser->GetCommandDispatcher(), SceneCommands)
      openURLInNewTab:command];
}

// Navigates to a URL in the same tab with an animation.
- (void)openURLInSameTab:(GURL)URL {
  CommandDispatcher* dispatcher = self.browser->GetCommandDispatcher();
  id<PageSideSwipeCommands> pageSideSwipeHandler =
      HandlerForProtocol(dispatcher, PageSideSwipeCommands);

  /// Record a snapshot of the current viewport before navigating to the URL.
  if (_associatedTabHelper) {
    _associatedTabHelper->RecordViewportSnapshot();
  }

  UIImage* viewportSnapshot =
      _associatedTabHelper ? _associatedTabHelper->GetViewportSnapshot() : nil;

  [pageSideSwipeHandler
      prepareForSlideInDirection:UseRTLLayout()
                                     ? UISwipeGestureRecognizerDirectionRight
                                     : UISwipeGestureRecognizerDirectionLeft
                   snapshotImage:viewportSnapshot];

  __weak id<PageSideSwipeCommands> weakPageSideSwipeHandler =
      pageSideSwipeHandler;

  [self hideLensUI:NO
        completion:^{
          [weakPageSideSwipeHandler slideToCenterAnimated];
        }];

  UrlLoadingBrowserAgent::FromBrowser(self.browser)
      ->LoadURLForQuery(base::SysUTF8ToNSString(URL.spec()));
}

// Returns whether or not the consent dialog should be shown.
- (BOOL)shouldShowConsentFlow {
  // The Level Up feature always wants to show the consent/user education
  // dialog, as the point is to educate users.
  if (_entrypoint == LensOverlayEntrypoint::kLevelUp) {
    return YES;
  }
  if (!lens::EntrypointRequiresUserConsent(_entrypoint)) {
    return NO;
  }

  return !self.termsOfServiceAccepted;
}

// Return whether or not the terms of service has been accepted.
- (BOOL)termsOfServiceAccepted {
  if (!self.browser || !self.profile || !self.profile->GetPrefs()) {
    return NO;
  }

  return self.profile->GetPrefs()->GetBoolean(
      prefs::kLensOverlayConditionsAccepted);
}

// Asserts that the terms of service has been accepted.
- (void)checkTermsOfServiceIfNeeded {
  if (!lens::EntrypointRequiresUserConsent(_entrypoint)) {
    return;
  }

  CHECK(self.termsOfServiceAccepted);
}

// Creates and displays the results bottom sheet.
- (void)startResultPage {
  if (_resultMediator) {
    return;
  }

  Browser* browser = self.browser;
  ProfileIOS* profile = browser->GetProfile();

  web::WebState::CreateParams params = web::WebState::CreateParams(profile);
  web::WebStateDelegate* browserWebStateDelegate =
      WebStateDelegateBrowserAgent::FromBrowser(browser);
  _resultMediator = [[LensResultPageMediator alloc]
       initWithWebStateParams:params
      browserWebStateDelegate:browserWebStateDelegate
                 webStateList:browser->GetWebStateList()
                  isIncognito:profile->IsOffTheRecord()];
  _resultMediator.sceneHandler =
      HandlerForProtocol(browser->GetCommandDispatcher(), SceneCommands);
  _resultMediator.snackbarHandler =
      HandlerForProtocol(browser->GetCommandDispatcher(), SnackbarCommands);
  _resultMediator.errorHandler = _networkIssuePresenter;
  _resultMediator.delegate = _mediator;
  _resultMediator.tabChangeAudience = self;
  _mediator.resultConsumer = _resultMediator;

  _resultViewController = [[LensResultPageViewController alloc] init];
  _resultViewController.mutator = _resultMediator;
  _resultViewController.toolbarMutator = _mediator;

  _resultContextMenuProvider = [[ContextMenuConfigurationProvider alloc]
         initWithBrowser:browser
      baseViewController:_resultViewController
            baseWebState:_resultMediator.webState
           isLensOverlay:YES];
  _resultContextMenuProvider.delegate = _resultMediator;

  _resultMediator.consumer = _resultViewController;
  _resultMediator.webViewContainer = _resultViewController.webViewContainer;
  _resultMediator.contextMenuProvider = _resultContextMenuProvider;

  [self buildResultsBottomSheetPresentation];

  BOOL isStateRestoration = NO;
  if (_associatedTabHelper) {
    SheetDimensionState restoredSheetState =
        _associatedTabHelper->GetRecordedSheetDimensionState();
    isStateRestoration = restoredSheetState != SheetDimensionState::kHidden;
  }
  [self showResultsPageAnimated:!isStateRestoration];

  auto omniboxClient = std::make_unique<LensOmniboxClient>(
      profile, feature_engagement::TrackerFactory::GetForProfile(profile),
      /*web_provider=*/_resultMediator,
      /*omnibox_delegate=*/_mediator);
  _mediator.omniboxClient = omniboxClient.get();

  _omniboxCoordinator = [[OmniboxCoordinator alloc]
      initWithBaseViewController:nil
                         browser:browser
                   omniboxClient:std::move(omniboxClient)
             presentationContext:OmniboxPresentationContext::kLensOverlay];

  _omniboxCoordinator.presenterDelegate = _resultViewController;
  _omniboxCoordinator.searchOnlyUI = YES;
  [_omniboxCoordinator start];

  [_omniboxCoordinator.managedViewController
      willMoveToParentViewController:_resultViewController];
  [_resultViewController
      addChildViewController:_omniboxCoordinator.managedViewController];
  [_resultViewController setEditView:_omniboxCoordinator.editView];
  [_omniboxCoordinator.managedViewController
      didMoveToParentViewController:_resultViewController];

  [_omniboxCoordinator updateOmniboxState];

  _mediator.omniboxCoordinator = _omniboxCoordinator;
  _mediator.toolbarConsumer = _resultViewController;
  _omniboxCoordinator.focusDelegate = _mediator;
}

// Exits the fullscreen state.
- (void)exitFullscreenAnimated:(BOOL)animated {
  Browser* browser = self.browser;
  if (!browser) {
    return;
  }

  if (IsFullscreenRefactoringEnabled()) {
    id<FullscreenCommands> fullscreenHandler =
        HandlerForProtocol(browser->GetCommandDispatcher(), FullscreenCommands);
    [fullscreenHandler
        exitFullscreenWithTrigger:FullscreenModeTransitionTrigger::kForcedByCode
                         animated:animated];
  } else {
    FullscreenController* fullscreenController =
        FullscreenController::FromBrowser(browser);

    if (animated) {
      fullscreenController->ExitFullscreen(
          FullscreenModeTransitionTrigger::kForcedByCode);
    } else {
      fullscreenController->ExitFullscreenWithoutAnimation();
    }
  }
}

// Enters the fullscreen state.
- (void)enterFullscreen {
  CHECK(IsFullscreenRefactoringEnabled());
  Browser* browser = self.browser;
  if (!browser) {
    return;
  }
  // TODO(crbug.com/500414020): Force fullscreen with
  // `ForceFullscreenFeature::kLensOverlay` instead of simply entering it.
  id<FullscreenCommands> fullscreenHandler =
      HandlerForProtocol(browser->GetCommandDispatcher(), FullscreenCommands);
  [fullscreenHandler enterFullscreenWithTrigger:
                         FullscreenModeTransitionTrigger::kForcedByLensOverlay
                                       animated:YES];
}

// Ends the lifecycle of the presented result bottom sheet.
- (void)stopResultPage {
  [_resultContextMenuProvider stop];
  _resultContextMenuProvider = nil;
  // The results view controller is still internally retained for the duration
  // of the animation.
  [_resultsPagePresenter dismissResultsPageAnimated:YES completion:nil];
  _resultViewController = nil;
  [_resultMediator disconnect];
  _resultMediator = nil;
  _mediator.resultConsumer = self;
  _mediator.omniboxClient = nil;
  [_omniboxCoordinator stop];
  _omniboxCoordinator = nil;
  [self refreshVisibleAreaBottomConstraint];
}

// Indicates whether the UI has been created.
- (BOOL)isUICreated {
  return _containerViewController != nil;
}

- (BOOL)isSuspended {
  return self.stopped || self.exiting;
}

- (BOOL)isResultsBottomSheetCreated {
  return _resultViewController != nil;
}

- (BOOL)shouldShowEscapeHatch {
  if (!self.browser) {
    return NO;
  }
  return IsLVFEscapeHatchEnabled(self.profile->GetPrefs()) &&
         !lens::IsLVFEntrypoint(_entrypoint) &&
         !lens::IsImageContextMenuEntrypoint(_entrypoint);
}

// Invokes all the completions that are meant to run once the overlay is
// destroyed.
- (void)notifyDestroyCompleted {
  NSMutableArray<ProceduralBlock>* blocks = _runOnDestroy;
  _runOnDestroy = [[NSMutableArray alloc] init];

  for (ProceduralBlock block in blocks) {
    block();
  }
}

// The tab helper for the active web state.
- (LensOverlayTabHelper*)tabHelperForActiveWebState {
  if (!self.browser || !self.browser->GetWebStateList() ||
      !self.browser->GetWebStateList()->GetActiveWebState()) {
    return nullptr;
  }

  web::WebState* activeWebState =
      self.browser->GetWebStateList()->GetActiveWebState();
  LensOverlayTabHelper* tabHelper =
      LensOverlayTabHelper::FromWebState(activeWebState);

  CHECK(tabHelper);

  return tabHelper;
}

// Sets up the necessary utilities for turning on fullscreen as well as
// capturing a snapshot of the base window.
- (BOOL)prepareSnapshotCapturingInfrastructure {
  Browser* browser = self.browser;
  if (!browser) {
    return NO;
  }

  web::WebState* activeWebState =
      browser->GetWebStateList()->GetActiveWebState();

  UIWindow* sceneWindow = browser->GetSceneState().window;
  if (!sceneWindow || !_associatedTabHelper || !activeWebState) {
    return NO;
  }

  FullscreenController* fullscreenController =
      IsFullscreenRefactoringEnabled()
          ? nullptr
          : FullscreenController::FromBrowser(browser);

  FullscreenBrowserAgent* fullscreenAgent =
      IsFullscreenRefactoringEnabled()
          ? FullscreenBrowserAgent::FromBrowser(browser)
          : nullptr;

  id<FullscreenCommands> fullscreenHandler =
      IsFullscreenRefactoringEnabled()
          ? HandlerForProtocol(browser->GetCommandDispatcher(),
                               FullscreenCommands)
          : nil;

  _associatedTabHelper->SetSnapshotController(
      std::make_unique<LensOverlaySnapshotController>(
          SnapshotTabHelper::FromWebState(activeWebState), fullscreenController,
          fullscreenAgent, fullscreenHandler, sceneWindow,
          IsCurrentLayoutBottomOmnibox(browser)));

  return YES;
}

// Captures a screenshot of the active web state.
- (void)captureSnapshotWithCompletion:(void (^)(UIImage*))completion {
  BOOL success = [self prepareSnapshotCapturingInfrastructure];
  if (!success) {
    if (completion) {
      completion(nil);
    }

    return;
  }

  _associatedTabHelper->CaptureFullscreenSnapshot(base::BindOnce(completion));
}

// Creates `visibleAreaLayoutGuide` and pins its top and horizontal edges.
- (void)createVisibleAreaLayoutGuideIfNeeded {
  if (!_containerViewController || !_selectionViewController ||
      _selectionViewController.visibleAreaLayoutGuide) {
    return;
  }

  UILayoutGuide* visibleAreaLayoutGuide = [[UILayoutGuide alloc] init];
  [_selectionViewController.view addLayoutGuide:visibleAreaLayoutGuide];
  _selectionViewController.visibleAreaLayoutGuide = visibleAreaLayoutGuide;

  AddSameConstraintsToSides(visibleAreaLayoutGuide,
                            _selectionViewController.view,
                            LayoutSides::kTop | LayoutSides::kHorizontal);
}

// Returns YES if the results page is displayed in a side panel.
- (BOOL)usesSidePanelPresentation {
  return lens::ResultPagePresentationFor(self.baseViewController) ==
         lens::ResultPagePresentationType::kSidePanel;
}

// Returns YES if the overlay is hosted in the browser with a bottom App Bar.
- (BOOL)canSnapVisibleAreaToAppBar {
  if (!IsChromeNextIaEnabled() || !IsFullscreenRefactoringEnabled() ||
      !self.browser) {
    return NO;
  }
  // Skip App Bar anchoring when hosted outside `self.baseViewController` (e.g.
  // `kFREPromo` or modal LVF).
  return self.browser->GetSceneState().layoutState.appBarPosition ==
             AppBarPosition::kBottom &&
         _selectionViewController.view.window != nil &&
         _containerViewController.parentViewController ==
             self.baseViewController &&
         ![self usesSidePanelPresentation];
}

// Returns the bottom App Bar's top anchor if it overlaps the overlay, or the
// selection view's bottom anchor otherwise.
- (NSLayoutYAxisAnchor*)defaultVisibleAreaBottomAnchor {
  UIView* selectionView = _selectionViewController.view;
  Browser* browser = self.browser;
  if (!browser || ![self canSnapVisibleAreaToAppBar]) {
    return selectionView.bottomAnchor;
  }

  UIView* appBarView = [LayoutGuideCenterForBrowser(browser)
      referencedViewUnderName:kAppBarGuide];
  // Require a shared window to avoid an Auto Layout common-ancestor crash.
  if (appBarView && appBarView.window == selectionView.window) {
    return appBarView.topAnchor;
  }
  return selectionView.bottomAnchor;
}

// Anchors `visibleAreaLayoutGuide`'s bottom to `bottomAnchor` if changed.
- (void)updateBottomVisibleAreaConstraintWithAnchor:
    (NSLayoutYAxisAnchor*)bottomAnchor {
  [self createVisibleAreaLayoutGuideIfNeeded];
  UILayoutGuide* visibleAreaGuide =
      _selectionViewController.visibleAreaLayoutGuide;
  if (!visibleAreaGuide || !bottomAnchor) {
    return;
  }

  BOOL alreadyAnchored =
      _bottomVisibleAreaConstraint.active &&
      [_bottomVisibleAreaConstraint.secondAnchor isEqual:bottomAnchor];
  if (alreadyAnchored) {
    return;
  }

  _bottomVisibleAreaConstraint.active = NO;
  _bottomVisibleAreaConstraint =
      [visibleAreaGuide.bottomAnchor constraintEqualToAnchor:bottomAnchor];
  _bottomVisibleAreaConstraint.active = YES;
}

// Updates `_bottomVisibleAreaConstraint` to the default anchor when no results
// bottom sheet is active.
- (void)refreshVisibleAreaBottomConstraint {
  if (self.suspended) {
    return;
  }

  BOOL needsRefresh = [self usesSidePanelPresentation] ||
                      ![self isResultsBottomSheetCreated] ||
                      !_bottomVisibleAreaConstraint.active;
  if (!needsRefresh) {
    return;
  }

  [self updateBottomVisibleAreaConstraintWithAnchor:
            [self defaultVisibleAreaBottomAnchor]];
}

#pragma mark - Low memory warning

// Whether to monitor low memory warnings.
- (void)monitorMemoryWarnings:(BOOL)shouldMonitor {
  if (shouldMonitor) {
    [[NSNotificationCenter defaultCenter]
        addObserver:self
           selector:@selector(lowMemoryWarningReceived)
               name:UIApplicationDidReceiveMemoryWarningNotification
             object:nil];
  } else {
    [[NSNotificationCenter defaultCenter]
        removeObserver:self
                  name:UIApplicationDidReceiveMemoryWarningNotification
                object:nil];
  }
}

// Handles a low memory warning.
- (void)lowMemoryWarningReceived {
  // Preserve the UI if it's currently visible to the user.
  if ([self isLensOverlayVisible]) {
    return;
  }

  [self destroyLensUI:NO reason:lens::LensOverlayDismissalSource::kLowMemory];
}

// Whether the image should be repositioned when exiting.
- (BOOL)shouldResetSelectionToInitialPositionOnExit {
  // LVF camera capture always resets to initial position.
  BOOL isCameraCapture =
      _entrypoint == LensOverlayEntrypoint::kLVFCameraCapture;
  if (isCameraCapture) {
    return YES;
  }

  // User provided images should not cause a reset.
  BOOL isUserProvidedLVFImage =
      _entrypoint == LensOverlayEntrypoint::kSearchImageContextMenu ||
      _entrypoint == LensOverlayEntrypoint::kLVFImagePicker;
  if (isUserProvidedLVFImage) {
    return NO;
  }

  UIWindow* sceneWindow = self.browser->GetSceneState().window;
  if (!sceneWindow) {
    return NO;
  }

  // If the window was resized and the current width does not match the initial
  // snapshot width anymore, refrain from repositioning.
  CGFloat currentWindowWidth = sceneWindow.frame.size.width;
  CGFloat initialImageWidth = _selectionViewController.imageSize.width;

  // Factor in the native scale of the screen to compensate for the initial
  // rescale. This initial adjustment was necessary to meet the specifications
  // of the Lens API.
  CGFloat screenScale = sceneWindow.windowScene.screen.nativeScale;

  return currentWindowWidth * screenScale == initialImageWidth;
}

- (BOOL)isLensOverlayVisible {
  return _containerPresenter.lensOverlayVisible;
}

// Blocks user interaction with the Lens UI.
- (void)disableSelectionInteraction:(BOOL)disabled {
  _containerViewController.selectionInteractionDisabled = disabled;
  [_selectionViewController disableFlyoutMenu:disabled];
}

// Called after consent dialog was dismissed and TOS accepted.
- (void)handleConsentViewControllerDismissed {
  if (self.suspended) {
    return;
  }

  [self checkTermsOfServiceIfNeeded];
  [self disableSelectionInteraction:NO];
  [_selectionViewController setTopIconsHidden:NO];
  [_selectionViewController start];
  [_selectionViewController updateGuidanceViewVisibility:YES animated:YES];

  [self scheduleTooltipHintDisplayIfNecessary];
}

// Configures and initializes the presenter responsible for displaying the
// results bottom sheet.
- (void)buildResultsBottomSheetPresentation {
  if (_presenterFactory) {
    _resultsPagePresenter =
        _presenterFactory(_containerViewController, _resultViewController);
  } else {
    _resultsPagePresenter = [[LensOverlayResultsPagePresenter alloc]
        initWithBaseViewController:_containerViewController
          resultPageViewController:_resultViewController
                             isLVF:lens::IsLVFEntrypoint(_entrypoint)];
  }

  _resultsPagePresenter.delegate = self;
  _resultMediator.bottomSheetCommands = _resultsPagePresenter;
  _mediator.bottomSheetCommands = _resultsPagePresenter;
}

// Presents the result botom sheet.
- (void)showResultsPageAnimated:(BOOL)animated {
  if (!_associatedTabHelper) {
    return;
  }

  __weak __typeof(self) weakSelf = self;

  SheetDimensionState restoredSheetState =
      _associatedTabHelper->GetRecordedSheetDimensionState();
  BOOL maximizeSheet = restoredSheetState == SheetDimensionState::kLarge;

  // When the bottom sheet is embedded in the container, we need to collapse the
  // toolbar.
  BOOL usesBottomSheet =
      lens::ResultPagePresentationFor(self.baseViewController) ==
      lens::ResultPagePresentationType::kEdgeAttachedBottomSheet;
  if (UseCustomLensOverlayBottomSheet() && IsChromeNextIaEnabled() &&
      usesBottomSheet) {
    [self enterFullscreen];
  }

  [_resultsPagePresenter
      presentResultsPageAnimated:animated
                   maximizeSheet:maximizeSheet
                startInTranslate:_selectionViewController.translateFilterActive
                      completion:^{
                        [weakSelf resultsBottomSheetPresented];
                      }];
}

// Displays a restoration window to preserve lens overlay's visual state during
// tab changes.
- (void)showRestorationWindowIfNeeded {
  // The custom presentation does not need the restoration window as the bottom
  // sheet is contained in the container view.
  if (UseCustomLensOverlayBottomSheet()) {
    return;
  }

  // If there is a pending snapshot, show it in a separate fullscreen window to
  // ease the transition.
  UIWindow* sceneWindow = self.browser->GetSceneState().window;
  if (!_associatedTabHelper || !sceneWindow) {
    return;
  }

  // The Lens overlay is locked to portrait. Skip displaying the restoration
  // window on landscape to avoid stretching the snapshot.
  if (IsLandscape(sceneWindow) &&
      !IsLensOverlayLandscapeOrientationEnabled(self.profile->GetPrefs())) {
    return;
  }

  UIImage* viewportSnapshot = _associatedTabHelper->GetViewportSnapshot();
  // If no snapshot was stored, it means that a restoration of state is not
  // needed.
  if (!viewportSnapshot) {
    return;
  }
  _restorationWindow =
      [[UIWindow alloc] initWithWindowScene:sceneWindow.windowScene];
  _restorationWindow.rootViewController =
      [[SnapshotCoverViewController alloc] initWithImage:viewportSnapshot];
  _restorationWindow.windowLevel = sceneWindow.windowLevel + 1;
  _restorationWindow.hidden = NO;
}

// Removes the restoration window.
- (void)dismissRestorationWindow {
  _restorationWindow.hidden = YES;
  _restorationWindow = nil;
}

// Called when the results bottom sheet is presented.
- (void)resultsBottomSheetPresented {
  [self dismissRestorationWindow];
  if (_associatedTabHelper) {
    _associatedTabHelper->ClearViewportSnapshot();
  }

  CGFloat guidanceRestHeight = _resultsPagePresenter.presentedResultsPageHeight;
  [_selectionViewController setGuidanceRestHeight:guidanceRestHeight];
  [self refreshVisibleAreaBottomConstraint];
}

- (void)indicateLensOverlayVisible:(BOOL)lensOverlayVisible {
  [HandlerForProtocol(self.browser->GetCommandDispatcher(), ToolbarCommands)
      indicateLensOverlayVisible:lensOverlayVisible];
}

#pragma mark - SceneLayoutStateObserver

- (void)layoutState:(SceneLayoutState*)layoutState
    didChangeAppBarPosition:(AppBarPosition)appBarPosition {
  [self refreshVisibleAreaBottomConstraint];
}

@end
