// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.same;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.os.Looper;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;
import org.robolectric.shadows.ShadowSystemClock;

import org.chromium.base.Callback;
import org.chromium.base.CommandLine;
import org.chromium.base.DeviceInfo;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProviderSupplier;
import org.chromium.chrome.browser.device.DeviceClassManager;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.pdf.PdfInfo;
import org.chromium.chrome.browser.price_tracking.PriceTrackingFeatures;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.TabStateBrowserControlsVisibilityDelegate.NavigationType;
import org.chromium.chrome.browser.tabmodel.TabModelType;
import org.chromium.chrome.browser.ui.native_page.NativePage;
import org.chromium.components.browser_ui.util.BrowserControlsVisibilityDelegate;
import org.chromium.components.browser_ui.util.ComposedBrowserControlsVisibilityDelegate;
import org.chromium.components.embedder_support.contextmenu.ContextMenuPopulatorFactory;
import org.chromium.components.external_intents.ExternalNavigationHandler;
import org.chromium.components.security_state.ConnectionSecurityLevel;
import org.chromium.components.security_state.SecurityStateModel;
import org.chromium.components.security_state.SecurityStateModelJni;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtils;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtilsJni;
import org.chromium.content_public.browser.ImeAdapter;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.content_public.browser.test.util.NavigationHandleTestBuilder;
import org.chromium.ui.accessibility.AccessibilityStateTestHelper;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;
import org.chromium.url.Origin;

import java.time.Duration;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;
import java.util.function.Function;

