// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.optimization_guide;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.os.Build.VERSION_CODES;

import androidx.test.filters.LargeTest;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.MultiProfileCleanupRule;
import org.chromium.chrome.test.transit.ntp.IncognitoNewTabPageStation;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.optimization_guide.OptimizationGuideDecision;
import org.chromium.components.optimization_guide.proto.CommonTypesProto.Any;
import org.chromium.components.optimization_guide.proto.CommonTypesProto.RequestContext;
import org.chromium.components.optimization_guide.proto.HintsProto.KeyRepresentation;
import org.chromium.components.optimization_guide.proto.HintsProto.OptimizationType;
import org.chromium.components.optimization_guide.proto.HintsProto.RequestContextMetadata;
import org.chromium.components.optimization_guide.proto.PushNotificationProto.HintNotificationPayload;
import org.chromium.ui.test.util.DeviceRestriction;
import org.chromium.url.GURL;

import java.util.List;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;

/** Multi-profile Public Transit integration tests for {@link OptimizationGuideBridge}. */
@NullMarked
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@MinAndroidSdkLevel(
        value = VERSION_CODES.S,
        reason = "Multi-instance singleInstancePerTask requires API 31+")
@Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
@EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
public class OptimizationGuideBridgeMultiProfileTest {
    private static final String TEST_URL = "https://example.com/";

    @Rule(order = 0)
    public FreshCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule(order = 1)
    public MultiProfileCleanupRule mMultiProfileCleanupRule = new MultiProfileCleanupRule();

