// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.robolectric.common;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.android_webview.common.Flag;
import org.chromium.android_webview.common.FlagOverrideHelper;
import org.chromium.base.CommandLine;
import org.chromium.base.test.BaseRobolectricTestRunner;

import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/** Unit tests for FlagOverrideHelper. */
@RunWith(BaseRobolectricTestRunner.class)
public class FlagOverrideHelperTest {
    @Before
    public void setUp() {
        // Create a fresh CommandLine instance for each test.
        CommandLine.resetForTesting(true);
    }

    private static final Flag[] sMockFlagList = {
        Flag.commandLine("flag-1", "This is flag 1"),
        Flag.commandLine("flag-2", "This is flag 2"),
        Flag.commandLine("flag-3", "This is flag 3", "some-value"),
        Flag.baseFeature("feature-1", "This is feature 1"),
        Flag.baseFeature("feature-2", "This is feature 2"),
        Flag.baseFeature("feature-3", "This is feature 3")
                .withParam("param-1", "default-1", "opt-1")
                .withParam("param-2", 10, 20),
    };

    @SafeVarargs
    private <T> Set<T> arrayToSet(T... array) {
        return new HashSet<>(Arrays.asList(array));
    }

    private void assertFeaturesHelper(Set<String> expectedFeaturesSet, boolean enabled) {
        Set<String> actualFeaturesSet =
                new HashSet<>(
                        FlagOverrideHelper.getCommaDelimitedSwitchValue(
                                enabled ? "enable-features" : "disable-features"));
        Assert.assertEquals(
                String.format("Wrong set of %s features", enabled ? "enabled" : "disabled"),
                expectedFeaturesSet,
                actualFeaturesSet);
    }

    private void assertEnabledFeatures(Set<String> expectedFeaturesSet) {
        assertFeaturesHelper(expectedFeaturesSet, true);
    }

    private void assertDisabledFeatures(Set<String> expectedFeaturesSet) {
        assertFeaturesHelper(expectedFeaturesSet, false);
    }

    @Test
    public void testGetCommaDelimitedSwitchValue() {
        CommandLine.getInstance().appendSwitchWithValue("foo", "val1,val2");
        List<String> values = FlagOverrideHelper.getCommaDelimitedSwitchValue("foo");
        Assert.assertEquals(Arrays.asList("val1", "val2"), values);
    }

    @Test
    public void testSetCommaDelimitedSwitchValue() {
        FlagOverrideHelper.setCommaDelimitedSwitchValue("foo", Arrays.asList("val1", "val2"));
        Assert.assertEquals("val1,val2", CommandLine.getInstance().getSwitchValue("foo"));
    }

    @Test
    public void testUnknownFlag() {
        Map<String, Boolean> map = new HashMap<>();
        map.put("unknown-flag", true);
        FlagOverrideHelper helper = new FlagOverrideHelper(sMockFlagList);
        try {
            helper.applyFlagOverrides(map); // should throw an exception

            Assert.fail("Expected a RuntimeException for 'unknown-flag'");
        } catch (RuntimeException e) {
            // This is expected.
        }
    }

    @Test
    public void testAddFlag() {
        Map<String, Boolean> map = new HashMap<>();
        map.put("flag-1", true);
        FlagOverrideHelper helper = new FlagOverrideHelper(sMockFlagList);
        helper.applyFlagOverrides(map);
        Assert.assertTrue(
                "The 'flag-1' commandline flag should be applied",
                CommandLine.getInstance().hasSwitch("flag-1"));
    }

    @Test
    public void testAddFlag_noValue() {
        Map<String, Boolean> map = new HashMap<>();
        map.put("flag-1", true);
        FlagOverrideHelper helper = new FlagOverrideHelper(sMockFlagList);
        helper.applyFlagOverrides(map);
        Assert.assertTrue(
                "The 'flag-1' commandline flag should be applied",
                CommandLine.getInstance().hasSwitch("flag-1"));
        Assert.assertNull(
                "The 'flag-1' commandline flag should not have a value",
                CommandLine.getInstance().getSwitchValue("flag-1"));
    }

    @Test
    public void testAddFlag_withValue() {
        Map<String, Boolean> map = new HashMap<>();
        map.put("flag-3", true);
        FlagOverrideHelper helper = new FlagOverrideHelper(sMockFlagList);
        helper.applyFlagOverrides(map);
        Assert.assertEquals(
                "The 'flag-3' commandline flag should have a value",
                "some-value",
                CommandLine.getInstance().getSwitchValue("flag-3"));
    }

