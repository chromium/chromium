// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.edge_to_edge;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowBuild;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.ui.test.util.DeviceRestriction;

@RunWith(BaseRobolectricTestRunner.class)
@Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
@Config(shadows = ShadowBuild.class)
public class EdgeToEdgeFieldTrialUnitTest {

    @Before
    public void setup() {
        EdgeToEdgeFieldTrialImpl.clearInstanceForTesting();
    }

    // No provided override, the fieldtrial will use the default.
    @Test
    @Config(sdk = 30)
    public void noOverrides_meetMinVersion() {
        assertTrue(
                "Default manufacturer has min version override as 30.",
                EdgeToEdgeFieldTrialImpl.getBottomChinOverrides()
                        .isEnabledForManufacturerVersion());
    }

    // Pinned to SDK 29 because the test expects the feature to be
    // disabled below SDK 30.
    @Config(sdk = BaseRobolectricTestRunner.MIN_SDK)
    @Test
    public void noOverrides_notMeetMinVersion() {
        assertFalse(
                "Default manufacturer has min version override as 30.",
                EdgeToEdgeFieldTrialImpl.getBottomChinOverrides()
                        .isEnabledForManufacturerVersion());
    }

    @Test
    @Config(sdk = 30)
    public void overrides_notMeetMinVersion() {
        EdgeToEdgeFieldTrialImpl.setBottomChinOverridesForTesting("foo,bar", "31,32");
        var instance = EdgeToEdgeFieldTrialImpl.getBottomChinOverrides();
        assertTrue(
                "Default have no min version override.",
                instance.isEnabledForManufacturerVersion());

        instance.resetCacheForTesting();
        ShadowBuild.setManufacturer("foo");
        assertFalse(
                "foo has min version override as 31.", instance.isEnabledForManufacturerVersion());

        instance.resetCacheForTesting();
        ShadowBuild.setManufacturer("bar");
        assertFalse(
                "bar has min version override as 32.", instance.isEnabledForManufacturerVersion());

        instance.resetCacheForTesting();
        ShadowBuild.setManufacturer("baz");
        assertTrue(
                "baz is not on the override list and should use default as 30.",
                instance.isEnabledForManufacturerVersion());
    }

    @Test
    @Config(sdk = 31)
    public void overrides_someMeetMinVersion() {
        EdgeToEdgeFieldTrialImpl.setBottomChinOverridesForTesting("foo,bar", "31,32");
        var instance = EdgeToEdgeFieldTrialImpl.getBottomChinOverrides();
        assertTrue(
                "Default have no min version override.",
                instance.isEnabledForManufacturerVersion());

        instance.resetCacheForTesting();
        ShadowBuild.setManufacturer("foo");
        assertTrue(
                "foo has min version override as 31.", instance.isEnabledForManufacturerVersion());

        instance.resetCacheForTesting();
        ShadowBuild.setManufacturer("bar");
        assertFalse(
                "bar has min version override as 32.", instance.isEnabledForManufacturerVersion());

        instance.resetCacheForTesting();
        ShadowBuild.setManufacturer("baz");
        assertTrue(
                "baz is not on the override list and should use default as 30.",
                instance.isEnabledForManufacturerVersion());
    }

    @Test
    @Config(sdk = 32)
    public void overrides_meetMinVersion() {
        EdgeToEdgeFieldTrialImpl.setBottomChinOverridesForTesting("foo,bar", "31,32");
        var instance = EdgeToEdgeFieldTrialImpl.getBottomChinOverrides();
        assertTrue(
                "Default have no min version override.",
                instance.isEnabledForManufacturerVersion());

        instance.resetCacheForTesting();
        ShadowBuild.setManufacturer("foo");
        assertTrue(
                "foo has min version override as 31.", instance.isEnabledForManufacturerVersion());

        instance.resetCacheForTesting();
        ShadowBuild.setManufacturer("bar");
        assertTrue(
                "bar has min version override as 32.", instance.isEnabledForManufacturerVersion());

        instance.resetCacheForTesting();
        ShadowBuild.setManufacturer("baz");
        assertTrue(
                "baz is not on the override list and should use default as 30.",
                instance.isEnabledForManufacturerVersion());
    }

