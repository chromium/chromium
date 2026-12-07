// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.flags;

import static org.junit.Assert.fail;

import androidx.test.filters.MediumTest;

import org.junit.Assume;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.CommandLine;
import org.chromium.base.FeatureMap;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Restriction;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.components.cached_flags.CachedFlag;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.DeviceRestriction;

import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.Set;

/** Checks for app-level issues with flags. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class ChromeCachedFlagsTest {
    @Rule
    public AutoResetCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    // Baseline so that the test can be enabled and catch new violations.
    //
    // These flags are vulnerable to crbug.com/380111667: CachedFlags have different values in
    // first test of batch vs rest of batch.
    //
    // To fix, change the defaultValueInTests argument in the CachedFlag constructor to be the
    // same as the value set in fieldtrial_testing_config.json, then remove it from here. You
    // may need to update tests that break due to them using a different flag value after this
    // change.
    //
    // DO NOT ADD FLAGS TO THIS LIST.
    private static final Set<CachedFlag> BASELINE = Set.of();

    /**
     * Tests that the |defaultValueForTests| in the CachedFlag declaration matches
     * fieldtrial_testing_config.json.
     *
     * <p>Also breaks when the baseline contains unnecessary exceptions.
     *
     * <p>TODO(crbug.com/445490091): Write a test to ensure the |defaultValue| in the CachedFlag
     * declaration matches the default value in native.
     */
    @Test
    @MediumTest
    public void testValueIsConsistentWithDefault() {
        // In Chrome-branded builds, the fieldtrial_testing_config.json isn't applied, so
        // flag values may differ.
        Assume.assumeTrue(!BuildConfig.IS_CHROME_BRANDED);

        // If the switch --disable-field-trial-config is set, the fieldtrial_testing_config.json
        // isn't applied either.
        Assume.assumeTrue(!CommandLine.getInstance().hasSwitch("disable-field-trial-config"));

        mCtaTestRule.startOnBlankPage();

        List<List<CachedFlag>> allListsOfCachedFlags =
                new ArrayList<>(ChromeCachedFlags.LISTS_OF_CACHED_FLAGS_FULL_BROWSER);
        allListsOfCachedFlags.addAll(ChromeCachedFlags.LISTS_OF_CACHED_FLAGS_MINIMAL_BROWSER);

        List<String> notMatching = new ArrayList<>();
        List<String> notNeededInBaseline = new ArrayList<>();
        for (List<CachedFlag> listOfCachedFlags : allListsOfCachedFlags) {
            for (CachedFlag cachedFlag : listOfCachedFlags) {
                // Get the fieldtrial_testing_config.json value by calling the FeatureMap bypassing
                // ValuesReturned, SharedPreferences, going straight to native. This value might
                // not match CachedFlag.isEnabled() if, for example, the CachedFlag has been
                // checked before native.
                boolean jsonValue =
                        cachedFlag
                                .getFeatureMapForTesting()
                                .queryFeatureValueFromNative(cachedFlag.getFeatureName());
                boolean matches = cachedFlag.getDefaultValue() == jsonValue;
                if (BASELINE.contains(cachedFlag)) {
                    if (matches) {
                        notNeededInBaseline.add(cachedFlag.getFeatureName());
                    }
                } else {
                    if (!matches) {
                        notMatching.add(cachedFlag.getFeatureName());
                    }
                }
            }
        }

        if (!notMatching.isEmpty()) {
            fail(
                    "|defaultValueInTests| and fieldtrial_testing_config.json values do not match"
                            + " for flags: "
                            + String.join(", ", notMatching));
        }
        if (!notNeededInBaseline.isEmpty()) {
            fail("Flags not needed in baseline: " + String.join(", ", notNeededInBaseline));
        }
    }

    /**
     * Tests that the default value in tests in the sFlagsDefaultValuesInTests map matches the
     * fieldtrial_testing_config.json.
     *
     * <p>Restricted to phones because java_flag_generator assumes form_factor="phone" for
     * non-desktop Android builds.
     */
    @Test
    @MediumTest
    @Restriction({
        DeviceFormFactor.PHONE,
        DeviceRestriction.RESTRICTION_TYPE_NON_AUTO,
        DeviceRestriction.RESTRICTION_TYPE_NON_FOLDABLE,
    })
    public void testFlagsDefaultValuesInTestsAreConsistentWithFieldTrialTestingConfig() {
        // In Chrome-branded builds, the fieldtrial_testing_config.json isn't applied, so
        // flag values may differ.
        Assume.assumeTrue(!BuildConfig.IS_CHROME_BRANDED);

        // If the switch --disable-field-trial-config is set, the fieldtrial_testing_config.json
        // isn't applied either.
        Assume.assumeTrue(!CommandLine.getInstance().hasSwitch("disable-field-trial-config"));

        mCtaTestRule.startOnBlankPage();

        List<String> notMatching = new ArrayList<>();
        for (FeatureMap featureMap : ChromeCachedFlags.LIST_OF_FEATURE_MAPS) {
            Map<String, Boolean> defaultValuesMap = featureMap.getFlagsDefaultValuesInTests();
            if (defaultValuesMap == null) {
                continue;
            }
            for (Map.Entry<String, Boolean> defaultValueEntry : defaultValuesMap.entrySet()) {
                String featureName = defaultValueEntry.getKey();
                Boolean defaultValueInTests = defaultValueEntry.getValue();
                // Get the fieldtrial_testing_config.json value by getting the value from native.
                // Mutable flags are only supported on the UI thread, so query from the UI thread.
                boolean jsonValue =
                        ThreadUtils.runOnUiThreadBlocking(
                                () -> featureMap.queryFeatureValueFromNative(featureName));
                if (defaultValueInTests != jsonValue) {
                    notMatching.add(featureName);
                }
            }
        }

        if (!notMatching.isEmpty()) {
            fail(
                    "default value in tests returned by "
                            + "FooFeatureMap.getFlagsDefaultValuesInTests() and "
                            + "fieldtrial_testing_config.json value do not match for flags: "
                            + String.join(", ", notMatching));
        }
    }

    /**
     * Tests that the default value in tests in the sParamsDefaultValuesInTests map matches the
     * fieldtrial_testing_config.json.
     *
     * <p>Restricted to phones because java_flag_generator assumes form_factor="phone" for
     * non-desktop Android builds.
     */
    @Test
    @MediumTest
    @Restriction({
        DeviceFormFactor.PHONE,
        DeviceRestriction.RESTRICTION_TYPE_NON_AUTO,
        DeviceRestriction.RESTRICTION_TYPE_NON_FOLDABLE,
    })
    public void testParamsDefaultValuesInTestsAreConsistentWithFieldTrialTestingConfig() {
        // In Chrome-branded builds, the fieldtrial_testing_config.json isn't applied, so
        // param values may differ.
        Assume.assumeTrue(!BuildConfig.IS_CHROME_BRANDED);

        // If the switch --disable-field-trial-config is set, the fieldtrial_testing_config.json
        // isn't applied either.
        Assume.assumeTrue(!CommandLine.getInstance().hasSwitch("disable-field-trial-config"));

        mCtaTestRule.startOnBlankPage();

        List<String> notMatching = new ArrayList<>();
        for (FeatureMap featureMap : ChromeCachedFlags.LIST_OF_FEATURE_MAPS) {
            Map<String, Map<String, String>> defaultValuesMap =
                    featureMap.getParamsDefaultValuesInTests();
            if (defaultValuesMap == null) {
                continue;
            }
            for (Map.Entry<String, Map<String, String>> innerMapEntry :
                    defaultValuesMap.entrySet()) {
                String featureName = innerMapEntry.getKey();
                Map<String, String> innerMap = innerMapEntry.getValue();
                if (innerMap == null) {
                    continue;
                }
                for (Map.Entry<String, String> defaultValueEntry : innerMap.entrySet()) {
                    String paramName = defaultValueEntry.getKey();
                    String defaultValueInTests = defaultValueEntry.getValue();
                    String defaultValue = getParamDefaultValue(featureMap, featureName, paramName);
                    // Params queried through FeatureMap#getParamValueAs*() use the default values
                    // of their native params, which are not in getParamsDefaultValues(). For
                    // those, fall back to the default value in tests, so that only the values set
                    // in fieldtrial_testing_config.json are checked.
                    if (defaultValue == null) {
                        defaultValue = defaultValueInTests;
                    }
                    String jsonValue =
                            featureMap.getFieldTrialParamByFeatureAsString(
                                    featureName, paramName, defaultValue);
                    if (!defaultValueInTests.equals(jsonValue)) {
                        notMatching.add(featureName + "-" + paramName);
                    }
                }
            }
        }

        if (!notMatching.isEmpty()) {
            fail(
                    "default value in tests returned by "
                            + "FooFeatureMap.getParamsDefaultValuesInTests() and "
                            + "fieldtrial_testing_config.json value do not match for params: "
                            + String.join(", ", notMatching));
        }
    }

    /**
     * Returns the default value of the param in {@link FeatureMap#getParamsDefaultValues()}, or
     * null if the map does not contain the param.
     */
    private static @Nullable String getParamDefaultValue(
            FeatureMap featureMap, String featureName, String paramName) {
        Map<String, Map<String, String>> paramsDefaultValues = featureMap.getParamsDefaultValues();
        if (paramsDefaultValues == null) return null;
        Map<String, String> paramNameToDefaultValue = paramsDefaultValues.get(featureName);
        if (paramNameToDefaultValue == null) return null;
        return paramNameToDefaultValue.get(paramName);
    }
}
