// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.magic_stack;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.magic_stack.HomeModulesUtils.getSettingsPreferenceKey;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.ObserverList;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.PreNativeProfileKeyedMap;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileKeyedMap;
import org.chromium.components.user_prefs.UserPrefs;

/**
 * Provides information regarding chrome home modules enabled states.
 *
 * <p>This class serves as a single chrome home modules setting logic gateway. There is one instance
 * per regular profile, shared with its off-the-record profiles. When AndroidMultiprofile is
 * disabled, all profiles share a single instance.
 */
@NullMarked
public class HomeModulesConfigManager {
    /** An interface to use for getting home modules related updates. */
    public interface HomeModulesStateListener {
        /** Called when the home modules' specific module type is disabled or enabled. */
        default void onModuleConfigChanged(@ModuleType int moduleType, boolean isEnabled) {}

        /** Called when the "all cards" switch is disabled or enabled. */
        default void allCardsConfigChanged(boolean isEnabled) {}
    }

    private static PreNativeProfileKeyedMap<HomeModulesConfigManager> sProfileMap =
            createProfileMap();

    private static @Nullable HomeModulesConfigManager sInstanceForTesting;

    // TODO(crbug.com/579838538): Make the preference keys profile-scoped. Until then, all
    // profiles share the same values, but a change only notifies the listeners of the instance
    // that made it. The pre-native instance only gets its profile in initForProfile() once native
    // has added that profile, so until then it will need to know the profile whose keys it reads,
    // e.g. from ProfileManager#getLastUsedProfileBaseName().
    private final SharedPreferencesManager mSharedPreferencesManager;
    private final ObserverList<HomeModulesStateListener> mHomepageStateListeners;

    // The original profile. Null for the pre-native instance until it is moved to its profile, and
    // for the single instance when AndroidMultiprofile is disabled until the map gives it its
    // profile, see PreNativeProfileKeyedMap.
    private @Nullable Profile mProfile;

    /**
     * Returns the HomeModulesConfigManager of a profile.
     *
     * @param profile The profile, or null before native is initialized for the profile that Chrome
     *     is expected to start with, see {@link PreNativeProfileKeyedMap}.
     */
    public static HomeModulesConfigManager getForProfile(@Nullable Profile profile) {
        if (sInstanceForTesting != null) return sInstanceForTesting;

        return sProfileMap.getForProfile(profile);
    }

    private static PreNativeProfileKeyedMap<HomeModulesConfigManager> createProfileMap() {
        return new PreNativeProfileKeyedMap<>(
                ProfileKeyedMap.ProfileSelection.REDIRECTED_TO_ORIGINAL,
                HomeModulesConfigManager::new,
                HomeModulesConfigManager::initForProfile,
                ProfileKeyedMap.noRequiredCleanupAction());
    }

    /**
     * @param profile The original profile of this instance, or null for the pre-native instance, or
     *     for the single instance when AndroidMultiprofile is disabled, see {@link
     *     PreNativeProfileKeyedMap}.
     */
    @VisibleForTesting
    HomeModulesConfigManager(@Nullable Profile profile) {
        mSharedPreferencesManager = ChromeSharedPreferences.getInstance();
        mHomepageStateListeners = new ObserverList<>();
        if (profile != null) initForProfile(profile);
    }

    /**
     * Does the profile-dependent setup, from the constructor, or when the map gives the pre-native
     * instance, or the single instance when AndroidMultiprofile is disabled, its profile.
     */
    private void initForProfile(Profile profile) {
        assert mProfile == null;
        mProfile = profile;
    }

    /**
     * Adds a {@link HomeModulesStateListener} to receive updates when the home modules state
     * changes.
     */
    public void addListener(HomeModulesStateListener listener) {
        mHomepageStateListeners.addObserver(listener);
    }

    /**
     * Removes the given listener from the state listener list.
     *
     * @param listener The listener to remove.
     */
    public void removeListener(HomeModulesStateListener listener) {
        mHomepageStateListeners.removeObserver(listener);
    }

    /**
     * Notifies any listeners about a chrome home modules state change.
     *
     * @param moduleType {@link ModuleType} needed to be notified to the listeners.
     * @param enabled True is the module type is enabled.
     */
    private void notifyModuleTypeUpdated(@ModuleType int moduleType, boolean enabled) {
        for (HomeModulesStateListener listener : mHomepageStateListeners) {
            listener.onModuleConfigChanged(moduleType, enabled);
        }
    }

    /**
     * Returns the user preference for whether the given module type is enabled.
     *
     * @param moduleType {@link ModuleType} needed to be notified to the listeners.
     */
    public boolean getPrefModuleTypeEnabled(@ModuleType int moduleType) {
        return mSharedPreferencesManager.readBoolean(getSettingsPreferenceKey(moduleType), true);
    }

    /**
     * Sets the user preference for whether the given module type is enabled.
     *
     * @param moduleType {@link ModuleType} needed to be notified to the listeners.
     * @param enabled True is the module type is enabled.
     */
    public void setPrefModuleTypeEnabled(@ModuleType int moduleType, boolean enabled) {
        mSharedPreferencesManager.writeBoolean(getSettingsPreferenceKey(moduleType), enabled);
        notifyModuleTypeUpdated(moduleType, enabled);
    }

    /**
     * Returns the user preference for whether all cards in the magic stack are enabled.
     * Off-the-record profiles share the value of the original profile.
     */
    public boolean getPrefAllCardsEnabled() {
        return UserPrefs.get(assumeNonNull(mProfile))
                .getBoolean(Pref.MAGIC_STACK_HOME_MODULE_ENABLED);
    }

    /**
     * Sets the user preference for whether all cards in the magic stack are enabled. Off-the-record
     * profiles share the value of the original profile.
     *
     * @param enabled True is all cards are enabled.
     */
    public void setPrefAllCardsEnabled(boolean enabled) {
        UserPrefs.get(assumeNonNull(mProfile))
                .setBoolean(Pref.MAGIC_STACK_HOME_MODULE_ENABLED, enabled);
        for (HomeModulesStateListener listener : mHomepageStateListeners) {
            listener.allCardsConfigChanged(enabled);
        }
    }

    /** Sets a mocked instance for testing, returned for all profiles. */
    public static void setInstanceForTesting(HomeModulesConfigManager instance) {
        sInstanceForTesting = instance;
        ResettersForTesting.register(() -> sInstanceForTesting = null);
    }

    /** Clears the instances of all profiles after the test, for tests that use real instances. */
    public static void resetProfileMapAfterTestForTesting() {
        ResettersForTesting.register(
                () -> {
                    sProfileMap.destroy();
                    sProfileMap = createProfileMap();
                });
    }

    @Nullable Profile getProfileForTesting() {
        return mProfile;
    }
}
