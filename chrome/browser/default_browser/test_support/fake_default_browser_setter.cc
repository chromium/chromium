// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/default_browser/test_support/fake_default_browser_setter.h"

#include <utility>

#include "base/functional/callback.h"
#include "chrome/browser/default_browser/default_browser_setter.h"

namespace default_browser {

FakeDefaultBrowserSetter::FakeDefaultBrowserSetter(
    DefaultBrowserState state,
    DefaultBrowserSetterType type)
    : state_(state), type_(type) {}

DefaultBrowserSetterType FakeDefaultBrowserSetter::GetType() const {
  return type_;
}

void FakeDefaultBrowserSetter::Execute(
    DefaultBrowserSetterCompletionCallback on_complete,
    const ExecuteParams& /*params*/) {
  std::move(on_complete).Run(state_);
}

DeferredDefaultBrowserSetter::DeferredDefaultBrowserSetter(
    DefaultBrowserSetterType type)
    : type_(type) {}

DeferredDefaultBrowserSetter::~DeferredDefaultBrowserSetter() = default;

DefaultBrowserSetterType DeferredDefaultBrowserSetter::GetType() const {
  return type_;
}

void DeferredDefaultBrowserSetter::Execute(
    DefaultBrowserSetterCompletionCallback on_complete,
    const ExecuteParams& /*params*/) {
  on_complete_ = std::move(on_complete);
}

void DeferredDefaultBrowserSetter::Complete(DefaultBrowserState state) {
  std::move(on_complete_).Run(state);
}

base::WeakPtr<DeferredDefaultBrowserSetter>
DeferredDefaultBrowserSetter::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

}  // namespace default_browser