    @Test
    @LargeTest
    @Feature({"OptimizationHints", "Multi-Profile"})
    public void testDistinctBridgesPerProfile() {
        WebPageStation firstWindow = mCtaTestRule.startOnBlankPage();
        RegularNewTabPageStation secondWindow =
                firstWindow.openNewWindowInNewProfileFast("Secondary");
        Profile firstProfile = firstWindow.getOriginalProfile();
        Profile secondProfile = secondWindow.getOriginalProfile();
        IncognitoNewTabPageStation secondIncognito = secondWindow.openNewIncognitoTabOrWindowFast();
        Profile secondOtrProfile =
                ThreadUtils.runOnUiThreadBlocking(() -> secondIncognito.getTab().getProfile());

        assertNotEquals(firstProfile, secondProfile);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(firstProfile.isInitialProfile());
                    assertFalse(secondProfile.isInitialProfile());
                    assertTrue(secondOtrProfile.isOffTheRecord());
                    assertEquals(secondProfile, secondOtrProfile.getOriginalProfile());

                    OptimizationGuideBridge firstBridge =
                            OptimizationGuideBridgeFactory.getForProfile(firstProfile);
                    OptimizationGuideBridge secondBridge =
                            OptimizationGuideBridgeFactory.getForProfile(secondProfile);
                    OptimizationGuideBridge secondOtrBridge =
                            OptimizationGuideBridgeFactory.getForProfile(secondOtrProfile);

                    assertNotNull(firstBridge);
                    assertNotNull(secondBridge);
                    assertNotNull(secondOtrBridge);
                    assertNotEquals(firstBridge, secondBridge);
                    assertNotEquals(firstBridge, secondOtrBridge);
                    assertNotEquals(secondBridge, secondOtrBridge);

                    assertSame(
                            firstBridge,
                            OptimizationGuideBridgeFactory.getForProfile(firstProfile));
                    assertSame(
                            secondBridge,
                            OptimizationGuideBridgeFactory.getForProfile(secondProfile));
                    assertSame(
                            secondOtrBridge,
                            OptimizationGuideBridgeFactory.getForProfile(secondOtrProfile));
                });
    }

    @Test
    @LargeTest
    @Feature({"OptimizationHints", "Multi-Profile"})
    public void testSecondaryIncognitoTeardownClearsNativePointer() {
        WebPageStation firstWindow = mCtaTestRule.startOnBlankPage();
        RegularNewTabPageStation secondWindow =
                firstWindow.openNewWindowInNewProfileFast("Secondary");
        Profile firstProfile = firstWindow.getOriginalProfile();
        Profile secondProfile = secondWindow.getOriginalProfile();
        assertNotEquals(firstProfile, secondProfile);
        IncognitoNewTabPageStation secondIncognito = secondWindow.openNewIncognitoTabOrWindowFast();

        OptimizationGuideBridge firstBridge =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> OptimizationGuideBridgeFactory.getForProfile(firstProfile));
        OptimizationGuideBridge secondBridge =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> OptimizationGuideBridgeFactory.getForProfile(secondProfile));
        OptimizationGuideBridge secondOtrBridge =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Profile otrProfile = secondIncognito.getTab().getProfile();
                            assertTrue(otrProfile.isOffTheRecord());
                            assertEquals(secondProfile, otrProfile.getOriginalProfile());
                            return OptimizationGuideBridgeFactory.getForProfile(otrProfile);
                        });
        assertNotNull(firstBridge);
        assertNotNull(secondBridge);
        assertNotNull(secondOtrBridge);

        // Close the only Incognito tab on the secondary profile so its off-the-record Profile and
        // native OptimizationGuideBridge are destroyed while both regular profiles stay active.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Tab incognitoTab = secondIncognito.getTab();
                    TabModel incognitoTabModel = secondIncognito.getTabModel();
                    incognitoTabModel
                            .getTabRemover()
                            .closeTabs(
                                    TabClosureParams.closeTab(incognitoTab)
                                            .allowUndo(false)
                                            .build(),
                                    /* allowDialog= */ false);
                });
        CriteriaHelper.pollUiThread(
                () -> !secondProfile.hasPrimaryOtrProfile(),
                "Timed out waiting for secondary off-the-record profile to be destroyed");

        // Invoking every method on the surviving Java OptimizationGuideBridge reference must
        // safely return UNKNOWN / persist notifications / no-op instead of dereferencing a
        // dangling native pointer.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    GURL testUrl = new GURL(TEST_URL);
                    secondOtrBridge.registerOptimizationTypes(
                            List.of(OptimizationType.LOADING_PREDICTOR));

                    OptimizationGuideDecisionWithMetadata syncResult =
                            secondOtrBridge.canApplyOptimization(
                                    testUrl, OptimizationType.LOADING_PREDICTOR);
                    assertEquals(OptimizationGuideDecision.UNKNOWN, syncResult.getDecision());
                    assertNull(syncResult.getMetadata());

                    AtomicBoolean callbackCalled = new AtomicBoolean();
                    AtomicInteger asyncDecision = new AtomicInteger(-1);
                    AtomicReference<@Nullable Any> asyncMetadata = new AtomicReference<>();
                    secondOtrBridge.canApplyOptimization(
                            testUrl,
                            OptimizationType.LOADING_PREDICTOR,
                            (decision, metadata) -> {
                                callbackCalled.set(true);
                                asyncDecision.set(decision);
                                asyncMetadata.set(metadata);
                            });
                    assertTrue(callbackCalled.get());
                    assertEquals(OptimizationGuideDecision.UNKNOWN, asyncDecision.get());
                    assertNull(asyncMetadata.get());

                    AtomicBoolean onDemandCalled = new AtomicBoolean();
                    AtomicInteger onDemandDecision = new AtomicInteger(-1);
                    AtomicReference<@Nullable Any> onDemandMetadata = new AtomicReference<>();
                    secondOtrBridge.canApplyOptimizationOnDemand(
                            List.of(testUrl),
                            List.of(OptimizationType.LOADING_PREDICTOR),
                            RequestContext.CONTEXT_PAGE_INSIGHTS_HUB,
                            (url, optimizationType, decision, metadata) -> {
                                onDemandCalled.set(true);
                                onDemandDecision.set(decision);
                                onDemandMetadata.set(metadata);
                            },
                            RequestContextMetadata.getDefaultInstance());
                    assertTrue(onDemandCalled.get());
                    assertEquals(OptimizationGuideDecision.UNKNOWN, onDemandDecision.get());
                    assertNull(onDemandMetadata.get());

                    HintNotificationPayload notification =
                            HintNotificationPayload.newBuilder()
                                    .setOptimizationType(OptimizationType.LOADING_PREDICTOR)
                                    .setKeyRepresentation(KeyRepresentation.FULL_URL)
                                    .setHintKey(TEST_URL)
                                    .build();
                    OptimizationGuidePushNotificationManager.clearCacheForOptimizationType(
                            OptimizationType.LOADING_PREDICTOR);
                    try {
                        secondOtrBridge.onNewPushNotification(notification);
                        HintNotificationPayload[] cached =
                                OptimizationGuidePushNotificationManager
                                        .getNotificationCacheForOptimizationType(
                                                OptimizationType.LOADING_PREDICTOR);
                        assertNotNull(cached);
                        assertEquals(1, cached.length);
                        assertEquals(notification, cached[0]);
                    } finally {
                        OptimizationGuidePushNotificationManager.clearCacheForOptimizationType(
                                OptimizationType.LOADING_PREDICTOR);
                    }

                    secondOtrBridge.onDeferredStartup();

                    // Both regular profiles' bridges remain live and usable.
                    assertSame(
                            firstBridge,
                            OptimizationGuideBridgeFactory.getForProfile(firstProfile));
                    assertSame(
                            secondBridge,
                            OptimizationGuideBridgeFactory.getForProfile(secondProfile));
                    firstBridge.registerOptimizationTypes(
                            List.of(OptimizationType.LOADING_PREDICTOR));
                    secondBridge.registerOptimizationTypes(
                            List.of(OptimizationType.LOADING_PREDICTOR));
                    assertNotNull(
                            firstBridge.canApplyOptimization(
                                    testUrl, OptimizationType.LOADING_PREDICTOR));
                    assertNotNull(
                            secondBridge.canApplyOptimization(
                                    testUrl, OptimizationType.LOADING_PREDICTOR));
                    firstBridge.onDeferredStartup();
                    secondBridge.onDeferredStartup();
                });
    }
}
