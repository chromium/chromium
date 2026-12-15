// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.download.home;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Intent;
import android.provider.Browser;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;

import org.chromium.base.IntentUtils;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider.IncognitoCctCallerId;
import org.chromium.chrome.browser.download.home.DownloadHelpPageLauncher;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.profiles.Profile;

/** Unit tests for {@link DownloadHelpPageLauncherImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
public class DownloadHelpPageLauncherImplUnitTest {
    private static final String TEST_URL = "https://support.google.com/chrome/?p=downloads";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile;

    private Activity mActivity;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).create().get();
    }

    @Test
    public void testFactory_ServiceLoaderResolvesRegularProfile() {
        when(mProfile.isOffTheRecord()).thenReturn(false);

        DownloadHelpPageLauncher.Factory factory =
                ServiceLoaderUtil.maybeCreate(DownloadHelpPageLauncher.Factory.class);
        assertNotNull(factory);
        assertTrue(factory instanceof DownloadHelpPageLauncherImpl.FactoryImpl);

        DownloadHelpPageLauncher launcher = factory.create(mProfile);
        verify(mProfile).isOffTheRecord();

        launcher.openUrl(mActivity, TEST_URL);
        verifyNoMoreInteractions(mProfile);

        Intent intent = Shadows.shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(intent);
        assertEquals(TEST_URL, intent.getDataString());
        assertEquals(mActivity.getPackageName(), intent.getPackage());
        assertEquals(
                mActivity.getPackageName(), intent.getStringExtra(Browser.EXTRA_APPLICATION_ID));
        assertTrue(IntentUtils.isTrustedIntentFromSelf(intent));
        assertFalse(
                intent.getBooleanExtra(
                        BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB,
                        /* defaultValue= */ false));
        assertFalse(intent.hasExtra(IntentHandler.EXTRA_INCOGNITO_CCT_CALLER_ID));
    }

    @Test
    public void testFactory_OffTheRecordProfileAddsIncognitoExtras() {
        when(mProfile.isOffTheRecord()).thenReturn(true);

        DownloadHelpPageLauncher.Factory factory =
                ServiceLoaderUtil.maybeCreate(DownloadHelpPageLauncher.Factory.class);
        assertNotNull(factory);
        assertTrue(factory instanceof DownloadHelpPageLauncherImpl.FactoryImpl);

        DownloadHelpPageLauncher launcher = factory.create(mProfile);
        launcher.openUrl(mActivity, TEST_URL);

        Intent intent = Shadows.shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(intent);
        assertEquals(TEST_URL, intent.getDataString());
        assertTrue(IntentUtils.isTrustedIntentFromSelf(intent));
        assertTrue(
                intent.getBooleanExtra(
                        BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB,
                        /* defaultValue= */ false));
        assertEquals(
                IncognitoCctCallerId.DOWNLOAD_HOME,
                intent.getIntExtra(
                        IntentHandler.EXTRA_INCOGNITO_CCT_CALLER_ID,
                        IncognitoCctCallerId.OTHER_CHROME_FEATURES));
    }
}
