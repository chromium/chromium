// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui;

import static org.junit.Assert.assertEquals;
import static org.mockito.Mockito.lenient;

import android.content.Context;
import android.view.ContextThemeWrapper;
import android.view.View;
import android.view.ViewStub;
import android.widget.TextView;

import androidx.coordinatorlayout.widget.CoordinatorLayout;
import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabHidingType;
import org.chromium.ui.base.DeviceInput;
import org.chromium.url.JUnitTestGURLs;

import java.util.concurrent.TimeUnit;

/** Unit tests for {@link LinkHoverStatusBarCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class LinkHoverStatusBarCoordinatorUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Tab mTab1;
    @Mock private Tab mTab2;

    private SettableNullableObservableSupplier<Tab> mTabSupplier;
    private TextView mStatusBarView;
    private LinkHoverStatusBarCoordinator mCoordinator;

    @Before
    public void setUp() {
        DeviceInput.setSupportsPrecisionPointerForTesting(true);
        lenient().when(mTab1.isIncognitoBranded()).thenReturn(false);
        lenient().when(mTab2.isIncognitoBranded()).thenReturn(false);

        Context context =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        CoordinatorLayout container = new CoordinatorLayout(context);
        ViewStub statusBarStub = new ViewStub(context);
        statusBarStub.setLayoutResource(R.layout.link_hover_status_bar);
        statusBarStub.setLayoutParams(
                new CoordinatorLayout.LayoutParams(
                        CoordinatorLayout.LayoutParams.WRAP_CONTENT,
                        CoordinatorLayout.LayoutParams.WRAP_CONTENT));
        container.addView(statusBarStub);

        mTabSupplier = ObservableSuppliers.createNullable(mTab1);
        mCoordinator = new LinkHoverStatusBarCoordinator(context, mTabSupplier, statusBarStub);
        mStatusBarView = (TextView) container.getChildAt(0);
    }

    @After
    public void tearDown() {
        mCoordinator.destroy();
    }

    @Test
    public void testClearsOnTabSwitch() {
        mCoordinator.onUpdateTargetUrl(mTab1, JUnitTestGURLs.URL_1);
        assertEquals(View.VISIBLE, mStatusBarView.getVisibility());
        assertEquals(JUnitTestGURLs.URL_1.getSpec(), mStatusBarView.getText().toString());

        mTabSupplier.set(mTab2);
        ShadowLooper.idleMainLooper(500, TimeUnit.MILLISECONDS);
        assertEquals(View.GONE, mStatusBarView.getVisibility());

        // Hovering the same URL on the new tab should show the bar again.
        mCoordinator.onUpdateTargetUrl(mTab2, JUnitTestGURLs.URL_1);
        assertEquals(View.VISIBLE, mStatusBarView.getVisibility());
    }

    @Test
    public void testClearsOnTabSwitchToNull() {
        mCoordinator.onUpdateTargetUrl(mTab1, JUnitTestGURLs.URL_1);
        assertEquals(View.VISIBLE, mStatusBarView.getVisibility());

        mTabSupplier.set(null);
        ShadowLooper.idleMainLooper(500, TimeUnit.MILLISECONDS);
        assertEquals(View.GONE, mStatusBarView.getVisibility());
    }

    @Test
    public void testClearsOnHidden() {
        mCoordinator.onUpdateTargetUrl(mTab1, JUnitTestGURLs.URL_1);
        assertEquals(View.VISIBLE, mStatusBarView.getVisibility());

        mCoordinator.onHidden(mTab1, TabHidingType.CHANGED_TABS);
        ShadowLooper.idleMainLooper(500, TimeUnit.MILLISECONDS);
        assertEquals(View.GONE, mStatusBarView.getVisibility());
    }
}
