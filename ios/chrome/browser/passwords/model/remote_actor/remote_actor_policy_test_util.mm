// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_policy_test_util.h"

#import "base/check.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"

void SetPrimaryAccountHostedDomainForTesting(ProfileIOS* profile,
                                             std::string_view hosted_domain) {
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  CHECK(identity_manager);
  AccountInfo account_info = identity_manager->FindExtendedAccountInfo(
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin));
  CHECK(!account_info.IsEmpty());
  account_info =
      AccountInfo::Builder(account_info).SetHostedDomain(hosted_domain).Build();
  signin::UpdateAccountInfoForAccount(identity_manager, account_info);
}
