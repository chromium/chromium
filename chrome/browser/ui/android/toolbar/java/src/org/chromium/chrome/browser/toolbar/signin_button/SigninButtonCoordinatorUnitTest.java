// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.signin_button;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.when;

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
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.omnibox.OmniboxStub;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.IncognitoStateProvider;
import org.chromium.chrome.browser.theme.ThemeColorProvider;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncActivityLauncher;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.device_lock.DeviceLockActivityLauncher;
import org.chromium.components.browser_ui.util.CustomTabLauncher;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.PropertyModel;

/** Unit tests for {@link SigninButtonCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SigninButtonCoordinatorUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private WindowAndroid mWindowAndroid;
    @Mock private SigninAndHistorySyncActivityLauncher mSigninAndHistorySyncActivityLauncher;
    @Mock private ActivityResultTracker mActivityResultTracker;
    @Mock private DeviceLockActivityLauncher mDeviceLockActivityLauncher;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private CustomTabLauncher mCustomTabLauncher;
    @Mock private ThemeColorProvider mThemeColorProvider;
    @Mock private IncognitoStateProvider mIncognitoStateProvider;
    @Mock private OmniboxStub mOmniboxStub;
    @Mock private Tab mTab;

    private final SettableNullableObservableSupplier<Tab> mTabSupplier =
            ObservableSuppliers.createNullable();
    private final SettableMonotonicObservableSupplier<Profile> mProfileSupplier =
            ObservableSuppliers.createMonotonic();
    private final OneshotSupplierImpl<OmniboxStub> mOmniboxStubSupplier =
            new OneshotSupplierImpl<>();

    private Activity mActivity;
    private boolean mIsNtp;
    private SigninButtonCoordinator mCoordinator;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        when(mThemeColorProvider.getUnfocusedAlpha()).thenReturn(1.0f);
        mCoordinator =
                new SigninButtonCoordinator(
                        mActivity,
                        mWindowAndroid,
                        /* viewStub= */ null,
                        mTabSupplier,
                        /* isNtpSupplier= */ () -> mIsNtp,
                        mOmniboxStubSupplier,
                        /* onSigninTapped= */ () -> {},
                        /* transitionTrigger= */ () -> {},
                        mProfileSupplier,
                        mSigninAndHistorySyncActivityLauncher,
                        mActivityResultTracker,
                        mDeviceLockActivityLauncher,
                        mBottomSheetController,
                        mModalDialogManager,
                        mSnackbarManager,
                        mCustomTabLauncher,
                        mThemeColorProvider,
                        mIncognitoStateProvider);
        mTabSupplier.set(mTab);
    }

    @Test
    public void testFollowsNtpSupplier() {
        mIsNtp = true;
        mCoordinator.updateButtonVisibility();
        assertTrue(mCoordinator.isShown());

        mIsNtp = false;
        mCoordinator.updateButtonVisibility();
        assertFalse(mCoordinator.isShown());
    }

    @Test
    public void testHiddenInIncognito() {
        mIsNtp = true;
        when(mTab.isOffTheRecord()).thenReturn(true);

        mCoordinator.updateButtonVisibility();
        assertFalse(mCoordinator.isShown());
    }

    @Test
    public void testHiddenWhenUrlBarFocused() {
        mIsNtp = true;
        mOmniboxStubSupplier.set(mOmniboxStub);
        ShadowLooper.idleMainLooper();
        mCoordinator.updateButtonVisibility();
        assertTrue(mCoordinator.isShown());

        mCoordinator.onUrlFocusChange(true);
        assertFalse(mCoordinator.isShown());

        mCoordinator.onUrlFocusChange(false);
        assertTrue(mCoordinator.isShown());
    }

    @Test
    public void testShowOnAllPages_ignoresNtpSupplier() {
        mIsNtp = false;
        mCoordinator.setShowOnAllPages(true);

        mCoordinator.updateButtonVisibility();
        assertTrue(mCoordinator.isShown());
    }

    @Test
    public void testMediatorUpdatesUnfocusedAlpha() {
        when(mThemeColorProvider.getUnfocusedAlpha()).thenReturn(0.38f);
        PropertyModel model = new PropertyModel.Builder(SigninButtonProperties.ALL_KEYS).build();
        SigninButtonMediator mediator =
                new SigninButtonMediator(
                        mActivity,
                        mWindowAndroid,
                        model,
                        mProfileSupplier,
                        mSigninAndHistorySyncActivityLauncher,
                        mActivityResultTracker,
                        mDeviceLockActivityLauncher,
                        mBottomSheetController,
                        mModalDialogManager,
                        mSnackbarManager,
                        mCustomTabLauncher,
                        mThemeColorProvider,
                        /* onSigninTapped= */ () -> {});

        assertFalse(model.get(SigninButtonProperties.IS_ENABLED));
        assertEquals(0.38f, model.get(SigninButtonProperties.BUTTON_ALPHA), 1e-4f);

        mediator.onTintChanged(
                /* tint= */ null,
                /* activityFocusTint= */ null,
                /* unfocusedAlpha= */ 1.0f,
                BrandedColorScheme.APP_DEFAULT);
        assertTrue(model.get(SigninButtonProperties.IS_ENABLED));
        assertEquals(1.0f, model.get(SigninButtonProperties.BUTTON_ALPHA), 1e-4f);

        mediator.destroy();
    }
}
