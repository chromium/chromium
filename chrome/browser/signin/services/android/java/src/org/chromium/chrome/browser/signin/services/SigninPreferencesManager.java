// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.signin.services;

import static org.chromium.build.NullUtil.assertNonNull;

import androidx.annotation.MainThread;
import androidx.annotation.StringDef;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileKeyedMap;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.Set;

/** SigninPreferencesManager stores the state of SharedPreferences related to account sign-in. */
@NullMarked
public class SigninPreferencesManager {
    private static final SigninPreferencesManager INSTANCE = new SigninPreferencesManager(null);
    private static final ProfileKeyedMap<SigninPreferencesManager> sProfileMap =
            new ProfileKeyedMap<>(
                    ProfileKeyedMap.ProfileSelection.OWN_INSTANCE,
                    ProfileKeyedMap.noRequiredCleanupAction());
    private static @Nullable SigninPreferencesManager sInstanceForTesting;

    private final SharedPreferencesManager mManager;
    private final @Nullable Profile mProfile;

    /** Suffix strings for promo shown count preference and histograms. */
    // LINT.IfChange(SigninPromoAccessPointId)
    @StringDef({
        SigninPromoAccessPointId.AUTOFILL_AND_PASSWORDS,
        SigninPromoAccessPointId.BOOKMARKS,
        SigninPromoAccessPointId.HISTORY_PAGE,
        SigninPromoAccessPointId.NTP,
        SigninPromoAccessPointId.RECENT_TABS,
        SigninPromoAccessPointId.SETTINGS
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface SigninPromoAccessPointId {
        String AUTOFILL_AND_PASSWORDS = "AutofillAndPasswords";
        String BOOKMARKS = "Bookmarks";
        String HISTORY_PAGE = "HistoryPage";
        String NTP = "Ntp";
        String RECENT_TABS = "RecentTabs";
        String SETTINGS = "Settings";
    }

    // LINT.ThenChange(/tools/metrics/histograms/metadata/signin/histograms.xml:SigninPromoAccessPoint)

    private SigninPreferencesManager(@Nullable Profile profile) {
        mManager = ChromeSharedPreferences.getInstance();
        mProfile = profile;
    }

    /**
     * @return the SignInPromoStore singleton
     */
    public static SigninPreferencesManager getInstance() {
        return INSTANCE;
    }

    /**
     * Returns the instance for {@code profile}, for methods that store per-profile state.
     *
     * @param profile The original profile. Off-the-record profiles can't sign in, so they aren't
     *     allowed.
     */
    public static SigninPreferencesManager getInstance(Profile profile) {
        if (profile.isOffTheRecord()) {
            throw new IllegalArgumentException("Off-the-record profiles can't sign in.");
        }
        if (sInstanceForTesting != null) return sInstanceForTesting;
        return sProfileMap.getForProfile(profile, SigninPreferencesManager::new);
    }

    /**
     * Sets an instance for testing, which {@link #getInstance(Profile)} returns for any profile.
     */
    public static void setInstanceForTesting(SigninPreferencesManager instance) {
        sInstanceForTesting = instance;
        ResettersForTesting.register(() -> sInstanceForTesting = null);
    }

    @MainThread
    private PrefService getProfilePrefs() {
        return UserPrefs.get(assertNonNull(mProfile));
    }

    /**
     * Suppress signin promos in New Tab Page for {@link SignInPromo#SUPPRESSION_PERIOD_MS}. This
     * will not affect promos that were created before this call.
     */
    public void temporarilySuppressNewTabPagePromos() {
        SigninPreferencesManager.getInstance()
                .setNewTabPageSigninPromoSuppressionPeriodStart(System.currentTimeMillis());
    }

    /** Clears the accounts state-related shared prefs. */
    public void clearSigninPromoLastShownPrefsForTesting() {
        mManager.removeKey(ChromePreferenceKeys.SIGNIN_PROMO_LAST_SHOWN_MAJOR_VERSION);
        mManager.removeKey(ChromePreferenceKeys.SIGNIN_PROMO_LAST_SHOWN_ACCOUNT_NAMES);
        mManager.removeKey(ChromePreferenceKeys.SIGNIN_PROMO_LAST_SHOWN_TIME_WITH_RANDOM_OFFSET);
    }

    /**
     * Returns Chrome major version number when signin promo was last shown, or 0 if version number
     * isn't known.
     */
    public int getSigninPromoLastShownVersion() {
        return mManager.readInt(ChromePreferenceKeys.SIGNIN_PROMO_LAST_SHOWN_MAJOR_VERSION);
    }

    /** Sets Chrome major version number when signin promo was last shown. */
    public void setSigninPromoLastShownVersion(int majorVersion) {
        mManager.writeInt(ChromePreferenceKeys.SIGNIN_PROMO_LAST_SHOWN_MAJOR_VERSION, majorVersion);
    }

    /** Returns the last promo shown time with a random time offset. Returns -1 if never set. */
    public long getSigninPromoLastShownTimeWithRandomOffset() {
        return mManager.readLong(
                ChromePreferenceKeys.SIGNIN_PROMO_LAST_SHOWN_TIME_WITH_RANDOM_OFFSET, -1);
    }

    /**
     * Sets last promo shown time with a random time offset.
     *
     * @param rnd Time in milliseconds.
     */
    public void setSigninPromoLastShownTimeWithRandomOffset(long rnd) {
        mManager.writeLong(
                ChromePreferenceKeys.SIGNIN_PROMO_LAST_SHOWN_TIME_WITH_RANDOM_OFFSET, rnd);
    }

    /**
     * Returns a set of account emails on the device when signin promo was last shown, or null if
     * promo hasn't been shown yet.
     */
    public @Nullable Set<String> getSigninPromoLastAccountEmails() {
        return mManager.readStringSet(
                ChromePreferenceKeys.SIGNIN_PROMO_LAST_SHOWN_ACCOUNT_NAMES, null);
    }

    /** Stores a set of account emails on the device when signin promo is shown. */
    public void setSigninPromoLastAccountEmails(Set<String> accountEmails) {
        mManager.writeStringSet(
                ChromePreferenceKeys.SIGNIN_PROMO_LAST_SHOWN_ACCOUNT_NAMES, accountEmails);
    }

    /**
     * Returns timestamp of the suppression period start if signin promos in the New Tab Page are
     * temporarily suppressed; zero otherwise.
     * @return the epoch time in milliseconds (see {@link System#currentTimeMillis()}).
     */
    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public long getNewTabPageSigninPromoSuppressionPeriodStart() {
        return mManager.readLong(
                ChromePreferenceKeys.SIGNIN_PROMO_NTP_PROMO_SUPPRESSION_PERIOD_START);
    }

    /**
     * Sets timestamp of the suppression period start if signin promos in the New Tab Page are
     * temporarily suppressed.
     * @param timeMillis the epoch time in milliseconds (see {@link System#currentTimeMillis()}).
     */
    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public void setNewTabPageSigninPromoSuppressionPeriodStart(long timeMillis) {
        mManager.writeLong(
                ChromePreferenceKeys.SIGNIN_PROMO_NTP_PROMO_SUPPRESSION_PERIOD_START, timeMillis);
    }

    /**
     * Removes the stored timestamp of the suppression period start when signin promos in the New
     * Tab Page are no longer suppressed.
     */
    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public void clearNewTabPageSigninPromoSuppressionPeriodStart() {
        mManager.removeKey(ChromePreferenceKeys.SIGNIN_PROMO_NTP_PROMO_SUPPRESSION_PERIOD_START);
    }

    /**
     * Sets the timestamp of the suppression period start for the CCT account mismatch
     * notifications.
     *
     * @param timeMillis the epoch time in milliseconds (see {@link System#currentTimeMillis()}).
     */
    public void setCctMismatchNoticeSuppressionPeriodStart(long timeMillis) {
        mManager.writeLong(
                ChromePreferenceKeys.CUSTOM_TABS_MISMATCH_NOTICE_SUPPRESSION_PERIOD_START,
                timeMillis);
    }

    /**
     * Returns the timestamp of the suppression period start for the CCT account mismatch
     * notifications.
     */
    public long getCctMismatchNoticeSuppressionPeriodStart() {
        return mManager.readLong(
                ChromePreferenceKeys.CUSTOM_TABS_MISMATCH_NOTICE_SUPPRESSION_PERIOD_START);
    }

    /**
     * Clears the timestamp of the suppression period start for the CCT account mismatch
     * notifications.
     */
    public void clearCctMismatchNoticeSuppressionPeriodStart() {
        mManager.removeKey(
                ChromePreferenceKeys.CUSTOM_TABS_MISMATCH_NOTICE_SUPPRESSION_PERIOD_START);
    }

    /**
     * Sets the email of the account for which sync was enabled.
     *
     * @param accountEmail The email of the sync account or null if sync isn't enabled.
     */
    // TODO(crbug.com/40697988): Remove this after migrating the legacy code that uses
    //                                  the sync account before the native is loaded.
    public void setLegacyPrimaryAccountEmail(@Nullable String accountEmail) {
        mManager.writeString(
                ChromePreferenceKeys.SIGNIN_LEGACY_PRIMARY_ACCOUNT_EMAIL, accountEmail);
    }

    // TODO(crbug.com/337003667): Remove after fixing internal usages.
    @Deprecated
    public void setLegacySyncAccountEmail(@Nullable String accountEmail) {
        setLegacyPrimaryAccountEmail(accountEmail);
    }

    /** The email of the account for which sync was enabled. */
    // TODO(crbug.com/40697988): Remove this after migrating the legacy code that uses
    //                                  the sync account before the native is loaded.
    public @Nullable String getLegacyPrimaryAccountEmail() {
        return mManager.readString(ChromePreferenceKeys.SIGNIN_LEGACY_PRIMARY_ACCOUNT_EMAIL, null);
    }

    // TODO(crbug.com/337003667): Remove after fixing internal usages.
    @Deprecated
    public @Nullable String getLegacySyncAccountEmail() {
        return getLegacyPrimaryAccountEmail();
    }

    /** Increments the active dismissal count for the web sign-in account picker bottom sheet. */
    @MainThread
    public void incrementWebSigninAccountPickerActiveDismissalCount() {
        ThreadUtils.assertOnUiThread();
        PrefService prefService = getProfilePrefs();
        prefService.setInteger(
                Pref.WEB_SIGNIN_ACCOUNT_PICKER_ACTIVE_DISMISSAL_COUNT,
                prefService.getInteger(Pref.WEB_SIGNIN_ACCOUNT_PICKER_ACTIVE_DISMISSAL_COUNT) + 1);
    }

    /**
     * Returns the number of consecutive times the web sign-in account picker bottom sheet has been
     * actively dismissed.
     */
    @MainThread
    public int getWebSigninAccountPickerActiveDismissalCount() {
        ThreadUtils.assertOnUiThread();
        return getProfilePrefs().getInteger(Pref.WEB_SIGNIN_ACCOUNT_PICKER_ACTIVE_DISMISSAL_COUNT);
    }

    /** Clears the active dismissal count for the web sign-in account picker bottom sheet. */
    @MainThread
    public void clearWebSigninAccountPickerActiveDismissalCount() {
        ThreadUtils.assertOnUiThread();
        getProfilePrefs().clearPref(Pref.WEB_SIGNIN_ACCOUNT_PICKER_ACTIVE_DISMISSAL_COUNT);
    }
}
