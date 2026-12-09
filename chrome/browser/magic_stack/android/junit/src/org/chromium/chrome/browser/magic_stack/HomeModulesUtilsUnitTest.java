// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.magic_stack;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;

import static org.chromium.chrome.browser.magic_stack.HomeModulesUtils.INVALID_IMPRESSION_COUNT_BEFORE_INTERACTION;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;

/** Unit tests for {@link HomeModulesUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class HomeModulesUtilsUnitTest {
    @Test
    public void testIncreaseAndGetImpressionCountBeforeInteraction() {
        @ModuleType int moduleType = ModuleType.TAB_GROUP_PROMO;
        verifyImpressionCountBeforeInteractionKeysDoNotExistInSharedPreference(moduleType);

        HomeModulesUtils.increaseImpressionCountBeforeInteraction(moduleType);
        assertEquals(1, HomeModulesUtils.getImpressionCountBeforeInteraction(moduleType));

        HomeModulesUtils.increaseImpressionCountBeforeInteraction(moduleType);
        assertEquals(2, HomeModulesUtils.getImpressionCountBeforeInteraction(moduleType));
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
