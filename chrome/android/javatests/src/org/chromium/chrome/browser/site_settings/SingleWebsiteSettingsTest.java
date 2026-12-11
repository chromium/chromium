// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.site_settings;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.assertion.ViewAssertions.doesNotExist;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.RootMatchers.isDialog;
import static androidx.test.espresso.matcher.ViewMatchers.hasDescendant;
import static androidx.test.espresso.matcher.ViewMatchers.hasSibling;
import static androidx.test.espresso.matcher.ViewMatchers.isDescendantOfA;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withChild;
import static androidx.test.espresso.matcher.ViewMatchers.withContentDescription;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withParent;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static com.google.common.truth.Truth.assertThat;

import static org.hamcrest.Matchers.allOf;
import static org.hamcrest.Matchers.containsString;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.view.View;

import androidx.annotation.StringRes;
import androidx.preference.Preference;
import androidx.preference.PreferenceFragmentCompat;
import androidx.preference.PreferenceScreen;
import androidx.test.InstrumentationRegistry;
import androidx.test.espresso.contrib.RecyclerViewActions;
import androidx.test.filters.LargeTest;
import androidx.test.filters.SmallTest;

import leakcanary.AppWatcher;

import org.junit.Assume;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.params.ParameterAnnotations.UseMethodParameter;
import org.chromium.base.test.params.ParameterAnnotations.UseRunnerDelegate;
import org.chromium.base.test.params.ParameterProvider;
import org.chromium.base.test.params.ParameterSet;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.LeakCanaryChecker.LeakCheckHook;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.settings.SettingsActivity;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.util.browser.LocationSettingsTestUtil;
import org.chromium.components.browser_ui.settings.ChromeButtonPreference;
import org.chromium.components.browser_ui.settings.ChromeImageViewPreference;
import org.chromium.components.browser_ui.settings.ChromeSwitchPreference;
import org.chromium.components.browser_ui.settings.ManagedPreferenceDelegate;
import org.chromium.components.browser_ui.site_settings.ChosenObjectInfo;
import org.chromium.components.browser_ui.site_settings.ContentSettingException;
import org.chromium.components.browser_ui.site_settings.FileEditingInfo;
import org.chromium.components.browser_ui.site_settings.GeolocationSetting;
import org.chromium.components.browser_ui.site_settings.PermissionInfo;
import org.chromium.components.browser_ui.site_settings.PermissionSetting;
import org.chromium.components.browser_ui.site_settings.SingleWebsiteSettings;
import org.chromium.components.browser_ui.site_settings.SiteSettingsCategory;
import org.chromium.components.browser_ui.site_settings.SiteSettingsDelegate;
import org.chromium.components.browser_ui.site_settings.SiteSettingsUtil;
import org.chromium.components.browser_ui.site_settings.Website;
import org.chromium.components.browser_ui.site_settings.WebsiteAddress;
import org.chromium.components.browser_ui.site_settings.WebsitePreferenceBridge;
import org.chromium.components.browser_ui.site_settings.WebsitePreferenceBridgeJni;
import org.chromium.components.content_settings.ContentSetting;
import org.chromium.components.content_settings.ContentSettingSource;
import org.chromium.components.content_settings.ContentSettingsType;
import org.chromium.components.content_settings.ProviderType;
import org.chromium.components.permissions.PermissionsAndroidFeatureList;
import org.chromium.components.permissions.PermissionsAndroidFeatureMap;
import org.chromium.media.MediaFeatures;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.List;

/** Tests that exercise functionality when showing details for a single site. */
@RunWith(ParameterizedRunner.class)
@UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
@Batch(SingleWebsiteSettingsTest.TEST_BATCH_NAME)
public class SingleWebsiteSettingsTest {
    private static final String EXAMPLE_ADDRESS = "https://example.com";

    static final String TEST_BATCH_NAME = "SingleWebsiteSettingsTest";

    @Rule
    public AutoResetCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private SiteSettingsDelegate mSiteSettingsDelegate;
    @Mock private ChromeSiteSettingsDelegate.Natives mChromeSiteSettingsDelegateJni;

    @Before
    public void setUp() {
        LocationSettingsTestUtil.setSystemLocationSettingEnabled(true);
    }

    /** A provider supplying params for {@link #testExceptionToggleShowing}. */
    public static class SingleWebsiteSettingsParams implements ParameterProvider {
        @Override
        public Iterable<ParameterSet> getParameters() {
            ArrayList<ParameterSet> testCases = new ArrayList<>();
            for (@ContentSettingsType.EnumType
            int contentSettingsType : SiteSettingsUtil.SETTINGS_ORDER) {
                // Skip LOCAL_NETWORK_ACCESS as there is no UI/permission associated with it; its
                // kept for now to allow for migrations. See
                // components/content_settings/core/browser/content_settings_default_provider.cc and
                // components/content_settings/core/browser/content_settings_pref_provider.cc.
                if (contentSettingsType == ContentSettingsType.LOCAL_NETWORK_ACCESS) {
                    continue;
                }
                int enabled = SingleWebsiteSettings.getEnabledValue(contentSettingsType);
                testCases.add(createParameterSet("Enabled_", contentSettingsType, enabled));
                testCases.add(
                        createParameterSet("Block_", contentSettingsType, ContentSetting.BLOCK));
            }
            return testCases;
        }
    }

    @Test
    @SmallTest
    @UseMethodParameter(SingleWebsiteSettingsParams.class)
    @EnableFeatures(MediaFeatures.AUTO_PICTURE_IN_PICTURE_ANDROID)
    public void testExceptionToggleShowing(
            @ContentSettingsType.EnumType int contentSettingsType,
            @ContentSetting int contentSettingValue) {
        // Preference should be added as a ChromeImageViewPreference. See
        // SingleWebsiteSettings#setUpNotificationsPreference
        Assume.assumeFalse(contentSettingsType == ContentSettingsType.NOTIFICATIONS);

        var approxGeoEnabled =
                PermissionsAndroidFeatureMap.isEnabled(
                        PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION);
        if (contentSettingsType == ContentSettingsType.GEOLOCATION && approxGeoEnabled) {
            return;
        }
        if (contentSettingsType == ContentSettingsType.GEOLOCATION_WITH_OPTIONS
                && !approxGeoEnabled) {
            return;
        }

        new SingleExceptionTestCase(contentSettingsType, contentSettingValue).run();
    }

