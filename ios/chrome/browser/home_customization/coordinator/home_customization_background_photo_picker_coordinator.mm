// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/home_customization/coordinator/home_customization_background_photo_picker_coordinator.h"

#import "base/barrier_closure.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/task/bind_post_task.h"
#import "base/values.h"
#import "ios/chrome/app/tests_hook.h"
#import "ios/chrome/browser/google/model/google_logo_service_factory.h"
#import "ios/chrome/browser/home_customization/coordinator/home_customization_background_photo_framing_mediator.h"
#import "ios/chrome/browser/home_customization/model/home_background_customization_service_factory.h"
#import "ios/chrome/browser/home_customization/model/user_uploaded_image_manager_factory.h"
#import "ios/chrome/browser/home_customization/ui/home_customization_background_photo_framing_view_controller.h"
#import "ios/chrome/browser/home_customization/ui/home_customization_search_engine_logo_mediator_provider.h"
#import "ios/chrome/browser/ntp/search_engine_logo/mediator/search_engine_logo_mediator.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/grit/ios_strings.h"
#import "services/network/public/cpp/shared_url_loader_factory.h"
#import "ui/base/l10n/l10n_util_mac.h"

@interface HomeCustomizationBackgroundPhotoPickerCoordinator () <
    HomeCustomizationImageFramingViewControllerDelegate>
@end

@implementation HomeCustomizationBackgroundPhotoPickerCoordinator {
  // Strong reference to the framing view controller while it's being presented.
  HomeCustomizationImageFramingViewController* _framingViewController;
  // Mediator for handling background photo framing.
  HomeCustomizationBackgroundPhotoFramingMediator* _mediator;
}

- (void)start {
  // In tests, it's hard to control the PHPickerViewController, so bypass it.
  UIImage* imageForTest = tests_hook::GetPHPickerViewControllerImage();
  if (imageForTest) {
    [self handleSelectedImage:imageForTest];
    return;
  }
  [self presentPhotoPicker];
}

- (void)stop {
  // Dismiss the framing view controller if it's presented.
  if (_framingViewController) {
    [_framingViewController dismissViewControllerAnimated:YES completion:nil];
    _framingViewController = nil;
  }

  [super stop];
}

#pragma mark - Photo Library Picker

- (void)presentPhotoPicker {
  // Create a PHPickerConfiguration with appropriate filter options.
  PHPickerConfiguration* config = [[PHPickerConfiguration alloc] init];
  // Only allow selecting one image.
  config.selectionLimit = 1;
  config.filter = [PHPickerFilter imagesFilter];

  // Create the picker view controller.
  PHPickerViewController* pickerViewController =
      [[PHPickerViewController alloc] initWithConfiguration:config];
  pickerViewController.delegate = self;

  // Present the picker.
  [self.baseViewController presentViewController:pickerViewController
                                        animated:YES
                                      completion:nil];
}

#pragma mark - PHPickerViewControllerDelegate

- (void)picker:(PHPickerViewController*)picker
    didFinishPicking:(NSArray<PHPickerResult*>*)results {
  // User cancelled without selecting an image.
  if (results.count == 0) {
    [picker dismissViewControllerAnimated:YES completion:nil];
    [self.delegate photoPickerCoordinatorDidCancel:self];
    return;
  }

  // Use `base::BarrierClosure` to wait for both picker dismissal and image
  // loading to finish before presenting the framing view, avoiding a queued
  // UIKit presentation while the picker is still dismissing.
  __weak __typeof(self) weakSelf = self;
  __block UIImage* loadedImage = nil;
  base::RepeatingClosure barrier =
      base::BarrierClosure(2, base::BindOnce(^{
                             if (loadedImage) {
                               [weakSelf handleSelectedImage:loadedImage];
                             }
                           }));

  [picker dismissViewControllerAnimated:YES
                             completion:base::CallbackToBlock(barrier)];
  // Load the image in parallel with dismissing picker view controller above.
  PHPickerResult* result = results.firstObject;
  // `loadObjectOfClass:` calls back on a background queue, so post the result
  // to the main thread, where `loadedImage`, `barrier`, and the UI live.
  [result.itemProvider
      loadObjectOfClass:[UIImage class]
      completionHandler:base::CallbackToBlock(
                            base::BindPostTaskToCurrentDefault(base::BindOnce(
                                ^(UIImage* image, NSError* error) {
                                  loadedImage = image;
                                  barrier.Run();
                                })))];
}

#pragma mark - Private

// Handles the selected image and presents the framing view.
- (void)handleSelectedImage:(UIImage*)image {
  if (!_mediator) {
    HomeBackgroundCustomizationService* backgroundService =
        HomeBackgroundCustomizationServiceFactory::GetForProfile(self.profile);
    UserUploadedImageManager* userUploadedImageManager =
        UserUploadedImageManagerFactory::GetForProfile(self.profile);
    _mediator = [[HomeCustomizationBackgroundPhotoFramingMediator alloc]
        initWithUserUploadedImageManager:userUploadedImageManager
                       backgroundService:backgroundService];
  }

  // Create the framing view controller.
  _framingViewController =
      [[HomeCustomizationImageFramingViewController alloc] initWithImage:image];

  _framingViewController.mutator = _mediator;
  _framingViewController.delegate = self;
  _framingViewController.searchEngineLogoMediatorProvider =
      self.searchEngineLogoMediatorProvider;

  _framingViewController.modalPresentationStyle =
      UIModalPresentationOverFullScreen;
  _framingViewController.modalTransitionStyle =
      UIModalTransitionStyleCrossDissolve;

  // Present the framing interface.
  [self.baseViewController presentViewController:_framingViewController
                                        animated:YES
                                      completion:nil];
}

#pragma mark - HomeCustomizationImageFramingViewControllerDelegate

- (void)imageFramingViewControllerDidCancel:
    (HomeCustomizationImageFramingViewController*)controller {
  // Dismiss the framing view controller.
  __weak __typeof(self) weakSelf = self;
  [_mediator discardBackground];
  [controller
      dismissViewControllerAnimated:YES
                         completion:^{
                           // Notify delegate of cancellation.
                           [weakSelf.delegate
                               photoPickerCoordinatorDidCancel:weakSelf];
                         }];

  _framingViewController = nil;
}

- (void)imageFramingViewControllerDidSucceed:
    (HomeCustomizationImageFramingViewController*)controller {
  [self.delegate photoPickerCoordinatorDidFinish:self];
}

@end
