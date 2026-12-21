// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/overlays/ui_bundled/infobar_banner/sync_error/sync_error_infobar_banner_overlay_mediator.h"

#import "base/strings/sys_string_conversions.h"
#import "ios/chrome/browser/infobars/model/infobar_ios.h"
#import "ios/chrome/browser/infobars/ui_bundled/banners/infobar_banner_consumer.h"
#import "ios/chrome/browser/overlays/model/public/default/default_infobar_overlay_request_config.h"
#import "ios/chrome/browser/overlays/ui_bundled/infobar_banner/infobar_banner_overlay_mediator+consumer_support.h"
#import "ios/chrome/browser/overlays/ui_bundled/overlay_request_mediator+subclassing.h"
#import "ios/chrome/browser/settings/model/sync/utils/sync_error_infobar_delegate.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"

@interface SyncErrorInfobarBannerOverlayMediator ()
// The sync error banner config from the request.
@property(nonatomic, readonly) DefaultInfobarOverlayRequestConfig* config;
@end

@implementation SyncErrorInfobarBannerOverlayMediator

#pragma mark - Accessors

- (DefaultInfobarOverlayRequestConfig*)config {
  return self.request
             ? self.request->GetConfig<DefaultInfobarOverlayRequestConfig>()
             : nullptr;
}

// Returns the delegate attached to the config, or `nullptr` if there is no
// config or the infobar has been destroyed.
- (SyncErrorInfoBarDelegate*)syncErrorDelegate {
  DefaultInfobarOverlayRequestConfig* config = self.config;
  return config ? static_cast<SyncErrorInfoBarDelegate*>(config->delegate())
                : nullptr;
}

#pragma mark - OverlayRequestMediator

// RequestSupport.
+ (const OverlayRequestSupport*)requestSupport {
  return DefaultInfobarOverlayRequestConfig::RequestSupport();
}

#pragma mark - InfobarOverlayRequestMediator

- (void)bannerInfobarButtonWasPressed:(UIButton*)sender {
  // This can happen if the user quickly navigates to another website while the
  // banner is still appearing, causing the banner to be triggered before being
  // removed.
  SyncErrorInfoBarDelegate* delegate = self.syncErrorDelegate;
  if (!delegate) {
    return;
  }

  if (delegate->Accept()) {
    [self dismissOverlay];
  }
}

- (void)dismissInfobarBannerForUserInteraction:(BOOL)userInitiated {
  SyncErrorInfoBarDelegate* delegate = self.syncErrorDelegate;
  if (delegate && !userInitiated) {
    // Notify `delegate` that infobar was dismissed by its timeout.
    delegate->InfoBarDismissedByTimeout();
  }
  [super dismissInfobarBannerForUserInteraction:userInitiated];
}

@end

@implementation SyncErrorInfobarBannerOverlayMediator (ConsumerSupport)

// Configures consumer from the settings in `config`.
- (void)configureConsumer {
  id<InfobarBannerConsumer> consumer = self.consumer;
  SyncErrorInfoBarDelegate* delegate = self.syncErrorDelegate;
  if (!delegate) {
    return;
  }

  [consumer setButtonText:base::SysUTF16ToNSString(delegate->GetButtonLabel(
                              SyncErrorInfoBarDelegate::BUTTON_OK))];

  // TODO(crbug.com/509894544): Use a dedicated icon in case when
  // `delegate->DisplayPasswordErrorIcon()` is true.
  [consumer setIconImage:SymbolTemplateWithPointSize(SymbolSyncError,
                                                     kInfobarSymbolPointSize)];
  [consumer setIconBackgroundColor:[UIColor colorNamed:kRed500Color]];
  [consumer setIconImageTintColor:[UIColor colorNamed:kPrimaryBackgroundColor]];
  [consumer setUseIconBackgroundTint:YES];

  [consumer setPresentsModal:NO];
  if (delegate->GetTitleText().empty()) {
    [consumer
        setTitleText:base::SysUTF16ToNSString(delegate->GetMessageText())];
  } else {
    [consumer setTitleText:base::SysUTF16ToNSString(delegate->GetTitleText())];
    [consumer
        setSubtitleText:base::SysUTF16ToNSString(delegate->GetMessageText())];
  }
}

@end
