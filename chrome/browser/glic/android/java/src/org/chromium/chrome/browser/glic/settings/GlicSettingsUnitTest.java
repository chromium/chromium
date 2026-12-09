// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.glic.settings;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.Manifest;
import android.content.Context;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.os.Bundle;
import android.widget.TextView;

import androidx.fragment.app.FragmentManager;
import androidx.lifecycle.Lifecycle.State;
import androidx.preference.Preference;
import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.glic.GlicEnablingJni;
import org.chromium.chrome.browser.glic.GlicKeyedService;
import org.chromium.chrome.browser.glic.GlicKeyedServiceFactory;
import org.chromium.chrome.browser.glic.GlicPrefNames;
import org.chromium.chrome.browser.glic.GlicUtils;
import org.chromium.chrome.browser.glic.R;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.prefs.LocalStatePrefs;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarButtonVariant;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarPrefs;
import org.chromium.chrome.browser.toolbar.adaptive.settings.AdaptiveToolbarSettingsFragment;
import org.chromium.chrome.browser.ui.actions.ActionId;
import org.chromium.chrome.browser.ui.bottombar.BottomBarActionEligibility;
import org.chromium.chrome.browser.ui.bottombar.BottomBarConfigUtils;
import org.chromium.components.browser_ui.settings.ChromeExpandableSwitchPreference;
import org.chromium.components.browser_ui.settings.ChromeSwitchPreference;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.settings.search.SettingsIndexData;
import org.chromium.components.browser_ui.util.CustomTabLauncher;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefChangeRegistrarJni;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.user_prefs.UserPrefsJni;
import org.chromium.ui.base.TestActivity;

/** Unit tests for {@link GlicSettings}. */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures({
    ChromeFeatureList.ANDROID_BOTTOM_BAR,
    ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL
})
@EnableFeatures({
    ChromeFeatureList.ACTOR_LOGIN_PERMISSIONS_UI,
    ChromeFeatureList.GLIC_VOICE,
    ChromeFeatureList.GLIC_CAMERA_SETTING
})
public class GlicSettingsUnitTest {
    private static final String BOTTOM_BAR_WITH_GLIC_TOGGLE =
            ChromeFeatureList.ANDROID_BOTTOM_BAR
                    + ":bypass_glic_geofencing/true/show_glic_setting_toggle/true";

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    private TestActivity mActivity;
    private UserActionTester mUserActionTester;

    @Mock private Profile mProfileMock;
    @Mock private UserPrefs.Natives mUserPrefsJniMock;
    @Mock private PrefService mPrefServiceMock;
    @Mock private CustomTabLauncher mCustomTabLauncher;
    @Mock private PrefChangeRegistrar.Natives mPrefChangeRegistrarJniMock;
    @Mock private GlicKeyedService mGlicKeyedServiceMock;
    @Mock private GlicEnabling.Natives mGlicEnablingJniMock;
    @Mock private SettingsIndexData mSearchIndexDataMock;
    @Mock private SettingsNavigation mSettingsNavigation;

    private boolean mBottomBarGlicButtonEnabled = true;

    @Before
    public void setUp() {
        mUserActionTester = new UserActionTester();
        UserPrefsJni.setInstanceForTesting(mUserPrefsJniMock);
        PrefChangeRegistrarJni.setInstanceForTesting(mPrefChangeRegistrarJniMock);
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedServiceMock);
        SettingsNavigationFactory.setInstanceForTesting(mSettingsNavigation);
        GlicEnablingJni.setInstanceForTesting(mGlicEnablingJniMock);

        when(mProfileMock.getOriginalProfile()).thenReturn(mProfileMock);
        when(mUserPrefsJniMock.get(mProfileMock)).thenReturn(mPrefServiceMock);
        // Back the bottom bar GLIC button pref with a field so writes are seen by later reads,
        // starting from its registered default.
        doAnswer(inv -> mBottomBarGlicButtonEnabled)
                .when(mPrefServiceMock)
                .getBoolean(Pref.BOTTOM_BAR_GLIC_BUTTON_ENABLED);
        doAnswer(inv -> mBottomBarGlicButtonEnabled = inv.getArgument(1))
                .when(mPrefServiceMock)
                .setBoolean(eq(Pref.BOTTOM_BAR_GLIC_BUTTON_ENABLED), anyBoolean());
        when(mGlicEnablingJniMock.shouldShowWebActuationToggle(any())).thenReturn(true);
        when(mGlicEnablingJniMock.shouldShowSettingsPage(any())).thenReturn(true);
        doNothing().when(mCustomTabLauncher).openUrlInCct(any(Context.class), anyString());
        BottomBarActionEligibility.setCachedCandidateExtraActionForTesting(ActionId.GLIC);

