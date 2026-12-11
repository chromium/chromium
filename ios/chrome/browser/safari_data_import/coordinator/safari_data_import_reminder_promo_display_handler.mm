// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/safari_data_import/coordinator/safari_data_import_reminder_promo_display_handler.h"

#import "base/check.h"
#import "base/memory/weak_ptr.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/promo_config.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager.h"
#import "ios/chrome/browser/safari_data_import/public/safari_data_import_entry_point.h"
#import "ios/chrome/browser/safari_data_import/public/safari_data_import_ui_handler.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"

@interface SafariDataImportReminderPromoDisplayHandler () <
    SafariDataImportUIHandler>

@end

@implementation SafariDataImportReminderPromoDisplayHandler {
  // Handler for scene commands.
  __weak id<SceneCommands> _sceneHandler;
  // Promos Manager used to report the dismissal of the reminder promo.
  base::WeakPtr<PromosManager> _promosManager;
}

- (instancetype)initWithSceneHandler:(id<SceneCommands>)sceneHandler
                       promosManager:(PromosManager*)promosManager {
  self = [super init];
  if (self) {
    CHECK(sceneHandler);
    CHECK(promosManager);
    _sceneHandler = sceneHandler;
    _promosManager = promosManager->AsWeakPtr();
  }
  return self;
}

#pragma mark - StandardPromoDisplayHandler

- (void)handleDisplay {
  // The scene handler outlives `PromosManagerCoordinator`, which clears its
  // display handlers in `-stop`.
  CHECK(_sceneHandler);
  [_sceneHandler displaySafariDataImportFromEntryPoint:
                     SafariDataImportEntryPoint::kReminder
                                         withUIHandler:self];
}

#pragma mark - PromoProtocol

- (PromoConfig)config {
  return PromoConfig(promos_manager::Promo::SafariImportRemindMeLater,
                     feature_engagement::kIPHiOSSafariImportFeature);
}

#pragma mark - SafariDataImportUIHandler

- (void)safariDataImportDidDismiss {
  // This handler may outlive `PromosManager` if retained by an in-flight view
  // dismissal completion block, or another window may have displayed a promo
  // since this one was released.
  if (_promosManager && _promosManager->CurrentPromo() ==
                            promos_manager::Promo::SafariImportRemindMeLater) {
    _promosManager->PromoWasDismissed();
  }
}

@end
