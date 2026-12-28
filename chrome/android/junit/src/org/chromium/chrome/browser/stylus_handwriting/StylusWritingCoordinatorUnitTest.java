// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.stylus_handwriting;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import android.app.Activity;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.tab.Tab;

/** Unit tests for {@link StylusWritingCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class StylusWritingCoordinatorUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private ActivityLifecycleDispatcher mLifecycleDispatcher;

    private Activity mActivity;
    private SettableNullableObservableSupplier<Tab> mTabProvider;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).get();
        mTabProvider = ObservableSuppliers.createNullable();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.OFFLOAD_STARTUP_SETTINGS_OBSERVERS)
    public void testOffloadEnabled_RegistersObserverAfterPostedTasks() {
        StylusWritingCoordinator coordinator =
                new StylusWritingCoordinator(mActivity, mLifecycleDispatcher, mTabProvider);

        assertFalse(coordinator.isObserverRegisteredForTesting());

        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(coordinator.isObserverRegisteredForTesting());

        coordinator.destroy();
        assertFalse(coordinator.isObserverRegisteredForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.OFFLOAD_STARTUP_SETTINGS_OBSERVERS)
    public void testOffloadEnabled_DestroyBeforePostedTasksSkipsRegistration() {
        StylusWritingCoordinator coordinator =
                new StylusWritingCoordinator(mActivity, mLifecycleDispatcher, mTabProvider);

        coordinator.destroy();
        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(coordinator.isObserverRegisteredForTesting());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.OFFLOAD_STARTUP_SETTINGS_OBSERVERS)
    public void testOffloadDisabled_RegistersObserverSynchronously() {
        StylusWritingCoordinator coordinator =
                new StylusWritingCoordinator(mActivity, mLifecycleDispatcher, mTabProvider);

        assertTrue(coordinator.isObserverRegisteredForTesting());

        coordinator.destroy();
        assertFalse(coordinator.isObserverRegisteredForTesting());
    }
}
