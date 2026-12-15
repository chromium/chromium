// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download.dialogs;

import static org.mockito.Mockito.verify;

import android.content.Context;

import androidx.test.filters.LargeTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.Callback;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.download.DuplicateDownloadDialog;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.ui.ModalDialogFacility;
import org.chromium.components.browser_ui.modaldialog.AppModalPresenter;
import org.chromium.components.browser_ui.modaldialog.ModalDialogView;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.test.util.MockitoHelper;

/** Test to verify download dialog scenarios. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class DownloadDialogIncognitoTest {
    private static final long TOTAL_BYTES = 1024L;
    private static final String DOWNLOAD_PATH = "/android/Download";
    private static final String PAGE_URL = "www.pageurl.com/download";
    private static final String FILE_NAME = "download.pdf";
    private static final String DOWNLOAD_DOMAIN = "pageurl.com";
    public static final int ICON_ID = R.drawable.btn_close;

    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    private WebPageStation mPage;
    private ModalDialogManager mModalDialogManager;

    private final Callback<Boolean> mResultCallback = MockitoHelper.mockCallback();

    @Before
    public void setUpTest() throws Exception {
        mPage = mActivityTestRule.startOnBlankPage();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AppModalPresenter appModalPresenter =
                            new AppModalPresenter(mPage.getActivity());
                    mModalDialogManager =
                            new ModalDialogManager(
                                    appModalPresenter, ModalDialogManager.ModalDialogType.APP);
                });
        ModalDialogView.disableButtonTapProtectionForTesting();
    }

    @After
    public void tearDownTest() {
        if (mModalDialogManager != null) {
            ThreadUtils.runOnUiThreadBlocking(() -> mModalDialogManager.destroy());
        }
    }

    @Test
    @LargeTest
    public void testDuplicateDownloadForIncognitoMode() throws Exception {
        // Showing a duplicate download dialog with an Incognito profile.
        // Verify the Incognito warning message is shown (2 paragraphs).
        OtrProfileId primaryProfileId = OtrProfileId.getPrimaryOtrProfileId();
        ModalDialogFacility dialog =
                showDuplicateDialog(primaryProfileId, /* expectedParagraphCount= */ 2);

        // Dismiss the dialog and verify the callback is called with false.
        dialog.clickCancel();
        verify(mResultCallback).onResult(false);
    }

    @Test
    @LargeTest
    public void testDuplicateDownloadForRegularProfile() throws Exception {
        // Showing a duplicate download dialog with a regular profile.
        // Verify the Incognito warning message is NOT shown (1 paragraph).
        OtrProfileId regularProfileId = null;
        ModalDialogFacility dialog =
                showDuplicateDialog(regularProfileId, /* expectedParagraphCount= */ 1);
        dialog.clickCancel();
    }

    @Test
    @LargeTest
    public void testDuplicateDownloadForIncognitoCct() throws Exception {
        // Showing a duplicate download dialog with a non-primary off-the-record profile.
        // Verify the Incognito warning message is shown (2 paragraphs).
        OtrProfileId nonPrimaryOtrId = OtrProfileId.createUniqueIncognitoCctId();
        ModalDialogFacility dialog =
                showDuplicateDialog(nonPrimaryOtrId, /* expectedParagraphCount= */ 2);

        // Accept the dialog and verify the callback is called with true.
        dialog.positiveButtonElement.clickTo().exitFacility();
        verify(mResultCallback).onResult(true);
    }

    @Test
    @LargeTest
    public void testInsecureDownloadDownloadDoNotShowIncognitoWarning() throws Exception {
        // Showing an insecure download dialog with a regular profile.
        // Verify the Incognito warning message is NOT shown (1 paragraph).
        ModalDialogFacility dialog = showInsecureDownloadDialog(/* expectedParagraphCount= */ 1);

        // Dismiss the dialog and verify the callback is called with false.
        dialog.clickCancel();
        verify(mResultCallback).onResult(false);
    }

    @Test
    @LargeTest
    public void testDangerousContentDownloadDoNotShowIncognitoWarning() throws Exception {
        // Showing a dangerous content download dialog with a regular profile.
        // Verify the Incognito warning message is NOT shown (1 paragraph).
        ModalDialogFacility dialog = showDangerousContentDialog(/* expectedParagraphCount= */ 1);

        // Dismiss the dialog and verify the callback is called with false.
        dialog.clickCancel();
        verify(mResultCallback).onResult(false);
    }

    private ModalDialogFacility showDuplicateDialog(
            OtrProfileId otrProfileId, int expectedParagraphCount) {
        Context context = mPage.getActivity().getApplicationContext();
        return showDialog(
                expectedParagraphCount,
                () ->
                        new DuplicateDownloadDialog()
                                .show(
                                        context,
                                        mModalDialogManager,
                                        /* windowAndroid= */ null,
                                        DOWNLOAD_PATH,
                                        PAGE_URL,
                                        TOTAL_BYTES,
                                        true,
                                        otrProfileId,
                                        mResultCallback));
    }

    private ModalDialogFacility showInsecureDownloadDialog(int expectedParagraphCount) {
        Context context = mPage.getActivity().getApplicationContext();
        return showDialog(
                expectedParagraphCount,
                () ->
                        new InsecureDownloadDialog()
                                .show(
                                        context,
                                        mModalDialogManager,
                                        FILE_NAME,
                                        TOTAL_BYTES,
                                        mResultCallback));
    }

    private ModalDialogFacility showDangerousContentDialog(int expectedParagraphCount) {
        Context context = mPage.getActivity().getApplicationContext();
        return showDialog(
                expectedParagraphCount,
                () ->
                        new DangerousDownloadDialog()
                                .show(
                                        context,
                                        mModalDialogManager,
                                        FILE_NAME,
                                        TOTAL_BYTES,
                                        DOWNLOAD_DOMAIN,
                                        ICON_ID,
                                        (result) ->
                                                mResultCallback.onResult(
                                                        result
                                                                == DangerousDownloadDialog
                                                                        .DangerousDownloadDialogEvent
                                                                        .DANGEROUS_DOWNLOAD_DIALOG_CONFIRM),
                                        true));
    }

    private ModalDialogFacility showDialog(int expectedParagraphCount, Runnable showAction) {
        ModalDialogFacility dialog = new ModalDialogFacility();
        dialog.declareMessageParagraphCount(expectedParagraphCount);
        dialog.declarePositiveButton();
        dialog.declareNegativeButton();
        return mPage.runOnUiThreadTo(showAction).enterFacility(dialog);
    }
}
