// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.iban;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;

import androidx.browser.customtabs.CustomTabsIntent;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowActivity;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.autofill.anchored_dialog.AnchoredDialogCoordinator;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.components.autofill.payments.AutofillSaveIbanUiInfo;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;

import java.util.Collections;

@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.CCT_DONT_OVERRIDE_INTENT_MIME_TYPE)
public final class AutofillSaveIbanBottomSheetCoordinatorTest {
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

    @Mock private AutofillSaveIbanBottomSheetBridge mDelegate;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private AnchoredDialogCoordinator mAnchoredDialogCoordinator;
    @Mock private LayoutStateProvider mLayoutStateProvider;
    @Mock private TabModel mTabModel;

    private Activity mActivity;
    private ShadowActivity mShadowActivity;
    private AutofillSaveIbanBottomSheetCoordinator mCoordinator;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).create().get();
        // set a MaterialComponents theme which is required for the `OutlinedBox` text field.
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mShadowActivity = shadowOf(mActivity);
        mCoordinator =
                new AutofillSaveIbanBottomSheetCoordinator(
                        mDelegate,
                        TEST_IBAN_UI_INFO,
                        mActivity,
                        mBottomSheetController,
                        mAnchoredDialogCoordinator,
                        mLayoutStateProvider,
                        mTabModel);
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
        assertTrue(mCoordinator.requestShowContent());

        verify(mBottomSheetController)
                .requestShowContentWithResult(
                        any(AutofillSaveIbanBottomSheetContent.class), /* animate= */ eq(true));
    }

    @Test
    public void testRequestShowContent_whenNotShown_returnsFalse() {
        stubShowContentResult(ShowContentResult.FAILED);

        assertFalse(mCoordinator.requestShowContent());
    }

    @Test
    public void testDestroy() {
        stubShowContentShown();
        mCoordinator.requestShowContent();
        mCoordinator.destroy(BottomSheetController.StateChangeReason.NONE);

        verify(mBottomSheetController)
                .hideContent(
                        any(AutofillSaveIbanBottomSheetContent.class),
                        /* animate= */ eq(true),
                        eq(BottomSheetController.StateChangeReason.NONE));
    }

    @Test
    public void testInitialModelValues() {
        assertEquals(
                TEST_IBAN_UI_INFO.getLogoIcon(),
                mCoordinator
                        .getPropertyModelForTesting()
                        .get(AutofillSaveIbanBottomSheetProperties.LOGO_ICON));
        assertEquals(
                TEST_IBAN_UI_INFO.getIbanValue(),
                mCoordinator
                        .getPropertyModelForTesting()
                        .get(AutofillSaveIbanBottomSheetProperties.IBAN_VALUE));
        assertEquals(
                TEST_IBAN_UI_INFO.getTitleText(),
                mCoordinator
                        .getPropertyModelForTesting()
                        .get(AutofillSaveIbanBottomSheetProperties.TITLE));
        assertEquals(
                TEST_IBAN_UI_INFO.getDescriptionText(),
                mCoordinator
                        .getPropertyModelForTesting()
                        .get(AutofillSaveIbanBottomSheetProperties.DESCRIPTION));
        assertEquals(
                TEST_IBAN_UI_INFO.getAcceptText(),
                mCoordinator
                        .getPropertyModelForTesting()
                        .get(AutofillSaveIbanBottomSheetProperties.ACCEPT_BUTTON_LABEL));
        assertEquals(
                TEST_IBAN_UI_INFO.getCancelText(),
                mCoordinator
                        .getPropertyModelForTesting()
                        .get(AutofillSaveIbanBottomSheetProperties.CANCEL_BUTTON_LABEL));

        assertEquals(
                TEST_IBAN_UI_INFO.getLegalMessageLines().size(),
                mCoordinator
                        .getPropertyModelForTesting()
                        .get(AutofillSaveIbanBottomSheetProperties.LEGAL_MESSAGE)
                        .mLines
                        .size());
        for (int i = 0; i < TEST_IBAN_UI_INFO.getLegalMessageLines().size(); i++) {
            assertEquals(
                    TEST_IBAN_UI_INFO.getLegalMessageLines().get(i).text,
                    mCoordinator
                            .getPropertyModelForTesting()
                            .get(AutofillSaveIbanBottomSheetProperties.LEGAL_MESSAGE)
                            .mLines
                            .get(i)
                            .text);
        }
    }

    @Test
    public void testClickAccept_savesEmptyNicknameIfNoneEntered() {
        stubShowContentShown();
        mCoordinator.requestShowContent();

        mCoordinator.getAutofillSaveIbanBottomSheetViewForTesting().mAcceptButton.performClick();

        verify(mDelegate).onUiAccepted("");
        verify(mBottomSheetController)
                .hideContent(
                        any(AutofillSaveIbanBottomSheetContent.class),
                        /* animate= */ eq(true),
                        eq(BottomSheetController.StateChangeReason.INTERACTION_COMPLETE));
    }

    @Test
    public void testClickAccept_savesCorrectNickname() {
        String expectedNickname = "My IBAN";
        stubShowContentShown();
        mCoordinator.requestShowContent();
        mCoordinator
                .getAutofillSaveIbanBottomSheetViewForTesting()
                .mNickname
                .setText(expectedNickname);

        mCoordinator.getAutofillSaveIbanBottomSheetViewForTesting().mAcceptButton.performClick();

        verify(mDelegate).onUiAccepted(expectedNickname);
        verify(mBottomSheetController)
                .hideContent(
                        any(AutofillSaveIbanBottomSheetContent.class),
                        /* animate= */ eq(true),
                        eq(BottomSheetController.StateChangeReason.INTERACTION_COMPLETE));
    }

    @Test
    public void testClickCancel() {
        stubShowContentShown();
        mCoordinator.requestShowContent();
        mCoordinator.getAutofillSaveIbanBottomSheetViewForTesting().mCancelButton.performClick();

        verify(mDelegate).onUiCanceled();
        verify(mBottomSheetController)
                .hideContent(
                        any(AutofillSaveIbanBottomSheetContent.class),
                        /* animate= */ eq(true),
                        eq(BottomSheetController.StateChangeReason.INTERACTION_COMPLETE));
    }

    @Test
    public void testOpenLegalMessageLink() {
        final String urlString = "https://example.test";

        stubShowContentShown();
        mCoordinator.requestShowContent();
        mCoordinator.openLegalMessageLink(urlString);

        Intent intent = mShadowActivity.getNextStartedActivity();
        assertEquals(Uri.parse(urlString), intent.getData());
        assertEquals(Intent.ACTION_VIEW, intent.getAction());
        assertEquals(
                CustomTabsIntent.SHOW_PAGE_TITLE,
                intent.getExtras().get(CustomTabsIntent.EXTRA_TITLE_VISIBILITY_STATE));
    }
}
