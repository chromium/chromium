// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.test;

import static org.chromium.android_webview.test.OnlyRunIn.ProcessMode.EITHER_PROCESS;

import androidx.annotation.Nullable;
import androidx.test.filters.MediumTest;

import org.junit.Assert;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.Parameterized;
import org.junit.runners.Parameterized.UseParametersRunnerFactory;

import org.chromium.android_webview.common.AwFeatureMap;
import org.chromium.android_webview.common.AwFeatures;
import org.chromium.android_webview.common.WebViewCachedFlags;
import org.chromium.android_webview.common.variations.VariationsUtils;
import org.chromium.android_webview.proto.AwVariationsSeedOuterClass.AwVariationsSeed;
import org.chromium.android_webview.test.util.VariationsTestUtils;
import org.chromium.android_webview.variations.VariationsSeedLoader;
import org.chromium.base.FieldTrialList;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.InMemorySharedPreferences;
import org.chromium.components.variations.LayerOuterClass.Layer;
import org.chromium.components.variations.LayerOuterClass.Layer.EntropyMode;
import org.chromium.components.variations.LayerOuterClass.Layer.LayerMember;
import org.chromium.components.variations.LayerOuterClass.Layer.LayerMember.SlotRange;
import org.chromium.components.variations.LayerOuterClass.LayerMemberReference;
import org.chromium.components.variations.StudyOuterClass.Study;
import org.chromium.components.variations.StudyOuterClass.Study.ActivationType;
import org.chromium.components.variations.StudyOuterClass.Study.Channel;
import org.chromium.components.variations.StudyOuterClass.Study.Consistency;
import org.chromium.components.variations.StudyOuterClass.Study.Experiment;
import org.chromium.components.variations.StudyOuterClass.Study.Experiment.FeatureAssociation;
import org.chromium.components.variations.StudyOuterClass.Study.Filter;
import org.chromium.components.variations.StudyOuterClass.Study.Platform;
import org.chromium.components.variations.VariationsSeedOuterClass.VariationsSeed;
import org.chromium.components.variations.VariationsSwitches;

import java.io.FileOutputStream;
import java.io.IOException;
import java.util.Date;

/** Tests that seeds saved to disk get loaded correctly on WebView startup. */
@RunWith(Parameterized.class)
@UseParametersRunnerFactory(AwJUnit4ClassRunnerWithParameters.Factory.class)
@OnlyRunIn(EITHER_PROCESS) // These tests don't use the renderer process
public class VariationsTest extends AwParameterizedTest {
    @Rule public AwActivityTestRule mActivityTestRule;

    public VariationsTest(AwSettingsMutation param) {
        mActivityTestRule =
                new AwActivityTestRule(param.getMutation()) {
                    @Override
                    public boolean needsBrowserProcessStarted() {
                        // Don't start the browser process automatically so we can do some setup in
                        // the test beforehand.
                        return false;
                    }
                };
    }

    private void createAndLoadSeedFile(VariationsSeed seed) throws IOException {
        createAndLoadSeedFile(
                seed,
                /* lowEntropySource= */ -1,
                /* legacyLimitedEntropyRandomizationSource= */ null);
    }

