// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_FRAME_MACOS_GLASS_TINT_OBSERVER_H_
#define CHROME_BROWSER_UI_VIEWS_FRAME_MACOS_GLASS_TINT_OBSERVER_H_

#include <memory>
#include <optional>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"

@class NSDictionary;
@class NSNotificationCenter;
@protocol NSObject;

namespace base {
template <typename T>
class NoDestructor;
}  // namespace base

// Observes macOS 27+'s global Liquid Glass tint preference (`NSGlassTintAmount`
// in NSUserDefaults) and caches it in [0.0, 1.0] (0.0 = clearest, 0.5 = default
// midpoint, 1.0 = most tinted).
//
// Listens to AppKit's local `NSGlassEffectDiffusionDidChangeNotification` so
// updates align with committed `NSGlassEffectView` changes rather than
// intermediate preview writes made while dragging the System Settings slider.
// Must be used on the browser UI sequence.
class MacOSGlassTintObserver {
 public:
  static constexpr float kDefaultTintAmount = 0.5f;

  // Temporarily overrides the tint amount reported by `observer`, notifying
  // registered callbacks when the effective tint amount changes.
  class ScopedTintAmountOverrideForTesting {
   public:
    // `observer` must outlive this instance.
    ScopedTintAmountOverrideForTesting(MacOSGlassTintObserver& observer,
                                       float tint_amount);
    ~ScopedTintAmountOverrideForTesting();

    ScopedTintAmountOverrideForTesting(
        const ScopedTintAmountOverrideForTesting&) = delete;
    ScopedTintAmountOverrideForTesting& operator=(
        const ScopedTintAmountOverrideForTesting&) = delete;

    void SetTintAmount(float tint_amount);

   private:
    const raw_ref<MacOSGlassTintObserver> observer_;
    std::optional<float> previous_override_;
  };

  static MacOSGlassTintObserver& GetInstance();

  MacOSGlassTintObserver(const MacOSGlassTintObserver&) = delete;
  MacOSGlassTintObserver& operator=(const MacOSGlassTintObserver&) = delete;

  // Returns the cached tint amount in [0.0, 1.0]. Always returns
  // `kDefaultTintAmount` on macOS < 27 unless overridden for testing.
  float GetTintAmount() const;

  // Registers `callback` to run on the UI sequence when the tint amount
  // changes.
  base::CallbackListSubscription RegisterCallback(
      base::RepeatingClosure callback);

  // Creates an isolated observer using non-nil `notification_center` and
  // `values` (retained by reference) regardless of macOS version.
  static std::unique_ptr<MacOSGlassTintObserver> CreateForTesting(
      NSNotificationCenter* notification_center,
      NSDictionary* values);

  ~MacOSGlassTintObserver();

 private:
  friend class base::NoDestructor<MacOSGlassTintObserver>;
  friend class ScopedTintAmountOverrideForTesting;

  MacOSGlassTintObserver();
  MacOSGlassTintObserver(NSNotificationCenter* notification_center,
                         base::RepeatingCallback<id()> read_raw_tint_amount,
                         bool observe_regardless_of_os_version);

  void OnGlassDiffusionDidChangeOnUIThread();
  void SetTintAmountOverrideForTesting(std::optional<float> tint_amount);

  SEQUENCE_CHECKER(sequence_checker_);
  float tint_amount_ = kDefaultTintAmount;
  std::optional<float> tint_amount_override_;
  base::RepeatingClosureList callbacks_;
  NSNotificationCenter* __strong notification_center_;
  id<NSObject> __strong observer_;
  base::RepeatingCallback<id()> read_raw_tint_amount_;
  base::WeakPtrFactory<MacOSGlassTintObserver> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_FRAME_MACOS_GLASS_TINT_OBSERVER_H_