    @Test
    public void testRemoveFlag_notYetAdded() {
        Map<String, Boolean> map = new HashMap<>();
        map.put("flag-2", false);
        FlagOverrideHelper helper = new FlagOverrideHelper(sMockFlagList);
        helper.applyFlagOverrides(map);
        Assert.assertFalse(
                "The 'flag-2' commandline flag should not be applied",
                CommandLine.getInstance().hasSwitch("flag-2"));
    }

    @Test
    public void testRemoveFlag_alreadyAdded() {
        CommandLine.getInstance().appendSwitch("flag-2");
        Map<String, Boolean> map = new HashMap<>();
        map.put("flag-2", false);
        FlagOverrideHelper helper = new FlagOverrideHelper(sMockFlagList);
        helper.applyFlagOverrides(map);
        Assert.assertFalse(
                "The 'flag-2' commandline flag should not be applied",
                CommandLine.getInstance().hasSwitch("flag-2"));
    }

    @Test
    public void testEnableBaseFeature_notYetEnabled() {
        Map<String, Boolean> map = new HashMap<>();
        map.put("feature-1", true);
        FlagOverrideHelper helper = new FlagOverrideHelper(sMockFlagList);
        helper.applyFlagOverrides(map);

        assertEnabledFeatures(arrayToSet("feature-1"));
        assertDisabledFeatures(arrayToSet());
    }

    @Test
    public void testEnableBaseFeature_multiple() {
        Map<String, Boolean> map = new HashMap<>();
        map.put("feature-1", true);
        map.put("feature-2", true);
        FlagOverrideHelper helper = new FlagOverrideHelper(sMockFlagList);
        helper.applyFlagOverrides(map);

        assertEnabledFeatures(arrayToSet("feature-1", "feature-2"));
        assertDisabledFeatures(arrayToSet());
    }

    @Test
    public void testEnableBaseFeature_alreadyEnabled() {
        Map<String, Boolean> map = new HashMap<>();
        map.put("feature-1", true);
        FlagOverrideHelper helper = new FlagOverrideHelper(sMockFlagList);
        CommandLine.getInstance().appendSwitchWithValue("enable-features", "feature-1");
        helper.applyFlagOverrides(map);

        assertEnabledFeatures(arrayToSet("feature-1"));
        assertDisabledFeatures(arrayToSet());
    }

    @Test
    public void testEnableBaseFeature_alreadyDisabled() {
        Map<String, Boolean> map = new HashMap<>();
        map.put("feature-1", true);
        FlagOverrideHelper helper = new FlagOverrideHelper(sMockFlagList);
        CommandLine.getInstance().appendSwitchWithValue("disable-features", "feature-1");
        helper.applyFlagOverrides(map);

        assertEnabledFeatures(arrayToSet("feature-1"));
        assertDisabledFeatures(arrayToSet());
    }

    @Test
    public void testDisableBaseFeature_notYetEnabled() {
        Map<String, Boolean> map = new HashMap<>();
        map.put("feature-2", false);
        FlagOverrideHelper helper = new FlagOverrideHelper(sMockFlagList);
        helper.applyFlagOverrides(map);

        assertEnabledFeatures(arrayToSet());
        assertDisabledFeatures(arrayToSet("feature-2"));
    }

    @Test
    public void testDisableBaseFeature_multiple() {
        Map<String, Boolean> map = new HashMap<>();
        map.put("feature-1", false);
        map.put("feature-2", false);
        FlagOverrideHelper helper = new FlagOverrideHelper(sMockFlagList);
        helper.applyFlagOverrides(map);

        assertEnabledFeatures(arrayToSet());
        assertDisabledFeatures(arrayToSet("feature-1", "feature-2"));
    }

    @Test
    public void testDisableBaseFeature_alreadyEnabled() {
        Map<String, Boolean> map = new HashMap<>();
        map.put("feature-2", false);
        FlagOverrideHelper helper = new FlagOverrideHelper(sMockFlagList);
        CommandLine.getInstance().appendSwitchWithValue("enable-features", "feature-2");
        helper.applyFlagOverrides(map);

        assertEnabledFeatures(arrayToSet());
        assertDisabledFeatures(arrayToSet("feature-2"));
    }

    @Test
    public void testDisableBaseFeature_alreadyDisabled() {
        Map<String, Boolean> map = new HashMap<>();
        map.put("feature-2", false);
        FlagOverrideHelper helper = new FlagOverrideHelper(sMockFlagList);
        CommandLine.getInstance().appendSwitchWithValue("disable-features", "feature-2");
        helper.applyFlagOverrides(map);

        assertEnabledFeatures(arrayToSet());
        assertDisabledFeatures(arrayToSet("feature-2"));
    }

