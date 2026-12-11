// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_PROMOS_MANAGER_MODEL_PROMOS_MANAGER_H_
#define IOS_CHROME_BROWSER_PROMOS_MANAGER_MODEL_PROMOS_MANAGER_H_

#import <Foundation/Foundation.h>

#import <map>
#import <optional>

#import "base/containers/flat_set.h"
#import "base/containers/small_map.h"
#import "base/memory/weak_ptr.h"
#import "base/time/time.h"
#import "components/keyed_service/core/keyed_service.h"
#import "ios/chrome/browser/promos_manager/model/promo_config.h"

struct PromoDisplayContext;

namespace promos_manager {
enum class Promo;
}  // namespace promos_manager

struct PromoConfigComparator {
  using is_transparent = std::true_type;
  constexpr bool operator()(const PromoConfig& lhs,
                            const PromoConfig& rhs) const {
    return lhs.identifier < rhs.identifier;
  }
  constexpr bool operator()(const promos_manager::Promo& lhs,
                            const PromoConfig& rhs) const {
    return lhs < rhs.identifier;
  }
  constexpr bool operator()(const PromoConfig& lhs,
                            const promos_manager::Promo& rhs) const {
    return lhs.identifier < rhs;
  }
};

using PromoConfigsSet = base::flat_set<PromoConfig, PromoConfigComparator>;

// Centralized promos manager for coordinating and scheduling the display of
// app-wide promos. Feature teams interested in displaying promos should
// leverage this manager, and only use the following methods:
// 1. RegisterPromoForSingleDisplay
// 2. RegisterPromoForContinuousDisplay
// 3. DeregisterPromo
// 4. CurrentPromo
// 5. PromoWasDismissed
// 6. AsWeakPtr
class PromosManager : public KeyedService {
 public:
  PromosManager();

#pragma mark - Public-facing APIs

  // Registers `promo` for continuous display, and persists registration status
  // across app launches.
  virtual void RegisterPromoForContinuousDisplay(
      promos_manager::Promo promo) = 0;

  // Registers `promo` for single (one-time) display, and persists registration
  // status across app launches.
  virtual void RegisterPromoForSingleDisplay(promos_manager::Promo promo) = 0;

  // Same as `RegisterPromoForSingleDisplay`, except that the promo can only be
  // active after `becomes_active_after_period`. Pending status with time are
  // persisted.
  virtual void RegisterPromoForSingleDisplay(
      promos_manager::Promo promo,
      base::TimeDelta becomes_active_after_period) = 0;

  // Deregisters `promo` (stopping `promo` from being displayed) by removing the
  // promo entry from the single-display and continuous-display active promos
  // lists.
  virtual void DeregisterPromo(promos_manager::Promo promo) = 0;

  // Returns the promo currently displayed, if any. As the Promos Manager is
  // shared by all the windows of a profile, the promo may be displayed in
  // another window.
  virtual std::optional<promos_manager::Promo> CurrentPromo() const = 0;

  // Records that the promo currently displayed, if any, was dismissed. Reports
  // the dismissal to the Feature Engagement Tracker, unless the promo was
  // forced. Must be called by the features that handle the display of their
  // promo themselves, once the promo is dismissed.
  virtual void PromoWasDismissed() = 0;

  // Returns a weak pointer to this Promos Manager.
  virtual base::WeakPtr<PromosManager> AsWeakPtr() = 0;

#pragma mark - Internal APIs

  // Initialize the Promos Manager by restoring state from Prefs. Must be called
  // after creation and before any other operation.
  virtual void Init();

  // Ingests promo-specific impression limits and stores them in-memory for
  // later reference.
  virtual void InitializePromoConfigs(PromoConfigsSet promo_configs) = 0;

  // Deregisters the given `promo` if it is a single-display promo.
  virtual void DeregisterAfterDisplay(promos_manager::Promo promo) = 0;

  // Returns the next promo for display, if any, and records it as the currently
  // displayed promo so its dismissal is reported to the Feature Engagement
  // Tracker.
  virtual std::optional<promos_manager::Promo> NextPromoForDisplay(
      const PromoDisplayContext& display_context) = 0;

  // Records that `promo` was forced for display instead of being selected by
  // `NextPromoForDisplay()`, so its dismissal is not reported to the Feature
  // Engagement Tracker. Must only be called when no promo is currently
  // displayed.
  virtual void ForcedPromoWillBeDisplayed(promos_manager::Promo promo) = 0;
};

#endif  // IOS_CHROME_BROWSER_PROMOS_MANAGER_MODEL_PROMOS_MANAGER_H_
