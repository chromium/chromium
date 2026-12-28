// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.save_card;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;

import org.jni_zero.JniRawPtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.autofill.anchored_dialog.AnchoredDialogCoordinator;
import org.chromium.chrome.browser.autofill.anchored_dialog.AnchoredDialogCoordinatorProvider;
import org.chromium.chrome.browser.autofill.save_card.AutofillSaveCardBottomSheetBridge.NativeAutofillSaveCardBottomSheetBridge;
import org.chromium.chrome.browser.layouts.LayoutManagerAppUtils;
import org.chromium.chrome.browser.layouts.ManagedLayoutManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.components.autofill.payments.AutofillSaveCardUiInfo;
import org.chromium.components.autofill.payments.CardDetail;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerFactory;
import org.chromium.components.browser_ui.bottomsheet.ManagedBottomSheetController;
import org.chromium.ui.base.WindowAndroid;

import java.util.Collections;

/** Unit tests for {@link AutofillSaveCardBottomSheetBridge}. */
@RunWith(BaseRobolectricTestRunner.class)
public final class AutofillSaveCardBottomSheetBridgeTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private AutofillSaveCardBottomSheetBridge.Natives mBridgeNatives;

    @Mock
    private JniRawPtr<NativeAutofillSaveCardBottomSheetBridge>
            mNativeAutofillSaveCardBottomSheetBridge;

    private WindowAndroid mWindow;
    @Mock private ManagedBottomSheetController mBottomSheetController;
    @Mock private AnchoredDialogCoordinator mAnchoredDialogCoordinator;
    @Mock private ManagedLayoutManager mLayoutManager;
    @Mock private Profile mProfile;
    private AutofillSaveCardBottomSheetBridge mBridge;

    @Before
    public void setUp() {
        AutofillSaveCardBottomSheetBridgeJni.setInstanceForTesting(mBridgeNatives);
        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        mWindow = new WindowAndroid(activity, /* occlusionTrackingAllowed= */ true);
        BottomSheetControllerFactory.attach(mWindow, mBottomSheetController);
        AnchoredDialogCoordinatorProvider.attach(mWindow, mAnchoredDialogCoordinator);
        LayoutManagerAppUtils.attach(mWindow, mLayoutManager);
        MockTabModel tabModel = new MockTabModel(mProfile, /* delegate= */ null);
        mBridge =
                new AutofillSaveCardBottomSheetBridge(
                        mNativeAutofillSaveCardBottomSheetBridge, mWindow, tabModel);
        when(mBottomSheetController.requestShowContentWithResult(
                        any(AutofillSaveCardBottomSheetContent.class), eq(true)))
                .thenReturn(ShowContentResult.SHOWN);
    }

    @After
    public void tearDown() {
        LayoutManagerAppUtils.detach(mLayoutManager);
        AnchoredDialogCoordinatorProvider.detach(mAnchoredDialogCoordinator);
        BottomSheetControllerFactory.detach(mBottomSheetController);
        mWindow.destroy();
    }

    private boolean requestShowContent() {
        return requestShowContent(mBridge);
    }

    private static boolean requestShowContent(AutofillSaveCardBottomSheetBridge bridge) {
        return bridge.requestShowContent(
                buildUiInfo(/* isForUpload= */ false), /* skipLoadingForFixFlow= */ false);
    }

    private static AutofillSaveCardUiInfo buildUiInfo(boolean isForUpload) {
        return new AutofillSaveCardUiInfo.Builder()
                .withIsForUpload(isForUpload)
                .withLogoIconDescription("")
                .withCardDetail(new CardDetail(/* iconId= */ 0, "label", "subLabel"))
                .withCardDescription("Card description")
                .withLegalMessageLines(Collections.emptyList())
                .withTitleText("Title")
                .withConfirmText("Confirm")
                .withCancelText("Cancel")
                .withDescriptionText("Description")
                .withLoadingDescription("Loading description")
                .build();
    }

    /** Returns the content of the prompt that was requested last. */
    private AutofillSaveCardBottomSheetContent lastRequestedContent() {
        ArgumentCaptor<AutofillSaveCardBottomSheetContent> contentCaptor =
                ArgumentCaptor.forClass(AutofillSaveCardBottomSheetContent.class);
        verify(mBottomSheetController, atLeastOnce())
                .requestShowContentWithResult(contentCaptor.capture(), /* animate= */ eq(true));
        return contentCaptor.getValue();
    }

    /**
     * Shows an upload save prompt and accepts it, which puts the sheet into the loading state until
     * native hides it once the upload completes.
     *
     * @return The content of that prompt.
     */
    private AutofillSaveCardBottomSheetContent showUploadPromptAndAccept() {
        assertTrue(
                mBridge.requestShowContent(
                        buildUiInfo(/* isForUpload= */ true), /* skipLoadingForFixFlow= */ false));
        AutofillSaveCardBottomSheetContent content = lastRequestedContent();
        content.getContentView()
                .findViewById(R.id.autofill_save_card_confirm_button)
                .performClick();
        verify(mBridgeNatives).onUiAccepted(eq(mNativeAutofillSaveCardBottomSheetBridge));
        return content;
    }

    @Test
    public void testRequestShowContent() {
        assertTrue(requestShowContent());

        verify(mBottomSheetController)
                .requestShowContentWithResult(
                        any(AutofillSaveCardBottomSheetContent.class), /* animate= */ eq(true));
        verify(mBridgeNatives).onUiShown(eq(mNativeAutofillSaveCardBottomSheetBridge));
        // No decision has been made yet.
        verifyNoMoreInteractions(mBridgeNatives);
    }

    @Test
    public void testRequestShowContent_withoutBottomSheetController_returnsFalse() {
        // E.g. while the window is closing. The bridge looks the controller up on construction.
        BottomSheetControllerFactory.detach(mBottomSheetController);
        AutofillSaveCardBottomSheetBridge bridge =
                new AutofillSaveCardBottomSheetBridge(
                        mNativeAutofillSaveCardBottomSheetBridge,
                        mWindow,
                        new MockTabModel(mProfile, /* delegate= */ null));

        // Native drops its delegate on false; no UI callback must follow, as that would count as a
        // user decision for a prompt that was never shown.
        assertFalse(requestShowContent(bridge));

        verifyNoInteractions(mBridgeNatives);
        verifyNoInteractions(mBottomSheetController);
    }

    @Test
    public void testRequestShowContent_whenNotShown_returnsFalse() {
        // E.g. while the omnibox is focused.
        when(mBottomSheetController.requestShowContentWithResult(
                        any(AutofillSaveCardBottomSheetContent.class), eq(true)))
                .thenReturn(ShowContentResult.QUEUED);

        // Native drops its delegate on false; no UI callback must follow, as that would count as a
        // user decision for a prompt that was never shown.
        assertFalse(requestShowContent());

        verifyNoInteractions(mBridgeNatives);
    }

    @Test
    public void testRequestShowContent_whenNotShown_hideStillReachesPreviousSheet() {
        // Native has already dropped the accepted prompt's delegate, so it lets a new request
        // through while the sheet of the accepted prompt still shows the upload progress.
        AutofillSaveCardBottomSheetContent loadingContent = showUploadPromptAndAccept();
        clearInvocations(mBridgeNatives);
        when(mBottomSheetController.requestShowContentWithResult(
                        any(AutofillSaveCardBottomSheetContent.class), eq(true)))
                .thenReturn(ShowContentResult.QUEUED);

        assertFalse(requestShowContent());
        verifyNoInteractions(mBridgeNatives);

        // Native hides the sheet once the upload completes.
        mBridge.hide();
        verify(mBottomSheetController)
                .hideContent(
                        loadingContent,
                        /* animate= */ true,
                        StateChangeReason.INTERACTION_COMPLETE);
    }

    @Test
    public void testRequestShowContent_afterPreviousPromptDeclined_showsNewPrompt() {
        assertTrue(requestShowContent());
        AutofillSaveCardBottomSheetContent declinedContent = lastRequestedContent();
        declinedContent
                .getContentView()
                .findViewById(R.id.autofill_save_card_cancel_button)
                .performClick();
        verify(mBridgeNatives).onUiCanceled(eq(mNativeAutofillSaveCardBottomSheetBridge));
        clearInvocations(mBridgeNatives, mBottomSheetController);

        assertTrue(requestShowContent());
        AutofillSaveCardBottomSheetContent newContent = lastRequestedContent();
        assertNotSame(declinedContent, newContent);
        verify(mBridgeNatives).onUiShown(eq(mNativeAutofillSaveCardBottomSheetBridge));

        // hide() now acts on the new prompt.
        mBridge.hide();
        verify(mBottomSheetController)
                .hideContent(
                        newContent, /* animate= */ true, StateChangeReason.INTERACTION_COMPLETE);
    }

    @Test
    public void testHide() {
        requestShowContent();
        mBridge.hide();

        verify(mBottomSheetController)
                .hideContent(
                        any(AutofillSaveCardBottomSheetContent.class),
                        /* animate= */ eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));
    }

    @Test
    public void testHide_whenCoordinatorHasNotBeenCreated() {
        // Native hides the prompt whenever a card upload completes, which can happen before any
        // prompt was created by this bridge.
        mBridge.hide();

        verifyNoInteractions(mBottomSheetController);
        verifyNoInteractions(mBridgeNatives);
    }

    @Test
    public void testDestroy() {
        requestShowContent();
        mBridge.destroy();

        verify(mBottomSheetController)
                .hideContent(
                        any(AutofillSaveCardBottomSheetContent.class),
                        /* animate= */ eq(true),
                        eq(StateChangeReason.NONE));
        verify(mNativeAutofillSaveCardBottomSheetBridge).release();
    }

    @Test
    public void testDestroy_whenCoordinatorHasNotBeenCreated() {
        mBridge.destroy();

        verifyNoInteractions(mBottomSheetController);
        verify(mNativeAutofillSaveCardBottomSheetBridge).release();
    }

    @Test
    public void testDestroy_whenDestroyed() {
        requestShowContent();

        mBridge.destroy();
        clearInvocations(mBottomSheetController, mNativeAutofillSaveCardBottomSheetBridge);

        mBridge.destroy();
        verifyNoInteractions(mBottomSheetController, mNativeAutofillSaveCardBottomSheetBridge);
    }

    @Test
    public void testOnUiShown() {
        mBridge.onUiShown();

        verify(mBridgeNatives).onUiShown(eq(mNativeAutofillSaveCardBottomSheetBridge));
    }

    @Test
    public void testOnUiShown_whenDestroyed() {
        mBridge.destroy();

        mBridge.onUiShown();

        verifyNoInteractions(mBridgeNatives);
    }

    @Test
    public void testOnUiAccepted() {
        mBridge.onUiAccepted();

        verify(mBridgeNatives).onUiAccepted(eq(mNativeAutofillSaveCardBottomSheetBridge));
    }

    @Test
    public void testOnUiAccepted_whenDestroyed() {
        mBridge.destroy();

        mBridge.onUiAccepted();

        verifyNoInteractions(mBridgeNatives);
    }

    @Test
    public void testOnUiCanceled() {
        mBridge.onUiCanceled();

        verify(mBridgeNatives).onUiCanceled(eq(mNativeAutofillSaveCardBottomSheetBridge));
    }

    @Test
    public void testOnUiCanceled_whenDestroyed() {
        mBridge.destroy();

        mBridge.onUiCanceled();

        verifyNoInteractions(mBridgeNatives);
    }

    @Test
    public void testOnUiIgnored() {
        mBridge.onUiIgnored();

        verify(mBridgeNatives).onUiIgnored(eq(mNativeAutofillSaveCardBottomSheetBridge));
    }

    @Test
    public void testOnUiIgnored_whenDestroyed() {
        mBridge.destroy();

        mBridge.onUiIgnored();

        verifyNoInteractions(mBridgeNatives);
    }
}
