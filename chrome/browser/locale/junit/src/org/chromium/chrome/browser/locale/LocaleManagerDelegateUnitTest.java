// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.locale;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import android.app.Activity;
import android.app.Dialog;
import android.view.View;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowDialog;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ContextUtils;
import org.chromium.base.library_loader.LibraryLoader;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.chrome.browser.search_engines.SogouPromoDialog;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactoryJni;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.search_engines.TemplateUrlService;

import java.util.HashMap;
import java.util.Map;

/** Unit tests for {@link LocaleManagerDelegate}. */
@RunWith(BaseRobolectricTestRunner.class)
public class LocaleManagerDelegateUnitTest {
    /**
     * Subclass of {@link LocaleManagerDelegate} used under test because the base class always
     * returns {@code false} from {@link #isSpecialLocaleEnabled()} and instantiates a JNI-backed
     * {@link LocaleTemplateUrlLoader}.
     */
    private static class TestLocaleManagerDelegate extends LocaleManagerDelegate {
        boolean mSpecialLocaleEnabled;
        boolean mOverrideReturnsTrue;
        boolean mRevertReturnsTrue;
        final Map<Profile, LocaleTemplateUrlLoader> mCreatedLoaders = new HashMap<>();

        @Override
        protected boolean isSpecialLocaleEnabled() {
            return mSpecialLocaleEnabled;
        }

        @Override
        LocaleTemplateUrlLoader createLocaleTemplateUrlLoader(Profile profile) {
            LocaleTemplateUrlLoader loader = mock(LocaleTemplateUrlLoader.class);
            if (mOverrideReturnsTrue) {
                doReturn(true).when(loader).overrideDefaultSearchProvider();
            }
            if (mRevertReturnsTrue) {
                doReturn(true).when(loader).setGoogleAsDefaultSearch();
            }
            assertNull(mCreatedLoaders.put(profile, loader));
            return loader;
        }

        LocaleTemplateUrlLoader getLoader(Profile profile) {
            return mCreatedLoaders.get(profile);
        }
    }

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private LibraryLoader mLibraryLoader;
    @Mock private TemplateUrlServiceFactory.Natives mTemplateUrlServiceFactoryJni;
    @Mock private TemplateUrlService mTemplateUrlService;
    @Mock private SnackbarManager mSnackbarManager;

    private TestProfile mProfileA;
    private TestLocaleManagerDelegate mDelegate;

    @Before
    public void setUp() {
        mProfileA = TestProfile.createRegular("Default");
        ProfileManager.setLastUsedProfileForTesting(mProfileA);

        mDelegate = new TestLocaleManagerDelegate();
        mDelegate.setSnackbarManager(mSnackbarManager);
    }

    private void setUpPromoMocks() {
        doReturn(true).when(mLibraryLoader).isInitialized();
        LibraryLoader.setLibraryLoaderForTesting(mLibraryLoader);

        TemplateUrlServiceFactoryJni.setInstanceForTesting(mTemplateUrlServiceFactoryJni);
        doReturn(mTemplateUrlService)
                .when(mTemplateUrlServiceFactoryJni)
                .getTemplateUrlService(any());
        doReturn(true).when(mTemplateUrlService).isLoaded();
        doAnswer(
                        invocation -> {
                            ((Runnable) invocation.getArgument(0)).run();
                            return null;
                        })
                .when(mTemplateUrlService)
                .runWhenLoaded(any(Runnable.class));
    }

    @After
    public void tearDown() {
        ProfileManager.onProfileDestroyed(mProfileA);
    }

    @Test
    public void testEnterAndLeaveSpecialLocaleSwitchesAndShowsSnackbar() {
        mDelegate.mOverrideReturnsTrue = true;
        mDelegate.mRevertReturnsTrue = true;
        mDelegate.setSearchEngineAutoSwitch(true);
        mDelegate.mSpecialLocaleEnabled = true;
        mDelegate.startObservingPhoneChanges();

        LocaleTemplateUrlLoader loaderA = mDelegate.getLoader(mProfileA);
        assertNotNull(loaderA);
        verify(loaderA).loadTemplateUrls();
        verify(loaderA).overrideDefaultSearchProvider();

        mDelegate.mSpecialLocaleEnabled = false;
        mDelegate.startObservingPhoneChanges();

        verify(loaderA).setGoogleAsDefaultSearch();
        verify(loaderA).removeTemplateUrls();

        ArgumentCaptor<Snackbar> captor = ArgumentCaptor.forClass(Snackbar.class);
        verify(mSnackbarManager, times(2)).showSnackbar(captor.capture());
        assertEquals(
                ContextUtils.getApplicationContext().getString(R.string.using_sogou),
                captor.getAllValues().get(0).getTextForTesting());
        assertEquals(
                ContextUtils.getApplicationContext().getString(R.string.using_google),
                captor.getAllValues().get(1).getTextForTesting());
    }

