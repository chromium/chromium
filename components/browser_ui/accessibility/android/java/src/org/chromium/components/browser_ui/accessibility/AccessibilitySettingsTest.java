// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.accessibility;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.matcher.ViewMatchers.hasDescendant;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.components.browser_ui.accessibility.AccessibilitySettings.PREF_FORCE_ENABLE_ZOOM;
import static org.chromium.components.browser_ui.accessibility.AccessibilitySettings.PREF_IMAGE_DESCRIPTIONS;

import android.app.Activity;
import android.app.Instrumentation;
import android.content.Context;
import android.content.IntentFilter;
import android.os.Bundle;
import android.provider.Settings;
import android.view.View;

import androidx.preference.Preference;
import androidx.test.espresso.contrib.RecyclerViewActions;
import androidx.test.filters.SmallTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.hamcrest.BaseMatcher;
import org.hamcrest.Description;
import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.BaseJUnit4ClassRunner;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.components.browser_ui.settings.BlankUiTestActivitySettingsTestRule;
import org.chromium.components.browser_ui.settings.ChromeSwitchPreference;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefChangeRegistrar.PrefObserver;
import org.chromium.components.prefs.PrefChangeRegistrarJni;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.web_distiller.core.DistilledPagePrefs;
import org.chromium.content.browser.HostZoomMapImpl;
import org.chromium.content.browser.HostZoomMapImplJni;
import org.chromium.content_public.browser.BrowserContextHandle;
import org.chromium.content_public.browser.ContentFeatureList;
import org.chromium.ui.accessibility.AccessibilityStateTestHelper;
import org.chromium.ui.base.DeviceInput;
import org.chromium.ui.widget.ChromeImageButton;

/**
 * Tests for the Accessibility Settings menu.
 *
 * <p>TODO(crbug.com/40214849): This tests the class in //components/browser_ui, but we don't have a
 * good way of testing with native code there.
 */
@RunWith(BaseJUnit4ClassRunner.class)
@Features.DisableFeatures({
    ContentFeatureList.ACCESSIBILITY_PAGE_ZOOM_V2,
    ContentFeatureList.SMART_ZOOM
})
@Batch(Batch.PER_CLASS)
public class AccessibilitySettingsTest {
    private AccessibilitySettings mAccessibilitySettings;

    @Rule
    public BlankUiTestActivitySettingsTestRule mSettingsActivityTestRule =
            new BlankUiTestActivitySettingsTestRule();

    @Mock private BrowserContextHandle mContextHandleMock;

    @Mock private AccessibilitySettingsDelegate mDelegate;
    @Mock private AccessibilitySettingsDelegate.IntegerPreferenceDelegate mIntegerPrefMock;
    @Mock private AccessibilitySettingsDelegate.BooleanPreferenceDelegate mBoolPrefMock;
    @Mock private SettingsNavigation mSettingsNavigationMock;
    @Mock private DistilledPagePrefs mDistilledPagePrefsMock;

    @Mock private HostZoomMapImpl.Natives mHostZoomMapBridgeMock;
    @Mock private PrefChangeRegistrar.Natives mPrefChangeRegistrarJniMock;
    @Mock private PrefService mPrefServiceMock;

    @Rule // initialize mocks
    public MockitoRule rule = MockitoJUnit.rule();

    @Before
    public void setUp() {
        HostZoomMapImplJni.setInstanceForTesting(mHostZoomMapBridgeMock);

        when(mDelegate.getBrowserContextHandle()).thenReturn(mContextHandleMock);
        when(mDelegate.getForceEnableZoomAccessibilityDelegate()).thenReturn(mBoolPrefMock);
        when(mDelegate.getReaderAccessibilityDelegate()).thenReturn(mBoolPrefMock);
        when(mDelegate.getTouchpadOverscrollHistoryNavigationAccessibilityDelegate())
                .thenReturn(mBoolPrefMock);
        when(mDelegate.getTextSizeContrastAccessibilityDelegate()).thenReturn(mIntegerPrefMock);
        when(mDelegate.getSiteSettingsNavigation()).thenReturn(mSettingsNavigationMock);
        when(mDelegate.getSiteSettingsNavigation(any())).thenReturn(mSettingsNavigationMock);
        when(mDelegate.getDistilledPagePrefs()).thenReturn(mDistilledPagePrefsMock);

        // Enable screen reader to display all settings options.
        ThreadUtils.runOnUiThreadBlocking(
                () -> AccessibilityStateTestHelper.setIsKnownScreenReaderEnabledForTesting(true));
        when(mDelegate.shouldShowImageDescriptionsSetting()).thenReturn(true);
    }