        mActivityScenarioRule.getScenario().onActivity(activity -> mActivity = activity);
        setHardKeyboardConnected(true);
    }

    @After
    public void tearDown() {
        if (mUserActionTester != null) {
            mUserActionTester.tearDown();
        }
    }

    private void setHardKeyboardConnected(boolean connected) {
        int keyboard = connected ? Configuration.KEYBOARD_QWERTY : Configuration.KEYBOARD_NOKEYS;
        mActivity.getResources().getConfiguration().keyboard = keyboard;
        ContextUtils.getApplicationContext().getResources().getConfiguration().keyboard = keyboard;
    }

    private GlicSettings launchFragment() {
        return launchFragment(null);
    }

    private GlicSettings launchFragment(Bundle args) {
        FragmentManager fragmentManager = mActivity.getSupportFragmentManager();
        GlicSettings glicSettings =
                (GlicSettings)
                        fragmentManager
                                .getFragmentFactory()
                                .instantiate(
                                        GlicSettings.class.getClassLoader(),
                                        GlicSettings.class.getName());
        glicSettings.setProfile(mProfileMock);
        glicSettings.setCustomTabLauncher(mCustomTabLauncher);
        if (args != null) {
            glicSettings.setArguments(args);
        }
        fragmentManager.beginTransaction().replace(android.R.id.content, glicSettings).commit();
        mActivityScenarioRule.getScenario().moveToState(State.STARTED);

        assertEquals(
                mActivity.getString(R.string.glic_setting_label),
                glicSettings.getPageTitle().get());

        return glicSettings;
    }

    private GlicSettings launchFragmentWithGlicEnabled() {
        when(mGlicEnablingJniMock.isEnabledForProfile(any())).thenReturn(true);
        when(mGlicEnablingJniMock.isDisabledByPolicy(any())).thenReturn(false);
        return launchFragment();
    }

    private void setToolbarShortcut(@AdaptiveToolbarButtonVariant int variant) {
        AdaptiveToolbarPrefs.saveToolbarButtonManualOverride(variant);
    }

    private void assertGeminiShortcut(GlicSettings fragment, int summaryRes) {
        Preference preference = fragment.findPreference(GlicSettings.PREFERENCE_BUTTON);
        assertTrue(preference.isVisible());
        assertEquals(
                mActivity.getString(R.string.settings_show_gemini_shortcut_title),
                preference.getTitle());
        assertEquals(mActivity.getString(summaryRes), preference.getSummary());
    }

    private void assertOpensAppearanceSettings(GlicSettings fragment) {
        Preference preference = fragment.findPreference(GlicSettings.PREFERENCE_BUTTON);
        assertNull(preference.getFragment());
        preference.performClick();
        verify(mSettingsNavigation)
                .startSettings(
                        any(Context.class),
                        eq(SettingsNavigation.SettingsFragment.APPEARANCE),
                        eq(true));
    }

    private void assertOpensAddressBarShortcutSettings(GlicSettings fragment) {
        Preference preference = fragment.findPreference(GlicSettings.PREFERENCE_BUTTON);
        assertEquals(AdaptiveToolbarSettingsFragment.class.getName(), preference.getFragment());
        assertNull(preference.getOnPreferenceClickListener());
    }

    @Test
    public void testLaunchGlicSettings() {
        // Verifies that the fragment can be launched without crashing.
        launchFragment();
    }

    @Test
    public void testLocationHighlightParam() {
        Bundle args = new Bundle();
        args.putString(
                GlicNavigationUtils.EXTRA_HIGHLIGHT_FIELD,
                GlicNavigationUtils.FIELD_LOCATION_PERMISSION);

        // Verifies launching with highlight parameters does not crash
        GlicSettings fragment = launchFragment(args);

        // Flush shadow main looper to run the posted scroll/highlight runnables
        org.robolectric.shadows.ShadowLooper.idleMainLooper();

        ChromeSwitchPreference locationPref =
                fragment.findPreference(GlicSettings.PERMISSION_LOCATION);
        assertTrue("Location preference should be visible", locationPref.isVisible());
    }

    @Test
    public void testCameraHighlightParam() {
        Bundle args = new Bundle();
        args.putString(
                GlicNavigationUtils.EXTRA_HIGHLIGHT_FIELD,
                GlicNavigationUtils.FIELD_CAMERA_PERMISSION);

        // Verifies launching with highlight parameters does not crash
        GlicSettings fragment = launchFragment(args);

        // Flush shadow main looper to run the posted scroll/highlight runnables
        org.robolectric.shadows.ShadowLooper.idleMainLooper();

        ChromeSwitchPreference cameraPref = fragment.findPreference(GlicSettings.PERMISSION_CAMERA);
        assertTrue("Camera preference should be visible", cameraPref.isVisible());
    }

    @Test
    public void testMicrophoneHighlightParam() {
        Bundle args = new Bundle();
        args.putString(
                GlicNavigationUtils.EXTRA_HIGHLIGHT_FIELD,
                GlicNavigationUtils.FIELD_MICROPHONE_PERMISSION);

        // Verifies launching with highlight parameters does not crash
        GlicSettings fragment = launchFragment(args);

        // Flush shadow main looper to run the posted scroll/highlight runnables
        org.robolectric.shadows.ShadowLooper.idleMainLooper();

        ChromeSwitchPreference microphonePref =
                fragment.findPreference(GlicSettings.PERMISSION_MICROPHONE);
        assertTrue("Microphone preference should be visible", microphonePref.isVisible());
    }

    @Test
    public void testClickPermissionsActivity() {
        GlicSettings fragment = launchFragment();
        Preference preference = fragment.findPreference("glic_permissions_activity");
        preference.getOnPreferenceClickListener().onPreferenceClick(preference);
        verify(mCustomTabLauncher)
                .openUrlInCct(
                        any(),
                        eq("https://myactivity.google.com/product/gemini?utm_source=gemini"));
    }

    @Test
    public void testClickExtensions() {
        GlicSettings fragment = launchFragment();
        Preference preference = fragment.findPreference("glic_extensions");
        preference.getOnPreferenceClickListener().onPreferenceClick(preference);
        verify(mCustomTabLauncher).openUrlInCct(any(), eq("https://gemini.google.com/apps"));
    }

    @Test
    public void testGlicButtonPreferenceExists() {
        GlicSettings fragment = launchFragment();
        Preference preference = fragment.findPreference("glic_button");
        assertTrue("Preference glic_button should exist", preference != null);
    }

    @Test
    public void testGlicButtonPreference_Glic() {
        ChromeSharedPreferences.getInstance()
                .writeInt(
                        ChromePreferenceKeys.ADAPTIVE_TOOLBAR_CUSTOMIZATION_SETTINGS,
                        AdaptiveToolbarButtonVariant.GLIC);
        GlicSettings fragment = launchFragment();
        Preference preference = fragment.findPreference("glic_button");
        assertEquals(
                mActivity.getString(R.string.glic_button_entrypoint_pinned_label),
                preference.getTitle());
        assertEquals(
                mActivity.getString(R.string.glic_button_entrypoint_label),
                preference.getSummary());
    }

    @Test
    public void testGlicButtonPreference_NotGlic() {
        ChromeSharedPreferences.getInstance()
                .writeInt(
                        ChromePreferenceKeys.ADAPTIVE_TOOLBAR_CUSTOMIZATION_SETTINGS,
                        AdaptiveToolbarButtonVariant.AUTO);
        GlicSettings fragment = launchFragment();
        Preference preference = fragment.findPreference("glic_button");
        assertEquals(mActivity.getString(R.string.glic_pin), preference.getTitle());
        assertEquals(
                mActivity.getString(R.string.settings_glic_button_toggle_sublabel),
                preference.getSummary());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testGlicButtonPreference_SidePanel_Pinned() {
        DeviceInfo.setIsDesktopForTesting(true);
        when(mPrefServiceMock.getBoolean(GlicPrefNames.GLIC_PINNED_TO_TABSTRIP)).thenReturn(true);
        GlicSettings fragment = launchFragment();

        Preference preference = fragment.findPreference("glic_button");
        assertFalse(
                "Preference glic_button should be invisible with side panel FF enabled",
                preference.isVisible());

        ChromeSwitchPreference togglePreference = fragment.findPreference("glic_button_toggle");
        assertTrue(
                "Preference glic_button_toggle should be visible with side panel FF enabled",
                togglePreference.isVisible());
        assertTrue("Toggle should be checked when Glic is pinned", togglePreference.isChecked());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testGlicButtonPreference_SidePanel_Toggle() {
        DeviceInfo.setIsDesktopForTesting(true);
        when(mPrefServiceMock.getBoolean(GlicPrefNames.GLIC_PINNED_TO_TABSTRIP)).thenReturn(false);
        GlicSettings fragment = launchFragment();

        ChromeSwitchPreference togglePreference = fragment.findPreference("glic_button_toggle");
        assertFalse(
                "Toggle should not be checked when Glic is not pinned",
                togglePreference.isChecked());

        // Test toggling on
        togglePreference.getOnPreferenceChangeListener().onPreferenceChange(togglePreference, true);
        verify(mPrefServiceMock).setBoolean(GlicPrefNames.GLIC_PINNED_TO_TABSTRIP, true);
        assertEquals(1, mUserActionTester.getActionCount("Glic.Settings.TabstripButton.Enabled"));

        // Test toggling off
        togglePreference
                .getOnPreferenceChangeListener()
                .onPreferenceChange(togglePreference, false);
        verify(mPrefServiceMock).setBoolean(GlicPrefNames.GLIC_PINNED_TO_TABSTRIP, false);
        assertEquals(1, mUserActionTester.getActionCount("Glic.Settings.TabstripButton.Disabled"));
    }

    @Test
    public void testLocationPermissionInitialState_Enabled() {
        doTestInitialState(GlicPrefNames.GLIC_GEOLOCATION_ENABLED, "permissions_location", true);
    }

    @Test
    public void testLocationPermissionInitialState_Disabled() {
        doTestInitialState(GlicPrefNames.GLIC_GEOLOCATION_ENABLED, "permissions_location", false);
    }

    @Test
    public void testLocationPermissionToggle() {
        doTestToggle(GlicPrefNames.GLIC_GEOLOCATION_ENABLED, "permissions_location");
    }

    @Test
    public void testMicrophonePermissionInitialState_Enabled() {
        doTestInitialState(
                GlicPrefNames.GLIC_MICROPHONE_ENABLED, GlicSettings.PERMISSION_MICROPHONE, true);
    }

    @Test
    public void testMicrophonePermissionInitialState_Disabled() {
        doTestInitialState(
                GlicPrefNames.GLIC_MICROPHONE_ENABLED, GlicSettings.PERMISSION_MICROPHONE, false);
    }

    @Test
    public void testMicrophonePermissionToggle() {
        doTestToggle(GlicPrefNames.GLIC_MICROPHONE_ENABLED, GlicSettings.PERMISSION_MICROPHONE);
        assertEquals(1, mUserActionTester.getActionCount("Glic.Settings.Microphone.Enabled"));
        assertEquals(1, mUserActionTester.getActionCount("Glic.Settings.Microphone.Disabled"));
    }

    @Test
    public void testCameraPermissionInitialState_Enabled() {
        doTestInitialState(GlicPrefNames.GLIC_CAMERA_ENABLED, GlicSettings.PERMISSION_CAMERA, true);
    }

    @Test
    public void testCameraPermissionInitialState_Disabled() {
        doTestInitialState(
                GlicPrefNames.GLIC_CAMERA_ENABLED, GlicSettings.PERMISSION_CAMERA, false);
    }

    @Test
    public void testCameraPermissionToggle() {
        doTestToggle(GlicPrefNames.GLIC_CAMERA_ENABLED, GlicSettings.PERMISSION_CAMERA);
    }

    @Test
    public void testCameraPermissionToggleOnClearsDialogDeclined() {
        GlicSettings fragment = launchFragment();
        ChromeSwitchPreference preference = fragment.findPreference(GlicSettings.PERMISSION_CAMERA);

        preference.getOnPreferenceChangeListener().onPreferenceChange(preference, false);
        verify(mPrefServiceMock, never())
                .clearPref(GlicPrefNames.GLIC_CAMERA_PERMISSION_DIALOG_DECLINED);

        preference.getOnPreferenceChangeListener().onPreferenceChange(preference, true);
        verify(mPrefServiceMock).clearPref(GlicPrefNames.GLIC_CAMERA_PERMISSION_DIALOG_DECLINED);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.GLIC_CAMERA_SETTING)
    public void testCameraPermissionHidden_CameraSettingDisabled() {
        GlicSettings fragment = launchFragment();
        Preference cameraPref = fragment.findPreference(GlicSettings.PERMISSION_CAMERA);
        assertFalse("Preference permissions_camera should be hidden", cameraPref.isVisible());
    }

    @Test
    public void testMicrophonePermissionVisible_VoiceEnabled() {
        GlicSettings fragment = launchFragment();
        Preference microphonePref = fragment.findPreference(GlicSettings.PERMISSION_MICROPHONE);
        assertTrue(
                "Preference permissions_microphone should be visible", microphonePref.isVisible());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.GLIC_VOICE)
    public void testMicrophonePermissionHidden_VoiceDisabled() {
        GlicSettings fragment = launchFragment();
        Preference microphonePref = fragment.findPreference(GlicSettings.PERMISSION_MICROPHONE);
        assertFalse(
                "Preference permissions_microphone should be hidden", microphonePref.isVisible());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.GLIC_VOICE)
    public void testMicrophonePermissionNotSetUp_VoiceDisabled() {
        // With the pref already enabled, the setup path would request RECORD_AUDIO on load. It
        // must be skipped entirely so the user is not prompted for a hidden toggle.
        when(mPrefServiceMock.getBoolean(GlicPrefNames.GLIC_MICROPHONE_ENABLED)).thenReturn(true);
        Shadows.shadowOf(RuntimeEnvironment.getApplication())
                .denyPermissions(Manifest.permission.RECORD_AUDIO);

        GlicSettings fragment = launchFragment();

        Preference microphonePref = fragment.findPreference(GlicSettings.PERMISSION_MICROPHONE);
        assertFalse(
                "Preference permissions_microphone should be hidden", microphonePref.isVisible());
        // No listener means setupSwitchPreference() never ran, so
        // ensureRecordAudioPermissionGranted() could not have been reached either.
        assertTrue(
                "Preference permissions_microphone should have no change listener",
                microphonePref.getOnPreferenceChangeListener() == null);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.GLIC_VOICE)
    public void testSearchIndex_MicrophoneToggleHidden_RemovesEntry() {
        GlicSettings.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                RuntimeEnvironment.getApplication(), mSearchIndexDataMock, mProfileMock);
        verify(mSearchIndexDataMock)
                .removeEntryForKey(
                        GlicSettings.class.getName(), GlicSettings.PERMISSION_MICROPHONE);
    }

    @Test
    public void testSearchIndex_MicrophoneToggleShown_KeepsEntry() {
        GlicSettings.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                RuntimeEnvironment.getApplication(), mSearchIndexDataMock, mProfileMock);
        verify(mSearchIndexDataMock, never())
                .removeEntryForKey(
                        GlicSettings.class.getName(), GlicSettings.PERMISSION_MICROPHONE);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.GLIC_CAMERA_SETTING)
    public void testSearchIndex_CameraToggleHidden_RemovesEntry() {
        GlicSettings.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                RuntimeEnvironment.getApplication(), mSearchIndexDataMock, mProfileMock);
        verify(mSearchIndexDataMock)
                .removeEntryForKey(GlicSettings.class.getName(), GlicSettings.PERMISSION_CAMERA);
    }

    @Test
    public void testSearchIndex_CameraToggleShown_KeepsEntry() {
        GlicSettings.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                RuntimeEnvironment.getApplication(), mSearchIndexDataMock, mProfileMock);
        verify(mSearchIndexDataMock, never())
                .removeEntryForKey(GlicSettings.class.getName(), GlicSettings.PERMISSION_CAMERA);
    }

    @Test
    public void testTabAccessPermissionInitialState_Enabled() {
        doTestInitialState(
                GlicPrefNames.GLIC_DEFAULT_TAB_CONTEXT_ENABLED,
                "glic_permissions_default_tab_access",
                true);
    }

    @Test
    public void testTabAccessPermissionInitialState_Disabled() {
        doTestInitialState(
                GlicPrefNames.GLIC_DEFAULT_TAB_CONTEXT_ENABLED,
                "glic_permissions_default_tab_access",
                false);
    }

    @Test
    public void testTabAccessPermissionToggle() {
        doTestToggle(
                GlicPrefNames.GLIC_DEFAULT_TAB_CONTEXT_ENABLED,
                "glic_permissions_default_tab_access");
    }

    @Test
    public void testAutoBrowsePermissionInitialState_Enabled() {
        when(mGlicKeyedServiceMock.getUserEnabledActuationOnWeb()).thenReturn(true);
        GlicSettings fragment = launchFragment();
        ChromeSwitchPreference preference = fragment.findPreference("glic_permissions_auto_browse");
        assertTrue(preference.isChecked());
    }

    @Test
    public void testAutoBrowsePermissionInitialState_Disabled() {
        when(mGlicKeyedServiceMock.getUserEnabledActuationOnWeb()).thenReturn(false);
        GlicSettings fragment = launchFragment();
        ChromeSwitchPreference preference = fragment.findPreference("glic_permissions_auto_browse");
        assertFalse(preference.isChecked());
    }

    @Test
    public void testAutoBrowsePermissionToggle() {
        when(mGlicKeyedServiceMock.getUserEnabledActuationOnWeb()).thenReturn(false);
        GlicSettings fragment = launchFragment();
        ChromeSwitchPreference preference = fragment.findPreference("glic_permissions_auto_browse");

        // Test toggling on
        preference.getOnPreferenceChangeListener().onPreferenceChange(preference, true);
        verify(mGlicKeyedServiceMock).setUserEnabledActuationOnWeb(true);

        // Test toggling off
        preference.getOnPreferenceChangeListener().onPreferenceChange(preference, false);
        verify(mGlicKeyedServiceMock).setUserEnabledActuationOnWeb(false);
    }

    private String getAutoBrowseConsider2Text() {
        GlicSettings fragment = launchFragment();
        ChromeExpandableSwitchPreference preference =
                fragment.findPreference("glic_permissions_auto_browse");
        preference.setExpanded(true);
        fragment.scrollToPreference(preference);
        ShadowLooper.idleMainLooper();
        TextView consider2 =
                fragment.getView()
                        .findViewById(
                                R.id.glic_auto_browse_consider_user_responsibility_description);
        return consider2.getText().toString();
    }

    @Test
    public void testAutoBrowseConsider2_Default() {
        when(mGlicEnablingJniMock.shouldUseWebActuationDisclosureCountryVariant())
                .thenReturn(false);
        assertTrue(getAutoBrowseConsider2Text().contains("You are responsible"));
    }

    @Test
    public void testAutoBrowseConsider2_CountryVariant() {
        when(mGlicEnablingJniMock.shouldUseWebActuationDisclosureCountryVariant()).thenReturn(true);
        assertTrue(getAutoBrowseConsider2Text().contains("It can make mistakes"));
    }

    @Test
    public void testSparkAutoBrowseToggle_HiddenByDefault() {
        // shouldShowExperimentalTriggeringToggle defaults to false in the mock, so the toggle
        // should not be shown.
        GlicSettings fragment = launchFragment();
        Preference preference = fragment.findPreference("glic_permissions_spark_auto_browse");
        assertFalse(
                "Spark toggle should be hidden when experimental triggering is not allowed",
                preference.isVisible());
    }

    @Test
    public void testSparkAutoBrowsePermissionInitialState_Enabled() {
        when(mGlicEnablingJniMock.shouldShowExperimentalTriggeringToggle(any())).thenReturn(true);
        when(mGlicKeyedServiceMock.getExperimentalTriggeringEnabled()).thenReturn(true);
        GlicSettings fragment = launchFragment();
        ChromeSwitchPreference preference =
                fragment.findPreference("glic_permissions_spark_auto_browse");
        assertTrue("Spark toggle should be visible when allowed", preference.isVisible());
        assertTrue(preference.isChecked());
    }

    @Test
    public void testSparkAutoBrowsePermissionInitialState_Disabled() {
        when(mGlicEnablingJniMock.shouldShowExperimentalTriggeringToggle(any())).thenReturn(true);
        when(mGlicKeyedServiceMock.getExperimentalTriggeringEnabled()).thenReturn(false);
        GlicSettings fragment = launchFragment();
        ChromeSwitchPreference preference =
                fragment.findPreference("glic_permissions_spark_auto_browse");
        assertFalse(preference.isChecked());
    }

    @Test
    public void testSparkAutoBrowsePermissionToggle() {
        when(mGlicEnablingJniMock.shouldShowExperimentalTriggeringToggle(any())).thenReturn(true);
        when(mGlicKeyedServiceMock.getExperimentalTriggeringEnabled()).thenReturn(false);
        GlicSettings fragment = launchFragment();
        ChromeSwitchPreference preference =
                fragment.findPreference("glic_permissions_spark_auto_browse");

        // Test toggling on.
        preference.getOnPreferenceChangeListener().onPreferenceChange(preference, true);
        verify(mGlicKeyedServiceMock).setExperimentalTriggeringEnabled(true);

        // Test toggling off.
        preference.getOnPreferenceChangeListener().onPreferenceChange(preference, false);
        verify(mGlicKeyedServiceMock).setExperimentalTriggeringEnabled(false);
    }

    @Test
    public void testSparkAutoBrowseObserver_UpdatesCheckedState() {
        when(mGlicEnablingJniMock.shouldShowExperimentalTriggeringToggle(any())).thenReturn(true);
        when(mGlicKeyedServiceMock.getExperimentalTriggeringEnabled()).thenReturn(false);
        GlicSettings fragment = launchFragment();
        ChromeSwitchPreference preference =
                fragment.findPreference("glic_permissions_spark_auto_browse");
        assertFalse(preference.isChecked());

        ArgumentCaptor<GlicKeyedService.ExperimentalTriggeringObserver> captor =
                ArgumentCaptor.forClass(GlicKeyedService.ExperimentalTriggeringObserver.class);
        verify(mGlicKeyedServiceMock).addExperimentalTriggeringObserver(captor.capture());

        // Simulate a native-side change; the toggle should follow.
        captor.getValue().onExperimentalTriggeringEnabledChanged(true);
        assertTrue(preference.isChecked());
    }

    @Test
    public void testSparkAutoBrowseObserver_RemovedOnDestroy() {
        when(mGlicEnablingJniMock.shouldShowExperimentalTriggeringToggle(any())).thenReturn(true);
        GlicSettings fragment = launchFragment();

        ArgumentCaptor<GlicKeyedService.ExperimentalTriggeringObserver> captor =
                ArgumentCaptor.forClass(GlicKeyedService.ExperimentalTriggeringObserver.class);
        verify(mGlicKeyedServiceMock).addExperimentalTriggeringObserver(captor.capture());

        mActivityScenarioRule.getScenario().moveToState(State.DESTROYED);
        verify(mGlicKeyedServiceMock).removeExperimentalTriggeringObserver(captor.getValue());
    }

    @Test
    public void testSearchIndex_SparkToggleHidden_RemovesEntry() {
        when(mGlicEnablingJniMock.shouldShowExperimentalTriggeringToggle(any())).thenReturn(false);
        GlicSettings.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                RuntimeEnvironment.getApplication(), mSearchIndexDataMock, mProfileMock);
        verify(mSearchIndexDataMock)
                .removeEntryForKey(
                        GlicSettings.class.getName(), "glic_permissions_spark_auto_browse");
    }

    @Test
    public void testSearchIndex_SparkToggleShown_KeepsEntry() {
        when(mGlicEnablingJniMock.shouldShowExperimentalTriggeringToggle(any())).thenReturn(true);
        GlicSettings.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                RuntimeEnvironment.getApplication(), mSearchIndexDataMock, mProfileMock);
        verify(mSearchIndexDataMock, never())
                .removeEntryForKey(
                        GlicSettings.class.getName(), "glic_permissions_spark_auto_browse");
    }

    private void doTestToggle(String profilePrefKey, String viewId) {
        when(mPrefServiceMock.getBoolean(profilePrefKey)).thenReturn(false);
        GlicSettings fragment = launchFragment();
        ChromeSwitchPreference preference = fragment.findPreference(viewId);

        // Test toggling on
        preference.getOnPreferenceChangeListener().onPreferenceChange(preference, true);
        verify(mPrefServiceMock).setBoolean(profilePrefKey, true);

        // Test toggling off
        preference.getOnPreferenceChangeListener().onPreferenceChange(preference, false);
        verify(mPrefServiceMock).setBoolean(profilePrefKey, false);
    }

    private void doTestInitialState(String profilePrefKey, String prefName, boolean initialState) {
        when(mPrefServiceMock.getBoolean(profilePrefKey)).thenReturn(initialState);
        GlicSettings fragment = launchFragment();
        ChromeSwitchPreference preference = fragment.findPreference(prefName);
        assertEquals(initialState, preference.isChecked());
    }

    @Test
    public void testStartupSync_PermissionDenied() {
        when(mPrefServiceMock.getBoolean("glic.geolocation_enabled")).thenReturn(true);
        Shadows.shadowOf(RuntimeEnvironment.getApplication())
                .denyPermissions(Manifest.permission.ACCESS_FINE_LOCATION);

        GlicSettings fragment = launchFragment();

        // Verifies startup validation does NOT turn it off
        verify(mPrefServiceMock, never()).setBoolean("glic.geolocation_enabled", false);
        ChromeSwitchPreference locationPref = fragment.findPreference("permissions_location");
        assertEquals(true, locationPref.isChecked());
    }

    @Test
    public void testOnPreferenceChange_FinePermission() {
        GlicSettings fragment = launchFragment();
        ChromeSwitchPreference locationPref = fragment.findPreference("permissions_location");

        // Simulate toggle On
        locationPref.getOnPreferenceChangeListener().onPreferenceChange(locationPref, true);
        verify(mPrefServiceMock).setBoolean("glic.geolocation_enabled", true);
    }

    @Test
    public void testMicrophoneStartupSync_PermissionDenied() {
        when(mPrefServiceMock.getBoolean("glic.microphone_enabled")).thenReturn(true);
        Shadows.shadowOf(RuntimeEnvironment.getApplication())
                .denyPermissions(Manifest.permission.RECORD_AUDIO);

        GlicSettings fragment = launchFragment();

        // Verifies startup validation does NOT turn it off.
        verify(mPrefServiceMock, never()).setBoolean("glic.microphone_enabled", false);
        ChromeSwitchPreference microphonePref = fragment.findPreference("permissions_microphone");
        assertEquals(true, microphonePref.isChecked());
    }

    @Test
    public void testMicrophonePermissionDenied_TurnsToggleOff() {
        GlicSettings fragment = launchFragment();
        ChromeSwitchPreference microphonePref = fragment.findPreference("permissions_microphone");
        microphonePref.getOnPreferenceChangeListener().onPreferenceChange(microphonePref, true);
        verify(mPrefServiceMock).setBoolean("glic.microphone_enabled", true);

        // The user refuses the OS permission prompt.
        fragment.onRequestPermissionsResult(
                GlicSettings.MICROPHONE_PERMISSION_REQUEST_CODE,
                new String[] {Manifest.permission.RECORD_AUDIO},
                new int[] {PackageManager.PERMISSION_DENIED});

        verify(mPrefServiceMock).setBoolean("glic.microphone_enabled", false);
        assertFalse(microphonePref.isChecked());
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.ANDROID_BOTTOM_BAR
                    + ":bypass_glic_geofencing/true/show_glic_setting_toggle/true"
                    + "/move_toolbar_settings_to_appearance/false")
    public void testGlicButtonPreference_AndroidBottomBarEnabled() {
        when(mGlicEnablingJniMock.isEnabledForProfile(any())).thenReturn(true);
        when(mGlicEnablingJniMock.isDisabledByPolicy(any())).thenReturn(false);

        GlicSettings fragment = launchFragment();
        Preference preference = fragment.findPreference("glic_button");
        assertFalse("Preference glic_button should not be visible", preference.isVisible());
        Preference bottomBarToggle =
                fragment.findPreference(GlicSettings.PREFERENCE_BOTTOM_BAR_BUTTON_TOGGLE);
        assertTrue(
                "Preference glic_bottom_bar_button_toggle should be visible",
                bottomBarToggle.isVisible());
        Preference preferenceCategory = fragment.findPreference("glic_preference_section");
        assertTrue(
                "Preference glic_preference_section should be visible",
                preferenceCategory.isVisible());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_BOTTOM_BAR
                + ":bypass_glic_geofencing/true/show_glic_setting_toggle/true"
                + "/move_toolbar_settings_to_appearance/false"
    })
    public void testGlicButtonPreference_AndroidBottomBarEnabled_ToggleShown() {
        when(mGlicEnablingJniMock.isEnabledForProfile(any())).thenReturn(true);
        when(mGlicEnablingJniMock.isDisabledByPolicy(any())).thenReturn(false);

        GlicSettings fragment = launchFragment();
        Preference preference = fragment.findPreference("glic_button");
        assertFalse("Preference glic_button should not be visible", preference.isVisible());
        Preference bottomBarToggle =
                fragment.findPreference(GlicSettings.PREFERENCE_BOTTOM_BAR_BUTTON_TOGGLE);
        assertTrue(
                "Preference glic_bottom_bar_button_toggle should be visible",
                bottomBarToggle.isVisible());
        Preference preferenceCategory = fragment.findPreference("glic_preference_section");
        assertTrue(
                "Preference glic_preference_section should be visible",
                preferenceCategory.isVisible());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_BOTTOM_BAR
                + ":bypass_glic_geofencing/true/show_glic_setting_toggle/false"
                + "/move_toolbar_settings_to_appearance/false"
    })
    public void testGlicButtonPreference_AndroidBottomBarEnabled_ToggleNotShown() {
        when(mGlicEnablingJniMock.isEnabledForProfile(any())).thenReturn(true);
        when(mGlicEnablingJniMock.isDisabledByPolicy(any())).thenReturn(false);

        GlicSettings fragment = launchFragment();
        Preference preference = fragment.findPreference("glic_button");
        assertFalse("Preference glic_button should not be visible", preference.isVisible());
        Preference bottomBarToggle =
                fragment.findPreference(GlicSettings.PREFERENCE_BOTTOM_BAR_BUTTON_TOGGLE);
        assertFalse(
                "Preference glic_bottom_bar_button_toggle should not be visible when toggle is off",
                bottomBarToggle.isVisible());
    }

    @Test
    @EnableFeatures(BOTTOM_BAR_WITH_GLIC_TOGGLE)
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testGeminiShortcut_BottomBarOn_GlicButtonOn() {
        GlicSettings fragment = launchFragmentWithGlicEnabled();
        assertGeminiShortcut(fragment, R.string.settings_show_gemini_shortcut_in_toolbar);
        assertOpensAppearanceSettings(fragment);
        assertFalse(
                fragment.findPreference(GlicSettings.PREFERENCE_BOTTOM_BAR_BUTTON_TOGGLE)
                        .isVisible());
    }

    @Test
    @EnableFeatures(BOTTOM_BAR_WITH_GLIC_TOGGLE)
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testGeminiShortcut_BottomBarOn_GlicButtonOff() {
        BottomBarConfigUtils.setGlicButtonEnabled(mProfileMock, false);
        GlicSettings fragment = launchFragmentWithGlicEnabled();
        assertGeminiShortcut(fragment, R.string.text_off);
    }

    @Test
    @EnableFeatures(BOTTOM_BAR_WITH_GLIC_TOGGLE)
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testGeminiShortcut_BottomBarOff_ToolbarShortcutGlic() {
        BottomBarConfigUtils.setBottomBarUserEnabled(false);
        setToolbarShortcut(AdaptiveToolbarButtonVariant.GLIC);
        GlicSettings fragment = launchFragmentWithGlicEnabled();
        assertGeminiShortcut(fragment, R.string.settings_show_gemini_shortcut_in_address_bar);
        assertOpensAddressBarShortcutSettings(fragment);
    }

    @Test
    @EnableFeatures(BOTTOM_BAR_WITH_GLIC_TOGGLE)
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testGeminiShortcut_BottomBarOff_ToolbarShortcutGlicButSwitchOff() {
        BottomBarConfigUtils.setBottomBarUserEnabled(false);
        setToolbarShortcut(AdaptiveToolbarButtonVariant.GLIC);
        AdaptiveToolbarPrefs.saveToolbarSettingsToggleState(false);
        GlicSettings fragment = launchFragmentWithGlicEnabled();
        assertGeminiShortcut(fragment, R.string.text_off);
        assertOpensAddressBarShortcutSettings(fragment);
    }

    @Test
    @EnableFeatures(BOTTOM_BAR_WITH_GLIC_TOGGLE)
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testGeminiShortcut_BottomBarOff_ToolbarShortcutNotGlic() {
        BottomBarConfigUtils.setBottomBarUserEnabled(false);
        setToolbarShortcut(AdaptiveToolbarButtonVariant.AUTO);
        GlicSettings fragment = launchFragmentWithGlicEnabled();
        assertGeminiShortcut(fragment, R.string.text_off);
        assertOpensAddressBarShortcutSettings(fragment);
    }

    @Test
    @EnableFeatures(BOTTOM_BAR_WITH_GLIC_TOGGLE)
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testGeminiShortcut_DisabledByPolicy() {
        when(mGlicEnablingJniMock.isDisabledByPolicy(any())).thenReturn(true);
        GlicSettings fragment = launchFragment();
        mActivityScenarioRule.getScenario().moveToState(State.RESUMED);
        assertGeminiShortcut(fragment, R.string.text_off);
        assertFalse(fragment.findPreference(GlicSettings.PREFERENCE_BUTTON).isEnabled());
    }

    @Test
    @EnableFeatures(BOTTOM_BAR_WITH_GLIC_TOGGLE)
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testGeminiShortcut_RefreshesOnResume() {
        GlicSettings fragment = launchFragmentWithGlicEnabled();
        BottomBarConfigUtils.setGlicButtonEnabled(mProfileMock, false);
        mActivityScenarioRule.getScenario().moveToState(State.RESUMED);
        assertGeminiShortcut(fragment, R.string.text_off);
    }

    @Test
    @EnableFeatures(BOTTOM_BAR_WITH_GLIC_TOGGLE)
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testSearchIndex_GeminiShortcut() {
        when(mGlicEnablingJniMock.isEnabledForProfile(any())).thenReturn(true);
        GlicSettings.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                RuntimeEnvironment.getApplication(), mSearchIndexDataMock, mProfileMock);
        String prefFrag = GlicSettings.class.getName();
        verify(mSearchIndexDataMock)
                .removeEntryForKey(prefFrag, GlicSettings.PREFERENCE_BOTTOM_BAR_BUTTON_TOGGLE);
        verify(mSearchIndexDataMock)
                .updateEntryForKey(
                        prefFrag,
                        GlicSettings.PREFERENCE_BUTTON,
                        R.string.settings_show_gemini_shortcut_title);
        verify(mSearchIndexDataMock)
                .updateEntrySummaryForKey(
                        prefFrag,
                        GlicSettings.PREFERENCE_BUTTON,
                        R.string.settings_show_gemini_shortcut_in_toolbar);
    }

    @Test
    public void testEnterpriseMode_MovesToBottom() {
        when(mGlicEnablingJniMock.isProfileManaged(mProfileMock)).thenReturn(true);
        when(mGlicEnablingJniMock.isDisabledByPolicy(mProfileMock)).thenReturn(false);

        GlicSettings fragment = launchFragment();

        GlicExtraInfoPreference aiInfoPref = fragment.findPreference("glic_custom_box_preference");
        assertTrue("Preference glic_custom_box_preference should exist", aiInfoPref != null);

        assertEquals("Order should be 999 for enterprise", 999, aiInfoPref.getOrder());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testLauncherToggle_InitialState_Enabled() {
        DeviceInfo.setIsDesktopForTesting(true);
        GlicSettings fragment = launchFragment();
        ChromeSwitchPreference togglePref = fragment.findPreference("glic_launcher_enabled");
        assertTrue("Launcher toggle should be checked by default", togglePref.isChecked());

        Preference hotkeyPref = fragment.findPreference("glic_launcher_hotkey");
        assertTrue(
                "Hotkey preference should be visible when launcher is enabled",
                hotkeyPref.isVisible());
        Preference navShortcutPref = fragment.findPreference(GlicSettings.PREF_NAVIGATION_SHORTCUT);
        assertTrue(
                "Navigation shortcut should be visible when launcher is enabled",
                navShortcutPref.isVisible());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testLauncherToggle_InitialState_Disabled() {
        LocalStatePrefs.get().setString(GlicPrefNames.GLIC_LAUNCHER_HOTKEY, "");
        GlicSettings fragment = launchFragment();
        ChromeSwitchPreference togglePref = fragment.findPreference("glic_launcher_enabled");
        assertFalse("Launcher toggle should not be checked", togglePref.isChecked());

        Preference hotkeyPref = fragment.findPreference("glic_launcher_hotkey");
        assertFalse(
                "Hotkey preference should not be visible when launcher is disabled",
                hotkeyPref.isVisible());
        Preference navShortcutPref = fragment.findPreference(GlicSettings.PREF_NAVIGATION_SHORTCUT);
        assertFalse(
                "Navigation shortcut should not be visible when launcher is disabled",
                navShortcutPref.isVisible());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testLauncherToggle_MigratesLegacyDisabledPref() {
        LocalStatePrefs.get().setBoolean(GlicPrefNames.GLIC_LAUNCHER_ENABLED, false);
        GlicSettings fragment = launchFragment();
        ChromeSwitchPreference togglePref = fragment.findPreference("glic_launcher_enabled");
        assertFalse("Launcher toggle should migrate disabled state", togglePref.isChecked());
        assertFalse(LocalStatePrefs.get().hasPrefPath(GlicPrefNames.GLIC_LAUNCHER_ENABLED));
        assertEquals("", LocalStatePrefs.get().getString(GlicPrefNames.GLIC_LAUNCHER_HOTKEY));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testLauncherToggle_Click() {
        DeviceInfo.setIsDesktopForTesting(true);
        LocalStatePrefs.get().setString(GlicPrefNames.GLIC_LAUNCHER_HOTKEY, "");
        GlicSettings fragment = launchFragment();
        ChromeSwitchPreference togglePref = fragment.findPreference("glic_launcher_enabled");
        Preference hotkeyPref = fragment.findPreference("glic_launcher_hotkey");
        Preference navShortcutPref = fragment.findPreference(GlicSettings.PREF_NAVIGATION_SHORTCUT);

        assertFalse("Hotkey preference should not be visible initially", hotkeyPref.isVisible());
        assertFalse(
                "Navigation shortcut should not be visible initially", navShortcutPref.isVisible());

        // Simulate toggling On
        togglePref.getOnPreferenceChangeListener().onPreferenceChange(togglePref, true);
        assertFalse(LocalStatePrefs.get().hasPrefPath(GlicPrefNames.GLIC_LAUNCHER_HOTKEY));
        assertTrue("Hotkey preference should become visible", hotkeyPref.isVisible());
        assertTrue("Navigation shortcut should become visible", navShortcutPref.isVisible());

        // Simulate toggling Off
        togglePref.getOnPreferenceChangeListener().onPreferenceChange(togglePref, false);
        assertTrue(LocalStatePrefs.get().hasPrefPath(GlicPrefNames.GLIC_LAUNCHER_HOTKEY));
        assertEquals("", LocalStatePrefs.get().getString(GlicPrefNames.GLIC_LAUNCHER_HOTKEY));
        assertFalse("Hotkey preference should become invisible", hotkeyPref.isVisible());
        assertFalse("Navigation shortcut should become invisible", navShortcutPref.isVisible());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testNavigationShortcutPreference_SidePanelDisabled() {
        // Even if launcher is enabled, the navigation shortcut should be invisible if the form
        // factor does not support the side panel. A phone never does.
        DeviceInfo.setIsDesktopForTesting(false);
        GlicSettings fragment = launchFragment();
        Preference navShortcutPreference =
                fragment.findPreference(GlicSettings.PREF_NAVIGATION_SHORTCUT);
        assertFalse(
                "Preference glic_navigation_shortcut should be invisible with side panel FF"
                        + " disabled",
                navShortcutPreference.isVisible());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testLauncherPreferences_HardKeyboardDisconnected() {
        setHardKeyboardConnected(false);
        DeviceInfo.setIsDesktopForTesting(true);
        GlicSettings fragment = launchFragment();

        Preference togglePref = fragment.findPreference(GlicSettings.PREF_LAUNCHER_ENABLED);
        assertFalse(
                "Launcher toggle should be hidden without hard keyboard", togglePref.isVisible());
        Preference hotkeyPref = fragment.findPreference(GlicSettings.PREF_LAUNCHER_HOTKEY);
        assertFalse(
                "Hotkey preference should be hidden without hard keyboard", hotkeyPref.isVisible());
        Preference navShortcutPref = fragment.findPreference(GlicSettings.PREF_NAVIGATION_SHORTCUT);
        assertFalse(
                "Navigation shortcut should be hidden without hard keyboard",
                navShortcutPref.isVisible());
    }

    @Test
    public void testLauncherPreferences_PhoneWithHardKeyboardConnected() {
        GlicUtils.setIsSidePanelFormFactorForTesting(false);
        GlicSettings fragment = launchFragment();

        Preference togglePref = fragment.findPreference(GlicSettings.PREF_LAUNCHER_ENABLED);
        assertTrue(
                "Launcher toggle should be visible on phone with hard keyboard",
                togglePref.isVisible());
        Preference hotkeyPref = fragment.findPreference(GlicSettings.PREF_LAUNCHER_HOTKEY);
        assertTrue(
                "Hotkey preference should be visible on phone with hard keyboard",
                hotkeyPref.isVisible());
        Preference navShortcutPref = fragment.findPreference(GlicSettings.PREF_NAVIGATION_SHORTCUT);
        assertFalse(
                "Navigation shortcut should be hidden on phone even with hard keyboard",
                navShortcutPref.isVisible());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testSearchIndex_HardKeyboardDisconnected() {
        DeviceInfo.setIsDesktopForTesting(true);
        setHardKeyboardConnected(false);
        GlicSettings.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                ContextUtils.getApplicationContext(), mSearchIndexDataMock, mProfileMock);
        String prefFrag = GlicSettings.class.getName();
        verify(mSearchIndexDataMock)
                .removeEntryForKey(prefFrag, GlicSettings.PREF_LAUNCHER_ENABLED);
        verify(mSearchIndexDataMock).removeEntryForKey(prefFrag, GlicSettings.PREF_LAUNCHER_HOTKEY);
        verify(mSearchIndexDataMock)
                .removeEntryForKey(prefFrag, GlicSettings.PREF_NAVIGATION_SHORTCUT);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testSearchIndex_SidePanelEnabled() {
        DeviceInfo.setIsDesktopForTesting(true);
        GlicSettings.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                ContextUtils.getApplicationContext(), mSearchIndexDataMock, mProfileMock);
        String prefFrag = GlicSettings.class.getName();
        verify(mSearchIndexDataMock).removeEntryForKey(prefFrag, GlicSettings.PREFERENCE_BUTTON);
        verify(mSearchIndexDataMock, never())
                .removeEntryForKey(prefFrag, GlicSettings.PREF_LAUNCHER_ENABLED);
        verify(mSearchIndexDataMock, never())
                .removeEntryForKey(prefFrag, GlicSettings.PREF_LAUNCHER_HOTKEY);
        verify(mSearchIndexDataMock, never())
                .removeEntryForKey(prefFrag, GlicSettings.PREF_NAVIGATION_SHORTCUT);
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.ANDROID_BOTTOM_BAR + ":move_toolbar_settings_to_appearance/false")
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testSearchIndex_BottomBarEnabled() {
        GlicSettings.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                RuntimeEnvironment.getApplication(), mSearchIndexDataMock, mProfileMock);
        verify(mSearchIndexDataMock)
                .removeEntryForKey(
                        GlicSettings.class.getName(), GlicSettings.PREFERENCE_BUTTON_TOGGLE);
        verify(mSearchIndexDataMock)
                .removeEntryForKey(GlicSettings.class.getName(), GlicSettings.PREFERENCE_BUTTON);
    }

    @Test
    @DisableFeatures({
        ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL,
        ChromeFeatureList.ANDROID_BOTTOM_BAR
    })
    public void testSearchIndex_BottomBarDisabled_DisabledByPolicy_RemovesBottomBarToggle() {
        when(mGlicEnablingJniMock.isDisabledByPolicy(any())).thenReturn(true);
        GlicSettings.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                RuntimeEnvironment.getApplication(), mSearchIndexDataMock, mProfileMock);
        verify(mSearchIndexDataMock)
                .removeEntryForKey(
                        GlicSettings.class.getName(),
                        GlicSettings.PREFERENCE_BOTTOM_BAR_BUTTON_TOGGLE);
    }

    @Test
    @DisableFeatures({
        ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL,
        ChromeFeatureList.ANDROID_BOTTOM_BAR
    })
    public void testSearchIndex_GlicPinned() {
        ChromeSharedPreferences.getInstance()
                .writeInt(
                        ChromePreferenceKeys.ADAPTIVE_TOOLBAR_CUSTOMIZATION_SETTINGS,
                        AdaptiveToolbarButtonVariant.GLIC);
        GlicSettings.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                RuntimeEnvironment.getApplication(), mSearchIndexDataMock, mProfileMock);
        verify(mSearchIndexDataMock)
                .removeEntryForKey(
                        GlicSettings.class.getName(), GlicSettings.PREFERENCE_BUTTON_TOGGLE);
        verify(mSearchIndexDataMock)
                .updateEntryForKey(
                        GlicSettings.class.getName(),
                        GlicSettings.PREFERENCE_BUTTON,
                        R.string.glic_button_entrypoint_pinned_label);
        verify(mSearchIndexDataMock)
                .updateEntrySummaryForKey(
                        GlicSettings.class.getName(),
                        GlicSettings.PREFERENCE_BUTTON,
                        R.string.glic_button_entrypoint_label);
    }

    @Test
    @DisableFeatures({
        ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL,
        ChromeFeatureList.ANDROID_BOTTOM_BAR
    })
    public void testSearchIndex_GlicUnpinned() {
        ChromeSharedPreferences.getInstance()
                .writeInt(
                        ChromePreferenceKeys.ADAPTIVE_TOOLBAR_CUSTOMIZATION_SETTINGS,
                        AdaptiveToolbarButtonVariant.AUTO);
        GlicSettings.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                RuntimeEnvironment.getApplication(), mSearchIndexDataMock, mProfileMock);
        verify(mSearchIndexDataMock)
                .removeEntryForKey(
                        GlicSettings.class.getName(), GlicSettings.PREFERENCE_BUTTON_TOGGLE);
        verify(mSearchIndexDataMock)
                .updateEntryForKey(
                        GlicSettings.class.getName(),
                        GlicSettings.PREFERENCE_BUTTON,
                        R.string.glic_pin);
        verify(mSearchIndexDataMock)
                .updateEntrySummaryForKey(
                        GlicSettings.class.getName(),
                        GlicSettings.PREFERENCE_BUTTON,
                        R.string.settings_glic_button_toggle_sublabel);
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.ANDROID_BOTTOM_BAR
                    + ":bypass_glic_geofencing/true/show_glic_setting_toggle/true"
                    + "/move_toolbar_settings_to_appearance/false")
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testBottomBarGlicButtonToggle() {
        when(mGlicEnablingJniMock.isEnabledForProfile(any())).thenReturn(true);
        when(mGlicEnablingJniMock.isDisabledByPolicy(any())).thenReturn(false);

        GlicSettings fragment = launchFragment();
        ChromeSwitchPreference togglePref =
                fragment.findPreference(GlicSettings.PREFERENCE_BOTTOM_BAR_BUTTON_TOGGLE);
        assertTrue(togglePref.isVisible());
        assertTrue(togglePref.isChecked());

        togglePref.performClick();
        assertFalse(BottomBarConfigUtils.isGlicButtonEnabled(mProfileMock));
        assertEquals(
                1, mUserActionTester.getActionCount("Glic.Settings.BottomBarGlicButton.Disabled"));

        togglePref.performClick();
        assertTrue(BottomBarConfigUtils.isGlicButtonEnabled(mProfileMock));
        assertEquals(
                1, mUserActionTester.getActionCount("Glic.Settings.BottomBarGlicButton.Enabled"));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.ANDROID_BOTTOM_BAR
                    + ":bypass_glic_geofencing/true/show_glic_setting_toggle/true"
                    + "/move_toolbar_settings_to_appearance/false")
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testBottomBarGlicButtonToggle_ManagedProfileAllowed_RemainsEditable() {
        when(mGlicEnablingJniMock.isEnabledForProfile(any())).thenReturn(true);
        when(mGlicEnablingJniMock.isProfileManaged(any())).thenReturn(true);
        when(mGlicEnablingJniMock.isDisabledByPolicy(any())).thenReturn(false);

        GlicSettings fragment = launchFragment();
        mActivityScenarioRule.getScenario().moveToState(State.RESUMED);
        ChromeSwitchPreference togglePref =
                fragment.findPreference(GlicSettings.PREFERENCE_BOTTOM_BAR_BUTTON_TOGGLE);
        assertTrue(togglePref.isVisible());
        assertTrue(togglePref.isEnabled());
        assertTrue(togglePref.isChecked());

        togglePref.performClick();
        assertFalse(togglePref.isChecked());
        assertFalse(BottomBarConfigUtils.isGlicButtonEnabled(mProfileMock));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.ANDROID_BOTTOM_BAR
                    + ":bypass_glic_geofencing/true/show_glic_setting_toggle/true"
                    + "/move_toolbar_settings_to_appearance/false")
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testBottomBarGlicButtonToggle_DisabledByPolicy_DisabledAndUnchecked() {
        BottomBarConfigUtils.setGlicButtonEnabled(mProfileMock, true);
        when(mGlicEnablingJniMock.isDisabledByPolicy(any())).thenReturn(true);
        // Admin-disabled profiles never resolve GLIC as the bottom bar candidate.
        BottomBarActionEligibility.setCachedCandidateExtraActionForTesting(
                BottomBarActionEligibility.ACTION_NONE);

        GlicSettings fragment = launchFragment();
        mActivityScenarioRule.getScenario().moveToState(State.RESUMED);
        ChromeSwitchPreference togglePref =
                fragment.findPreference(GlicSettings.PREFERENCE_BOTTOM_BAR_BUTTON_TOGGLE);
        assertTrue(togglePref.isVisible());
        assertFalse(togglePref.isEnabled());
        assertFalse(togglePref.isChecked());
    }

    @Test
    public void testLocationPermissionDenied_TurnsToggleOff() {
        GlicSettings fragment = launchFragment();
        ChromeSwitchPreference locationPref =
                fragment.findPreference(GlicSettings.PERMISSION_LOCATION);
        locationPref.performClick();
        assertTrue(locationPref.isChecked());
        verify(mPrefServiceMock).setBoolean(GlicPrefNames.GLIC_GEOLOCATION_ENABLED, true);

        // The user refuses the OS location permission prompt.
        fragment.onRequestPermissionsResult(
                GlicSettings.LOCATION_PERMISSION_REQUEST_CODE,
                new String[] {Manifest.permission.ACCESS_FINE_LOCATION},
                new int[] {PackageManager.PERMISSION_DENIED});

        verify(mPrefServiceMock).setBoolean(GlicPrefNames.GLIC_GEOLOCATION_ENABLED, false);
        assertFalse(locationPref.isChecked());
    }

    @Test
    public void testDisabledByPolicy_DisablesSwitches() {
        when(mGlicEnablingJniMock.isDisabledByPolicy(mProfileMock)).thenReturn(true);
        when(mPrefServiceMock.getBoolean(GlicPrefNames.GLIC_GEOLOCATION_ENABLED)).thenReturn(true);
        when(mPrefServiceMock.getBoolean(GlicPrefNames.GLIC_MICROPHONE_ENABLED)).thenReturn(true);
        when(mPrefServiceMock.getBoolean(GlicPrefNames.GLIC_CAMERA_ENABLED)).thenReturn(true);
        when(mPrefServiceMock.getBoolean(GlicPrefNames.GLIC_DEFAULT_TAB_CONTEXT_ENABLED))
                .thenReturn(true);
        when(mGlicKeyedServiceMock.getUserEnabledActuationOnWeb()).thenReturn(true);

        GlicSettings fragment = launchFragment();

        ChromeSwitchPreference locationPref =
                fragment.findPreference(GlicSettings.PERMISSION_LOCATION);
        assertFalse(locationPref.isEnabled());
        assertFalse(locationPref.isChecked());

        ChromeSwitchPreference microphonePref =
                fragment.findPreference(GlicSettings.PERMISSION_MICROPHONE);
        assertFalse(microphonePref.isEnabled());
        assertFalse(microphonePref.isChecked());

        ChromeSwitchPreference cameraPref = fragment.findPreference(GlicSettings.PERMISSION_CAMERA);
        assertFalse(cameraPref.isEnabled());
        assertFalse(cameraPref.isChecked());

        ChromeSwitchPreference tabAccessPref =
                fragment.findPreference("glic_permissions_default_tab_access");
        assertFalse(tabAccessPref.isEnabled());
        assertFalse(tabAccessPref.isChecked());

        ChromeSwitchPreference autoBrowsePref =
                fragment.findPreference("glic_permissions_auto_browse");
        assertFalse(autoBrowsePref.isEnabled());
        assertFalse(autoBrowsePref.isChecked());
    }
}
