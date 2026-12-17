// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.magic_stack;

import static org.chromium.chrome.browser.magic_stack.HomeModulesUtils.getSettingsPreferenceKey;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.ObserverList;
import org.chromium.base.ResettersForTesting;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileKeyedMap;
import org.chromium.components.user_prefs.UserPrefs;

/**
 * Provides information regarding chrome home modules enabled states.
 *
 * <p>This class serves as a single chrome home modules setting logic gateway. There is one instance
 * per regular profile, shared with its off-the-record profiles.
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

    private static final ProfileKeyedMap<HomeModulesConfigManager> sProfileMap =
            new ProfileKeyedMap<>(
                    ProfileKeyedMap.ProfileSelection.REDIRECTED_TO_ORIGINAL,
                    ProfileKeyedMap.noRequiredCleanupAction());

    private static @Nullable HomeModulesConfigManager sInstanceForTesting;

    private final ObserverList<HomeModulesStateListener> mHomepageStateListeners;
    // The original profile.
    private final Profile mProfile;

    /** Returns the HomeModulesConfigManager of a profile. */
    public static HomeModulesConfigManager getForProfile(Profile profile) {
        if (sInstanceForTesting != null) return sInstanceForTesting;

        return sProfileMap.getForProfile(profile, HomeModulesConfigManager::new);
    }

    /**
     * @param profile The original profile of this instance.
     */
    @VisibleForTesting
    HomeModulesConfigManager(Profile profile) {
        mHomepageStateListeners = new ObserverList<>();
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
     * Returns the user preference for whether the given module type is enabled. Off-the-record
     * profiles share the value of the original profile.
     *
     * @param moduleType {@link ModuleType} needed to be notified to the listeners.
     */
    public boolean getPrefModuleTypeEnabled(@ModuleType int moduleType) {
        return UserPrefs.get(mProfile).getBoolean(getSettingsPreferenceKey(moduleType));
    }

    /**
     * Sets the user preference for whether the given module type is enabled. Off-the-record
     * profiles share the value of the original profile.
     *
     * @param moduleType {@link ModuleType} needed to be notified to the listeners.
     * @param enabled True is the module type is enabled.
     */
    public void setPrefModuleTypeEnabled(@ModuleType int moduleType, boolean enabled) {
        UserPrefs.get(mProfile).setBoolean(getSettingsPreferenceKey(moduleType), enabled);
        notifyModuleTypeUpdated(moduleType, enabled);
    }

    /**
     * Returns the user preference for whether all cards in the magic stack are enabled.
     * Off-the-record profiles share the value of the original profile.
     */
    public boolean getPrefAllCardsEnabled() {
        return UserPrefs.get(mProfile).getBoolean(Pref.MAGIC_STACK_HOME_MODULE_ENABLED);
    }

    /**
     * Sets the user preference for whether all cards in the magic stack are enabled. Off-the-record
     * profiles share the value of the original profile.
     *
     * @param enabled True is all cards are enabled.
     */
    public void setPrefAllCardsEnabled(boolean enabled) {
        UserPrefs.get(mProfile).setBoolean(Pref.MAGIC_STACK_HOME_MODULE_ENABLED, enabled);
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
        ResettersForTesting.register(sProfileMap::destroy);
    }

    Profile getProfileForTesting() {
        return mProfile;
    }
}
