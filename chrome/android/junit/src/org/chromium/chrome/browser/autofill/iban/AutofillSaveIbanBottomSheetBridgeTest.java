// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.iban;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;

import org.jni_zero.JniRawPtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.autofill.anchored_dialog.AnchoredDialogCoordinator;
import org.chromium.chrome.browser.autofill.anchored_dialog.AnchoredDialogCoordinatorProvider;
import org.chromium.chrome.browser.autofill.iban.AutofillSaveIbanBottomSheetBridge.NativeAutofillSaveIbanBottomSheetBridge;
import org.chromium.chrome.browser.layouts.LayoutManagerAppUtils;
import org.chromium.chrome.browser.layouts.ManagedLayoutManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.components.autofill.payments.AutofillSaveIbanUiInfo;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerFactory;
import org.chromium.components.browser_ui.bottomsheet.ManagedBottomSheetController;
import org.chromium.ui.base.WindowAndroid;

import java.util.Collections;

/** Unit tests for {@link AutofillSaveIbanBottomSheetBridge}. */
@RunWith(BaseRobolectricTestRunner.class)
public final class AutofillSaveIbanBottomSheetBridgeTest {
    private static final String USER_PROVIDED_NICKNAME = "My Doctor's IBAN";
    private static final AutofillSaveIbanUiInfo TEST_IBAN_UI_INFO =
            new AutofillSaveIbanUiInfo.Builder()
                    .withAcceptText("Save")
                    .withCancelText("No thanks")
                    .withDescriptionText("")
                    .withIbanValue("CH5604835012345678009")
                    .withTitleText("Save IBAN?")
                    .withLegalMessageLines(Collections.emptyList())
                    .withLogoIcon(0)
                    .withTitleText("")
                    .build();

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private JniRawPtr<NativeAutofillSaveIbanBottomSheetBridge> mMockPointer;
    @Mock private AutofillSaveIbanBottomSheetBridge.Natives mBridgeNatives;
    @Mock private ManagedBottomSheetController mBottomSheetController;
    @Mock private AnchoredDialogCoordinator mAnchoredDialogCoordinator;
    @Mock private ManagedLayoutManager mLayoutManager;
    @Mock private Profile mProfile;

    private AutofillSaveIbanBottomSheetBridge mAutofillSaveIbanBottomSheetBridge;
    private WindowAndroid mWindow;

    @Before
    public void setUp() {
        AutofillSaveIbanBottomSheetBridgeJni.setInstanceForTesting(mBridgeNatives);
        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        // set a MaterialComponents theme which is required for the `OutlinedBox` text field.
        activity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mWindow = new WindowAndroid(activity, /* occlusionTrackingAllowed= */ true);
        BottomSheetControllerFactory.attach(mWindow, mBottomSheetController);
        AnchoredDialogCoordinatorProvider.attach(mWindow, mAnchoredDialogCoordinator);
        LayoutManagerAppUtils.attach(mWindow, mLayoutManager);
        MockTabModel tabModel = new MockTabModel(mProfile, /* delegate= */ null);
        mAutofillSaveIbanBottomSheetBridge =
                new AutofillSaveIbanBottomSheetBridge(mMockPointer, mWindow, tabModel);
    }

    @After
    public void tearDown() {
        AnchoredDialogCoordinatorProvider.detach(mAnchoredDialogCoordinator);
        BottomSheetControllerFactory.detach(mBottomSheetController);
        LayoutManagerAppUtils.detach(mLayoutManager);
        mWindow.destroy();
    }

    private void stubShowContentShown() {
        stubShowContentResult(ShowContentResult.SHOWN);
    }

    private void stubShowContentResult(@ShowContentResult int result) {
        when(mBottomSheetController.requestShowContentWithResult(
                        any(AutofillSaveIbanBottomSheetContent.class), /* animate= */ eq(true)))
                .thenReturn(result);
    }

    @Test
    public void testRequestShowContent() {
        stubShowContentShown();
        assertTrue(mAutofillSaveIbanBottomSheetBridge.requestShowContent(TEST_IBAN_UI_INFO));

        verify(mBottomSheetController)
                .requestShowContentWithResult(
                        any(AutofillSaveIbanBottomSheetContent.class), /* animate= */ eq(true));
        // No decision has been made yet.
        verifyNoInteractions(mBridgeNatives);
    }

