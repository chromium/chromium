// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyFloat;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.util.SparseArray;
import android.view.View;
import android.view.ViewStructure;
import android.view.autofill.AutofillValue;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.cc.input.BrowserControlsSnapHintAction;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.components.embedder_support.view.ContentView;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.common.ContentFeatures;
import org.chromium.ui.base.ApplicationViewportInsetTracker;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.mojom.VirtualKeyboardMode;

/** Unit tests for the TabViewAndroidDelegate. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ContentFeatures.TOUCH_DRAG_AND_CONTEXT_MENU)
@DisableFeatures(ChromeFeatureList.ANIMATED_IMAGE_DRAG_SHADOW)
public class TabViewAndroidDelegateTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    private final ArgumentCaptor<TabObserver> mTabObserverCaptor =
            ArgumentCaptor.forClass(TabObserver.class);

    @Mock private TabImpl mTab;

    @Mock private WebContents mWebContents;

    @Mock private WindowAndroid mWindowAndroid;

    private final ApplicationViewportInsetTracker mApplicationInsetSupplier =
            ApplicationViewportInsetTracker.createForTests();
    private SettableNonNullObservableSupplier<Integer> mVisualViewportInsetSupplier;
    private ContentView mContentView;
    private TabViewAndroidDelegate mViewAndroidDelegate;

    @Before
    public void setUp() {

        mVisualViewportInsetSupplier = ObservableSuppliers.createNonNull(0);

        // The the keyboard only insets the visual viewport while in RESIZES_VISUAL mode.
        mApplicationInsetSupplier.setVirtualKeyboardMode(VirtualKeyboardMode.RESIZES_VISUAL);
        mApplicationInsetSupplier.setKeyboardInsetSupplier(mVisualViewportInsetSupplier);

        when(mWindowAndroid.getApplicationBottomInsetTracker())
                .thenReturn(mApplicationInsetSupplier);
        when(mTab.getWindowAndroid()).thenReturn(mWindowAndroid);

        mContentView =
                ContentView.createContentView(
                        ApplicationProvider.getApplicationContext(), /* webContents= */ null);
        mViewAndroidDelegate = new TabViewAndroidDelegate(mTab, mContentView);
        verify(mTab).addObserver(mTabObserverCaptor.capture());
    }

    @Test
    public void testInset() {
        when(mTab.getWebContents()).thenReturn(mWebContents);
        mVisualViewportInsetSupplier.set(10);
        assertEquals(
                "The bottom inset for the tab should be non-zero.",
                10,
                mViewAndroidDelegate.getViewportInsetBottom());
    }

    @Test
    public void testInset_afterHidden() {
        when(mTab.getWebContents()).thenReturn(mWebContents);
        mVisualViewportInsetSupplier.set(10);

        when(mTab.isHidden()).thenReturn(true);

        mTabObserverCaptor.getValue().onHidden(mTab, 0);
        assertEquals(
                "The bottom inset for the tab should be zero.",
                0,
                mViewAndroidDelegate.getViewportInsetBottom());
    }

    @Test
    public void testInset_afterDetachAndAttach() {
        when(mTab.getWebContents()).thenReturn(mWebContents);
        mVisualViewportInsetSupplier.set(10);

        assertEquals(
                "The bottom inset for the tab should be non-zero.",
                10,
                mViewAndroidDelegate.getViewportInsetBottom());

        mTabObserverCaptor.getValue().onActivityAttachmentChanged(mTab, null);

        assertEquals(
                "The bottom inset for the tab should be zero.",
                0,
                mViewAndroidDelegate.getViewportInsetBottom());

        WindowAndroid window = mock(WindowAndroid.class);
        when(window.getApplicationBottomInsetTracker()).thenReturn(mApplicationInsetSupplier);
        mTabObserverCaptor.getValue().onActivityAttachmentChanged(mTab, window);
        assertEquals(
                "The bottom inset for the tab should be non-zero.",
                10,
                mViewAndroidDelegate.getViewportInsetBottom());
    }

    @Test
    public void testCreateDragAndDropBrowserDelegate() {
        assertNotNull(
                "DragAndDropBrowserDelegate should not null when feature enabled.",
                mViewAndroidDelegate.getDragAndDropBrowserDelegateForTesting());
        mViewAndroidDelegate.destroy();
        assertNull(
                "DragAndDropBrowserDelegate should be removed once destroyed.",
                mViewAndroidDelegate.getDragAndDropBrowserDelegateForTesting());
    }

    @Test
    public void testForwardsAndroidAutofillRequests() {
        when(mTab.providesAutofillStructure()).thenReturn(true);
        assertTrue(mViewAndroidDelegate.providesAutofillStructure());

        ViewStructure structure = mock(ViewStructure.class);
        mViewAndroidDelegate.onProvideAutofillVirtualStructure(
                structure, View.AUTOFILL_FLAG_INCLUDE_NOT_IMPORTANT_VIEWS);
        verify(mTab)
                .onProvideAutofillVirtualStructure(
                        structure, View.AUTOFILL_FLAG_INCLUDE_NOT_IMPORTANT_VIEWS);

        SparseArray<AutofillValue> values = new SparseArray<>();
        mViewAndroidDelegate.autofill(values);
        verify(mTab).autofill(values);
    }

    @Test
    public void testDestroy_unregistersObserverAndClearsTab() {
        mViewAndroidDelegate.destroy();
        verify(mTab).removeObserver(mTabObserverCaptor.getValue());

        mViewAndroidDelegate.onBackgroundColorChanged(0);
        mViewAndroidDelegate.autofill(new SparseArray<>());
        verify(mTab, never()).changeWebContentBackgroundColor(anyInt());
        verify(mTab, never()).autofill(any());
    }

    @Test
    public void testOnBrowserControlsSnapHintChanged_forwardsToOffsetHelper() {
        TabBrowserControlsOffsetHelper helper = mock(TabBrowserControlsOffsetHelper.class);
        TabBrowserControlsOffsetHelper.setInstanceForTesting(helper);

        mViewAndroidDelegate.onBrowserControlsSnapHintChanged(
                BrowserControlsSnapHintAction.CAN_SHOW,
                /* slowness= */ 0.5f,
                /* isScrollEndOrInertial= */ true);
        verify(helper)
                .notifyControlsSnapHintChanged(
                        BrowserControlsSnapHintAction.CAN_SHOW,
                        /* slowness= */ 0.5f,
                        /* isScrollEndOrInertial= */ true);
    }

    @Test
    public void testOnBrowserControlsSnapHintChanged_ignoredAfterDestroy() {
        TabBrowserControlsOffsetHelper helper = mock(TabBrowserControlsOffsetHelper.class);
        TabBrowserControlsOffsetHelper.setInstanceForTesting(helper);

        mViewAndroidDelegate.destroy();
        mViewAndroidDelegate.onBrowserControlsSnapHintChanged(
                BrowserControlsSnapHintAction.CAN_HIDE,
                /* slowness= */ 0.5f,
                /* isScrollEndOrInertial= */ false);
        verify(helper, never()).notifyControlsSnapHintChanged(anyInt(), anyFloat(), anyBoolean());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testOnControlsChanged_forwardsRendererOffsets() {
        TabBrowserControlsOffsetHelper helper = mock(TabBrowserControlsOffsetHelper.class);
        TabBrowserControlsOffsetHelper.setInstanceForTesting(helper);

        mViewAndroidDelegate.onControlsChanged(
                /* topControlsOffsetY= */ -10,
                /* contentOffsetY= */ 20,
                /* topControlsMinHeightOffsetY= */ 5,
                /* bottomControlsOffsetY= */ 30,
                /* bottomControlsMinHeightOffsetY= */ 15);
        verify(helper)
                .setOffsets(
                        /* topControlsOffset= */ -10,
                        /* contentOffset= */ 20,
                        /* topControlsMinHeightOffset= */ 5,
                        /* bottomControlsOffset= */ 30,
                        /* bottomControlsMinHeightOffset= */ 15);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testOnControlsChanged_ignoresRendererOffsetsWithControlsInBrowser() {
        TabBrowserControlsOffsetHelper helper = mock(TabBrowserControlsOffsetHelper.class);
        TabBrowserControlsOffsetHelper.setInstanceForTesting(helper);

        mViewAndroidDelegate.onControlsChanged(
                /* topControlsOffsetY= */ -10,
                /* contentOffsetY= */ 20,
                /* topControlsMinHeightOffsetY= */ 5,
                /* bottomControlsOffsetY= */ 30,
                /* bottomControlsMinHeightOffsetY= */ 15);
        verify(helper, never()).setOffsets(anyInt(), anyInt(), anyInt(), anyInt(), anyInt());
    }
}