    @After
    public void tearDown() {
        // The class is batched, so don't leak the OS-level adjustment choice into other tests.
        ContextUtils.getAppSharedPreferences()
                .edit()
                .remove(AccessibilityConstants.PAGE_ZOOM_INCLUDE_OS_ADJUSTMENT)
                .commit();
        PrefChangeRegistrarJni.setInstanceForTesting(null);
        UserPrefs.setPrefServiceForTesting(null);
        ThreadUtils.runOnUiThreadBlocking(
                () -> AccessibilityStateTestHelper.setIsKnownScreenReaderEnabledForTesting(false));
        when(mDelegate.shouldShowImageDescriptionsSetting()).thenReturn(false);
    }

    // Generic AccessibilitySettings tests (no feature flag dependency).

    @Test
    @SmallTest
    @Feature({"Accessibility"})
    public void testForceEnableZoom() {
        launchPreferenceUI();
        ChromeSwitchPreference forceEnableZoomPref =
                (ChromeSwitchPreference)
                        mAccessibilitySettings.findPreference(PREF_FORCE_ENABLE_ZOOM);
        Assert.assertNotNull(forceEnableZoomPref);
        Assert.assertNotNull(forceEnableZoomPref.getOnPreferenceChangeListener());

        // The delegate has been called to fetch value when creating the page. Clear the invocations
        // so we can verify the correct number of invocations on user click.
        clearInvocations(mDelegate);

        // First scroll to the Force Enable Zoom preference, then click.
        onView(withId(R.id.recycler_view))
                .perform(
                        RecyclerViewActions.scrollTo(
                                hasDescendant(withText(R.string.force_enable_zoom_title))));
        onView(withText(R.string.force_enable_zoom_title)).perform(click());
        Assert.assertTrue(
                "Force enable zoom option was not toggled", forceEnableZoomPref.isChecked());

        // On user click, we should fetch the setting delegate and set the value once.
        verify(mDelegate).getForceEnableZoomAccessibilityDelegate();
        verify(mBoolPrefMock).setValue(true);
    }

    @Test
    @SmallTest
    @Feature({"Accessibility"})
    public void testCaptionPreferences() {
        launchPreferenceUI();
        Preference captionsPref =
                mAccessibilitySettings.findPreference(AccessibilitySettings.PREF_CAPTIONS);
        Assert.assertNotNull(captionsPref);
        Assert.assertFalse(captionsPref.isIconSpaceReserved());
        Assert.assertNotNull(captionsPref.getOnPreferenceClickListener());

        Instrumentation.ActivityMonitor monitor =
                InstrumentationRegistry.getInstrumentation()
                        .addMonitor(
                                new IntentFilter(Settings.ACTION_CAPTIONING_SETTINGS),
                                new Instrumentation.ActivityResult(Activity.RESULT_OK, null),
                                /* block= */ true);
        try {
            // First scroll to the Captions preference, then click.
            onView(withId(R.id.recycler_view))
                    .perform(
                            RecyclerViewActions.scrollTo(
                                    hasDescendant(
                                            withText(R.string.accessibility_captions_title))));
            onView(withText(R.string.accessibility_captions_title)).perform(click());
            CriteriaHelper.pollInstrumentationThread(
                    () ->
                            Criteria.checkThat(
                                    "Monitor has not been called",
                                    monitor.getHits(),
                                    Matchers.is(1)));
        } finally {
            InstrumentationRegistry.getInstrumentation().removeMonitor(monitor);
        }
    }

    @Test
    @SmallTest
    @Feature({"Accessibility"})
    public void testImageDescriptionsPreferences_Enabled() {
        launchPreferenceUI();
        Preference imageDescriptionsPref =
                mAccessibilitySettings.findPreference(PREF_IMAGE_DESCRIPTIONS);

        Assert.assertNotNull(imageDescriptionsPref);
        Assert.assertFalse(imageDescriptionsPref.isIconSpaceReserved());
        Assert.assertTrue(
                "Image Descriptions option should be visible", imageDescriptionsPref.isVisible());

        // First scroll to the Image Descriptions preference, then click.
        onView(withId(R.id.recycler_view))
                .perform(
                        RecyclerViewActions.scrollTo(
                                hasDescendant(withText("Image descriptions"))));
        onView(withText("Image descriptions")).perform(click());

        CriteriaHelper.pollInstrumentationThread(
                () ->
                        onView(withText("Only on Wi-Fi"))
                                .check(
                                        (v, e) ->
                                                Assert.assertEquals(
                                                        "Clicking image descriptions should open"
                                                                + " subpage",
                                                        View.VISIBLE,
                                                        v.getVisibility())));
    }

