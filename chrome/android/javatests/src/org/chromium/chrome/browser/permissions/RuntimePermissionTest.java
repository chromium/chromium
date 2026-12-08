// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.permissions;

import android.Manifest;
import android.os.Build;

import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.RuleChain;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.permissions.RuntimePermissionTestUtils.RuntimePromptResponse;
import org.chromium.chrome.browser.permissions.RuntimePermissionTestUtils.TestAndroidPermissionDelegate;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.ntp.IncognitoNewTabPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.location.LocationUtils;
import org.chromium.components.permissions.DismissalType;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.device.geolocation.LocationProviderOverrider;
import org.chromium.ui.base.DeviceFormFactor;

/** Testing the interaction with the runtime permission prompt (Android level prompt). */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add(ContentSwitches.USE_FAKE_DEVICE_FOR_MEDIA_STREAM)
@Batch(Batch.PER_CLASS)
public class RuntimePermissionTest {
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.autoResetCtaActivityRule();
    public PermissionTestRule mPermissionTestRule = new PermissionTestRule(mActivityTestRule);

    @Rule
    public RuleChain mRuleChain =
            RuleChain.outerRule(mActivityTestRule).around(mPermissionTestRule);

    private static final String GEOLOCATION_TEST = "/chrome/test/data/geolocation/geolocation.html";
    private static final String MEDIA_TEST = "/content/test/data/media/getusermedia.html";

    private static final String DISMISS_TYPE_HISTOGRAM =
            "Permissions.Prompt.GeolocationApproximateOrPrecise.ModalDialog.Dismissed.Method";

    private TestAndroidPermissionDelegate mTestAndroidPermissionDelegate;
    private WebPageStation mPage;