    // `legacyLimitedEntropyRandomizationSource`, if non-null, is written into the seed file the way
    // older versions did, to verify that it is ignored.
    @SuppressWarnings("deprecation") // Writes a legacy limited entropy randomization source.
    private void createAndLoadSeedFile(
            VariationsSeed seed,
            int lowEntropySource,
            @Nullable String legacyLimitedEntropyRandomizationSource)
            throws IOException {
        // Disable seed verification so we don't reject the fake seed created below.
        VariationsTestUtils.disableSignatureVerificationForTesting();

        // Write a fake seed to disk.
        AwVariationsSeed.Builder builder =
                AwVariationsSeed.newBuilder()
                        .setSignature("")
                        .setCountry("US")
                        .setDate(new Date().getTime())
                        .setIsGzipCompressed(false)
                        .setSeedData(seed.toByteString());
        if (lowEntropySource != -1) {
            builder.setLowEntropySource(lowEntropySource);
        }
        if (legacyLimitedEntropyRandomizationSource != null) {
            builder.setLimitedEntropyRandomizationSource(legacyLimitedEntropyRandomizationSource);
        }
        try (FileOutputStream out = new FileOutputStream(VariationsUtils.getNewSeedFile())) {
            builder.build().writeTo(out);
        }

        // Because our tests bypass WebView's glue layer, we need to load the seed manually.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    VariationsSeedLoader loader = new VariationsSeedLoader();
                    loader.startVariationsInit();
                    loader.finishVariationsInit();
                });
    }

    @Test
    @MediumTest
    // This flag forces the variations service to load the seed file from disk rather than using
    // fieldtrial_testing_config.json.
    @CommandLineFlags.Add(VariationsSwitches.DISABLE_FIELD_TRIAL_TESTING_CONFIG)
    public void testFeatureEnabled() throws Exception {
        try {
            Experiment launchGroup =
                    Experiment.newBuilder()
                            .setName("Launched")
                            .setProbabilityWeight(100)
                            .setFeatureAssociation(
                                    FeatureAssociation.newBuilder()
                                            .addEnableFeature(AwFeatures.WEBVIEW_TEST_FEATURE))
                            .build();
            VariationsSeed seed =
                    VariationsSeed.newBuilder()
                            .addStudy(
                                    Study.newBuilder()
                                            .setName("TestStudy")
                                            .addExperiment(launchGroup))
                            .build();
            WebViewCachedFlags.initForTesting(new InMemorySharedPreferences());
            createAndLoadSeedFile(seed);

            // The seed should be loaded during browser process startup.
            mActivityTestRule.startBrowserProcess();

            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        Assert.assertTrue(
                                "TEST_FEATURE_NAME should be enabled",
                                AwFeatureMap.isEnabled(AwFeatures.WEBVIEW_TEST_FEATURE));
                    });
        } finally {
            VariationsTestUtils.deleteSeeds();
        }
    }

    @Test
    @MediumTest
    // This flag forces the variations service to load the seed file from disk rather than using
    // fieldtrial_testing_config.json.
    @CommandLineFlags.Add(VariationsSwitches.DISABLE_FIELD_TRIAL_TESTING_CONFIG)
    public void testSeedFreshnessHistogramWritten() throws Exception {
        String seedFreshnessHistogramName = "Variations.SeedFreshness";
        try {
            Experiment defaultGroup =
                    Experiment.newBuilder()
                            .setName("default")
                            .setProbabilityWeight(100)
                            .setFeatureAssociation(FeatureAssociation.getDefaultInstance())
                            .build();
            VariationsSeed seed =
                    VariationsSeed.newBuilder()
                            .addStudy(
                                    Study.newBuilder()
                                            .setName("TestStudy")
                                            .addExperiment(defaultGroup))
                            .build();
            HistogramWatcher histogramExpectation =
                    HistogramWatcher.newSingleRecordWatcher(seedFreshnessHistogramName, 0);
            WebViewCachedFlags.initForTesting(new InMemorySharedPreferences());
            createAndLoadSeedFile(seed);

            // The seed should be loaded during browser process startup.
            mActivityTestRule.startBrowserProcess();

            histogramExpectation.assertExpected(
                    "SeedFreshness should have been written to once, with value 0 (<1 minute)");
        } finally {
            VariationsTestUtils.deleteSeeds();
        }
    }

    @Test
    @MediumTest
    // Provides test coverage for some VariationsSeed validation logic related to entropy. See
    // SeedHasMisconfiguredEntropy().
    //
    // A study can use entropy if it has permanent consistency and a weighted group with an
    // experiment ID.
    @CommandLineFlags.Add(VariationsSwitches.DISABLE_FIELD_TRIAL_TESTING_CONFIG)
    public void testEntropyConsumingStudies() throws Exception {
        String limitedStudyName = "LimitedLayerConstrainedStudy";
        String lowStudyName = "LowLayerConstrainedStudy";
        String layerlessStudyName = "LayerlessStudy";

        try {
            Layer limitedLayer =
                    Layer.newBuilder()
                            .setId(1)
                            .setNumSlots(100)
                            .setEntropyMode(EntropyMode.LIMITED)
                            .addMembers(
                                    LayerMember.newBuilder()
                                            .setId(1)
                                            .addSlots(
                                                    SlotRange.newBuilder().setStart(0).setEnd(99)))
                            .build();

            Layer lowLayer =
                    Layer.newBuilder()
                            .setId(2)
                            .setNumSlots(100)
                            .setEntropyMode(EntropyMode.LOW)
                            .addMembers(
                                    LayerMember.newBuilder()
                                            .setId(1)
                                            .addSlots(
                                                    SlotRange.newBuilder().setStart(0).setEnd(99)))
                            .build();

            Filter filter =
                    Filter.newBuilder()
                            .addChannel(Channel.CANARY)
                            .addChannel(Channel.DEV)
                            .addChannel(Channel.BETA)
                            .addChannel(Channel.STABLE)
                            .addChannel(Channel.UNKNOWN)
                            .addPlatform(Platform.PLATFORM_ANDROID_WEBVIEW)
                            .build();

            Study limitedStudy =
                    Study.newBuilder()
                            .setName(limitedStudyName)
                            .setConsistency(Consistency.PERMANENT)
                            .setActivationType(ActivationType.ACTIVATE_ON_STARTUP)
                            .setFilter(filter)
                            .setLayer(
                                    LayerMemberReference.newBuilder()
                                            .setLayerId(1)
                                            .addLayerMemberIds(1))
                            .addExperiment(
                                    Experiment.newBuilder()
                                            .setName("Group1")
                                            .setProbabilityWeight(1)
                                            .setGoogleWebExperimentId(10001))
                            .addExperiment(
                                    Experiment.newBuilder()
                                            .setName("Group2")
                                            .setProbabilityWeight(1)
                                            .setGoogleWebExperimentId(10002))
                            .build();

            Study lowStudy =
                    Study.newBuilder()
                            .setName(lowStudyName)
                            .setConsistency(Consistency.PERMANENT)
                            .setActivationType(ActivationType.ACTIVATE_ON_STARTUP)
                            .setFilter(filter)
                            .setLayer(
                                    LayerMemberReference.newBuilder()
                                            .setLayerId(2)
                                            .addLayerMemberIds(1))
                            .addExperiment(
                                    Experiment.newBuilder()
                                            .setName("Group1")
                                            .setProbabilityWeight(1)
                                            .setGoogleWebExperimentId(20001))
                            .addExperiment(
                                    Experiment.newBuilder()
                                            .setName("Group2")
                                            .setProbabilityWeight(1)
                                            .setGoogleWebExperimentId(20002))
                            .build();

            Study layerlessStudy =
                    Study.newBuilder()
                            .setName(layerlessStudyName)
                            .setConsistency(Consistency.PERMANENT)
                            .setActivationType(ActivationType.ACTIVATE_ON_STARTUP)
                            .setFilter(filter)
                            .addExperiment(
                                    Experiment.newBuilder()
                                            .setName("Group1")
                                            .setProbabilityWeight(50)
                                            .setGoogleWebExperimentId(30001))
                            .addExperiment(
                                    Experiment.newBuilder()
                                            .setName("Group2")
                                            .setProbabilityWeight(50)
                                            .setGoogleWebExperimentId(30002))
                            .build();

            VariationsSeed seed =
                    VariationsSeed.newBuilder()
                            .addLayers(limitedLayer)
                            .addLayers(lowLayer)
                            .addStudy(limitedStudy)
                            .addStudy(lowStudy)
                            .addStudy(layerlessStudy)
                            .build();

            WebViewCachedFlags.initForTesting(new InMemorySharedPreferences());
            createAndLoadSeedFile(
                    seed,
                    /* lowEntropySource= */ 123,
                    /* legacyLimitedEntropyRandomizationSource= */ null);

            // The seed should be loaded during browser process startup.
            mActivityTestRule.startBrowserProcess();

            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        // TODO(crbug.com/591841558): Update this assertion once limited entropy
                        // randomization is re-added to Android WebView.
                        Assert.assertFalse(
                                "Limited-layer-constrained study should not exist",
                                FieldTrialList.trialExists(limitedStudyName));
                        Assert.assertTrue(
                                "Low-layer-constrained study should exist",
                                FieldTrialList.trialExists(lowStudyName));
                        Assert.assertTrue(
                                "Layerless study should exist",
                                FieldTrialList.trialExists(layerlessStudyName));
                    });
        } finally {
            VariationsTestUtils.deleteSeeds();
        }
    }

    @Test
    @MediumTest
    // Provides test coverage for applying a variations seed when the client lacks a limited entropy
    // randomization source.
    @CommandLineFlags.Add(VariationsSwitches.DISABLE_FIELD_TRIAL_TESTING_CONFIG)
    public void testLimitedLayerConstrainedStudy_noLimitedEntropyRandomizationSource()
            throws Exception {
        runLimitedLayerLaunchStudyTest(/* legacyLimitedEntropyRandomizationSource= */ null);
    }

    @Test
    @MediumTest
    // Verifies that a legacy limited entropy randomization source in a seed file is ignored.
    @CommandLineFlags.Add(VariationsSwitches.DISABLE_FIELD_TRIAL_TESTING_CONFIG)
    public void testLimitedLayerConstrainedStudy_legacyLimitedEntropyRandomizationSourceIgnored()
            throws Exception {
        runLimitedLayerLaunchStudyTest(
                /* legacyLimitedEntropyRandomizationSource= */ "0123456789ABCDEF0123456789ABCDEF");
    }

    private void runLimitedLayerLaunchStudyTest(
            @Nullable String legacyLimitedEntropyRandomizationSource) throws Exception {
        String limitedLayerLaunchStudyName = "LimitedLayerLaunchStudy";
        String layerlessLaunchStudyName = "LayerlessLaunchStudy";

        try {
            Layer limitedLayer =
                    Layer.newBuilder()
                            .setId(1)
                            .setNumSlots(100)
                            .setEntropyMode(EntropyMode.LIMITED)
                            .addMembers(
                                    LayerMember.newBuilder()
                                            .setId(1)
                                            .addSlots(
                                                    SlotRange.newBuilder().setStart(0).setEnd(99)))
                            .build();

            Filter filter =
                    Filter.newBuilder()
                            .addChannel(Channel.CANARY)
                            .addChannel(Channel.DEV)
                            .addChannel(Channel.BETA)
                            .addChannel(Channel.STABLE)
                            .addChannel(Channel.UNKNOWN)
                            .addPlatform(Platform.PLATFORM_ANDROID_WEBVIEW)
                            .build();

            Study limitedLayerLaunchStudy =
                    Study.newBuilder()
                            .setName(limitedLayerLaunchStudyName)
                            .setConsistency(Consistency.PERMANENT)
                            .setActivationType(ActivationType.ACTIVATE_ON_STARTUP)
                            .setFilter(filter)
                            .setLayer(
                                    LayerMemberReference.newBuilder()
                                            .setLayerId(1)
                                            .addLayerMemberIds(1))
                            .addExperiment(
                                    Experiment.newBuilder()
                                            .setName("Launched")
                                            .setProbabilityWeight(100)
                                            .setGoogleWebTriggerExperimentId(10001))
                            .build();

            Study layerlessLaunchStudy =
                    Study.newBuilder()
                            .setName(layerlessLaunchStudyName)
                            .setConsistency(Consistency.PERMANENT)
                            .setActivationType(ActivationType.ACTIVATE_ON_STARTUP)
                            .setFilter(filter)
                            .addExperiment(
                                    Experiment.newBuilder()
                                            .setName("Launched")
                                            .setProbabilityWeight(100)
                                            .setGoogleWebTriggerExperimentId(20001))
                            .build();

            VariationsSeed seed =
                    VariationsSeed.newBuilder()
                            .addLayers(limitedLayer)
                            .addStudy(limitedLayerLaunchStudy)
                            .addStudy(layerlessLaunchStudy)
                            .build();

            WebViewCachedFlags.initForTesting(new InMemorySharedPreferences());
            createAndLoadSeedFile(
                    seed, /* lowEntropySource= */ 123, legacyLimitedEntropyRandomizationSource);

            // The seed should be loaded during browser process startup.
            mActivityTestRule.startBrowserProcess();

            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        Assert.assertFalse(
                                "Limited-layer constrained study should not exist",
                                FieldTrialList.trialExists(limitedLayerLaunchStudyName));
                        Assert.assertTrue(
                                "Layerless launch study should exist",
                                FieldTrialList.trialExists(layerlessLaunchStudyName));
                    });
        } finally {
            VariationsTestUtils.deleteSeeds();
        }
    }
}