/** Tests for {@link TabStateBrowserControlsVisibilityDelegate}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {ShadowSystemClock.class})
@DisableFeatures(ChromeFeatureList.ANDROID_SETTINGS_URL)
public class TabStateBrowserControlsVisibilityDelegateTest {
    // Arbitrary pixel height for the mocked BrowserControlsStateProvider. The code under test only
    // compares it with other provider values, so it does not need to match a resource.
    private static final int TOP_CONTROLS_HEIGHT_PX = 56;
    private static final int HIDDEN_TOP_CONTROLS_OFFSET = -TOP_CONTROLS_HEIGHT_PX;
    private static final int BOTTOM_CONTROLS_HEIGHT_PX = 56;
    private static final int HIDDEN_BOTTOM_CONTROLS_OFFSET = BOTTOM_CONTROLS_HEIGHT_PX;
    private static final int FALLBACK_SHOW_AFTER_MS = 1500;
    private static final String MINIMIZATION_WITH_FALLBACK_PARAM =
            ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION
                    + ":fallback_show_after_ms/"
                    + FALLBACK_SHOW_AFTER_MS;
    private static final String NAVIGATION_TYPE_HISTOGRAM =
            "Android.SameOriginMinimization.NavigationType";
    private static final String POST_NAV_TIME_TO_BACK_HISTOGRAM =
            "Android.SameOriginMinimization.PostNavTimeToBack";
    private static final String POST_NAV_TIME_TO_APP_BACKGROUNDED_HISTOGRAM =
            "Android.SameOriginMinimization.PostNavTimeToAppBackgrounded";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private TabImpl mTabImpl;

    @Mock(extraInterfaces = {WebContentsObserver.Observable.class})
    private WebContents mWebContents;

    @Mock(extraInterfaces = {WebContentsObserver.Observable.class})
    private WebContents mOtherWebContents;

    @Mock private Profile mProfile;
    @Mock private NavigationHandle mNavigationHandle1;
    @Mock private NavigationHandle mNavigationHandle2;
    @Mock private NavigationHandle mNavigationHandle3;
    @Mock private SecurityStateModel.Natives mSecurityStateModelNatives;
    @Mock private BrowserControlsStateProvider mBrowserControlsStateProvider;
    @Mock private BrowserControlsStateProvider mOtherBrowserControlsStateProvider;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private WindowAndroid mOtherWindowAndroid;
    @Mock private TabBrowserControlsConstraintsHelper.Natives mConstraintsHelperJniMock;
    @Mock private TabDelegateFactory mTabDelegateFactory;
    @Mock private WebDistillerUrlUtils.Natives mWebDistillerUrlUtilsNatives;

    @Captor private ArgumentCaptor<TabObserver> mTabObserverCaptor;

    private MockTab mTab;
    private boolean mIsTabHidden;
    private boolean mIsDetachedFromActivity;
    private WebContentsObserver mWebContentsObserver;

    // Held here because UnownedUserDataHost keeps only weak references to its data.
    private MonotonicObservableSupplier<BrowserControlsStateProvider> mProviderSupplier;
    private MonotonicObservableSupplier<BrowserControlsStateProvider> mOtherProviderSupplier;

    @Before
    public void setup() {
        SecurityStateModelJni.setInstanceForTesting(mSecurityStateModelNatives);
        TabBrowserControlsConstraintsHelperJni.setInstanceForTesting(mConstraintsHelperJniMock);
        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(false);
        lenient()
                .when(mBrowserControlsStateProvider.getControlsPosition())
                .thenReturn(ControlsPosition.TOP);
        lenient()
                .when(mBrowserControlsStateProvider.getTopControlsHeight())
                .thenReturn(TOP_CONTROLS_HEIGHT_PX);
    }

    private TabStateBrowserControlsVisibilityDelegate createDelegateForTabImpl() {
        when(mTabImpl.getUserDataHost()).thenReturn(new UserDataHost());
        return TabStateBrowserControlsVisibilityDelegate.from(mTabImpl);
    }

    private static MonotonicObservableSupplier<BrowserControlsStateProvider> attachProvider(
            WindowAndroid window, BrowserControlsStateProvider provider) {
        UnownedUserDataHost host = new UnownedUserDataHost();
        lenient().when(window.getUnownedUserDataHost()).thenReturn(host);
        when(window.getOcclusionSupplier()).thenReturn(ObservableSuppliers.alwaysFalse());
        MonotonicObservableSupplier<BrowserControlsStateProvider> supplier =
                ObservableSuppliers.createMonotonic(provider);
        BrowserControlsStateProviderSupplier.attach(host, supplier);
        return supplier;
    }

    @Test
    public void testAbortedNavigationFinishesAfterNewerNavigationStarts() {
        // Inspired by https://crbug.com/40064686. Navigation 2 is aborted after navigation 3 has
        // already started, so the lock must be held until navigation 3 finishes too.
        GURL blueGurl = JUnitTestGURLs.BLUE_1;
        GURL redGurl = JUnitTestGURLs.RED_1;
        when(mTabImpl.getUrl()).thenReturn(blueGurl);

        when(mNavigationHandle1.getNavigationId()).thenReturn(1L);
        when(mNavigationHandle1.getUrl()).thenReturn(blueGurl);
        when(mNavigationHandle2.getNavigationId()).thenReturn(2L);
        when(mNavigationHandle2.getUrl()).thenReturn(blueGurl);
        when(mNavigationHandle3.getNavigationId()).thenReturn(3L);
        when(mNavigationHandle3.getUrl()).thenReturn(redGurl);

        TabStateBrowserControlsVisibilityDelegate controlsVisibilityDelegate =
                createDelegateForTabImpl();
        verify(mTabImpl).addObserver(mTabObserverCaptor.capture());
        TabObserver tabObserver = mTabObserverCaptor.getValue();

        // Set this after constructor to dodge the ImeAdapter#fromWebContents().
        when(mTabImpl.getWebContents()).thenReturn(mWebContents);

        assertEquals(
                BrowserControlsState.BOTH,
                controlsVisibilityDelegate.calculateVisibilityConstraints());

        tabObserver.onDidStartNavigationInPrimaryMainFrame(mTabImpl, mNavigationHandle1);
        tabObserver.onDidFinishNavigationInPrimaryMainFrame(mTabImpl, mNavigationHandle1);
        tabObserver.onDidStartNavigationInPrimaryMainFrame(mTabImpl, mNavigationHandle2);
        tabObserver.onDidStartNavigationInPrimaryMainFrame(mTabImpl, mNavigationHandle3);

        // Navigation 2 finishes (aborted) while navigation 3 is still in flight.
        tabObserver.onDidFinishNavigationInPrimaryMainFrame(mTabImpl, mNavigationHandle2);
        ShadowSystemClock.advanceBy(3, TimeUnit.SECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(
                BrowserControlsState.SHOWN,
                controlsVisibilityDelegate.calculateVisibilityConstraints());

        tabObserver.onDidFinishNavigationInPrimaryMainFrame(mTabImpl, mNavigationHandle3);
        assertEquals(
                BrowserControlsState.SHOWN,
                controlsVisibilityDelegate.calculateVisibilityConstraints());

        ShadowSystemClock.advanceBy(3, TimeUnit.SECONDS);
        ShadowLooper.runUiThreadTasks();

        assertEquals(
                BrowserControlsState.BOTH,
                controlsVisibilityDelegate.calculateVisibilityConstraints());
    }

    @Test
    public void sameDocumentNavigationsIgnored() {
        when(mTabImpl.getUrl()).thenReturn(JUnitTestGURLs.BLUE_1);
        lenient().when(mNavigationHandle1.getNavigationId()).thenReturn(1L);
        lenient().when(mNavigationHandle1.getUrl()).thenReturn(JUnitTestGURLs.BLUE_1);
        when(mNavigationHandle1.isSameDocument()).thenReturn(true);

        TabStateBrowserControlsVisibilityDelegate controlsVisibilityDelegate =
                createDelegateForTabImpl();
        verify(mTabImpl).addObserver(mTabObserverCaptor.capture());
        TabObserver tabObserver = mTabObserverCaptor.getValue();

        // Set this after constructor to dodge the ImeAdapter#fromWebContents().
        when(mTabImpl.getWebContents()).thenReturn(mWebContents);

        assertEquals(
                BrowserControlsState.BOTH,
                controlsVisibilityDelegate.calculateVisibilityConstraints());

        tabObserver.onDidStartNavigationInPrimaryMainFrame(mTabImpl, mNavigationHandle1);

        assertEquals(
                BrowserControlsState.BOTH,
                controlsVisibilityDelegate.calculateVisibilityConstraints());

        tabObserver.onDidFinishNavigationInPrimaryMainFrame(mTabImpl, mNavigationHandle1);

        assertEquals(
                BrowserControlsState.BOTH,
                controlsVisibilityDelegate.calculateVisibilityConstraints());
    }

    @Test
    public void testInterleavedSlowNavigations() {
        // Inspired by https://crbug.com/379652406
        GURL blueGurl = JUnitTestGURLs.BLUE_1;
        GURL redGurl = JUnitTestGURLs.RED_1;
        when(mTabImpl.getUrl()).thenReturn(blueGurl);

        when(mNavigationHandle1.getNavigationId()).thenReturn(1L);
        when(mNavigationHandle1.getUrl()).thenReturn(blueGurl);
        when(mNavigationHandle2.getNavigationId()).thenReturn(2L);
        when(mNavigationHandle2.getUrl()).thenReturn(redGurl);

        TabStateBrowserControlsVisibilityDelegate controlsVisibilityDelegate =
                createDelegateForTabImpl();
        verify(mTabImpl).addObserver(mTabObserverCaptor.capture());
        TabObserver tabObserver = mTabObserverCaptor.getValue();

        // Set this after constructor to dodge the ImeAdapter#fromWebContents().
        when(mTabImpl.getWebContents()).thenReturn(mWebContents);

        assertEquals(
                BrowserControlsState.BOTH,
                controlsVisibilityDelegate.calculateVisibilityConstraints());

        // Start navigation 1.
        tabObserver.onDidStartNavigationInPrimaryMainFrame(mTabImpl, mNavigationHandle1);

        // Start navigation 2 before navigation 1 finishes.
        tabObserver.onDidStartNavigationInPrimaryMainFrame(mTabImpl, mNavigationHandle2);

        // Finish navigation 1.
        tabObserver.onDidFinishNavigationInPrimaryMainFrame(mTabImpl, mNavigationHandle1);

        // Wait for 3 seconds, giving the timers a chance to run.
        ShadowSystemClock.advanceBy(3, TimeUnit.SECONDS);
        ShadowLooper.runUiThreadTasks();

        // Should still be locked as navigation is outstanding.
        assertEquals(
                BrowserControlsState.SHOWN,
                controlsVisibilityDelegate.calculateVisibilityConstraints());

        // Now finish navigation 2 and wait 3 seconds, should unlock.
        tabObserver.onDidFinishNavigationInPrimaryMainFrame(mTabImpl, mNavigationHandle2);
        ShadowSystemClock.advanceBy(3, TimeUnit.SECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(
                BrowserControlsState.BOTH,
                controlsVisibilityDelegate.calculateVisibilityConstraints());
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.BROWSER_CONTROLS_LOCKOUT_DURATION + ":fullscreen_load_delay_ms/1500")
    public void testFullscreenLoadDelay_customDuration() {
        assertEquals(1500, TabStateBrowserControlsVisibilityDelegate.getLoadDelayMs());

        GURL blueGurl = JUnitTestGURLs.BLUE_1;
        when(mTabImpl.getUrl()).thenReturn(blueGurl);
        when(mNavigationHandle1.getNavigationId()).thenReturn(1L);
        when(mNavigationHandle1.getUrl()).thenReturn(blueGurl);
        when(mNavigationHandle1.isSameDocument()).thenReturn(false);

        TabStateBrowserControlsVisibilityDelegate controlsVisibilityDelegate =
                createDelegateForTabImpl();
        verify(mTabImpl).addObserver(mTabObserverCaptor.capture());
        TabObserver tabObserver = mTabObserverCaptor.getValue();

        when(mTabImpl.getWebContents()).thenReturn(mWebContents);

        assertEquals(
                BrowserControlsState.BOTH,
                controlsVisibilityDelegate.calculateVisibilityConstraints());

        tabObserver.onDidStartNavigationInPrimaryMainFrame(mTabImpl, mNavigationHandle1);
        tabObserver.onDidFinishNavigationInPrimaryMainFrame(mTabImpl, mNavigationHandle1);

        assertEquals(
                BrowserControlsState.SHOWN,
                controlsVisibilityDelegate.calculateVisibilityConstraints());

        ShadowSystemClock.advanceBy(1000, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();

        assertEquals(
                BrowserControlsState.SHOWN,
                controlsVisibilityDelegate.calculateVisibilityConstraints());

        ShadowSystemClock.advanceBy(500, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();

        assertEquals(
                BrowserControlsState.BOTH,
                controlsVisibilityDelegate.calculateVisibilityConstraints());
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.BROWSER_CONTROLS_LOCKOUT_DURATION + ":fullscreen_load_delay_ms/500")
    public void testFullscreenLoadDelay_belowSecurityMinClamped() {
        assertEquals(1000, TabStateBrowserControlsVisibilityDelegate.getLoadDelayMs());

        GURL blueGurl = JUnitTestGURLs.BLUE_1;
        when(mTabImpl.getUrl()).thenReturn(blueGurl);
        when(mNavigationHandle1.getNavigationId()).thenReturn(1L);
        when(mNavigationHandle1.getUrl()).thenReturn(blueGurl);
        when(mNavigationHandle1.isSameDocument()).thenReturn(false);

        TabStateBrowserControlsVisibilityDelegate controlsVisibilityDelegate =
                createDelegateForTabImpl();
        verify(mTabImpl).addObserver(mTabObserverCaptor.capture());
        TabObserver tabObserver = mTabObserverCaptor.getValue();

        when(mTabImpl.getWebContents()).thenReturn(mWebContents);

        assertEquals(
                BrowserControlsState.BOTH,
                controlsVisibilityDelegate.calculateVisibilityConstraints());

        tabObserver.onDidStartNavigationInPrimaryMainFrame(mTabImpl, mNavigationHandle1);
        tabObserver.onDidFinishNavigationInPrimaryMainFrame(mTabImpl, mNavigationHandle1);

        assertEquals(
                BrowserControlsState.SHOWN,
                controlsVisibilityDelegate.calculateVisibilityConstraints());

        ShadowSystemClock.advanceBy(500, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();

        assertEquals(
                BrowserControlsState.SHOWN,
                controlsVisibilityDelegate.calculateVisibilityConstraints());

        ShadowSystemClock.advanceBy(500, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();

        assertEquals(
                BrowserControlsState.BOTH,
                controlsVisibilityDelegate.calculateVisibilityConstraints());
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.BROWSER_CONTROLS_LOCKOUT_DURATION + ":fullscreen_load_delay_ms/5000")
    public void testFullscreenLoadDelay_aboveSecurityMaxClamped() {
        assertEquals(3000, TabStateBrowserControlsVisibilityDelegate.getLoadDelayMs());

        GURL blueGurl = JUnitTestGURLs.BLUE_1;
        when(mTabImpl.getUrl()).thenReturn(blueGurl);
        when(mNavigationHandle1.getNavigationId()).thenReturn(1L);
        when(mNavigationHandle1.getUrl()).thenReturn(blueGurl);
        when(mNavigationHandle1.isSameDocument()).thenReturn(false);

        TabStateBrowserControlsVisibilityDelegate controlsVisibilityDelegate =
                createDelegateForTabImpl();
        verify(mTabImpl).addObserver(mTabObserverCaptor.capture());
        TabObserver tabObserver = mTabObserverCaptor.getValue();

        when(mTabImpl.getWebContents()).thenReturn(mWebContents);

        assertEquals(
                BrowserControlsState.BOTH,
                controlsVisibilityDelegate.calculateVisibilityConstraints());

        tabObserver.onDidStartNavigationInPrimaryMainFrame(mTabImpl, mNavigationHandle1);
        tabObserver.onDidFinishNavigationInPrimaryMainFrame(mTabImpl, mNavigationHandle1);

        assertEquals(
                BrowserControlsState.SHOWN,
                controlsVisibilityDelegate.calculateVisibilityConstraints());

        ShadowSystemClock.advanceBy(2500, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();

        assertEquals(
                BrowserControlsState.SHOWN,
                controlsVisibilityDelegate.calculateVisibilityConstraints());

        ShadowSystemClock.advanceBy(500, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();

        assertEquals(
                BrowserControlsState.BOTH,
                controlsVisibilityDelegate.calculateVisibilityConstraints());
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.BROWSER_CONTROLS_LOCKOUT_DURATION + ":fullscreen_load_delay_ms/1500")
    public void testFullscreenLoadDelay_disabledLoadingCheckReturnsZero() {
        TabStateBrowserControlsVisibilityDelegate.disablePageLoadDelayForTests();
        assertEquals(0, TabStateBrowserControlsVisibilityDelegate.getLoadDelayMs());
    }

    @Test
    public void testHiddenDuringNavigationKeepsLock() {
        // Inspired by https://crbug.com/567765567
        when(mTabImpl.getUrl()).thenReturn(JUnitTestGURLs.BLUE_1);
        when(mNavigationHandle1.getNavigationId()).thenReturn(1L);
        when(mNavigationHandle1.getUrl()).thenReturn(JUnitTestGURLs.BLUE_1);

        TabStateBrowserControlsVisibilityDelegate controlsVisibilityDelegate =
                createDelegateForTabImpl();
        verify(mTabImpl).addObserver(mTabObserverCaptor.capture());
        TabObserver tabObserver = mTabObserverCaptor.getValue();

        // Set this after constructor to dodge the ImeAdapter#fromWebContents().
        when(mTabImpl.getWebContents()).thenReturn(mWebContents);

        tabObserver.onDidStartNavigationInPrimaryMainFrame(mTabImpl, mNavigationHandle1);
        assertEquals(
                BrowserControlsState.SHOWN,
                controlsVisibilityDelegate.calculateVisibilityConstraints());

        // Background and foreground the tab while the navigation is still in flight.
        tabObserver.onHidden(mTabImpl, TabHidingType.ACTIVITY_HIDDEN);
        tabObserver.onShown(mTabImpl, TabSelectionType.FROM_USER);
        ShadowSystemClock.advanceBy(3, TimeUnit.SECONDS);
        ShadowLooper.runUiThreadTasks();

        // Should still be locked as the navigation is outstanding.
        assertEquals(
                BrowserControlsState.SHOWN,
                controlsVisibilityDelegate.calculateVisibilityConstraints());

        // Finishing the navigation unlocks after the usual delay.
        tabObserver.onDidFinishNavigationInPrimaryMainFrame(mTabImpl, mNavigationHandle1);
        assertEquals(
                BrowserControlsState.SHOWN,
                controlsVisibilityDelegate.calculateVisibilityConstraints());
        ShadowSystemClock.advanceBy(3, TimeUnit.SECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(
                BrowserControlsState.BOTH,
                controlsVisibilityDelegate.calculateVisibilityConstraints());
    }

    @Test
    public void testHiddenAfterNavigationReleasesLock() {
        when(mTabImpl.getUrl()).thenReturn(JUnitTestGURLs.BLUE_1);
        when(mNavigationHandle1.getNavigationId()).thenReturn(1L);
        when(mNavigationHandle1.getUrl()).thenReturn(JUnitTestGURLs.BLUE_1);

        TabStateBrowserControlsVisibilityDelegate controlsVisibilityDelegate =
                createDelegateForTabImpl();
        verify(mTabImpl).addObserver(mTabObserverCaptor.capture());
        TabObserver tabObserver = mTabObserverCaptor.getValue();

        // Set this after constructor to dodge the ImeAdapter#fromWebContents().
        when(mTabImpl.getWebContents()).thenReturn(mWebContents);

        tabObserver.onDidStartNavigationInPrimaryMainFrame(mTabImpl, mNavigationHandle1);
        tabObserver.onDidFinishNavigationInPrimaryMainFrame(mTabImpl, mNavigationHandle1);
        assertEquals(
                BrowserControlsState.SHOWN,
                controlsVisibilityDelegate.calculateVisibilityConstraints());

        // With no navigation outstanding, hiding the tab releases the lock immediately.
        tabObserver.onHidden(mTabImpl, TabHidingType.ACTIVITY_HIDDEN);
        assertEquals(
                BrowserControlsState.BOTH,
                controlsVisibilityDelegate.calculateVisibilityConstraints());
    }

    /**
     * Lightweight {@link TabDelegateFactory} for reparenting tests that composes {@link
     * TabStateBrowserControlsVisibilityDelegate#from(Tab)} with caller-supplied activity delegates.
     */
    private static class FakeTabDelegateFactory implements TabDelegateFactory {
        private final boolean mIsTabInBrowser;
        private final BrowserControlsVisibilityDelegate[] mExtraDelegates;

        FakeTabDelegateFactory(
                boolean isTabInBrowser, BrowserControlsVisibilityDelegate... extraDelegates) {
            mIsTabInBrowser = isTabInBrowser;
            mExtraDelegates = extraDelegates;
        }

        @Override
        public BrowserControlsVisibilityDelegate createBrowserControlsVisibilityDelegate(Tab tab) {
            ComposedBrowserControlsVisibilityDelegate composed =
                    new ComposedBrowserControlsVisibilityDelegate(
                            TabStateBrowserControlsVisibilityDelegate.from(tab));
            for (BrowserControlsVisibilityDelegate extra : mExtraDelegates) {
                composed.addDelegate(extra);
            }
            return composed;
        }

        @Override
        public TabWebContentsDelegateAndroid createWebContentsDelegate(Tab tab) {
            return mock(TabWebContentsDelegateAndroid.class);
        }

        @Override
        public ExternalNavigationHandler createExternalNavigationHandler(Tab tab) {
            return null;
        }

        @Override
        public ContextMenuPopulatorFactory createContextMenuPopulatorFactory(Tab tab) {
            return mock(ContextMenuPopulatorFactory.class);
        }

        @Override
        public NativePage createNativePage(
                String url, NativePage candidatePage, Tab tab, PdfInfo pdfInfo) {
            return null;
        }

        @Override
        public int getTabModelType() {
            return TabModelType.STANDARD;
        }

        @Override
        public boolean isCustomTab() {
            return !mIsTabInBrowser;
        }

        @Override
        public boolean isTabInPwa() {
            return false;
        }

        @Override
        public boolean isTabInBrowser() {
            return mIsTabInBrowser;
        }

        @Override
        public boolean isTabInPopup() {
            return false;
        }
    }

    private MockTab createMockTab() {
        mIsTabHidden = false;
        mIsDetachedFromActivity = false;
        return new MockTab(1, mProfile) {
            @Override
            public boolean isHidden() {
                return mIsTabHidden;
            }

            @Override
            public boolean isDetachedFromActivity() {
                return mIsDetachedFromActivity;
            }

            @Override
            public void updateAttachment(
                    WindowAndroid window, TabDelegateFactory tabDelegateFactory) {
                mIsDetachedFromActivity = window == null;
                super.updateAttachment(window, tabDelegateFactory);
            }

            @Override
            public void show(@TabSelectionType int type) {
                mIsTabHidden = false;
                for (TabObserver observer : mObservers) {
                    observer.onShown(this, type);
                }
            }

            @Override
            public void willShowBrowserControls() {
                boolean hasViewTransitionOptIn = getWebContents().hasViewTransitionOptIn();
                for (TabObserver observer : mObservers) {
                    observer.onWillShowBrowserControls(this, hasViewTransitionOptIn);
                }
            }
        };
    }

    private void initTabWebContentsObserver(MockTab tab, WebContents webContents) {
        TabWebContentsObserver tabWebContentsObserver = TabWebContentsObserver.from(tab);
        tabWebContentsObserver.initWebContents(webContents);
        mWebContentsObserver = tabWebContentsObserver.getWebContentsObserverForTesting();
    }

    /**
     * Test helper: initializes {@link #mTab} with a fake Custom Tab {@link TabDelegateFactory} and
     * {@link TabBrowserControlsConstraintsHelper} for reparenting tests.
     */
    private ImeAdapter setupReparentableCustomTab(
            boolean shouldEnableUrlBarHiding,
            BrowserControlsVisibilityDelegate browserStateVisibilityDelegate) {
        TabDelegateFactory factory =
                shouldEnableUrlBarHiding
                        ? new FakeTabDelegateFactory(
                                /* isTabInBrowser= */ false, browserStateVisibilityDelegate)
                        : new FakeTabDelegateFactory(
                                /* isTabInBrowser= */ false,
                                new BrowserControlsVisibilityDelegate(BrowserControlsState.SHOWN),
                                browserStateVisibilityDelegate);

        TabImplJni.setInstanceForTesting(mock(TabImpl.Natives.class));
        when(mWindowAndroid.getOcclusionSupplier()).thenReturn(ObservableSuppliers.alwaysFalse());
        when(mOtherWindowAndroid.getOcclusionSupplier())
                .thenReturn(ObservableSuppliers.alwaysFalse());

        ImeAdapter imeAdapter = stubWebContentsImeAdapter(mWebContents);
        when(mWebContents.getVisibleUrl()).thenReturn(JUnitTestGURLs.BLUE_1);

        mTab = createMockTab();
        mTab.setIsTabInBrowser(false);
        TabHelpers.initTabHelpers(mTab, /* parentTab= */ null);
        InterceptNavigationDelegateTabHelper.getFromTab(mTab).destroy();
        mTab.setWebContentsOverrideForTesting(mWebContents);
        mTab.updateAttachment(mWindowAndroid, factory);
        mTab.setIsInitialized(true);

        initTabWebContentsObserver(mTab, mWebContents);

        ShadowLooper.idleMainLooper();
        clearInvocations(mConstraintsHelperJniMock);
        return imeAdapter;
    }

    /**
     * Test helper: stubs {@link WebContents#getOrSetUserData} so {@link ImeAdapter#fromWebContents}
     * returns a stable mock for verifying IME observer registration and detachment.
     */
    private static ImeAdapter stubWebContentsImeAdapter(WebContents webContents) {
        AtomicReference<ImeAdapter> imeAdapterRef = new AtomicReference<>();
        doAnswer(
                        invocation -> {
                            Class<?> key = invocation.getArgument(0);
                            if (ImeAdapter.class.isAssignableFrom(key)) {
                                ImeAdapter adapter = imeAdapterRef.get();
                                if (adapter == null) {
                                    adapter = (ImeAdapter) mock(key);
                                    imeAdapterRef.set(adapter);
                                }
                                return adapter;
                            }
                            return mock(key);
                        })
                .when(webContents)
                .getOrSetUserData(any(), any());
        return ImeAdapter.fromWebContents(webContents);
    }

    /**
     * Test helper: detaches {@link #mTab} and re-attaches it with a fresh tabbed-mode {@link
     * FakeTabDelegateFactory}, returning the new activity's visibility delegate.
     */
    private BrowserControlsVisibilityDelegate reparentToChrome(WindowAndroid windowAndroid) {
        mTab.updateAttachment(/* window= */ null, /* tabDelegateFactory= */ null);
        BrowserControlsVisibilityDelegate appVisibilityDelegate =
                new BrowserControlsVisibilityDelegate(BrowserControlsState.BOTH);
        mTab.setIsTabInBrowser(true);
        mTab.updateAttachment(
                windowAndroid,
                new FakeTabDelegateFactory(/* isTabInBrowser= */ true, appVisibilityDelegate));
        ShadowLooper.idleMainLooper();
        return appVisibilityDelegate;
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BROWSER_CONTROLS_HIDING_TOKEN)
    public void testReparentCustomTabToChrome_UrlBarHidingDisabled_HidingTokenEnabled_KeepsLock() {
        setupReparentableCustomTab(
                /* shouldEnableUrlBarHiding= */ false,
                new BrowserControlsVisibilityDelegate(BrowserControlsState.BOTH));
        assertEquals(
                BrowserControlsState.SHOWN,
                TabBrowserControlsConstraintsHelper.getConstraints(mTab));

        NavigationHandle navigation = startNavigation(JUnitTestGURLs.RED_1, /* navigationId= */ 1L);
        assertEquals(
                BrowserControlsState.SHOWN,
                TabBrowserControlsConstraintsHelper.getConstraints(mTab));

        // Reparent Custom Tab -> ChromeTabbedActivity while cross-origin navigation is pending.
        reparentToChrome(mOtherWindowAndroid);
        assertEquals(
                BrowserControlsState.SHOWN,
                TabBrowserControlsConstraintsHelper.getConstraints(mTab));

        // Lock must persist past 3s and across tab hide/show while the navigation is in flight.
        ShadowSystemClock.advanceBy(
                TabStateBrowserControlsVisibilityDelegate.getLoadDelayMs() + 1000,
                TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(
                BrowserControlsState.SHOWN,
                TabBrowserControlsConstraintsHelper.getConstraints(mTab));

        hideTab(TabHidingType.ACTIVITY_HIDDEN);
        mTab.show(TabSelectionType.FROM_USER);
        ShadowLooper.runUiThreadTasks();
        assertEquals(
                BrowserControlsState.SHOWN,
                TabBrowserControlsConstraintsHelper.getConstraints(mTab));

        finishNavigation(navigation, JUnitTestGURLs.RED_1, /* isSameOrigin= */ false);
        assertPostLoadLockExpiresAfterDelay(TabStateBrowserControlsVisibilityDelegate.from(mTab));
    }

    @Test
    public void testReparentDuringPostLoadLockoutWindow_PreservesRemainingLock() {
        setupReparentableCustomTab(
                /* shouldEnableUrlBarHiding= */ true,
                new BrowserControlsVisibilityDelegate(BrowserControlsState.BOTH));

        NavigationHandle navigation = startNavigation(JUnitTestGURLs.RED_1, /* navigationId= */ 1L);
        finishNavigation(navigation, JUnitTestGURLs.RED_1, /* isSameOrigin= */ false);
        assertEquals(
                BrowserControlsState.SHOWN,
                TabBrowserControlsConstraintsHelper.getConstraints(mTab));

        // Advance part of the post-load lockout window, then reparent into Chrome.
        long elapsedMs = 1000;
        long remainingMs = TabStateBrowserControlsVisibilityDelegate.getLoadDelayMs() - elapsedMs;
        ShadowSystemClock.advanceBy(elapsedMs, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();

        reparentToChrome(mOtherWindowAndroid);
        assertEquals(
                BrowserControlsState.SHOWN,
                TabBrowserControlsConstraintsHelper.getConstraints(mTab));

        // Must unlock at the original timer deadline without resetting to a full load delay.
        ShadowSystemClock.advanceBy(remainingMs - 1, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(
                BrowserControlsState.SHOWN,
                TabBrowserControlsConstraintsHelper.getConstraints(mTab));

        ShadowSystemClock.advanceBy(1, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(
                BrowserControlsState.BOTH,
                TabBrowserControlsConstraintsHelper.getConstraints(mTab));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BROWSER_CONTROLS_HIDING_TOKEN)
    public void testReparentDoesNotLeakObserversAndDestroyCleansUp() {
        BrowserControlsVisibilityDelegate cctBrowserStateDelegate =
                new BrowserControlsVisibilityDelegate(BrowserControlsState.BOTH);
        ImeAdapter imeAdapter =
                setupReparentableCustomTab(
                        /* shouldEnableUrlBarHiding= */ true, cctBrowserStateDelegate);
        assertEquals(1, cctBrowserStateDelegate.getObserverCount());
        int initialObserverCount = mTab.getObservers().size();

        // Reparent multiple times with BROWSER_CONTROLS_HIDING_TOKEN enabled (double-call path).
        BrowserControlsVisibilityDelegate chrome1AppDelegate =
                reparentToChrome(mOtherWindowAndroid);
        assertEquals(0, cctBrowserStateDelegate.getObserverCount());
        assertEquals(1, chrome1AppDelegate.getObserverCount());
        assertEquals(initialObserverCount, mTab.getObservers().size());

        BrowserControlsVisibilityDelegate chrome2AppDelegate = reparentToChrome(mWindowAndroid);
        assertEquals(0, chrome1AppDelegate.getObserverCount());
        assertEquals(1, chrome2AppDelegate.getObserverCount());
        assertEquals(initialObserverCount, mTab.getObservers().size());
        verify(imeAdapter, times(1)).addEventObserver(any());

        // Queue a post-load unlock timer before destroying the tab.
        NavigationHandle navigation = startNavigation(JUnitTestGURLs.RED_1, /* navigationId= */ 1L);
        finishNavigation(navigation, JUnitTestGURLs.RED_1, /* isSameOrigin= */ false);
        TabStateBrowserControlsVisibilityDelegate delegate =
                TabStateBrowserControlsVisibilityDelegate.from(mTab);
        assertEquals(BrowserControlsState.SHOWN, (int) delegate.get());
        AtomicBoolean observerNotifiedAfterDestroy = new AtomicBoolean(false);
        Callback<Integer> directObserver = value -> observerNotifiedAfterDestroy.set(true);
        delegate.addSyncObserver(directObserver);

        // If destroy() failed to remove its TabObserver, dispatching onHidden here (before
        // MockTab#destroy clears mObservers) would release the post-load lock to BOTH.
        mTab.addObserver(
                new TabObserver() {
                    @Override
                    public void onDestroyed(Tab tab) {
                        for (TabObserver observer : mTab.getTabObservers()) {
                            observer.onHidden(tab, TabHidingType.ACTIVITY_HIDDEN);
                        }
                    }
                });

        mTab.destroy();
        // Exercise the second destroy() call from TabImpl#destroyInternal ->
        // mUserDataHost.destroy().
        mTab.getUserDataHost().destroy();

        assertEquals(0, chrome2AppDelegate.getObserverCount());
        verify(imeAdapter, times(1)).removeEventObserver(any());

        // Advancing past the post-load timer after destroy must not fire or update constraints.
        ShadowSystemClock.advanceBy(
                TabStateBrowserControlsVisibilityDelegate.getLoadDelayMs() + 1000,
                TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.SHOWN, (int) delegate.get());
        assertFalse(observerNotifiedAfterDestroy.get());
    }

    @Test
    public void testWebContentsChangeDetachesOldImeObserver() {
        when(mTabImpl.getUrl()).thenReturn(JUnitTestGURLs.BLUE_1);
        ImeAdapter oldImeAdapter = stubWebContentsImeAdapter(mWebContents);
        when(mTabImpl.getWebContents()).thenReturn(mWebContents);

        TabStateBrowserControlsVisibilityDelegate delegate = createDelegateForTabImpl();
        verify(mTabImpl).addObserver(mTabObserverCaptor.capture());
        verify(oldImeAdapter, times(1)).addEventObserver(delegate);

        ImeAdapter newImeAdapter = stubWebContentsImeAdapter(mOtherWebContents);
        when(mTabImpl.getWebContents()).thenReturn(mOtherWebContents);
        mTabObserverCaptor.getValue().onContentChanged(mTabImpl);

        verify(oldImeAdapter, times(1)).removeEventObserver(delegate);
        verify(newImeAdapter, times(1)).addEventObserver(delegate);
    }

    @Test
    public void testLockedByTabState_ChromeUrl() {
        TabStateBrowserControlsVisibilityDelegate controlsVisibilityDelegate =
                createDelegateForTabImpl();
        doReturn(JUnitTestGURLs.NTP_URL).when(mTabImpl).getUrl();
        doReturn(mWebContents).when(mTabImpl).getWebContents();

        try (var ignored = expectBrowserControlLocked()) {
            controlsVisibilityDelegate.calculateVisibilityConstraints();
        }
    }

    @Test
    public void testLockedByTabState_TabContentDangerous() {
        TabStateBrowserControlsVisibilityDelegate controlsVisibilityDelegate =
                createDelegateForTabImpl();
        doReturn(JUnitTestGURLs.BLUE_1).when(mTabImpl).getUrl();
        doReturn(mWebContents).when(mTabImpl).getWebContents();
        doReturn(ConnectionSecurityLevel.DANGEROUS)
                .when(mSecurityStateModelNatives)
                .getSecurityLevelForWebContents(mWebContents);

        try (var ignored = expectBrowserControlLocked()) {
            controlsVisibilityDelegate.calculateVisibilityConstraints();
        }
    }

    @Test
    public void testLockedByTabState_EditableNodeFocus() {
        TabStateBrowserControlsVisibilityDelegate controlsVisibilityDelegate =
                createDelegateForTabImpl();
        doReturn(JUnitTestGURLs.BLUE_1).when(mTabImpl).getUrl();
        doReturn(mWebContents).when(mTabImpl).getWebContents();
        controlsVisibilityDelegate.onNodeAttributeUpdated(true, true);

        try (var ignored = expectBrowserControlLocked()) {
            controlsVisibilityDelegate.calculateVisibilityConstraints();
        }
    }

    @Test
    public void testLockedByTabState_TabError() {
        TabStateBrowserControlsVisibilityDelegate controlsVisibilityDelegate =
                createDelegateForTabImpl();
        doReturn(JUnitTestGURLs.BLUE_1).when(mTabImpl).getUrl();
        doReturn(mWebContents).when(mTabImpl).getWebContents();
        doReturn(true).when(mTabImpl).isShowingErrorPage();

        try (var ignored = expectBrowserControlLocked()) {
            controlsVisibilityDelegate.calculateVisibilityConstraints();
        }
    }

    @Test
    public void testLockedByTabState_TabHidden() {
        TabStateBrowserControlsVisibilityDelegate controlsVisibilityDelegate =
                createDelegateForTabImpl();
        doReturn(JUnitTestGURLs.BLUE_1).when(mTabImpl).getUrl();
        doReturn(mWebContents).when(mTabImpl).getWebContents();
        doReturn(true).when(mTabImpl).isHidden();

        try (var ignored = expectBrowserControlLocked()) {
            controlsVisibilityDelegate.calculateVisibilityConstraints();
        }
    }

    @Test
    public void testLockedByTabState_IsLoadingFullscreen() {
        when(mTabImpl.getUrl()).thenReturn(JUnitTestGURLs.BLUE_1);
        when(mNavigationHandle1.getNavigationId()).thenReturn(1L);
        when(mNavigationHandle1.getUrl()).thenReturn(JUnitTestGURLs.BLUE_1);
        when(mNavigationHandle1.isSameDocument()).thenReturn(false);

        createDelegateForTabImpl();
        verify(mTabImpl).addObserver(mTabObserverCaptor.capture());
        TabObserver tabObserver = mTabObserverCaptor.getValue();

        // Set this after constructor to dodge the ImeAdapter#fromWebContents().
        when(mTabImpl.getWebContents()).thenReturn(mWebContents);

        try (var ignored = expectBrowserControlLocked()) {
            tabObserver.onDidStartNavigationInPrimaryMainFrame(mTabImpl, mNavigationHandle1);
        }
    }

    private TabStateBrowserControlsVisibilityDelegate createWiredDelegate(
            GURL initialUrl,
            int topControlsOffset,
            Function<
                            TabStateBrowserControlsVisibilityDelegate,
                            ? extends BrowserControlsVisibilityDelegate>
                    visibilityDelegateWrapper) {
        mProviderSupplier = attachProvider(mWindowAndroid, mBrowserControlsStateProvider);
        mTab = createMockTab();
        mTab.setIsTabInBrowser(true);
        when(mWebContents.getVisibleUrl()).thenReturn(initialUrl);
        lenient().when(mWebContents.getLastCommittedUrl()).thenReturn(initialUrl);
        lenient()
                .when(mBrowserControlsStateProvider.getTopControlOffset())
                .thenReturn(topControlsOffset);

        TabHelpers.initTabHelpers(mTab, /* parentTab= */ null);
        TabBrowserControlsOffsetHelper.get(mTab)
                .setOffsets(
                        topControlsOffset,
                        /* contentOffset= */ topControlsOffset + TOP_CONTROLS_HEIGHT_PX,
                        /* topControlsMinHeightOffset= */ 0,
                        /* bottomControlsOffset= */ 0,
                        /* bottomControlsMinHeightOffset= */ 0);

        TabStateBrowserControlsVisibilityDelegate delegate =
                TabStateBrowserControlsVisibilityDelegate.from(mTab);
        BrowserControlsVisibilityDelegate visibilityDelegate =
                visibilityDelegateWrapper.apply(delegate);
        when(mTabDelegateFactory.createBrowserControlsVisibilityDelegate(mTab))
                .thenReturn(visibilityDelegate);
        mTab.updateAttachment(mWindowAndroid, mTabDelegateFactory);
        mTab.setWebContentsOverrideForTesting(mWebContents);
        mTab.setIsInitialized(true);
        TabBrowserControlsConstraintsHelper.updateVisibilityDelegate(mTab);

        initTabWebContentsObserver(mTab, mWebContents);

        delegate.updateVisibilityConstraints();
        ShadowLooper.idleMainLooper();
        clearInvocations(mConstraintsHelperJniMock);
        return delegate;
    }

    private TabStateBrowserControlsVisibilityDelegate createWiredHiddenControlsDelegate(
            GURL initialUrl) {
        return createWiredDelegate(initialUrl, HIDDEN_TOP_CONTROLS_OFFSET, Function.identity());
    }

    private TabStateBrowserControlsVisibilityDelegate createWiredDelegateWithMinHeight(
            int height, int minHeight, int minHeightOffset, int topControlsOffset) {
        lenient().when(mBrowserControlsStateProvider.getTopControlsHeight()).thenReturn(height);
        lenient()
                .when(mBrowserControlsStateProvider.getTopControlsMinHeight())
                .thenReturn(minHeight);
        lenient()
                .when(mBrowserControlsStateProvider.getTopControlsMinHeightOffset())
                .thenReturn(minHeightOffset);
        return createWiredDelegate(JUnitTestGURLs.BLUE_1, topControlsOffset, Function.identity());
    }

    private TabStateBrowserControlsVisibilityDelegate createWiredBottomControlsDelegate(
            GURL initialUrl,
            int height,
            int minHeight,
            int minHeightOffset,
            int bottomControlsOffset) {
        lenient()
                .when(mBrowserControlsStateProvider.getControlsPosition())
                .thenReturn(ControlsPosition.BOTTOM);
        lenient().when(mBrowserControlsStateProvider.getTopControlsHeight()).thenReturn(0);
        lenient().when(mBrowserControlsStateProvider.getBottomControlsHeight()).thenReturn(height);
        lenient()
                .when(mBrowserControlsStateProvider.getBottomControlsMinHeight())
                .thenReturn(minHeight);
        lenient()
                .when(mBrowserControlsStateProvider.getBottomControlsMinHeightOffset())
                .thenReturn(minHeightOffset);
        lenient()
                .when(mBrowserControlsStateProvider.getBottomControlOffset())
                .thenReturn(bottomControlsOffset);
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredDelegate(initialUrl, /* topControlsOffset= */ 0, Function.identity());
        TabBrowserControlsOffsetHelper.get(mTab)
                .setOffsets(
                        /* topControlsOffset= */ 0,
                        /* contentOffset= */ 0,
                        /* topControlsMinHeightOffset= */ 0,
                        bottomControlsOffset,
                        minHeightOffset);
        return delegate;
    }

    private TabStateBrowserControlsVisibilityDelegate createWiredHiddenBottomControlsDelegate(
            GURL initialUrl) {
        return createWiredBottomControlsDelegate(
                initialUrl,
                BOTTOM_CONTROLS_HEIGHT_PX,
                /* minHeight= */ 0,
                /* minHeightOffset= */ 0,
                HIDDEN_BOTTOM_CONTROLS_OFFSET);
    }

    private void hideTab(@TabHidingType int type) {
        mIsTabHidden = true;
        for (TabObserver observer : mTab.getTabObservers()) {
            observer.onHidden(mTab, type);
        }
    }

    private void updateSecurityLevel(@ConnectionSecurityLevel int securityLevel) {
        doReturn(securityLevel)
                .when(mSecurityStateModelNatives)
                .getSecurityLevelForWebContents(mWebContents);
        for (TabObserver observer : mTab.getTabObservers()) {
            observer.onSSLStateUpdated(mTab);
        }
    }

    private NavigationHandle startNavigation(GURL targetUrl) {
        return startNavigation(targetUrl, /* navigationId= */ 0L);
    }

    private NavigationHandle startNavigation(GURL targetUrl, long navigationId) {
        // A link click in the main frame of a page that has the same origin as targetUrl.
        NavigationHandle navigation =
                withInitiatorOrigin(
                        rendererInitiated(targetUrl, PageTransition.LINK)
                                .setNavigationId(navigationId)
                                .build(),
                        Origin.create(targetUrl));
        mWebContentsObserver.didStartNavigationInPrimaryMainFrame(navigation);
        return navigation;
    }

    /** Returns a builder for a browser-initiated navigation with a user gesture. */
    private static NavigationHandleTestBuilder browserInitiated(
            GURL targetUrl, @PageTransition int transition) {
        return new NavigationHandleTestBuilder(targetUrl)
                .setIsRendererInitiated(false)
                .setTransition(transition)
                .setHasUserGesture(true);
    }

    /** Returns a builder for a renderer-initiated navigation with a user gesture. */
    private static NavigationHandleTestBuilder rendererInitiated(
            GURL targetUrl, @PageTransition int transition) {
        return new NavigationHandleTestBuilder(targetUrl)
                .setIsRendererInitiated(true)
                .setTransition(transition)
                .setHasUserGesture(true);
    }

    /** Returns a spy of the navigation with an initiator origin. The builder cannot set it. */
    private static NavigationHandle withInitiatorOrigin(
            NavigationHandle navigation, Origin initiatorOrigin) {
        NavigationHandle spyNavigation = spy(navigation);
        doReturn(initiatorOrigin).when(spyNavigation).getInitiatorOrigin();
        return spyNavigation;
    }

    private NavigationHandle startHistoryNavigation(
            GURL targetUrl, boolean isBack, long navigationId) {
        NavigationHandle navigation =
                browserInitiated(targetUrl, PageTransition.LINK | PageTransition.FORWARD_BACK)
                        .setIsBack(isBack)
                        .setIsForward(!isBack)
                        .setNavigationId(navigationId)
                        .build();
        mWebContentsObserver.didStartNavigationInPrimaryMainFrame(navigation);
        return navigation;
    }

    private NavigationHandle startReloadNavigation(GURL targetUrl, long navigationId) {
        NavigationHandle navigation =
                browserInitiated(targetUrl, PageTransition.RELOAD)
                        .setIsReload(true)
                        .setNavigationId(navigationId)
                        .build();
        mWebContentsObserver.didStartNavigationInPrimaryMainFrame(navigation);
        return navigation;
    }

    private void redirectNavigation(NavigationHandle navigation, GURL redirectUrl) {
        navigation.callDidRedirectForTesting(redirectUrl);
        mWebContentsObserver.didRedirectNavigation(navigation);
    }

    private void finishNavigation(
            NavigationHandle navigation, GURL committedUrl, boolean isSameOrigin) {
        finishNavigation(
                navigation,
                committedUrl,
                /* hasCommitted= */ true,
                isSameOrigin,
                /* isErrorPage= */ false);
    }

    private void finishNavigation(
            NavigationHandle navigation,
            GURL committedUrl,
            boolean hasCommitted,
            boolean isSameOrigin,
            boolean isErrorPage) {
        if (hasCommitted) {
            lenient().when(mWebContents.getVisibleUrl()).thenReturn(committedUrl);
            lenient().when(mWebContents.getLastCommittedUrl()).thenReturn(committedUrl);
        }
        navigation.callDidFinishForTesting(committedUrl, hasCommitted, isSameOrigin, isErrorPage);
        mWebContentsObserver.didFinishNavigationInPrimaryMainFrame(navigation);
    }

    private void verifyControlsLockedShown() {
        verify(mConstraintsHelperJniMock, atLeastOnce())
                .updateState(
                        same(mWebContents),
                        eq(BrowserControlsState.SHOWN),
                        eq(BrowserControlsState.BOTH),
                        eq(true),
                        any());
    }

    private void verifyControlsUnlockedPushed() {
        verify(mConstraintsHelperJniMock)
                .updateState(
                        same(mWebContents),
                        eq(BrowserControlsState.BOTH),
                        eq(BrowserControlsState.BOTH),
                        eq(true),
                        any());
    }

    private void verifyControlsShownWithoutAnimation() {
        InOrder inOrder = inOrder(mConstraintsHelperJniMock);
        // TabBrowserControlsConstraintsHelper runs first and syncs (BOTH, BOTH, true) (a no-op in
        // cc), then the delegate snaps (BOTH, SHOWN, false) before locking (SHOWN, BOTH, true).
        inOrder.verify(mConstraintsHelperJniMock)
                .updateState(
                        same(mWebContents),
                        eq(BrowserControlsState.BOTH),
                        eq(BrowserControlsState.BOTH),
                        /* animate= */ eq(true),
                        any());
        inOrder.verify(mConstraintsHelperJniMock)
                .updateState(
                        same(mWebContents),
                        eq(BrowserControlsState.BOTH),
                        eq(BrowserControlsState.SHOWN),
                        /* animate= */ eq(false),
                        any());
        inOrder.verify(mConstraintsHelperJniMock)
                .updateState(
                        same(mWebContents),
                        eq(BrowserControlsState.SHOWN),
                        eq(BrowserControlsState.BOTH),
                        /* animate= */ eq(true),
                        any());
        verifyNoMoreInteractions(mConstraintsHelperJniMock);
    }

    private void verifyControlsNeverLockedShown() {
        verify(mConstraintsHelperJniMock, never())
                .updateState(any(), eq(BrowserControlsState.SHOWN), anyInt(), anyBoolean(), any());
    }

    private void assertVisibilityConstraints(
            TabStateBrowserControlsVisibilityDelegate delegate,
            @BrowserControlsState int expected) {
        assertEquals(expected, delegate.calculateVisibilityConstraints());
        assertEquals(expected, TabBrowserControlsConstraintsHelper.getConstraints(mTab));
    }

    private void assertPostLoadLockExpiresAfterDelay(
            TabStateBrowserControlsVisibilityDelegate delegate) {
        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);

        long loadDelayMs = TabStateBrowserControlsVisibilityDelegate.getLoadDelayMs();
        ShadowSystemClock.advanceBy(loadDelayMs - 1, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);

        ShadowSystemClock.advanceBy(1, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertVisibilityConstraints(delegate, BrowserControlsState.BOTH);
    }

    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testSameOriginMinimization_SameOriginNavigationKeepsControlsHidden() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(destinationUrl);
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        // No renderer push on navigation start.
        verify(mConstraintsHelperJniMock, never())
                .updateState(any(), anyInt(), anyInt(), anyBoolean(), any());

        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);

        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        // The new page already starts hidden, so the commit push only syncs BOTH constraints.
        verifyControlsUnlockedPushed();

        // The slow-load fallback does not fire after the commit.
        ShadowSystemClock.advanceBy(FALLBACK_SHOW_AFTER_MS, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        verifyControlsNeverLockedShown();
    }

    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testSameOriginMinimization_NonScrollableTopStripFullyScrolledKeepsControlsHidden() {
        // A 24 px non-scrollable strip stays visible. The other 56 px of the 80 px controls are
        // scrolled off.
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredDelegateWithMinHeight(
                        /* height= */ 80,
                        /* minHeight= */ 24,
                        /* minHeightOffset= */ 24,
                        /* topControlsOffset= */ -56);
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;

        NavigationHandle navigation = startNavigation(destinationUrl);
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        verify(mConstraintsHelperJniMock, never())
                .updateState(any(), anyInt(), anyInt(), anyBoolean(), any());

        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        verifyControlsUnlockedPushed();

        ShadowSystemClock.advanceBy(FALLBACK_SHOW_AFTER_MS, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        verifyControlsNeverLockedShown();
    }

    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testSameOriginMinimization_PinnedToolbarLocksControls() {
        // The top controls cannot scroll when the min height equals the height.
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredDelegateWithMinHeight(
                        /* height= */ 80,
                        /* minHeight= */ 80,
                        /* minHeightOffset= */ 80,
                        /* topControlsOffset= */ 0);

        assertSameOriginNavigationLocksControls(delegate);
    }

    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testSameOriginMinimization_SameOriginBackNavigationKeepsControlsHidden() {
        assertSameOriginHistoryNavigationKeepsControlsHidden(/* isBack= */ true);
    }

    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testSameOriginMinimization_SameOriginForwardNavigationKeepsControlsHidden() {
        assertSameOriginHistoryNavigationKeepsControlsHidden(/* isBack= */ false);
    }

    private void assertSameOriginHistoryNavigationKeepsControlsHidden(boolean isBack) {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        // History navigations are browser-initiated but still eligible, so no lock on start.
        NavigationHandle navigation =
                startHistoryNavigation(destinationUrl, isBack, /* navigationId= */ 1L);
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        verify(mConstraintsHelperJniMock, never())
                .updateState(any(), anyInt(), anyInt(), anyBoolean(), any());

        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);

        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        // The new page already starts hidden, so the commit push only syncs BOTH constraints.
        verifyControlsUnlockedPushed();

        // The slow-load fallback does not fire after the commit.
        ShadowSystemClock.advanceBy(FALLBACK_SHOW_AFTER_MS, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        verifyControlsNeverLockedShown();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_VisibleSameOriginLocksControls() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        // Controls are fully visible rather than off-screen.
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredDelegate(sourceUrl, /* topControlsOffset= */ 0, Function.identity());

        NavigationHandle navigation = startNavigation(destinationUrl);
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verifyControlsLockedShown();

        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_CrossOriginLocksControls() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL crossOriginUrl = JUnitTestGURLs.RED_1;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(crossOriginUrl);
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verifyControlsLockedShown();

        finishNavigation(navigation, crossOriginUrl, /* isSameOrigin= */ false);
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_CrossOriginRedirectLocksAtCommit() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        GURL crossOriginRedirectUrl = JUnitTestGURLs.RED_1;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(destinationUrl);
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());

        // A redirect displays no content, so the origin is checked only at commit.
        redirectNavigation(navigation, crossOriginRedirectUrl);
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        verifyControlsNeverLockedShown();

        finishNavigation(navigation, crossOriginRedirectUrl, /* isSameOrigin= */ false);

        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        // The cross-origin page is already on screen, so its URL must not slide in.
        verifyControlsShownWithoutAnimation();

        ShadowSystemClock.advanceBy(3, TimeUnit.SECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_RedirectBackToSameOriginStaysHidden() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        GURL crossOriginRedirectUrl = JUnitTestGURLs.RED_1;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(destinationUrl);

        // A -> B -> A redirect chain (e.g. an SSO check); B never displays content.
        redirectNavigation(navigation, crossOriginRedirectUrl);
        redirectNavigation(navigation, destinationUrl);

        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);

        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        verifyControlsNeverLockedShown();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_SameOriginCommitsErrorPage() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(destinationUrl);
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());

        // Keep isSameOrigin() true to isolate the isErrorPage() check.
        finishNavigation(
                navigation,
                destinationUrl,
                /* hasCommitted= */ true,
                /* isSameOrigin= */ true,
                /* isErrorPage= */ true);

        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verifyControlsShownWithoutAnimation();

        // Error pages keep controls locked even after the 3s post-load lock expires.
        ShadowSystemClock.advanceBy(3, TimeUnit.SECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
    }

    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testSameOriginMinimization_NonCommittedFinishStaysHidden() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(destinationUrl);

        // Navigation finishes without committing (e.g. download or 204).
        finishNavigation(
                navigation,
                destinationUrl,
                /* hasCommitted= */ false,
                /* isSameOrigin= */ false,
                /* isErrorPage= */ false);
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());

        // The slow-load fallback does not fire for a finished navigation.
        ShadowSystemClock.advanceBy(FALLBACK_SHOW_AFTER_MS, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        verifyControlsNeverLockedShown();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_UserRevealsDuringSlowLoadThenCommits() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(destinationUrl);
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());

        // User scrolls up to reveal the omnibox while the load is still in flight.
        when(mBrowserControlsStateProvider.getTopControlOffset()).thenReturn(-14);
        TabBrowserControlsOffsetHelper.get(mTab)
                .setOffsets(
                        /* topControlsOffset= */ -14,
                        /* contentOffset= */ 42,
                        /* topControlsMinHeightOffset= */ 0,
                        /* bottomControlsOffset= */ 0,
                        /* bottomControlsMinHeightOffset= */ 0);

        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);

        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verifyControlsShownWithoutAnimation();

        ShadowSystemClock.advanceBy(3, TimeUnit.SECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
    }

    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testSameOriginMinimization_SlowLoadFallbackLocksBeforeCommit() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(destinationUrl);
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());

        ShadowSystemClock.advanceBy(FALLBACK_SHOW_AFTER_MS - 1, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        verifyControlsNeverLockedShown();

        // Reach fallback_show_after_ms while the navigation is still in flight.
        ShadowSystemClock.advanceBy(1, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verifyControlsLockedShown();

        // Time spent waiting after fallback fires does not eat into the post-commit lock window.
        ShadowSystemClock.advanceBy(500, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());

        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);
        assertPostLoadLockExpiresAfterDelay(delegate);
    }

    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testSameOriginMinimization_SlowLoadFallbackCountsFromFirstOverlappingNavigation() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL firstDestinationUrl = JUnitTestGURLs.BLUE_2;
        GURL secondDestinationUrl = JUnitTestGURLs.BLUE_3;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle firstNav = startNavigation(firstDestinationUrl, /* navigationId= */ 1L);
        ShadowSystemClock.advanceBy(FALLBACK_SHOW_AFTER_MS - 100, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        NavigationHandle secondNav = startNavigation(secondDestinationUrl, /* navigationId= */ 2L);
        finishNavigation(
                firstNav,
                firstDestinationUrl,
                /* hasCommitted= */ false,
                /* isSameOrigin= */ false,
                /* isErrorPage= */ false);
        ShadowSystemClock.advanceBy(99, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        verifyControlsNeverLockedShown();

        // The user has waited fallback_show_after_ms since navigation 1 started, and aborting
        // navigation 1 did not cancel the timer while navigation 2 remained in flight.
        ShadowSystemClock.advanceBy(1, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verifyControlsLockedShown();

        ShadowSystemClock.advanceBy(500, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());

        finishNavigation(secondNav, secondDestinationUrl, /* isSameOrigin= */ true);
        assertPostLoadLockExpiresAfterDelay(delegate);
    }

    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testSameOriginMinimization_AbortedNavigationCancelsSlowLoadFallback() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(destinationUrl);
        finishNavigation(
                navigation,
                destinationUrl,
                /* hasCommitted= */ false,
                /* isSameOrigin= */ false,
                /* isErrorPage= */ false);

        ShadowSystemClock.advanceBy(FALLBACK_SHOW_AFTER_MS, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        verifyControlsNeverLockedShown();
    }

    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testSameOriginMinimization_TabHiddenMidNavigationLocksControls() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(destinationUrl);
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());

        // Hide and re-show the tab while the navigation is still in flight. Clear the pushes from
        // the TAB_HIDDEN lock so the check below only sees the push made on return.
        hideTab(TabHidingType.ACTIVITY_HIDDEN);
        clearInvocations(mConstraintsHelperJniMock);
        mTab.show(TabSelectionType.FROM_USER);

        // On return the in-flight navigation holds the load lock until commit, even past
        // getLoadDelayMs().
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verifyControlsLockedShown();

        long loadDelayMs = TabStateBrowserControlsVisibilityDelegate.getLoadDelayMs();
        ShadowSystemClock.advanceBy(loadDelayMs, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());

        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);
        assertPostLoadLockExpiresAfterDelay(delegate);
    }

    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testSameOriginMinimization_SlowLoadFallbackRestartsAfterReplacedNavigation() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL firstDestinationUrl = JUnitTestGURLs.BLUE_2;
        GURL secondDestinationUrl = JUnitTestGURLs.BLUE_3;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        // Content usually finishes a replaced navigation before the new one starts. No navigation
        // that skipped the load lock is in flight in between, so the fallback counts from the
        // start of navigation 2.
        NavigationHandle firstNav = startNavigation(firstDestinationUrl, /* navigationId= */ 1L);
        ShadowSystemClock.advanceBy(FALLBACK_SHOW_AFTER_MS - 100, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        finishNavigation(
                firstNav,
                firstDestinationUrl,
                /* hasCommitted= */ false,
                /* isSameOrigin= */ false,
                /* isErrorPage= */ false);
        startNavigation(secondDestinationUrl, /* navigationId= */ 2L);

        ShadowSystemClock.advanceBy(FALLBACK_SHOW_AFTER_MS - 1, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        verifyControlsNeverLockedShown();

        ShadowSystemClock.advanceBy(1, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verifyControlsLockedShown();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION + ":fallback_show_after_ms/0")
    public void testSameOriginMinimization_ZeroFallbackLocksAtStart() {
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(JUnitTestGURLs.BLUE_1);
        // A delay of 0 or less shows the Omnibox at once, so the navigation takes the lock.
        assertSameOriginNavigationLocksControls(delegate);
    }

    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testSameOriginMinimization_TabDestroyedCancelsSlowLoadFallback() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        // The navigation skips the load lock and starts the slow-load fallback.
        startNavigation(destinationUrl);
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());

        // Destroying the tab cancels the fallback, so the controls never lock.
        mTab.destroy();
        ShadowSystemClock.advanceBy(FALLBACK_SHOW_AFTER_MS, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        verifyControlsNeverLockedShown();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_EditableFocusAtNavigationStartLocksControls() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        // Focus an editable node before navigation starts, then blur it before commit so only the
        // navigation load lock keeps the controls SHOWN.
        delegate.onNodeAttributeUpdated(/* editable= */ true, /* password= */ false);
        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);

        NavigationHandle navigation = startNavigation(destinationUrl);
        delegate.onNodeAttributeUpdated(/* editable= */ false, /* password= */ false);
        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);

        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);
        assertPostLoadLockExpiresAfterDelay(delegate);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_DangerousContentAtNavigationStartLocksControls() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        updateSecurityLevel(ConnectionSecurityLevel.DANGEROUS);
        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);

        NavigationHandle navigation = startNavigation(destinationUrl);
        updateSecurityLevel(ConnectionSecurityLevel.NONE);
        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);

        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);
        assertPostLoadLockExpiresAfterDelay(delegate);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_ErrorPageAtNavigationStartLocksControls() {
        GURL initialUrl = JUnitTestGURLs.RED_1;
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(initialUrl);

        // Commit an error page on sourceUrl and let its load lock expire so only TAB_ERROR holds
        // the controls SHOWN when the next navigation starts.
        NavigationHandle errorNavigation = startNavigation(sourceUrl, /* navigationId= */ 1L);
        finishNavigation(
                errorNavigation,
                sourceUrl,
                /* hasCommitted= */ true,
                /* isSameOrigin= */ false,
                /* isErrorPage= */ true);
        ShadowSystemClock.advanceBy(
                TabStateBrowserControlsVisibilityDelegate.getLoadDelayMs(), TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertTrue(mTab.isShowingErrorPage());
        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);

        NavigationHandle navigation = startNavigation(destinationUrl, /* navigationId= */ 2L);

        // Committing destinationUrl clears mTab.isShowingErrorPage() via TabWebContentsObserver,
        // leaving only the navigation load lock to hold SHOWN for getLoadDelayMs().
        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);
        assertFalse(mTab.isShowingErrorPage());
        assertPostLoadLockExpiresAfterDelay(delegate);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_AccessibilityEnabledAtNavigationStartLocksControls() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        AccessibilityStateTestHelper.setAccessibilityEnabledForTesting(true);
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());

        NavigationHandle navigation = startNavigation(destinationUrl);
        AccessibilityStateTestHelper.setAccessibilityEnabledForTesting(false);
        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);

        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);
        assertPostLoadLockExpiresAfterDelay(delegate);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_FullscreenDisabledAtNavigationStartLocksControls() {
        ResettersForTesting.register(
                () -> {
                    CommandLine.getInstance().removeSwitch(ChromeSwitches.DISABLE_FULLSCREEN);
                    DeviceClassManager.resetForTesting();
                });
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        CommandLine.getInstance().appendSwitch(ChromeSwitches.DISABLE_FULLSCREEN);
        DeviceClassManager.resetForTesting();
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());

        NavigationHandle navigation = startNavigation(destinationUrl);
        CommandLine.getInstance().removeSwitch(ChromeSwitches.DISABLE_FULLSCREEN);
        DeviceClassManager.resetForTesting();
        delegate.updateVisibilityConstraints();
        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);

        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);
        assertPostLoadLockExpiresAfterDelay(delegate);
    }

    private void assertComposedDelegateConstraintAtNavigationStartLocksControls(
            @BrowserControlsState int initialConstraint) {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);
        BrowserControlsVisibilityDelegate appDelegate =
                new BrowserControlsVisibilityDelegate(initialConstraint);
        when(mTabDelegateFactory.createBrowserControlsVisibilityDelegate(mTab))
                .thenReturn(new ComposedBrowserControlsVisibilityDelegate(delegate, appDelegate));
        TabBrowserControlsConstraintsHelper.updateVisibilityDelegate(mTab);
        ShadowLooper.idleMainLooper();
        assertEquals(initialConstraint, TabBrowserControlsConstraintsHelper.getConstraints(mTab));

        // Start navigation while the activity-scoped delegate constrains controls away from BOTH,
        // then restore BOTH before commit so only the navigation load lock keeps SHOWN.
        NavigationHandle navigation = startNavigation(destinationUrl);
        appDelegate.set(BrowserControlsState.BOTH);
        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);

        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);
        assertPostLoadLockExpiresAfterDelay(delegate);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_ComposedDelegateShownAtNavigationStartLocksControls() {
        assertComposedDelegateConstraintAtNavigationStartLocksControls(BrowserControlsState.SHOWN);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_ComposedDelegateHiddenAtNavigationStartLocksControls() {
        assertComposedDelegateConstraintAtNavigationStartLocksControls(BrowserControlsState.HIDDEN);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_EditableFocusAfterHiddenCommitLocksControls() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(destinationUrl);
        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);
        assertVisibilityConstraints(delegate, BrowserControlsState.BOTH);

        delegate.onNodeAttributeUpdated(/* editable= */ true, /* password= */ true);
        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);

        delegate.onNodeAttributeUpdated(/* editable= */ false, /* password= */ false);
        assertVisibilityConstraints(delegate, BrowserControlsState.BOTH);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_DangerousContentAfterHiddenCommitLocksControls() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(destinationUrl);
        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);
        assertVisibilityConstraints(delegate, BrowserControlsState.BOTH);

        updateSecurityLevel(ConnectionSecurityLevel.DANGEROUS);
        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);

        updateSecurityLevel(ConnectionSecurityLevel.NONE);
        assertVisibilityConstraints(delegate, BrowserControlsState.BOTH);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_OverlappingEligibleNavigationsCheckedAtEachCommit() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL firstDestinationUrl = JUnitTestGURLs.BLUE_2;
        GURL secondDestinationUrl = JUnitTestGURLs.BLUE_3;
        GURL crossOriginUrl = JUnitTestGURLs.RED_1;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle firstNav = startNavigation(firstDestinationUrl, /* navigationId= */ 1L);
        NavigationHandle secondNav = startNavigation(secondDestinationUrl, /* navigationId= */ 2L);
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());

        finishNavigation(firstNav, firstDestinationUrl, /* isSameOrigin= */ true);
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        verifyControlsUnlockedPushed();
        clearInvocations(mConstraintsHelperJniMock);

        // Navigation 2 redirected and commits on another origin after navigation 1 committed.
        redirectNavigation(secondNav, crossOriginUrl);
        finishNavigation(secondNav, crossOriginUrl, /* isSameOrigin= */ false);

        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verifyControlsShownWithoutAnimation();

        ShadowSystemClock.advanceBy(3, TimeUnit.SECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void
            testSameOriginMinimization_CrossOriginCommitWhileAlreadyShownAcquiresPostLoadLock() {
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(JUnitTestGURLs.BLUE_1);
        NavigationHandle navigation = startNavigation(JUnitTestGURLs.BLUE_2);
        assertVisibilityConstraints(delegate, BrowserControlsState.BOTH);

        // Lock constraints to SHOWN (animated) while the navigation is still in flight and
        // controls remain offscreen.
        delegate.onNodeAttributeUpdated(/* editable= */ true, /* password= */ false);
        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);
        verifyControlsLockedShown();
        clearInvocations(mConstraintsHelperJniMock);

        redirectNavigation(navigation, JUnitTestGURLs.RED_1);
        finishNavigation(navigation, JUnitTestGURLs.RED_1, /* isSameOrigin= */ false);
        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);

        // Blurring the editable node leaves the post-load lock active until getLoadDelayMs(), and
        // subsequent SHOWN transitions still animate normally after unlock.
        delegate.onNodeAttributeUpdated(/* editable= */ false, /* password= */ false);
        assertPostLoadLockExpiresAfterDelay(delegate);
        clearInvocations(mConstraintsHelperJniMock);

        delegate.onNodeAttributeUpdated(/* editable= */ true, /* password= */ false);
        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);
        verifyControlsLockedShown();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_SameUrlOriginWithOpaqueOriginLocksAtCommit() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(destinationUrl);
        assertVisibilityConstraints(delegate, BrowserControlsState.BOTH);

        // The committed URL shares an HTTP(S) origin with sourceUrl, but the document committed
        // with an opaque origin (e.g. CSP sandbox), so NavigationHandle#isSameOrigin() is false.
        finishNavigation(
                navigation,
                destinationUrl,
                /* hasCommitted= */ true,
                /* isSameOrigin= */ false,
                /* isErrorPage= */ false);

        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);
        verifyControlsShownWithoutAnimation();
        assertPostLoadLockExpiresAfterDelay(delegate);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void
            testSameOriginMinimization_ComposedDelegateHiddenConstraintPreservedAtCrossOriginCommit() {
        BrowserControlsVisibilityDelegate fullscreenDelegate =
                new BrowserControlsVisibilityDelegate(BrowserControlsState.BOTH);
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredDelegate(
                        JUnitTestGURLs.BLUE_1,
                        HIDDEN_TOP_CONTROLS_OFFSET,
                        tabStateDelegate ->
                                new ComposedBrowserControlsVisibilityDelegate(
                                        tabStateDelegate, fullscreenDelegate));

        NavigationHandle navigation = startNavigation(JUnitTestGURLs.BLUE_2);
        assertVisibilityConstraints(delegate, BrowserControlsState.BOTH);

        // Force HIDDEN via the composed delegate while the kept-hidden navigation is in flight.
        fullscreenDelegate.set(BrowserControlsState.HIDDEN);
        assertEquals(
                BrowserControlsState.HIDDEN,
                TabBrowserControlsConstraintsHelper.getConstraints(mTab));
        clearInvocations(mConstraintsHelperJniMock);

        redirectNavigation(navigation, JUnitTestGURLs.RED_1);
        finishNavigation(navigation, JUnitTestGURLs.RED_1, /* isSameOrigin= */ false);

        // The tab-state delegate acquires its load lock, while composed constraints stay HIDDEN and
        // the helper still pushes HIDDEN to the renderer on navigation finish.
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        assertEquals(
                BrowserControlsState.HIDDEN,
                TabBrowserControlsConstraintsHelper.getConstraints(mTab));
        verify(mConstraintsHelperJniMock)
                .updateState(
                        same(mWebContents),
                        eq(BrowserControlsState.HIDDEN),
                        eq(BrowserControlsState.BOTH),
                        /* animate= */ eq(false),
                        any());
        verifyNoMoreInteractions(mConstraintsHelperJniMock);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void
            testSameOriginMinimization_ComposedDelegateCrossOriginRedirectSnapsWithoutAnimation() {
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredDelegate(
                        JUnitTestGURLs.BLUE_1,
                        HIDDEN_TOP_CONTROLS_OFFSET,
                        tabStateDelegate ->
                                new ComposedBrowserControlsVisibilityDelegate(
                                        tabStateDelegate,
                                        new BrowserControlsVisibilityDelegate(
                                                BrowserControlsState.BOTH)));

        NavigationHandle navigation = startNavigation(JUnitTestGURLs.BLUE_2);
        assertVisibilityConstraints(delegate, BrowserControlsState.BOTH);

        redirectNavigation(navigation, JUnitTestGURLs.RED_1);
        finishNavigation(navigation, JUnitTestGURLs.RED_1, /* isSameOrigin= */ false);
        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);
        verifyControlsShownWithoutAnimation();

        assertPostLoadLockExpiresAfterDelay(delegate);
        clearInvocations(mConstraintsHelperJniMock);

        updateSecurityLevel(ConnectionSecurityLevel.DANGEROUS);
        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);
        verifyControlsLockedShown();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_DistilledPageNotLockedAtCommit() {
        WebDistillerUrlUtilsJni.setInstanceForTesting(mWebDistillerUrlUtilsNatives);
        GURL distillerUrl = new GURL("chrome-distiller://distilled/page");
        when(mWebDistillerUrlUtilsNatives.isDistilledPage(distillerUrl.getSpec())).thenReturn(true);
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredDelegate(
                        JUnitTestGURLs.BLUE_1, /* topControlsOffset= */ 0, Function.identity());

        NavigationHandle visibleNav = startNavigation(distillerUrl, /* navigationId= */ 1L);
        finishNavigation(visibleNav, distillerUrl, /* isSameOrigin= */ false);
        assertVisibilityConstraints(delegate, BrowserControlsState.BOTH);

        TabBrowserControlsOffsetHelper.get(mTab).setOffsets(HIDDEN_TOP_CONTROLS_OFFSET, 0, 0, 0, 0);
        NavigationHandle hiddenNav = startNavigation(distillerUrl, /* navigationId= */ 2L);
        finishNavigation(hiddenNav, distillerUrl, /* isSameOrigin= */ false);
        assertVisibilityConstraints(delegate, BrowserControlsState.BOTH);
        verifyControlsNeverLockedShown();
    }

    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void
            testSameOriginMinimization_SlowLoadFallbackThenCrossOriginCommitKeepsLockWithoutSnap() {
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(JUnitTestGURLs.BLUE_1);
        NavigationHandle navigation = startNavigation(JUnitTestGURLs.BLUE_2);
        ShadowSystemClock.advanceBy(FALLBACK_SHOW_AFTER_MS, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);
        verifyControlsLockedShown();
        clearInvocations(mConstraintsHelperJniMock);

        lenient().when(mBrowserControlsStateProvider.getTopControlOffset()).thenReturn(-28);
        TabBrowserControlsOffsetHelper.get(mTab).setOffsets(-28, 28, 0, 0, 0);
        redirectNavigation(navigation, JUnitTestGURLs.RED_1);
        finishNavigation(navigation, JUnitTestGURLs.RED_1, /* isSameOrigin= */ false);
        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);
        verifyControlsLockedShown();
        verify(mConstraintsHelperJniMock, never())
                .updateState(any(), anyInt(), anyInt(), /* animate= */ eq(false), any());
        assertPostLoadLockExpiresAfterDelay(delegate);
    }

    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testSameOriginMinimization_WebContentsChangedMidNavigationLocksControls() {
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(JUnitTestGURLs.BLUE_1);
        InterceptNavigationDelegateTabHelper.getFromTab(mTab).destroy();
        doAnswer(invocation -> mock((Class<?>) invocation.getArgument(0)))
                .when(mWebContents)
                .getOrSetUserData(any(), any());
        doAnswer(invocation -> mock((Class<?>) invocation.getArgument(0)))
                .when(mOtherWebContents)
                .getOrSetUserData(any(), any());
        when(mOtherWebContents.getVisibleUrl()).thenReturn(JUnitTestGURLs.BLUE_2);

        for (TabObserver observer : mTab.getTabObservers()) {
            observer.onContentChanged(mTab);
        }

        NavigationHandle navigation = startNavigation(JUnitTestGURLs.BLUE_2);
        assertVisibilityConstraints(delegate, BrowserControlsState.BOTH);

        mTab.setWebContentsOverrideForTesting(mOtherWebContents);
        for (TabObserver observer : mTab.getTabObservers()) {
            observer.onContentChanged(mTab);
        }

        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);
        verify(mConstraintsHelperJniMock)
                .updateState(
                        same(mOtherWebContents),
                        eq(BrowserControlsState.SHOWN),
                        eq(BrowserControlsState.BOTH),
                        /* animate= */ eq(true),
                        any());

        finishNavigation(navigation, JUnitTestGURLs.BLUE_2, /* isSameOrigin= */ true);
        assertPostLoadLockExpiresAfterDelay(delegate);
    }

    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testSameOriginMinimization_SlowLoadFallbackThenSameOriginCommitDoesNotSnap() {
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(JUnitTestGURLs.BLUE_1);
        NavigationHandle navigation = startNavigation(JUnitTestGURLs.BLUE_2);
        ShadowSystemClock.advanceBy(FALLBACK_SHOW_AFTER_MS, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        clearInvocations(mConstraintsHelperJniMock);

        finishNavigation(navigation, JUnitTestGURLs.BLUE_2, /* isSameOrigin= */ true);
        verify(mConstraintsHelperJniMock, never())
                .updateState(any(), anyInt(), anyInt(), /* animate= */ eq(false), any());
        assertPostLoadLockExpiresAfterDelay(delegate);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_FlagDisabledParityWithBaseline() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        // Start navigation: locks to SHOWN and pushes (SHOWN, BOTH, true).
        NavigationHandle navigation = startNavigation(destinationUrl);
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verify(mConstraintsHelperJniMock)
                .updateState(
                        same(mWebContents),
                        eq(BrowserControlsState.SHOWN),
                        eq(BrowserControlsState.BOTH),
                        eq(true),
                        any());
        clearInvocations(mConstraintsHelperJniMock);

        // Finish navigation: pushes (SHOWN, BOTH, true) once (no unconditional update(SHOWN,false)
        // when topControlsOffset != 0).
        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verify(mConstraintsHelperJniMock)
                .updateState(
                        same(mWebContents),
                        eq(BrowserControlsState.SHOWN),
                        eq(BrowserControlsState.BOTH),
                        eq(true),
                        any());
        clearInvocations(mConstraintsHelperJniMock);

        // After 3s load delay: unlocks to BOTH and pushes (BOTH, BOTH, true).
        ShadowSystemClock.advanceBy(3, TimeUnit.SECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        verifyControlsUnlockedPushed();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_FlagDisabledCrossOriginCommitAnimatesWithoutSnap() {
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(JUnitTestGURLs.BLUE_1);
        assertCrossOriginCommitAnimatesWithoutSnap(delegate);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION + ":arm/minimize_omnibox")
    public void
            testSameOriginMinimization_MinimizeOmniboxArmCrossOriginCommitAnimatesWithoutSnap() {
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(JUnitTestGURLs.BLUE_1);
        assertCrossOriginCommitAnimatesWithoutSnap(delegate);
    }

    private void assertCrossOriginCommitAnimatesWithoutSnap(
            TabStateBrowserControlsVisibilityDelegate delegate) {
        NavigationHandle navigation = startNavigation(JUnitTestGURLs.BLUE_2);
        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);
        verifyControlsLockedShown();
        clearInvocations(mConstraintsHelperJniMock);

        lenient().when(mBrowserControlsStateProvider.getTopControlOffset()).thenReturn(-28);
        TabBrowserControlsOffsetHelper.get(mTab)
                .setOffsets(
                        /* topControlsOffset= */ -28,
                        /* contentOffset= */ 28,
                        /* topControlsMinHeightOffset= */ 0,
                        /* bottomControlsOffset= */ 0,
                        /* bottomControlsMinHeightOffset= */ 0);
        redirectNavigation(navigation, JUnitTestGURLs.RED_1);
        finishNavigation(navigation, JUnitTestGURLs.RED_1, /* isSameOrigin= */ false);

        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);
        verify(mConstraintsHelperJniMock)
                .updateState(
                        same(mWebContents),
                        eq(BrowserControlsState.SHOWN),
                        eq(BrowserControlsState.BOTH),
                        /* animate= */ eq(true),
                        any());
        verify(mConstraintsHelperJniMock, never())
                .updateState(any(), anyInt(), anyInt(), /* animate= */ eq(false), any());
    }

    private void assertSameOriginNavigationLocksControls(
            TabStateBrowserControlsVisibilityDelegate delegate) {
        assertStartedNavigationLocksControls(delegate, startNavigation(JUnitTestGURLs.BLUE_2));
    }

    /** Starts the navigation and checks that it takes the load lock and keeps it. */
    private void assertNavigationLocksControls(
            TabStateBrowserControlsVisibilityDelegate delegate, NavigationHandle navigation) {
        mWebContentsObserver.didStartNavigationInPrimaryMainFrame(navigation);
        assertStartedNavigationLocksControls(delegate, navigation);
    }

    /** Checks that a started navigation takes the load lock and keeps it after it finishes. */
    private void assertStartedNavigationLocksControls(
            TabStateBrowserControlsVisibilityDelegate delegate, NavigationHandle navigation) {
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verifyControlsLockedShown();

        finishNavigation(navigation, navigation.getUrl(), /* isSameOrigin= */ true);
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_OutsideTabbedBrowserNeverTriggers() {
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(JUnitTestGURLs.BLUE_1);
        // Custom Tabs, TWAs, and WebAPKs.
        mTab.setIsTabInBrowser(false);
        assertSameOriginNavigationLocksControls(delegate);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_ReadsControlsOfTabsCurrentWindow() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle firstNav = startNavigation(destinationUrl);
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        finishNavigation(firstNav, destinationUrl, /* isSameOrigin= */ true);

        // The tab moves to another window, whose controls are fully visible.
        when(mOtherBrowserControlsStateProvider.getControlsPosition())
                .thenReturn(ControlsPosition.TOP);
        when(mOtherBrowserControlsStateProvider.getTopControlsHeight())
                .thenReturn(TOP_CONTROLS_HEIGHT_PX);
        mOtherProviderSupplier =
                attachProvider(mOtherWindowAndroid, mOtherBrowserControlsStateProvider);
        mTab.updateAttachment(mOtherWindowAndroid, /* tabDelegateFactory= */ null);

        NavigationHandle secondNav = startNavigation(sourceUrl);
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verifyControlsLockedShown();
        finishNavigation(secondNav, sourceUrl, /* isSameOrigin= */ true);
    }

    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testSameOriginMinimization_TabDetachedMidNavigationLocksControls() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(destinationUrl);
        assertVisibilityConstraints(delegate, BrowserControlsState.BOTH);
        assertNotEquals(Duration.ZERO, shadowOf(Looper.getMainLooper()).getNextScheduledTaskTime());

        // Detaching the tab mid-navigation cancels the slow-load fallback and locks the delegate.
        mTab.updateAttachment(/* window= */ null, /* tabDelegateFactory= */ null);
        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);
        verifyControlsLockedShown();
        ShadowLooper.idleMainLooper();
        assertEquals(Duration.ZERO, shadowOf(Looper.getMainLooper()).getNextScheduledTaskTime());

        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);
        assertPostLoadLockExpiresAfterDelay(delegate);
    }

    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testSameOriginMinimization_BottomToolbarScrolledOffKeepsControlsHidden() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenBottomControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(destinationUrl);
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        verify(mConstraintsHelperJniMock, never())
                .updateState(any(), anyInt(), anyInt(), anyBoolean(), any());

        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        verifyControlsUnlockedPushed();

        ShadowSystemClock.advanceBy(FALLBACK_SHOW_AFTER_MS, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        verifyControlsNeverLockedShown();
    }

    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testSameOriginMinimization_BottomNonScrollableChinScrolledOffKeepsControlsHidden() {
        // A 24 px NEVER_SCROLL_OFF bottom chin stays visible (hiddenRatio < 1.0f). The 56 px
        // bottom toolbar above it is fully scrolled off.
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredBottomControlsDelegate(
                        JUnitTestGURLs.BLUE_1,
                        /* height= */ 80,
                        /* minHeight= */ 24,
                        /* minHeightOffset= */ 24,
                        /* bottomControlsOffset= */ 56);
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;

        NavigationHandle navigation = startNavigation(destinationUrl);
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        verify(mConstraintsHelperJniMock, never())
                .updateState(any(), anyInt(), anyInt(), anyBoolean(), any());

        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        verifyControlsUnlockedPushed();

        ShadowSystemClock.advanceBy(FALLBACK_SHOW_AFTER_MS, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        verifyControlsNeverLockedShown();
    }

    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testSameOriginMinimization_BottomPinnedByReadAloudLocksControls() {
        // Read Aloud mini player (72 px, NEVER_SCROLL_OFF) above the 56 px toolbar pins the entire
        // bottom stack so height == minHeight.
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredBottomControlsDelegate(
                        JUnitTestGURLs.BLUE_1,
                        /* height= */ 128,
                        /* minHeight= */ 128,
                        /* minHeightOffset= */ 128,
                        /* bottomControlsOffset= */ 0);

        assertSameOriginNavigationLocksControls(delegate);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_BottomToolbarRevealedDuringLoadSnapsAtCommit() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenBottomControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(destinationUrl);
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());

        // User scrolls to partially reveal the bottom toolbar while the load is still in flight.
        when(mBrowserControlsStateProvider.getBottomControlOffset()).thenReturn(14);
        TabBrowserControlsOffsetHelper.get(mTab)
                .setOffsets(
                        /* topControlsOffset= */ 0,
                        /* contentOffset= */ 0,
                        /* topControlsMinHeightOffset= */ 0,
                        /* bottomControlsOffset= */ 14,
                        /* bottomControlsMinHeightOffset= */ 0);

        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);

        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verifyControlsShownWithoutAnimation();

        ShadowSystemClock.advanceBy(3, TimeUnit.SECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_PositionSwitchTopToBottomMidLoadLocksAtCommit() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(destinationUrl);
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());

        // Toolbar moves to the bottom mid-load and is visible there.
        when(mBrowserControlsStateProvider.getControlsPosition())
                .thenReturn(ControlsPosition.BOTTOM);
        when(mBrowserControlsStateProvider.getBottomControlsHeight())
                .thenReturn(BOTTOM_CONTROLS_HEIGHT_PX);
        when(mBrowserControlsStateProvider.getBottomControlOffset()).thenReturn(0);

        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);

        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verifyControlsShownWithoutAnimation();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_PositionSwitchBottomToTopMidLoadLocksAtCommit() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenBottomControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(destinationUrl);
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());

        // Toolbar moves to the top mid-load and is visible there.
        when(mBrowserControlsStateProvider.getControlsPosition()).thenReturn(ControlsPosition.TOP);
        when(mBrowserControlsStateProvider.getTopControlsHeight())
                .thenReturn(TOP_CONTROLS_HEIGHT_PX);
        when(mBrowserControlsStateProvider.getTopControlOffset()).thenReturn(0);

        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);

        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verifyControlsShownWithoutAnimation();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_BottomToolbarFlagOffLocksControls() {
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenBottomControlsDelegate(JUnitTestGURLs.BLUE_1);
        assertSameOriginNavigationLocksControls(delegate);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION + ":arm/minimize_omnibox")
    public void testSameOriginMinimization_BottomToolbarMinimizeOmniboxArmLocksControls() {
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenBottomControlsDelegate(JUnitTestGURLs.BLUE_1);
        assertSameOriginNavigationLocksControls(delegate);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_AutomotiveNeverTriggers() {
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(JUnitTestGURLs.BLUE_1);
        DeviceInfo.setIsAutomotiveForTesting(true);
        assertSameOriginNavigationLocksControls(delegate);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_TvNeverTriggers() {
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(JUnitTestGURLs.BLUE_1);
        DeviceInfo.setIsTVForTesting(true);
        assertSameOriginNavigationLocksControls(delegate);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_XrNeverTriggers() {
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(JUnitTestGURLs.BLUE_1);
        DeviceInfo.setIsXrForTesting(true);
        assertSameOriginNavigationLocksControls(delegate);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_NavigationStartingWhileDetachedLocksControls() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        // TabImpl preserves mWindowAndroid while detached; a navigation starting before
        // window-only re-attachment (e.g. ReparentingTask#finishAsNoOp) must take the load lock.
        mTab.updateAttachment(/* window= */ null, /* tabDelegateFactory= */ null);
        NavigationHandle navigation = startNavigation(destinationUrl);
        mTab.updateAttachment(mWindowAndroid, /* tabDelegateFactory= */ null);
        assertVisibilityConstraints(delegate, BrowserControlsState.SHOWN);

        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);
        assertPostLoadLockExpiresAfterDelay(delegate);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_SubdomainChangeTreatedAsCrossOrigin() {
        GURL httpsRootUrl = new GURL("https://example.com/page1");
        GURL httpsSubdomainUrl = new GURL("https://sub.example.com/page2");

        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(httpsRootUrl);

        NavigationHandle subdomainNav = startNavigation(httpsSubdomainUrl);
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verifyControlsLockedShown();
        finishNavigation(subdomainNav, httpsSubdomainUrl, /* isSameOrigin= */ false);
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_FromFilesystemUrlLocksControls() {
        // GURL#getOrigin() of a filesystem: URL is its inner https origin.
        GURL filesystemUrl = new GURL("filesystem:https://www.blue.com/temporary/page1");
        GURL httpsUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(filesystemUrl);

        NavigationHandle navigation = startNavigation(httpsUrl);
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verifyControlsLockedShown();
        finishNavigation(navigation, httpsUrl, /* isSameOrigin= */ false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_SchemeChangeTreatedAsCrossOrigin() {
        GURL httpUrl = new GURL("http://example.com/page1");
        GURL httpsUrl = new GURL("https://example.com/page1");

        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(httpUrl);

        NavigationHandle schemeNav = startNavigation(httpsUrl);
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verifyControlsLockedShown();
        finishNavigation(schemeNav, httpsUrl, /* isSameOrigin= */ false);
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_BrowserInitiatedSameOriginLocksControls() {
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(JUnitTestGURLs.BLUE_1);
        // A URL typed in the Omnibox.
        assertNavigationLocksControls(
                delegate, browserInitiated(JUnitTestGURLs.BLUE_2, PageTransition.TYPED).build());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_RendererInitiatedSameOriginReloadKeepsControlsHidden() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);
        // A location.reload() call from the page. A cross-origin frame cannot reload the top
        // frame, so a same-origin initiator means that the page started it.
        NavigationHandle navigation =
                withInitiatorOrigin(
                        rendererInitiated(
                                        sourceUrl,
                                        PageTransition.LINK | PageTransition.CLIENT_REDIRECT)
                                .setHasUserGesture(false)
                                .setIsReload(true)
                                .build(),
                        Origin.create(sourceUrl));

        mWebContentsObserver.didStartNavigationInPrimaryMainFrame(navigation);
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        verify(mConstraintsHelperJniMock, never())
                .updateState(any(), anyInt(), anyInt(), anyBoolean(), any());

        finishNavigation(navigation, sourceUrl, /* isSameOrigin= */ true);
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        verifyControlsNeverLockedShown();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_RestoredHistoryNavigationLocksControls() {
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(JUnitTestGURLs.BLUE_1);
        // A back navigation to a restored entry that has not loaded yet. Content also sets
        // isHistory() for it, but it must lock.
        NavigationHandle navigation =
                spy(
                        browserInitiated(
                                        JUnitTestGURLs.BLUE_2,
                                        PageTransition.LINK | PageTransition.FORWARD_BACK)
                                .setIsBack(true)
                                .build());
        doReturn(true).when(navigation).isRestore();
        assertNavigationLocksControls(delegate, navigation);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_CrossOriginInitiatorLocksControls() {
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(JUnitTestGURLs.BLUE_1);
        // A cross-origin iframe navigates the top frame to the origin of the page.
        assertNavigationLocksControls(
                delegate,
                withInitiatorOrigin(
                        rendererInitiated(JUnitTestGURLs.BLUE_2, PageTransition.LINK).build(),
                        Origin.create(JUnitTestGURLs.RED_1)));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_NullInitiatorLocksControls() {
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(JUnitTestGURLs.BLUE_1);
        // A renderer-initiated load without an initiator, for example an intent that Chrome
        // routes to itself. The builder sets no initiator. No FROM_API, so only the null check
        // locks it.
        assertNavigationLocksControls(
                delegate, rendererInitiated(JUnitTestGURLs.BLUE_2, PageTransition.LINK).build());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_OpaqueInitiatorLocksControls() {
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(JUnitTestGURLs.BLUE_1);
        // A Tab Group Sync update or a web sign-in redirect loads the URL with an opaque initiator.
        assertNavigationLocksControls(
                delegate,
                withInitiatorOrigin(
                        rendererInitiated(JUnitTestGURLs.BLUE_2, PageTransition.LINK)
                                .setHasUserGesture(false)
                                .build(),
                        Origin.createOpaqueOrigin()));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_SelfRoutedIntentLocksControls() {
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(JUnitTestGURLs.BLUE_1);
        // An intent that Chrome routes to itself copies isRendererInitiated from the intent.
        // Production self-routed intents have no initiator. This test gives a same-origin
        // initiator to isolate the FROM_API check.
        assertNavigationLocksControls(
                delegate,
                withInitiatorOrigin(
                        rendererInitiated(
                                        JUnitTestGURLs.BLUE_2,
                                        PageTransition.LINK | PageTransition.FROM_API)
                                .build(),
                        Origin.create(JUnitTestGURLs.BLUE_1)));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_RendererInitiatedHistoryNavigationLocksControls() {
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(JUnitTestGURLs.BLUE_1);
        // A history.back() call. The frame that called it can be a cross-origin iframe.
        assertNavigationLocksControls(
                delegate,
                withInitiatorOrigin(
                        rendererInitiated(
                                        JUnitTestGURLs.BLUE_2,
                                        PageTransition.LINK | PageTransition.FORWARD_BACK)
                                .setIsBack(true)
                                .build(),
                        Origin.create(JUnitTestGURLs.BLUE_1)));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_ReloadLocksControls() {
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(JUnitTestGURLs.BLUE_1);
        assertStartedNavigationLocksControls(
                delegate, startReloadNavigation(JUnitTestGURLs.BLUE_1, /* navigationId= */ 1L));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_CrossOriginHistoryNavigationLocksControls() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL crossOriginUrl = JUnitTestGURLs.RED_1;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);
        // A browser-initiated history pending entry updates getVisibleUrl() before navigation
        // start while getLastCommittedUrl() still reflects sourceUrl.
        when(mWebContents.getVisibleUrl()).thenReturn(crossOriginUrl);

        NavigationHandle navigation =
                startHistoryNavigation(crossOriginUrl, /* isBack= */ true, /* navigationId= */ 1L);
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verifyControlsLockedShown();

        finishNavigation(navigation, crossOriginUrl, /* isSameOrigin= */ false);
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
    }

    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testSameOriginMinimization_EligibleNavigationKeepsLockOfSupersededNavigation() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        // Navigation 1 is a keyboard reload: same-origin but browser-initiated, so not eligible.
        NavigationHandle navigation1 = startReloadNavigation(sourceUrl, /* navigationId= */ 1L);
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verifyControlsLockedShown();

        // Navigation 2 is an eligible same-origin navigation, e.g. location.href, that supersedes
        // navigation 1, so navigation 1 finishes without committing.
        NavigationHandle navigation2 = startNavigation(destinationUrl, /* navigationId= */ 2L);
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        finishNavigation(
                navigation1,
                sourceUrl,
                /* hasCommitted= */ false,
                /* isSameOrigin= */ false,
                /* isErrorPage= */ false);

        // Stay inside the slow-load fallback window so navigation 2 commits before it fires.
        ShadowSystemClock.advanceBy(FALLBACK_SHOW_AFTER_MS / 2, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());

        // Navigation 2 keeps the lock acquired by navigation 1 until the post-load delay, which
        // starts at navigation 2's finish, expires.
        finishNavigation(navigation2, destinationUrl, /* isSameOrigin= */ true);
        assertPostLoadLockExpiresAfterDelay(delegate);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testSameOriginMinimization_BackgroundTabNavigationLocksControls() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        // The window's controls offsets follow the foreground tab, so they say nothing about a
        // background tab. Its navigation takes the lock.
        hideTab(TabHidingType.CHANGED_TABS);
        NavigationHandle navigation = startNavigation(destinationUrl);

        clearInvocations(mConstraintsHelperJniMock);
        mTab.show(TabSelectionType.FROM_USER);
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verifyControlsLockedShown();

        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION + ":arm/minimize_omnibox")
    public void testSameOriginMinimization_MinimizeOmniboxArmNeverTriggers() {
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(JUnitTestGURLs.BLUE_1);
        assertSameOriginNavigationLocksControls(delegate);
    }

    /**
     * Control classifies a hidden-toolbar same-origin navigation like arm=hide_on_same_origin_nav
     * would.
     */
    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testNavigationType_ControlSameOriginFromHidden() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);
        HistogramWatcher watcher = expectNavigationType(NavigationType.SAME_ORIGIN_FROM_HIDDEN);

        NavigationHandle navigation = startNavigation(destinationUrl);
        // Control still takes the load lock and shows the Omnibox.
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verifyControlsLockedShown();
        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);

        watcher.assertExpected();
    }

    /** arm=hide_on_same_origin_nav keeps the Omnibox hidden and records the Control bucket. */
    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testNavigationType_HideOnSameOriginNavArmSameOriginFromHidden() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);
        HistogramWatcher watcher = expectNavigationType(NavigationType.SAME_ORIGIN_FROM_HIDDEN);

        NavigationHandle navigation = startNavigation(destinationUrl);
        // arm=hide_on_same_origin_nav skipped the load lock, so the Omnibox can stay hidden.
        assertEquals(BrowserControlsState.BOTH, delegate.calculateVisibilityConstraints());
        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);

        watcher.assertExpected();
    }

    /** arm=hide_on_same_origin_nav: a tab hide during the load is not the slow-load fallback. */
    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testNavigationType_TabHiddenMidNavigationIsNotFallback() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        createWiredHiddenControlsDelegate(sourceUrl);
        HistogramWatcher watcher = expectNavigationType(NavigationType.SAME_ORIGIN_FROM_HIDDEN);

        NavigationHandle navigation = startNavigation(destinationUrl);
        hideTab(TabHidingType.ACTIVITY_HIDDEN);
        mTab.show(TabSelectionType.FROM_USER);
        // The load lock already shows the Omnibox, so a later timer does not count as the fallback.
        ShadowSystemClock.advanceBy(FALLBACK_SHOW_AFTER_MS, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);

        watcher.assertExpected();
    }

    /** arm=hide_on_same_origin_nav with a fallback delay of 0 never starts the fallback timer. */
    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION + ":fallback_show_after_ms/0")
    public void testNavigationType_ZeroFallbackDelayIsNotFallback() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        createWiredHiddenControlsDelegate(sourceUrl);
        HistogramWatcher watcher = expectNavigationType(NavigationType.SAME_ORIGIN_FROM_HIDDEN);

        NavigationHandle navigation = startNavigation(destinationUrl);
        // No slow-load timer was started, so none fires.
        ShadowSystemClock.advanceBy(FALLBACK_SHOW_AFTER_MS, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);

        watcher.assertExpected();
    }

    /** A visible toolbar at start is bucket 1, even though the origin matches. */
    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testNavigationType_SameOriginFromVisible() {
        HistogramWatcher watcher = expectNavigationType(NavigationType.SAME_ORIGIN_FROM_VISIBLE);
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        // Controls are fully visible rather than off-screen.
        createWiredDelegate(sourceUrl, /* topControlsOffset= */ 0, Function.identity());

        NavigationHandle navigation = startNavigation(destinationUrl);
        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);

        watcher.assertExpected();
    }

    /**
     * Control: a same-origin navigation that starts during the load lock of the previous page is
     * bucket 1, like any other navigation that starts with the toolbar visible.
     */
    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testNavigationType_ControlStartedDuringLoadLockIsFromVisible() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL firstDestinationUrl = JUnitTestGURLs.BLUE_2;
        GURL secondDestinationUrl = JUnitTestGURLs.BLUE_3;
        // Controls are fully visible rather than off-screen.
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredDelegate(sourceUrl, /* topControlsOffset= */ 0, Function.identity());
        // Both navigations start with the toolbar visible.
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecordTimes(
                                NAVIGATION_TYPE_HISTOGRAM,
                                NavigationType.SAME_ORIGIN_FROM_VISIBLE,
                                2)
                        .build();

        NavigationHandle firstNavigation =
                startNavigation(firstDestinationUrl, /* navigationId= */ 1L);
        finishNavigation(firstNavigation, firstDestinationUrl, /* isSameOrigin= */ true);
        // The first page committed, and its load lock still holds the Omnibox visible.
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());

        // The user taps a link before the load lock ends: the clock does not advance.
        NavigationHandle secondNavigation =
                startNavigation(secondDestinationUrl, /* navigationId= */ 2L);
        finishNavigation(secondNavigation, secondDestinationUrl, /* isSameOrigin= */ true);

        watcher.assertExpected();
    }

    /** arm=hide_on_same_origin_nav classifies a start during the load lock like Control. */
    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testNavigationType_HideOnSameOriginNavArmStartedDuringLoadLockIsFromVisible() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL firstDestinationUrl = JUnitTestGURLs.BLUE_2;
        GURL secondDestinationUrl = JUnitTestGURLs.BLUE_3;
        // Controls are fully visible, so the first navigation takes the load lock in this arm too.
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredDelegate(sourceUrl, /* topControlsOffset= */ 0, Function.identity());
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecordTimes(
                                NAVIGATION_TYPE_HISTOGRAM,
                                NavigationType.SAME_ORIGIN_FROM_VISIBLE,
                                2)
                        .build();

        NavigationHandle firstNavigation =
                startNavigation(firstDestinationUrl, /* navigationId= */ 1L);
        finishNavigation(firstNavigation, firstDestinationUrl, /* isSameOrigin= */ true);
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());

        NavigationHandle secondNavigation =
                startNavigation(secondDestinationUrl, /* navigationId= */ 2L);
        finishNavigation(secondNavigation, secondDestinationUrl, /* isSameOrigin= */ true);

        watcher.assertExpected();
    }

    /**
     * A toolbar that is locked for another reason stays bucket 4, also while the load lock is
     * active.
     */
    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testNavigationType_OtherLockDuringLoadLockIsNotCandidate() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL firstDestinationUrl = JUnitTestGURLs.BLUE_2;
        GURL secondDestinationUrl = JUnitTestGURLs.BLUE_3;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredDelegate(sourceUrl, /* topControlsOffset= */ 0, Function.identity());
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                NAVIGATION_TYPE_HISTOGRAM, NavigationType.SAME_ORIGIN_FROM_VISIBLE)
                        .expectIntRecord(
                                NAVIGATION_TYPE_HISTOGRAM, NavigationType.SAME_ORIGIN_NOT_CANDIDATE)
                        .build();

        NavigationHandle firstNavigation =
                startNavigation(firstDestinationUrl, /* navigationId= */ 1L);
        finishNavigation(firstNavigation, firstDestinationUrl, /* isSameOrigin= */ true);

        // An editable field takes focus while the load lock is still active.
        delegate.onNodeAttributeUpdated(/* editable= */ true, /* password= */ false);
        NavigationHandle secondNavigation =
                startNavigation(secondDestinationUrl, /* navigationId= */ 2L);
        finishNavigation(secondNavigation, secondDestinationUrl, /* isSameOrigin= */ true);

        watcher.assertExpected();
    }

    /**
     * A second navigation that starts while the first is still in flight is bucket 1: the load lock
     * of the first is active, even though the toolbar has not moved into view yet.
     */
    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testNavigationType_OverlappingNavigationDuringLoadLockIsFromVisible() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL firstDestinationUrl = JUnitTestGURLs.BLUE_2;
        GURL secondDestinationUrl = JUnitTestGURLs.BLUE_3;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                NAVIGATION_TYPE_HISTOGRAM, NavigationType.SAME_ORIGIN_FROM_HIDDEN)
                        .expectIntRecord(
                                NAVIGATION_TYPE_HISTOGRAM, NavigationType.SAME_ORIGIN_FROM_VISIBLE)
                        .build();

        NavigationHandle firstNavigation =
                startNavigation(firstDestinationUrl, /* navigationId= */ 1L);
        // The toolbar offset still reads as off screen, but the Omnibox is locked SHOWN.
        NavigationHandle secondNavigation =
                startNavigation(secondDestinationUrl, /* navigationId= */ 2L);
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        finishNavigation(firstNavigation, firstDestinationUrl, /* isSameOrigin= */ true);
        finishNavigation(secondNavigation, secondDestinationUrl, /* isSameOrigin= */ true);

        watcher.assertExpected();
    }

    /** A same-origin start that redirects cross-origin before commit is bucket 0. */
    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testNavigationType_SameOriginRedirectedCrossOriginIsCrossOrigin() {
        HistogramWatcher watcher = expectNavigationType(NavigationType.CROSS_ORIGIN);
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        GURL crossOriginRedirectUrl = JUnitTestGURLs.RED_1;
        createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(destinationUrl);
        redirectNavigation(navigation, crossOriginRedirectUrl);
        finishNavigation(navigation, crossOriginRedirectUrl, /* isSameOrigin= */ false);

        watcher.assertExpected();
    }

    /**
     * arm=hide_on_same_origin_nav only. The slow-load fallback shows the toolbar before commit:
     * bucket 3.
     */
    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testNavigationType_FallbackShownBeforeCommit() {
        HistogramWatcher watcher =
                expectNavigationType(NavigationType.SAME_ORIGIN_FALLBACK_SHOWN_ON_SLOW_LOAD);
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(destinationUrl);
        // Reach fallback_show_after_ms while the navigation is still in flight.
        ShadowSystemClock.advanceBy(FALLBACK_SHOW_AFTER_MS, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);

        watcher.assertExpected();
    }

    /**
     * arm=hide_on_same_origin_nav: the user reveals the toolbar before the fallback timer fires.
     * Not a fallback.
     */
    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testNavigationType_UserRevealBeforeFallbackTimerIsNotFallback() {
        HistogramWatcher watcher = expectNavigationType(NavigationType.SAME_ORIGIN_FROM_HIDDEN);
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(destinationUrl);
        // The user scrolls up to reveal the Omnibox while the load is still in flight.
        when(mBrowserControlsStateProvider.getTopControlOffset()).thenReturn(-14);
        TabBrowserControlsOffsetHelper.get(mTab)
                .setOffsets(
                        /* topControlsOffset= */ -14,
                        /* contentOffset= */ 42,
                        /* topControlsMinHeightOffset= */ 0,
                        /* bottomControlsOffset= */ 0,
                        /* bottomControlsMinHeightOffset= */ 0);
        // The timer fires, but the toolbar is already partly visible.
        ShadowSystemClock.advanceBy(FALLBACK_SHOW_AFTER_MS, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);

        watcher.assertExpected();
    }

    /**
     * arm=hide_on_same_origin_nav: another navigation holds the load lock when the timer fires. Not
     * a fallback.
     */
    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testNavigationType_FallbackTimerDuringLoadLockIsNotFallback() {
        HistogramWatcher watcher = expectNavigationType(NavigationType.SAME_ORIGIN_FROM_HIDDEN);
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle keptHidden = startNavigation(destinationUrl, /* navigationId= */ 1L);
        // An overlapping cross-origin navigation takes the load lock and shows the Omnibox. It
        // stays in flight, so that only the first navigation records a sample. Its initiator
        // origin is never read, so it is built without withInitiatorOrigin().
        NavigationHandle crossOrigin =
                rendererInitiated(JUnitTestGURLs.RED_1, PageTransition.LINK)
                        .setNavigationId(2L)
                        .build();
        mWebContentsObserver.didStartNavigationInPrimaryMainFrame(crossOrigin);
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        // The timer fires, but the load lock already shows the Omnibox.
        ShadowSystemClock.advanceBy(FALLBACK_SHOW_AFTER_MS, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        finishNavigation(keptHidden, destinationUrl, /* isSameOrigin= */ true);

        watcher.assertExpected();
    }

    /** arm=hide_on_same_origin_nav: a cross-origin commit wins over the slow-load fallback. */
    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testNavigationType_FallbackThenCrossOriginRedirectIsCrossOrigin() {
        HistogramWatcher watcher = expectNavigationType(NavigationType.CROSS_ORIGIN);
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        GURL crossOriginRedirectUrl = JUnitTestGURLs.RED_1;
        createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(destinationUrl);
        // The slow-load fallback shows the Omnibox, then the navigation redirects.
        ShadowSystemClock.advanceBy(FALLBACK_SHOW_AFTER_MS, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        redirectNavigation(navigation, crossOriginRedirectUrl);
        finishNavigation(navigation, crossOriginRedirectUrl, /* isSameOrigin= */ false);

        watcher.assertExpected();
    }

    /**
     * arm=hide_on_same_origin_nav: the user reveals the toolbar and the page commits before the
     * fallback timer.
     */
    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testNavigationType_UserRevealThenCommitIsFromHidden() {
        HistogramWatcher watcher = expectNavigationType(NavigationType.SAME_ORIGIN_FROM_HIDDEN);
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(destinationUrl);
        // The user scrolls up to reveal the Omnibox while the load is still in flight.
        when(mBrowserControlsStateProvider.getTopControlOffset()).thenReturn(-14);
        TabBrowserControlsOffsetHelper.get(mTab)
                .setOffsets(
                        /* topControlsOffset= */ -14,
                        /* contentOffset= */ 42,
                        /* topControlsMinHeightOffset= */ 0,
                        /* bottomControlsOffset= */ 0,
                        /* bottomControlsMinHeightOffset= */ 0);
        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);

        // The commit re-check snaps the Omnibox to shown without animation and locks it, but the
        // navigation still started hidden.
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verifyControlsShownWithoutAnimation();
        watcher.assertExpected();
    }

    /** The minimize_omnibox arm takes the load lock and classifies like Control. */
    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION + ":arm/minimize_omnibox")
    public void testNavigationType_MinimizeOmniboxArmSameOriginFromHidden() {
        HistogramWatcher watcher = expectNavigationType(NavigationType.SAME_ORIGIN_FROM_HIDDEN);
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        TabStateBrowserControlsVisibilityDelegate delegate =
                createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(destinationUrl);
        assertEquals(BrowserControlsState.SHOWN, delegate.calculateVisibilityConstraints());
        verifyControlsLockedShown();
        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);

        watcher.assertExpected();
    }

    /** A hidden toolbar with a navigation that is not a candidate, such as a reload: bucket 4. */
    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testNavigationType_NotCandidateFromHiddenToolbar() {
        HistogramWatcher watcher = expectNavigationType(NavigationType.SAME_ORIGIN_NOT_CANDIDATE);
        GURL url = JUnitTestGURLs.BLUE_1;
        createWiredHiddenControlsDelegate(url);

        // A browser reload, for example from the toolbar or pull-to-refresh.
        NavigationHandle navigation = startReloadNavigation(url, /* navigationId= */ 0L);
        finishNavigation(navigation, url, /* isSameOrigin= */ true);

        watcher.assertExpected();
    }

    /** A navigation that is not a candidate is bucket 4 with a visible toolbar too. */
    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testNavigationType_NotCandidateFromVisibleToolbar() {
        HistogramWatcher watcher = expectNavigationType(NavigationType.SAME_ORIGIN_NOT_CANDIDATE);
        GURL url = JUnitTestGURLs.BLUE_1;
        // Controls are fully visible rather than off-screen.
        createWiredDelegate(url, /* topControlsOffset= */ 0, Function.identity());

        NavigationHandle navigation = startReloadNavigation(url, /* navigationId= */ 0L);
        finishNavigation(navigation, url, /* isSameOrigin= */ true);

        watcher.assertExpected();
    }

    /** A navigation in a background tab is not a candidate: bucket 4. */
    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testNavigationType_BackgroundTabWithHiddenToolbarIsNotCandidate() {
        HistogramWatcher watcher = expectNavigationType(NavigationType.SAME_ORIGIN_NOT_CANDIDATE);
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        // The window's toolbar reads as scrolled off screen.
        createWiredHiddenControlsDelegate(sourceUrl);
        // The tab goes to the background, so that reading now belongs to another tab.
        hideTab(TabHidingType.CHANGED_TABS);

        NavigationHandle navigation = startNavigation(destinationUrl);
        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);

        watcher.assertExpected();
    }

    /** A background tab is bucket 4 as well when the window's toolbar reads as visible. */
    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testNavigationType_BackgroundTabWithVisibleToolbarIsNotCandidate() {
        HistogramWatcher watcher = expectNavigationType(NavigationType.SAME_ORIGIN_NOT_CANDIDATE);
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        // The window's toolbar reads as fully visible.
        createWiredDelegate(sourceUrl, /* topControlsOffset= */ 0, Function.identity());
        hideTab(TabHidingType.CHANGED_TABS);

        NavigationHandle navigation = startNavigation(destinationUrl);
        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);

        watcher.assertExpected();
    }

    /** A same-document navigation records nothing. */
    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testNavigationType_SameDocumentNavigationNotRecorded() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder().expectNoRecords(NAVIGATION_TYPE_HISTOGRAM).build();
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle navigation =
                rendererInitiated(destinationUrl, PageTransition.LINK)
                        .setIsSameDocument(true)
                        .build();
        mWebContentsObserver.didStartNavigationInPrimaryMainFrame(navigation);
        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);

        watcher.assertExpected();
    }

    /**
     * A WebContents swap drops the pending navigations, so a navigation of the old WebContents that
     * still finishes records nothing.
     */
    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testNavigationType_WebContentsSwapClearsPendingNavigations() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder().expectNoRecords(NAVIGATION_TYPE_HISTOGRAM).build();
        createWiredHiddenControlsDelegate(JUnitTestGURLs.BLUE_1);
        InterceptNavigationDelegateTabHelper.getFromTab(mTab).destroy();
        doAnswer(invocation -> mock((Class<?>) invocation.getArgument(0)))
                .when(mWebContents)
                .getOrSetUserData(any(), any());
        doAnswer(invocation -> mock((Class<?>) invocation.getArgument(0)))
                .when(mOtherWebContents)
                .getOrSetUserData(any(), any());
        for (TabObserver observer : mTab.getTabObservers()) {
            observer.onContentChanged(mTab);
        }

        NavigationHandle navigation = startNavigation(JUnitTestGURLs.BLUE_2);
        // The slow-load fallback fires, so the navigation is pending as "fallback shown".
        ShadowSystemClock.advanceBy(FALLBACK_SHOW_AFTER_MS, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();

        mTab.setWebContentsOverrideForTesting(mOtherWebContents);
        for (TabObserver observer : mTab.getTabObservers()) {
            observer.onContentChanged(mTab);
        }
        finishNavigation(navigation, JUnitTestGURLs.BLUE_2, /* isSameOrigin= */ true);

        watcher.assertExpected();
    }

    /** Tabs outside the browser app (Custom Tabs, TWAs, WebAPKs) record nothing. */
    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testNavigationType_OutsideBrowserNotRecorded() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder().expectNoRecords(NAVIGATION_TYPE_HISTOGRAM).build();
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        createWiredHiddenControlsDelegate(sourceUrl);
        mTab.setIsTabInBrowser(false);

        NavigationHandle navigation = startNavigation(destinationUrl);
        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);

        watcher.assertExpected();
    }

    /**
     * A navigation that starts in a tab outside the browser app records nothing, even if the tab
     * moves to the browser app (for example "Open in Chrome") before the navigation finishes.
     */
    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testNavigationType_StartedOutsideBrowserThenReparentedNotRecorded() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder().expectNoRecords(NAVIGATION_TYPE_HISTOGRAM).build();
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        createWiredHiddenControlsDelegate(sourceUrl);
        mTab.setIsTabInBrowser(false);

        NavigationHandle navigation = startNavigation(destinationUrl);
        // The tab is in the browser app at finish, so only the missing entry stops the record.
        mTab.setIsTabInBrowser(true);
        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);

        watcher.assertExpected();
    }

    /** Navigations on an automotive device record nothing. */
    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testNavigationType_AutomotiveNotRecorded() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder().expectNoRecords(NAVIGATION_TYPE_HISTOGRAM).build();
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        createWiredHiddenControlsDelegate(sourceUrl);
        DeviceInfo.setIsAutomotiveForTesting(true);

        NavigationHandle navigation = startNavigation(destinationUrl);
        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);

        watcher.assertExpected();
    }

    /** An uncommitted finish (e.g. 204, download, abort) records nothing. */
    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testNavigationType_UncommittedNavigationNotRecorded() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder().expectNoRecords(NAVIGATION_TYPE_HISTOGRAM).build();
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        createWiredHiddenControlsDelegate(sourceUrl);

        NavigationHandle navigation = startNavigation(destinationUrl);
        finishNavigation(
                navigation,
                destinationUrl,
                /* hasCommitted= */ false,
                /* isSameOrigin= */ true,
                /* isErrorPage= */ false);

        watcher.assertExpected();
    }

    // Android.SameOriginMinimization.PostNavTimeTo{Action} tests.

    /** A Back from the browser UI on a from-visible page records the time since the commit. */
    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testPostNavTime_BackOnFromVisiblePage() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        createWiredDelegate(sourceUrl, /* topControlsOffset= */ 0, Function.identity());
        HistogramWatcher watcher = expectPostNavTime(POST_NAV_TIME_TO_BACK_HISTOGRAM, 3000);

        // The measured page commits as SAME_ORIGIN_FROM_VISIBLE.
        NavigationHandle navigation = startNavigation(destinationUrl, /* navigationId= */ 1L);
        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);

        ShadowSystemClock.advanceBy(3000, TimeUnit.MILLISECONDS);
        startHistoryNavigation(sourceUrl, /* isBack= */ true, /* navigationId= */ 2L);

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testPostNavTime_BackOnFromHiddenPage() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        createWiredHiddenControlsDelegate(sourceUrl);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                NAVIGATION_TYPE_HISTOGRAM, NavigationType.SAME_ORIGIN_FROM_HIDDEN)
                        .expectIntRecord(POST_NAV_TIME_TO_BACK_HISTOGRAM, 3000)
                        .build();

        commitSameOriginPage(JUnitTestGURLs.BLUE_2, /* navigationId= */ 1L);
        ShadowSystemClock.advanceBy(3000, TimeUnit.MILLISECONDS);
        startHistoryNavigation(sourceUrl, /* isBack= */ true, /* navigationId= */ 2L);

        watcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testPostNavTime_BackOnFromHiddenPageInControl() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        createWiredHiddenControlsDelegate(sourceUrl);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                NAVIGATION_TYPE_HISTOGRAM, NavigationType.SAME_ORIGIN_FROM_HIDDEN)
                        .expectIntRecord(POST_NAV_TIME_TO_BACK_HISTOGRAM, 3000)
                        .build();

        commitSameOriginPage(JUnitTestGURLs.BLUE_2, /* navigationId= */ 1L);
        ShadowSystemClock.advanceBy(3000, TimeUnit.MILLISECONDS);
        startHistoryNavigation(sourceUrl, /* isBack= */ true, /* navigationId= */ 2L);

        watcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testPostNavTime_AppBackgrounded() {
        createWiredDelegate(JUnitTestGURLs.BLUE_1, /* topControlsOffset= */ 0, Function.identity());
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(POST_NAV_TIME_TO_APP_BACKGROUNDED_HISTOGRAM, 3000)
                        .expectNoRecords(POST_NAV_TIME_TO_BACK_HISTOGRAM)
                        .build();

        commitSameOriginPage(JUnitTestGURLs.BLUE_2, /* navigationId= */ 1L);
        ShadowSystemClock.advanceBy(3000, TimeUnit.MILLISECONDS);
        hideTab(TabHidingType.ACTIVITY_HIDDEN);

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testPostNavTime_AppBackgroundedOnFromHiddenPage() {
        createWiredHiddenControlsDelegate(JUnitTestGURLs.BLUE_1);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                NAVIGATION_TYPE_HISTOGRAM, NavigationType.SAME_ORIGIN_FROM_HIDDEN)
                        .expectIntRecord(POST_NAV_TIME_TO_APP_BACKGROUNDED_HISTOGRAM, 3000)
                        .expectNoRecords(POST_NAV_TIME_TO_BACK_HISTOGRAM)
                        .build();

        commitSameOriginPage(JUnitTestGURLs.BLUE_2, /* navigationId= */ 1L);
        ShadowSystemClock.advanceBy(3000, TimeUnit.MILLISECONDS);
        hideTab(TabHidingType.ACTIVITY_HIDDEN);

        watcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testPostNavTime_AppBackgroundedAtLimitRecordsNothing() {
        createWiredDelegate(JUnitTestGURLs.BLUE_1, /* topControlsOffset= */ 0, Function.identity());
        HistogramWatcher watcher = expectNoPostNavTime();

        commitSameOriginPage(JUnitTestGURLs.BLUE_2, /* navigationId= */ 1L);
        ShadowSystemClock.advanceBy(15_000, TimeUnit.MILLISECONDS);
        hideTab(TabHidingType.ACTIVITY_HIDDEN);

        watcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testPostNavTime_PageStartedBackRecordsNothing() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        createWiredDelegate(sourceUrl, /* topControlsOffset= */ 0, Function.identity());
        HistogramWatcher watcher = expectNoPostNavTime();

        commitSameOriginPage(JUnitTestGURLs.BLUE_2, /* navigationId= */ 1L);
        ShadowSystemClock.advanceBy(3000, TimeUnit.MILLISECONDS);
        // The page calls history.back().
        NavigationHandle navigation =
                rendererInitiated(sourceUrl, PageTransition.LINK | PageTransition.FORWARD_BACK)
                        .setIsBack(true)
                        .setNavigationId(2L)
                        .build();
        mWebContentsObserver.didStartNavigationInPrimaryMainFrame(navigation);

        watcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testPostNavTime_ActionJustBeforeLimitRecords() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        createWiredDelegate(sourceUrl, /* topControlsOffset= */ 0, Function.identity());
        HistogramWatcher watcher = expectPostNavTime(POST_NAV_TIME_TO_BACK_HISTOGRAM, 14_999);

        commitSameOriginPage(JUnitTestGURLs.BLUE_2, /* navigationId= */ 1L);
        ShadowSystemClock.advanceBy(14_999, TimeUnit.MILLISECONDS);
        startHistoryNavigation(sourceUrl, /* isBack= */ true, /* navigationId= */ 2L);

        watcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testPostNavTime_ActionAtLimitRecordsNothing() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        createWiredDelegate(sourceUrl, /* topControlsOffset= */ 0, Function.identity());
        HistogramWatcher watcher = expectNoPostNavTime();

        commitSameOriginPage(JUnitTestGURLs.BLUE_2, /* navigationId= */ 1L);
        ShadowSystemClock.advanceBy(15_000, TimeUnit.MILLISECONDS);
        startHistoryNavigation(sourceUrl, /* isBack= */ true, /* navigationId= */ 2L);

        watcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testPostNavTime_SecondBackOnSamePageRecordsNothing() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        createWiredDelegate(sourceUrl, /* topControlsOffset= */ 0, Function.identity());
        HistogramWatcher watcher = expectPostNavTime(POST_NAV_TIME_TO_BACK_HISTOGRAM, 3000);

        commitSameOriginPage(JUnitTestGURLs.BLUE_2, /* navigationId= */ 1L);
        ShadowSystemClock.advanceBy(3000, TimeUnit.MILLISECONDS);
        // The first Back does not commit, so the measured page stays on screen.
        NavigationHandle firstBack =
                startHistoryNavigation(sourceUrl, /* isBack= */ true, /* navigationId= */ 2L);
        finishNavigation(
                firstBack,
                sourceUrl,
                /* hasCommitted= */ false,
                /* isSameOrigin= */ true,
                /* isErrorPage= */ false);
        ShadowSystemClock.advanceBy(2000, TimeUnit.MILLISECONDS);
        startHistoryNavigation(sourceUrl, /* isBack= */ true, /* navigationId= */ 3L);

        watcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testPostNavTime_BackAfterAppBackgroundedRecordsNothing() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        createWiredDelegate(sourceUrl, /* topControlsOffset= */ 0, Function.identity());
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(POST_NAV_TIME_TO_APP_BACKGROUNDED_HISTOGRAM, 3000)
                        .expectNoRecords(POST_NAV_TIME_TO_BACK_HISTOGRAM)
                        .build();

        commitSameOriginPage(JUnitTestGURLs.BLUE_2, /* navigationId= */ 1L);
        ShadowSystemClock.advanceBy(3000, TimeUnit.MILLISECONDS);
        hideTab(TabHidingType.ACTIVITY_HIDDEN);
        ShadowSystemClock.advanceBy(5000, TimeUnit.MILLISECONDS);
        startHistoryNavigation(sourceUrl, /* isBack= */ true, /* navigationId= */ 2L);

        watcher.assertExpected();
    }

    /** A tab switch ends the measurement without a sample. */
    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testPostNavTime_TabSwitchStopsWithoutRecord() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        createWiredDelegate(sourceUrl, /* topControlsOffset= */ 0, Function.identity());
        HistogramWatcher watcher = expectNoPostNavTime();

        commitSameOriginPage(JUnitTestGURLs.BLUE_2, /* navigationId= */ 1L);
        ShadowSystemClock.advanceBy(2000, TimeUnit.MILLISECONDS);
        hideTab(TabHidingType.CHANGED_TABS);
        ShadowSystemClock.advanceBy(3000, TimeUnit.MILLISECONDS);
        startHistoryNavigation(sourceUrl, /* isBack= */ true, /* navigationId= */ 2L);

        watcher.assertExpected();
    }

    /** Opening the tab switcher ends the measurement without a sample. */
    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testPostNavTime_TabSwitcherStopsWithoutRecord() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        createWiredDelegate(sourceUrl, /* topControlsOffset= */ 0, Function.identity());
        HistogramWatcher watcher = expectNoPostNavTime();

        commitSameOriginPage(JUnitTestGURLs.BLUE_2, /* navigationId= */ 1L);
        ShadowSystemClock.advanceBy(2000, TimeUnit.MILLISECONDS);
        hideTab(TabHidingType.TAB_SWITCHER_SHOWN);
        ShadowSystemClock.advanceBy(3000, TimeUnit.MILLISECONDS);
        startHistoryNavigation(sourceUrl, /* isBack= */ true, /* navigationId= */ 2L);

        watcher.assertExpected();
    }

    /** A tab that detaches from its activity ends the measurement without a sample. */
    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testPostNavTime_DetachStopsWithoutRecord() {
        createWiredDelegate(JUnitTestGURLs.BLUE_1, /* topControlsOffset= */ 0, Function.identity());
        HistogramWatcher watcher = expectNoPostNavTime();

        commitSameOriginPage(JUnitTestGURLs.BLUE_2, /* navigationId= */ 1L);
        ShadowSystemClock.advanceBy(2000, TimeUnit.MILLISECONDS);
        // For example the tab moves to another window. No onHidden() is sent.
        mTab.updateAttachment(/* window= */ null, /* tabDelegateFactory= */ null);
        ShadowSystemClock.advanceBy(3000, TimeUnit.MILLISECONDS);
        hideTab(TabHidingType.ACTIVITY_HIDDEN);

        watcher.assertExpected();
    }

    /** A renderer crash ends the measurement without a sample. */
    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testPostNavTime_CrashStopsWithoutRecord() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        createWiredDelegate(sourceUrl, /* topControlsOffset= */ 0, Function.identity());
        HistogramWatcher watcher = expectNoPostNavTime();

        commitSameOriginPage(JUnitTestGURLs.BLUE_2, /* navigationId= */ 1L);
        ShadowSystemClock.advanceBy(2000, TimeUnit.MILLISECONDS);
        for (TabObserver observer : mTab.getTabObservers()) {
            observer.onCrash(mTab);
        }
        ShadowSystemClock.advanceBy(3000, TimeUnit.MILLISECONDS);
        startHistoryNavigation(sourceUrl, /* isBack= */ true, /* navigationId= */ 2L);

        watcher.assertExpected();
    }

    /** A page that commits after its tab was hidden is not measured. */
    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testPostNavTime_NotStartedWhenTabHiddenAtCommit() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        createWiredDelegate(sourceUrl, /* topControlsOffset= */ 0, Function.identity());
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                NAVIGATION_TYPE_HISTOGRAM, NavigationType.SAME_ORIGIN_FROM_VISIBLE)
                        .expectNoRecords(POST_NAV_TIME_TO_BACK_HISTOGRAM)
                        .expectNoRecords(POST_NAV_TIME_TO_APP_BACKGROUNDED_HISTOGRAM)
                        .build();

        NavigationHandle navigation = startNavigation(destinationUrl, /* navigationId= */ 1L);
        // The user switches tabs before the page commits.
        hideTab(TabHidingType.CHANGED_TABS);
        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);
        ShadowSystemClock.advanceBy(3000, TimeUnit.MILLISECONDS);
        startHistoryNavigation(sourceUrl, /* isBack= */ true, /* navigationId= */ 2L);

        watcher.assertExpected();
    }

    /** A page that commits after its tab was detached from the activity is not measured. */
    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testPostNavTime_NotStartedWhenTabDetachedAtCommit() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        createWiredDelegate(sourceUrl, /* topControlsOffset= */ 0, Function.identity());
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                NAVIGATION_TYPE_HISTOGRAM, NavigationType.SAME_ORIGIN_FROM_VISIBLE)
                        .expectNoRecords(POST_NAV_TIME_TO_BACK_HISTOGRAM)
                        .expectNoRecords(POST_NAV_TIME_TO_APP_BACKGROUNDED_HISTOGRAM)
                        .build();

        NavigationHandle navigation = startNavigation(destinationUrl, /* navigationId= */ 1L);
        mTab.updateAttachment(/* window= */ null, /* tabDelegateFactory= */ null);
        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);
        ShadowSystemClock.advanceBy(3000, TimeUnit.MILLISECONDS);
        startHistoryNavigation(sourceUrl, /* isBack= */ true, /* navigationId= */ 2L);

        watcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testPostNavTime_NotStartedForCrossOriginPage() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL crossOriginUrl = JUnitTestGURLs.RED_1;
        createWiredDelegate(sourceUrl, /* topControlsOffset= */ 0, Function.identity());
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(NAVIGATION_TYPE_HISTOGRAM, NavigationType.CROSS_ORIGIN)
                        .expectNoRecords(POST_NAV_TIME_TO_BACK_HISTOGRAM)
                        .expectNoRecords(POST_NAV_TIME_TO_APP_BACKGROUNDED_HISTOGRAM)
                        .build();

        NavigationHandle navigation = startNavigation(crossOriginUrl, /* navigationId= */ 1L);
        finishNavigation(navigation, crossOriginUrl, /* isSameOrigin= */ false);
        ShadowSystemClock.advanceBy(3000, TimeUnit.MILLISECONDS);
        startHistoryNavigation(sourceUrl, /* isBack= */ true, /* navigationId= */ 2L);

        watcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testPostNavTime_NotStartedForNotCandidatePage() {
        GURL url = JUnitTestGURLs.BLUE_1;
        createWiredDelegate(url, /* topControlsOffset= */ 0, Function.identity());
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                NAVIGATION_TYPE_HISTOGRAM, NavigationType.SAME_ORIGIN_NOT_CANDIDATE)
                        .expectNoRecords(POST_NAV_TIME_TO_BACK_HISTOGRAM)
                        .expectNoRecords(POST_NAV_TIME_TO_APP_BACKGROUNDED_HISTOGRAM)
                        .build();

        // A browser reload is not a candidate.
        NavigationHandle navigation = startReloadNavigation(url, /* navigationId= */ 1L);
        finishNavigation(navigation, url, /* isSameOrigin= */ true);
        ShadowSystemClock.advanceBy(3000, TimeUnit.MILLISECONDS);
        startHistoryNavigation(url, /* isBack= */ true, /* navigationId= */ 2L);

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(MINIMIZATION_WITH_FALLBACK_PARAM)
    public void testPostNavTime_NotStartedForFallbackShownPage() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        createWiredHiddenControlsDelegate(sourceUrl);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                NAVIGATION_TYPE_HISTOGRAM,
                                NavigationType.SAME_ORIGIN_FALLBACK_SHOWN_ON_SLOW_LOAD)
                        .expectNoRecords(POST_NAV_TIME_TO_BACK_HISTOGRAM)
                        .expectNoRecords(POST_NAV_TIME_TO_APP_BACKGROUNDED_HISTOGRAM)
                        .build();

        NavigationHandle navigation = startNavigation(destinationUrl, /* navigationId= */ 1L);
        // Reach fallback_show_after_ms while the navigation is still in flight.
        ShadowSystemClock.advanceBy(FALLBACK_SHOW_AFTER_MS, TimeUnit.MILLISECONDS);
        ShadowLooper.runUiThreadTasks();
        finishNavigation(navigation, destinationUrl, /* isSameOrigin= */ true);
        ShadowSystemClock.advanceBy(3000, TimeUnit.MILLISECONDS);
        startHistoryNavigation(sourceUrl, /* isBack= */ true, /* navigationId= */ 2L);

        watcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testPostNavTime_CrossOriginCommitStops() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL crossOriginUrl = JUnitTestGURLs.RED_1;
        createWiredDelegate(sourceUrl, /* topControlsOffset= */ 0, Function.identity());
        HistogramWatcher watcher = expectNoPostNavTime();

        // The stopwatch starts for this page.
        commitSameOriginPage(JUnitTestGURLs.BLUE_2, /* navigationId= */ 1L);
        ShadowSystemClock.advanceBy(1000, TimeUnit.MILLISECONDS);
        // A cross-origin page replaces it.
        NavigationHandle navigation = startNavigation(crossOriginUrl, /* navigationId= */ 2L);
        finishNavigation(navigation, crossOriginUrl, /* isSameOrigin= */ false);
        ShadowSystemClock.advanceBy(1000, TimeUnit.MILLISECONDS);
        startHistoryNavigation(sourceUrl, /* isBack= */ true, /* navigationId= */ 3L);

        watcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testPostNavTime_SecondPageCountsFromItsOwnCommit() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        createWiredDelegate(sourceUrl, /* topControlsOffset= */ 0, Function.identity());
        HistogramWatcher watcher = expectPostNavTime(POST_NAV_TIME_TO_BACK_HISTOGRAM, 3000);

        commitSameOriginPage(JUnitTestGURLs.BLUE_2, /* navigationId= */ 1L);
        ShadowSystemClock.advanceBy(2000, TimeUnit.MILLISECONDS);
        commitSameOriginPage(JUnitTestGURLs.BLUE_3, /* navigationId= */ 2L);
        ShadowSystemClock.advanceBy(3000, TimeUnit.MILLISECONDS);
        startHistoryNavigation(sourceUrl, /* isBack= */ true, /* navigationId= */ 3L);

        watcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testPostNavTime_SameDocumentNavigationIgnored() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        GURL destinationUrl = JUnitTestGURLs.BLUE_2;
        createWiredDelegate(sourceUrl, /* topControlsOffset= */ 0, Function.identity());
        // Only the Back at 5 s records, and it counts from the original commit.
        HistogramWatcher watcher = expectPostNavTime(POST_NAV_TIME_TO_BACK_HISTOGRAM, 5000);

        commitSameOriginPage(destinationUrl, /* navigationId= */ 1L);
        ShadowSystemClock.advanceBy(2000, TimeUnit.MILLISECONDS);
        NavigationHandle sameDocumentBack =
                browserInitiated(destinationUrl, PageTransition.LINK | PageTransition.FORWARD_BACK)
                        .setIsBack(true)
                        .setIsSameDocument(true)
                        .setNavigationId(2L)
                        .build();
        mWebContentsObserver.didStartNavigationInPrimaryMainFrame(sameDocumentBack);
        finishNavigation(sameDocumentBack, destinationUrl, /* isSameOrigin= */ true);
        ShadowSystemClock.advanceBy(3000, TimeUnit.MILLISECONDS);
        startHistoryNavigation(sourceUrl, /* isBack= */ true, /* navigationId= */ 3L);

        watcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testPostNavTime_OutsideBrowserNotRecorded() {
        GURL sourceUrl = JUnitTestGURLs.BLUE_1;
        createWiredDelegate(sourceUrl, /* topControlsOffset= */ 0, Function.identity());
        // A Custom Tab, TWA or WebAPK.
        mTab.setIsTabInBrowser(false);
        HistogramWatcher watcher = expectNoPostNavTime();

        commitSameOriginPage(JUnitTestGURLs.BLUE_2, /* navigationId= */ 1L);
        ShadowSystemClock.advanceBy(3000, TimeUnit.MILLISECONDS);
        startHistoryNavigation(sourceUrl, /* isBack= */ true, /* navigationId= */ 2L);

        watcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void testPostNavTime_WebContentsSwapStops() {
        createWiredDelegate(JUnitTestGURLs.BLUE_1, /* topControlsOffset= */ 0, Function.identity());
        InterceptNavigationDelegateTabHelper.getFromTab(mTab).destroy();
        doAnswer(invocation -> mock((Class<?>) invocation.getArgument(0)))
                .when(mWebContents)
                .getOrSetUserData(any(), any());
        doAnswer(invocation -> mock((Class<?>) invocation.getArgument(0)))
                .when(mOtherWebContents)
                .getOrSetUserData(any(), any());
        for (TabObserver observer : mTab.getTabObservers()) {
            observer.onContentChanged(mTab);
        }
        HistogramWatcher watcher = expectNoPostNavTime();

        commitSameOriginPage(JUnitTestGURLs.BLUE_2, /* navigationId= */ 1L);
        ShadowSystemClock.advanceBy(3000, TimeUnit.MILLISECONDS);
        // The tab gets another WebContents, so the measured page is gone.
        mTab.setWebContentsOverrideForTesting(mOtherWebContents);
        for (TabObserver observer : mTab.getTabObservers()) {
            observer.onContentChanged(mTab);
        }
        hideTab(TabHidingType.ACTIVITY_HIDDEN);

        watcher.assertExpected();
    }

    HistogramWatcher expectBrowserControlLocked() {
        return HistogramWatcher.newBuilder()
                .expectBooleanRecord("Android.BrowserControls.LockedByTabState", true)
                .allowExtraRecordsForHistogramsAbove()
                .build();
    }

    private static HistogramWatcher expectNavigationType(@NavigationType int type) {
        return HistogramWatcher.newSingleRecordWatcher(NAVIGATION_TYPE_HISTOGRAM, type);
    }

    /** Commits a same-origin link navigation to {@code url}. */
    private void commitSameOriginPage(GURL url, long navigationId) {
        NavigationHandle navigation = startNavigation(url, navigationId);
        finishNavigation(navigation, url, /* isSameOrigin= */ true);
    }

    /** Expects exactly one sample of {@code timeMs} in one PostNavTimeTo{Action} histogram. */
    private static HistogramWatcher expectPostNavTime(String histogram, int timeMs) {
        return HistogramWatcher.newSingleRecordWatcher(histogram, timeMs);
    }

    /** Expects no sample in any PostNavTimeTo{Action} histogram. */
    private static HistogramWatcher expectNoPostNavTime() {
        return HistogramWatcher.newBuilder()
                .expectNoRecords(POST_NAV_TIME_TO_BACK_HISTOGRAM)
                .expectNoRecords(POST_NAV_TIME_TO_APP_BACKGROUNDED_HISTOGRAM)
                .build();
    }
}
