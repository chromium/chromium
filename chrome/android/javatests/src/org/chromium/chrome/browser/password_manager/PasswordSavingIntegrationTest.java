// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.password_manager;

import static org.chromium.base.ThreadUtils.runOnUiThreadBlocking;
import static org.chromium.base.test.util.Matchers.is;
import static org.chromium.content_public.browser.test.util.DOMUtils.enterInputIntoTextField;

import android.widget.TextView;

import androidx.recyclerview.widget.RecyclerView;
import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Matchers;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.util.browser.signin.SigninTestRule;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerProvider;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetTestSupport;
import org.chromium.components.messages.MessagesTestHelper;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.content_public.browser.ImeAdapter;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.util.DOMUtils;
import org.chromium.content_public.browser.test.util.TestInputMethodManagerWrapper;
import org.chromium.content_public.browser.test.util.WebContentsUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.test.util.DeviceRestriction;
import org.chromium.ui.test.util.GmsCoreVersionRestriction;
import org.chromium.ui.widget.ButtonCompat;
import org.chromium.url.GURL;

import java.util.concurrent.TimeoutException;

/** Integration test for the whole saving/updating password workflow. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@CommandLineFlags.Add("show-autofill-signatures")
public class PasswordSavingIntegrationTest {
    @Rule(order = 0)
    public SigninTestRule mSigninTestRule = SigninTestRule.createWithCleanups();

    @Rule(order = 1)
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    @Rule public FakeTimeTestRule mFakeTimeTestRule = new FakeTimeTestRule();

    // Mirrors TouchToFillPasswordManagerMediator.POTENTIALLY_UNINTENDED_INPUT_THRESHOLD_MS, which
    // is not visible from this package.
    private static final long TOUCH_TO_FILL_INPUT_PROTECTION_MS = 500;

    private static final String SIGNIN_FORM_URL = "/chrome/test/data/password/simple_password.html";
    private static final String CHANGE_PASSWORD_FORM_URL =
            "/chrome/test/data/password/simple_change_password_form.html";
    private static final String DONE_URL = "/chrome/test/data/password/done.html";
    private static final String USERNAME_FIELD_ID = "username_field";
    private static final String PASSWORD_NODE_ID = "password_field";
    private static final String OLD_PASSWORD_NODE_ID = "chg_password_field";
    private static final String NEW_PASSWORD_NODE_ID = "chg_new_password_1";
    private static final String NEW_PASSWORD_REPEAT_NODE_ID = "chg_new_password_2";
    private static final String USERNAME_TEXT = "username";
    private static final String PASSWORD_TEXT = "password";
    private static final String NEW_PASSWORD_TEXT = "new password";
    private static final String SUBMIT_BUTTON_ID = "input_submit_button";
    private static final String CHANGE_PASSWORD_BUTTON_ID = "chg_submit_button";
    private static final String PASSWORD_MANAGER_ANNOTATION = "pm_parser_annotation";

    private WebPageStation mStartingPage;
    private PasswordStoreBridge mPasswordStoreBridge;
    private BottomSheetController mBottomSheetController;
    private BottomSheetTestSupport mBottomSheetTestSupport;
    private WebContents mWebContents;
    private TestInputMethodManagerWrapper mInputMethodManagerWrapper;

    @Before
    public void setup() throws Exception {
        mStartingPage = mActivityTestRule.startOnBlankPage();
        PasswordManagerTestHelper.setAccountForPasswordStore(TestAccounts.ACCOUNT1.getEmail());
        PasswordManagerTestUtilsBridge.disableServerPredictions();
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);

        runOnUiThreadBlocking(
                () -> {
                    mBottomSheetController =
                            BottomSheetControllerProvider.from(
                                    mActivityTestRule.getActivity().getWindowAndroid());
                    mBottomSheetTestSupport = new BottomSheetTestSupport(mBottomSheetController);
                    mPasswordStoreBridge =
                            new PasswordStoreBridge(mActivityTestRule.getProfile(false));
                });

        mWebContents = mStartingPage.webContentsElement.value();
        ImeAdapter imeAdapter = WebContentsUtils.getImeAdapter(mWebContents);
        mInputMethodManagerWrapper = TestInputMethodManagerWrapper.create(imeAdapter);
        imeAdapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
    }

    @After
    public void tearDown() {
        runOnUiThreadBlocking(
                () -> {
                    mPasswordStoreBridge.clearAllPasswords();
                });
    }

    @Test
    @MediumTest
    @Restriction({
        DeviceRestriction.RESTRICTION_TYPE_NON_AUTO,
        GmsCoreVersionRestriction.RESTRICTION_TYPE_VERSION_GE_22W30
    })
    @DisabledTest(message = "https://crbug.com/371014579")
    // TODO(crbug.com/40927881): Add integration tests for automotive save password flow.
    public void testSavingNewPassword() throws InterruptedException, TimeoutException {
        WebPageStation formPage =
                mStartingPage.loadWebPageProgrammatically(
                        mActivityTestRule.getTestServer().getURL(SIGNIN_FORM_URL));

        enterInputIntoTextField(mWebContents, USERNAME_FIELD_ID, USERNAME_TEXT);
        enterInputIntoTextField(mWebContents, PASSWORD_NODE_ID, PASSWORD_TEXT);
        waitForPmParserAnnotation(mWebContents, PASSWORD_NODE_ID);

        submitForm(formPage, SUBMIT_BUTTON_ID);
        waitForMessageShown();

        clickSaveUpdateButtonOnMessage();
        CriteriaHelper.pollUiThread(
                () -> {
                    PasswordStoreCredential[] credentials =
                            mPasswordStoreBridge.getAllCredentials();
                    Criteria.checkThat(
                            "Should have added one password.", credentials.length, is(1));
                    Criteria.checkThat(credentials[0].getUsername(), is(USERNAME_TEXT));
                    Criteria.checkThat(credentials[0].getPassword(), is(PASSWORD_TEXT));
                });
    }

    @Test
    @MediumTest
    @Restriction({
        DeviceRestriction.RESTRICTION_TYPE_NON_AUTO,
        GmsCoreVersionRestriction.RESTRICTION_TYPE_VERSION_GE_22W30
    })
    @DisabledTest(message = "https://crbug.com/347739972")
    // TODO(crbug.com/40927881): Add integration tests for automotive update password flow.
    public void testUpdatingPassword() throws InterruptedException, TimeoutException {
        // Store the test credential.
        PasswordStoreCredential testCredential =
                new PasswordStoreCredential(
                        new GURL(
                                mActivityTestRule.getTestServer().getURL(CHANGE_PASSWORD_FORM_URL)),
                        USERNAME_TEXT,
                        PASSWORD_TEXT);
        runOnUiThreadBlocking(
                () -> {
                    mPasswordStoreBridge.insertPasswordCredential(testCredential);
                });

        WebPageStation formPage =
                mStartingPage.loadWebPageProgrammatically(
                        mActivityTestRule.getTestServer().getURL(CHANGE_PASSWORD_FORM_URL));

        // Wait for autofill to parse the form and label the password field.
        waitForPmParserAnnotation(mWebContents, OLD_PASSWORD_NODE_ID);

        // Focus the field to bring up the TouchToFillSuggestions.
        DOMUtils.clickNode(mWebContents, OLD_PASSWORD_NODE_ID);

        // Wait for TTF to show up.
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        // The sheet ignores taps that arrive too soon after it is shown.
        mFakeTimeTestRule.advanceMillis(TOUCH_TO_FILL_INPUT_PROTECTION_MS);

        // Click the TTF button that inserts the credential in the form.
        ButtonCompat continueButton = (ButtonCompat) getCredentials().getChildAt(2);
        runOnUiThreadBlocking(
                () -> {
                    continueButton.performClick();
                });

        // Wait till TTF closes.
        waitForBottomSheetClosed();

        // Enter the new password.
        DOMUtils.clickNode(
                mWebContents,
                NEW_PASSWORD_NODE_ID,
                /* goThroughRootAndroidView= */ true,
                /* shouldScrollIntoView= */ false);
        enterInputIntoTextField(mWebContents, NEW_PASSWORD_NODE_ID, NEW_PASSWORD_TEXT);
        // Repeat the new password.
        DOMUtils.clickNode(
                mWebContents,
                NEW_PASSWORD_REPEAT_NODE_ID,
                /* goThroughRootAndroidView= */ true,
                /* shouldScrollIntoView= */ false);
        enterInputIntoTextField(mWebContents, NEW_PASSWORD_REPEAT_NODE_ID, NEW_PASSWORD_TEXT);

        // Submit the form and wait for the success page to load.
        submitForm(formPage, CHANGE_PASSWORD_BUTTON_ID);

        // Wait for the update message to show and confirm the update.
        waitForMessageShown();
        clickSaveUpdateButtonOnMessage();

        // Check that the credential was updated.
        CriteriaHelper.pollUiThread(
                () -> {
                    PasswordStoreCredential[] credentials =
                            mPasswordStoreBridge.getAllCredentials();
                    Criteria.checkThat(
                            "Should have contained one password.", credentials.length, is(1));
                    Criteria.checkThat(credentials[0].getUsername(), is(USERNAME_TEXT));
                    Criteria.checkThat(credentials[0].getPassword(), is(NEW_PASSWORD_TEXT));
                });
    }

    /** Submits the form on |formPage| by clicking |buttonId| and waits for the done page. */
    private WebPageStation submitForm(WebPageStation formPage, String buttonId) {
        String doneUrl = mActivityTestRule.getTestServer().getURL(DONE_URL);
        return formPage.runTo(() -> DOMUtils.clickNodeWithJavaScript(mWebContents, buttonId))
                .arriveAt(
                        WebPageStation.newBuilder()
                                .initForLoadingUrlOnSameTab(doneUrl, formPage)
                                .build());
    }

    private void clickSaveUpdateButtonOnMessage() {
        runOnUiThreadBlocking(
                () -> {
                    TextView button =
                            mActivityTestRule
                                    .getActivity()
                                    .findViewById(R.id.message_primary_button);
                    button.performClick();
                });
    }

    private void waitForMessageShown() {
        WindowAndroid window = mActivityTestRule.getActivity().getWindowAndroid();
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            "Message is not enqueued.",
                            MessagesTestHelper.getMessageCount(window),
                            Matchers.is(1));
                });
    }

    private void waitForPmParserAnnotation(WebContents webContents, String nodeID) {
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    String attribute =
                            DOMUtils.getNodeAttribute(
                                    PASSWORD_MANAGER_ANNOTATION, webContents, nodeID, String.class);
                    return attribute != null;
                });
    }

    private void waitForBottomSheetClosed() {
        runOnUiThreadBlocking(() -> mBottomSheetTestSupport.endAllAnimations());
        BottomSheetTestSupport.waitForState(mBottomSheetController, SheetState.HIDDEN);
    }

    private RecyclerView getCredentials() {
        return mActivityTestRule.getActivity().findViewById(R.id.sheet_item_list);
    }
}
