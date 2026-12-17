// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.init;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.os.Build;
import android.os.Process;

import androidx.test.core.app.ApplicationProvider;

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
import org.robolectric.annotation.Config;
import org.robolectric.annotation.Implementation;
import org.robolectric.annotation.Implements;
import org.robolectric.shadows.ShadowProcess;

import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.activity.SynchronousStartupDelegate;
import org.chromium.chrome.browser.download.DownloadBrowserStartupHelper;
import org.chromium.chrome.browser.language.GlobalAppLocaleController;
import org.chromium.chrome.browser.lifetime.ApplicationLifetime;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.content_public.browser.BrowserStartupController;

import java.util.Locale;

/** Unit tests for {@link ChromeBrowserInitializer}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {ChromeBrowserInitializerUnitTest.ShadowKillProcess.class})
public class ChromeBrowserInitializerUnitTest {
    private static final int INVALID_PID = -1;

    @Implements(Process.class)
    public static class ShadowKillProcess extends ShadowProcess {
        static int sKilledPid = INVALID_PID;

        @Implementation
        protected static void killProcess(int pid) {
            sKilledPid = pid;
        }
    }

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private BrowserStartupController mBrowserStartupController;
    @Mock private BrowserParts mBrowserParts;
    @Mock private ApplicationLifetime.Observer mLifetimeObserver;
    @Mock private InitializeFeatureList.Natives mInitializeFeatureListJni;
    @Mock private ChromeBrowserInitializer mMockInitializer;

    private Locale mOriginalLocale;
    private ChromeBrowserInitializer mInitializer;

    @Before
    public void setUp() {
        mOriginalLocale = Locale.getDefault();
        ShadowKillProcess.sKilledPid = INVALID_PID;
        InitializeFeatureList.setInitialLocaleForTesting(null);
        InitializeFeatureListJni.setInstanceForTesting(mInitializeFeatureListJni);
        ChromeBrowserInitializer.setBrowserStartupControllerForTesting(mBrowserStartupController);
        mInitializer = ChromeBrowserInitializer.getInstance();
        mInitializer.setPostInflationStartupCompleteForTesting(true);
        ApplicationLifetime.addObserver(mLifetimeObserver);
    }

    @After
    public void tearDown() {
        ShadowKillProcess.sKilledPid = INVALID_PID;
        ApplicationLifetime.setRestartForLocaleSwitch(false);
        ApplicationLifetime.removeObserver(mLifetimeObserver);
        Locale.setDefault(mOriginalLocale);
    }

    @Test
    public void testHandlePostNativeStartup_AbortsOnBackgroundLocaleChange() {
        InitializeFeatureList.setInitialLocaleForTesting(Locale.forLanguageTag("ar"));
        Locale.setDefault(Locale.forLanguageTag("fr"));
        ApplicationLifetime.setRestartForLocaleSwitch(true);

        mInitializer.handlePostNativeStartup(/* isAsync= */ true, mBrowserParts);

        assertEquals(Process.myPid(), ShadowKillProcess.sKilledPid);
        verify(mLifetimeObserver, never()).onTerminate(anyBoolean());
        verify(mBrowserStartupController, never())
                .startBrowserProcessesAsync(
                        anyInt(), anyBoolean(), anyBoolean(), anyBoolean(), any());
    }

    @Test
    public void testMaybeTerminateForLocaleChange_RestartsWhenFullBrowserInitialized() {
        when(mMockInitializer.isFullBrowserInitialized()).thenReturn(true);
        ChromeBrowserInitializer.setForTesting(mMockInitializer);

        InitializeFeatureList.setInitialLocaleForTesting(Locale.forLanguageTag("ar"));
        Locale.setDefault(Locale.forLanguageTag("fr"));
        ApplicationLifetime.setRestartForLocaleSwitch(true);

        assertTrue(
                ProcessInitializationHandler.maybeTerminateForLocaleChange(/* forceKill= */ false));
        verify(mLifetimeObserver).onTerminate(/* restart= */ true);
        assertEquals(INVALID_PID, ShadowKillProcess.sKilledPid);
    }

    @Test
    public void testMaybeTerminateForLocaleChange_ForceKill() {
        Locale.setDefault(Locale.forLanguageTag("ar"));
        InitializeFeatureList.initializeFeatureList();
        verify(mInitializeFeatureListJni).initializeFeatureList();
        assertFalse(
                ProcessInitializationHandler.maybeTerminateForLocaleChange(/* forceKill= */ true));
        assertEquals(INVALID_PID, ShadowKillProcess.sKilledPid);

        ChromeBrowserInitializer.setForTesting(mMockInitializer);
        Locale.setDefault(Locale.forLanguageTag("fr"));
        ApplicationLifetime.setRestartForLocaleSwitch(true);
        assertTrue(
                ProcessInitializationHandler.maybeTerminateForLocaleChange(/* forceKill= */ true));
        verify(mLifetimeObserver, never()).onTerminate(anyBoolean());
        assertEquals(Process.myPid(), ShadowKillProcess.sKilledPid);
    }

    @Test
    public void testMaybeTerminateForLocaleChange_InitializeLocalStateCapturesLocale() {
        Locale.setDefault(Locale.forLanguageTag("ar"));
        InitializeFeatureList.initializeLocalState();
        verify(mInitializeFeatureListJni).initializeLocalState();

        Locale.setDefault(Locale.forLanguageTag("fr"));
        assertTrue(
                ProcessInitializationHandler.maybeTerminateForLocaleChange(/* forceKill= */ false));
        assertEquals(Process.myPid(), ShadowKillProcess.sKilledPid);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    public void testMaybeTerminateForLocaleChange_AppLocaleOverridden() {
        ChromeSharedPreferences.getInstance()
                .writeString(ChromePreferenceKeys.APPLICATION_OVERRIDE_LANGUAGE, "ar");
        try {
            assertTrue(
                    GlobalAppLocaleController.getInstance()
                            .init(ApplicationProvider.getApplicationContext()));

            InitializeFeatureList.setInitialLocaleForTesting(Locale.forLanguageTag("ar"));
            Locale.setDefault(Locale.forLanguageTag("fr"));

            assertFalse(
                    ProcessInitializationHandler.maybeTerminateForLocaleChange(
                            /* forceKill= */ false));
            assertEquals(INVALID_PID, ShadowKillProcess.sKilledPid);

            assertTrue(
                    ProcessInitializationHandler.maybeTerminateForLocaleChange(
                            /* forceKill= */ true));
            assertEquals(Process.myPid(), ShadowKillProcess.sKilledPid);
        } finally {
            ChromeSharedPreferences.getInstance()
                    .removeKey(ChromePreferenceKeys.APPLICATION_OVERRIDE_LANGUAGE);
            GlobalAppLocaleController.getInstance()
                    .init(ApplicationProvider.getApplicationContext());
        }
    }

    @Test
    public void testDownloadBrowserStartupHelper_MinimalBrowserMode() {
        ChromeBrowserInitializer.setForTesting(mMockInitializer);
        DownloadBrowserStartupHelper helper =
                ServiceLoaderUtil.maybeCreate(DownloadBrowserStartupHelper.class);
        assertNotNull(helper);
        assertTrue(helper instanceof ChromeBrowserInitializer.DownloadBrowserStartupHelperImpl);

        Runnable onNativeInitialized = mock(Runnable.class);
        helper.startBrowserAndRun(/* startMinimalBrowser= */ true, onNativeInitialized);

        ArgumentCaptor<BrowserParts> partsCaptor = ArgumentCaptor.forClass(BrowserParts.class);
        verify(mMockInitializer).handlePreNativeStartupAndLoadLibraries(partsCaptor.capture());
        BrowserParts parts = partsCaptor.getValue();
        verify(mMockInitializer).handlePostNativeStartup(/* isAsync= */ eq(true), eq(parts));
        assertTrue(parts.startMinimalBrowser());

        parts.finishNativeInitialization();
        verify(onNativeInitialized).run();
    }

    @Test
    public void testDownloadBrowserStartupHelper_FullBrowserMode() {
        ChromeBrowserInitializer.setForTesting(mMockInitializer);
        DownloadBrowserStartupHelper helper =
                ServiceLoaderUtil.maybeCreate(DownloadBrowserStartupHelper.class);
        assertNotNull(helper);

        Runnable onNativeInitialized = mock(Runnable.class);
        helper.startBrowserAndRun(/* startMinimalBrowser= */ false, onNativeInitialized);

        ArgumentCaptor<BrowserParts> partsCaptor = ArgumentCaptor.forClass(BrowserParts.class);
        verify(mMockInitializer).handlePreNativeStartupAndLoadLibraries(partsCaptor.capture());
        BrowserParts parts = partsCaptor.getValue();
        verify(mMockInitializer).handlePostNativeStartup(/* isAsync= */ eq(true), eq(parts));
        assertFalse(parts.startMinimalBrowser());

        parts.finishNativeInitialization();
        verify(onNativeInitialized).run();
    }

    @Test
    public void testSynchronousStartupDelegate_DelegatesToInitializer() {
        ChromeBrowserInitializer.setForTesting(mMockInitializer);
        SynchronousStartupDelegate delegate =
                ServiceLoaderUtil.maybeCreate(SynchronousStartupDelegate.class);
        assertNotNull(delegate);
        assertTrue(delegate instanceof ChromeBrowserInitializer.SynchronousStartupDelegateImpl);

        delegate.handleSynchronousStartup();
        verify(mMockInitializer).handleSynchronousStartup();
    }
}
