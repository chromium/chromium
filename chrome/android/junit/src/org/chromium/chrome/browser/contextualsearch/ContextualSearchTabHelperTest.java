// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.contextualsearch;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.os.Looper;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Shadows;

import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.readaloud.ReadAloudController;
import org.chromium.chrome.browser.readaloud.ReadAloudControllerSupplier;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.content.browser.selection.SelectionPopupControllerImpl;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.WindowAndroid;

/** Tests for {@link ContextualSearchTabHelper} dynamic TabObserver memory optimizations. */
@RunWith(BaseRobolectricTestRunner.class)
public class ContextualSearchTabHelperTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private ContextualSearchTabHelper.Natives mTabHelperJniMock;
    @Mock private Tab mTab;
    @Mock private Profile mProfile;
    @Mock private WebContents mWebContents;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private TemplateUrlService mTemplateUrlService;
    @Mock private SelectionPopupControllerImpl mSelectionPopupController;
    @Mock private ContextualSearchManager mContextualSearchManager;
    @Mock private ReadAloudController mReadAloudController;

    private final UserDataHost mUserDataHost = new UserDataHost();
    private final UnownedUserDataHost mUnownedUserDataHost = new UnownedUserDataHost();
    private final SettableMonotonicObservableSupplier<ContextualSearchManager>
            mContextualSearchManagerSupplier = ObservableSuppliers.createMonotonic();
    private static final long NATIVE_PTR = 12345;
    private ContextualSearchTabHelper mHelper;

    @Before
    public void setUp() {
        ContextualSearchTabHelperJni.setInstanceForTesting(mTabHelperJniMock);
        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);
        Profile.setProfileFromWebContentsForTesting(mProfile);

        when(mTabHelperJniMock.init(any())).thenReturn(NATIVE_PTR);
        when(mTab.getProfile()).thenReturn(mProfile);
        when(mTab.getWindowAndroid()).thenReturn(mWindowAndroid);
        when(mTab.getUserDataHost()).thenReturn(mUserDataHost);
        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(mUnownedUserDataHost);
        when(mWebContents.getOrSetUserData(eq(SelectionPopupControllerImpl.class), any()))
                .thenReturn(mSelectionPopupController);

        ContextualSearchManagerSupplier.attach(
                mUnownedUserDataHost, mContextualSearchManagerSupplier);
        mContextualSearchManagerSupplier.set(mContextualSearchManager);
    }

    @After
    public void tearDown() {
        ContextualSearchManagerSupplier.destroy(mContextualSearchManagerSupplier);
        ContextualSearchTabHelper.clearNativeHelperMapForTesting();
    }

    @Test
    public void testLazyInitializationWhenWebContentsPresent() {
        mHelper = ContextualSearchTabHelper.from(mTab);
        assertNotNull(mHelper);

        // Simulate content changed event triggered by Tab
        mHelper.onContentChanged(mTab);

        // JNI init should be called once WebContents is attached
        verify(mTabHelperJniMock, times(1)).init(mProfile);
        verify(mTemplateUrlService, times(1)).addObserver(any());
    }

    @Test
    public void testEarlyReturnWhenNoWebContents() {
        // Simulate frozen tab (no WebContents)
        when(mTab.getWebContents()).thenReturn(null);

        mHelper = ContextualSearchTabHelper.from(mTab);

        // Helper should not be created and JNI should not be called
        assertNull(mHelper);
        verify(mTabHelperJniMock, never()).init(any());
    }

    @Test
    public void testCleanupOnDestroy() {
        // 1. Setup active foreground tab helper
        mHelper = ContextualSearchTabHelper.from(mTab);
        assertNotNull(mHelper);

        // Trigger JNI init
        mHelper.onContentChanged(mTab);
        verify(mTabHelperJniMock, times(1)).init(mProfile);

        // 2. Destroy the helper via UserDataHost integration
        mHelper.destroy();

        // 3. Verify JNI and observers are cleanly released
        verify(mTabHelperJniMock, times(1)).destroy(NATIVE_PTR);
        verify(mTemplateUrlService, times(1)).removeObserver(any());
        verify(mTab).removeObserver(mHelper);
    }

    @Test
    public void testActivityDetachStopsObservingReadAloudController() {
        SettableNullableObservableSupplier<Tab> activePlaybackTabSupplier =
                ObservableSuppliers.createNullable();
        SettableMonotonicObservableSupplier<ReadAloudController> readAloudControllerSupplier =
                ObservableSuppliers.createMonotonic();
        when(mReadAloudController.getActivePlaybackTabSupplier())
                .thenReturn(activePlaybackTabSupplier);
        ReadAloudControllerSupplier.attach(mUnownedUserDataHost, readAloudControllerSupplier);
        readAloudControllerSupplier.set(mReadAloudController);

        mHelper = ContextualSearchTabHelper.from(mTab);
        assertNotNull(mHelper);
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        assertTrue(activePlaybackTabSupplier.hasObservers());

        mHelper.onActivityAttachmentChanged(mTab, null);

        assertFalse(activePlaybackTabSupplier.hasObservers());
        ReadAloudControllerSupplier.destroy(readAloudControllerSupplier);
    }

    @Test
    public void testActivityDetachCancelsPendingReadAloudControllerCallback() {
        SettableMonotonicObservableSupplier<ReadAloudController> readAloudControllerSupplier =
                ObservableSuppliers.createMonotonic();
        ReadAloudControllerSupplier.attach(mUnownedUserDataHost, readAloudControllerSupplier);

        mHelper = ContextualSearchTabHelper.from(mTab);
        assertNotNull(mHelper);
        assertTrue(readAloudControllerSupplier.hasObservers());

        mHelper.onActivityAttachmentChanged(mTab, null);

        assertFalse(readAloudControllerSupplier.hasObservers());
        readAloudControllerSupplier.set(mReadAloudController);
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        verify(mReadAloudController, never()).getActivePlaybackTabSupplier();
        ReadAloudControllerSupplier.destroy(readAloudControllerSupplier);
    }

    @Test
    public void testDynamicRecreationOnTabRestore() {
        // 1. Start as frozen tab (no WebContents)
        when(mTab.getWebContents()).thenReturn(null);
        mHelper = ContextualSearchTabHelper.from(mTab);
        assertNull(mHelper);

        // 2. Simulate tab unfreeze (new WebContents attached)
        WebContents newWebContents = mock(WebContents.class);
        SelectionPopupControllerImpl newSelectionController =
                mock(SelectionPopupControllerImpl.class);
        when(newWebContents.getOrSetUserData(eq(SelectionPopupControllerImpl.class), any()))
                .thenReturn(newSelectionController);
        when(mTab.getWebContents()).thenReturn(newWebContents);

        // 3. Re-querying from(Tab) should successfully lazy-create and initialize the helper
        mHelper = ContextualSearchTabHelper.from(mTab);
        assertNotNull(mHelper);

        // Trigger JNI setup on the new WebContents
        mHelper.onContentChanged(mTab);
        verify(mTabHelperJniMock, times(1)).init(mProfile);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void testOnContentChanged_defersNativeAndTemplateUrlInit() {
        ContextualSearchManagerSupplier.destroy(mContextualSearchManagerSupplier);
        SettableMonotonicObservableSupplier<ContextualSearchManager> delayedSupplier =
                ObservableSuppliers.createMonotonic();
        ContextualSearchManagerSupplier.attach(mUnownedUserDataHost, delayedSupplier);

        mHelper = ContextualSearchTabHelper.from(mTab);
        assertNotNull(mHelper);

        mHelper.onContentChanged(mTab);

        verify(mTabHelperJniMock, never()).init(any());
        verify(mTemplateUrlService, never()).addObserver(any());

        delayedSupplier.set(mContextualSearchManager);

        verify(mTabHelperJniMock, times(1)).init(mProfile);
        verify(mTemplateUrlService, times(1)).addObserver(any());
        ContextualSearchManagerSupplier.destroy(delayedSupplier);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void testOnContentChanged_legacyInitializesWithoutManager() {
        ContextualSearchManagerSupplier.destroy(mContextualSearchManagerSupplier);

        mHelper = ContextualSearchTabHelper.from(mTab);
        assertNotNull(mHelper);

        mHelper.onContentChanged(mTab);

        verify(mTabHelperJniMock, times(1)).init(mProfile);
        verify(mTemplateUrlService, times(1)).addObserver(any());
    }
}
