// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.save_card;

import static org.chromium.base.ThreadUtils.runOnUiThreadBlocking;

import android.app.Activity;
import android.view.ViewGroup;

import androidx.test.filters.LargeTest;

import org.junit.After;
import org.junit.Before;
import org.junit.BeforeClass;
import org.junit.ClassRule;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseActivityTestRule;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.components.autofill.AutofillFeatures;
import org.chromium.components.autofill.payments.AutofillSaveCardUiInfo;
import org.chromium.components.autofill.payments.CardDetail;
import org.chromium.components.autofill.payments.LegalMessage;
import org.chromium.components.autofill.payments.LegalMessageLine;
import org.chromium.components.autofill.payments.LegalMessageLine.Link;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerFactory;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetTestSupport;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager.ScrimClient;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.base.ImmutableWeakReference;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;
import org.chromium.ui.test.util.BlankUiTestActivity;
import org.chromium.ui.test.util.RenderTestRule;
import org.chromium.ui.test.util.RenderTestRule.Component;

import java.util.Arrays;
import java.util.Collections;

@LargeTest
@Batch(Batch.UNIT_TESTS)
@RunWith(ChromeJUnit4ClassRunner.class)
public class AutofillSaveCardBottomSheetRenderTest {
    @ClassRule
    public static BaseActivityTestRule<BlankUiTestActivity> sActivityTestRule =
            new BaseActivityTestRule<>(BlankUiTestActivity.class);

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public final RenderTestRule mRenderTestRule =
            RenderTestRule.Builder.withPublicCorpus()
                    .setRevision(6)
                    .setDescription("Separate LegalMessageLines with paragraph break")
                    .setBugComponent(Component.UI_BROWSER_AUTOFILL)
                    .build();

    private Activity mActivity;
    private BottomSheetController mBottomSheetController;
    private AutofillSaveCardBottomSheetContent mSaveCardBottomSheetContent;

    @BeforeClass
    public static void setupSuite() {
        sActivityTestRule.launchActivity(/* startIntent= */ null);
    }

    @Before
    public void setUp() {
        runOnUiThreadBlocking(
                () -> {
                    mActivity = sActivityTestRule.getActivity();

                    InsetObserver insetObserver =
                            new InsetObserver(
                                    new ImmutableWeakReference<>(
                                            mActivity.getWindow().getDecorView()),
                                    new ImmutableWeakReference<>(mActivity.getApplicationContext()),
                                    /* enableKeyboardOverlayMode= */ false,
                                    /* enableExtraEdgeToEdgeLogging= */ false);
                    ViewGroup activityContentView = mActivity.findViewById(android.R.id.content);
                    activityContentView.removeAllViews();
                    ScrimManager scrimManager =
                            new ScrimManager(mActivity, activityContentView, ScrimClient.NONE);
                    mBottomSheetController =
                            BottomSheetControllerFactory.createFullWidthBottomSheetController(
                                    () -> scrimManager,
                                    mActivity.getWindow(),
                                    KeyboardVisibilityDelegate.getInstance(),
                                    () -> activityContentView,
                                    insetObserver);
                });
    }

    @After
    public void tearDown() {
        runOnUiThreadBlocking(
                () -> {
                    if (mBottomSheetController.getCurrentSheetContent() != null) {
                        mBottomSheetController.hideContent(
                                mSaveCardBottomSheetContent, /* animate= */ false);
                    }
                });
    }

    @Test
    @Feature({"RenderTest"})
    @EnableFeatures({
        AutofillFeatures.AUTOFILL_ENABLE_GRADIENT_GOOGLE_LOGOS,
        AutofillFeatures.AUTOFILL_ENABLE_WALLET_BRANDING_V2,
    })
    public void testUploadSave() throws Exception {
        setUpSaveCardBottomSheetContent(
                new AutofillSaveCardUiInfo.Builder()
                        .withIsForUpload(true)
                        .withLogoIcon(R.drawable.google_pay)
                        .withLogoIconDescription("Google Pay logo")
                        .withCardDetail(
                                new CardDetail(R.drawable.visa_card, "Card label", "Card sublabel"))
                        .withLegalMessageLines(
                                Arrays.asList(
                                        new LegalMessageLine(
                                                "Legal message line #1",
                                                Arrays.asList(
                                                        new Link(
                                                                /* start= */ 0,
                                                                /* end= */ 5,
                                                                /* url= */ "https://example.com"))),
                                        new LegalMessageLine("Legal message line #2")))
                        .withTitleText("Title text")
                        .withConfirmText("Confirm text")
                        .withCancelText("Cancel text")
                        .withDescriptionText("Description text.")
                        .withIsChromeBrandingEnabled(true)
                        .withCardDescription("")
                        .withLoadingDescription("")
                        .withGooglePayPillLogo(R.drawable.googlepay_pill_with_gradient)
                        .build());
        runOnUiThreadBlocking(
                () -> {
                    mBottomSheetController.requestShowContentWithResult(
                            mSaveCardBottomSheetContent, /* animate= */ false);
                });
        ViewGroup activityContentView =
                sActivityTestRule.getActivity().findViewById(android.R.id.content);
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        // Render the activity to show the content sheet and its contents.
        mRenderTestRule.render(activityContentView, "save_card_bottom_sheet_content_upload");
    }