    // Tests related to Page Zoom Enhancements (fast-follow) feature.

    @Test
    @SmallTest
    @Feature({"Accessibility"})
    public void testPageZoomPreference_savedZoomLevelsPreference() {
        launchPreferenceUI();
        Preference zoomInfoPref =
                mAccessibilitySettings.findPreference(AccessibilitySettings.PREF_ZOOM_INFO);
        Assert.assertNotNull(zoomInfoPref);
        Assert.assertFalse(zoomInfoPref.isIconSpaceReserved());
        Assert.assertNotNull(zoomInfoPref.getOnPreferenceClickListener());

        // First scroll to the "Saved zoom levels" preference, then click.
        onView(withId(R.id.recycler_view))
                .perform(
                        RecyclerViewActions.scrollTo(
                                hasDescendant(withText(R.string.zoom_info_preference_title))));
        onView(withText(R.string.zoom_info_preference_title)).perform(click());

        verify(mSettingsNavigationMock)
                .startSettings(any(Context.class), any(), any(Bundle.class), eq(true));
    }

    // Tests related to Page Zoom V2 feature (OS-level adjustment experiments).

    @Test
    @SmallTest
    @Feature({"Accessibility"})
    @Features.EnableFeatures({ContentFeatureList.ACCESSIBILITY_PAGE_ZOOM_V2})
    public void testPageZoomPreference_osLevelAdjustmentPreference_visibleWhenEnabled() {
        // Seed a non-default value so that initialization from PageZoomUtils is exercised.
        PageZoomUtils.setShouldIncludeOSAdjustment(true);
        launchPreferenceUI();
        ChromeSwitchPreference osLevelAdjustmentPref =
                (ChromeSwitchPreference)
                        mAccessibilitySettings.findPreference(
                                AccessibilitySettings.PREF_PAGE_ZOOM_INCLUDE_OS_ADJUSTMENT);
        Assert.assertNotNull(osLevelAdjustmentPref);
        Assert.assertNotNull(osLevelAdjustmentPref.getOnPreferenceChangeListener());
        Assert.assertTrue(
                "OS-Level adjustment setting was not initialized from PageZoomUtils",
                osLevelAdjustmentPref.isChecked());

        // First scroll to the "Match Android font size" preference, then click.
        onView(withId(R.id.recycler_view))
                .perform(
                        RecyclerViewActions.scrollTo(
                                hasDescendant(
                                        withText(R.string.page_zoom_include_os_adjustment_title))));
        onView(withText(R.string.page_zoom_include_os_adjustment_title)).perform(click());

        Assert.assertFalse(
                "OS-Level adjustment setting did not change on click",
                osLevelAdjustmentPref.isChecked());
        Assert.assertFalse(
                "OS-Level adjustment setting was not saved to PageZoomUtils",
                PageZoomUtils.shouldIncludeOSAdjustment());
    }

    @Test
    @SmallTest
    @Feature({"Accessibility"})
    @DisableFeatures({ContentFeatureList.ACCESSIBILITY_PAGE_ZOOM_V2})
    public void testPageZoomPreference_osLevelAdjustmentPreference_hiddenWhenDisabled() {
        launchPreferenceUI();
        Preference osLevelAdjustmentPref =
                mAccessibilitySettings.findPreference(
                        AccessibilitySettings.PREF_PAGE_ZOOM_INCLUDE_OS_ADJUSTMENT);
        Assert.assertNotNull(osLevelAdjustmentPref);
        Assert.assertFalse(
                "OS-Level adjustment settings should not be visible when disabled",
                osLevelAdjustmentPref.isVisible());
    }

