// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.vcn;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;
import static org.robolectric.Robolectric.buildActivity;

import android.app.Activity;
import android.graphics.Bitmap;
import android.graphics.Bitmap.Config;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.autofill.AutofillImageFetcher;
import org.chromium.chrome.browser.autofill.AutofillImageFetcherFactory;
import org.chromium.chrome.browser.autofill.AutofillUiUtils.IconSpecs;
import org.chromium.chrome.browser.autofill.anchored_dialog.AnchoredDialogCoordinator;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.components.autofill.ImageSize;
import org.chromium.components.autofill.ImageType;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.ManagedBottomSheetController;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.url.GURL;

/** Unit test for {@link AutofillVcnEnrollBottomSheetCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public final class AutofillVcnEnrollBottomSheetCoordinatorTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private ManagedBottomSheetController mBottomSheetController;
    @Mock private AnchoredDialogCoordinator mAnchoredDialogCoordinator;
    @Mock private LayoutStateProvider mLayoutStateProvider;
    @Mock private Profile mProfile;
    @Mock private AutofillImageFetcher mImageFetcher;

    private final MonotonicObservableSupplier<TabModelSelector> mTabModelSelectorSupplier =
            ObservableSuppliers.alwaysNull();
    private WindowAndroid mWindow;
    private AutofillVcnEnrollBottomSheetCoordinator mCoordinator;
    private boolean mAcceptClicked;
    private boolean mCancelClicked;

    @Before
    public void setUp() {
        when(mBottomSheetController.requestShowContentWithResult(any(), anyBoolean()))
                .thenReturn(ShowContentResult.SHOWN);
        when(mLayoutStateProvider.isLayoutVisible(LayoutType.BROWSING)).thenReturn(true);

        AutofillImageFetcherFactory.setInstanceForTesting(mImageFetcher);
        Activity activity = buildActivity(Activity.class).create().get();
        mWindow = new WindowAndroid(activity, /* occlusionTrackingAllowed= */ true);
        setUpCreditCardWithCardArtUrl();
        mCoordinator =
                new AutofillVcnEnrollBottomSheetCoordinator(
                        mWindow.getContext().get(),
                        mBottomSheetController,
                        mAnchoredDialogCoordinator,
                        mProfile,
                        new PropertyModel.Builder(AutofillVcnEnrollBottomSheetProperties.ALL_KEYS),
                        mLayoutStateProvider,
                        mTabModelSelectorSupplier,
                        new AutofillVcnEnrollBottomSheetCoordinator.Delegate() {
                            @Override
                            public void onAccept() {
                                mAcceptClicked = true;
                            }

                            @Override
                            public void onCancel() {
                                mCancelClicked = true;
                            }

                            @Override
                            public void onDismiss() {}
                        });
    }

    private void setUpCreditCardWithCardArtUrl() {
        String cardArtUrl = "http://example.test/card.png";
        Bitmap bitmap = Bitmap.createBitmap(/* width= */ 5, /* height= */ 5, Config.ARGB_8888);
        when(mImageFetcher.getImageIfAvailable(
                        new GURL(cardArtUrl),
                        IconSpecs.create(
                                mWindow.getContext().get(),
                                ImageType.CREDIT_CARD_ART_IMAGE,
                                ImageSize.SMALL)))
                .thenReturn(bitmap);
        when(mImageFetcher.getImageIfAvailable(/* url= */ any(), /* iconSpecs= */ any()))
                .thenReturn(null);
    }

    @After
    public void tearDown() {
        mAcceptClicked = false;
        mCancelClicked = false;
        mWindow.destroy();
    }

    @Test
    public void testShow() {
        assertTrue(mCoordinator.requestShowContent());

        verify(mBottomSheetController)
                .requestShowContentWithResult(
                        any(AutofillVcnEnrollBottomSheetContent.class), /* animate= */ eq(true));
    }

    @Test
    public void testShow_queued() {
        when(mBottomSheetController.requestShowContentWithResult(any(), anyBoolean()))
                .thenReturn(ShowContentResult.QUEUED);

        assertFalse(mCoordinator.requestShowContent());

        verify(mBottomSheetController)
                .hideContent(
                        any(AutofillVcnEnrollBottomSheetContent.class),
                        /* animate= */ eq(false),
                        eq(BottomSheetController.StateChangeReason.NONE));
    }

    @Test
    public void testShow_failed() {
        when(mBottomSheetController.requestShowContentWithResult(any(), anyBoolean()))
                .thenReturn(ShowContentResult.FAILED);

        assertFalse(mCoordinator.requestShowContent());

        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
    }

    @Test
    public void testCannotShowWhenNotInBrowsingLayoutType() {
        // E.g., when in tab overview layout type.
        when(mLayoutStateProvider.isLayoutVisible(LayoutType.BROWSING)).thenReturn(false);

        mCoordinator.requestShowContent();

        verifyNoInteractions(mBottomSheetController);
    }

    @Test
    public void testHideAfterShow() {
        mCoordinator.requestShowContent();
        mCoordinator.hide();

        verify(mBottomSheetController)
                .hideContent(
                        any(AutofillVcnEnrollBottomSheetContent.class),
                        /* animate= */ eq(true),
                        eq(BottomSheetController.StateChangeReason.INTERACTION_COMPLETE));
    }

    @Test
    public void testHideWithoutShow() {
        mCoordinator.hide();

        verifyNoInteractions(mBottomSheetController);
    }

    @Test
    public void testClickAccept_enablesLoadingStateAndDoesNotDismissTheBottomSheet() {
        mCoordinator.requestShowContent();
        mCoordinator.getAutofillVcnEnrollBottomSheetViewForTesting().mAcceptButton.performClick();

        assertTrue(mAcceptClicked);
        assertTrue(
                mCoordinator
                        .getPropertyModelForTesting()
                        .get(AutofillVcnEnrollBottomSheetProperties.SHOW_LOADING_STATE));
        verify(mBottomSheetController, times(0)).hideContent(any(), anyBoolean(), anyInt());
    }

    @Test
    public void testClickCancelDismissesTheBottomSheet() {
        mCoordinator.requestShowContent();

        mCoordinator.getAutofillVcnEnrollBottomSheetViewForTesting().mCancelButton.performClick();

        assertTrue(mCancelClicked);
        verify(mBottomSheetController)
                .hideContent(
                        any(AutofillVcnEnrollBottomSheetContent.class),
                        /* animate= */ eq(true),
                        eq(BottomSheetController.StateChangeReason.INTERACTION_COMPLETE));
    }
}