    @Test
    @Feature({"RenderTest"})
    @EnableFeatures({AutofillFeatures.AUTOFILL_ENABLE_WALLET_BRANDING_V2})
    @DisableFeatures({AutofillFeatures.AUTOFILL_ENABLE_GRADIENT_GOOGLE_LOGOS})
    public void testUploadSave_WithGradientGoogleLogosDisabled() throws Exception {
        setUpSaveCardBottomSheetContent(
                new AutofillSaveCardUiInfo.Builder()
                        .withIsForUpload(true)
                        .withLogoIcon(R.drawable.google_pay)
                        .withLogoIconDescription("Google Pay logo")
                        .withCardDetail(
                                new CardDetail(R.drawable.visa_card, "Card label", "Card sublabel"))
                        .withLegalMessageLines(
                                Arrays.asList(
                                        new LegalMessageLine(
                                                "Legal message line #1",
                                                Arrays.asList(
                                                        new Link(
                                                                /* start= */ 0,
                                                                /* end= */ 5,
                                                                /* url= */ "https://example.com"))),
                                        new LegalMessageLine("Legal message line #2")))
                        .withTitleText("Title text")
                        .withConfirmText("Confirm text")
                        .withCancelText("Cancel text")
                        .withDescriptionText("Description text.")
                        .withIsChromeBrandingEnabled(true)
                        .withCardDescription("")
                        .withLoadingDescription("")
                        .withGooglePayPillLogo(R.drawable.googlepay_pill)
                        .build());
        runOnUiThreadBlocking(
                () -> {
                    mBottomSheetController.requestShowContentWithResult(
                            mSaveCardBottomSheetContent, /* animate= */ false);
                });
        ViewGroup activityContentView =
                sActivityTestRule.getActivity().findViewById(android.R.id.content);
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        // Render the activity to show the content sheet and its contents.
        mRenderTestRule.render(
                activityContentView,
                "save_card_bottom_sheet_content_upload_gradient_logo_disabled");
    }

    @Test
    @Feature({"RenderTest"})
    @DisableFeatures({AutofillFeatures.AUTOFILL_ENABLE_WALLET_BRANDING_V2})
    public void testUploadSave_WithWalletBrandingV2Disabled() throws Exception {
        setUpSaveCardBottomSheetContent(
                new AutofillSaveCardUiInfo.Builder()
                        .withIsForUpload(true)
                        .withLogoIcon(R.drawable.google_pay)
                        .withLogoIconDescription("Google Pay logo")
                        .withCardDetail(
                                new CardDetail(R.drawable.visa_card, "Card label", "Card sublabel"))
                        .withLegalMessageLines(
                                Arrays.asList(
                                        new LegalMessageLine(
                                                "Legal message line #1",
                                                Arrays.asList(
                                                        new Link(
                                                                /* start= */ 0,
                                                                /* end= */ 5,
                                                                /* url= */ "https://example.com"))),
                                        new LegalMessageLine("Legal message line #2")))
                        .withTitleText("Title text")
                        .withConfirmText("Confirm text")
                        .withCancelText("Cancel text")
                        .withDescriptionText("Description text.")
                        .withIsChromeBrandingEnabled(true)
                        .withCardDescription("")
                        .withLoadingDescription("")
                        .withGooglePayPillLogo(R.drawable.googlepay_pill)
                        .build());
        runOnUiThreadBlocking(
                () -> {
                    mBottomSheetController.requestShowContentWithResult(
                            mSaveCardBottomSheetContent, /* animate= */ false);
                });
        ViewGroup activityContentView =
                sActivityTestRule.getActivity().findViewById(android.R.id.content);
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        // Render the activity to show the content sheet and its contents.
        mRenderTestRule.render(
                activityContentView,
                "save_card_bottom_sheet_content_upload_wallet_branding_v2_disabled");
    }

