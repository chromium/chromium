// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/test/fake_enterprise_policy_checker.h"

#import <utility>

namespace actor {

FakeEnterprisePolicyChecker::FakeEnterprisePolicyChecker(bool can_act_on_web)
    : can_act_on_web_(can_act_on_web) {}

FakeEnterprisePolicyChecker::~FakeEnterprisePolicyChecker() = default;

void FakeEnterprisePolicyChecker::SetCanActOnWeb(bool can_act_on_web) {
  if (can_act_on_web_ == can_act_on_web) {
    return;
  }

  can_act_on_web_ = can_act_on_web;
  callbacks_.Notify(can_act_on_web_);
}

void FakeEnterprisePolicyChecker::SetDefaultUrlBlockReason(
    EnterprisePolicyUrlBlockReason reason) {
  default_url_block_reason_ = reason;
}

void FakeEnterprisePolicyChecker::SetDecisionForUrl(
    const GURL& url,
    EnterprisePolicyUrlBlockReason reason) {
  url_decisions_[url] = reason;
}

#pragma mark - EnterprisePolicyChecker

bool FakeEnterprisePolicyChecker::CanActOnWeb() const {
  return can_act_on_web_;
}

EnterprisePolicyUrlBlockReason FakeEnterprisePolicyChecker::Evaluate(
    const GURL& url) const {
  auto it = url_decisions_.find(url);
  if (it != url_decisions_.end()) {
    return it->second;
  }

  return default_url_block_reason_;
}

base::CallbackListSubscription
FakeEnterprisePolicyChecker::AddCanActOnWebChangedCallback(
    CanActOnWebChangedCallback callback) {
  return callbacks_.Add(std::move(callback));
}

base::WeakPtr<EnterprisePolicyChecker>
FakeEnterprisePolicyChecker::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

}  // namespace actor
