// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.os.Bundle;
import android.view.KeyEvent;

import org.jni_zero.JniUniquePtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.fullscreen.FullscreenOptions;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.UiAndroidFeatures;
import org.chromium.ui.base.WindowAndroid;

import java.util.List;

/** Unit tests for {@link ExclusiveAccessManager}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ExclusiveAccessManagerUnitTest {
    private static final FullscreenOptions SAVED_OPTIONS =
            new FullscreenOptions(
                    /* showNavigationBar= */ false, /* showStatusBar= */ true, /* displayId= */ 7);

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private ExclusiveAccessManager.Natives mJni;
    @Mock private FullscreenManager mFullscreenManager;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private Tab mTab;
    @Mock private WebContents mWebContents;
    @Mock private RenderFrameHost mMainFrame;
    @Mock private RenderFrameHost mRenderFrameHost;

    private final SettableNonNullObservableSupplier<Boolean> mPersistentModeSupplier =
            ObservableSuppliers.createNonNull(false);
    private JniUniquePtr<ExclusiveAccessManager.NativeExclusiveAccessManagerAndroid> mNativePtr;
    private ExclusiveAccessManager mManager;

    @Before
    public void setUp() {
        ExclusiveAccessManagerJni.setInstanceForTesting(mJni);
        // Created on init() so that destroy() releases it in every test.
        when(mJni.init(any(), any(), any(), any()))
                .thenAnswer(
                        invocation -> {
                            mNativePtr = JniUniquePtr.createForTesting(1L);
                            return mNativePtr;
                        });
        when(mFullscreenManager.getPersistentFullscreenModeSupplier())
                .thenReturn(mPersistentModeSupplier);
        when(mWebContents.getMainFrame()).thenReturn(mMainFrame);
        when(mJni.canEnterFullscreenModeForTab(any(), any())).thenReturn(true);
        mManager =
                new ExclusiveAccessManager(
                        mFullscreenManager, /* desktopWindowStateManager= */ null);
    }

    @After
    public void tearDown() {
        mManager.destroy();
    }

    private static Bundle createSavedState() {
        Bundle bundle = new Bundle();
        bundle.putParcelable(ExclusiveAccessManager.LATEST_FULLSCREEN_OPTIONS, SAVED_OPTIONS);
        return bundle;
    }

    private void initialize() {
        mManager.initialize(mTabModelSelector, mWindowAndroid, new ActivityTabProvider());
    }

    private TabModelObserver initializeAndCaptureTabModelObserver() {
        initialize();
        ArgumentCaptor<TabModelObserver> observerCaptor =
                ArgumentCaptor.forClass(TabModelObserver.class);
        verify(mTabModelSelector).addObserverToAllModels(observerCaptor.capture());
        return observerCaptor.getValue();
    }

    private void verifyNoFullscreenEntered() {
        verify(mJni, never()).forceActiveTab(any(), any());
        verify(mJni, never())
                .enterFullscreenModeForTab(any(), any(), anyBoolean(), anyBoolean(), anyLong());
    }

    @Test
    public void testSetFullscreenPendingState_reportsPendingBeforeInitialize() {
        mManager.setFullscreenPendingState(createSavedState());

        assertTrue(mManager.isFullscreenForTabOrPending(null));
    }

    @Test
    public void testSetFullscreenPendingState_nullBundle_notPending() {
        mManager.setFullscreenPendingState(null);

        assertFalse(mManager.isFullscreenForTabOrPending(null));
    }

    @Test
    public void testSetFullscreenPendingState_bundleWithoutOptions_notPending() {
        mManager.setFullscreenPendingState(new Bundle());

        assertFalse(mManager.isFullscreenForTabOrPending(null));
    }

    @Test
    public void testInitialize_notPending_doesNotEnterFullscreen() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        when(mTab.getWebContents()).thenReturn(mWebContents);

        initialize();

        verifyNoFullscreenEntered();
    }

    @Test
    public void testInitialize_pendingWithWebContents_reentersSavedFullscreen() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        when(mTab.getWebContents()).thenReturn(mWebContents);
        mManager.setFullscreenPendingState(createSavedState());

        initialize();

        verify(mJni).forceActiveTab(mNativePtr, mTab);
        verify(mJni)
                .enterFullscreenModeForTab(
                        mNativePtr,
                        mMainFrame,
                        SAVED_OPTIONS.showNavigationBar,
                        SAVED_OPTIONS.showStatusBar,
                        SAVED_OPTIONS.displayId);
        assertFalse(mManager.isFullscreenForTabOrPending(null));

        Bundle outState = new Bundle();
        mManager.saveFullscreenState(outState);
        assertEquals(
                SAVED_OPTIONS,
                outState.getParcelable(ExclusiveAccessManager.LATEST_FULLSCREEN_OPTIONS));
    }

    @Test
    public void testInitialize_pendingWithoutWebContents_doesNotEnterFullscreen() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        when(mTab.getWebContents()).thenReturn(null);
        mManager.setFullscreenPendingState(createSavedState());

        initialize();

        verifyNoFullscreenEntered();
        assertFalse(mManager.isFullscreenForTabOrPending(null));
    }

    @Test
    public void testInitialize_pendingWithoutCurrentTab_doesNotEnterFullscreen() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(null);
        mManager.setFullscreenPendingState(createSavedState());

        initialize();

        verifyNoFullscreenEntered();
        assertFalse(mManager.isFullscreenForTabOrPending(null));
    }

    @Test
    public void testInitialize_pendingWithoutCurrentTab_dropsSavedOptions() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(null);
        mManager.setFullscreenPendingState(createSavedState());

        initialize();

        Bundle outState = new Bundle();
        mManager.saveFullscreenState(outState);
        assertFalse(outState.containsKey(ExclusiveAccessManager.LATEST_FULLSCREEN_OPTIONS));
    }

    @Test
    public void testInitialize_pendingWithoutCurrentTab_laterIdenticalRequestNotDeduplicated() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(null);
        mManager.setFullscreenPendingState(createSavedState());
        initialize();

        mManager.enterFullscreenModeForTab(
                mRenderFrameHost,
                new FullscreenOptions(
                        SAVED_OPTIONS.showNavigationBar,
                        SAVED_OPTIONS.showStatusBar,
                        SAVED_OPTIONS.displayId));

        verify(mJni)
                .enterFullscreenModeForTab(
                        mNativePtr,
                        mRenderFrameHost,
                        SAVED_OPTIONS.showNavigationBar,
                        SAVED_OPTIONS.showStatusBar,
                        SAVED_OPTIONS.displayId);
    }

    @Test
    public void testWillCloseTabs_notifiesNativeAndDropsSavedOptions() {
        when(mTab.getWebContents()).thenReturn(mWebContents);
        TabModelObserver observer = initializeAndCaptureTabModelObserver();
        mManager.enterFullscreenModeForTab(mRenderFrameHost, SAVED_OPTIONS);

        observer.willCloseTabs(List.of(mTab), /* isAllTabs= */ false, /* allowUndo= */ true);

        verify(mJni).onTabClosing(mNativePtr, mWebContents);
        Bundle outState = new Bundle();
        mManager.saveFullscreenState(outState);
        assertFalse(outState.containsKey(ExclusiveAccessManager.LATEST_FULLSCREEN_OPTIONS));
    }

    @Test
    public void testEnterFullscreenModeForTab_cannotEnter_doesNotEnterOrSaveOptions() {
        initialize();
        when(mJni.canEnterFullscreenModeForTab(mNativePtr, mRenderFrameHost)).thenReturn(false);

        mManager.enterFullscreenModeForTab(mRenderFrameHost, SAVED_OPTIONS);

        verify(mJni, never())
                .enterFullscreenModeForTab(any(), any(), anyBoolean(), anyBoolean(), anyLong());
        Bundle outState = new Bundle();
        mManager.saveFullscreenState(outState);
        assertFalse(outState.containsKey(ExclusiveAccessManager.LATEST_FULLSCREEN_OPTIONS));
    }

    @Test
    public void testEnterFullscreenModeForTab_cannotEnter_laterIdenticalRequestNotDeduplicated() {
        initialize();
        when(mJni.canEnterFullscreenModeForTab(mNativePtr, mRenderFrameHost)).thenReturn(false);
        mManager.enterFullscreenModeForTab(mRenderFrameHost, SAVED_OPTIONS);
        clearInvocations(mJni);

        when(mJni.canEnterFullscreenModeForTab(mNativePtr, mRenderFrameHost)).thenReturn(true);
        mManager.enterFullscreenModeForTab(mRenderFrameHost, SAVED_OPTIONS);

        verify(mJni)
                .enterFullscreenModeForTab(
                        mNativePtr,
                        mRenderFrameHost,
                        SAVED_OPTIONS.showNavigationBar,
                        SAVED_OPTIONS.showStatusBar,
                        SAVED_OPTIONS.displayId);
    }

    @Test
    public void testEnterFullscreenModeForTab_lateStateChangeAfterActiveTabChanged_ignored() {
        initialize();
        // The enter request, then the browser's immediate fullscreenStateChangedForTab() callback
        // for it, which is de-duplicated.
        mManager.enterFullscreenModeForTab(mRenderFrameHost, SAVED_OPTIONS);
        mManager.enterFullscreenModeForTab(mRenderFrameHost, SAVED_OPTIONS);
        // An exit resets the de-duplication, and another tab becomes active.
        mManager.exitFullscreenModeForTab(mWebContents);
        when(mJni.canEnterFullscreenModeForTab(mNativePtr, mRenderFrameHost)).thenReturn(false);
        clearInvocations(mJni);

        // The renderer's fullscreenStateChangedForTab() callback for the original request arrives
        // late.
        mManager.enterFullscreenModeForTab(mRenderFrameHost, SAVED_OPTIONS);

        verify(mJni, never())
                .enterFullscreenModeForTab(any(), any(), anyBoolean(), anyBoolean(), anyLong());
    }

    @Test
    public void testDestroy_unregistersTabModelObserverBeforeDestroyingNative() {
        doAnswer(
                        invocation -> {
                            when(mJni.hasExclusiveAccess(mNativePtr)).thenReturn(true);
                            assertTrue(mManager.hasExclusiveAccess());
                            return null;
                        })
                .when(mTabModelSelector)
                .removeObserverFromAllModels(any());
        TabModelObserver observer = initializeAndCaptureTabModelObserver();

        mManager.destroy();
        verify(mTabModelSelector).removeObserverFromAllModels(observer);
        assertFalse(mManager.hasExclusiveAccess());

        clearInvocations(mTabModelSelector);
        mManager.destroy();
        verify(mTabModelSelector, never()).removeObserverFromAllModels(any());

        List<Tab> tabs = List.of(mTab);
        assertThrows(
                AssertionError.class,
                () -> observer.willCloseTabs(tabs, /* isAllTabs= */ false, /* allowUndo= */ true));
    }

    @Test
    public void testDestroy_beforeInitialize_doesNotUnregisterTabModelObserver() {
        mManager.destroy();

        verify(mTabModelSelector, never()).removeObserverFromAllModels(any());
    }

    @Test
    @DisableFeatures({
        ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE,
        UiAndroidFeatures.ANDROID_UNIFIED_KEYBOARD_SHORTCUTS
    })
    public void testPreHandleEscapeKeyEvent_featureDisabled_ignored() {
        initialize();

        KeyEvent escDown = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ESCAPE);
        KeyEvent escUp = new KeyEvent(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_ESCAPE);
        assertFalse(mManager.preHandleEscapeKeyEvent(escDown));
        assertFalse(mManager.preHandleEscapeKeyEvent(escUp));

        // Feature flag is off, so nothing should be forwarded to native.
        verify(mJni, never()).preHandleEscapeKeyEvent(any(), anyBoolean(), anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testPreHandleEscapeKeyEvent_nonEscapeKey_ignored() {
        initialize();

        KeyEvent aDown = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_A);
        assertFalse(mManager.preHandleEscapeKeyEvent(aDown));

        // Only Esc is handled here; other keys should be ignored.
        verify(mJni, never()).preHandleEscapeKeyEvent(any(), anyBoolean(), anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    @DisableFeatures(UiAndroidFeatures.ANDROID_UNIFIED_KEYBOARD_SHORTCUTS)
    public void testPreHandleEscapeKeyEvent_notInExclusiveAccess_skipsKeyDownAndForwardsKeyUp() {
        initialize();

        KeyEvent escDown = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ESCAPE);
        KeyEvent escUp = new KeyEvent(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_ESCAPE);
        assertFalse(mManager.preHandleEscapeKeyEvent(escDown));
        assertFalse(mManager.preHandleEscapeKeyEvent(escUp));

        verify(mJni, never())
                .preHandleEscapeKeyEvent(mNativePtr, /* isKeyDown= */ true, /* metaState= */ 0);
        verify(mJni, times(1))
                .preHandleEscapeKeyEvent(mNativePtr, /* isKeyDown= */ false, /* metaState= */ 0);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testPreHandleEscapeKeyEvent_escapeDownAndUp_forwardsToNativeAndSkipsRepeats() {
        initialize();
        mPersistentModeSupplier.set(true);

        // Simulates long-pressing plain Esc: initial press (repeat=0), an auto-repeat event while
        // held (repeat=1), and releasing the key (ACTION_UP).
        KeyEvent escDown =
                new KeyEvent(
                        /* downTime= */ 100L,
                        /* eventTime= */ 100L,
                        KeyEvent.ACTION_DOWN,
                        KeyEvent.KEYCODE_ESCAPE,
                        /* repeat= */ 0,
                        /* metaState= */ 0);
        KeyEvent escRepeat =
                new KeyEvent(
                        /* downTime= */ 100L,
                        /* eventTime= */ 500L,
                        KeyEvent.ACTION_DOWN,
                        KeyEvent.KEYCODE_ESCAPE,
                        /* repeat= */ 1,
                        /* metaState= */ 0);
        KeyEvent escUp =
                new KeyEvent(
                        /* downTime= */ 100L,
                        /* eventTime= */ 800L,
                        KeyEvent.ACTION_UP,
                        KeyEvent.KEYCODE_ESCAPE,
                        /* repeat= */ 0,
                        /* metaState= */ 0);

        assertFalse(mManager.preHandleEscapeKeyEvent(escDown));
        assertFalse(mManager.preHandleEscapeKeyEvent(escRepeat));
        assertFalse(mManager.preHandleEscapeKeyEvent(escUp));

        // Initial key-down was forwarded once (auto-repeat was skipped) and key-up was forwarded
        // once.
        verify(mJni, times(1))
                .preHandleEscapeKeyEvent(mNativePtr, /* isKeyDown= */ true, /* metaState= */ 0);
        verify(mJni, times(1))
                .preHandleEscapeKeyEvent(mNativePtr, /* isKeyDown= */ false, /* metaState= */ 0);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testPreHandleEscapeKeyEvent_forwardsMetaState() {
        initialize();
        mPersistentModeSupplier.set(true);

        // Modifier keys (e.g. Ctrl+Esc) must be forwarded so native knows not to treat modified Esc
        // as an unmodified long-press exit.
        KeyEvent ctrlEscDown =
                new KeyEvent(
                        /* downTime= */ 100L,
                        /* eventTime= */ 100L,
                        KeyEvent.ACTION_DOWN,
                        KeyEvent.KEYCODE_ESCAPE,
                        /* repeat= */ 0,
                        /* metaState= */ KeyEvent.META_CTRL_ON);
        assertFalse(mManager.preHandleEscapeKeyEvent(ctrlEscDown));

        verify(mJni, times(1))
                .preHandleEscapeKeyEvent(mNativePtr, /* isKeyDown= */ true, KeyEvent.META_CTRL_ON);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testPreHandleEscapeKeyEvent_nativeConsumesKey_updatesExclusiveAccessState() {
        initialize();
        mPersistentModeSupplier.set(true);
        when(mJni.preHandleEscapeKeyEvent(mNativePtr, /* isKeyDown= */ true, /* metaState= */ 0))
                .thenReturn(true);
        when(mJni.hasExclusiveAccess(mNativePtr)).thenReturn(false);

        KeyEvent escDown = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ESCAPE);
        assertTrue(mManager.preHandleEscapeKeyEvent(escDown));
        assertFalse(mManager.getExclusiveAccessStateSupplier().get());
    }

    private static Bundle createBrowserImmersiveSavedState(boolean restoreDesktopWindowOnExit) {
        Bundle bundle = new Bundle();
        bundle.putBoolean(ExclusiveAccessManager.IS_BROWSER_IMMERSIVE_MODE, true);
        bundle.putBoolean(
                ExclusiveAccessManager.SHOULD_RESTORE_DESKTOP_WINDOW_ON_EXIT,
                restoreDesktopWindowOnExit);
        return bundle;
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testSaveFullscreenState_browserImmersiveMode_savesBundleFlags() {
        initialize();
        when(mJni.isFullscreenForBrowser(mNativePtr)).thenReturn(true);
        when(mFullscreenManager.shouldRestoreDesktopWindowOnExit()).thenReturn(true);

        Bundle outState = new Bundle();
        mManager.saveFullscreenState(outState);

        assertTrue(outState.getBoolean(ExclusiveAccessManager.IS_BROWSER_IMMERSIVE_MODE));
        assertTrue(
                outState.getBoolean(ExclusiveAccessManager.SHOULD_RESTORE_DESKTOP_WINDOW_ON_EXIT));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testSaveFullscreenState_featureDisabled_doesNotSaveBrowserImmersiveMode() {
        initialize();

        Bundle outState = new Bundle();
        mManager.saveFullscreenState(outState);

        assertFalse(outState.containsKey(ExclusiveAccessManager.IS_BROWSER_IMMERSIVE_MODE));
        verify(mJni, never()).isFullscreenForBrowser(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testInitialize_pendingBrowserImmersiveMode_restoresWithoutReshowingBubble() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        mManager.setFullscreenPendingState(
                createBrowserImmersiveSavedState(/* restoreDesktopWindowOnExit= */ true));

        initialize();

        verify(mJni).forceActiveTab(mNativePtr, mTab);
        verify(mFullscreenManager).setRestoreDesktopWindowOnExit(true);
        verify(mFullscreenManager).onEnterBrowserImmersiveMode();
        verify(mJni).restoreBrowserFullscreenMode(mNativePtr);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testInitialize_pendingBrowserImmersiveMode_doesNotRestoreDesktopWindowWhenFalse() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        mManager.setFullscreenPendingState(
                createBrowserImmersiveSavedState(/* restoreDesktopWindowOnExit= */ false));

        initialize();

        verify(mJni).forceActiveTab(mNativePtr, mTab);
        verify(mFullscreenManager, never()).setRestoreDesktopWindowOnExit(anyBoolean());
        verify(mFullscreenManager).onEnterBrowserImmersiveMode();
        verify(mJni).restoreBrowserFullscreenMode(mNativePtr);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testInitialize_pendingBrowserImmersiveModeWithoutCurrentTab_doesNotRestore() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(null);
        mManager.setFullscreenPendingState(
                createBrowserImmersiveSavedState(/* restoreDesktopWindowOnExit= */ true));

        initialize();

        verify(mJni, never()).forceActiveTab(any(), any());
        verify(mFullscreenManager, never()).setRestoreDesktopWindowOnExit(anyBoolean());
        verify(mFullscreenManager, never()).onEnterBrowserImmersiveMode();
        verify(mJni, never()).restoreBrowserFullscreenMode(any());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testInitialize_pendingBrowserImmersiveMode_featureDisabled_doesNotRestore() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        mManager.setFullscreenPendingState(
                createBrowserImmersiveSavedState(/* restoreDesktopWindowOnExit= */ true));

        initialize();

        verify(mJni, never()).forceActiveTab(any(), any());
        verify(mFullscreenManager, never()).setRestoreDesktopWindowOnExit(anyBoolean());
        verify(mFullscreenManager, never()).onEnterBrowserImmersiveMode();
        verify(mJni, never()).restoreBrowserFullscreenMode(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testInitialize_nestedFullscreen_immediateWhenBrowserImmersiveEntered() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mFullscreenManager.getPersistentFullscreenMode()).thenReturn(true);

        // Saving both IS_BROWSER_IMMERSIVE_MODE and LATEST_FULLSCREEN_OPTIONS simulates Activity
        // recreation during nested fullscreen (browser immersive mode + HTML/tab fullscreen).
        Bundle savedState =
                createBrowserImmersiveSavedState(/* restoreDesktopWindowOnExit= */ false);
        savedState.putParcelable(ExclusiveAccessManager.LATEST_FULLSCREEN_OPTIONS, SAVED_OPTIONS);
        mManager.setFullscreenPendingState(savedState);

        initialize();

        verify(mJni).restoreBrowserFullscreenMode(mNativePtr);
        verify(mFullscreenManager, never()).addObserver(any());
        verify(mJni)
                .enterFullscreenModeForTab(
                        mNativePtr,
                        mMainFrame,
                        SAVED_OPTIONS.showNavigationBar,
                        SAVED_OPTIONS.showStatusBar,
                        SAVED_OPTIONS.displayId);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testInitialize_nestedFullscreen_defersTabRestoreUntilBrowserImmersiveEnters() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        when(mTab.getWebContents()).thenReturn(mWebContents);
        // Simulate browser immersive restore being deferred (e.g. tab not yet interactable).
        when(mFullscreenManager.getPersistentFullscreenMode()).thenReturn(false);

        // Saving both IS_BROWSER_IMMERSIVE_MODE and LATEST_FULLSCREEN_OPTIONS simulates Activity
        // recreation during nested fullscreen (browser immersive mode + HTML/tab fullscreen).
        Bundle savedState =
                createBrowserImmersiveSavedState(/* restoreDesktopWindowOnExit= */ false);
        savedState.putParcelable(ExclusiveAccessManager.LATEST_FULLSCREEN_OPTIONS, SAVED_OPTIONS);
        mManager.setFullscreenPendingState(savedState);

        initialize();

        verify(mJni).restoreBrowserFullscreenMode(mNativePtr);
        verify(mJni, never())
                .enterFullscreenModeForTab(any(), any(), anyBoolean(), anyBoolean(), anyLong());

        ArgumentCaptor<FullscreenManager.Observer> observerCaptor =
                ArgumentCaptor.forClass(FullscreenManager.Observer.class);
        verify(mFullscreenManager).addObserver(observerCaptor.capture());

        // Once browser immersive mode enters, nested tab fullscreen should be restored and the
        // one-shot observer removed.
        observerCaptor.getValue().onEnterFullscreen(mTab, SAVED_OPTIONS);

        verify(mFullscreenManager).removeObserver(observerCaptor.getValue());
        verify(mJni)
                .enterFullscreenModeForTab(
                        mNativePtr,
                        mMainFrame,
                        SAVED_OPTIONS.showNavigationBar,
                        SAVED_OPTIONS.showStatusBar,
                        SAVED_OPTIONS.displayId);
    }

    /**
     * Puts {@link #mManager} into the deferred nested-fullscreen restore state: Activity recreation
     * saved both browser immersive mode and tab fullscreen, and after {@link #initialize()}
     * requests browser immersive restore, {@link FullscreenManager#getPersistentFullscreenMode()}
     * is still {@code false} (e.g. tab not yet interactable), so tab fullscreen restore is waiting
     * on the returned {@link FullscreenManager.Observer}.
     */
    private FullscreenManager.Observer setupDeferredNestedFullscreenRestore() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        when(mTab.getWebContents()).thenReturn(mWebContents);
        // Browser immersive mode is still deferred.
        when(mFullscreenManager.getPersistentFullscreenMode()).thenReturn(false);

        // Simulate saved state from nested fullscreen (browser immersive + tab fullscreen).
        Bundle savedState =
                createBrowserImmersiveSavedState(/* restoreDesktopWindowOnExit= */ false);
        savedState.putParcelable(ExclusiveAccessManager.LATEST_FULLSCREEN_OPTIONS, SAVED_OPTIONS);
        mManager.setFullscreenPendingState(savedState);

        initialize();
        // Confirm mPendingFullscreen is still true while waiting for onEnterFullscreen().
        assertTrue(mManager.isFullscreenForTabOrPending(null));

        ArgumentCaptor<FullscreenManager.Observer> observerCaptor =
                ArgumentCaptor.forClass(FullscreenManager.Observer.class);
        verify(mFullscreenManager).addObserver(observerCaptor.capture());
        return observerCaptor.getValue();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testDeferredNestedFullscreenRestore_clearedOnExitFullscreen() {
        FullscreenManager.Observer observer = setupDeferredNestedFullscreenRestore();
        ArgumentCaptor<FullscreenManager.FullscreenManagerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(FullscreenManager.FullscreenManagerDelegate.class);
        verify(mFullscreenManager).setFullscreenManagerDelegate(delegateCaptor.capture());

        // Exiting fullscreen for a tab before onEnterFullscreen() fires must clear pending state
        // and unregister the deferred observer.
        delegateCaptor.getValue().onExitFullscreen(mTab);

        assertFalse(mManager.isFullscreenForTabOrPending(null));
        verify(mFullscreenManager).removeObserver(observer);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testDeferredNestedFullscreenRestore_clearedOnExitFullscreenNullTab() {
        FullscreenManager.Observer observer = setupDeferredNestedFullscreenRestore();
        ArgumentCaptor<FullscreenManager.FullscreenManagerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(FullscreenManager.FullscreenManagerDelegate.class);
        verify(mFullscreenManager).setFullscreenManagerDelegate(delegateCaptor.capture());

        // Null-tab exit triggers exitAllExclusiveAccess(); verify pending state and observer are
        // cleared.
        delegateCaptor.getValue().onExitFullscreen(/* tab= */ null);

        assertFalse(mManager.isFullscreenForTabOrPending(null));
        verify(mFullscreenManager).removeObserver(observer);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testDeferredNestedFullscreenRestore_clearedOnWillCloseTabs() {
        FullscreenManager.Observer observer = setupDeferredNestedFullscreenRestore();
        ArgumentCaptor<TabModelObserver> tabObserverCaptor =
                ArgumentCaptor.forClass(TabModelObserver.class);
        verify(mTabModelSelector).addObserverToAllModels(tabObserverCaptor.capture());

        // Closing the tab before onEnterFullscreen() fires must clear pending state and unregister
        // the deferred observer.
        tabObserverCaptor
                .getValue()
                .willCloseTabs(List.of(mTab), /* isAllTabs= */ false, /* allowUndo= */ true);

        assertFalse(mManager.isFullscreenForTabOrPending(null));
        verify(mFullscreenManager).removeObserver(observer);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testDeferredNestedFullscreenRestore_clearedOnExitFullscreenModeForTab() {
        FullscreenManager.Observer observer = setupDeferredNestedFullscreenRestore();

        // Direct tab-fullscreen exit before onEnterFullscreen() fires must clear pending state and
        // unregister the deferred observer.
        mManager.exitFullscreenModeForTab(mWebContents);

        assertFalse(mManager.isFullscreenForTabOrPending(null));
        verify(mFullscreenManager).removeObserver(observer);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testDeferredNestedFullscreenRestore_clearedOnExitExclusiveAccess() {
        FullscreenManager.Observer observer = setupDeferredNestedFullscreenRestore();

        // Exiting exclusive access (e.g. back press) before onEnterFullscreen() fires must clear
        // pending state and unregister the deferred observer.
        mManager.exitExclusiveAccess();

        assertFalse(mManager.isFullscreenForTabOrPending(null));
        verify(mFullscreenManager).removeObserver(observer);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testSaveFullscreenState_beforeInitialize_preservesPendingBrowserImmersiveMode() {
        mManager.setFullscreenPendingState(
                createBrowserImmersiveSavedState(/* restoreDesktopWindowOnExit= */ true));
        // Native has not initialized yet, so isFullscreenForBrowser() is false; saveFullscreenState
        // must still preserve the pending flags.
        assertFalse(mManager.isFullscreenForBrowser());

        Bundle outState = new Bundle();
        mManager.saveFullscreenState(outState);

        assertTrue(outState.getBoolean(ExclusiveAccessManager.IS_BROWSER_IMMERSIVE_MODE));
        assertTrue(
                outState.getBoolean(ExclusiveAccessManager.SHOULD_RESTORE_DESKTOP_WINDOW_ON_EXIT));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testSaveFullscreenState_deferredBrowserImmersiveRestore_preservesBundleFlags() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        when(mFullscreenManager.getPersistentFullscreenMode()).thenReturn(false);
        when(mJni.isFullscreenForBrowser(mNativePtr)).thenReturn(false);
        mManager.setFullscreenPendingState(
                createBrowserImmersiveSavedState(/* restoreDesktopWindowOnExit= */ true));

        initialize();

        // Simulate the Activity being destroyed by a second configuration change while deferred
        // restore is still waiting for onEnterFullscreen(): saveFullscreenState() must still
        // preserve browser immersive mode and the desktop-window restore flag.
        Bundle outState = new Bundle();
        mManager.saveFullscreenState(outState);
        assertTrue(outState.getBoolean(ExclusiveAccessManager.IS_BROWSER_IMMERSIVE_MODE));
        assertTrue(
                outState.getBoolean(ExclusiveAccessManager.SHOULD_RESTORE_DESKTOP_WINDOW_ON_EXIT));

        // Once fullscreen actually enters, the observer clears the pending restore flags and
        // unregisters itself via clearDeferredFullscreenRestoreObserver().
        ArgumentCaptor<FullscreenManager.Observer> observerCaptor =
                ArgumentCaptor.forClass(FullscreenManager.Observer.class);
        verify(mFullscreenManager).addObserver(observerCaptor.capture());
        observerCaptor.getValue().onEnterFullscreen(mTab, SAVED_OPTIONS);
        verify(mFullscreenManager).removeObserver(observerCaptor.getValue());

        // Confirm mPendingBrowserImmersiveMode was cleared (since isFullscreenForBrowser() is
        // stubbed false, a later saveFullscreenState() must no longer save browser immersive mode).
        Bundle afterEnterState = new Bundle();
        mManager.saveFullscreenState(afterEnterState);
        assertFalse(afterEnterState.containsKey(ExclusiveAccessManager.IS_BROWSER_IMMERSIVE_MODE));
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.ANDROID_UNIFIED_KEYBOARD_SHORTCUTS)
    @DisableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testPreHandleEscapeKeyEvent_unifiedShortcuts_forwardsUncached() {
        initialize();
        when(mJni.preHandleEscapeKeyEvent(mNativePtr, true, 0)).thenReturn(true);
        KeyEvent down = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ESCAPE);
        KeyEvent up = new KeyEvent(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_ESCAPE);

        assertTrue(mManager.preHandleEscapeKeyEvent(down));
        assertFalse(mManager.preHandleEscapeKeyEvent(up));
        verify(mJni, times(1)).preHandleEscapeKeyEvent(mNativePtr, true, 0);
        verify(mJni, times(1)).preHandleEscapeKeyEvent(mNativePtr, false, 0);
    }
}