    @Test
    @Feature({"RenderTest"})
    public void testLocalSave() throws Exception {
        setUpSaveCardBottomSheetContent(
                new AutofillSaveCardUiInfo.Builder()
                        .withIsForUpload(false)
                        .withLogoIcon(R.drawable.arrow_up) // The logo should not be shown.
                        .withLogoIconDescription("")
                        .withCardDetail(
                                new CardDetail(R.drawable.visa_card, "Card label", "Card sublabel"))
                        .withLegalMessageLines(Collections.emptyList()) // No legal message
                        // lines on local save.
                        .withTitleText("Title text")
                        .withConfirmText("Confirm text")
                        .withCancelText("Cancel text")
                        .withIsChromeBrandingEnabled(false)
                        .withDescriptionText("") // Description text is empty on local save.
                        .withCardDescription("")
                        .withLoadingDescription("")
                        .build());
        runOnUiThreadBlocking(
                () -> {
                    mBottomSheetController.requestShowContentWithResult(
                            mSaveCardBottomSheetContent, /* animate= */ false);
                });
        ViewGroup activityContentView =
                sActivityTestRule.getActivity().findViewById(android.R.id.content);
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        // Render the activity to show the content sheet and its contents.
        mRenderTestRule.render(activityContentView, "save_card_bottom_sheet_content_local");
    }

    private void setUpSaveCardBottomSheetContent(AutofillSaveCardUiInfo uiInfo) {
        AutofillSaveCardBottomSheetView view = new AutofillSaveCardBottomSheetView(mActivity);
        PropertyModel model =
                new PropertyModel.Builder(AutofillSaveCardBottomSheetProperties.ALL_KEYS)
                        .with(AutofillSaveCardBottomSheetProperties.TITLE, uiInfo.getTitleText())
                        .with(
                                AutofillSaveCardBottomSheetProperties.DESCRIPTION,
                                uiInfo.getDescriptionText())
                        .with(
                                AutofillSaveCardBottomSheetProperties.LOGO_ICON,
                                uiInfo.isForUpload() ? uiInfo.getLogoIcon() : 0)
                        .with(
                                AutofillSaveCardBottomSheetProperties.LOGO_ICON_DESCRIPTION,
                                uiInfo.getLogoIconDescription())
                        .with(
                                AutofillSaveCardBottomSheetProperties.CARD_DESCRIPTION,
                                uiInfo.getCardDescription())
                        .with(
                                AutofillSaveCardBottomSheetProperties.CARD_ICON,
                                uiInfo.getCardDetail().issuerIconDrawableId)
                        .with(
                                AutofillSaveCardBottomSheetProperties.CARD_LABEL,
                                uiInfo.getCardDetail().label)
                        .with(
                                AutofillSaveCardBottomSheetProperties.CARD_SUB_LABEL,
                                uiInfo.getCardDetail().subLabel)
                        .with(
                                AutofillSaveCardBottomSheetProperties.LEGAL_MESSAGE,
                                new LegalMessage(
                                        uiInfo.getLegalMessageLines(), this::openLegalMessageLink))
                        .with(
                                AutofillSaveCardBottomSheetProperties.ACCEPT_BUTTON_LABEL,
                                uiInfo.getConfirmText())
                        .with(
                                AutofillSaveCardBottomSheetProperties.CANCEL_BUTTON_LABEL,
                                uiInfo.getCancelText())
                        .with(
                                AutofillSaveCardBottomSheetProperties.LOADING_DESCRIPTION,
                                uiInfo.getLoadingDescription())
                        .with(AutofillSaveCardBottomSheetProperties.SHOW_LOADING_STATE, false)
                        .with(
                                AutofillSaveCardBottomSheetProperties.GOOGLE_PAY_PILL_LOGO,
                                uiInfo.isForUpload()
                                                && uiInfo.isChromeBrandingEnabled()
                                                && ChromeFeatureList.isEnabled(
                                                        AutofillFeatures
                                                                .AUTOFILL_ENABLE_WALLET_BRANDING_V2)
                                        ? uiInfo.getGooglePayPillLogoId()
                                        : 0)
                        .build();
        PropertyModelChangeProcessor.create(
                model, view, AutofillSaveCardBottomSheetViewBinder::bind);

        mSaveCardBottomSheetContent =
                new AutofillSaveCardBottomSheetContent(view.mContentView, view.mScrollView);
    }

    void openLegalMessageLink(String url) {}
}
