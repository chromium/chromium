// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.educational_tip;

import static org.junit.Assert.assertEquals;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.CallbackController;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.educational_tip.cards.HistorySyncPromoCoordinator;
import org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.setup_list.SetupListManager;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncCoordinator;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.identitymanager.PrimaryAccountChangeEvent;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.sync.SyncService;
import org.chromium.components.sync.UserSelectableType;

import java.util.Set;

/** Test relating to {@link HistorySyncPromoCoordinator} */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(SigninFeatures.ENABLE_ACTIVITYLESS_SIGNIN_ALL_ENTRY_POINT)
public class HistorySyncPromoCoordinatorUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Runnable mOnModuleClickedCallback;
    @Mock private Runnable mRemoveModuleCallback;
    @Mock private EducationTipModuleActionDelegate mActionDelegate;
    @Mock private IdentityManager mIdentityManager;
    @Mock private Profile mProfile;
    @Mock private IdentityServicesProvider mIdentityServicesProvider;
    @Mock private SyncService mSyncService;
    @Mock private SetupListManager mSetupListManager;
    @Mock private BottomSheetSigninAndHistorySyncCoordinator mSignInCoordinator;

    @Captor
    private ArgumentCaptor<BottomSheetSigninAndHistorySyncCoordinator.Delegate>
            mSignInDelegateCaptor;

    private CallbackController mCallbackController;
    private HistorySyncPromoCoordinator mHistorySyncPromoCoordinator;

    @Before
    public void setUp() {
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mActionDelegate.getProfileSupplier())
                .thenReturn(ObservableSuppliers.createNonNull(mProfile));
        IdentityServicesProvider.setInstanceForTests(mIdentityServicesProvider);
        when(mIdentityServicesProvider.getIdentityManager(mProfile)).thenReturn(mIdentityManager);
        SyncServiceFactory.setInstanceForTesting(mSyncService);
        SetupListManager.setInstanceForTesting(mSetupListManager);
        when(mActionDelegate.createBottomSheetSigninAndHistorySyncCoordinator(
                        any(), eq(SigninAccessPoint.HISTORY_SYNC_EDUCATIONAL_TIP)))
                .thenReturn(mSignInCoordinator);

        mCallbackController = new CallbackController();
        mHistorySyncPromoCoordinator =
                new HistorySyncPromoCoordinator(
                        mOnModuleClickedCallback,
                        mCallbackController,
                        mActionDelegate,
                        mRemoveModuleCallback);
    }

    @Test
    public void testGetCardImage_SetupList() {
        when(mSetupListManager.isSetupListModule(ModuleType.HISTORY_SYNC_PROMO)).thenReturn(true);
        assertEquals(
                R.drawable.setup_list_history_sync_promo_logo,
                mHistorySyncPromoCoordinator.getCardImage());
    }

    @Test
    public void testGetCardImage_Default() {
        when(mSetupListManager.isSetupListModule(ModuleType.HISTORY_SYNC_PROMO)).thenReturn(false);
        assertEquals(
                R.drawable.history_sync_promo_logo, mHistorySyncPromoCoordinator.getCardImage());
    }

    @Test
    public void testSyncStateChanged_SetupList_MarksCompleteOnly() {
        when(mSetupListManager.isSetupListModule(ModuleType.HISTORY_SYNC_PROMO)).thenReturn(true);
        when(mSyncService.getSelectedTypes())
                .thenReturn(Set.of(UserSelectableType.HISTORY, UserSelectableType.TABS));

        mHistorySyncPromoCoordinator.syncStateChanged();

        // Should mark complete, but NOT call remove.
        // The animation will be triggered by onShown() or on return from UI.
        verify(mSetupListManager)
                .setModuleCompleted(ModuleType.HISTORY_SYNC_PROMO, /* silent= */ true);
        verify(mRemoveModuleCallback, never()).run();
    }

    @Test
    public void testSyncStateChanged_Default_RemovesModule() {
        when(mSetupListManager.isSetupListModule(ModuleType.HISTORY_SYNC_PROMO)).thenReturn(false);
        when(mSyncService.getSelectedTypes())
                .thenReturn(Set.of(UserSelectableType.HISTORY, UserSelectableType.TABS));

        mHistorySyncPromoCoordinator.syncStateChanged();

        verify(mRemoveModuleCallback).run();
        verify(mSetupListManager, never()).setModuleCompleted(anyInt(), anyBoolean());
    }

    @Test
    public void testSyncStateChanged_IncompleteSyncTypes_DoesNotRemoveModule() {
        when(mSyncService.getSelectedTypes()).thenReturn(Set.of(UserSelectableType.BOOKMARKS));
        mHistorySyncPromoCoordinator.syncStateChanged();

        when(mSyncService.getSelectedTypes()).thenReturn(Set.of(UserSelectableType.HISTORY));
        mHistorySyncPromoCoordinator.syncStateChanged();

        when(mSyncService.getSelectedTypes()).thenReturn(Set.of(UserSelectableType.TABS));
        mHistorySyncPromoCoordinator.syncStateChanged();

        verify(mRemoveModuleCallback, never()).run();
        verify(mSetupListManager, never()).setModuleCompleted(anyInt(), anyBoolean());
    }

    @Test
    public void testCardRemovedOnSignout() {
        mHistorySyncPromoCoordinator.onPrimaryAccountChanged(
                new PrimaryAccountChangeEvent(PrimaryAccountChangeEvent.Type.CLEARED));

        verify(mRemoveModuleCallback).run();
    }

    @Test
    public void testOnPrimaryAccountChanged_AccountSet_DoesNotRemoveModule() {
        mHistorySyncPromoCoordinator.onPrimaryAccountChanged(
                new PrimaryAccountChangeEvent(PrimaryAccountChangeEvent.Type.SET));

        verify(mRemoveModuleCallback, never()).run();
    }

    @Test
    @DisableFeatures(SigninFeatures.ENABLE_ACTIVITYLESS_SIGNIN_ALL_ENTRY_POINT)
    public void testOnCardClicked_Legacy() {
        mHistorySyncPromoCoordinator.onCardClicked();

        verify(mActionDelegate).showHistorySyncOptInLegacy(mRemoveModuleCallback);
        verify(mOnModuleClickedCallback).run();
        verify(mActionDelegate, never())
                .createBottomSheetSigninAndHistorySyncCoordinator(any(), anyInt());
    }

    @Test
    public void testOnCardClicked() {
        mHistorySyncPromoCoordinator.onCardClicked();

        verify(mActionDelegate).createHistorySyncBottomSheetConfig();
        verify(mSignInCoordinator).startSigninFlow(any());
        verify(mOnModuleClickedCallback).run();
        verify(mActionDelegate, never()).showHistorySyncOptInLegacy(any());
    }

    @Test
    public void testOnFlowComplete_RemovesModule() {
        verify(mActionDelegate)
                .createBottomSheetSigninAndHistorySyncCoordinator(
                        mSignInDelegateCaptor.capture(),
                        eq(SigninAccessPoint.HISTORY_SYNC_EDUCATIONAL_TIP));

        mSignInDelegateCaptor
                .getValue()
                .onFlowComplete(SigninAndHistorySyncCoordinator.Result.aborted());
        verify(mRemoveModuleCallback).run();
    }

    @Test
    public void testDestroy_UnregistersObserversAndCancelsCallbacks() {
        verify(mActionDelegate)
                .createBottomSheetSigninAndHistorySyncCoordinator(
                        mSignInDelegateCaptor.capture(),
                        eq(SigninAccessPoint.HISTORY_SYNC_EDUCATIONAL_TIP));

        mHistorySyncPromoCoordinator.destroy();
        mCallbackController.destroy();

        verify(mIdentityManager).removeObserver(mHistorySyncPromoCoordinator);
        verify(mSyncService).removeSyncStateChangedListener(mHistorySyncPromoCoordinator);
        verify(mSignInCoordinator).destroy();

        mHistorySyncPromoCoordinator.onCardClicked();
        mSignInDelegateCaptor
                .getValue()
                .onFlowComplete(SigninAndHistorySyncCoordinator.Result.aborted());
        verify(mSignInCoordinator, never()).startSigninFlow(any());
        verify(mOnModuleClickedCallback, never()).run();
        verify(mRemoveModuleCallback, never()).run();
    }
}