    @Test
    @SmallTest
    @Feature({"Accessibility"})
    public void testReaderModePreferenceChange() {
        launchPreferenceUI();
        ChromeSwitchPreference readerModePref =
                (ChromeSwitchPreference)
                        mAccessibilitySettings.findPreference(
                                AccessibilitySettings.PREF_READER_FOR_ACCESSIBILITY);
        assertTrue(readerModePref.isVisible());
        boolean initialValue = readerModePref.isChecked();

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(
                                "DomDistiller.Android.ReaderModeEnabledInAccessibilitySettings",
                                !initialValue)
                        .build();
        readerModePref.callChangeListener(!initialValue);
        watcher.assertExpected();
    }

    @Test
    @SmallTest
    @Feature({"Accessibility"})
    public void testReaderEnableLinksPreferenceChange() {
        when(mDelegate.shouldShowReaderModeToggleLinksSetting()).thenReturn(true);
        when(mDistilledPagePrefsMock.getLinksEnabled()).thenReturn(true);
        launchPreferenceUI();
        ChromeSwitchPreference readerEnableLinksPref =
                (ChromeSwitchPreference)
                        mAccessibilitySettings.findPreference(
                                AccessibilitySettings.PREF_READER_ENABLE_LINKS);
        assertTrue(readerEnableLinksPref.isVisible());
        assertTrue(readerEnableLinksPref.isChecked());

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(
                                "DomDistiller.Android.ReaderModeEnableLinksInAccessibilitySettings",
                                false)
                        .build();
        readerEnableLinksPref.callChangeListener(false);
        verify(mDistilledPagePrefsMock).setLinksEnabled(false);
        watcher.assertExpected();
    }

