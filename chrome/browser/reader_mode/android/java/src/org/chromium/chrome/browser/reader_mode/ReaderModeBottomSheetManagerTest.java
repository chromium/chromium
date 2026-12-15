// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.reader_mode;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertSame;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.FeatureList;
import org.chromium.base.FeatureOverrides;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsVisibilityManager;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.theme.ThemeColorProvider;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.web_distiller.core.DistilledPagePrefs;
import org.chromium.components.web_distiller.core.WebDistillerService;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtilsJni;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.WebContents;
import org.chromium.url.GURL;

import java.util.List;
import java.util.concurrent.TimeUnit;

/** Unit tests for {@link ReaderModeBottomSheetManager}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ReaderModeBottomSheetManagerTest {
    private static final String DISTILLED_URL = "chrome-distiller://fdsa/";

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile;
    @Mock private Profile mIncognitoProfile;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private BrowserControlsVisibilityManager mBrowserControlsVisibilityManager;
    @Mock private Tab mTab;
    @Mock private Tab mSecondRegularTab;
    @Mock private Tab mIncognitoTab;
    @Mock private WebContents mWebContents;
    @Mock private NavigationHandle mNavigationHandle;
    @Mock private WebDistillerUrlUtilsJni mWebDistillerUrlUtilsJni;
    @Mock private ReaderModeServiceFactoryJni mReaderModeServiceFactoryJni;
    @Mock private DistilledPagePrefs mDistilledPagePrefs;
    @Mock private DistilledPagePrefs mIncognitoDistilledPagePrefs;
    @Mock private WebDistillerService mWebDistillerService;
    @Mock private WebDistillerService mIncognitoWebDistillerService;
    @Mock private ThemeColorProvider mThemeColorProvider;

    @Captor private ArgumentCaptor<TabObserver> mTabObserverCaptor;

    @Captor
    private ArgumentCaptor<BrowserControlsStateProvider.Observer> mBrowserControlsObserverCaptor;

    @Captor private ArgumentCaptor<ThemeColorProvider.ThemeColorObserver> mThemeColorObserverCaptor;

    @Captor private ArgumentCaptor<ThemeColorProvider.TintObserver> mThemeTintObserverCaptor;

    @Captor private ArgumentCaptor<BottomSheetContent> mBottomSheetContentCaptor;

    private final SettableNullableObservableSupplier<Tab> mActivityTabSupplier =
            ObservableSuppliers.createNullable();
    private ReaderModeBottomSheetManager mManager;
    private Activity mActivity;
    private GURL mGurl;

    @Before
    public void setUp() {
        ReaderModeServiceFactory.resetForTesting();
        ReaderModeBottomSheetManager.setBottomSheetPeekDelayForTesting(0);
        mActivity = Robolectric.buildActivity(Activity.class).create().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mActivityTabSupplier.set(mTab);

        mGurl = new GURL(DISTILLED_URL);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mIncognitoProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mIncognitoProfile.isOffTheRecord()).thenReturn(true);
        when(mTab.getProfile()).thenReturn(mProfile);
        when(mTab.getUrl()).thenReturn(mGurl);
        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mIncognitoTab.getProfile()).thenReturn(mIncognitoProfile);
        when(mIncognitoTab.getUrl()).thenReturn(mGurl);
        when(mIncognitoTab.getWebContents()).thenReturn(mWebContents);
        when(mNavigationHandle.hasCommitted()).thenReturn(true);
        when(mNavigationHandle.isInPrimaryMainFrame()).thenReturn(true);

        ReaderModeServiceFactoryJni.setInstanceForTesting(mReaderModeServiceFactoryJni);
        when(mWebDistillerService.getDistilledPagePrefs()).thenReturn(mDistilledPagePrefs);
        when(mIncognitoWebDistillerService.getDistilledPagePrefs())
                .thenReturn(mIncognitoDistilledPagePrefs);
        when(mReaderModeServiceFactoryJni.getForProfile(mProfile)).thenReturn(mWebDistillerService);
        when(mReaderModeServiceFactoryJni.getForProfile(mIncognitoProfile))
                .thenReturn(mIncognitoWebDistillerService);

        WebDistillerUrlUtilsJni.setInstanceForTesting(mWebDistillerUrlUtilsJni);
        when(mWebDistillerUrlUtilsJni.isDistilledPage(DISTILLED_URL)).thenReturn(true);
    }

    @After
    public void tearDown() {
        if (mManager != null) {
            mManager.destroy();
            mManager = null;
        }
        ReaderModeServiceFactory.resetForTesting();
    }

    private void createManagerAndGetTabObserver() {
        mManager =
                new ReaderModeBottomSheetManager(
                        mActivity,
                        mBottomSheetController,
                        mActivityTabSupplier,
                        mBrowserControlsVisibilityManager,
                        mThemeColorProvider);
        verify(mTab).addObserver(mTabObserverCaptor.capture());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.READER_MODE_DELAY_BOTTOM_SHEET_PEEK)
    public void testDelayBottomSheetPeekOnInitialLoad() {
        ReaderModeBottomSheetManager.setBottomSheetPeekDelayForTesting(2000);
        createManagerAndGetTabObserver();

        // Should not show initially.
        verify(mBottomSheetController, never()).requestShowContent(any(), anyBoolean());

        // Fast forward by 1000ms, should still not show.
        ShadowLooper.idleMainLooper(1000, TimeUnit.MILLISECONDS);
        verify(mBottomSheetController, never()).requestShowContent(any(), anyBoolean());

        // Fast forward by another 1000ms, should show.
        ShadowLooper.idleMainLooper(1000, TimeUnit.MILLISECONDS);
        verify(mBottomSheetController).requestShowContent(any(), anyBoolean());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.READER_MODE_DELAY_BOTTOM_SHEET_PEEK)
    public void testCancelDelayedPeekOnHide() {
        ReaderModeBottomSheetManager.setBottomSheetPeekDelayForTesting(2000);
        createManagerAndGetTabObserver();

        // Trigger hide while the peek is pending.
        mManager.destroy(); // destroy() calls hide() which cancels the task.
        mManager = null;

        // Fast forward past the delay, should not show.
        ShadowLooper.idleMainLooper(2000, TimeUnit.MILLISECONDS);
        verify(mBottomSheetController, never()).requestShowContent(any(), anyBoolean());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.READER_MODE_DELAY_BOTTOM_SHEET_PEEK)
    public void testCancelDelayedPeekOnNewNavigation() {
        ReaderModeBottomSheetManager.setBottomSheetPeekDelayForTesting(2000);
        createManagerAndGetTabObserver();

        // Start a new navigation to a non-distilled page.
        updateUrl("https://www.google.com");
        mTabObserverCaptor
                .getValue()
                .onDidFinishNavigationInPrimaryMainFrame(mTab, mNavigationHandle);

        // Fast forward past the delay, should not show.
        ShadowLooper.idleMainLooper(2000, TimeUnit.MILLISECONDS);
        verify(mBottomSheetController, never()).requestShowContent(any(), anyBoolean());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.READER_MODE_DELAY_BOTTOM_SHEET_PEEK)
    public void testPeekDelayOverrideResetsAfterTest() {
        ReaderModeBottomSheetManager.setBottomSheetPeekDelayForTesting(2000);

        // Run the resetters the test runner runs between tests. This also undoes the
        // BaseRobolectricTestRule feature setup and @EnableFeatures, so redo those here.
        try {
            ResettersForTesting.afterHooksDidExecute();
        } finally {
            ResettersForTesting.beforeHooksWillExecute();
        }
        FeatureList.setDisableNativeForTesting(true);
        FeatureOverrides.enable(ChromeFeatureList.READER_MODE_DELAY_BOTTOM_SHEET_PEEK);

        createManagerAndGetTabObserver();

        // The 1500ms default is back: neither setUp()'s 0 nor this test's 2000 leaked.
        verify(mBottomSheetController, never()).requestShowContent(any(), anyBoolean());
        ShadowLooper.idleMainLooper(1499, TimeUnit.MILLISECONDS);
        verify(mBottomSheetController, never()).requestShowContent(any(), anyBoolean());
        ShadowLooper.idleMainLooper(1, TimeUnit.MILLISECONDS);
        verify(mBottomSheetController).requestShowContent(any(), anyBoolean());
    }

    @Test
    public void testShowOnDistilledPage() {
        createManagerAndGetTabObserver();
        verify(mBottomSheetController).requestShowContent(any(), anyBoolean());
    }

    @Test
    public void testHideOnNonDistilledPage() {
        updateUrl("https://www.google.com");

        createManagerAndGetTabObserver();
        verify(mBottomSheetController, never()).requestShowContent(any(), anyBoolean());
    }

    @Test
    public void testShowOnNavigationToDistilledPage() {
        updateUrl("https://www.google.com");

        createManagerAndGetTabObserver();
        verify(mBottomSheetController, never()).requestShowContent(any(), anyBoolean());

        updateUrl(DISTILLED_URL);
        mTabObserverCaptor
                .getValue()
                .onDidFinishNavigationInPrimaryMainFrame(mTab, mNavigationHandle);
        verify(mBottomSheetController).requestShowContent(any(), anyBoolean());
    }

    @Test
    public void testHideOnNavigationFromDistilledPage() {
        createManagerAndGetTabObserver();
        verify(mBottomSheetController).requestShowContent(any(), anyBoolean());

        updateUrl("https://www.google.com");
        mTabObserverCaptor
                .getValue()
                .onDidFinishNavigationInPrimaryMainFrame(mTab, mNavigationHandle);
        verify(mBottomSheetController).hideContent(any(), anyBoolean());
    }

    @Test
    public void testHideOnTabClosure() {
        createManagerAndGetTabObserver();
        // The sheet is shown on the distilled page.
        verify(mBottomSheetController).requestShowContent(any(), anyBoolean());

        // When the tab is closing, the sheet should be hidden.
        mTabObserverCaptor.getValue().onClosingStateChanged(mTab, true);
        verify(mBottomSheetController).hideContent(any(), anyBoolean());
    }

    @Test
    public void testHideOnNoActiveTab() {
        createManagerAndGetTabObserver();
        // The sheet is shown on the distilled page.
        verify(mBottomSheetController).requestShowContent(any(), anyBoolean());

        // When there's no active tab, the sheet should be hidden.
        mActivityTabSupplier.set(null);
        verify(mBottomSheetController).hideContent(any(), anyBoolean());
    }

    @Test
    public void testBrowserControlsObserverRegistration() {
        createManagerAndGetTabObserver();
        verify(mBrowserControlsVisibilityManager)
                .addObserver(mBrowserControlsObserverCaptor.capture());
    }

    @Test
    public void testShowOnControlsCompletelyShown() {
        updateUrl(DISTILLED_URL);
        createManagerAndGetTabObserver();
        when(mWebDistillerUrlUtilsJni.isDistilledPage(any())).thenReturn(true);
        verify(mBrowserControlsVisibilityManager)
                .addObserver(mBrowserControlsObserverCaptor.capture());
        when(mBrowserControlsVisibilityManager.getBrowserControlHiddenRatio()).thenReturn(0f);
        mBrowserControlsObserverCaptor
                .getValue()
                .onControlsOffsetChanged(0, 0, false, 0, 0, false, false, false);
        // show() is called once on initial distilled page load, and once on scroll up.
        verify(mBottomSheetController, times(2)).requestShowContent(any(), anyBoolean());
    }

    @Test
    public void testHideOnControlsHiddenEnough() {
        updateUrl(DISTILLED_URL);
        createManagerAndGetTabObserver();

        verify(mBrowserControlsVisibilityManager)
                .addObserver(mBrowserControlsObserverCaptor.capture());
        when(mBrowserControlsVisibilityManager.getBrowserControlHiddenRatio()).thenReturn(0.5f);
        mBrowserControlsObserverCaptor
                .getValue()
                .onControlsOffsetChanged(0, 0, false, 0, 0, false, false, false);
        // show() is called once on initial distilled page load, and once on scroll up.
        verify(mBottomSheetController, times(1)).requestShowContent(any(), anyBoolean());
        verify(mBottomSheetController, times(1)).hideContent(any(), anyBoolean());
    }

    @Test
    public void testShowOnScroll_onlyOnDistilledPages() {
        updateUrl("https://www.google.com");
        createManagerAndGetTabObserver();

        verify(mBrowserControlsVisibilityManager)
                .addObserver(mBrowserControlsObserverCaptor.capture());
        when(mBrowserControlsVisibilityManager.getBrowserControlHiddenRatio()).thenReturn(1f);
        mBrowserControlsObserverCaptor
                .getValue()
                .onControlsOffsetChanged(0, 0, false, 0, 0, false, false, false);
        verify(mBottomSheetController, times(0)).requestShowContent(any(), anyBoolean());
    }

    @Test
    public void testObserversRemovedOnTabChange() {
        createManagerAndGetTabObserver();
        verify(mTab).addObserver(any());

        mActivityTabSupplier.set(null);
        verify(mTab).removeObserver(any());
    }

    @Test
    public void testObserversRemovedOnDestroy() {
        createManagerAndGetTabObserver();
        verify(mTab).addObserver(any());

        mManager.destroy();
        assertFalse(mActivityTabSupplier.hasObservers());
        verify(mTab).removeObserver(any());
        verify(mBrowserControlsVisibilityManager).removeObserver(any());
        mManager = null;
    }

    @Test
    public void testShowOnScroll_CurrentContentIsCobrowse_DoesNotShow() {
        // Setup: Currently showing content is COBROWSE.
        BottomSheetContent mockCobrowseContent = mock(BottomSheetContent.class);
        when(mockCobrowseContent.getPriority())
                .thenReturn(BottomSheetContent.ContentPriority.COBROWSE);
        when(mBottomSheetController.getCurrentSheetContent()).thenReturn(mockCobrowseContent);

        updateUrl(DISTILLED_URL);
        createManagerAndGetTabObserver();

        // The first show is on initial load (isShowOnScroll = false), which should still be
        // attempted.
        verify(mBottomSheetController, times(1)).requestShowContent(any(), anyBoolean());

        // Now trigger scroll up (isShowOnScroll = true).
        verify(mBrowserControlsVisibilityManager)
                .addObserver(mBrowserControlsObserverCaptor.capture());
        when(mBrowserControlsVisibilityManager.getBrowserControlHiddenRatio()).thenReturn(0f);
        mBrowserControlsObserverCaptor
                .getValue()
                .onControlsOffsetChanged(0, 0, false, 0, 0, false, false, false);

        // Since it's on scroll up and current content is COBROWSE, show() should return early.
        // So requestShowContent should still have been called only once (the initial load one).
        verify(mBottomSheetController, times(1)).requestShowContent(any(), anyBoolean());
    }

    @Test
    public void testShowOnScroll_CurrentContentIsNotCobrowse_Shows() {
        // Setup: Currently showing content is NOT COBROWSE (e.g. low priority).
        BottomSheetContent mockOtherContent = mock(BottomSheetContent.class);
        when(mockOtherContent.getPriority()).thenReturn(BottomSheetContent.ContentPriority.LOW);
        when(mBottomSheetController.getCurrentSheetContent()).thenReturn(mockOtherContent);

        updateUrl(DISTILLED_URL);
        createManagerAndGetTabObserver();

        // Initial load show (times = 1)
        verify(mBottomSheetController, times(1)).requestShowContent(any(), anyBoolean());

        // Trigger scroll up (isShowOnScroll = true).
        verify(mBrowserControlsVisibilityManager)
                .addObserver(mBrowserControlsObserverCaptor.capture());
        when(mBrowserControlsVisibilityManager.getBrowserControlHiddenRatio()).thenReturn(0f);
        mBrowserControlsObserverCaptor
                .getValue()
                .onControlsOffsetChanged(0, 0, false, 0, 0, false, false, false);

        // Since it's not COBROWSE, requestShowContent should be called again (times = 2).
        verify(mBottomSheetController, times(2)).requestShowContent(any(), anyBoolean());
    }

    @Test
    public void testCoordinatorDestroyedAndObserversRemovedOnDestroy() {
        createManagerAndGetTabObserver();
        verify(mThemeColorProvider).addThemeColorObserver(mThemeColorObserverCaptor.capture());
        verify(mThemeColorProvider).addTintObserver(mThemeTintObserverCaptor.capture());

        mManager.destroy();
        mManager = null;

        verify(mThemeColorProvider).removeThemeColorObserver(mThemeColorObserverCaptor.getValue());
        verify(mThemeColorProvider).removeTintObserver(mThemeTintObserverCaptor.getValue());
    }

    @Test
    public void testRecreatesCoordinatorAcrossRegularAndIncognitoTabSwitches() {
        createManagerAndGetTabObserver();
        verify(mThemeColorProvider, times(1)).addThemeColorObserver(any());
        verify(mThemeColorProvider, times(1)).addTintObserver(any());

        // Switching to another regular tab with the same profile reuses the coordinator.
        when(mSecondRegularTab.getProfile()).thenReturn(mProfile);
        when(mSecondRegularTab.getUrl()).thenReturn(mGurl);
        when(mSecondRegularTab.getWebContents()).thenReturn(mWebContents);
        mActivityTabSupplier.set(mSecondRegularTab);
        verify(mThemeColorProvider, times(1)).addThemeColorObserver(any());
        verify(mThemeColorProvider, never()).removeThemeColorObserver(any());

        // Switching to an Incognito tab destroys the regular coordinator and creates an OTR one.
        mActivityTabSupplier.set(mIncognitoTab);
        verify(mThemeColorProvider, times(1)).removeThemeColorObserver(any());
        verify(mThemeColorProvider, times(1)).removeTintObserver(any());
        verify(mThemeColorProvider, times(2)).addThemeColorObserver(any());
        verify(mThemeColorProvider, times(2)).addTintObserver(any());
        verify(mReaderModeServiceFactoryJni).getForProfile(mIncognitoProfile);
        verify(mIncognitoDistilledPagePrefs).getTheme();

        verify(mBottomSheetController, times(3))
                .requestShowContent(mBottomSheetContentCaptor.capture(), anyBoolean());
        List<BottomSheetContent> contents = mBottomSheetContentCaptor.getAllValues();
        assertSame(contents.get(0), contents.get(1));
        assertNotSame(contents.get(0), contents.get(2));
        verify(mBottomSheetController).hideContent(eq(contents.get(0)), anyBoolean());
    }

    @Test
    public void testDestroysCoordinatorWhenLastTabClosed() {
        mActivityTabSupplier.set(mIncognitoTab);
        mManager =
                new ReaderModeBottomSheetManager(
                        mActivity,
                        mBottomSheetController,
                        mActivityTabSupplier,
                        mBrowserControlsVisibilityManager,
                        mThemeColorProvider);
        verify(mThemeColorProvider).addThemeColorObserver(mThemeColorObserverCaptor.capture());
        verify(mThemeColorProvider).addTintObserver(mThemeTintObserverCaptor.capture());

        // Closing the last tab sets the active tab to null and must tear down the coordinator.
        mActivityTabSupplier.set(null);
        verify(mThemeColorProvider).removeThemeColorObserver(mThemeColorObserverCaptor.getValue());
        verify(mThemeColorProvider).removeTintObserver(mThemeTintObserverCaptor.getValue());
    }

    private void updateUrl(String url) {
        mGurl = new GURL(url);
        when(mTab.getUrl()).thenReturn(mGurl);
    }
}