    @Test
    public void testRequestShowContent_withoutBottomSheetController_returnsFalse() {
        // E.g. while the window is closing. The bridge looks the controller up on construction.
        BottomSheetControllerFactory.detach(mBottomSheetController);
        AutofillSaveIbanBottomSheetBridge bridge =
                new AutofillSaveIbanBottomSheetBridge(
                        mMockPointer, mWindow, new MockTabModel(mProfile, /* delegate= */ null));

        // Native drops its delegate on false; no UI callback must follow, as that would count as a
        // user decision for a prompt that was never shown.
        assertFalse(bridge.requestShowContent(TEST_IBAN_UI_INFO));

        verifyNoInteractions(mBridgeNatives);
        verifyNoInteractions(mBottomSheetController);
    }

    @Test
    public void testRequestShowContent_whenNotShown_returnsFalse() {
        // E.g. the omnibox is focused, which suppresses the sheet.
        stubShowContentResult(ShowContentResult.QUEUED);

        // Native drops its delegate on false; no UI callback must follow, as that would count as a
        // user decision for a prompt that was never shown.
        assertFalse(mAutofillSaveIbanBottomSheetBridge.requestShowContent(TEST_IBAN_UI_INFO));

        verifyNoInteractions(mBridgeNatives);
    }

    @Test
    public void testHide() {
        stubShowContentShown();
        mAutofillSaveIbanBottomSheetBridge.requestShowContent(TEST_IBAN_UI_INFO);
        mAutofillSaveIbanBottomSheetBridge.hide();

        verify(mBottomSheetController)
                .hideContent(
                        any(AutofillSaveIbanBottomSheetContent.class),
                        /* animate= */ eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));
    }

    @Test
    public void testDestroy() {
        stubShowContentShown();
        mAutofillSaveIbanBottomSheetBridge.requestShowContent(TEST_IBAN_UI_INFO);
        mAutofillSaveIbanBottomSheetBridge.destroy();

        verify(mBottomSheetController)
                .hideContent(
                        any(AutofillSaveIbanBottomSheetContent.class),
                        /* animate= */ eq(true),
                        eq(StateChangeReason.NONE));
    }

    @Test
    public void testDestroy_whenCoordinatorHasNotBeenCreated() {
        mAutofillSaveIbanBottomSheetBridge.destroy();

        verifyNoInteractions(mBottomSheetController);
    }

    @Test
    public void testDestroy_whenDestroyed() {
        stubShowContentShown();
        mAutofillSaveIbanBottomSheetBridge.requestShowContent(TEST_IBAN_UI_INFO);

        mAutofillSaveIbanBottomSheetBridge.destroy();
        clearInvocations(mBottomSheetController);

        mAutofillSaveIbanBottomSheetBridge.destroy();
        verifyNoInteractions(mBottomSheetController);
    }

    @Test
    public void testOnUiAccepted_callsNativeOnUiAccepted() {
        mAutofillSaveIbanBottomSheetBridge.onUiAccepted(USER_PROVIDED_NICKNAME);

        verify(mBridgeNatives).onUiAccepted(mMockPointer, USER_PROVIDED_NICKNAME);
    }

    @Test
    public void testOnUiAccepted_doesNotCallNative_afterDestroy() {
        mAutofillSaveIbanBottomSheetBridge.destroy();

        mAutofillSaveIbanBottomSheetBridge.onUiAccepted(USER_PROVIDED_NICKNAME);

        verifyNoInteractions(mBridgeNatives);
    }

    @Test
    public void testOnUiCanceled_callsNativeOnUiCanceled() {
        mAutofillSaveIbanBottomSheetBridge.onUiCanceled();

        verify(mBridgeNatives).onUiCanceled(mMockPointer);
    }

    @Test
    public void testOnUiCanceled_doesNotCallNative_afterDestroy() {
        mAutofillSaveIbanBottomSheetBridge.destroy();

        mAutofillSaveIbanBottomSheetBridge.onUiCanceled();

        verifyNoInteractions(mBridgeNatives);
    }

    @Test
    public void testOnUiIgnored_callsNativeOnUiIgnored() {
        mAutofillSaveIbanBottomSheetBridge.onUiIgnored();

        verify(mBridgeNatives).onUiIgnored(mMockPointer);
    }

    @Test
    public void testOnUiIgnored_doesNotCallNative_afterDestroy() {
        mAutofillSaveIbanBottomSheetBridge.destroy();

        mAutofillSaveIbanBottomSheetBridge.onUiIgnored();

        verifyNoInteractions(mBridgeNatives);
    }
}
