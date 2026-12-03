// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.permissions;

import android.Manifest;
import android.view.View;

import androidx.test.filters.MediumTest;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.params.ParameterAnnotations;
import org.chromium.base.test.params.ParameterProvider;
import org.chromium.base.test.params.ParameterSet;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.transit.ViewElement;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Features;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.permissions.RuntimePermissionTestUtils.RuntimePromptResponse;
import org.chromium.chrome.browser.permissions.RuntimePermissionTestUtils.TestAndroidPermissionDelegate;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.ui.ModalDialogFacility;
import org.chromium.components.browser_ui.site_settings.GeolocationSetting;
import org.chromium.components.browser_ui.site_settings.WebsitePreferenceBridge;
import org.chromium.components.browser_ui.site_settings.WebsitePreferenceBridgeJni;
import org.chromium.components.browser_ui.widget.RichRadioButtonList;
import org.chromium.components.content_settings.ContentSetting;
import org.chromium.components.content_settings.ContentSettingsType;
import org.chromium.components.permissions.PermissionsAndroidFeatureList;
import org.chromium.content_public.browser.test.transit.HtmlElement;
import org.chromium.content_public.browser.test.transit.WebPageFacility;
import org.chromium.content_public.browser.test.util.JavaScriptUtils;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogProperties;

import java.util.Arrays;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/** Test suite for Approximate Geolocation functionality. */
@RunWith(ParameterizedRunner.class)
@ParameterAnnotations.UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
@CommandLineFlags.Add("enable-blink-features=ApproximateGeolocationWebVisibleAPI")
@Features.EnableFeatures(PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION)
@Batch(Batch.PER_CLASS)
public class ApproximateGeolocationTest {
    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    private static final String TEST_FILE =
            "/content/test/data/android/approximate_geolocation.html";

    // Permission dialog buttons ignore taps for PROMPT_INPUT_PROTECTION_SHORT_DELAY_MS (600 ms),
    // counted from the middle of the 200 ms enter fade, which doesn't move the dialog's rect.
    private static final int DIALOG_SETTLE_TIME_MS = 1000;

    private static class ApproximateGeolocationPageFacility extends WebPageFacility {
        public final HtmlElement getLocationButton = declareHtmlElement("#get-location-button");
        public final HtmlElement preciseGeolocationElement =
                declareHtmlElement("#geolocation-element-precise");
        public final HtmlElement approximateGeolocationElement =
                declareHtmlElement("#geolocation-element-approximate");
    }

    private TestAndroidPermissionDelegate mTestAndroidPermissionDelegate;
    private EmbeddedTestServer mTestServer;
    private ApproximateGeolocationPageFacility mPageFacility;

    public static class LocationPrecisionParams implements ParameterProvider {
        @Override
        public List<ParameterSet> getParameters() {
            return Arrays.asList(
                    new ParameterSet().value(true).name("precise"),
                    new ParameterSet().value(false).name("approximate"));
        }
    }

    @Before
    public void setUp() throws Exception {
        mTestServer = mActivityTestRule.getTestServer();
        RuntimePermissionTestUtils.setupGeolocationSystemMock();
        WebPageStation page = mActivityTestRule.startOnBlankPage();
        setNativeContentSetting();
        setPermissionDelegate();
        mPageFacility = new ApproximateGeolocationPageFacility();
        page =
                page.loadPageProgrammatically(
                        mTestServer.getURL(TEST_FILE),
                        WebPageStation.newBuilder().withFacility(mPageFacility));
    }

    /** Sets native ContentSetting value to ASK for geolocation. */
    private void setNativeContentSetting() {
        setGeolocationContentSetting(ContentSetting.ASK, ContentSetting.ASK);
    }