    @Test
    public void testNoSnackbarWhenOverrideOrRevertReturnsFalse() {
        mDelegate.mOverrideReturnsTrue = true;
        mDelegate.setSearchEngineAutoSwitch(true);
        mDelegate.mSpecialLocaleEnabled = true;
        mDelegate.startObservingPhoneChanges();

        LocaleTemplateUrlLoader loaderA = mDelegate.getLoader(mProfileA);
        assertNotNull(loaderA);
        doReturn(false).when(loaderA).overrideDefaultSearchProvider();
        doReturn(false).when(loaderA).setGoogleAsDefaultSearch();

        mDelegate.mSpecialLocaleEnabled = false;
        mDelegate.startObservingPhoneChanges();
        mDelegate.mSpecialLocaleEnabled = true;
        mDelegate.startObservingPhoneChanges();

        verify(loaderA).setGoogleAsDefaultSearch();
        verify(loaderA, times(2)).overrideDefaultSearchProvider();
        verify(mSnackbarManager, times(1)).showSnackbar(any());
    }

    @Test
    public void testRemoveSpecialSearchEnginesDoesNotCreateLoaderWhenAbsent() {
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.LOCALE_MANAGER_WAS_IN_SPECIAL_LOCALE, true);
        mDelegate.mSpecialLocaleEnabled = false;

        mDelegate.startObservingPhoneChanges();

        assertNull(mDelegate.getLoader(mProfileA));
    }

    @Test
    public void testPromoSelectionCreatesLoaderForCurrentProfile() {
        setUpPromoMocks();
        mDelegate.mOverrideReturnsTrue = true;
        mDelegate.mSpecialLocaleEnabled = true;
        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        activity.setTheme(R.style.Theme_BrowserUI_DayNight);
        ApplicationStatus.onStateChangeForTesting(activity, ActivityState.RESUMED);
        try {
            mDelegate.showSearchEnginePromoIfNeeded(activity, mProfileA, null);

            Dialog dialog = ShadowDialog.getLatestDialog();
            assertNotNull(dialog);
            assertSame(SogouPromoDialog.class, dialog.getClass());
            View primaryButton = dialog.findViewById(R.id.button_primary);
            assertNotNull(primaryButton);
            primaryButton.performClick();
            ShadowLooper.idleMainLooper();

            assertTrue(
                    ChromeSharedPreferences.getInstance()
                            .readBoolean(ChromePreferenceKeys.LOCALE_MANAGER_AUTO_SWITCH, false));
            LocaleTemplateUrlLoader loaderA = mDelegate.getLoader(mProfileA);
            assertNotNull(loaderA);
            verify(loaderA).loadTemplateUrls();
            verify(loaderA).overrideDefaultSearchProvider();
            verify(mSnackbarManager, times(1)).showSnackbar(any());
        } finally {
            ApplicationStatus.onStateChangeForTesting(activity, ActivityState.DESTROYED);
        }
    }

    @Test
    public void testShutdownProfileIgnoredInAutoSwitchAndPromoSelection() {
        setUpPromoMocks();
        mDelegate.mSpecialLocaleEnabled = true;
        Profile shuttingDown = mock(Profile.class);
        doReturn(true).when(shuttingDown).shutdownStarted();
        ProfileManager.setLastUsedProfileForTesting(shuttingDown);

        mDelegate.startObservingPhoneChanges();
        assertNull(mDelegate.getLoader(shuttingDown));

        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        activity.setTheme(R.style.Theme_BrowserUI_DayNight);
        ApplicationStatus.onStateChangeForTesting(activity, ActivityState.RESUMED);
        try {
            mDelegate.showSearchEnginePromoIfNeeded(activity, mProfileA, null);
            Dialog dialog = ShadowDialog.getLatestDialog();
            assertNotNull(dialog);
            dialog.findViewById(R.id.button_primary).performClick();
            ShadowLooper.idleMainLooper();

            assertTrue(
                    ChromeSharedPreferences.getInstance()
                            .readBoolean(ChromePreferenceKeys.LOCALE_MANAGER_AUTO_SWITCH, false));
            assertNull(mDelegate.getLoader(shuttingDown));
            verify(mSnackbarManager, never()).showSnackbar(any());
        } finally {
            ApplicationStatus.onStateChangeForTesting(activity, ActivityState.DESTROYED);
        }
    }
}
