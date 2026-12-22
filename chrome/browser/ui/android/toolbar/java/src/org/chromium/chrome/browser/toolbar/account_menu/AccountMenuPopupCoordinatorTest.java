// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.account_menu;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.verify;

import android.app.Activity;
import android.view.View;
import android.view.View.MeasureSpec;

import androidx.recyclerview.widget.RecyclerView;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtils;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtilsJni;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.toolbar.R;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuMediator.Event;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncActivityLauncher;
import org.chromium.chrome.test.util.browser.signin.AccountManagerTestRule;
import org.chromium.components.browser_ui.util.CustomTabLauncher;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.sync.SyncService;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.listmenu.ListMenuButton;
import org.chromium.ui.widget.AnchoredPopupWindow;

/** Unit tests for {@link AccountMenuPopupCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures({
    SigninFeatures.ENABLE_ACTIVITYLESS_SIGNIN_ALL_ENTRY_POINT,
    SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS,
})
public class AccountMenuPopupCoordinatorTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public final AccountManagerTestRule mAccountManagerTestRule = new AccountManagerTestRule();

    @Rule public final FakeTimeTestRule mFakeTimeTestRule = new FakeTimeTestRule();

    @Mock private WindowAndroid mWindowAndroid;
    @Mock private Profile mProfile;
    @Mock private SigninManager mSigninManager;
    @Mock private SyncService mSyncService;
    @Mock private BottomSheetSigninAndHistorySyncCoordinator mSigninCoordinator;
    @Mock private SigninAndHistorySyncActivityLauncher mSigninLauncher;
    @Mock private CustomTabLauncher mCustomTabLauncher;
    @Mock private SigninMetricsUtils.Natives mSigninMetricsUtilsNativeMock;

    private Activity mActivity;
    private ListMenuButton mAnchorView;
    private AccountMenuPopupCoordinator mCoordinator;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mAnchorView = new ListMenuButton(mActivity, null);
        mActivity.setContentView(mAnchorView);
        ShadowLooper.idleMainLooper();

        IdentityServicesProvider.setSigninManagerForTesting(mSigninManager);
        SyncServiceFactory.setInstanceForTesting(mSyncService);
        SigninMetricsUtilsJni.setInstanceForTesting(mSigninMetricsUtilsNativeMock);
        IncognitoUtils.setEnabledForTesting(true);

        doReturn(false).when(mProfile).isOffTheRecord();
        doReturn(true).when(mSigninManager).isSigninAllowed();

        mCoordinator = createCoordinator();
    }

    @After
    public void tearDown() {
        if (mCoordinator != null) {
            mCoordinator.destroy();
            ShadowLooper.idleMainLooper();
        }
    }

    private AccountMenuPopupCoordinator createCoordinator() {
        return new AccountMenuPopupCoordinator(
                mActivity,
                mProfile,
                mWindowAndroid,
                mSigninCoordinator,
                mSigninLauncher,
                mCustomTabLauncher,
                mAnchorView);
    }

    @Test
    public void testConstructor_offTheRecordProfile_throws() {
        doReturn(true).when(mProfile).isOffTheRecord();
        assertThrows(IllegalStateException.class, this::createCoordinator);
    }

    @Test
    public void testToggleVisibility_showsAndDismissesPopup() {
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.AccountMenu.Event", Event.SHOWN_SIGNED_OUT);

        mCoordinator.toggleVisibility();
        ShadowLooper.idleMainLooper();

        AnchoredPopupWindow popup = mCoordinator.getPopupWindowForTesting();
        assertNotNull(popup);
        assertTrue(popup.isShowing());
        assertTrue(mAnchorView.isPressed());

        View contentView = popup.getContentView();
        assertNotNull(contentView);
        assertEquals(R.id.account_menu_container, contentView.getId());
        RecyclerView recyclerView = (RecyclerView) contentView;
        assertNotNull(recyclerView.getAdapter());
        assertTrue(recyclerView.getAdapter().getItemCount() > 0);

        mCoordinator.toggleVisibility();
        ShadowLooper.idleMainLooper();

        assertFalse(popup.isShowing());
        assertNull(mCoordinator.getPopupWindowForTesting());
        assertFalse(mAnchorView.isPressed());
        watcher.assertExpected();
    }

    @Test
    public void testToggleVisibilityWithinDismissThreshold_ignoredUntilThresholdElapses() {
        mCoordinator.toggleVisibility();
        ShadowLooper.idleMainLooper();
        AnchoredPopupWindow popup = mCoordinator.getPopupWindowForTesting();
        assertNotNull(popup);
        popup.dismiss();
        ShadowLooper.idleMainLooper();
        assertNull(mCoordinator.getPopupWindowForTesting());

        // Trailing click immediately after dismiss should be ignored.
        mCoordinator.toggleVisibility();
        assertNull(mCoordinator.getPopupWindowForTesting());

        mFakeTimeTestRule.advanceMillis(200);
        mCoordinator.toggleVisibility();
        ShadowLooper.idleMainLooper();
        AnchoredPopupWindow reshownPopup = mCoordinator.getPopupWindowForTesting();
        assertNotNull(reshownPopup);
        assertTrue(reshownPopup.isShowing());
    }

    @Test
    public void testItemClick_dismissesPopup() {
        mCoordinator.toggleVisibility();
        ShadowLooper.idleMainLooper();
        AnchoredPopupWindow popup = mCoordinator.getPopupWindowForTesting();
        assertNotNull(popup);
        RecyclerView recyclerView = (RecyclerView) popup.getContentView();
        assertNotNull(recyclerView);
        recyclerView.measure(
                MeasureSpec.makeMeasureSpec(1000, MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(1000, MeasureSpec.AT_MOST));
        recyclerView.layout(0, 0, 1000, 1000);

        View signinButton = recyclerView.findViewById(R.id.account_menu_signin_button);
        assertNotNull(signinButton);
        signinButton.performClick();
        ShadowLooper.idleMainLooper();

        assertFalse(popup.isShowing());
        assertNull(mCoordinator.getPopupWindowForTesting());
        assertFalse(mAnchorView.isPressed());
        verify(mSigninCoordinator).startSigninFlow(any());
    }

    @Test
    public void testDestroy_dismissesPopupAndRemovesObservers() {
        mCoordinator.toggleVisibility();
        ShadowLooper.idleMainLooper();
        AnchoredPopupWindow popup = mCoordinator.getPopupWindowForTesting();
        assertNotNull(popup);
        assertTrue(popup.isShowing());

        mCoordinator.destroy();
        mCoordinator = null;
        ShadowLooper.idleMainLooper();

        assertFalse(popup.isShowing());
        assertFalse(mAnchorView.isPressed());
        verify(mSigninManager).removeSignInStateObserver(any());
        verify(mSyncService).removeSyncStateChangedListener(any());
    }
}
