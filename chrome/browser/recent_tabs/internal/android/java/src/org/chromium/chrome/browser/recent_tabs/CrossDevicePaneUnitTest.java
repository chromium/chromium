// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.recent_tabs;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.notNull;
import static org.mockito.Mockito.verify;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.browser.hub.HubContainerView;
import org.chromium.chrome.browser.hub.HubLayoutAnimationType;
import org.chromium.chrome.browser.hub.LoadHint;
import org.chromium.chrome.browser.hub.Pane;
import org.chromium.chrome.browser.hub.PaneId;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;

import java.util.function.DoubleConsumer;

/** Unit tests for {@link CrossDevicePane}. */
@RunWith(BaseRobolectricTestRunner.class)
public class CrossDevicePaneUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private DoubleConsumer mOnToolbarAlphaChange;
    @Mock private EdgeToEdgeController mEdgeToEdgeController;
    private HubContainerView mHubContainerView;
    private Pane mCrossDevicePane;
    private final SettableMonotonicObservableSupplier<EdgeToEdgeController> mEdgeToEdgeSupplier =
            ObservableSuppliers.createMonotonic();

    @Before
    public void setUp() {
        ApplicationProvider.getApplicationContext().setTheme(R.style.Theme_BrowserUI_DayNight);
        mHubContainerView = new HubContainerView(ApplicationProvider.getApplicationContext());

        mCrossDevicePane =
                new CrossDevicePaneImpl(
                        ApplicationProvider.getApplicationContext(),
                        mOnToolbarAlphaChange,
                        mEdgeToEdgeSupplier);
    }

    @Test
    public void testPaneId() {
        assertEquals(PaneId.CROSS_DEVICE, mCrossDevicePane.getPaneId());
    }

    @Test
    public void testGetRootView() {
        assertNotNull(mCrossDevicePane.getRootView());
    }

    @Test
    public void testDestroy_NoLoadHint() {
        mCrossDevicePane.destroy();
        assertEquals(0, mCrossDevicePane.getRootView().getChildCount());
    }

    @Test
    public void testDestroy_WhileHot() {
        mCrossDevicePane.notifyLoadHint(LoadHint.HOT);
        mCrossDevicePane.destroy();
        assertEquals(0, mCrossDevicePane.getRootView().getChildCount());
    }

    @Test
    public void testDestroy_WhileCold() {
        mCrossDevicePane.notifyLoadHint(LoadHint.HOT);
        mCrossDevicePane.notifyLoadHint(LoadHint.COLD);
        mCrossDevicePane.destroy();
        assertEquals(0, mCrossDevicePane.getRootView().getChildCount());
    }

    @Test
    public void testNotifyLoadHint() {
        assertEquals(0, mCrossDevicePane.getRootView().getChildCount());

        mCrossDevicePane.notifyLoadHint(LoadHint.HOT);
        assertNotEquals(0, mCrossDevicePane.getRootView().getChildCount());

        mCrossDevicePane.notifyLoadHint(LoadHint.COLD);
        assertEquals(0, mCrossDevicePane.getRootView().getChildCount());
    }

    @Test
    public void testCreateFadeOutAnimatorNoTab() {
        assertEquals(
                HubLayoutAnimationType.FADE_OUT,
                mCrossDevicePane
                        .createHideHubLayoutAnimatorProvider(mHubContainerView)
                        .getPlannedAnimationType());
    }

    @Test
    public void testCreateFadeInAnimatorNoTab() {
        assertEquals(
                HubLayoutAnimationType.FADE_IN,
                mCrossDevicePane
                        .createShowHubLayoutAnimatorProvider(mHubContainerView)
                        .getPlannedAnimationType());
    }

    @Test
    public void testSetEdgeToEdgeSupplier_BeforeNotifyLoadHint() {
        mEdgeToEdgeSupplier.set(mEdgeToEdgeController);
        assertFalse(mEdgeToEdgeSupplier.hasObservers());

        mCrossDevicePane.notifyLoadHint(LoadHint.HOT);
        assertTrue(mEdgeToEdgeSupplier.hasObservers());
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mEdgeToEdgeController).registerAdjuster(notNull());
    }

    @Test
    public void testSetEdgeToEdgeSupplier_AfterNotifyLoadHint() {
        mCrossDevicePane.notifyLoadHint(LoadHint.HOT);
        assertTrue(mEdgeToEdgeSupplier.hasObservers());

        mEdgeToEdgeSupplier.set(mEdgeToEdgeController);
        verify(mEdgeToEdgeController).registerAdjuster(notNull());
    }
}
