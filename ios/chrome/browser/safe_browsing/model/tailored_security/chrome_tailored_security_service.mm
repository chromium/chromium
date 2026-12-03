// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/safe_browsing/model/tailored_security/chrome_tailored_security_service.h"

#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/metrics/histogram_functions.h"
#import "components/prefs/pref_service.h"
#import "components/safe_browsing/core/common/features.h"
#import "components/safe_browsing/core/common/safe_browsing_policy_handler.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/web/public/web_state.h"
#import "services/network/public/cpp/shared_url_loader_factory.h"

namespace safe_browsing {
namespace {

// Type of the block expected by NSNotificationCenter.
using NotificationCenterBlock = void (^)(NSNotification*);

// Returns a NotificationCenterBlock that ignores its arguments and
// invokes closure.
template <typename... Args>
NotificationCenterBlock ClosureToNotificationCenterBlock(Args&&... args) {
  return base::CallbackToBlock(base::IgnoreArgs<NSNotification*>(
      base::BindRepeating(std::forward<Args>(args)...)));
}

}  // anonymous namespace

ChromeTailoredSecurityService::ChromeTailoredSecurityService(
    signin::IdentityManager* identity_manager,
    syncer::SyncService* sync_service,
    PrefService* pref_service,
    const scoped_refptr<network::SharedURLLoaderFactory>& url_loader_factory)
    : TailoredSecurityService(identity_manager, sync_service, pref_service),
      shared_url_loader_factory_(url_loader_factory) {
  NSNotificationCenter* center = [NSNotificationCenter defaultCenter];
  application_backgrounding_observer_ = [center
      addObserverForName:UIApplicationDidEnterBackgroundNotification
                  object:nil
                   queue:nil
              usingBlock:ClosureToNotificationCenterBlock(
                             &ChromeTailoredSecurityService::SetCanQuery,
                             weak_ptr_factory_.GetWeakPtr(),
                             /*enter_foreground=*/false)];

  application_foregrounding_observer_ = [center
      addObserverForName:UIApplicationWillEnterForegroundNotification
                  object:nil
                   queue:nil
              usingBlock:ClosureToNotificationCenterBlock(
                             &ChromeTailoredSecurityService::SetCanQuery,
                             weak_ptr_factory_.GetWeakPtr(),
                             /*enter_foreground=*/true)];
}

ChromeTailoredSecurityService::~ChromeTailoredSecurityService() {}

void ChromeTailoredSecurityService::Shutdown() {
  DCHECK(application_foregrounding_observer_);
  DCHECK(application_backgrounding_observer_);

  NSNotificationCenter* center = [NSNotificationCenter defaultCenter];
  [center removeObserver:application_backgrounding_observer_];
  [center removeObserver:application_foregrounding_observer_];

  application_backgrounding_observer_ = nil;
  application_foregrounding_observer_ = nil;

  weak_ptr_factory_.InvalidateWeakPtrs();
  shared_url_loader_factory_ = nullptr;
  TailoredSecurityService::Shutdown();
}

scoped_refptr<network::SharedURLLoaderFactory>
ChromeTailoredSecurityService::GetURLLoaderFactory() {
  return shared_url_loader_factory_;
}

}  // namespace safe_browsing