    @Test
    public void testLotsOfFlagsAndFeatures() {
        Map<String, Boolean> map = new HashMap<>();
        map.put("flag-1", true);
        map.put("flag-2", false);
        map.put("feature-1", true);
        map.put("feature-2", false);
        FlagOverrideHelper helper = new FlagOverrideHelper(sMockFlagList);
        helper.applyFlagOverrides(map);

        Assert.assertTrue(
                "The 'flag-1' commandline flag should be applied",
                CommandLine.getInstance().hasSwitch("flag-1"));
        Assert.assertFalse(
                "The 'flag-2' commandline flag should not be applied",
                CommandLine.getInstance().hasSwitch("flag-2"));
        assertEnabledFeatures(arrayToSet("feature-1"));
        assertDisabledFeatures(arrayToSet("feature-2"));
    }

    @Test
    public void testMultipleOverrides() {
        Map<String, Boolean> map1 = new HashMap<>();
        map1.put("flag-1", true);
        map1.put("flag-2", false);
        map1.put("feature-1", true);
        map1.put("feature-2", false);
        FlagOverrideHelper helper1 = new FlagOverrideHelper(sMockFlagList);
        helper1.applyFlagOverrides(map1);

        Assert.assertTrue(
                "The 'flag-1' commandline flag should be applied",
                CommandLine.getInstance().hasSwitch("flag-1"));
        Assert.assertFalse(
                "The 'flag-2' commandline flag should not be applied",
                CommandLine.getInstance().hasSwitch("flag-2"));
        Assert.assertFalse(
                "The 'flag-3' commandline flag should be off by default",
                CommandLine.getInstance().hasSwitch("flag-3"));
        assertEnabledFeatures(arrayToSet("feature-1"));
        assertDisabledFeatures(arrayToSet("feature-2"));

        Map<String, Boolean> map2 = new HashMap<>();
        // Try a variety of ways to override.
        map2.put("flag-1", !map1.get("flag-1")); // invert the switch value
        map2.put("flag-2", map1.get("flag-2")); // keep the same switch value
        // Don't do anything with feature-1
        map2.put("feature-2", !map1.get("feature-2")); // invert the feature value
        map2.put("flag-3", true); // add a new flag
        FlagOverrideHelper helper2 = new FlagOverrideHelper(sMockFlagList);
        helper2.applyFlagOverrides(map2);

        Assert.assertFalse(
                "The 'flag-1' commandline flag should be removed by the second FlagOverrideHelper",
                CommandLine.getInstance().hasSwitch("flag-1"));
        Assert.assertFalse(
                "The 'flag-2' commandline flag should not be applied by the second"
                        + " FlagOverrideHelper",
                CommandLine.getInstance().hasSwitch("flag-2"));
        Assert.assertTrue(
                "The 'flag-3' commandline flag should be added by the second FlagOverrideHelper",
                CommandLine.getInstance().hasSwitch("flag-3"));
        assertEnabledFeatures(arrayToSet("feature-1", "feature-2"));
    }

    @Test
    public void testEnableBaseFeature_withParams() {
        Map<String, Boolean> flagOverrides = new HashMap<>();
        flagOverrides.put("feature-3", true);

        Map<String, String> paramOverrides = new HashMap<>();
        paramOverrides.put("feature-3:param-1", "opt-1");
        paramOverrides.put("feature-3:param-2", "20");

        FlagOverrideHelper helper = new FlagOverrideHelper(sMockFlagList);
        helper.applyFlagOverrides(flagOverrides, paramOverrides);

        assertEnabledFeatures(arrayToSet("feature-3:param-1/opt-1/param-2/20"));
        assertDisabledFeatures(arrayToSet());
    }

    @Test
    public void testEnableBaseFeature_withDefaultParams() {
        Map<String, Boolean> flagOverrides = new HashMap<>();
        flagOverrides.put("feature-3", true);

        Map<String, String> paramOverrides = new HashMap<>();
        paramOverrides.put("feature-3:param-1", "opt-1");

        FlagOverrideHelper helper = new FlagOverrideHelper(sMockFlagList);
        helper.applyFlagOverrides(flagOverrides, paramOverrides);

        assertEnabledFeatures(arrayToSet("feature-3:param-1/opt-1/param-2/10"));
        assertDisabledFeatures(arrayToSet());
    }

    @Test
    public void testDisableBaseFeature_alreadyEnabledWithParams() {
        CommandLine.getInstance()
                .appendSwitchWithValue("enable-features", "feature-3:param-1/opt-1/param-2/20");

        Map<String, Boolean> flagOverrides = new HashMap<>();
        flagOverrides.put("feature-3", false);

        FlagOverrideHelper helper = new FlagOverrideHelper(sMockFlagList);
        helper.applyFlagOverrides(flagOverrides, new HashMap<>());

        assertEnabledFeatures(arrayToSet());
        assertDisabledFeatures(arrayToSet("feature-3"));
    }
}
