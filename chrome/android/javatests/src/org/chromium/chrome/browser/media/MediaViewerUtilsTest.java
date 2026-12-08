// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.media;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.provider.Browser;
import android.view.ViewGroup;

import androidx.test.core.app.ApplicationProvider;
import androidx.test.filters.MediumTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.DeviceInfo;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider.CustomTabsUiType;
import org.chromium.chrome.browser.customtabs.CustomTabActivityTestRule;
import org.chromium.chrome.browser.customtabs.CustomTabIntentDataProvider;
import org.chromium.chrome.browser.customtabs.CustomTabsIntentTestUtils;
import org.chromium.chrome.browser.customtabs.features.toolbar.CustomTabToolbar;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.TestContentProvider;
import org.chromium.content_public.common.ContentUrlConstants;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.util.ColorUtils;

/** Integration test suite for the MediaViewerUtils. */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
@Batch(Batch.PER_CLASS)
public class MediaViewerUtilsTest {
    @Rule
    public CustomTabActivityTestRule mCustomTabActivityTestRule = new CustomTabActivityTestRule();

    @Before
    public void setUp() {
        DeviceInfo.setIsDesktopForTesting(false);
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.OPEN_DOWNLOAD_IN_NEW_TAB)
    public void testCustomTabActivityInLightMode() throws Exception {
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(
                CustomTabsIntentTestUtils.createMinimalCustomTabIntentWithTheme(
                        ApplicationProvider.getApplicationContext(),
                        ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL,
                        /* inNightMode= */ false));

        Uri uri = Uri.parse(TestContentProvider.createContentUrl("google.png"));
        Intent intent =
                MediaViewerUtils.getMediaViewerIntent(
                        uri,
                        uri,
                        "image/png",
                        /* allowExternalAppHandlers= */ false,
                        /* allowShareAction= */ true,
                        /* isIncognito= */ false,
                        mCustomTabActivityTestRule.getActivity());
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);
        Assert.assertFalse(ColorUtils.inNightMode(mCustomTabActivityTestRule.getActivity()));
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.OPEN_DOWNLOAD_IN_NEW_TAB)
    @DisableIf.Device(DeviceFormFactor.DESKTOP) // https://crbug.com/589759487
    public void testCustomTabActivityInDarkMode() throws Exception {
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(
                CustomTabsIntentTestUtils.createMinimalCustomTabIntentWithTheme(
                        ApplicationProvider.getApplicationContext(),
                        ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL,
                        /* inNightMode= */ true));

        Uri uri = Uri.parse(TestContentProvider.createContentUrl("google.png"));
        Intent intent =
                MediaViewerUtils.getMediaViewerIntent(
                        uri,
                        uri,
                        "image/png",
                        /* allowExternalAppHandlers= */ false,
                        /* allowShareAction= */ true,
                        /* isIncognito= */ false,
                        mCustomTabActivityTestRule.getActivity());
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);
        Assert.assertTrue(ColorUtils.inNightMode(mCustomTabActivityTestRule.getActivity()));
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.OPEN_DOWNLOAD_IN_NEW_TAB)
    public void testViewMediaWithoutShareAction() {
        Uri uri = Uri.parse(TestContentProvider.createContentUrl("google.png"));
        Intent intent =
                MediaViewerUtils.getMediaViewerIntent(
                        uri,
                        uri,
                        "image/png",
                        /* allowExternalAppHandlers= */ false,
                        /* allowShareAction= */ false,
                        /* isIncognito= */ false,
                        InstrumentationRegistry.getInstrumentation().getContext());
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

        mCustomTabActivityTestRule.waitForActivityCompletelyLoaded();

        Activity activity = mCustomTabActivityTestRule.getActivity();
        ViewGroup container = activity.findViewById(R.id.action_buttons);
        Assert.assertEquals(
                "allowShareAction = false will lead to no custom action being added.",
                0,
                CustomTabToolbar.getCustomActionButtonCountForTesting(container));
        Assert.assertNull(
                "allowExternalAppHandlers = false will lead to 0 menu items in CCT. "
                        + "Menu button should be hidden.",
                activity.findViewById(R.id.menu_button_wrapper));
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.OPEN_DOWNLOAD_IN_NEW_TAB)
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    public void testOpenDownloadInNewTab() {
        Uri uri = Uri.parse(TestContentProvider.createContentUrl("google.png"));
        Intent intent =
                MediaViewerUtils.getMediaViewerIntent(
                        uri,
                        uri,
                        "image/png",
                        /* allowExternalAppHandlers= */ false,
                        /* allowShareAction= */ true,
                        /* isIncognito= */ false,
                        InstrumentationRegistry.getInstrumentation().getContext());
        Assert.assertEquals(
                ChromeLauncherActivity.class.getName(), intent.getComponent().getClassName());
        Assert.assertTrue(intent.getBooleanExtra(Browser.EXTRA_CREATE_NEW_TAB, false));
        Assert.assertFalse(
                intent.getBooleanExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, true));
        Assert.assertFalse(intent.hasExtra(CustomTabIntentDataProvider.EXTRA_UI_TYPE));
        Assert.assertEquals(
                0,
                intent.getFlags()
                        & (Intent.FLAG_GRANT_READ_URI_PERMISSION
                                | Intent.FLAG_GRANT_WRITE_URI_PERMISSION));
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.OPEN_DOWNLOAD_IN_NEW_TAB)
    @Restriction(DeviceFormFactor.PHONE)
    public void testOpenDownloadInNewTab_Phone() {
        Uri uri = Uri.parse(TestContentProvider.createContentUrl("google.png"));
        Intent intent =
                MediaViewerUtils.getMediaViewerIntent(
                        uri,
                        uri,
                        "image/png",
                        /* allowExternalAppHandlers= */ false,
                        /* allowShareAction= */ true,
                        /* isIncognito= */ false,
                        InstrumentationRegistry.getInstrumentation().getContext());
        Assert.assertEquals(
                ChromeLauncherActivity.class.getName(), intent.getComponent().getClassName());
        Assert.assertFalse(intent.getBooleanExtra(Browser.EXTRA_CREATE_NEW_TAB, false));
        Assert.assertEquals(
                CustomTabsUiType.MEDIA_VIEWER,
                intent.getIntExtra(
                        CustomTabIntentDataProvider.EXTRA_UI_TYPE, CustomTabsUiType.DEFAULT));
    }
}
