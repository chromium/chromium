// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.signin_button;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.ViewStub;
import android.widget.FrameLayout;

import org.junit.After;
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
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.omnibox.OmniboxStub;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtils;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtilsJni;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.IncognitoStateProvider;
import org.chromium.chrome.browser.theme.ThemeColorProvider;
import org.chromium.chrome.browser.toolbar.R;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuBottomSheetCoordinator;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuCoordinator;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuPopupCoordinator;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncActivityLauncher;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.chrome.test.util.browser.signin.AccountManagerTestRule;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.device_lock.DeviceLockActivityLauncher;
import org.chromium.components.browser_ui.util.CustomTabLauncher;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.sync.SyncService;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.PropertyModel;

/** Unit tests for {@link SigninButtonCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SigninButtonCoordinatorUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Rule
    public final AccountManagerTestRule mAccountManagerTestRule = new AccountManagerTestRule();

    @Mock private WindowAndroid mWindowAndroid;
    @Mock private Profile mProfile;
    @Mock private SigninManager mSigninManager;
    @Mock private SyncService mSyncService;
    @Mock private SigninMetricsUtils.Natives mSigninMetricsUtilsNativeMock;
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
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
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

    @After
    public void tearDown() {
        mCoordinator.destroy();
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

    @Test
    @EnableFeatures({
        SigninFeatures.ENABLE_ACCOUNT_MENU,
        SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU,
        SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS,
        SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS,
    })
    @DisableFeatures({
        SigninFeatures.ENABLE_ACTIVITYLESS_SIGNIN_ALL_ENTRY_POINT,
        SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
    })
    public void testAccountMenu_defaultUsesBottomSheetCoordinator() {
        doReturn(true).when(mBottomSheetController).requestShowContent(any(), eq(true));
        SigninButtonCoordinator coordinator = createInflatedCoordinator();

        coordinator.getViewForDrawing().findViewById(R.id.avatar_button).performClick();

        assertTrue(
                coordinator.getMediatorForTesting().getAccountMenuCoordinatorForTesting()
                        instanceof AccountMenuBottomSheetCoordinator);
        verify(mBottomSheetController).requestShowContent(any(), eq(true));

        coordinator.destroy();
    }

    @Test
    @EnableFeatures({
        SigninFeatures.ENABLE_ACCOUNT_MENU,
        SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU,
        SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS,
        SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS,
    })
    @DisableFeatures({
        SigninFeatures.ENABLE_ACTIVITYLESS_SIGNIN_ALL_ENTRY_POINT,
        SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
    })
    public void testAccountMenu_showAccountMenuInPopupUsesPopupCoordinator() {
        SigninButtonCoordinator coordinator = createInflatedCoordinator();
        coordinator.setShowAccountMenuInPopup(true);

        coordinator.getViewForDrawing().findViewById(R.id.avatar_button).performClick();
        ShadowLooper.idleMainLooper();

        assertTrue(
                coordinator.getMediatorForTesting().getAccountMenuCoordinatorForTesting()
                        instanceof AccountMenuPopupCoordinator);
        verify(mBottomSheetController, never()).requestShowContent(any(), eq(true));

        coordinator.destroy();
        ShadowLooper.idleMainLooper();
    }

    @Test
    @EnableFeatures({
        SigninFeatures.ENABLE_ACCOUNT_MENU,
        SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU,
        SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS,
        SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS,
    })
    @DisableFeatures({
        SigninFeatures.ENABLE_ACTIVITYLESS_SIGNIN_ALL_ENTRY_POINT,
        SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
    })
    public void testAccountMenu_changingShowAccountMenuInPopupReplacesCoordinator() {
        doReturn(true).when(mBottomSheetController).requestShowContent(any(), eq(true));
        SigninButtonCoordinator coordinator = createInflatedCoordinator();

        coordinator.getViewForDrawing().findViewById(R.id.avatar_button).performClick();
        AccountMenuCoordinator bottomSheetCoordinator =
                coordinator.getMediatorForTesting().getAccountMenuCoordinatorForTesting();
        assertTrue(bottomSheetCoordinator instanceof AccountMenuBottomSheetCoordinator);

        // Setting the same value should keep the existing coordinator instance.
        coordinator.setShowAccountMenuInPopup(false);
        assertSame(
                bottomSheetCoordinator,
                coordinator.getMediatorForTesting().getAccountMenuCoordinatorForTesting());

        // Switching to popup destroys and clears the bottom sheet coordinator.
        coordinator.setShowAccountMenuInPopup(true);
        assertNull(coordinator.getMediatorForTesting().getAccountMenuCoordinatorForTesting());
        verify(mBottomSheetController).hideContent(any(), eq(false));

        coordinator.getViewForDrawing().findViewById(R.id.avatar_button).performClick();
        ShadowLooper.idleMainLooper();
        assertTrue(
                coordinator.getMediatorForTesting().getAccountMenuCoordinatorForTesting()
                        instanceof AccountMenuPopupCoordinator);

        // Switching back to bottom sheet destroys and clears the popup coordinator.
        coordinator.setShowAccountMenuInPopup(false);
        ShadowLooper.idleMainLooper();
        assertNull(coordinator.getMediatorForTesting().getAccountMenuCoordinatorForTesting());

        coordinator.getViewForDrawing().findViewById(R.id.avatar_button).performClick();
        assertTrue(
                coordinator.getMediatorForTesting().getAccountMenuCoordinatorForTesting()
                        instanceof AccountMenuBottomSheetCoordinator);

        coordinator.destroy();
    }

    private SigninButtonCoordinator createInflatedCoordinator() {
        IdentityServicesProvider.setSigninManagerForTesting(mSigninManager);
        SyncServiceFactory.setInstanceForTesting(mSyncService);
        SigninMetricsUtilsJni.setInstanceForTesting(mSigninMetricsUtilsNativeMock);
        IncognitoUtils.setEnabledForTesting(true);

        doReturn(false).when(mProfile).isOffTheRecord();
        doReturn(true).when(mSigninManager).isSigninAllowed();

        FrameLayout container = new FrameLayout(mActivity);
        ViewStub viewStub = new ViewStub(mActivity);
        viewStub.setLayoutResource(R.layout.signin_button_view);
        container.addView(viewStub);
        mActivity.setContentView(container);

        SettableMonotonicObservableSupplier<Profile> profileSupplier =
                ObservableSuppliers.createMonotonic();
        SigninButtonCoordinator coordinator =
                new SigninButtonCoordinator(
                        mActivity,
                        mWindowAndroid,
                        viewStub,
                        mTabSupplier,
                        /* isNtpSupplier= */ () -> true,
                        new OneshotSupplierImpl<>(),
                        /* onSigninTapped= */ () -> {},
                        /* transitionTrigger= */ () -> {},
                        profileSupplier,
                        mSigninAndHistorySyncActivityLauncher,
                        mActivityResultTracker,
                        mDeviceLockActivityLauncher,
                        mBottomSheetController,
                        mModalDialogManager,
                        mSnackbarManager,
                        mCustomTabLauncher,
                        mThemeColorProvider,
                        mIncognitoStateProvider);
        profileSupplier.set(mProfile);
        ShadowLooper.idleMainLooper();
        coordinator.updateButtonVisibility();
        return coordinator;
    }
}
