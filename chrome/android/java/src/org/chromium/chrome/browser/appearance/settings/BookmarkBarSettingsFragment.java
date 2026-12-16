// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.appearance.settings;

import android.os.Bundle;

import androidx.annotation.VisibleForTesting;
import androidx.preference.Preference;

import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils.BookmarkBarSettingChangeOrigin;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.preferences.PrefServiceUtil;
import org.chromium.chrome.browser.settings.ChromeBaseSettingsFragment;
import org.chromium.chrome.browser.settings.ChromeManagedPreferenceDelegate;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.settings.search.ChromeBaseSearchIndexProvider;
import org.chromium.components.bookmarks.BookmarkBarVisibilityState;
import org.chromium.components.browser_ui.settings.CustomDividerFragment;
import org.chromium.components.browser_ui.settings.ManagedPreferenceDelegate;
import org.chromium.components.browser_ui.settings.SettingsUtils;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefChangeRegistrar.PrefObserver;

/** Fragment to manage bookmarks bar settings. */
@NullMarked
public class BookmarkBarSettingsFragment extends ChromeBaseSettingsFragment
        implements CustomDividerFragment {

    public static final String PREF_BOOKMARK_BAR = "bookmark_bar";
    @VisibleForTesting static final String PREF_MANAGED_DISCLAIMER_TEXT = "managed_disclaimer_text";

    private final SettableMonotonicObservableSupplier<String> mPageTitle =
            ObservableSuppliers.createMonotonic();
    private boolean mUseProfileUserPrefs;
    private @Nullable RadioButtonGroupBookmarkBarPreference mBookmarkBarPref;

    private @Nullable PrefChangeRegistrar mPrefChangeRegistrar;
    private @Nullable PrefObserver mPrefObserver;

    @Override
    public void onCreatePreferences(@Nullable Bundle savedInstanceState, @Nullable String rootKey) {
        mPageTitle.set(getString(R.string.bookmark_bar_settings_title));
        if (!AppearanceSettingsFragment.shouldShowBookmarkBarSubpage(getContext())) {
            // Activity/fragment restoration can recreate this fragment after device or flag
            // eligibility changes; onStart() finishes the page instead of asserting.
            return;
        }
        SettingsUtils.addPreferencesFromResource(this, R.xml.bookmark_bar_preferences);

        mUseProfileUserPrefs = BookmarkBarUtils.shouldUseProfileUserPrefs();
        initBookmarkBarPref();
    }

    @Override
    public void onDestroy() {
        super.onDestroy();

        if (mPrefChangeRegistrar != null) {
            mPrefChangeRegistrar.destroy();
            mPrefChangeRegistrar = null;
        }
    }

    @Override
    public void onStart() {
        super.onStart();
        if (!AppearanceSettingsFragment.shouldShowBookmarkBarSubpage(requireContext())) {
            SettingsNavigationFactory.createSettingsNavigation()
                    .finishCurrentSettings(
                            this, AppearanceSettingsFragment.class, /* parentArgs= */ null);
            return;
        }
        updateBookmarkBarPref();

        TrackerFactory.getTrackerForProfile(getProfile())
                .notifyEvent(EventConstants.SETTINGS_APPEARANCE_OPENED);
    }

    @Override
    public MonotonicObservableSupplier<String> getPageTitle() {
        return mPageTitle;
    }

    @Override
    public boolean hasDivider() {
        return false;
    }

    private void initBookmarkBarPref() {
        mBookmarkBarPref = findPreference(PREF_BOOKMARK_BAR);
        if (mBookmarkBarPref == null) return;

        ManagedPreferenceDelegate managedPrefDelegate = createManagedPreferenceDelegate();
        mBookmarkBarPref.setManagedPreferenceDelegate(managedPrefDelegate);

        Preference disclaimerPref = findPreference(PREF_MANAGED_DISCLAIMER_TEXT);
        if (disclaimerPref != null) {
            disclaimerPref.setVisible(
                    managedPrefDelegate.isPreferenceControlledByPolicy(mBookmarkBarPref));
        }

        mPrefObserver = this::updateBookmarkBarPref;
        mPrefChangeRegistrar = PrefServiceUtil.createFor(getProfile());
        mPrefChangeRegistrar.addObserver(
                mUseProfileUserPrefs
                        ? Pref.BOOKMARK_BAR_VISIBILITY_STATE
                        : Pref.BOOKMARK_BAR_DEVICE_VISIBILITY_STATE,
                mPrefObserver);
        mBookmarkBarPref.setOnPreferenceChangeListener(
                (pref, newValue) -> {
                    @BookmarkBarVisibilityState int state = (int) newValue;
                    if (mUseProfileUserPrefs) {
                        BookmarkBarUtils.setUserPrefsBookmarkBarVisibilityState(
                                getProfile(),
                                state,
                                BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
                    } else {
                        BookmarkBarUtils.setDevicePrefBookmarkBarVisibilityState(
                                getProfile(),
                                state,
                                BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
                    }
                    return true;
                });
        updateBookmarkBarPref();
    }

    private ChromeManagedPreferenceDelegate createManagedPreferenceDelegate() {
        return new ChromeManagedPreferenceDelegate(getProfile()) {
            // If true, helper methods in ManagedPreferencesUtils will disable the preference
            // and display the text "Managed by your organization" with the business icon.
            @Override
            public boolean isPreferenceControlledByPolicy(Preference preference) {
                return BookmarkBarUtils.isUserPrefsBookmarkBarVisibilityStateManagedByPolicy(
                        getProfile());
            }

            // If true, helper methods in ManagedPreferencesUtils will display the text
            // "Recommended by your organization" with the business icon.
            @Override
            public @Nullable Boolean isPreferenceRecommendation(Preference preference) {
                if (!BookmarkBarUtils.isUserPrefsBookmarkBarVisibilityStateRecommended(
                        getProfile())) {
                    // No recommendation exists.
                    return null;
                }

                // On tablets, we use non-syncing device prefs. This requires special
                // treatment for enterprise policies; which are bound to the synced prefs.
                // If a user has set a device pref value, we must compare that value to the
                // synced pref's recommended policy value directly.
                if (BookmarkBarUtils.hasUserSetDevicePrefBookmarkBarVisibilityState(getProfile())) {
                    return BookmarkBarUtils.getDevicePrefBookmarkBarVisibilityState(getProfile())
                            == BookmarkBarUtils
                                    .getUserPrefsBookmarkBarVisibilityStateRecommendedValue(
                                            getProfile());
                }

                // If the user has not set a device pref value (which is always the case on
                // Desktop), we can simply follow the standard UserPrefs flow.
                return BookmarkBarUtils
                        .isUserPrefsBookmarkBarVisibilityStateFollowingRecommendation(getProfile());
            }
        };
    }

    private void updateBookmarkBarPref() {
        if (mBookmarkBarPref == null) {
            return;
        }

        @BookmarkBarVisibilityState
        int state =
                mUseProfileUserPrefs
                        ? BookmarkBarUtils.getUserPrefsBookmarkBarVisibilityState(getProfile())
                        : BookmarkBarUtils.getDevicePrefBookmarkBarVisibilityState(getProfile());
        mBookmarkBarPref.setCheckedState(state);
    }

    @Override
    public @AnimationType int getAnimationType() {
        return AnimationType.PROPERTY;
    }

    public static final ChromeBaseSearchIndexProvider SEARCH_INDEX_DATA_PROVIDER =
            new ChromeBaseSearchIndexProvider(
                    BookmarkBarSettingsFragment.class.getName(),
                    ChromeBaseSearchIndexProvider.INDEX_OPT_OUT);

    @Nullable PrefObserver getPrefObserverForTesting() {
        return mPrefObserver;
    }
}
