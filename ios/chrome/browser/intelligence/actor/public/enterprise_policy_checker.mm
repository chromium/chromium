// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/public/enterprise_policy_checker.h"

namespace actor {

NullEnterprisePolicyChecker::NullEnterprisePolicyChecker() = default;

NullEnterprisePolicyChecker::~NullEnterprisePolicyChecker() = default;

#pragma mark - EnterprisePolicyChecker

bool NullEnterprisePolicyChecker::CanActOnWeb() const {
  return true;
}

EnterprisePolicyUrlBlockReason NullEnterprisePolicyChecker::Evaluate(
    const GURL& url) const {
  return EnterprisePolicyUrlBlockReason::kNotBlocked;
}

base::CallbackListSubscription
NullEnterprisePolicyChecker::AddCanActOnWebChangedCallback(
    CanActOnWebChangedCallback callback) {
  return base::CallbackListSubscription();
}

base::WeakPtr<EnterprisePolicyChecker>
NullEnterprisePolicyChecker::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

}  // namespace actor
