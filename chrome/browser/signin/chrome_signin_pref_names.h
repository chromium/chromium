// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SIGNIN_CHROME_SIGNIN_PREF_NAMES_H_
#define CHROME_BROWSER_SIGNIN_CHROME_SIGNIN_PREF_NAMES_H_

namespace prefs {

// Dictionary pref to store the number of times a user declined profile creation
// per account. The key is the hash of the email.
inline constexpr char kProfileCreationInterceptionDeclined[] =
    "signin.ProfileCreationInterceptionDeclinedPref";

// A timestamp of the last time the history sync promo was dismissed.
inline constexpr char
    kHistoryPageHistorySyncPromoLastDismissedTimestampPerProfile[] =
        "signin.HistoryPageHistorySyncPromoLastDismissedTimestampPerProfile";

// A boolean pref to store whether the history sync promo was shown one time
// after dismissal.
inline constexpr char
    kHistoryPageHistorySyncPromoShownAfterDismissalPerProfile[] =
        "signin.HistoryPageHistorySyncPromoShownAfterDismissalPerProfile";

// Integer pref to store the number of times the history sync promo has been
// shown on the history page per profile while the user is signed out.
inline constexpr char kHistoryPageHistorySyncPromoShownCountPerProfile[] =
    "signin.HistoryPageHistorySyncPromoShownCount";

// Integer pref to store the number of times any autofill or bookmark bubble
// signin promo has been dismissed per profile while the user is signed out.
inline constexpr char kAutofillSignInPromoDismissCountPerProfile[] =
    "signin.AutofillSignInPromoDismissCount";

// Integer pref to store the number of times the Search AI Mode bubble signin
// promo has been shown per profile while the user is signed out.
inline constexpr char kSearchAIModeSignInPromoShownCountPerProfile[] =
    "signin.SearchAIModeSignInPromoShownCount";

// Integer pref to store the number of times the Search AI Mode bubble signin
// promo has been explicitly dismissed per profile while the user is signed out.
inline constexpr char kSearchAIModeSignInPromoDismissCountPerProfile[] =
    "signin.SearchAIModeSignInPromoDismissCount";

// A timestamp of the last time the Search AI Mode bubble signin promo was
// shown.
inline constexpr char
    kSearchAIModeSignInPromoLastImpressionTimestampPerProfile[] =
        "signin.SearchAIModeSignInPromoLastImpressionTimestamp";

// Dictionary pref to store Desktop Smart Account Switching promo global
// throttling and impression state (shown count, ignore/dismissal/post-switch
// cooldowns, and ignore cap).
// TODO(crbug.com/597314951): Evaluate whether shown, ignore, and dismissal
// counts should be stored per profile or per account pair.
inline constexpr char kAccountSwitchingPromoState[] =
    "signin.account_switching_promo_state";

}  // namespace prefs

#endif  // CHROME_BROWSER_SIGNIN_CHROME_SIGNIN_PREF_NAMES_H_
