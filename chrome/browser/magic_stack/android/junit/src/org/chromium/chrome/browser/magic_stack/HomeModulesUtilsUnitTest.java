// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.magic_stack;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.magic_stack.HomeModulesUtils.INVALID_IMPRESSION_COUNT_BEFORE_INTERACTION;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.components.prefs.PrefService;

/** Unit tests for {@link HomeModulesUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class HomeModulesUtilsUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private PrefService mPrefService;

    @Test
    public void testIncreaseAndGetImpressionCountBeforeInteraction() {
        @ModuleType int moduleType = ModuleType.TAB_GROUP_PROMO;
        verifyImpressionCountBeforeInteractionKeysDoNotExistInSharedPreference(moduleType);

        HomeModulesUtils.increaseImpressionCountBeforeInteraction(moduleType);
        assertEquals(1, HomeModulesUtils.getImpressionCountBeforeInteraction(moduleType));

        HomeModulesUtils.increaseImpressionCountBeforeInteraction(moduleType);
        assertEquals(2, HomeModulesUtils.getImpressionCountBeforeInteraction(moduleType));
    }

    @Test
    public void testAreCardsDisabledByPolicy() {
        // The policy is unset.
        assertFalse(HomeModulesUtils.areCardsDisabledByPolicy(mPrefService));

        when(mPrefService.isManagedPreference(Pref.NTP_MODULES_VISIBLE)).thenReturn(true);
        when(mPrefService.getBoolean(Pref.NTP_MODULES_VISIBLE)).thenReturn(true);
        assertFalse(HomeModulesUtils.areCardsDisabledByPolicy(mPrefService));

        when(mPrefService.getBoolean(Pref.NTP_MODULES_VISIBLE)).thenReturn(false);
        assertTrue(HomeModulesUtils.areCardsDisabledByPolicy(mPrefService));
    }

    @Test
    public void testAreCardsManagedByPolicy() {
        // The policy is unset, and the pref has its default value.
        when(mPrefService.getBoolean(Pref.NTP_MODULES_VISIBLE)).thenReturn(true);
        assertFalse(HomeModulesUtils.areCardsManagedByPolicy(mPrefService));

        when(mPrefService.isManagedPreference(Pref.NTP_MODULES_VISIBLE)).thenReturn(true);
        assertTrue(HomeModulesUtils.areCardsManagedByPolicy(mPrefService));
    }

    @Test
    public void testAreCardsEnabledByPolicy() {
        // The policy is unset, and the pref has its default value.
        when(mPrefService.getBoolean(Pref.NTP_MODULES_VISIBLE)).thenReturn(true);
        assertFalse(HomeModulesUtils.areCardsEnabledByPolicy(mPrefService));

        when(mPrefService.isManagedPreference(Pref.NTP_MODULES_VISIBLE)).thenReturn(true);
        assertTrue(HomeModulesUtils.areCardsEnabledByPolicy(mPrefService));

        when(mPrefService.getBoolean(Pref.NTP_MODULES_VISIBLE)).thenReturn(false);
        assertFalse(HomeModulesUtils.areCardsEnabledByPolicy(mPrefService));
    }

    private void verifyImpressionCountBeforeInteractionKeysDoNotExistInSharedPreference(
            @ModuleType int moduleType) {
        String moduleImpressionCountBeforeInteractionPreferenceKey =
                ChromePreferenceKeys.HOME_MODULES_IMPRESSION_COUNT_BEFORE_INTERACTION.createKey(
                        String.valueOf(moduleType));
        SharedPreferencesManager sharedPreferencesManager = ChromeSharedPreferences.getInstance();

        // Verifies that the impression count before interaction key doesn't exist.
        assertFalse(
                sharedPreferencesManager.contains(
                        moduleImpressionCountBeforeInteractionPreferenceKey));
        assertEquals(
                INVALID_IMPRESSION_COUNT_BEFORE_INTERACTION,
                sharedPreferencesManager.readInt(
                        moduleImpressionCountBeforeInteractionPreferenceKey,
                        INVALID_IMPRESSION_COUNT_BEFORE_INTERACTION));
    }
}
