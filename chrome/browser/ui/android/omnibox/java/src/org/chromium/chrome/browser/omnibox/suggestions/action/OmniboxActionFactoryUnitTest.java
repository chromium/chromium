// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions.action;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.content.ComponentName;
import android.content.Intent;
import android.content.IntentFilter;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.shadows.ShadowPackageManager;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.components.omnibox.SuggestTemplateInfoProtoIntDef.ActionType;
import org.chromium.components.omnibox.action.ActionPresentationMode;
import org.chromium.components.search_engines.StarterPackId;
import org.chromium.url.JUnitTestGURLs;

/** Tests for {@link OmniboxActionFactory}. */
@RunWith(BaseRobolectricTestRunner.class)
public class OmniboxActionFactoryUnitTest {
    private static final ComponentName DIALER_ACTIVITY =
            new ComponentName("com.example.dialer", "com.example.dialer.DialerActivity");

    private ShadowPackageManager mShadowPackageManager;

    @Before
    public void setUp() {
        OmniboxActionFactory.setDialerAvailableForTesting(null);
        mShadowPackageManager =
                Shadows.shadowOf(RuntimeEnvironment.getApplication().getPackageManager());
    }

    @Test
    public void omniboxPedalsDowncasting() {
        // The underlying code will throw if instance is not valid.
        // Checking for null in case that changes.
        assertNotNull(
                OmniboxPedal.from(
                        OmniboxActionFactory.buildOmniboxPedal(0, "hint", "accessibility", 1)));
    }

    @Test
    public void omniboxActionInSuggestDowncasting() {
        // The underlying code will throw if instance is not valid.
        // Checking for null in case that changes.
        assertNotNull(
                OmniboxActionInSuggest.from(
                        OmniboxActionFactory.buildActionInSuggest(
                                0,
                                "hint",
                                "accessibility",
                                ActionType.DIRECTIONS,
                                "url",
                                /* tabId= */ 0,
                                ActionPresentationMode.CHIP)));
    }

    @Test
    public void actionInSuggest_callActionNotCreatedWhenDialerUnavailable() {
        OmniboxActionFactory.setDialerAvailableForTesting(false);
        assertNull(
                OmniboxActionFactory.buildActionInSuggest(
                        0,
                        "hint",
                        "accessibility",
                        ActionType.CALL,
                        "url",
                        /* tabId= */ 0,
                        ActionPresentationMode.CHIP));
    }

    @Test
    public void actionInSuggest_callActionCreatedWhenDialerAvailable() {
        OmniboxActionFactory.setDialerAvailableForTesting(true);
        assertNotNull(
                OmniboxActionFactory.buildActionInSuggest(
                        0,
                        "hint",
                        "accessibility",
                        ActionType.CALL,
                        "url",
                        /* tabId= */ 0,
                        ActionPresentationMode.CHIP));
    }

    @Test
    public void actionInSuggest_callActionNotCreatedWhenDialerNotInitialized() {
        registerDialerActivity();
        assertNull(
                OmniboxActionFactory.buildActionInSuggest(
                        0,
                        "hint",
                        "accessibility",
                        ActionType.CALL,
                        "url",
                        /* tabId= */ 0,
                        ActionPresentationMode.CHIP));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void preloadDialerAvailability_populatesCacheAsynchronouslyWhenFlagEnabled() {
        registerDialerActivity();

        OmniboxActionFactory.preloadDialerAvailability();
        assertFalse(OmniboxActionFactory.isDialerAvailable());

        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(OmniboxActionFactory.isDialerAvailable());
        assertNotNull(
                OmniboxActionFactory.buildActionInSuggest(
                        0,
                        "hint",
                        "accessibility",
                        ActionType.CALL,
                        "url",
                        /* tabId= */ 0,
                        ActionPresentationMode.CHIP));

        // Verify the resolved result stays cached even after the dialer activity is removed.
        mShadowPackageManager.removeActivity(DIALER_ACTIVITY);
        OmniboxActionFactory.preloadDialerAvailability();
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(OmniboxActionFactory.isDialerAvailable());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void preloadDialerAvailability_populatesCacheSynchronouslyWhenFlagDisabled() {
        registerDialerActivity();

        OmniboxActionFactory.preloadDialerAvailability();
        assertTrue(OmniboxActionFactory.isDialerAvailable());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void preloadDialerAvailability_skipsQueryWhenAlreadyCached() {
        OmniboxActionFactory.setDialerAvailableForTesting(false);
        registerDialerActivity();

        OmniboxActionFactory.preloadDialerAvailability();
        RobolectricUtil.runAllBackgroundAndUi();
        assertFalse(OmniboxActionFactory.isDialerAvailable());
    }

    @Test
    public void siteSearchActionDowncasting() {
        // The underlying code will throw if instance is not valid.
        // Checking for null in case that changes.
        assertNotNull(
                OmniboxActionFactory.buildSiteSearchAction(
                        0, "hint", "accessibility", "keyword", StarterPackId.NONE));
    }

    @Test
    public void contextualSearchFulfillmentActionBuild() {
        assertNotNull(
                OmniboxActionFactory.buildOmniboxContextualSearchFulfillmentAction(
                        0, "hint", "accessibility", JUnitTestGURLs.SEARCH_URL));
    }

    private void registerDialerActivity() {
        mShadowPackageManager.addActivityIfNotPresent(DIALER_ACTIVITY);
        mShadowPackageManager.addIntentFilterForActivity(
                DIALER_ACTIVITY, new IntentFilter(Intent.ACTION_DIAL));
    }
}
