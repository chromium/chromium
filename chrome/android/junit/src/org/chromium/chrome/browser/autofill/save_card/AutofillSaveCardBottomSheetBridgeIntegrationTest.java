// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.save_card;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.View.MeasureSpec;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.TextView;

import org.jni_zero.JniRawPtr;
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

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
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
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent.ContentPriority;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerFactory;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetTestSupport;
import org.chromium.components.browser_ui.bottomsheet.ManagedBottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.TestBottomSheetContent;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.insets.InsetObserver;

import java.util.Collections;

/**
 * Tests {@link AutofillSaveCardBottomSheetBridge} together with the real bottom sheet controller,
 * for the interactions between the save card sheet and other sheets that unit tests with a mocked
 * controller cannot cover.
 */
@RunWith(BaseRobolectricTestRunner.class)
public final class AutofillSaveCardBottomSheetBridgeIntegrationTest {
    private static final String CARD_LABEL = "Visa •••• 1111";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);
    @Mock private AutofillSaveCardBottomSheetBridge.Natives mBridgeNatives;
    @Mock private JniRawPtr<NativeAutofillSaveCardBottomSheetBridge> mNativeBridge;
    @Mock private AnchoredDialogCoordinator mAnchoredDialogCoordinator;
    @Mock private ManagedLayoutManager mLayoutManager;
    @Mock private Profile mProfile;
    @Mock private ScrimManager mScrimManager;
    @Mock private KeyboardVisibilityDelegate mKeyboardDelegate;
    @Mock private InsetObserver mInsetObserver;

    private Activity mActivity;
    private WindowAndroid mWindow;
    private ManagedBottomSheetController mController;
    private BottomSheetTestSupport mSheetSupport;
    private AutofillSaveCardBottomSheetBridge mBridge;

    @Before
    public void setUp() {
        AutofillSaveCardBottomSheetBridgeJni.setInstanceForTesting(mBridgeNatives);
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);

        // A laid out phone-sized view hierarchy, so that the sheet has a height to open to.
        FrameLayout outerRoot = new FrameLayout(mActivity);
        mActivity.setContentView(outerRoot);
        FrameLayout sheetContainer = new FrameLayout(mActivity);
        outerRoot.addView(
                sheetContainer,
                new FrameLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        outerRoot.measure(
                MeasureSpec.makeMeasureSpec(720, MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(1348, MeasureSpec.EXACTLY));
        outerRoot.layout(0, 0, 720, 1348);

        when(mInsetObserver.getSupplierForKeyboardInset())
                .thenReturn(ObservableSuppliers.createNonNull(0));

        OneshotSupplierImpl<ScrimManager> scrimSupplier = new OneshotSupplierImpl<>();
        scrimSupplier.set(mScrimManager);
        OneshotSupplierImpl<ViewGroup> rootSupplier = new OneshotSupplierImpl<>();
        rootSupplier.set(sheetContainer);
        mController =
                BottomSheetControllerFactory.createBottomSheetController(
                        scrimSupplier,
                        mActivity.getWindow(),
                        mKeyboardDelegate,
                        rootSupplier,
                        () -> 0,
                        /* desktopWindowStateManager= */ null,
                        mInsetObserver,
                        /* enableLargeFormFactorUi= */ false);
        mSheetSupport = new BottomSheetTestSupport(mController);

        mWindow = new WindowAndroid(mActivity, /* occlusionTrackingAllowed= */ true);
        BottomSheetControllerFactory.attach(mWindow, mController);
        AnchoredDialogCoordinatorProvider.attach(mWindow, mAnchoredDialogCoordinator);
        LayoutManagerAppUtils.attach(mWindow, mLayoutManager);
        mBridge =
                new AutofillSaveCardBottomSheetBridge(
                        mNativeBridge, mWindow, new MockTabModel(mProfile, /* delegate= */ null));
    }

    @After
    public void tearDown() {
        LayoutManagerAppUtils.detach(mLayoutManager);
        AnchoredDialogCoordinatorProvider.detach(mAnchoredDialogCoordinator);
        BottomSheetControllerFactory.detach(mController);
        mController.destroy();
        mWindow.destroy();
        mActivity.finish();
    }

    private static AutofillSaveCardUiInfo buildUiInfo() {
        return new AutofillSaveCardUiInfo.Builder()
                .withLogoIconDescription("")
                .withCardDetail(new CardDetail(/* iconId= */ 0, CARD_LABEL, "12/31"))
                .withCardDescription(CARD_LABEL)
                .withLegalMessageLines(Collections.emptyList())
                .withTitleText("Save card?")
                .withConfirmText("Save")
                .withCancelText("No thanks")
                .withDescriptionText("Save card to this device")
                .withLoadingDescription("Saving")
                .build();
    }

    /**
     * Shows a sheet of another feature and expands it. The save card sheet supersedes it: the
     * controller hides this sheet first and shows the save card sheet afterwards.
     */
    private TestBottomSheetContent showAndExpandOtherSheet() {
        TestBottomSheetContent otherContent =
                new TestBottomSheetContent(
                        mActivity, ContentPriority.HIGH, /* hasCustomLifecycle= */ false);
        assertTrue(mController.requestShowContent(otherContent, /* animate= */ false));
        mController.expandSheet(/* animate= */ false);
        mSheetSupport.endAllAnimations();
        assertEquals(otherContent, mController.getCurrentSheetContent());
        // The controller only notifies onSheetClosed() for a sheet that was open.
        assertTrue(mController.isSheetOpen());
        return otherContent;
    }

    // Regression test for crbug.com/597738800: the controller notifies every observer of
    // onSheetClosed() for the sheet that is closing. A save card sheet that is queued behind it
    // must not take that as a decision on its own prompt.
    @Test
    public void testSheetQueuedBehindClosingSheet_isShownAndKeepsItsPrompt() {
        showAndExpandOtherSheet();

        // The save card sheet supersedes the open sheet, which starts closing.
        assertTrue(mBridge.requestShowContent(buildUiInfo(), /* skipLoadingForFixFlow= */ false));
        mSheetSupport.endAllAnimations();

        // The other sheet closed with StateChangeReason.NONE while the save card sheet was still
        // queued. Without filtering, the save card lifecycle takes that as its own prompt being
        // ignored: it reports that to native and retracts the sheet, which is then never shown.
        verify(mBridgeNatives, never()).onUiIgnored(any());
        BottomSheetContent shown = mController.getCurrentSheetContent();
        assertTrue(
                "Expected the save card sheet, got " + shown,
                shown instanceof AutofillSaveCardBottomSheetContent);
        TextView cardLabel =
                shown.getContentView().findViewById(R.id.autofill_save_card_credit_card_label);
        assertEquals(CARD_LABEL, cardLabel.getText().toString());
        verify(mBridgeNatives).onUiShown(eq(mNativeBridge));

        // The prompt is still live: accepting it reaches native.
        shown.getContentView().findViewById(R.id.autofill_save_card_confirm_button).performClick();
        verify(mBridgeNatives).onUiAccepted(eq(mNativeBridge));
        verify(mBridgeNatives, never()).onUiIgnored(any());
        verify(mBridgeNatives, never()).onUiCanceled(any());
    }

    // The filter must not swallow the save card sheet's own close.
    @Test
    public void testOwnSheetDismissedByUser_reportsCanceled() {
        assertTrue(mBridge.requestShowContent(buildUiInfo(), /* skipLoadingForFixFlow= */ false));
        mSheetSupport.endAllAnimations();
        assertTrue(
                mController.getCurrentSheetContent() instanceof AutofillSaveCardBottomSheetContent);
        verify(mBridgeNatives).onUiShown(eq(mNativeBridge));

        assertTrue(mSheetSupport.handleBackPress());
        mSheetSupport.endAllAnimations();

        verify(mBridgeNatives).onUiCanceled(eq(mNativeBridge));
        verify(mBridgeNatives, never()).onUiIgnored(any());
    }
}
