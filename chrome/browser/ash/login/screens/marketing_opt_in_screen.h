// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ASH_LOGIN_SCREENS_MARKETING_OPT_IN_SCREEN_H_
#define CHROME_BROWSER_ASH_LOGIN_SCREENS_MARKETING_OPT_IN_SCREEN_H_

#include <memory>
#include <string_view>

#include "base/containers/fixed_flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/ash/login/screens/base_screen.h"
#include "components/prefs/pref_change_registrar.h"

class PrefService;

namespace user_manager {
class User;
}  // namespace user_manager

namespace ash {

class MarketingOptInScreenView;

// This is Sync settings screen that is displayed as a part of user first
// sign-in flow.
class MarketingOptInScreen : public BaseScreen {
 public:
  using TView = MarketingOptInScreenView;

  enum class Result { NEXT, NOT_APPLICABLE };

  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused. Must coincide with the enum
  // MarketingOptInScreenEvent
  enum class Event {
    kUserOptedInWhenDefaultIsOptIn = 0,
    kUserOptedInWhenDefaultIsOptOut = 1,
    kUserOptedOutWhenDefaultIsOptIn = 2,
    kUserOptedOutWhenDefaultIsOptOut = 3,
    kMaxValue = kUserOptedOutWhenDefaultIsOptOut,
  };

  // Whether the geolocation resolve was successful.
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused. Must coincide with the enum
  // MarketingOptInScreenEvent
  enum class GeolocationEvent {
    kCouldNotDetermineCountry = 0,
    kCountrySuccessfullyDetermined = 1,
    kMaxValue = kCountrySuccessfullyDetermined,
  };

  static std::string GetResultString(Result result);

  using ScreenExitCallback = base::RepeatingCallback<void(Result result)>;

  // `local_state` must be non-null and must outlive `this`.
  MarketingOptInScreen(PrefService* local_state,
                       base::WeakPtr<MarketingOptInScreenView> view,
                       const ScreenExitCallback& exit_callback);

  MarketingOptInScreen(const MarketingOptInScreen&) = delete;
  MarketingOptInScreen& operator=(const MarketingOptInScreen&) = delete;

  ~MarketingOptInScreen() override;

  // On "Get Started" button pressed.
  void OnGetStarted(bool chromebook_email_opt_in);

  void SetA11yButtonVisibilityForTest(bool shown);

  void SetA11yNavigationButtonsEnabled(bool enabled);

  void set_exit_callback_for_testing(const ScreenExitCallback& exit_callback) {
    exit_callback_ = exit_callback;
  }

  void set_ingore_pref_sync_for_testing(bool ignore_sync) {
    ignore_pref_sync_for_testing_ = ignore_sync;
  }

  const ScreenExitCallback& get_exit_callback_for_testing() {
    return exit_callback_;
  }

 protected:
  // BaseScreen:
  bool MaybeSkip(WizardContext& context) override;
  void ShowImpl() override;
  void HideImpl() override;

 private:
  // Default country list.
  static constexpr auto kDefaultCountries =
      base::MakeFixedFlatSet<std::string_view>({"us", "ca", "gb"});

  // Extended country list.
  static constexpr auto kAdditionalCountries =
      base::MakeFixedFlatSet<std::string_view>(
          {"fr", "nl", "fi", "se", "no", "dk", "es", "it", "jp", "au"});

  // Countries with double opt-in.
  static constexpr auto kDoubleOptInCountries =
      base::MakeFixedFlatSet<std::string_view>({"de"});

  // Countries in which the toggle will be enabled by default.
  static constexpr auto kDefaultOptInCountries =
      base::MakeFixedFlatSet<std::string_view>({"us"});

  // Countries that require the screen to show a footer with legal information.
  static constexpr auto kCountriesWithLegalFooter =
      base::MakeFixedFlatSet<std::string_view>({"ca"});

  void OnA11yShelfNavigationButtonPrefChanged();
  void OnUserAction(const base::ListValue& args) override;

  // Initializes the screen and determines if it should be visible based on the
  // country. `user` is the one being onboarded, which the screen cannot read
  // off its context yet because this runs from MaybeSkip().
  void Initialize(const user_manager::User& user);

  // Sets the country to be used if the feature is available in this region.
  void SetCountryFromTimezoneIfAvailable(const std::string& timezone);

  // Whether the screen should be shown depending if it was shown before and if
  // `user` had the option to subscribe to emails.
  bool ShouldShowOptionToSubscribe(const user_manager::User& user);

  bool IsDefaultOptInCountry() {
    return kDefaultOptInCountries.contains(country_);
  }

  const raw_ref<PrefService> local_state_;

  base::WeakPtr<MarketingOptInScreenView> view_;
  ScreenExitCallback exit_callback_;
  std::unique_ptr<PrefChangeRegistrar> active_user_pref_change_registrar_;

  // Whether the email opt-in toggle is visible.
  bool email_opt_in_visible_ = false;

  // Country code. Unknown IFF empty.
  std::string country_;

  // Whether the screen has been initialized. Determines the country based on
  // the available geolocation information and whether the screen will support
  // showing the toggle.
  bool initialized_ = false;

  // Set by tests so that the sync status of preferences does not interfere when
  // showing the opt-in option.
  bool ignore_pref_sync_for_testing_ = false;

  base::WeakPtrFactory<MarketingOptInScreen> weak_factory_{this};
};

}  // namespace ash

#endif  // CHROME_BROWSER_ASH_LOGIN_SCREENS_MARKETING_OPT_IN_SCREEN_H_