    @Before
    public void setUp() throws Exception {
        mPage = mActivityTestRule.startOnBlankPage();
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (mActivityTestRule.getActivity() != null
                            && mActivityTestRule.getActivity().getWindowAndroid() != null) {
                        mActivityTestRule
                                .getActivity()
                                .getWindowAndroid()
                                .setAndroidPermissionDelegate(null);
                    }
                    LocationUtils.setFactory(null);
                    LocationProviderOverrider.setLocationProviderImpl(null);
                });
    }

    @Test
    @MediumTest
    @Feature({"RuntimePermissions", "Location"})
    @DisableIf.Build(sdk_is_less_than = Build.VERSION_CODES.Q, message = "crbug.com/344053209")
    public void testAllowRuntimeLocation() throws Exception {
        RuntimePermissionTestUtils.setupGeolocationSystemMock();

        String[] requestablePermission =
                new String[] {
                    Manifest.permission.ACCESS_COARSE_LOCATION,
                    Manifest.permission.ACCESS_FINE_LOCATION
                };
        mTestAndroidPermissionDelegate =
                new TestAndroidPermissionDelegate(
                        requestablePermission, RuntimePromptResponse.GRANT);
        mPage =
                RuntimePermissionTestUtils.runTest(
                        mPage,
                        mPermissionTestRule,
                        mTestAndroidPermissionDelegate,
                        GEOLOCATION_TEST,
                        /* expectPermissionAllowed= */ true,
                        /* promptDecision= */ PermissionTestRule.PromptDecision.ALLOW,
                        /* waitForMissingPermissionPrompt= */ false,
                        /* waitForUpdater= */ true,
                        "initiate_geolocation()",
                        /* missingPermissionPromptTextId= */ 0);
    }

    @Test
    @MediumTest
    @Feature({"RuntimePermissions", "MediaPermissions"})
    @DisabledTest(message = "b/325085976")
    public void testAllowRuntimeCamera() throws Exception {
        String[] requestablePermission = new String[] {Manifest.permission.CAMERA};
        mTestAndroidPermissionDelegate =
                new TestAndroidPermissionDelegate(
                        requestablePermission, RuntimePromptResponse.GRANT);
        mPage =
                RuntimePermissionTestUtils.runTest(
                        mPage,
                        mPermissionTestRule,
                        mTestAndroidPermissionDelegate,
                        MEDIA_TEST,
                        /* expectPermissionAllowed= */ true,
                        /* promptDecision= */ PermissionTestRule.PromptDecision.ALLOW,
                        /* waitForMissingPermissionPrompt= */ false,
                        /* waitForUpdater= */ true,
                        "getUserMediaAndStopLegacy({video: true, audio: false});",
                        /* missingPermissionPromptTextId= */ 0);
    }

    @Test
    @MediumTest
    @Feature({"RuntimePermissions", "MediaPermissions"})
    @DisabledTest(message = "b/325085976")
    public void testAllowRuntimeMicrophone() throws Exception {
        String[] requestablePermission = new String[] {Manifest.permission.RECORD_AUDIO};
        mTestAndroidPermissionDelegate =
                new TestAndroidPermissionDelegate(
                        requestablePermission, RuntimePromptResponse.GRANT);
        mPage =
                RuntimePermissionTestUtils.runTest(
                        mPage,
                        mPermissionTestRule,
                        mTestAndroidPermissionDelegate,
                        MEDIA_TEST,
                        /* expectPermissionAllowed= */ true,
                        /* promptDecision= */ PermissionTestRule.PromptDecision.ALLOW,
                        /* waitForMissingPermissionPrompt= */ false,
                        /* waitForUpdater= */ true,
                        "getUserMediaAndStopLegacy({video: false, audio: true});",
                        /* missingPermissionPromptTextId= */ 0);
    }

    @Test
    @MediumTest
    @Feature({"RuntimePermissions", "MediaPermissions"})
    @DisableIf.Device(DeviceFormFactor.ONLY_TABLET) // crbug.com/41486136
    public void testAllowRuntimeMicrophoneOneTime() throws Exception {
        String[] requestablePermission = new String[] {Manifest.permission.RECORD_AUDIO};
        mTestAndroidPermissionDelegate =
                new TestAndroidPermissionDelegate(
                        requestablePermission, RuntimePromptResponse.GRANT);
        mPage =
                RuntimePermissionTestUtils.runTest(
                        mPage,
                        mPermissionTestRule,
                        mTestAndroidPermissionDelegate,
                        MEDIA_TEST,
                        /* expectPermissionAllowed= */ true,
                        /* promptDecision= */ PermissionTestRule.PromptDecision.ALLOW_ONCE,
                        /* waitForMissingPermissionPrompt= */ false,
                        /* waitForUpdater= */ true,
                        "getUserMediaAndStopLegacy({video: false, audio: true});",
                        /* missingPermissionPromptTextId= */ 0);
    }

    @Test
    @MediumTest
    @Feature({"RuntimePermissions", "Location"})
    public void testDenyRuntimeLocation() throws Exception {
        RuntimePermissionTestUtils.setupGeolocationSystemMock();

        String[] requestablePermission =
                new String[] {
                    Manifest.permission.ACCESS_COARSE_LOCATION,
                    Manifest.permission.ACCESS_FINE_LOCATION
                };
        mTestAndroidPermissionDelegate =
                new TestAndroidPermissionDelegate(
                        requestablePermission, RuntimePromptResponse.DENY);

        // Verify prompt dismissal due to OS deny will be logged in UMA
        var histogramExpectation =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                DISMISS_TYPE_HISTOGRAM, DismissalType.AUTODISMISS_OS_DENIED)
                        .build();

        mPage =
                RuntimePermissionTestUtils.runTest(
                        mPage,
                        mPermissionTestRule,
                        mTestAndroidPermissionDelegate,
                        GEOLOCATION_TEST,
                        /* expectPermissionAllowed= */ false,
                        /* promptDecision= */ PermissionTestRule.PromptDecision.ALLOW,
                        /* waitForMissingPermissionPrompt= */ true,
                        /* waitForUpdater= */ true,
                        "initiate_geolocation()",
                        R.string.message_missing_location_permission_text);

        histogramExpectation.assertExpected(
                "Should record permission prompt dismissal due to OS deny in UMA");
    }

    @Test
    @MediumTest
    @Feature({"RuntimePermissions", "MediaPermissions"})
    @DisableIf.Device(DeviceFormFactor.ONLY_TABLET) // crbug.com/41486136
    public void testDenyRuntimeCamera() throws Exception {
        String[] requestablePermission = new String[] {Manifest.permission.CAMERA};
        mTestAndroidPermissionDelegate =
                new TestAndroidPermissionDelegate(
                        requestablePermission, RuntimePromptResponse.DENY);
        mPage =
                RuntimePermissionTestUtils.runTest(
                        mPage,
                        mPermissionTestRule,
                        mTestAndroidPermissionDelegate,
                        MEDIA_TEST,
                        /* expectPermissionAllowed= */ false,
                        /* promptDecision= */ PermissionTestRule.PromptDecision.ALLOW,
                        /* waitForMissingPermissionPrompt= */ true,
                        /* waitForUpdater= */ true,
                        "getUserMediaAndStopLegacy({video: true, audio: false});",
                        R.string.message_missing_camera_permission_text);
    }

    @Test
    @MediumTest
    @Feature({"RuntimePermissions", "MediaPermissions"})
    @DisableIf.Device(DeviceFormFactor.ONLY_TABLET) // crbug.com/41486136
    public void testDenyRuntimeMicrophone() throws Exception {
        String[] requestablePermission = new String[] {Manifest.permission.RECORD_AUDIO};
        mTestAndroidPermissionDelegate =
                new TestAndroidPermissionDelegate(
                        requestablePermission, RuntimePromptResponse.DENY);
        mPage =
                RuntimePermissionTestUtils.runTest(
                        mPage,
                        mPermissionTestRule,
                        mTestAndroidPermissionDelegate,
                        MEDIA_TEST,
                        /* expectPermissionAllowed= */ false,
                        /* promptDecision= */ PermissionTestRule.PromptDecision.ALLOW,
                        /* waitForMissingPermissionPrompt= */ true,
                        /* waitForUpdater= */ true,
                        "getUserMediaAndStopLegacy({video: false, audio: true});",
                        R.string.message_missing_microphone_permission_text);
    }

    // Disabled on android.emulator_12l_landscape - crbug.com/442769979.
    @Test
    @MediumTest
    @Feature({"RuntimePermissions", "Location"})
    public void testDenyTriggersNoRuntime() throws Exception {
        RuntimePermissionTestUtils.setupGeolocationSystemMock();

        String[] requestablePermission =
                new String[] {
                    Manifest.permission.ACCESS_COARSE_LOCATION,
                    Manifest.permission.ACCESS_FINE_LOCATION
                };
        mTestAndroidPermissionDelegate =
                new TestAndroidPermissionDelegate(
                        requestablePermission, RuntimePromptResponse.ASSERT_NEVER_ASKED);

        // TODO(crbug.com/531793849): See if we want to keep using ForgivingClickAction.
        mPage =
                RuntimePermissionTestUtils.runTestForgiving(
                        mPage,
                        mPermissionTestRule,
                        mTestAndroidPermissionDelegate,
                        GEOLOCATION_TEST,
                        /* expectPermissionAllowed= */ false,
                        /* promptDecision= */ PermissionTestRule.PromptDecision.DENY,
                        /* waitForMissingPermissionPrompt= */ false,
                        /* waitForUpdater= */ true,
                        "initiate_geolocation()",
                        R.string.message_missing_location_permission_text);
    }

    @Test
    @MediumTest
    @Feature({"RuntimePermissions", "MediaPermissions"})
    @DisableIf.Device(
            DeviceFormFactor.TABLET_OR_DESKTOP) // crbug.com/41486136 and crbug.com/464710913
    public void testDenyAndNeverAskMicrophone() throws Exception {
        // First ask for mic and reply with "deny and never ask again";
        String[] requestablePermission = new String[] {Manifest.permission.RECORD_AUDIO};
        mTestAndroidPermissionDelegate =
                new TestAndroidPermissionDelegate(
                        requestablePermission, RuntimePromptResponse.NEVER_ASK_AGAIN);
        mPage =
                RuntimePermissionTestUtils.runTest(
                        mPage,
                        mPermissionTestRule,
                        mTestAndroidPermissionDelegate,
                        MEDIA_TEST,
                        /* expectPermissionAllowed= */ false,
                        /* promptDecision= */ PermissionTestRule.PromptDecision.ALLOW,
                        /* waitForMissingPermissionPrompt= */ false,
                        /* waitForUpdater= */ true,
                        "getUserMediaAndStopLegacy({video: false, audio: true});",
                        /* missingPermissionPromptTextId= */ 0);

        // Now set the expectation that the runtime prompt is not shown again.
        mTestAndroidPermissionDelegate.setResponse(RuntimePromptResponse.ASSERT_NEVER_ASKED);

        // Reload the page and ask again, this time no prompt at all should be shown.
        mPage =
                RuntimePermissionTestUtils.runTest(
                        mPage,
                        mPermissionTestRule,
                        mTestAndroidPermissionDelegate,
                        MEDIA_TEST,
                        /* expectPermissionAllowed= */ false,
                        /* promptDecision= */ PermissionTestRule.PromptDecision.NONE,
                        /* waitForMissingPermissionPrompt= */ false,
                        /* waitForUpdater= */ true,
                        "getUserMediaAndStopLegacy({video: false, audio: true});",
                        /* missingPermissionPromptTextId= */ 0);
    }

    @Test
    @MediumTest
    @Feature({"RuntimePermissions", "MediaPermissions"})
    @DisableIf.Device(
            DeviceFormFactor.TABLET_OR_DESKTOP) // crbug.com/41486136 and crbug.com/464699382
    public void testDenyAndNeverAskCamera() throws Exception {
        // First ask for camera and reply with "deny and never ask again";
        String[] requestablePermission = new String[] {Manifest.permission.CAMERA};
        mTestAndroidPermissionDelegate =
                new TestAndroidPermissionDelegate(
                        requestablePermission, RuntimePromptResponse.NEVER_ASK_AGAIN);
        mPage =
                RuntimePermissionTestUtils.runTest(
                        mPage,
                        mPermissionTestRule,
                        mTestAndroidPermissionDelegate,
                        MEDIA_TEST,
                        /* expectPermissionAllowed= */ false,
                        /* promptDecision= */ PermissionTestRule.PromptDecision.ALLOW,
                        /* waitForMissingPermissionPrompt= */ false,
                        /* waitForUpdater= */ true,
                        "getUserMediaAndStopLegacy({video: true, audio: false});",
                        /* missingPermissionPromptTextId= */ 0);

        // Now set the expectation that the runtime prompt is not shown again.
        mTestAndroidPermissionDelegate.setResponse(RuntimePromptResponse.ASSERT_NEVER_ASKED);

        // Reload the page and ask again, this time no prompt at all should be shown.
        mPage =
                RuntimePermissionTestUtils.runTest(
                        mPage,
                        mPermissionTestRule,
                        mTestAndroidPermissionDelegate,
                        MEDIA_TEST,
                        /* expectPermissionAllowed= */ false,
                        /* promptDecision= */ PermissionTestRule.PromptDecision.NONE,
                        /* waitForMissingPermissionPrompt= */ false,
                        /* waitForUpdater= */ true,
                        "getUserMediaAndStopLegacy({video: true, audio: false});",
                        /* missingPermissionPromptTextId= */ 0);
    }

    @Test
    @MediumTest
    @Feature({"RuntimePermissions", "Location"})
    @DisableIf.Build(sdk_is_less_than = Build.VERSION_CODES.Q, message = "crbug.com/344053209")
    public void testAlreadyGrantedRuntimeLocation() throws Exception {
        RuntimePermissionTestUtils.setupGeolocationSystemMock();

        String[] requestablePermission =
                new String[] {
                    Manifest.permission.ACCESS_COARSE_LOCATION,
                    Manifest.permission.ACCESS_FINE_LOCATION
                };
        mTestAndroidPermissionDelegate =
                new TestAndroidPermissionDelegate(
                        requestablePermission, RuntimePromptResponse.ALREADY_GRANTED);
        mPage =
                RuntimePermissionTestUtils.runTest(
                        mPage,
                        mPermissionTestRule,
                        mTestAndroidPermissionDelegate,
                        GEOLOCATION_TEST,
                        /* expectPermissionAllowed= */ true,
                        /* promptDecision= */ PermissionTestRule.PromptDecision.ALLOW,
                        /* waitForMissingPermissionPrompt= */ false,
                        /* waitForUpdater= */ true,
                        "initiate_geolocation()",
                        /* missingPermissionPromptTextId= */ 0);
    }

    @Test
    @MediumTest
    @Feature({"RuntimePermissions", "Location"})
    public void testAllowRuntimeLocationIncognito() throws Exception {
        RuntimePermissionTestUtils.setupGeolocationSystemMock();
        IncognitoNewTabPageStation incognitoPage = mPage.openNewIncognitoTabOrWindowFast();

        String[] requestablePermission =
                new String[] {
                    Manifest.permission.ACCESS_COARSE_LOCATION,
                    Manifest.permission.ACCESS_FINE_LOCATION
                };
        mTestAndroidPermissionDelegate =
                new TestAndroidPermissionDelegate(
                        requestablePermission, RuntimePromptResponse.GRANT);
        RuntimePermissionTestUtils.runTest(
                incognitoPage,
                mPermissionTestRule,
                mTestAndroidPermissionDelegate,
                GEOLOCATION_TEST,
                /* expectPermissionAllowed= */ true,
                /* promptDecision= */ PermissionTestRule.PromptDecision.ALLOW,
                /* waitForMissingPermissionPrompt= */ false,
                /* waitForUpdater= */ true,
                "initiate_geolocation()",
                /* missingPermissionPromptTextId= */ 0);
    }

    @Test
    @MediumTest
    @Feature({"RuntimePermissions", "MediaPermissions"})
    @DisabledTest(message = "crbug.com/325085976")
    public void testAllowRuntimeCameraIncognito() throws Exception {
        IncognitoNewTabPageStation incognitoPage = mPage.openNewIncognitoTabOrWindowFast();

        String[] requestablePermission = new String[] {Manifest.permission.CAMERA};
        mTestAndroidPermissionDelegate =
                new TestAndroidPermissionDelegate(
                        requestablePermission, RuntimePromptResponse.GRANT);
        RuntimePermissionTestUtils.runTest(
                incognitoPage,
                mPermissionTestRule,
                mTestAndroidPermissionDelegate,
                MEDIA_TEST,
                /* expectPermissionAllowed= */ true,
                /* promptDecision= */ PermissionTestRule.PromptDecision.ALLOW,
                /* waitForMissingPermissionPrompt= */ false,
                /* waitForUpdater= */ true,
                "getUserMediaAndStopLegacy({video: true, audio: false});",
                /* missingPermissionPromptTextId= */ 0);
    }

    @Test
    @MediumTest
    @Feature({"RuntimePermissions", "MediaPermissions"})
    @DisabledTest(message = "crbug.com/325085976")
    public void testAllowRuntimeMicrophoneIncognito() throws Exception {
        IncognitoNewTabPageStation incognitoPage = mPage.openNewIncognitoTabOrWindowFast();
        String[] requestablePermission = new String[] {Manifest.permission.RECORD_AUDIO};
        mTestAndroidPermissionDelegate =
                new TestAndroidPermissionDelegate(
                        requestablePermission, RuntimePromptResponse.GRANT);
        RuntimePermissionTestUtils.runTest(
                incognitoPage,
                mPermissionTestRule,
                mTestAndroidPermissionDelegate,
                MEDIA_TEST,
                /* expectPermissionAllowed= */ true,
                /* promptDecision= */ PermissionTestRule.PromptDecision.ALLOW,
                /* waitForMissingPermissionPrompt= */ false,
                /* waitForUpdater= */ true,
                "getUserMediaAndStopLegacy({video: false, audio: true});",
                /* missingPermissionPromptTextId= */ 0);
    }

    @Test
    @MediumTest
    @Feature({"RuntimePermissions", "MediaPermissions"})
    @DisableIf.Device(DeviceFormFactor.DESKTOP) // https://crbug.com/481445397
    public void testRuntimeMediaPromptHistogram() throws Exception {
        String[] requestablePermission =
                new String[] {Manifest.permission.CAMERA, Manifest.permission.RECORD_AUDIO};
        mTestAndroidPermissionDelegate =
                new TestAndroidPermissionDelegate(
                        requestablePermission, RuntimePromptResponse.GRANT);
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(
                                "Permissions.AndroidSystemLevel.Camera.Prompt.Shown", true)
                        .expectBooleanRecord(
                                "Permissions.AndroidSystemLevel.Mic.Prompt.Shown", true)
                        .build();
        mPage =
                RuntimePermissionTestUtils.runTest(
                        mPage,
                        mPermissionTestRule,
                        mTestAndroidPermissionDelegate,
                        MEDIA_TEST,
                        /* expectPermissionAllowed= */ true,
                        /* promptDecision= */ PermissionTestRule.PromptDecision.ALLOW,
                        /* waitForMissingPermissionPrompt= */ false,
                        /* waitForUpdater= */ true,
                        "getUserMediaAndStopLegacy({video: true, audio: true});",
                        /* missingPermissionPromptTextId= */ 0);
        histogramWatcher.assertExpected();
    }

    @Test
    @MediumTest
    @Feature({"RuntimePermissions", "Location"})
    public void testRuntimeLocationPromptHistogram() throws Exception {
        RuntimePermissionTestUtils.setupGeolocationSystemMock();
        String[] requestablePermission =
                new String[] {
                    Manifest.permission.ACCESS_COARSE_LOCATION,
                    Manifest.permission.ACCESS_FINE_LOCATION
                };
        mTestAndroidPermissionDelegate =
                new TestAndroidPermissionDelegate(
                        requestablePermission, RuntimePromptResponse.GRANT);
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(
                                "Permissions.AndroidSystemLevel.Location.Prompt.Shown", true)
                        .build();
        mPage =
                RuntimePermissionTestUtils.runTest(
                        mPage,
                        mPermissionTestRule,
                        mTestAndroidPermissionDelegate,
                        GEOLOCATION_TEST,
                        /* expectPermissionAllowed= */ true,
                        /* promptDecision= */ PermissionTestRule.PromptDecision.ALLOW,
                        /* waitForMissingPermissionPrompt= */ false,
                        /* waitForUpdater= */ true,
                        "initiate_geolocation()",
                        /* missingPermissionPromptTextId= */ 0);
        histogramWatcher.assertExpected();
    }

    @Test
    @MediumTest
    @Feature({"RuntimePermissions", "MediaPermissions"})
    @DisabledTest(message = "crbug.com/325085976")
    public void testRuntimeMediaPromptHistogramSystemDeny() throws Exception {
        String[] requestablePermission = new String[] {Manifest.permission.CAMERA};
        mTestAndroidPermissionDelegate =
                new TestAndroidPermissionDelegate(
                        requestablePermission, RuntimePromptResponse.DENY);
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(
                                "Permissions.AndroidSystemLevel.Camera.Prompt.Shown", false)
                        .build();
        mPage =
                RuntimePermissionTestUtils.runTest(
                        mPage,
                        mPermissionTestRule,
                        mTestAndroidPermissionDelegate,
                        MEDIA_TEST,
                        /* expectPermissionAllowed= */ false,
                        /* promptDecision= */ PermissionTestRule.PromptDecision.ALLOW,
                        /* waitForMissingPermissionPrompt= */ true,
                        /* waitForUpdater= */ true,
                        "getUserMediaAndStopLegacy({video: true, audio: false});",
                        R.string.message_missing_camera_permission_text);
        histogramWatcher.assertExpected();
    }

    @Test
    @MediumTest
    @Feature({"RuntimePermissions", "MediaPermissions"})
    public void testRuntimeMediaPromptHistogramChromeDeny() throws Exception {
        String[] requestablePermission = new String[] {Manifest.permission.CAMERA};
        mTestAndroidPermissionDelegate =
                new TestAndroidPermissionDelegate(
                        requestablePermission, RuntimePromptResponse.DENY);
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Permissions.AndroidSystemLevel.Camera.Prompt.Shown")
                        .build();
        mPage =
                RuntimePermissionTestUtils.runTest(
                        mPage,
                        mPermissionTestRule,
                        mTestAndroidPermissionDelegate,
                        MEDIA_TEST,
                        /* expectPermissionAllowed= */ false,
                        /* promptDecision= */ PermissionTestRule.PromptDecision.DENY,
                        /* waitForMissingPermissionPrompt= */ false,
                        /* waitForUpdater= */ true,
                        "getUserMediaAndStopLegacy({video: true, audio: false});",
                        R.string.message_missing_camera_permission_text);
        histogramWatcher.assertExpected();
    }
}
