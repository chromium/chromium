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
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;

import android.app.Activity;
import android.content.res.Resources;
import android.graphics.Color;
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
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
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
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent.HeightMode;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetType;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.util.CustomTabLauncher;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.sync.SyncService;
import org.chromium.ui.base.WindowAndroid;

/** Unit tests for {@link AccountMenuBottomSheetCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures({
    SigninFeatures.ENABLE_ACTIVITYLESS_SIGNIN_ALL_ENTRY_POINT,
    SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS,
})
public class AccountMenuBottomSheetCoordinatorTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Rule
    public final AccountManagerTestRule mAccountManagerTestRule = new AccountManagerTestRule();

    @Mock private WindowAndroid mWindowAndroid;
    @Mock private Profile mProfile;
    @Mock private SigninManager mSigninManager;
    @Mock private SyncService mSyncService;
    @Mock private BottomSheetSigninAndHistorySyncCoordinator mSigninCoordinator;
    @Mock private SigninAndHistorySyncActivityLauncher mSigninLauncher;
    @Mock private CustomTabLauncher mCustomTabLauncher;
    @Mock private SigninMetricsUtils.Natives mSigninMetricsUtilsNativeMock;
    @Mock private BottomSheetController mBottomSheetController;

    private Activity mActivity;
    private AccountMenuBottomSheetCoordinator mCoordinator;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);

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
        }
    }

    private AccountMenuBottomSheetCoordinator createCoordinator() {
        return new AccountMenuBottomSheetCoordinator(
                mActivity,
                mProfile,
                mWindowAndroid,
                mSigninCoordinator,
                mSigninLauncher,
                mCustomTabLauncher,
                mBottomSheetController);
    }

    @Test
    public void testConstructor_offTheRecordProfile_throws() {
        doReturn(true).when(mProfile).isOffTheRecord();
        assertThrows(IllegalStateException.class, this::createCoordinator);
    }

    @Test
    public void testToggleVisibility_requestsBottomSheetContentAndRecordsMetrics() {
        BottomSheetContent sheetContent = mCoordinator.getBottomSheetContentForTesting();
        doReturn(true)
                .when(mBottomSheetController)
                .requestShowContent(sheetContent, /* animate= */ true);
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.AccountMenu.Event", Event.SHOWN_SIGNED_OUT);

        mCoordinator.toggleVisibility();

        watcher.assertExpected();
        verify(mBottomSheetController).requestShowContent(sheetContent, /* animate= */ true);

        View contentView = sheetContent.getContentView();
        assertEquals(R.id.account_menu_container, contentView.getId());
        RecyclerView recyclerView = (RecyclerView) contentView;
        assertNotNull(recyclerView.getAdapter());
        assertTrue(recyclerView.getAdapter().getItemCount() > 0);
    }

    @Test
    public void testToggleVisibility_whenRequestRejected_retractsRequestAndSkipsMetrics() {
        BottomSheetContent sheetContent = mCoordinator.getBottomSheetContentForTesting();
        doReturn(false)
                .when(mBottomSheetController)
                .requestShowContent(sheetContent, /* animate= */ true);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder().expectNoRecords("Signin.AccountMenu.Event").build();

        mCoordinator.toggleVisibility();

        watcher.assertExpected();
        verify(mSigninMetricsUtilsNativeMock, never()).logSigninOffered(anyInt(), anyInt());
        verify(mBottomSheetController).requestShowContent(sheetContent, /* animate= */ true);
        verify(mBottomSheetController).hideContent(sheetContent, /* animate= */ false);
    }

    @Test
    public void testToggleVisibility_whenAlreadyShowing_dismissesBottomSheet() {
        BottomSheetContent sheetContent = mCoordinator.getBottomSheetContentForTesting();
        doReturn(sheetContent).when(mBottomSheetController).getCurrentSheetContent();
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder().expectNoRecords("Signin.AccountMenu.Event").build();

        mCoordinator.toggleVisibility();

        watcher.assertExpected();
        verify(mBottomSheetController, never()).requestShowContent(any(), anyBoolean());
        verify(mBottomSheetController)
                .hideContent(
                        sheetContent, /* animate= */ true, StateChangeReason.INTERACTION_COMPLETE);
    }

    @Test
    public void testItemClick_dismissesBottomSheet() {
        BottomSheetContent sheetContent = mCoordinator.getBottomSheetContentForTesting();
        doReturn(true)
                .when(mBottomSheetController)
                .requestShowContent(sheetContent, /* animate= */ true);

        mCoordinator.toggleVisibility();
        RecyclerView recyclerView = (RecyclerView) sheetContent.getContentView();
        assertNotNull(recyclerView);
        recyclerView.measure(
                MeasureSpec.makeMeasureSpec(1000, MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(1000, MeasureSpec.AT_MOST));
        recyclerView.layout(0, 0, 1000, 1000);

        View signinButton = recyclerView.findViewById(R.id.account_menu_signin_button);
        assertNotNull(signinButton);
        signinButton.performClick();

        verify(mBottomSheetController)
                .hideContent(
                        sheetContent, /* animate= */ true, StateChangeReason.INTERACTION_COMPLETE);
        verify(mSigninCoordinator).startSigninFlow(any());
    }

    @Test
    public void testDestroy_hidesBottomSheetContentWithoutAnimationAndRemovesObservers() {
        BottomSheetContent sheetContent = mCoordinator.getBottomSheetContentForTesting();
        mCoordinator.destroy();
        mCoordinator = null;

        verify(mBottomSheetController).hideContent(sheetContent, /* animate= */ false);
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mSigninManager).removeSignInStateObserver(any());
        verify(mSyncService).removeSyncStateChangedListener(any());
    }

    @Test
    public void testBottomSheetContentProperties() {
        BottomSheetContent sheetContent = mCoordinator.getBottomSheetContentForTesting();

        assertNull(sheetContent.getToolbarView());
        assertEquals(0, sheetContent.getVerticalScrollOffset());
        assertTrue(sheetContent.swipeToDismissEnabled());
        assertTrue(sheetContent.showHandlebar());
        assertEquals(HeightMode.WRAP_CONTENT, sheetContent.getFullHeightRatio(), 0f);
        assertEquals(HeightMode.DISABLED, sheetContent.getHalfHeightRatio(), 0f);

        BottomSheetType sheetType = sheetContent.getSheetType();
        assertTrue(sheetType.isUserInitiated());
        assertTrue(sheetType.isModal());
        assertFalse(sheetType.isUserCritical());

        assertEquals(Resources.ID_NULL, sheetContent.getSheetHalfHeightAccessibilityStringId());
        assertEquals(
                R.string.account_menu_bottom_sheet_accessibility_opened,
                sheetContent.getSheetFullHeightAccessibilityStringId());
        assertEquals(
                R.string.account_menu_bottom_sheet_accessibility_closed,
                sheetContent.getSheetClosedAccessibilityStringId());
    }

    @Test
    public void testBackgroundColorOverride_refinementsEnabled() {
        BottomSheetContent sheetContent = mCoordinator.getBottomSheetContentForTesting();
        assertEquals(
                SemanticColorUtils.getSettingsBackgroundColor(mActivity),
                sheetContent.getSheetBackgroundColorOverride());
    }

    @Test
    @DisableFeatures(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS)
    public void testBackgroundColorOverride_refinementsDisabled() {
        assertEquals(
                Color.TRANSPARENT,
                mCoordinator.getBottomSheetContentForTesting().getSheetBackgroundColorOverride());
    }

    @Test
    public void testSheetContentDestroy_doesNotPreventReshow() {
        BottomSheetContent sheetContent = mCoordinator.getBottomSheetContentForTesting();
        doReturn(true)
                .when(mBottomSheetController)
                .requestShowContent(eq(sheetContent), /* animate= */ eq(true));
        sheetContent.destroy();
        verify(mSigninManager, never()).removeSignInStateObserver(any());

        mCoordinator.toggleVisibility();
        verify(mBottomSheetController).requestShowContent(sheetContent, /* animate= */ true);
    }
}