    @Test
    @Config(sdk = 34)
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_EVERYWHERE_FULL_ROLLOUT)
    public void defaultEverywhereOverrides_fullRollout_ignoresOemList() {
        ShadowBuild.setManufacturer("realme");
        assertTrue(
                "With full rollout, realme should use the default min version (30).",
                EdgeToEdgeFieldTrialImpl.getEverywhereOverrides()
                        .isEnabledForManufacturerVersion());
    }

    @Test
    @Config(sdk = 34)
    @DisableFeatures(ChromeFeatureList.EDGE_TO_EDGE_EVERYWHERE_FULL_ROLLOUT)
    public void defaultEverywhereOverrides_fullRolloutDisabled_appliesOemList() {
        ShadowBuild.setManufacturer("realme");
        assertFalse(
                "Without full rollout, realme has min version override as 35.",
                EdgeToEdgeFieldTrialImpl.getEverywhereOverrides()
                        .isEnabledForManufacturerVersion());

        EdgeToEdgeFieldTrialImpl.clearInstanceForTesting();
        ShadowBuild.setManufacturer("foo");
        assertTrue(
                "foo is not on the override list and should use default as 30.",
                EdgeToEdgeFieldTrialImpl.getEverywhereOverrides()
                        .isEnabledForManufacturerVersion());
    }

    @Test
    @Config(sdk = 32)
    public void override_e2eEverywhere() {
        EdgeToEdgeFieldTrialImpl.setEverywhereOverridesForTesting("foo,bar", "31,32");
        var instance = EdgeToEdgeFieldTrialImpl.getEverywhereOverrides();
        assertTrue(
                "Default have no min version override.",
                instance.isEnabledForManufacturerVersion());

        instance.resetCacheForTesting();
        ShadowBuild.setManufacturer("foo");
        assertTrue(
                "foo has min version override as 31.", instance.isEnabledForManufacturerVersion());

        instance.resetCacheForTesting();
        ShadowBuild.setManufacturer("bar");
        assertTrue(
                "bar has min version override as 32.", instance.isEnabledForManufacturerVersion());
    }

    @Test
    @Config(sdk = 31)
    public void override_e2eEverywhereAndBottomChin() {
        EdgeToEdgeFieldTrialImpl.setBottomChinOverridesForTesting("foo", "32");

        EdgeToEdgeFieldTrialImpl.setEverywhereOverridesForTesting("foo", "30");

        var bottomChinOverride = EdgeToEdgeFieldTrialImpl.getBottomChinOverrides();
        var everywhereOverrides = EdgeToEdgeFieldTrialImpl.getEverywhereOverrides();
        assertTrue(
                "Default have no min version override for bottom chin. Use 30.",
                bottomChinOverride.isEnabledForManufacturerVersion());
        assertTrue(
                "Default have no min version override for e2e everywhere. Use 30.",
                everywhereOverrides.isEnabledForManufacturerVersion());

        bottomChinOverride.resetCacheForTesting();
        everywhereOverrides.resetCacheForTesting();

        ShadowBuild.setManufacturer("foo");
        assertFalse(
                "foo has min version override as 32 for bottom chin.",
                bottomChinOverride.isEnabledForManufacturerVersion());
        assertTrue(
                "foo has min version override as 30 for everywhere.",
                everywhereOverrides.isEnabledForManufacturerVersion());
    }

    // Pinned to SDK 29 because the test expects the feature to be
    // disabled below SDK 30.
    @Config(sdk = BaseRobolectricTestRunner.MIN_SDK)
    @Test
    public void testInvalidInputs_unevenLength() {
        EdgeToEdgeFieldTrialImpl.setBottomChinOverridesForTesting("foobar", "1,2");
        ShadowBuild.setManufacturer("foobar");
        assertFalse(
                "Invalid override is ignored.",
                EdgeToEdgeFieldTrialImpl.getBottomChinOverrides()
                        .isEnabledForManufacturerVersion());
    }

    // Pinned to SDK 29 because the test expects the feature to be
    // disabled below SDK 30.
    @Config(sdk = BaseRobolectricTestRunner.MIN_SDK)
    @Test
    public void testInvalidInputs_unevenLength_2() {
        EdgeToEdgeFieldTrialImpl.setBottomChinOverridesForTesting("foo,bar", "1");
        ShadowBuild.setManufacturer("foo");
        assertFalse(
                "Invalid override is ignored.",
                EdgeToEdgeFieldTrialImpl.getBottomChinOverrides()
                        .isEnabledForManufacturerVersion());
    }

    // Pinned to SDK 29 because the test expects the feature to be
    // disabled below SDK 30.
    @Config(sdk = BaseRobolectricTestRunner.MIN_SDK)
    @Test
    public void testInvalidInputs_versionInvalid() {
        EdgeToEdgeFieldTrialImpl.setBottomChinOverridesForTesting("foo,bar", "1,a");
        ShadowBuild.setManufacturer("foo");
        assertFalse(
                "Invalid override is ignored.",
                EdgeToEdgeFieldTrialImpl.getBottomChinOverrides()
                        .isEnabledForManufacturerVersion());
    }
}
