// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.edge_to_edge;

import static android.view.WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS;
import static android.view.WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS;

import static org.junit.Assert.assertEquals;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import android.graphics.Color;
import android.view.View;
import android.view.Window;
import android.view.WindowInsetsController;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;

import org.chromium.base.ContextUtils;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;

/** Unit test for {@link EdgeToEdgeSystemBarColorHelper}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(sdk = 30)
public class EdgeToEdgeSystemBarColorHelperUnitTest {

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Window mWindow;
    @Mock private WindowInsetsController mWindowInsetsController;
    @Captor private ArgumentCaptor<Integer> mStatusBarAppearanceCaptor;
    @Captor private ArgumentCaptor<Integer> mNavigationBarAppearanceCaptor;
    @Mock private SystemBarColorHelper mDelegateColorHelper;

    private View mDecorView;
    private EdgeToEdgeSystemBarColorHelper mEdgeToEdgeColorHelper;
    private final SettableNonNullObservableSupplier<Boolean>
            mShouldContentFitsWindowInsetsSupplier = ObservableSuppliers.createNonNull(false);
    private final OneshotSupplierImpl<SystemBarColorHelper> mDelegateHelperSupplier =
            new OneshotSupplierImpl<>();

    @Before
    public void setup() {
        mDecorView =
                new View(ContextUtils.getApplicationContext()) {
                    @Override
                    public WindowInsetsController getWindowInsetsController() {
                        return mWindowInsetsController;
                    }
                };
        doReturn(mDecorView).when(mWindow).getDecorView();
        doNothing()
                .when(mWindowInsetsController)
                .setSystemBarsAppearance(
                        mStatusBarAppearanceCaptor.capture(), eq(APPEARANCE_LIGHT_STATUS_BARS));
        doNothing()
                .when(mWindowInsetsController)
                .setSystemBarsAppearance(
                        mNavigationBarAppearanceCaptor.capture(),
                        eq(APPEARANCE_LIGHT_NAVIGATION_BARS));
        doReturn(true).when(mDelegateColorHelper).canSetStatusBarColor();
    }

    @Test
    public void initWhenNotEdgeToEdge_WithoutDelegateHelper_UseWindowHelper() {
        mShouldContentFitsWindowInsetsSupplier.set(true);
        initEdgeToEdgeColorHelper();

        mEdgeToEdgeColorHelper.setNavigationBarColor(Color.RED);
        verify(mWindow).setNavigationBarColor(Color.RED);

        mEdgeToEdgeColorHelper.setStatusBarColor(Color.RED);
        verify(mWindow).setStatusBarColor(Color.RED);
    }

    @Test
    public void initWhenNotEdgeToEdge_WithDelegateHelper_UseWindowHelper() {
        mShouldContentFitsWindowInsetsSupplier.set(true);
        mDelegateHelperSupplier.set(mDelegateColorHelper);
        initEdgeToEdgeColorHelper();

        mEdgeToEdgeColorHelper.setNavigationBarColor(Color.RED);
        verify(mWindow).setNavigationBarColor(Color.RED);

        mEdgeToEdgeColorHelper.setStatusBarColor(Color.RED);
        verify(mWindow).setStatusBarColor(Color.RED);
    }

    @Test
    public void initWhenEdgeToEdge_WithoutDelegateHelper_WindowTransparent() {
        initEdgeToEdgeColorHelper();

        mEdgeToEdgeColorHelper.setNavigationBarColor(Color.RED);
        verify(mWindow, times(0)).setNavigationBarColor(Color.RED);

        // When delegateHelper is null, the window sets statusBarColor to mStatusBarColor.
        mEdgeToEdgeColorHelper.setStatusBarColor(Color.RED);
        verify(mWindow).setStatusBarColor(Color.RED);
    }

    @Test
    public void initWhenEdgeToEdge_WithDelegateHelper_UseDelegateHelper() {
        mDelegateHelperSupplier.set(mDelegateColorHelper);
        initEdgeToEdgeColorHelper();

        mEdgeToEdgeColorHelper.setNavigationBarColor(Color.RED);
        verify(mDelegateColorHelper).setNavigationBarColor(Color.RED);

        mEdgeToEdgeColorHelper.setStatusBarColor(Color.RED);
        verify(mDelegateColorHelper).setStatusBarColor(Color.RED);
    }

    @Test
    public void setStatusBarColor_VerifyStatusBarAppearance() {
        initEdgeToEdgeColorHelper();

        mEdgeToEdgeColorHelper.setStatusBarColor(Color.WHITE);
        verifyStatusBarAppearance(/* isLight= */ true);
        mEdgeToEdgeColorHelper.setStatusBarColor(Color.BLACK);
        verifyStatusBarAppearance(/* isLight= */ false);
    }

    @Test
    public void setNavigationBarColor_VerifyNavigationBarAppearance() {
        initEdgeToEdgeColorHelper();

        mEdgeToEdgeColorHelper.setNavigationBarColor(Color.WHITE);
        verifyNavigationBarAppearance(/* isLight= */ true);
        mEdgeToEdgeColorHelper.setNavigationBarColor(Color.BLACK);
        verifyNavigationBarAppearance(/* isLight= */ false);
    }

    @Test
    public void switchIntoEdgeToEdge() {
        mShouldContentFitsWindowInsetsSupplier.set(true);
        mDelegateHelperSupplier.set(mDelegateColorHelper);
        initEdgeToEdgeColorHelper();
        mEdgeToEdgeColorHelper.setNavigationBarColor(Color.RED);
        verify(mWindow).setNavigationBarColor(Color.RED);
        verify(mDelegateColorHelper, times(0)).setNavigationBarColor(anyInt());
        verify(mWindow).setNavigationBarContrastEnforced(true);
        verifyNavigationBarAppearance(/* isLight= */ false);

        mEdgeToEdgeColorHelper.setStatusBarColor(Color.RED);
        verify(mDelegateColorHelper, times(0)).setStatusBarColor(anyInt());
        verify(mWindow).setStatusBarContrastEnforced(true);
        verifyStatusBarAppearance(/* isLight= */ false);

        clearInvocations(mWindow);
        doReturn(Color.RED).when(mWindow).getNavigationBarColor();
        doReturn(Color.RED).when(mWindow).getStatusBarColor();

        // Color will switch automatically when edge to edge mode changed.
        mShouldContentFitsWindowInsetsSupplier.set(false);
        verify(mDelegateColorHelper).setNavigationBarColor(Color.RED);
        verify(mDelegateColorHelper).setStatusBarColor(Color.RED);
        verify(mWindow).setNavigationBarColor(Color.TRANSPARENT);
        verify(mWindow).setStatusBarColor(Color.TRANSPARENT);
        verify(mWindow).setNavigationBarContrastEnforced(false);
        verify(mWindow).setStatusBarContrastEnforced(false);
        verifyStatusBarAppearance(/* isLight= */ false);
        verifyNavigationBarAppearance(/* isLight= */ false);
    }

    @Test
    public void switchOutFromEdgeToEdge() {
        mDelegateHelperSupplier.set(mDelegateColorHelper);
        initEdgeToEdgeColorHelper();
        mEdgeToEdgeColorHelper.setNavigationBarColor(Color.RED);
        verify(mDelegateColorHelper).setNavigationBarColor(Color.RED);
        verify(mWindow, times(0)).setNavigationBarColor(Color.TRANSPARENT);
        verify(mWindow).setNavigationBarContrastEnforced(false);
        verifyNavigationBarAppearance(/* isLight= */ false);

        mEdgeToEdgeColorHelper.setStatusBarColor(Color.RED);
        verify(mDelegateColorHelper).setStatusBarColor(Color.RED);
        verify(mWindow, times(0)).setStatusBarColor(Color.TRANSPARENT);
        verify(mWindow).setStatusBarContrastEnforced(false);
        verifyStatusBarAppearance(/* isLight= */ false);

        // Color will switch automatically when leaving edge to edge mode.
        clearInvocations(mDelegateColorHelper);
        mShouldContentFitsWindowInsetsSupplier.set(true);
        verify(mWindow).setNavigationBarColor(Color.RED);
        verify(mWindow).setStatusBarColor(Color.RED);
        verify(mDelegateColorHelper, times(0)).setNavigationBarColor(anyInt());
        verify(mWindow).setNavigationBarContrastEnforced(true);
        verify(mWindow).setStatusBarContrastEnforced(true);
        verifyStatusBarAppearance(/* isLight= */ false);
        verifyNavigationBarAppearance(/* isLight= */ false);
    }

    // A test case for #canSetStatusBarColor, and should be remove when all the method override
    // is removed.
    @Test
    public void delegateDoNotColorStatusBar() {
        doReturn(false).when(mDelegateColorHelper).canSetStatusBarColor();
        mDelegateHelperSupplier.set(mDelegateColorHelper);
        initEdgeToEdgeColorHelper();

        mEdgeToEdgeColorHelper.setStatusBarColor(Color.RED);
        verify(mDelegateColorHelper, times(0)).setStatusBarColor(anyInt());
        verify(mWindow).setStatusBarColor(Color.RED);
        verifyStatusBarAppearance(/* isLight= */ false);
    }

    @Test
    public void initWhenNotEdgeToEdge_canColorStatusBarColorIsFalse() {
        mDelegateHelperSupplier.set(mDelegateColorHelper);
        mEdgeToEdgeColorHelper =
                new EdgeToEdgeSystemBarColorHelper(
                        mWindow,
                        mShouldContentFitsWindowInsetsSupplier,
                        mDelegateHelperSupplier,
                        /* canColorStatusBarColor= */ false);

        mEdgeToEdgeColorHelper.setStatusBarColor(Color.RED);
        // Status bar should not be colored when canColorStatusBarColor is false.
        verify(mWindow, never()).setStatusBarColor(anyInt());
        verify(mDelegateColorHelper, never()).setStatusBarColor(anyInt());
        verify(mWindowInsetsController, never()).setSystemBarsAppearance(anyInt(), anyInt());
    }

    @Test
    public void testSetStatusBarColor_forceLightIconColor() {
        initEdgeToEdgeColorHelper();

        // When status bar color is white, icons color will be dark.
        mEdgeToEdgeColorHelper.setStatusBarColor(Color.WHITE);
        verify(mWindowInsetsController)
                .setSystemBarsAppearance(
                        APPEARANCE_LIGHT_STATUS_BARS, APPEARANCE_LIGHT_STATUS_BARS);

        // Verifies that status bar icon color is reverted to the default, white or light grey.
        mEdgeToEdgeColorHelper.setStatusBarColor(Color.WHITE, /* forceLightIconColor= */ true);
        verify(mWindowInsetsController).setSystemBarsAppearance(0, APPEARANCE_LIGHT_STATUS_BARS);
    }

    @Test
    public void testSetStatusBarColor_skipWithSameParameters() {
        initEdgeToEdgeColorHelper();

        mEdgeToEdgeColorHelper.setStatusBarColor(Color.WHITE, /* forceLightIconColor= */ true);
        verify(mWindowInsetsController).setSystemBarsAppearance(0, APPEARANCE_LIGHT_STATUS_BARS);

        clearInvocations(mWindowInsetsController);
        // Verifies that WindowInsetsController won't set system bar appearance again if the same
        // parameters are passed from setStatusBarColor().
        mEdgeToEdgeColorHelper.setStatusBarColor(Color.WHITE, /* forceLightIconColor= */ true);
        verify(mWindowInsetsController, never()).setSystemBarsAppearance(anyInt(), anyInt());
    }

    @Test
    public void testSetStatusBarColor_iconContrastColorDecoupledFromDelegateColor() {
        mDelegateHelperSupplier.set(mDelegateColorHelper);
        initEdgeToEdgeColorHelper();

        mEdgeToEdgeColorHelper.setStatusBarColor(Color.BLACK, /* forceLightIconColor= */ false);
        verify(mDelegateColorHelper).setStatusBarColor(Color.BLACK);
        verify(mWindowInsetsController).setSystemBarsAppearance(0, APPEARANCE_LIGHT_STATUS_BARS);

        clearInvocations(mDelegateColorHelper, mWindowInsetsController);
        mEdgeToEdgeColorHelper.setStatusBarColor(
                Color.BLACK, Color.WHITE, /* forceLightIconColor= */ false);
        verify(mDelegateColorHelper).setStatusBarColor(Color.BLACK);
        verify(mDelegateColorHelper, never()).setStatusBarColor(Color.WHITE);
        assertEquals(Color.BLACK, mEdgeToEdgeColorHelper.getStatusBarColor());
        assertEquals(Color.WHITE, mEdgeToEdgeColorHelper.getStatusBarIconContrastColorForTesting());
        verify(mWindowInsetsController)
                .setSystemBarsAppearance(
                        APPEARANCE_LIGHT_STATUS_BARS, APPEARANCE_LIGHT_STATUS_BARS);

        clearInvocations(mDelegateColorHelper, mWindowInsetsController);
        mEdgeToEdgeColorHelper.setStatusBarColor(Color.BLACK, /* forceLightIconColor= */ false);
        verify(mDelegateColorHelper).setStatusBarColor(Color.BLACK);
        verify(mDelegateColorHelper, never()).setStatusBarColor(Color.WHITE);
        assertEquals(Color.BLACK, mEdgeToEdgeColorHelper.getStatusBarColor());
        assertEquals(Color.BLACK, mEdgeToEdgeColorHelper.getStatusBarIconContrastColorForTesting());
        verify(mWindowInsetsController).setSystemBarsAppearance(0, APPEARANCE_LIGHT_STATUS_BARS);
    }

    @Test
    public void testSetStatusBarColor_iconContrastColor_reverseDarkPageOnLightScalp() {
        mDelegateHelperSupplier.set(mDelegateColorHelper);
        initEdgeToEdgeColorHelper();

        mEdgeToEdgeColorHelper.setStatusBarColor(
                Color.WHITE, Color.BLACK, /* forceLightIconColor= */ false);
        verify(mDelegateColorHelper).setStatusBarColor(Color.WHITE);
        verify(mDelegateColorHelper, never()).setStatusBarColor(Color.BLACK);
        assertEquals(Color.WHITE, mEdgeToEdgeColorHelper.getStatusBarColor());
        assertEquals(Color.BLACK, mEdgeToEdgeColorHelper.getStatusBarIconContrastColorForTesting());
        verify(mWindowInsetsController).setSystemBarsAppearance(0, APPEARANCE_LIGHT_STATUS_BARS);
    }

    @Test
    public void testSetStatusBarColor_iconContrastColor_forceLightOverridesContrastColor() {
        mDelegateHelperSupplier.set(mDelegateColorHelper);
        initEdgeToEdgeColorHelper();

        mEdgeToEdgeColorHelper.setStatusBarColor(
                Color.BLACK, Color.WHITE, /* forceLightIconColor= */ true);
        verify(mWindowInsetsController).setSystemBarsAppearance(0, APPEARANCE_LIGHT_STATUS_BARS);
    }

    @Test
    public void testSetStatusBarColor_iconContrastColor_deduplicatesIdenticalCalls() {
        mDelegateHelperSupplier.set(mDelegateColorHelper);
        initEdgeToEdgeColorHelper();

        mEdgeToEdgeColorHelper.setStatusBarColor(
                Color.BLACK, Color.WHITE, /* forceLightIconColor= */ false);
        verify(mWindowInsetsController)
                .setSystemBarsAppearance(
                        APPEARANCE_LIGHT_STATUS_BARS, APPEARANCE_LIGHT_STATUS_BARS);

        clearInvocations(mWindowInsetsController);
        mEdgeToEdgeColorHelper.setStatusBarColor(
                Color.BLACK, Color.WHITE, /* forceLightIconColor= */ false);
        verify(mWindowInsetsController, never()).setSystemBarsAppearance(anyInt(), anyInt());
    }

    @Test
    public void testSetStatusBarColor_iconContrastColor_usesWindowColorWhenNullDelegate() {
        // Without a delegate helper, the window paints an opaque Color.BLACK status bar, so icon
        // contrast must match Color.BLACK rather than the decoupled Color.WHITE contrast color.
        initEdgeToEdgeColorHelper();

        mEdgeToEdgeColorHelper.setStatusBarColor(
                Color.BLACK, Color.WHITE, /* forceLightIconColor= */ false);
        verify(mWindow).setStatusBarColor(Color.BLACK);
        verify(mWindowInsetsController).setSystemBarsAppearance(0, APPEARANCE_LIGHT_STATUS_BARS);
    }

    @Test
    public void testSetStatusBarColor_iconContrastColor_usesWindowColorWhenLeavingEdgeToEdge() {
        mDelegateHelperSupplier.set(mDelegateColorHelper);
        initEdgeToEdgeColorHelper();

        mEdgeToEdgeColorHelper.setStatusBarColor(
                Color.BLACK, Color.WHITE, /* forceLightIconColor= */ false);
        verify(mWindowInsetsController)
                .setSystemBarsAppearance(
                        APPEARANCE_LIGHT_STATUS_BARS, APPEARANCE_LIGHT_STATUS_BARS);

        // Switching out of edge-to-edge paints opaque Color.BLACK onto the window status bar; icon
        // contrast must revert to light icons for Color.BLACK.
        clearInvocations(mWindow, mWindowInsetsController);
        mShouldContentFitsWindowInsetsSupplier.set(true);
        verify(mWindow).setStatusBarColor(Color.BLACK);
        verify(mWindowInsetsController).setSystemBarsAppearance(0, APPEARANCE_LIGHT_STATUS_BARS);

        // Switching back into edge-to-edge restores the transparent window status bar and decoupled
        // dark icons for Color.WHITE.
        clearInvocations(mWindow, mWindowInsetsController);
        doReturn(Color.BLACK).when(mWindow).getStatusBarColor();
        mShouldContentFitsWindowInsetsSupplier.set(false);
        verify(mWindow).setStatusBarColor(Color.TRANSPARENT);
        verify(mWindowInsetsController)
                .setSystemBarsAppearance(
                        APPEARANCE_LIGHT_STATUS_BARS, APPEARANCE_LIGHT_STATUS_BARS);
    }

    private void initEdgeToEdgeColorHelper() {
        mEdgeToEdgeColorHelper =
                new EdgeToEdgeSystemBarColorHelper(
                        mWindow,
                        mShouldContentFitsWindowInsetsSupplier,
                        mDelegateHelperSupplier,
                        /* canColorStatusBarColor= */ true);
    }

    private void verifyStatusBarAppearance(boolean isLight) {
        if (isLight) {
            assertEquals(
                    "The status bar should have a light appearance.",
                    APPEARANCE_LIGHT_STATUS_BARS,
                    (int) mStatusBarAppearanceCaptor.getValue());
        } else {
            assertEquals(
                    "The status bar should not have a light appearance.",
                    0,
                    (int) mStatusBarAppearanceCaptor.getValue());
        }
    }

    private void verifyNavigationBarAppearance(boolean isLight) {
        if (isLight) {
            assertEquals(
                    "The navigation bar should have a light appearance.",
                    APPEARANCE_LIGHT_NAVIGATION_BARS,
                    (int) mNavigationBarAppearanceCaptor.getValue());
        } else {
            assertEquals(
                    "The navigation bar should not have a light appearance.",
                    0,
                    (int) mNavigationBarAppearanceCaptor.getValue());
        }
    }
}