    private void setGeolocationContentSetting(int approximate, int precise) {
        final String origin = mTestServer.getURL(TEST_FILE);
        Profile profile = mActivityTestRule.getProfile(false);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    WebsitePreferenceBridgeJni.get()
                            .setGeolocationSettingForOrigin(
                                    profile,
                                    ContentSettingsType.GEOLOCATION_WITH_OPTIONS,
                                    origin,
                                    origin,
                                    approximate,
                                    precise);
                });
    }

    private void selectLocationPrecision(boolean precise) {
        ModalDialogManager manager =
                ThreadUtils.runOnUiThreadBlocking(
                        mActivityTestRule.getActivity()::getModalDialogManager);
        View dialogView = manager.getCurrentDialogForTest().get(ModalDialogProperties.CUSTOM_VIEW);
        if (dialogView == null) return;
        View recycler = dialogView.findViewById(R.id.rich_radio_button_list_recycler_view);
        if (recycler == null) return;
        RichRadioButtonList radioList = (RichRadioButtonList) recycler.getParent();

        final String approximateId = "approximate_location_option";
        final String preciseId = "precise_location_option";
        final String targetId = precise ? preciseId : approximateId;

        ThreadUtils.runOnUiThreadBlocking(() -> radioList.setSelectedItem(targetId));
    }

    private void checkPermission(boolean precise) throws Exception {
        final String origin = mTestServer.getURL(TEST_FILE);
        Profile profile = mActivityTestRule.getProfile(false);
        GeolocationSetting actualSetting =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                WebsitePreferenceBridge.getGeolocationSettingForOrigin(
                                        profile, origin, origin));
        GeolocationSetting expectedSetting =
                precise
                        ? new GeolocationSetting(
                                /* approximate= */ ContentSetting.ALLOW,
                                /* precise= */ ContentSetting.ALLOW)
                        : new GeolocationSetting(
                                /* approximate= */ ContentSetting.ALLOW,
                                /* precise= */ ContentSetting.BLOCK);
        Assert.assertEquals("Geolocation setting does not match.", expectedSetting, actualSetting);
    }

    private void waitOnLatch(int seconds) throws Exception {
        CountDownLatch latch = new CountDownLatch(1);
        latch.await(seconds, TimeUnit.SECONDS);
    }

    private ModalDialogFacility clickGetLocationButton() {
        return clickAndWaitForPermissionDialog(mPageFacility.getLocationButton);
    }

    private ModalDialogFacility clickGeolocationElement(boolean requestPrecise) {
        return clickAndWaitForPermissionDialog(
                requestPrecise
                        ? mPageFacility.preciseGeolocationElement
                        : mPageFacility.approximateGeolocationElement);
    }

    /**
     * Clicks {@code element} and waits for the permission dialog, until its buttons accept taps.
     */
    private ModalDialogFacility clickAndWaitForPermissionDialog(HtmlElement element) {
        return element.clickTo()
                .enterFacility(
                        new ModalDialogFacility(
                                ViewElement.initialSettleTimeOption(DIALOG_SETTLE_TIME_MS)));
    }

    /** Replies to the permission dialog and waits for it to close. */
    private void replyToDialog(
            ModalDialogFacility dialog, @PermissionTestRule.PromptDecision int decision) {
        dialog.runTo(
                        () ->
                                PermissionTestRule.replyToDialog(
                                        decision, mActivityTestRule.getActivity()))
                .exitFacility();
    }

    private void setPermissionDelegate() {
        String[] requestablePermission =
                new String[] {
                    Manifest.permission.ACCESS_COARSE_LOCATION,
                    Manifest.permission.ACCESS_FINE_LOCATION
                };
        mTestAndroidPermissionDelegate =
                new TestAndroidPermissionDelegate(
                        requestablePermission, RuntimePromptResponse.GRANT);
        mActivityTestRule
                .getActivity()
                .getWindowAndroid()
                .setAndroidPermissionDelegate(mTestAndroidPermissionDelegate);
    }

    private void checkAccuracyMode(boolean precise) throws Exception {
        String result =
                JavaScriptUtils.runJavascriptWithAsyncResult(
                        mActivityTestRule.getWebContents(),
                        "getAccuracyModeResult().then(result =>"
                                + " domAutomationController.send(result)).catch(error =>"
                                + " domAutomationController.send('error: ' + error.message))");
        if (result.contains("error:")) {
            Assert.fail("Geolocation request failed: " + result);
        }
        String expected = precise ? "precise" : "approximate";
        Assert.assertEquals(expected, result.replace("\"", "").trim());
    }

    @Test
    @MediumTest
    @ParameterAnnotations.UseMethodParameter(LocationPrecisionParams.class)
    public void testAccuracyModeAPI(boolean precise) throws Exception {
        ModalDialogFacility dialog = clickGetLocationButton();
        selectLocationPrecision(precise);
        replyToDialog(dialog, PermissionTestRule.PromptDecision.ALLOW);
        checkPermission(precise);
        checkAccuracyMode(precise);
    }

    @Test
    @MediumTest
    @ParameterAnnotations.UseMethodParameter(LocationPrecisionParams.class)
    public void testAccuracyModeGeolocationElement(boolean precise) throws Exception {
        // It takes some time for the geolocation element to be initialized and ready to respond to
        // clicks.
        waitOnLatch(2);
        JavaScriptUtils.executeJavaScriptAndWaitForResult(
                mActivityTestRule.getWebContents(), "initResultPromise()");
        ModalDialogFacility dialog = clickGeolocationElement(/* requestPrecise= */ true);
        selectLocationPrecision(precise);
        replyToDialog(dialog, PermissionTestRule.PromptDecision.ALLOW);
        checkPermission(precise);
        checkAccuracyMode(precise);
    }

    @Test
    @MediumTest
    public void testUpgradeFlow_Strings() throws Exception {
        setGeolocationContentSetting(ContentSetting.ALLOW, ContentSetting.ASK);
        ModalDialogFacility dialog = clickGetLocationButton();

        // Verify strings
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    try {
                        androidx.test.espresso.Espresso.onView(
                                        androidx.test.espresso.matcher.ViewMatchers.withText(
                                                "Change to precise"))
                                .check(
                                        androidx.test.espresso.assertion.ViewAssertions.matches(
                                                androidx.test.espresso.matcher.ViewMatchers
                                                        .isDisplayed()));
                        return true;
                    } catch (androidx.test.espresso.NoMatchingViewException e) {
                        return false;
                    }
                },
                "Dialog with 'Change to precise' not found");

        // Clean up dialog for subsequent tests
        replyToDialog(dialog, PermissionTestRule.PromptDecision.DENY);
    }

    @Test
    @MediumTest
    public void testUpgradeFlow_ChangeToPrecise() throws Exception {
        setGeolocationContentSetting(ContentSetting.ALLOW, ContentSetting.ASK);
        ModalDialogFacility dialog = clickGetLocationButton();

        replyToDialog(dialog, PermissionTestRule.PromptDecision.ALLOW);

        checkPermission(/* precise= */ true);
        checkAccuracyMode(/* precise= */ true);
    }

    @Test
    @MediumTest
    public void testUpgradeFlow_AllowThisTime() throws Exception {
        setGeolocationContentSetting(ContentSetting.ALLOW, ContentSetting.ASK);
        ModalDialogFacility dialog = clickGetLocationButton();

        replyToDialog(dialog, PermissionTestRule.PromptDecision.ALLOW_ONCE);

        // After "Allow this time", both should be ALLOW in the current session.
        checkPermission(/* precise= */ true);
        checkAccuracyMode(/* precise= */ true);
    }

    @Test
    @MediumTest
    public void testUpgradeFlow_KeepApproximate() throws Exception {
        setGeolocationContentSetting(ContentSetting.ALLOW, ContentSetting.ASK);
        ModalDialogFacility dialog = clickGetLocationButton();

        replyToDialog(dialog, PermissionTestRule.PromptDecision.DENY);

        // Precise should be BLOCK, Approximate remains ALLOW.
        checkPermission(/* precise= */ false);

        // The initial request (for precise) should have succeeded with approximate accuracy.
        checkAccuracyMode(/* precise= */ false);

        // Verify that the location chip is displayed with "allowed" content description.
        androidx.test.espresso.Espresso.onView(
                        androidx.test.espresso.matcher.ViewMatchers.withId(
                                R.id.location_bar_status_icon))
                .check(
                        androidx.test.espresso.assertion.ViewAssertions.matches(
                                org.hamcrest.Matchers.allOf(
                                        androidx.test.espresso.matcher.ViewMatchers.isDisplayed(),
                                        androidx.test.espresso.matcher.ViewMatchers
                                                .withContentDescription(
                                                        R.string
                                                                .permissions_geolocation_allowed_confirmation_screenreader_announcement))));
    }
}
