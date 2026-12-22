// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.edge_to_edge;

import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;

import android.graphics.Color;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.ui.edge_to_edge.layout.EdgeToEdgeLayoutCoordinator;

import java.util.concurrent.TimeUnit;

/** Unit test for {@link ChromeSystemBarColorHelper} */
@RunWith(BaseRobolectricTestRunner.class)
public class ChromeSystemBarColorHelperUnitTest {
    private static final int CALLBACK_DURATION_MS = 100;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private EdgeToEdgeLayoutCoordinator mEdgeToEdgeLayoutCoordinator;
    @Mock private SystemBarColorHelper mEdgeToEdgeBottomChinCoordinator;
    @Mock private SystemBarColorHelper mEdgeToEdgeTopScalpCoordinator;

    private ChromeSystemBarColorHelper mChromeSystemBarColorHelper;
    private final OneshotSupplierImpl<SystemBarColorHelper>
            mEdgeToEdgeBottomChinCoordinatorSupplier = new OneshotSupplierImpl<>();
    private final OneshotSupplierImpl<SystemBarColorHelper> mEdgeToEdgeTopScalpCoordinatorSupplier =
            new OneshotSupplierImpl<>();

    @Before
    public void setup() {
        mChromeSystemBarColorHelper =
                new ChromeSystemBarColorHelper(
                        mEdgeToEdgeLayoutCoordinator,
                        mEdgeToEdgeBottomChinCoordinatorSupplier,
                        mEdgeToEdgeTopScalpCoordinatorSupplier);
    }

    @Test
    public void testEdgeToEdgeBottomChinCoordinatorIsAvailable() {
        mEdgeToEdgeBottomChinCoordinatorSupplier.set(mEdgeToEdgeBottomChinCoordinator);
        mChromeSystemBarColorHelper.setStatusBarColor(Color.BLUE);
        verify(mEdgeToEdgeLayoutCoordinator).setStatusBarColor(Color.BLUE);

        mChromeSystemBarColorHelper.setNavigationBarColor(Color.BLUE);
        verify(mEdgeToEdgeBottomChinCoordinator).setNavigationBarColor(Color.BLUE);
        verify(mEdgeToEdgeLayoutCoordinator).setNavigationBarColor(Color.TRANSPARENT);
        verify(mEdgeToEdgeLayoutCoordinator, never()).setNavigationBarColor(Color.BLUE);
    }

    @Test
    public void testEdgeToEdgeBottomChinCoordinatorIsNull() {
        mChromeSystemBarColorHelper.setStatusBarColor(Color.BLUE);
        verify(mEdgeToEdgeLayoutCoordinator).setStatusBarColor(Color.BLUE);

        mChromeSystemBarColorHelper.setNavigationBarColor(Color.BLUE);
        verify(mEdgeToEdgeLayoutCoordinator).setNavigationBarColor(Color.BLUE);
    }

    @Test
    public void testEdgeToEdgeBottomChinCoordinatorInitiallyUnavailable() {
        mChromeSystemBarColorHelper.setStatusBarColor(Color.BLUE);
        verify(mEdgeToEdgeLayoutCoordinator).setStatusBarColor(Color.BLUE);

        mChromeSystemBarColorHelper.setNavigationBarColor(Color.BLUE);
        verify(mEdgeToEdgeLayoutCoordinator).setNavigationBarColor(Color.BLUE);

        mEdgeToEdgeBottomChinCoordinatorSupplier.set(mEdgeToEdgeBottomChinCoordinator);
        ShadowLooper.idleMainLooper(CALLBACK_DURATION_MS, TimeUnit.MILLISECONDS);
        verify(mEdgeToEdgeBottomChinCoordinator).setNavigationBarColor(Color.BLUE);
        verify(mEdgeToEdgeLayoutCoordinator).setNavigationBarColor(Color.TRANSPARENT);
    }

    @Test
    public void testEdgeToEdgeTopScalpCoordinatorIsAvailable() {
        mEdgeToEdgeTopScalpCoordinatorSupplier.set(mEdgeToEdgeTopScalpCoordinator);
        mChromeSystemBarColorHelper.setStatusBarColor(Color.BLUE);

        verify(mEdgeToEdgeTopScalpCoordinator).setStatusBarColor(Color.BLUE);
        verify(mEdgeToEdgeLayoutCoordinator).setStatusBarColor(Color.TRANSPARENT);
        verify(mEdgeToEdgeLayoutCoordinator, never()).setStatusBarColor(Color.BLUE);
    }

    @Test
    public void testEdgeToEdgeTopScalpCoordinatorIsNull() {
        mChromeSystemBarColorHelper.setStatusBarColor(Color.BLUE);
        verify(mEdgeToEdgeLayoutCoordinator).setStatusBarColor(Color.BLUE);
        verify(mEdgeToEdgeLayoutCoordinator, never()).setStatusBarColor(Color.TRANSPARENT);
    }

    @Test
    public void testEdgeToEdgeTopScalpCoordinatorInitiallyUnavailable() {
        mChromeSystemBarColorHelper.setStatusBarColor(Color.BLUE);
        verify(mEdgeToEdgeLayoutCoordinator).setStatusBarColor(Color.BLUE);

        mEdgeToEdgeTopScalpCoordinatorSupplier.set(mEdgeToEdgeTopScalpCoordinator);
        ShadowLooper.idleMainLooper(CALLBACK_DURATION_MS, TimeUnit.MILLISECONDS);
        verify(mEdgeToEdgeTopScalpCoordinator).setStatusBarColor(Color.BLUE);
        verify(mEdgeToEdgeLayoutCoordinator).setStatusBarColor(Color.TRANSPARENT);
    }
}