    @Test
    @SmallTest
    @Feature({"Accessibility"})
    public void testReaderEnableLinksObserver() {
        when(mDelegate.shouldShowReaderModeToggleLinksSetting()).thenReturn(true);
        when(mDistilledPagePrefsMock.getLinksEnabled()).thenReturn(true);
        launchPreferenceUI();
        ChromeSwitchPreference readerEnableLinksPref =
                (ChromeSwitchPreference)
                        mAccessibilitySettings.findPreference(
                                AccessibilitySettings.PREF_READER_ENABLE_LINKS);
        assertTrue(readerEnableLinksPref.isChecked());

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mAccessibilitySettings.mDistilledPagePrefsObserver.onChangeLinksEnabled(
                                false));
        Assert.assertFalse(readerEnableLinksPref.isChecked());

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mAccessibilitySettings.mDistilledPagePrefsObserver.onChangeLinksEnabled(
                                true));
        assertTrue(readerEnableLinksPref.isChecked());
    }

    @Test
    @SmallTest
    @Feature({"Accessibility"})
    public void testReaderEnableLinksObserver_unregisterObserverOnDestroy() {
        when(mDelegate.shouldShowReaderModeToggleLinksSetting()).thenReturn(true);
        when(mDistilledPagePrefsMock.getLinksEnabled()).thenReturn(true);
        launchPreferenceUI();
        verify(mDistilledPagePrefsMock).addObserver(any());

        mAccessibilitySettings.onDestroy();
        verify(mDistilledPagePrefsMock).removeObserver(any());
    }

    @Test
    @SmallTest
    @Feature({"Accessibility"})
    public void testReaderEnableLinksHidden_DelegateFalse() {
        when(mDelegate.shouldShowReaderModeToggleLinksSetting()).thenReturn(false);
        launchPreferenceUI();
        ChromeSwitchPreference readerEnableLinksPref =
                (ChromeSwitchPreference)
                        mAccessibilitySettings.findPreference(
                                AccessibilitySettings.PREF_READER_ENABLE_LINKS);
        Assert.assertFalse(readerEnableLinksPref.isVisible());
        verify(mDistilledPagePrefsMock, never()).addObserver(any());
    }

    @Test
    @SmallTest
    @Feature({"Accessibility"})
    public void testReaderEnableLinksInitialState_Disabled() {
        when(mDelegate.shouldShowReaderModeToggleLinksSetting()).thenReturn(true);
        when(mDistilledPagePrefsMock.getLinksEnabled()).thenReturn(false);
        launchPreferenceUI();
        ChromeSwitchPreference readerEnableLinksPref =
                (ChromeSwitchPreference)
                        mAccessibilitySettings.findPreference(
                                AccessibilitySettings.PREF_READER_ENABLE_LINKS);
        assertTrue(readerEnableLinksPref.isVisible());
        Assert.assertFalse(readerEnableLinksPref.isChecked());
    }

    @Test
    @SmallTest
    @Feature({"Accessibility"})
    public void testCaretFeatureToggle() {
        DeviceInput.setSupportsKeyboardForTesting(true);
        launchPreferenceUI();
        ChromeSwitchPreference caretBrowsingPref =
                (ChromeSwitchPreference)
                        mAccessibilitySettings.findPreference(
                                AccessibilitySettings.PREF_CARET_BROWSING);
        assertTrue("Caret browsing toggle should be visible", caretBrowsingPref.isVisible());
        boolean initialValue = caretBrowsingPref.isChecked();

        // The delegate has been called to fetch value when creating the page. Clear the invocations
        // so we can verify the correct number of invocations on user click.
        clearInvocations(mDelegate);

        // First scroll to the caret browsing pref
        onView(withId(R.id.recycler_view))
                .perform(
                        RecyclerViewActions.scrollTo(
                                hasDescendant(withText(R.string.caret_browsing_title))));
        onView(withText(R.string.caret_browsing_title)).perform(click());

        assertTrue(
                "Caret option setting was not toggled",
                initialValue != caretBrowsingPref.isChecked());

        // Verify that we did set the feature value on the delegate
        verify(mDelegate).setCaretBrowsingEnabled(any(Boolean.class));
    }

    @Test
    @SmallTest
    @Feature({"Accessibility"})
    public void testCaretBrowsingSyncOnStart() {
        when(mDelegate.isCaretBrowsingEnabled()).thenReturn(false);
        launchPreferenceUI();
        ChromeSwitchPreference caretBrowsingPref =
                (ChromeSwitchPreference)
                        mAccessibilitySettings.findPreference(
                                AccessibilitySettings.PREF_CARET_BROWSING);
        Assert.assertFalse("Initial value should be false", caretBrowsingPref.isChecked());

        // Simulate external update (e.g. F7 shortcut in another window) changing value to true.
        when(mDelegate.isCaretBrowsingEnabled()).thenReturn(true);
        ThreadUtils.runOnUiThreadBlocking(() -> mAccessibilitySettings.onStart());

        Assert.assertTrue(
                "Caret browsing toggle should update onStart", caretBrowsingPref.isChecked());
    }

    @Test
    @SmallTest
    @Feature({"Accessibility"})
    public void testCaretBrowsingSplitScreenSync() {
        PrefChangeRegistrarJni.setInstanceForTesting(mPrefChangeRegistrarJniMock);
        UserPrefs.setPrefServiceForTesting(mPrefServiceMock);
        when(mDelegate.getCaretBrowsingPreferenceKey())
                .thenReturn(AccessibilitySettings.PREF_CARET_BROWSING);
        when(mDelegate.isCaretBrowsingEnabled()).thenReturn(false);

        launchPreferenceUI();
        ChromeSwitchPreference caretBrowsingPref =
                (ChromeSwitchPreference)
                        mAccessibilitySettings.findPreference(
                                AccessibilitySettings.PREF_CARET_BROWSING);
        Assert.assertFalse("Initial value should be false", caretBrowsingPref.isChecked());

        // Verify observer was registered
        PrefObserver observer = mAccessibilitySettings.getPrefObserverForTesting();
        Assert.assertNotNull("PrefObserver should be registered", observer);

        // Simulate active split-screen external preference update
        when(mDelegate.isCaretBrowsingEnabled()).thenReturn(true);
        ThreadUtils.runOnUiThreadBlocking(observer::onPreferenceChange);

        Assert.assertTrue(
                "Caret browsing toggle should update via live observer",
                caretBrowsingPref.isChecked());
    }

    // Helper methods.

    private static final BaseMatcher<View> sDisabled =
            new BaseMatcher<>() {
                @Override
                public boolean matches(Object o) {
                    return !((ChromeImageButton) o).isEnabled();
                }

                @Override
                public void describeTo(Description description) {
                    description.appendText("View was enabled, but should have been disabled.");
                }
            };

    private void launchPreferenceUI() {
        mSettingsActivityTestRule.launchPreference(
                AccessibilitySettings.class,
                null,
                (fragment) -> {
                    ((AccessibilitySettings) fragment).setDelegate(mDelegate);
                });
        mAccessibilitySettings =
                (AccessibilitySettings) mSettingsActivityTestRule.getPreferenceFragment();
    }
}
