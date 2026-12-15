// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/views/frame/macos_glass_tint_observer.h"

#import <Foundation/Foundation.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <utility>

#import "base/apple/foundation_util.h"
#include "base/callback_list.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/sequence_checker.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/sys_string_conversions.h"
#include "base/task/sequenced_task_runner.h"

namespace {

NSString* const kNSGlassTintAmountKey = @"NSGlassTintAmount";
// Undocumented AppKit notification posted when a committed system glass
// appearance change is applied.
NSString* const kNSGlassEffectDiffusionDidChangeNotification =
    @"NSGlassEffectDiffusionDidChangeNotification";

// Parses the raw `NSGlassTintAmount` default instead of using `floatForKey:`,
// which returns 0.0 (clearest) when unset or invalid rather than the 0.5
// midpoint. Accepts NSNumber or numeric NSString to match AppKit, and clamps to
// System Settings' [0.0, 1.0] range.
float ParseGlassTintAmount(id value) {
  std::optional<double> parsed;
  if (NSNumber* number = base::apple::ObjCCast<NSNumber>(value)) {
    parsed = [number doubleValue];
  } else if (NSString* string_value = base::apple::ObjCCast<NSString>(value)) {
    double converted = 0.0;
    if (base::StringToDouble(base::SysNSStringToUTF8(string_value),
                             &converted)) {
      parsed = converted;
    }
  }

  if (parsed.has_value() && std::isfinite(*parsed)) {
    return static_cast<float>(std::clamp(*parsed, 0.0, 1.0));
  }
  return MacOSGlassTintObserver::kDefaultTintAmount;
}

}  // namespace

MacOSGlassTintObserver::ScopedTintAmountOverrideForTesting::
    ScopedTintAmountOverrideForTesting(MacOSGlassTintObserver& observer,
                                       float tint_amount)
    : observer_(observer),
      previous_override_(observer_->tint_amount_override_) {
  observer_->SetTintAmountOverrideForTesting(tint_amount);  // IN-TEST
}

MacOSGlassTintObserver::ScopedTintAmountOverrideForTesting::
    ~ScopedTintAmountOverrideForTesting() {
  observer_->SetTintAmountOverrideForTesting(previous_override_);  // IN-TEST
}

void MacOSGlassTintObserver::ScopedTintAmountOverrideForTesting::SetTintAmount(
    float tint_amount) {
  observer_->SetTintAmountOverrideForTesting(tint_amount);  // IN-TEST
}

// static
MacOSGlassTintObserver& MacOSGlassTintObserver::GetInstance() {
  static base::NoDestructor<MacOSGlassTintObserver> instance;
  return *instance;
}

// static
std::unique_ptr<MacOSGlassTintObserver>
MacOSGlassTintObserver::CreateForTesting(
    NSNotificationCenter* notification_center,
    NSDictionary* values) {
  CHECK(notification_center);
  CHECK(values);
  return base::WrapUnique(new MacOSGlassTintObserver(
      notification_center,
      base::BindRepeating(
          [](NSDictionary* dict) -> id { return dict[kNSGlassTintAmountKey]; },
          values),
      /*observe_regardless_of_os_version=*/true));
}

MacOSGlassTintObserver::MacOSGlassTintObserver()
    : MacOSGlassTintObserver([NSNotificationCenter defaultCenter],
                             base::BindRepeating([]() -> id {
                               return [[NSUserDefaults standardUserDefaults]
                                   objectForKey:kNSGlassTintAmountKey];
                             }),
                             /*observe_regardless_of_os_version=*/false) {}

MacOSGlassTintObserver::MacOSGlassTintObserver(
    NSNotificationCenter* notification_center,
    base::RepeatingCallback<id()> read_raw_tint_amount,
    bool observe_regardless_of_os_version) {
  if (!observe_regardless_of_os_version) {
    if (!@available(macOS 27, *)) {
      return;
    }
  }

  notification_center_ = notification_center;
  read_raw_tint_amount_ = std::move(read_raw_tint_amount);
  tint_amount_ = ParseGlassTintAmount(read_raw_tint_amount_.Run());

  base::WeakPtr<MacOSGlassTintObserver> weak_self =
      weak_ptr_factory_.GetWeakPtr();
  scoped_refptr<base::SequencedTaskRunner> task_runner =
      base::SequencedTaskRunner::GetCurrentDefault();
  // Use `queue:nil` so notifications posted on the UI sequence apply inline
  // without an extra async hop, while hopping back if posted off-sequence.
  observer_ = [notification_center_
      addObserverForName:kNSGlassEffectDiffusionDidChangeNotification
                  object:nil
                   queue:nil
              usingBlock:^(NSNotification* notification) {
                if (task_runner->RunsTasksInCurrentSequence()) {
                  if (weak_self) {
                    weak_self->OnGlassDiffusionDidChangeOnUIThread();
                  }
                  return;
                }
                task_runner->PostTask(
                    FROM_HERE,
                    base::BindOnce(&MacOSGlassTintObserver::
                                       OnGlassDiffusionDidChangeOnUIThread,
                                   weak_self));
              }];
}

MacOSGlassTintObserver::~MacOSGlassTintObserver() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (observer_) {
    [notification_center_ removeObserver:observer_];
  }
}

float MacOSGlassTintObserver::GetTintAmount() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return tint_amount_override_.value_or(tint_amount_);
}

base::CallbackListSubscription MacOSGlassTintObserver::RegisterCallback(
    base::RepeatingClosure callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return callbacks_.Add(std::move(callback));
}

void MacOSGlassTintObserver::OnGlassDiffusionDidChangeOnUIThread() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const float new_tint_amount =
      ParseGlassTintAmount(read_raw_tint_amount_.Run());
  if (new_tint_amount == tint_amount_) {
    return;
  }

  tint_amount_ = new_tint_amount;
  if (!tint_amount_override_.has_value()) {
    callbacks_.Notify();
  }
}

void MacOSGlassTintObserver::SetTintAmountOverrideForTesting(
    std::optional<float> tint_amount) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (tint_amount.has_value()) {
    tint_amount = std::clamp(*tint_amount, 0.0f, 1.0f);
  }
  const float previous_tint_amount = GetTintAmount();
  tint_amount_override_ = tint_amount;
  if (GetTintAmount() != previous_tint_amount) {
    callbacks_.Notify();
  }
}
