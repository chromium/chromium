// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.site_settings;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.os.Bundle;

import androidx.preference.Preference;
import androidx.preference.PreferenceScreen;
import androidx.test.filters.SmallTest;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.settings.SettingsTestRule;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.util.browser.LocationSettingsTestUtil;
import org.chromium.components.browser_ui.site_settings.GeolocationSetting;
import org.chromium.components.browser_ui.site_settings.LocationPermissionOptionsPreference;
import org.chromium.components.browser_ui.site_settings.LocationPermissionSubpageSettings;
import org.chromium.components.browser_ui.site_settings.PermissionInfo;
import org.chromium.components.browser_ui.site_settings.SingleWebsiteSettings;
import org.chromium.components.browser_ui.site_settings.Website;
import org.chromium.components.browser_ui.site_settings.WebsiteAddress;
import org.chromium.components.content_settings.ContentSetting;
import org.chromium.components.content_settings.ContentSettingsType;
import org.chromium.components.permissions.PermissionsAndroidFeatureList;

/** Tests for {@link LocationPermissionSubpageSettings}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@EnableFeatures({PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION})
public class LocationPermissionSubpageSettingsTest {
    private static final String EXAMPLE_ADDRESS = "https://example.com";

    @Rule
    public AutoResetCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    @Rule
    public SettingsTestRule<LocationPermissionSubpageSettings> mSettingsTestRule =
            new SettingsTestRule<>(LocationPermissionSubpageSettings.class);

    @Test
    @SmallTest
    public void selectionChangesShouldUpdatePermission() {
        // Fake enable android fine location permission.
        LocationSettingsTestUtil.setSystemAndAndroidLocationSettings(
                /* systemEnabled= */ true,
                /* androidEnabled= */ true,
                /* androidFineEnabled= */ true);

        GeolocationSetting allowApproximateSetting =
                new GeolocationSetting(ContentSetting.ALLOW, ContentSetting.BLOCK);
        Website website = createWebsiteWithGeolocationPermission(allowApproximateSetting);
        assertEquals(allowApproximateSetting, getGeolocationSetting(website));

        Bundle fragmentArgs = new Bundle();
        fragmentArgs.putSerializable(SingleWebsiteSettings.EXTRA_SITE, website);
        mSettingsTestRule.startSettingsActivity(fragmentArgs);

        GeolocationSetting allowPreciseSetting =
                new GeolocationSetting(ContentSetting.ALLOW, ContentSetting.ALLOW);

        // Initially the Approximate button should be selected.
        LocationPermissionOptionsPreference preference =
                mSettingsTestRule
                        .getFragment()
                        .findPreference(LocationPermissionSubpageSettings.RADIO_BUTTON_GROUP_KEY);
        assertTrue(preference.getApproximateButtonForTesting().isChecked());
        checkNoWarning();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    preference.getPreciseButtonForTesting().performClick();
                });
        assertTrue(preference.getPreciseButtonForTesting().isChecked());
        assertEquals(allowPreciseSetting, getGeolocationSetting(website));
        checkNoWarning();
    }

    @Test
    @SmallTest
    public void showAndToggleWarningIfChromeHasOnlyCoarseLocationAccess() {
        // Disable android fine location permission.
        LocationSettingsTestUtil.setSystemAndAndroidLocationSettings(
                /* systemEnabled= */ true,
                /* androidEnabled= */ true,
                /* androidFineEnabled= */ false);

        GeolocationSetting allowApproximateSetting =
                new GeolocationSetting(ContentSetting.ALLOW, ContentSetting.BLOCK);
        Website website = createWebsiteWithGeolocationPermission(allowApproximateSetting);
        assertEquals(allowApproximateSetting, getGeolocationSetting(website));

        Bundle fragmentArgs = new Bundle();
        fragmentArgs.putSerializable(SingleWebsiteSettings.EXTRA_SITE, website);
        mSettingsTestRule.startSettingsActivity(fragmentArgs);
        checkNoWarning();

        LocationPermissionOptionsPreference preference =
                mSettingsTestRule
                        .getFragment()
                        .findPreference(LocationPermissionSubpageSettings.RADIO_BUTTON_GROUP_KEY);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    preference.getPreciseButtonForTesting().performClick();
                });
        assertTrue(preference.getPreciseButtonForTesting().isChecked());
        GeolocationSetting allowPreciseSetting =
                new GeolocationSetting(ContentSetting.ALLOW, ContentSetting.ALLOW);
        assertEquals(allowPreciseSetting, getGeolocationSetting(website));
        checkHasWarning();
    }

    @Test
    @SmallTest
    public void showGlobalWarningWhenSystemLocationIsDisabled() {
        LocationSettingsTestUtil.setSystemAndAndroidLocationSettings(
                /* systemEnabled= */ false,
                /* androidEnabled= */ true,
                /* androidFineEnabled= */ true);

        GeolocationSetting allowPreciseSetting =
                new GeolocationSetting(ContentSetting.ALLOW, ContentSetting.ALLOW);
        Website website = createWebsiteWithGeolocationPermission(allowPreciseSetting);

        Bundle fragmentArgs = new Bundle();
        fragmentArgs.putSerializable(SingleWebsiteSettings.EXTRA_SITE, website);
        mSettingsTestRule.startSettingsActivity(fragmentArgs);

        Preference warning =
                mSettingsTestRule
                        .getFragment()
                        .findPreference(
                                LocationPermissionSubpageSettings.PREF_OS_PERMISSIONS_WARNING);
        assertNull(warning);

        Preference warningExtra =
                mSettingsTestRule
                        .getFragment()
                        .findPreference(
                                LocationPermissionSubpageSettings
                                        .PREF_OS_PERMISSIONS_WARNING_EXTRA);
        assertNotNull(warningExtra);
        assertTrue(warningExtra.isVisible());
        assertNotNull(warningExtra.getTitle());
        assertNotNull(warningExtra.getIntent());
    }

    @Test
    @SmallTest
    public void clearStalePerAppWarningWhenSwitchingToApproximateWithSystemLocationDisabled() {
        LocationSettingsTestUtil.setSystemAndAndroidLocationSettings(
                /* systemEnabled= */ false,
                /* androidEnabled= */ true,
                /* androidFineEnabled= */ false);

        GeolocationSetting allowPreciseSetting =
                new GeolocationSetting(ContentSetting.ALLOW, ContentSetting.ALLOW);
        Website website = createWebsiteWithGeolocationPermission(allowPreciseSetting);

        Bundle fragmentArgs = new Bundle();
        fragmentArgs.putSerializable(SingleWebsiteSettings.EXTRA_SITE, website);
        mSettingsTestRule.startSettingsActivity(fragmentArgs);

        LocationPermissionOptionsPreference preference =
                mSettingsTestRule
                        .getFragment()
                        .findPreference(LocationPermissionSubpageSettings.RADIO_BUTTON_GROUP_KEY);
        assertTrue(preference.getPreciseButtonForTesting().isChecked());

        Preference initialWarning =
                mSettingsTestRule
                        .getFragment()
                        .findPreference(
                                LocationPermissionSubpageSettings.PREF_OS_PERMISSIONS_WARNING);
        assertNotNull(initialWarning);
        assertNotNull(initialWarning.getTitle());
        Preference initialWarningExtra =
                mSettingsTestRule
                        .getFragment()
                        .findPreference(
                                LocationPermissionSubpageSettings
                                        .PREF_OS_PERMISSIONS_WARNING_EXTRA);
        assertNotNull(initialWarningExtra);
        assertNotNull(initialWarningExtra.getTitle());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    preference.getApproximateButtonForTesting().performClick();
                });
        assertTrue(preference.getApproximateButtonForTesting().isChecked());

        Preference updatedWarning =
                mSettingsTestRule
                        .getFragment()
                        .findPreference(
                                LocationPermissionSubpageSettings.PREF_OS_PERMISSIONS_WARNING);
        assertNull(updatedWarning);

        Preference updatedWarningExtra =
                mSettingsTestRule
                        .getFragment()
                        .findPreference(
                                LocationPermissionSubpageSettings
                                        .PREF_OS_PERMISSIONS_WARNING_EXTRA);
        assertNotNull(updatedWarningExtra);
        assertTrue(updatedWarningExtra.isVisible());
        assertNotNull(updatedWarningExtra.getTitle());
        assertNotNull(updatedWarningExtra.getIntent());
    }

    private void checkNoWarning() {
        Preference warning =
                mSettingsTestRule
                        .getFragment()
                        .findPreference(
                                LocationPermissionSubpageSettings.PREF_OS_PERMISSIONS_WARNING);
        assertNull(warning);
        Preference warningExtra =
                mSettingsTestRule
                        .getFragment()
                        .findPreference(
                                LocationPermissionSubpageSettings
                                        .PREF_OS_PERMISSIONS_WARNING_EXTRA);
        assertNull(warningExtra);
    }

    private void checkHasWarning() {
        PreferenceScreen preferenceScreen = mSettingsTestRule.getFragment().getPreferenceScreen();
        Preference warning =
                preferenceScreen.getPreference(preferenceScreen.getPreferenceCount() - 1);
        assertEquals(
                LocationPermissionSubpageSettings.PREF_OS_PERMISSIONS_WARNING, warning.getKey());
        assertNotNull(warning);
        assertTrue(warning.isVisible());
    }

    private static Website createWebsiteWithGeolocationPermission(GeolocationSetting setting) {
        WebsiteAddress address = WebsiteAddress.create(EXAMPLE_ADDRESS);
        Website website = new Website(address, address);
        PermissionInfo info =
                new PermissionInfo(
                        ContentSettingsType.GEOLOCATION_WITH_OPTIONS,
                        website.getAddress().getOrigin(),
                        website.getAddress().getOrigin(),
                        /* isEmbargoed= */ false);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        info.setGeolocationSetting(
                                ProfileManager.getLastUsedRegularProfile(), setting));
        website.setPermissionInfo(info);
        return website;
    }

    private static GeolocationSetting getGeolocationSetting(Website website) {
        return ThreadUtils.runOnUiThreadBlocking(
                () ->
                        website.getPermissionInfo(ContentSettingsType.GEOLOCATION_WITH_OPTIONS)
                                .getGeolocationSetting(ProfileManager.getLastUsedRegularProfile()));
    }
}