    @Test
    @SmallTest
    public void testNotificationException() {
        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startSingleWebsitePreferences(
                        createWebsiteWithContentSettingException(
                                ContentSettingsType.NOTIFICATIONS, ContentSetting.BLOCK));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SingleWebsiteSettings websitePreferences =
                            (SingleWebsiteSettings) settingsActivity.getMainFragment();
                    assertNotNull(
                            "Notification Preference not found.",
                            websitePreferences.findPreference(
                                    SingleWebsiteSettings.getPreferenceKey(
                                            ContentSettingsType.NOTIFICATIONS)));
                });

        InstrumentationRegistry.getInstrumentation().waitForIdleSync();

        settingsActivity.finish();
    }

    @Test
    @SmallTest
    public void testNotificationSubscribeButton_Embargoed() {
        Website website =
                createWebsiteWithContentSettingException(
                        ContentSettingsType.NOTIFICATIONS,
                        ContentSetting.BLOCK,
                        /* isEmbargoed= */ true);
        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startSingleWebsitePreferences(website);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SingleWebsiteSettings websitePreferences =
                            (SingleWebsiteSettings) settingsActivity.getMainFragment();
                    websitePreferences.setHasRequestedNotificationsPermission(true);
                    websitePreferences.refreshSitePermissions();
                    Preference preference =
                            websitePreferences.findPreference(
                                    SingleWebsiteSettings.getPreferenceKey(
                                            ContentSettingsType.NOTIFICATIONS));
                    assertNotNull("Notification Preference not found.", preference);
                    assertTrue(
                            "Preference should be ChromeButtonPreference",
                            preference instanceof ChromeButtonPreference);
                });
        onView(withText(R.string.notifications_permission_subscribe)).check(matches(isDisplayed()));
        settingsActivity.finish();
    }

    @Test
    @SmallTest
    public void testNotificationSubscribeButton_BlockedNotEmbargoed() {
        Website website =
                createWebsiteWithContentSettingException(
                        ContentSettingsType.NOTIFICATIONS,
                        ContentSetting.BLOCK,
                        /* isEmbargoed= */ false);
        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startSingleWebsitePreferences(website);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SingleWebsiteSettings websitePreferences =
                            (SingleWebsiteSettings) settingsActivity.getMainFragment();
                    websitePreferences.setHasRequestedNotificationsPermission(true);
                    websitePreferences.refreshSitePermissions();
                    Preference preference =
                            websitePreferences.findPreference(
                                    SingleWebsiteSettings.getPreferenceKey(
                                            ContentSettingsType.NOTIFICATIONS));
                    assertNotNull("Notification Preference not found.", preference);
                    assertFalse(
                            "Preference should NOT be ChromeButtonPreference",
                            preference instanceof ChromeButtonPreference);
                });
        onView(withText(R.string.notifications_permission_subscribe)).check(doesNotExist());
        settingsActivity.finish();
    }

    @Test
    @SmallTest
    public void testNotificationSubscribeButton_Ask() {
        Website website =
                createWebsiteWithContentSettingException(
                        ContentSettingsType.NOTIFICATIONS,
                        ContentSetting.ASK,
                        /* isEmbargoed= */ false);
        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startSingleWebsitePreferences(website);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SingleWebsiteSettings websitePreferences =
                            (SingleWebsiteSettings) settingsActivity.getMainFragment();
                    websitePreferences.setHasRequestedNotificationsPermission(true);
                    websitePreferences.refreshSitePermissions();
                    Preference preference =
                            websitePreferences.findPreference(
                                    SingleWebsiteSettings.getPreferenceKey(
                                            ContentSettingsType.NOTIFICATIONS));
                    assertNotNull("Notification Preference not found.", preference);
                    assertTrue(
                            "Preference should be ChromeButtonPreference",
                            preference instanceof ChromeButtonPreference);
                });
        onView(withText(R.string.notifications_permission_subscribe)).check(matches(isDisplayed()));
        settingsActivity.finish();
    }

    @Test
    @SmallTest
    @EnableFeatures(PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION)
    public void testGeolocationPermission() {
        GeolocationSetting allowSetting =
                new GeolocationSetting(ContentSetting.ALLOW, ContentSetting.ALLOW);
        GeolocationSetting blockSetting =
                new GeolocationSetting(ContentSetting.BLOCK, ContentSetting.BLOCK);
        runGeolocationTest(allowSetting, blockSetting, "Allowed • Precise", "Not allowed");
    }

    @Test
    @SmallTest
    @EnableFeatures(PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION)
    public void testApproximateGeolocationPermission() {
        GeolocationSetting allowSetting =
                new GeolocationSetting(ContentSetting.ALLOW, ContentSetting.BLOCK);
        GeolocationSetting blockSetting =
                new GeolocationSetting(ContentSetting.BLOCK, ContentSetting.BLOCK);
        runGeolocationTest(allowSetting, blockSetting, "Allowed • Approximate", "Not allowed");
    }

    private void runGeolocationTest(
            GeolocationSetting allowSetting,
            GeolocationSetting blockSetting,
            String allowedText,
            String blockedText) {
        Website website =
                createWebsiteWithGeolocationPermission(allowSetting, /* isOneTime= */ false);
        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startSingleWebsitePreferences(website);
        var websitePreferences = (SingleWebsiteSettings) settingsActivity.getMainFragment();

        // Check initial state
        String preferenceKey =
                SingleWebsiteSettings.getPreferenceKey(
                        ContentSettingsType.GEOLOCATION_WITH_OPTIONS);
        Preference preference = websitePreferences.findPreference(preferenceKey);
        assertNotNull("Geolocation Preference not found.", preference);
        assertEquals(allowedText, preference.getSummary());
        assertEquals(allowSetting, getGeolocationSetting(website));

        // Change to block.
        toggleLocationPermission();
        assertEquals(blockedText, preference.getSummary());
        assertEquals(blockSetting, getGeolocationSetting(website));

        // Change back to allow.
        toggleLocationPermission();
        assertEquals(allowedText, preference.getSummary());
        assertEquals(allowSetting, getGeolocationSetting(website));

        settingsActivity.finish();
    }

    @Test
    @SmallTest
    @EnableFeatures(PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION)
    public void testOneTimePreciseGeolocationPermission() {
        GeolocationSetting allowSetting =
                new GeolocationSetting(ContentSetting.ALLOW, ContentSetting.ALLOW);
        GeolocationSetting askSetting =
                new GeolocationSetting(ContentSetting.ASK, ContentSetting.ASK);

        Website website =
                createWebsiteWithGeolocationPermission(allowSetting, /* isOneTime= */ true);
        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startSingleWebsitePreferences(website);
        var websitePreferences = (SingleWebsiteSettings) settingsActivity.getMainFragment();

        // Check initial state
        String preferenceKey =
                SingleWebsiteSettings.getPreferenceKey(
                        ContentSettingsType.GEOLOCATION_WITH_OPTIONS);
        Preference preference = websitePreferences.findPreference(preferenceKey);
        assertNotNull("Geolocation Preference not found.", preference);
        assertEquals("Allowed this time • Precise", preference.getSummary());
        assertEquals(allowSetting, getGeolocationSetting(website));

        // Delete one time permission.
        onView(withId(R.id.image_view_widget)).perform(click());
        assertNull(websitePreferences.findPreference(preferenceKey));
        assertEquals(askSetting, getGeolocationSetting(website));

        settingsActivity.finish();
    }

    @Test
    @SmallTest
    @EnableFeatures(PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION)
    public void testOneTimeApproximateGeolocationPermission() {
        GeolocationSetting allowSetting =
                new GeolocationSetting(ContentSetting.ALLOW, ContentSetting.BLOCK);
        GeolocationSetting askSetting =
                new GeolocationSetting(ContentSetting.ASK, ContentSetting.ASK);

        Website website =
                createWebsiteWithGeolocationPermission(allowSetting, /* isOneTime= */ true);
        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startSingleWebsitePreferences(website);
        var websitePreferences = (SingleWebsiteSettings) settingsActivity.getMainFragment();

        // Check initial state
        String preferenceKey =
                SingleWebsiteSettings.getPreferenceKey(
                        ContentSettingsType.GEOLOCATION_WITH_OPTIONS);
        Preference preference = websitePreferences.findPreference(preferenceKey);
        assertNotNull("Geolocation Preference not found.", preference);
        assertEquals("Allowed this time • Approximate", preference.getSummary());
        assertEquals(allowSetting, getGeolocationSetting(website));

        // Delete one time permission.
        onView(withId(R.id.image_view_widget)).perform(click());
        assertNull(websitePreferences.findPreference(preferenceKey));
        assertEquals(askSetting, getGeolocationSetting(website));

        settingsActivity.finish();
    }

    @Test
    @SmallTest
    @EnableFeatures(PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION)
    public void testGeolocationPermissionWithoutAppLevelPermission() {
        // Disable android location permission.
        LocationSettingsTestUtil.setSystemAndAndroidLocationSettings(
                /* systemEnabled= */ true,
                /* androidEnabled= */ false,
                /* androidFineEnabled= */ false);

        GeolocationSetting allowSetting =
                new GeolocationSetting(ContentSetting.ALLOW, ContentSetting.BLOCK);

        Website website =
                createWebsiteWithGeolocationPermission(allowSetting, /* isOneTime= */ false);
        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startSingleWebsitePreferences(website);
        var websitePreferences = (SingleWebsiteSettings) settingsActivity.getMainFragment();

        // Check initial state
        String preferenceKey =
                SingleWebsiteSettings.getPreferenceKey(
                        ContentSettingsType.GEOLOCATION_WITH_OPTIONS);
        Preference preference = websitePreferences.findPreference(preferenceKey);
        assertNotNull("Geolocation Preference not found.", preference);
        assertEquals("Allowed • Approximate", preference.getSummary());
        assertFalse(preference.isEnabled());

        Preference warning =
                websitePreferences.findPreference(
                        SingleWebsiteSettings.PREF_OS_PERMISSIONS_WARNING);
        assertNotNull(warning);
        assertEquals(
                "To let Chromium access your location, also turn on location in Android Settings.",
                warning.getTitle().toString());

        settingsActivity.finish();
    }

    @Test
    @SmallTest
    @EnableFeatures(PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION)
    public void testGeolocationPermissionWithOnlyCoarseAppLevelPermission() {
        // Disable android location permission.
        LocationSettingsTestUtil.setSystemAndAndroidLocationSettings(
                /* systemEnabled= */ true,
                /* androidEnabled= */ true,
                /* androidFineEnabled= */ false);

        GeolocationSetting allowSetting =
                new GeolocationSetting(ContentSetting.ALLOW, ContentSetting.ALLOW);

        Website website =
                createWebsiteWithGeolocationPermission(allowSetting, /* isOneTime= */ false);
        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startSingleWebsitePreferences(website);
        var websitePreferences = (SingleWebsiteSettings) settingsActivity.getMainFragment();

        // Check initial state
        String preferenceKey =
                SingleWebsiteSettings.getPreferenceKey(
                        ContentSettingsType.GEOLOCATION_WITH_OPTIONS);
        Preference preference = websitePreferences.findPreference(preferenceKey);
        assertNotNull("Geolocation Preference not found.", preference);
        assertEquals("Allowed • Using approximate", preference.getSummary());
        assertTrue(preference.isEnabled());

        Preference warning =
                websitePreferences.findPreference(
                        SingleWebsiteSettings.PREF_OS_PERMISSIONS_WARNING);
        assertNotNull(warning);
        assertEquals(
                "You can turn on precise location in Android Settings.",
                warning.getTitle().toString());

        // Open the location settings subpage.
        onView(withText(containsString("Location"))).perform(click());

        int summaryResId = R.string.website_settings_using_approximate_location_summary;
        // The subpage should show the summary on the 'Precise' option.
        onView(withText("Precise")).check(matches(hasSibling(withText(summaryResId))));

        // When 'Approximate' is selected, the summary should disappear.
        onView(withText(R.string.website_settings_permissions_geolocation_approximate))
                .perform(click());
        onView(withText(summaryResId)).check(doesNotExist());

        // When 'Precise' is selected again, the summary should reappear.
        onView(withText(R.string.website_settings_permissions_geolocation_precise))
                .perform(click());
        onView(withText("Precise")).check(matches(hasSibling(withText(summaryResId))));

        settingsActivity.finish();
    }

    @Test
    @SmallTest
    @DisableFeatures(PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION)
    public void
            testGeolocationPermissionWithOnlyCoarseAppLevelPermissionAndApproxGeolocationPermissionDisabled() {
        // Disable android location permission.
        LocationSettingsTestUtil.setSystemAndAndroidLocationSettings(
                /* systemEnabled= */ true,
                /* androidEnabled= */ true,
                /* androidFineEnabled= */ false);

        Website website =
                createWebsiteWithGeolocationPermission(
                        ContentSetting.ALLOW, /* isOneTime= */ false);
        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startSingleWebsitePreferences(website);
        var websitePreferences = (SingleWebsiteSettings) settingsActivity.getMainFragment();

        // Check initial state
        String preferenceKey =
                SingleWebsiteSettings.getPreferenceKey(ContentSettingsType.GEOLOCATION);
        Preference preference = websitePreferences.findPreference(preferenceKey);
        assertNotNull("Geolocation Preference not found.", preference);
        assertEquals("Allowed", preference.getSummary());
        assertTrue(preference.isEnabled());
        Preference warning =
                websitePreferences.findPreference(
                        SingleWebsiteSettings.PREF_OS_PERMISSIONS_WARNING);
        assertNull(warning);

        settingsActivity.finish();
    }

    @Test
    @SmallTest
    @EnableFeatures(PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION)
    public void testGeolocationPermissionWithOnlyCoarseAppLevelPermissionOneTime() {
        // Disable android location permission.
        LocationSettingsTestUtil.setSystemAndAndroidLocationSettings(
                /* systemEnabled= */ true,
                /* androidEnabled= */ true,
                /* androidFineEnabled= */ false);

        GeolocationSetting allowSetting =
                new GeolocationSetting(ContentSetting.ALLOW, ContentSetting.ALLOW);
        Website website =
                createWebsiteWithGeolocationPermission(allowSetting, /* isOneTime= */ true);
        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startSingleWebsitePreferences(website);
        var websitePreferences = (SingleWebsiteSettings) settingsActivity.getMainFragment();

        // Check initial state
        String preferenceKey =
                SingleWebsiteSettings.getPreferenceKey(
                        ContentSettingsType.GEOLOCATION_WITH_OPTIONS);
        Preference preference = websitePreferences.findPreference(preferenceKey);
        assertNotNull("Geolocation Preference not found.", preference);
        assertEquals("Allowed this time • Using approximate", preference.getSummary());
        assertTrue(preference.isEnabled());

        Preference warning =
                websitePreferences.findPreference(
                        SingleWebsiteSettings.PREF_OS_PERMISSIONS_WARNING);
        assertNotNull(warning);
        assertEquals(
                "You can turn on precise location in Android Settings.",
                warning.getTitle().toString());

        settingsActivity.finish();
    }

    @Test
    @SmallTest
    @DisableFeatures(PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION)
    public void
            testGeolocationPermissionWithOnlyCoarseAppLevelPermissionOneTimeAndApproxGeolocationPermissionDisabled() {
        // Disable android location permission.
        LocationSettingsTestUtil.setSystemAndAndroidLocationSettings(
                /* systemEnabled= */ true,
                /* androidEnabled= */ true,
                /* androidFineEnabled= */ false);

        Website website =
                createWebsiteWithGeolocationPermission(ContentSetting.ALLOW, /* isOneTime= */ true);
        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startSingleWebsitePreferences(website);
        var websitePreferences = (SingleWebsiteSettings) settingsActivity.getMainFragment();

        // Check initial state
        String preferenceKey =
                SingleWebsiteSettings.getPreferenceKey(ContentSettingsType.GEOLOCATION);
        Preference preference = websitePreferences.findPreference(preferenceKey);
        assertNotNull("Geolocation Preference not found.", preference);
        assertEquals("Allowed this time", preference.getSummary());
        assertTrue(preference.isEnabled());

        Preference warning =
                websitePreferences.findPreference(
                        SingleWebsiteSettings.PREF_OS_PERMISSIONS_WARNING);
        assertNull(warning);

        settingsActivity.finish();
    }

    @Test
    @SmallTest
    @EnableFeatures(PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION)
    public void testGeolocationPermissionWithSystemLocationDisabled() {
        // Disable android location permission.
        LocationSettingsTestUtil.setSystemAndAndroidLocationSettings(
                /* systemEnabled= */ false,
                /* androidEnabled= */ true,
                /* androidFineEnabled= */ true);

        GeolocationSetting allowSetting =
                new GeolocationSetting(ContentSetting.ALLOW, ContentSetting.ALLOW);

        Website website =
                createWebsiteWithGeolocationPermission(allowSetting, /* isOneTime= */ false);
        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startSingleWebsitePreferences(website);
        var websitePreferences = (SingleWebsiteSettings) settingsActivity.getMainFragment();

        // Check initial state
        String preferenceKey =
                SingleWebsiteSettings.getPreferenceKey(
                        ContentSettingsType.GEOLOCATION_WITH_OPTIONS);
        Preference preference = websitePreferences.findPreference(preferenceKey);
        assertNotNull("Geolocation Preference not found.", preference);
        assertEquals("Allowed • Precise", preference.getSummary());
        assertFalse(preference.isEnabled());

        Preference warning =
                websitePreferences.findPreference(
                        SingleWebsiteSettings.PREF_OS_PERMISSIONS_WARNING_EXTRA);
        assertNotNull(warning);
        assertEquals(
                "Location access is off for this device. Turn it on in Android Settings.",
                warning.getTitle().toString());

        settingsActivity.finish();
    }

    private static void toggleLocationPermission() {
        onView(
                        allOf(
                                withId(R.id.switch_container),
                                withParent(
                                        withParent(
                                                hasSibling(
                                                        withChild(
                                                                withText(
                                                                        containsString(
                                                                                "Location"))))))))
                .perform(click());
    }

    private GeolocationSetting getGeolocationSetting(Website website) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    return website.getPermissionInfo(ContentSettingsType.GEOLOCATION_WITH_OPTIONS)
                            .getGeolocationSetting(mCtaTestRule.getProfile(/* incognito= */ false));
                });
    }

    @Test
    @SmallTest
    public void testDesktopSiteException() {
        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startSingleWebsitePreferences(
                        createWebsiteWithContentSettingException(
                                ContentSettingsType.REQUEST_DESKTOP_SITE, ContentSetting.ALLOW));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    var websitePreferences =
                            (SingleWebsiteSettings) settingsActivity.getMainFragment();
                    assertNotNull(
                            "Desktop site preference should be present.",
                            websitePreferences.findPreference(
                                    SingleWebsiteSettings.getPreferenceKey(
                                            ContentSettingsType.REQUEST_DESKTOP_SITE)));
                });
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        settingsActivity.finish();
    }

    @Test
    @SmallTest
    public void testChoosenObjectPermission() {
        String origin = "https://example.com";
        Website website = new Website(WebsiteAddress.create(origin), WebsiteAddress.create(origin));
        String object =
                """
                {"name": "Some device",
                 "ephemeral-guid": "1",
                 "product-id": "2",
                 "serial-number": "3"}\
                """;
        website.addChosenObjectInfo(
                new ChosenObjectInfo(
                        ContentSettingsType.USB_CHOOSER_DATA,
                        origin,
                        "Some device",
                        object,
                        /* isManaged= */ false));
        website.addChosenObjectInfo(
                new ChosenObjectInfo(
                        ContentSettingsType.USB_CHOOSER_DATA,
                        origin,
                        "A managed device",
                        "not needed",
                        /* isManaged= */ true));

        // Open site settings and check that permissions are displayed.
        SettingsActivity activity = SiteSettingsTestUtils.startSingleWebsitePreferences(website);
        onView(withText("Some device")).check(matches(isDisplayed()));
        onView(withContentDescription("Revoke device permission for Some device"))
                .check(matches(isDisplayed()));
        onView(withText("A managed device")).check(matches(isDisplayed()));
        onView(withContentDescription("Revoke device permission for A managed device"))
                .check(doesNotExist());

        SingleWebsiteSettings websitePreferences =
                (SingleWebsiteSettings) activity.getMainFragment();
        for (int i = 0; i < websitePreferences.getPreferenceScreen().getPreferenceCount(); i++) {
            Preference preference = websitePreferences.getPreferenceScreen().getPreference(i);
            if ("Some device".equals(preference.getTitle())
                    || "A managed device".equals(preference.getTitle())) {
                assertFalse(preference.isSelectable());
                assertTrue(((ChromeImageViewPreference) preference).getButton().isClickable());
            }
        }

        // Reset permission and check that only the non-managed permission is removed.
        onView(withText(containsString("reset"))).perform(click());
        onView(withText("Delete & reset")).perform(click());
        onView(withText("Some device")).check(doesNotExist());
        onView(withText("A managed device")).check(matches(isDisplayed()));
        activity.finish();
    }

    @Test
    @SmallTest
    public void testFileEditingGrants() {
        when(mSiteSettingsDelegate.getFileSystemAccessGrants(EXAMPLE_ADDRESS))
                .thenReturn(new String[][] {{"path1"}, {"display1"}});
        WebsiteAddress address = WebsiteAddress.create(EXAMPLE_ADDRESS);
        Website website = new Website(address, address);
        website.setFileEditingInfo(new FileEditingInfo(mSiteSettingsDelegate, EXAMPLE_ADDRESS));

        // Open site settings and check that the file edit grant is shown.
        SettingsActivity activity = SiteSettingsTestUtils.startSingleWebsitePreferences(website);
        onView(withText("Files this site can view or edit")).check(matches(isDisplayed()));
        onView(withText("display1")).check(matches(isDisplayed()));

        // Click trash icon to remove grant and check grant and header are removed.
        when(mSiteSettingsDelegate.getFileSystemAccessGrants(EXAMPLE_ADDRESS))
                .thenReturn(new String[][] {{}, {}});
        onView(withContentDescription("Delete file editing grant? display1")).perform(click());
        onView(withText("Files this site can view or edit")).check(doesNotExist());
        onView(withText("display1")).check(doesNotExist());
        activity.finish();
    }

    private Website createWebsiteWithFileEditingGrant() {
        when(mSiteSettingsDelegate.getFileSystemAccessGrants(EXAMPLE_ADDRESS))
                .thenReturn(new String[][] {{"path1"}, {"display1"}});
        WebsiteAddress address = WebsiteAddress.create(EXAMPLE_ADDRESS);
        Website website = new Website(address, address);
        website.setFileEditingInfo(new FileEditingInfo(mSiteSettingsDelegate, EXAMPLE_ADDRESS));
        return website;
    }

    private static void scrollToAndClickPreference(@StringRes int textResId) {
        onView(allOf(withId(R.id.recycler_view), isDescendantOfA(withId(R.id.preferences_detail))))
                .perform(RecyclerViewActions.scrollTo(hasDescendant(withText(textResId))));
        onView(withText(textResId)).perform(click());
    }

    private void assertFileEditingGrantsRevoked(SettingsActivity activity) {
        onView(withText("Files this site can view or edit")).check(doesNotExist());
        onView(withText("display1")).check(doesNotExist());
        Profile profile =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            SingleWebsiteSettings websitePreferences =
                                    (SingleWebsiteSettings) activity.getMainFragment();
                            assertTrue(
                                    websitePreferences
                                            .getSite()
                                            .getFileEditingInfo()
                                            .getGrants()
                                            .isEmpty());
                            return mCtaTestRule.getProfile(/* incognito= */ false);
                        });
        verify(mChromeSiteSettingsDelegateJni)
                .revokeFileSystemAccessGrants(eq(profile), eq(EXAMPLE_ADDRESS));
        verify(mChromeSiteSettingsDelegateJni, never())
                .revokeFileSystemAccessGrant(any(), any(), any());
    }

    @Test
    @SmallTest
    public void testResetSiteRemovesFileEditingGrants() {
        ChromeSiteSettingsDelegate.Natives originalJni = ChromeSiteSettingsDelegateJni.get();
        ChromeSiteSettingsDelegateJni.setInstanceForTesting(mChromeSiteSettingsDelegateJni);
        SettingsActivity activity = null;
        try {
            Website website = createWebsiteWithFileEditingGrant();
            website.addChosenObjectInfo(
                    new ChosenObjectInfo(
                            ContentSettingsType.USB_CHOOSER_DATA,
                            EXAMPLE_ADDRESS,
                            "A managed device",
                            "not needed",
                            /* isManaged= */ true));

            activity = SiteSettingsTestUtils.startSingleWebsitePreferences(website);
            onView(withText("Files this site can view or edit")).check(matches(isDisplayed()));
            onView(withText("display1")).check(matches(isDisplayed()));
            onView(withText("A managed device")).check(matches(isDisplayed()));

            scrollToAndClickPreference(R.string.website_reset_full);
            onView(withText("Delete & reset")).inRoot(isDialog()).perform(click());

            onView(withText("A managed device")).check(matches(isDisplayed()));
            assertFileEditingGrantsRevoked(activity);
        } finally {
            if (activity != null) {
                activity.finish();
            }
            ChromeSiteSettingsDelegateJni.setInstanceForTesting(originalJni);
        }
    }

    @Test
    @SmallTest
    public void testResetPermissionsOnlyDialogRevokesFileEditingGrants() {
        ChromeSiteSettingsDelegate.Natives originalJni = ChromeSiteSettingsDelegateJni.get();
        ChromeSiteSettingsDelegateJni.setInstanceForTesting(mChromeSiteSettingsDelegateJni);
        SettingsActivity activity = null;
        try {
            activity =
                    SiteSettingsTestUtils.startSingleWebsitePreferences(
                            createWebsiteWithFileEditingGrant());
            SettingsActivity launchedActivity = activity;
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        SingleWebsiteSettings websitePreferences =
                                (SingleWebsiteSettings) launchedActivity.getMainFragment();
                        websitePreferences.setHideNonPermissionPreferences(true);
                        websitePreferences.refreshSitePermissions();
                    });
            onView(withText("Files this site can view or edit")).check(matches(isDisplayed()));
            onView(withText("display1")).check(matches(isDisplayed()));

            scrollToAndClickPreference(R.string.page_info_permissions_reset);
            onView(withText(R.string.reset)).inRoot(isDialog()).perform(click());

            assertFileEditingGrantsRevoked(activity);
        } finally {
            if (activity != null) {
                activity.finish();
            }
            ChromeSiteSettingsDelegateJni.setInstanceForTesting(originalJni);
        }
    }

    @Test
    @SmallTest
    @DisableIf.Device(DeviceFormFactor.AUTOMOTIVE) // crbug.com/573749542
    public void testStorageAccessPermission() {
        int type = ContentSettingsType.STORAGE_ACCESS;
        GURL example = new GURL("https://example.com");
        GURL embedded2 = new GURL("https://embedded2.com");

        Website website =
                createWebsiteWithStorageAccessPermission(
                        "https://[*.]embedded.com",
                        "https://[*.]example.com",
                        ContentSetting.ALLOW);
        Website website2 =
                createWebsiteWithStorageAccessPermission(
                        "https://[*.]embedded2.com",
                        "https://[*.]example.com",
                        ContentSetting.BLOCK);
        Website other =
                createWebsiteWithStorageAccessPermission(
                        "https://[*.]embedded.com", "https://[*.]foo.com", ContentSetting.BLOCK);
        Website merged =
                SingleWebsiteSettings.mergePermissionAndStorageInfoForTopLevelOrigin(
                        WebsiteAddress.create(EXAMPLE_ADDRESS), List.of(website, website2, other));

        var exceptions = merged.getEmbeddedPermissions().get(type);
        assertThat(exceptions.size()).isEqualTo(2);
        assertThat(exceptions.get(0).getContentSetting()).isEqualTo(ContentSetting.ALLOW);
        assertThat(exceptions.get(1).getContentSetting()).isEqualTo(ContentSetting.BLOCK);
        assertEquals(ContentSetting.BLOCK, getStorageAccessSetting(type, embedded2, example));

        // Open site settings.
        SettingsActivity activity = SiteSettingsTestUtils.startSingleWebsitePreferences(merged);
        onView(withText("embedded.com allowed")).check(matches(isDisplayed()));

        // Toggle the second permission.
        onView(withText("embedded2.com blocked")).check(matches(isDisplayed())).perform(click());
        assertEquals(ContentSetting.ALLOW, getStorageAccessSetting(type, embedded2, example));

        // Reset permission.
        onView(withText(containsString("reset"))).perform(click());
        onView(withText("Delete & reset")).perform(click());
        onView(withText("Embedded content")).check(doesNotExist());
        assertEquals(ContentSetting.ASK, getStorageAccessSetting(type, embedded2, example));
        activity.finish();
    }

    private int getStorageAccessSetting(
            @ContentSettingsType.EnumType int contentSettingType,
            GURL primaryUrl,
            GURL secondaryUrl) {
        int[] result = {0};
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    result[0] =
                            WebsitePreferenceBridge.getContentSetting(
                                    mCtaTestRule.getProfile(/* incognito= */ false),
                                    contentSettingType,
                                    primaryUrl,
                                    secondaryUrl);
                });
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        return result[0];
    }

    @Test
    @SmallTest
    public void testContentSettingException_ManagedByPolicy() {
        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startSingleWebsitePreferences(
                        createWebsiteWithContentSettingException(
                                ContentSettingsType.JAVASCRIPT,
                                ContentSetting.ALLOW,
                                ProviderType.POLICY_PROVIDER));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SingleWebsiteSettings websitePreferences =
                            (SingleWebsiteSettings) settingsActivity.getMainFragment();
                    ChromeSwitchPreference preference =
                            websitePreferences.findPreference(
                                    SingleWebsiteSettings.getPreferenceKey(
                                            ContentSettingsType.JAVASCRIPT));
                    assertNotNull("Preference not found.", preference);
                    ManagedPreferenceDelegate delegate = preference.getManagedPreferenceDelegate();
                    assertNotNull("ManagedPreferenceDelegate not found.", delegate);
                    assertTrue(
                            "Preference should be controlled by policy.",
                            delegate.isPreferenceControlledByPolicy(preference));
                    assertFalse(
                            "Preference should not be controlled by custodian.",
                            delegate.isPreferenceControlledByCustodian(preference));
                    assertTrue(
                            "Preference clicks should be disabled.",
                            delegate.isPreferenceClickDisabled(preference));
                    assertFalse("Preference should be disabled.", preference.isEnabled());
                });
        settingsActivity.finish();
    }

    @Test
    @SmallTest
    public void testContentSettingException_ManagedByCustodian() {
        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startSingleWebsitePreferences(
                        createWebsiteWithContentSettingException(
                                ContentSettingsType.JAVASCRIPT,
                                ContentSetting.ALLOW,
                                ProviderType.SUPERVISED_PROVIDER));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SingleWebsiteSettings websitePreferences =
                            (SingleWebsiteSettings) settingsActivity.getMainFragment();
                    ChromeSwitchPreference preference =
                            websitePreferences.findPreference(
                                    SingleWebsiteSettings.getPreferenceKey(
                                            ContentSettingsType.JAVASCRIPT));
                    assertNotNull("Preference not found.", preference);
                    ManagedPreferenceDelegate delegate = preference.getManagedPreferenceDelegate();
                    assertNotNull("ManagedPreferenceDelegate not found.", delegate);
                    assertFalse(
                            "Preference should not be controlled by policy.",
                            delegate.isPreferenceControlledByPolicy(preference));
                    assertTrue(
                            "Preference should be controlled by custodian.",
                            delegate.isPreferenceControlledByCustodian(preference));
                    assertTrue(
                            "Preference clicks should be disabled.",
                            delegate.isPreferenceClickDisabled(preference));
                    assertFalse("Preference should be disabled.", preference.isEnabled());
                });
        settingsActivity.finish();
    }

    @Test
    @SmallTest
    public void testContentSettingException_NotManaged() {
        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startSingleWebsitePreferences(
                        createWebsiteWithContentSettingException(
                                ContentSettingsType.JAVASCRIPT,
                                ContentSetting.ALLOW,
                                ProviderType.PREF_PROVIDER));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SingleWebsiteSettings websitePreferences =
                            (SingleWebsiteSettings) settingsActivity.getMainFragment();
                    ChromeSwitchPreference preference =
                            websitePreferences.findPreference(
                                    SingleWebsiteSettings.getPreferenceKey(
                                            ContentSettingsType.JAVASCRIPT));
                    assertNotNull("Preference not found.", preference);
                    ManagedPreferenceDelegate delegate = preference.getManagedPreferenceDelegate();
                    assertNotNull("ManagedPreferenceDelegate not found.", delegate);
                    assertFalse(
                            "Preference should not be controlled by policy.",
                            delegate.isPreferenceControlledByPolicy(preference));
                    assertFalse(
                            "Preference should not be controlled by custodian.",
                            delegate.isPreferenceControlledByCustodian(preference));
                    assertFalse(
                            "Preference clicks should not be disabled.",
                            delegate.isPreferenceClickDisabled(preference));
                    assertTrue("Preference should be enabled.", preference.isEnabled());
                });
        settingsActivity.finish();
    }

    @Test
    @SmallTest
    public void testNotificationPermission_ManagedByPolicy() {
        WebsitePreferenceBridge.Natives originalJni = WebsitePreferenceBridgeJni.get();
        WebsitePreferenceBridge.Natives mockJni = mock(WebsitePreferenceBridge.Natives.class);
        WebsitePreferenceBridgeJni.setInstanceForTesting(mockJni);
        try {
            when(mockJni.getPermissionSettingWithEmbargo(
                            any(), eq(ContentSettingsType.NOTIFICATIONS), any(), any()))
                    .thenReturn(
                            new PermissionSetting(
                                    null,
                                    ContentSetting.BLOCK,
                                    /* isOneTime= */ false,
                                    ContentSettingSource.POLICY));
            Website website = createWebsiteWithNotificationPermission(ContentSetting.BLOCK);
            SettingsActivity settingsActivity =
                    SiteSettingsTestUtils.startSingleWebsitePreferences(website);
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        SingleWebsiteSettings websitePreferences =
                                (SingleWebsiteSettings) settingsActivity.getMainFragment();
                        Preference preference =
                                websitePreferences.findPreference(
                                        SingleWebsiteSettings.getPreferenceKey(
                                                ContentSettingsType.NOTIFICATIONS));
                        assertNotNull("Notification preference not found.", preference);
                        assertTrue(
                                "Preference should be ChromeImageViewPreference",
                                preference instanceof ChromeImageViewPreference);
                        assertNull(
                                "There should be no ContentSettingException for notifications.",
                                website.getContentSettingException(
                                        ContentSettingsType.NOTIFICATIONS));
                        assertFalse("Preference should be disabled.", preference.isEnabled());
                    });
            settingsActivity.finish();
        } finally {
            WebsitePreferenceBridgeJni.setInstanceForTesting(originalJni);
        }
    }

    @Test
    @SmallTest
    public void testDefaultSetting_ManagedByPolicy() {
        WebsitePreferenceBridge.Natives originalJni = WebsitePreferenceBridgeJni.get();
        WebsitePreferenceBridge.Natives mockJni = mock(WebsitePreferenceBridge.Natives.class);
        WebsitePreferenceBridgeJni.setInstanceForTesting(mockJni);
        try {
            when(mockJni.isContentSettingEnabled(any(), eq(ContentSettingsType.JAVASCRIPT)))
                    .thenReturn(false);
            when(mockJni.getDefaultContentSettingProviderSource(
                            any(), eq(ContentSettingsType.JAVASCRIPT)))
                    .thenReturn(ContentSettingSource.POLICY);
            WebsiteAddress address = WebsiteAddress.create(EXAMPLE_ADDRESS);
            Website website = new Website(address, address);
            SettingsActivity settingsActivity =
                    SiteSettingsTestUtils.startSingleWebsitePreferences(website);
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        SingleWebsiteSettings websitePreferences =
                                (SingleWebsiteSettings) settingsActivity.getMainFragment();
                        ChromeSwitchPreference preference =
                                websitePreferences.findPreference(
                                        SingleWebsiteSettings.getPreferenceKey(
                                                ContentSettingsType.JAVASCRIPT));
                        assertNotNull("JavaScript preference not found.", preference);
                        assertNull(
                                "There should be no ContentSettingException for JavaScript.",
                                website.getContentSettingException(ContentSettingsType.JAVASCRIPT));
                        ManagedPreferenceDelegate delegate =
                                preference.getManagedPreferenceDelegate();
                        assertNotNull("ManagedPreferenceDelegate not found.", delegate);
                        assertTrue(
                                "Preference should be controlled by policy.",
                                delegate.isPreferenceControlledByPolicy(preference));
                        assertFalse(
                                "Preference should not be controlled by custodian.",
                                delegate.isPreferenceControlledByCustodian(preference));
                        assertTrue(
                                "Preference clicks should be disabled.",
                                delegate.isPreferenceClickDisabled(preference));
                        assertFalse("Preference should be disabled.", preference.isEnabled());
                    });
            settingsActivity.finish();
        } finally {
            WebsitePreferenceBridgeJni.setInstanceForTesting(originalJni);
        }
    }

    @Test
    @SmallTest
    public void testEmbeddedPermission_ManagedByPolicy() {
        Website website =
                createWebsiteWithStorageAccessPermission(
                        "https://[*.]embedded.com",
                        "https://[*.]example.com",
                        ContentSetting.ALLOW,
                        ProviderType.POLICY_PROVIDER);
        Website merged =
                SingleWebsiteSettings.mergePermissionAndStorageInfoForTopLevelOrigin(
                        WebsiteAddress.create(EXAMPLE_ADDRESS), List.of(website));
        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startSingleWebsitePreferences(merged);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SingleWebsiteSettings websitePreferences =
                            (SingleWebsiteSettings) settingsActivity.getMainFragment();
                    PreferenceScreen screen = websitePreferences.getPreferenceScreen();
                    ChromeSwitchPreference preference = null;
                    for (int i = 0; i < screen.getPreferenceCount(); i++) {
                        Preference pref = screen.getPreference(i);
                        if (pref instanceof ChromeSwitchPreference switchPref
                                && pref.getSummary() != null
                                && pref.getSummary().toString().contains("embedded.com")) {
                            preference = switchPref;
                            break;
                        }
                    }
                    assertNotNull("Embedded permission preference not found.", preference);
                    ManagedPreferenceDelegate delegate = preference.getManagedPreferenceDelegate();
                    assertNotNull("ManagedPreferenceDelegate not found.", delegate);
                    assertTrue(
                            "Preference should be controlled by policy.",
                            delegate.isPreferenceControlledByPolicy(preference));
                    assertFalse(
                            "Preference should not be controlled by custodian.",
                            delegate.isPreferenceControlledByCustodian(preference));
                    assertTrue(
                            "Preference clicks should be disabled.",
                            delegate.isPreferenceClickDisabled(preference));
                    assertFalse("Preference should be disabled.", preference.isEnabled());
                });
        settingsActivity.finish();
    }

    @Test
    @SmallTest
    public void testEmbeddedPermission_ManagedByCustodian() {
        Website website =
                createWebsiteWithStorageAccessPermission(
                        "https://[*.]embedded.com",
                        "https://[*.]example.com",
                        ContentSetting.ALLOW,
                        ProviderType.SUPERVISED_PROVIDER);
        Website merged =
                SingleWebsiteSettings.mergePermissionAndStorageInfoForTopLevelOrigin(
                        WebsiteAddress.create(EXAMPLE_ADDRESS), List.of(website));
        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startSingleWebsitePreferences(merged);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SingleWebsiteSettings websitePreferences =
                            (SingleWebsiteSettings) settingsActivity.getMainFragment();
                    PreferenceScreen screen = websitePreferences.getPreferenceScreen();
                    ChromeSwitchPreference preference = null;
                    for (int i = 0; i < screen.getPreferenceCount(); i++) {
                        Preference pref = screen.getPreference(i);
                        if (pref instanceof ChromeSwitchPreference switchPref
                                && pref.getSummary() != null
                                && pref.getSummary().toString().contains("embedded.com")) {
                            preference = switchPref;
                            break;
                        }
                    }
                    assertNotNull("Embedded permission preference not found.", preference);
                    ManagedPreferenceDelegate delegate = preference.getManagedPreferenceDelegate();
                    assertNotNull("ManagedPreferenceDelegate not found.", delegate);
                    assertFalse(
                            "Preference should not be controlled by policy.",
                            delegate.isPreferenceControlledByPolicy(preference));
                    assertTrue(
                            "Preference should be controlled by custodian.",
                            delegate.isPreferenceControlledByCustodian(preference));
                    assertTrue(
                            "Preference clicks should be disabled.",
                            delegate.isPreferenceClickDisabled(preference));
                    assertFalse("Preference should be disabled.", preference.isEnabled());
                });
        settingsActivity.finish();
    }

    @Test
    @SmallTest
    public void testEmbeddedPermission_NotManaged() {
        Website website =
                createWebsiteWithStorageAccessPermission(
                        "https://[*.]embedded.com",
                        "https://[*.]example.com",
                        ContentSetting.ALLOW,
                        ProviderType.PREF_PROVIDER);
        Website merged =
                SingleWebsiteSettings.mergePermissionAndStorageInfoForTopLevelOrigin(
                        WebsiteAddress.create(EXAMPLE_ADDRESS), List.of(website));
        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startSingleWebsitePreferences(merged);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SingleWebsiteSettings websitePreferences =
                            (SingleWebsiteSettings) settingsActivity.getMainFragment();
                    PreferenceScreen screen = websitePreferences.getPreferenceScreen();
                    ChromeSwitchPreference preference = null;
                    for (int i = 0; i < screen.getPreferenceCount(); i++) {
                        Preference pref = screen.getPreference(i);
                        if (pref instanceof ChromeSwitchPreference switchPref
                                && pref.getSummary() != null
                                && pref.getSummary().toString().contains("embedded.com")) {
                            preference = switchPref;
                            break;
                        }
                    }
                    assertNotNull("Embedded permission preference not found.", preference);
                    ManagedPreferenceDelegate delegate = preference.getManagedPreferenceDelegate();
                    assertNotNull("ManagedPreferenceDelegate not found.", delegate);
                    assertFalse(
                            "Preference should not be controlled by policy.",
                            delegate.isPreferenceControlledByPolicy(preference));
                    assertFalse(
                            "Preference should not be controlled by custodian.",
                            delegate.isPreferenceControlledByCustodian(preference));
                    assertFalse(
                            "Preference clicks should not be disabled.",
                            delegate.isPreferenceClickDisabled(preference));
                    assertTrue("Preference should be enabled.", preference.isEnabled());
                });
        settingsActivity.finish();
    }

    @Test
    @SmallTest
    @DisableFeatures(PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION)
    public void testPermissionWithoutException_ManagedByPolicy() {
        WebsitePreferenceBridge.Natives originalJni = WebsitePreferenceBridgeJni.get();
        WebsitePreferenceBridge.Natives mockJni = mock(WebsitePreferenceBridge.Natives.class);
        WebsitePreferenceBridgeJni.setInstanceForTesting(mockJni);
        try {
            when(mockJni.getPermissionSettingWithEmbargo(
                            any(), eq(ContentSettingsType.GEOLOCATION), any(), any()))
                    .thenReturn(
                            new PermissionSetting(
                                    null,
                                    ContentSetting.ALLOW,
                                    /* isOneTime= */ false,
                                    ContentSettingSource.POLICY));
            Website website =
                    createWebsiteWithGeolocationPermission(
                            ContentSetting.ALLOW, /* isOneTime= */ false);
            SettingsActivity settingsActivity =
                    SiteSettingsTestUtils.startSingleWebsitePreferences(website);
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        SingleWebsiteSettings websitePreferences =
                                (SingleWebsiteSettings) settingsActivity.getMainFragment();
                        ChromeSwitchPreference preference =
                                websitePreferences.findPreference(
                                        SingleWebsiteSettings.getPreferenceKey(
                                                ContentSettingsType.GEOLOCATION));
                        assertNotNull("Preference not found.", preference);
                        assertNull(
                                "There should be no ContentSettingException for geolocation.",
                                website.getContentSettingException(
                                        ContentSettingsType.GEOLOCATION));
                        ManagedPreferenceDelegate delegate =
                                preference.getManagedPreferenceDelegate();
                        assertNotNull("ManagedPreferenceDelegate not found.", delegate);
                        assertTrue(
                                "Should be controlled by policy.",
                                delegate.isPreferenceControlledByPolicy(preference));
                        assertFalse(
                                "Should not be controlled by custodian.",
                                delegate.isPreferenceControlledByCustodian(preference));
                        assertFalse("Preference should be disabled.", preference.isEnabled());
                    });
            settingsActivity.finish();
        } finally {
            WebsitePreferenceBridgeJni.setInstanceForTesting(originalJni);
        }
    }

    @Test
    @SmallTest
    @DisableFeatures(PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION)
    public void testPermissionWithoutException_ManagedByCustodian() {
        WebsitePreferenceBridge.Natives originalJni = WebsitePreferenceBridgeJni.get();
        WebsitePreferenceBridge.Natives mockJni = mock(WebsitePreferenceBridge.Natives.class);
        WebsitePreferenceBridgeJni.setInstanceForTesting(mockJni);
        try {
            when(mockJni.getPermissionSettingWithEmbargo(
                            any(), eq(ContentSettingsType.GEOLOCATION), any(), any()))
                    .thenReturn(
                            new PermissionSetting(
                                    null,
                                    ContentSetting.ALLOW,
                                    /* isOneTime= */ false,
                                    ContentSettingSource.SUPERVISED));
            Website website =
                    createWebsiteWithGeolocationPermission(
                            ContentSetting.ALLOW, /* isOneTime= */ false);
            SettingsActivity settingsActivity =
                    SiteSettingsTestUtils.startSingleWebsitePreferences(website);
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        SingleWebsiteSettings websitePreferences =
                                (SingleWebsiteSettings) settingsActivity.getMainFragment();
                        ChromeSwitchPreference preference =
                                websitePreferences.findPreference(
                                        SingleWebsiteSettings.getPreferenceKey(
                                                ContentSettingsType.GEOLOCATION));
                        assertNotNull("Preference not found.", preference);
                        assertNull(
                                "There should be no ContentSettingException for geolocation.",
                                website.getContentSettingException(
                                        ContentSettingsType.GEOLOCATION));
                        ManagedPreferenceDelegate delegate =
                                preference.getManagedPreferenceDelegate();
                        assertNotNull("ManagedPreferenceDelegate not found.", delegate);
                        assertFalse(
                                "Should not be controlled by policy.",
                                delegate.isPreferenceControlledByPolicy(preference));
                        assertTrue(
                                "Should be controlled by custodian.",
                                delegate.isPreferenceControlledByCustodian(preference));
                        assertFalse("Preference should be disabled.", preference.isEnabled());
                    });
            settingsActivity.finish();
        } finally {
            WebsitePreferenceBridgeJni.setInstanceForTesting(originalJni);
        }
    }

    @Test
    @SmallTest
    @DisableFeatures(PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION)
    public void testPermissionWithoutException_NotManaged() {
        Website website =
                createWebsiteWithGeolocationPermission(
                        ContentSetting.ALLOW, /* isOneTime= */ false);
        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startSingleWebsitePreferences(website);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SingleWebsiteSettings websitePreferences =
                            (SingleWebsiteSettings) settingsActivity.getMainFragment();
                    ChromeSwitchPreference preference =
                            websitePreferences.findPreference(
                                    SingleWebsiteSettings.getPreferenceKey(
                                            ContentSettingsType.GEOLOCATION));
                    assertNotNull("Preference not found.", preference);
                    assertNull(
                            "There should be no ContentSettingException for geolocation.",
                            website.getContentSettingException(ContentSettingsType.GEOLOCATION));
                    ManagedPreferenceDelegate delegate = preference.getManagedPreferenceDelegate();
                    assertNotNull("ManagedPreferenceDelegate not found.", delegate);
                    assertFalse(
                            "Should not be controlled by policy.",
                            delegate.isPreferenceControlledByPolicy(preference));
                    assertFalse(
                            "Should not be controlled by custodian.",
                            delegate.isPreferenceControlledByCustodian(preference));
                    assertTrue("Preference should be enabled.", preference.isEnabled());
                });
        settingsActivity.finish();
    }

    /**
     * Helper function for creating a {@link ParameterSet} for {@link SingleWebsiteSettingsParams}.
     */
    private static ParameterSet createParameterSet(
            String namePrefix,
            @ContentSettingsType.EnumType int contentSettingsType,
            @ContentSetting int contentSettingValue) {
        String prefKey = SingleWebsiteSettings.getPreferenceKey(contentSettingsType);
        assertNotNull(
                "Preference key is missing for ContentSettingsType <" + contentSettingsType + ">.",
                prefKey);

        return new ParameterSet()
                .name(namePrefix + prefKey)
                .value(contentSettingsType, contentSettingValue);
    }

    /** Test case class that check whether a toggle exists for a given content setting. */
    private class SingleExceptionTestCase {
        @ContentSetting final int mContentSettingValue;
        @ContentSettingsType.EnumType final int mContentSettingsType;

        private SettingsActivity mSettingsActivity;

        SingleExceptionTestCase(
                @ContentSettingsType.EnumType int contentSettingsType,
                @ContentSetting int contentSettingValue) {
            mContentSettingsType = contentSettingsType;
            mContentSettingValue = contentSettingValue;
        }

        public void run() {
            Website website;
            if (mContentSettingsType == ContentSettingsType.GEOLOCATION_WITH_OPTIONS) {
                website =
                        createWebsiteWithGeolocationPermission(
                                new GeolocationSetting(mContentSettingValue, mContentSettingValue),
                                /* isOneTime= */ false);
            } else {
                website =
                        createWebsiteWithContentSettingException(
                                mContentSettingsType, mContentSettingValue);
            }
            mSettingsActivity = SiteSettingsTestUtils.startSingleWebsitePreferences(website);

            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        SingleWebsiteSettings websitePreferences =
                                (SingleWebsiteSettings) mSettingsActivity.getMainFragment();
                        doTest(websitePreferences);
                    });

            InstrumentationRegistry.getInstrumentation().waitForIdleSync();

            mSettingsActivity.finish();
        }

        protected void doTest(SingleWebsiteSettings websitePreferences) {
            String prefKey = SingleWebsiteSettings.getPreferenceKey(mContentSettingsType);
            ChromeSwitchPreference switchPref = websitePreferences.findPreference(prefKey);
            assertNotNull("Preference cannot be found on screen.", switchPref);
            assertEquals(
                    "Switch check state is different than test setting.",
                    mContentSettingValue
                            == SingleWebsiteSettings.getEnabledValue(mContentSettingsType),
                    switchPref.isChecked());
        }
    }

    private static Website createWebsiteWithContentSettingException(
            @ContentSettingsType.EnumType int type,
            @ContentSetting int value,
            @ProviderType.EnumType int source,
            boolean isEmbargoed) {
        WebsiteAddress address = WebsiteAddress.create(EXAMPLE_ADDRESS);
        Website website = new Website(address, address);
        website.setContentSettingException(
                type,
                new ContentSettingException(
                        type, website.getAddress().getOrigin(), value, source, isEmbargoed));

        return website;
    }

    private static Website createWebsiteWithContentSettingException(
            @ContentSettingsType.EnumType int type,
            @ContentSetting int value,
            boolean isEmbargoed) {
        return createWebsiteWithContentSettingException(
                type, value, ProviderType.PREF_PROVIDER, isEmbargoed);
    }

    private static Website createWebsiteWithContentSettingException(
            @ContentSettingsType.EnumType int type,
            @ContentSetting int value,
            @ProviderType.EnumType int source) {
        return createWebsiteWithContentSettingException(type, value, source, false);
    }

    private static Website createWebsiteWithContentSettingException(
            @ContentSettingsType.EnumType int type, @ContentSetting int value) {
        return createWebsiteWithContentSettingException(
                type, value, ProviderType.PREF_PROVIDER, false);
    }

    private Website createWebsiteWithGeolocationPermission(
            GeolocationSetting setting, boolean isOneTime) {
        WebsiteAddress address = WebsiteAddress.create(EXAMPLE_ADDRESS);
        Website website = new Website(address, address);
        PermissionInfo info =
                new PermissionInfo(
                        ContentSettingsType.GEOLOCATION_WITH_OPTIONS,
                        website.getAddress().getOrigin(),
                        website.getAddress().getOrigin(),
                        /* isEmbargoed= */ false);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (isOneTime) {
                        WebsitePreferenceBridgeJni.get()
                                .setGeolocationEphemeralGrantForTesting(
                                        mCtaTestRule.getProfile(/* incognito= */ false),
                                        new GURL(website.getAddress().getOrigin()),
                                        setting);
                    } else {
                        info.setGeolocationSetting(
                                mCtaTestRule.getProfile(/* incognito= */ false), setting);
                    }
                });
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        website.setPermissionInfo(info);
        return website;
    }

    private Website createWebsiteWithGeolocationPermission(
            @ContentSetting int setting, boolean isOneTime) {
        WebsiteAddress address = WebsiteAddress.create(EXAMPLE_ADDRESS);
        Website website = new Website(address, address);
        PermissionInfo info =
                new PermissionInfo(
                        ContentSettingsType.GEOLOCATION,
                        website.getAddress().getOrigin(),
                        website.getAddress().getOrigin(),
                        /* isEmbargoed= */ false);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (isOneTime) {
                        WebsitePreferenceBridgeJni.get()
                                .setEphemeralGrantForTesting(
                                        mCtaTestRule.getProfile(/* incognito= */ false),
                                        ContentSettingsType.GEOLOCATION,
                                        new GURL(website.getAddress().getOrigin()),
                                        new GURL(website.getAddress().getOrigin()));
                    } else {
                        info.setContentSetting(
                                mCtaTestRule.getProfile(/* incognito= */ false), setting);
                    }
                });
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        website.setPermissionInfo(info);
        return website;
    }

    private Website createWebsiteWithNotificationPermission(@ContentSetting int setting) {
        WebsiteAddress address = WebsiteAddress.create(EXAMPLE_ADDRESS);
        Website website = new Website(address, address);
        PermissionInfo info =
                new PermissionInfo(
                        ContentSettingsType.NOTIFICATIONS,
                        website.getAddress().getOrigin(),
                        website.getAddress().getOrigin(),
                        /* isEmbargoed= */ false);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    info.setContentSetting(
                            mCtaTestRule.getProfile(/* incognito= */ false), setting);
                });
        website.setPermissionInfo(info);
        return website;
    }

    private Website createWebsiteWithStorageAccessPermission(
            String origin,
            String embedder,
            @ContentSetting int setting,
            @ProviderType.EnumType int source) {
        Website website =
                new Website(WebsiteAddress.create(origin), WebsiteAddress.create(embedder));
        ContentSettingException info =
                new ContentSettingException(
                        ContentSettingsType.STORAGE_ACCESS,
                        origin,
                        embedder,
                        ContentSetting.ASK,
                        source,
                        /* expirationInDays= */ 0,
                        /* isEmbargoed= */ false);
        // Set setting explicitly to write it to prefs.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    info.setContentSetting(
                            mCtaTestRule.getProfile(/* incognito= */ false), setting);
                });
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        website.addEmbeddedPermission(info);
        return website;
    }

    private Website createWebsiteWithStorageAccessPermission(
            String origin, String embedder, @ContentSetting int setting) {
        return createWebsiteWithStorageAccessPermission(
                origin, embedder, setting, ProviderType.NONE);
    }

    @Test
    @LargeTest
    public void singleWebsiteSettingsClearAndResetTest() {
        mCtaTestRule.startOnBlankPage();
        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startAllSitesSettings(SiteSettingsCategory.Type.ALL_SITES);
        try {
            openAndResetSingleWebsiteSettings(settingsActivity);
            new LeakCheckHook().onAfterTestClass(SingleWebsiteSettingsTest.class);
        } finally {
            ApplicationTestUtils.finishActivity(settingsActivity);
        }
    }

    private static void openAndResetSingleWebsiteSettings(SettingsActivity settingsActivity) {
        Website site = new Website(WebsiteAddress.create(EXAMPLE_ADDRESS), null);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Preference sitePref = new Preference(settingsActivity);
                    sitePref.setFragment(SingleWebsiteSettings.class.getName());
                    sitePref.getExtras().putSerializable(SingleWebsiteSettings.EXTRA_SITE, site);
                    ((PreferenceFragmentCompat) settingsActivity.getMainFragment())
                            .onPreferenceTreeClick(sitePref);
                });
        CriteriaHelper.pollUiThread(
                () -> settingsActivity.getMainFragment() instanceof SingleWebsiteSettings);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SingleWebsiteSettings singleWebsite =
                            (SingleWebsiteSettings) settingsActivity.getMainFragment();
                    Preference resetPref =
                            singleWebsite.findPreference(SingleWebsiteSettings.PREF_RESET_SITE);
                    singleWebsite.onPreferenceClick(resetPref);
                });
        AppWatcher.INSTANCE.getObjectWatcher().clearWatchedObjects();
        View[] dialogRootView = new View[1];
        onView(withText(R.string.website_reset))
                .inRoot(isDialog())
                .check(
                        (view, noViewFoundException) -> {
                            if (noViewFoundException != null) {
                                throw noViewFoundException;
                            }
                            dialogRootView[0] = view.getRootView();
                        })
                .perform(click());
        CriteriaHelper.pollUiThread(
                () -> !(settingsActivity.getMainFragment() instanceof SingleWebsiteSettings));
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        assertNotNull("Confirmation dialog root view should be captured.", dialogRootView[0]);
        AppWatcher.INSTANCE
                .getObjectWatcher()
                .expectWeaklyReachable(
                        dialogRootView[0],
                        "SingleWebsiteSettings.mConfirmationDialog view hierarchy");
        dialogRootView[0] = null;
    }
}
