// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/whats_new/coordinator/whats_new_mediator.h"

#import "base/memory/raw_ptr.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/user_metrics.h"
#import "base/notreached.h"
#import "base/strings/strcat.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/lens/ui_bundled/lens_entrypoint.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager.h"
#import "ios/chrome/browser/shared/coordinator/utils/credential_provider_settings_utils.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/public/commands/lens_commands.h"
#import "ios/chrome/browser/shared/public/commands/open_lens_input_selection_command.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/whats_new_commands.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/chrome/browser/whats_new/coordinator/whats_new_util.h"
#import "ios/chrome/browser/whats_new/ui/data_source/whats_new_data_source.h"
#import "ios/chrome/browser/whats_new/ui/whats_new_mediator_consumer.h"
#import "url/gurl.h"

namespace {

// Opens a new tab with the given URL and transition type using
// `url_loading_agent`.
void OpenNewTabWithUrl(UrlLoadingBrowserAgent* url_loading_agent,
                       const GURL& url,
                       ui::PageTransition transition_type) {
  UrlLoadParams params = UrlLoadParams::InNewTab(url);
  params.web_params.transition_type = transition_type;
  url_loading_agent->Load(params);
}

}  // namespace

@interface WhatsNewMediator ()
@end

// The mediator to display What's New data.
@implementation WhatsNewMediator {
  raw_ptr<UrlLoadingBrowserAgent> _urlLoadingAgent;
  raw_ptr<PromosManager> _promosManager;
}

#pragma mark - Public

- (void)disconnect {
  PromosManager* promosManager = self.promosManager;
  // `promosManager` is only set when What's New is displayed as a promo by the
  // Promos Manager. Guard against `CurrentPromo()` in case the promo was
  // already released and another window displayed a promo since.
  if (promosManager &&
      promosManager->CurrentPromo() == promos_manager::Promo::WhatsNew) {
    promosManager->PromoWasDismissed();
  }
  self.promosManager = nullptr;
  self.urlLoadingAgent = nullptr;
}

#pragma mark - WhatsNewDetailViewActionHandler

- (void)didTapActionButton:(WhatsNewType)type
             primaryAction:(WhatsNewPrimaryAction)primaryAction
        baseViewController:(UIViewController*)baseViewController {
  base::UmaHistogramEnumeration("IOS.WhatsNew.PrimaryActionTapped", type);

  switch (primaryAction) {
    case WhatsNewPrimaryAction::kIOSSettings:
      // Handles actions that open iOS Settings.
      [self openSettingsURLString];
      break;
    case WhatsNewPrimaryAction::kPrivacySettings:
      // Handles actions that open privacy in Chrome settings.
      [self.sceneHandler
          showPrivacySettingsFromViewController:baseViewController];
      break;
    case WhatsNewPrimaryAction::kChromeSettings:
      // Handles actions that open Chrome Settings.
      [self.sceneHandler showSettingsFromViewController:baseViewController];
      break;
    case WhatsNewPrimaryAction::kIOSCredentialProviderSettings:
      // Handles actions that open the iOS credential provider settings.
      OpenIOSCredentialProviderSettings();
      break;
    case WhatsNewPrimaryAction::kLens:
      // Handles actions that open Lens.
      // TODO(crbug.com/40943329): Add the Lens promo that contains the
      // button that triggers the Lens action.
      [self openLens];
      break;
    case WhatsNewPrimaryAction::kSafeBrowsingSettings:
      // Handles actions that open ESB in Chrome settings.
      [self.sceneHandler
          showSafeBrowsingSettingsFromViewController:baseViewController];
      break;
    case WhatsNewPrimaryAction::kChromePasswordManager:
      // Handles actions that open Chrome Password Manager.
      [self.settingsHandler showSavedPasswordsSettingsFromViewController:nil];
      break;
    case WhatsNewPrimaryAction::kNewTab: {
      // Capture `urlLoadingAgent` before dismissing, as `-dismissWhatsNew`
      // synchronously disconnects the mediator and clears `urlLoadingAgent`.
      UrlLoadingBrowserAgent* urlLoadingAgent = self.urlLoadingAgent;
      // Dismiss the What's New before opening a new tab.
      [self.whatsNewHandler dismissWhatsNew];
      // Handles actions that open a new tab.
      OpenNewTabWithUrl(urlLoadingAgent, GURL(kChromeUINewTabURL),
                        ui::PAGE_TRANSITION_TYPED);
      break;
    }
    case WhatsNewPrimaryAction::kNoAction:
    case WhatsNewPrimaryAction::kError:
      NOTREACHED();
  };
}

- (void)didTapLearnMoreButton:(const GURL&)learnMoreURL
                         type:(WhatsNewType)type {
  OpenNewTabWithUrl(self.urlLoadingAgent, learnMoreURL,
                    ui::PAGE_TRANSITION_AUTO_BOOKMARK);
  base::UmaHistogramEnumeration("IOS.WhatsNew.LearnMoreTapped", type);
}

- (void)didTapInstructions:(WhatsNewType)type {
  base::UmaHistogramEnumeration("IOS.WhatsNew.InstructionsShown", type);
}

#pragma mark - WhatsNewTableViewActionHandler

- (void)recordWhatsNewInteraction:(WhatsNewItem*)item {
  base::UmaHistogramEnumeration("IOS.WhatsNew.Shown", item.type);
}

#pragma mark - Properties

- (UrlLoadingBrowserAgent*)urlLoadingAgent {
  return _urlLoadingAgent.get();
}

- (void)setUrlLoadingAgent:(UrlLoadingBrowserAgent*)urlLoadingAgent {
  _urlLoadingAgent = urlLoadingAgent;
}

- (PromosManager*)promosManager {
  return _promosManager.get();
}

- (void)setPromosManager:(PromosManager*)promosManager {
  _promosManager = promosManager;
}

- (void)setConsumer:(id<WhatsNewMediatorConsumer>)consumer {
  _consumer = consumer;

  [self updateConsumer];
}

#pragma mark Private

// Returns an Array of `WhatsNewItem` representing a highlighted chrome tip.
- (NSArray<WhatsNewItem*>*)whatsNewChromeTipItems {
  return WhatsNewChromeTipEntries(WhatsNewFilePath());
}

// Returns an Array of `WhatsNewItem` features.
- (NSArray<WhatsNewItem*>*)whatsNewFeatureItems {
  return WhatsNewFeatureEntries(WhatsNewFilePath());
}

// Called to allow the user to go to Chrome's settings.
- (void)openSettingsURLString {
  [[UIApplication sharedApplication]
                openURL:[NSURL URLWithString:UIApplicationOpenSettingsURLString]
                options:{}
      completionHandler:nil];
}

// Called to opens Lens.
- (void)openLens {
  // Dismiss the What's New modal since Lens must be displayed in a fullscreen
  // modal.
  [self.whatsNewHandler dismissWhatsNew];
  OpenLensInputSelectionCommand* command = [[OpenLensInputSelectionCommand
      alloc]
          initWithEntryPoint:LensEntrypoint::WhatsNewPromo
           presentationStyle:LensInputSelectionPresentationStyle::SlideFromRight
      presentationCompletion:nil];
  [self.lensHandler openLensInputSelection:command];
}

// Update the consumer with What's New items.
- (void)updateConsumer {
  [self.consumer setWhatsNewProperties:[self whatsNewChromeTipItems]
                          featureItems:[self whatsNewFeatureItems]];
}

@end
