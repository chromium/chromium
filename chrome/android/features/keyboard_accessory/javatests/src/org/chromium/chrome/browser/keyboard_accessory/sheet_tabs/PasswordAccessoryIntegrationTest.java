// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.keyboard_accessory.sheet_tabs;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.ViewMatchers.isAssignableFrom;
import static androidx.test.espresso.matcher.ViewMatchers.isChecked;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.isNotChecked;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.Matchers.containsString;

import static org.chromium.base.test.transit.ViewFinder.waitForView;
import static org.chromium.chrome.browser.keyboard_accessory.ManualFillingTestHelper.isTransformed;
import static org.chromium.chrome.browser.keyboard_accessory.ManualFillingTestHelper.scrollToLastElement;
import static org.chromium.chrome.browser.keyboard_accessory.ManualFillingTestHelper.selectTabWithDescription;

import android.os.Looper;

import androidx.test.filters.MediumTest;
import androidx.test.filters.SmallTest;

import org.junit.After;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.browser.keyboard_accessory.ManualFillingTestHelper;
import org.chromium.chrome.browser.keyboard_accessory.R;
import org.chromium.chrome.browser.keyboard_accessory.button_group_component.KeyboardAccessoryButtonGroupView;
import org.chromium.chrome.browser.password_manager.PasswordManagerTestHelper;
import org.chromium.chrome.browser.password_manager.PasswordStoreBridge;
import org.chromium.chrome.browser.password_manager.PasswordStoreCredential;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.content_public.browser.test.transit.HtmlElement;
import org.chromium.content_public.browser.test.transit.WebPage;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.DeviceRestriction;
import org.chromium.url.GURL;

import java.util.concurrent.TimeoutException;

/** Integration tests for password accessory views. */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add("show-autofill-signatures")
@DisableIf.Device(DeviceFormFactor.TABLET_OR_DESKTOP) // crbug.com/463649037
@Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO) // crbug.com/463649037
@Batch(Batch.PER_CLASS)
public class PasswordAccessoryIntegrationTest {
    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    private EmbeddedTestServer mTestServer;
    private PasswordStoreBridge mPasswordStoreBridge;
    private final ManualFillingTestHelper mHelper = new ManualFillingTestHelper(mActivityTestRule);

    private static class PasswordFormPage extends WebPage {
        public final HtmlElement passwordField = declareHtmlElement("#password_field");
    }

    public PasswordAccessoryIntegrationTest() {
        // This test suite relies on the real password store. However, that can only store
        // passwords if the device it runs on has the required min GMS Core version.
        // To ensure the tests don't depend on the device configuration, set up a fake GMS
        // Core version instead.
        PasswordManagerTestHelper.setUpPwmRequiredMinGmsVersion();
    }

    @After
    public void tearDown() {
        mHelper.clear();
    }

    @Test
    @SmallTest
    public void testPasswordSheetIsAvailable() {
        mHelper.startAtTestPage(/* isRtl= */ false);

        CriteriaHelper.pollUiThread(
                () -> mHelper.getOrCreatePasswordAccessorySheet() != null,
                " Password Sheet should be bound to accessory sheet.");
    }

    @Test
    @MediumTest
    public void testPasswordSheetDisplaysProvidedItems() throws TimeoutException {
        preparePasswordBridge();
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mPasswordStoreBridge.insertPasswordCredential(
                                new PasswordStoreCredential(
                                        new GURL(mTestServer.getURL("/")),
                                        "mayapark@gmail.com",
                                        "SomeHiddenPassword")));
        mActivityTestRule.loadUrl(
                mTestServer.getURL("/chrome/test/data/password/password_form.html"));
        mHelper.focusPasswordField(false);
        mHelper.waitForKeyboardAccessoryToBeShown();
        mHelper.waitForKeyboardToShow();
        waitForView(isAssignableFrom(KeyboardAccessoryButtonGroupView.class))
                .performViewAction(
                        selectTabWithDescription(R.string.password_accessory_sheet_toggle));

        // Check that the provided elements are there.
        waitForView(withText("mayapark@gmail.com"));
        waitForView(withText("SomeHiddenPassword")).check(matches(isTransformed()));
    }

    private WebPageStation preparePasswordBridge() {
        if (Looper.myLooper() == null) {
            Looper.prepare();
        }
        WebPageStation page = mActivityTestRule.startOnBlankPage();
        mTestServer = mActivityTestRule.getTestServer();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mPasswordStoreBridge =
                            new PasswordStoreBridge(mActivityTestRule.getProfile(false));
                });
        return page;
    }

    @Test
    @SmallTest
    public void testPasswordSheetDisplaysOptions() throws TimeoutException {
        mHelper.startAtTestPage(/* isRtl= */ false);
        // Marking the origin as denylisted shows only a very minimal accessory.
        mHelper.cacheCredentials(new String[0], new String[0], true);

        // Focus the field to bring up the accessory.
        mHelper.focusPasswordField();
        mHelper.waitForKeyboardAccessoryToBeShown();
        waitForView(isAssignableFrom(KeyboardAccessoryButtonGroupView.class))
                .performViewAction(
                        selectTabWithDescription(R.string.password_accessory_sheet_toggle));

        mHelper.waitForKeyboardToDisappear();
        waitForView(withId(R.id.passwords_sheet)).performViewAction(scrollToLastElement());
        onView(withText(containsString("Manage password"))).check(matches(isDisplayed()));
    }

    @Test
    @MediumTest
    @DisableIf.Device(DeviceFormFactor.ONLY_TABLET) // https://crbug.com/40142722
    public void testFillsPasswordOnTap() throws TimeoutException {
        WebPageStation page = preparePasswordBridge();
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mPasswordStoreBridge.insertPasswordCredential(
                                new PasswordStoreCredential(
                                        new GURL(mTestServer.getURL("/")),
                                        "mpark@abc.com",
                                        "ShorterPassword")));
        PasswordFormPage formPage = new PasswordFormPage();
        page =
                page.loadPageProgrammatically(
                        mTestServer.getURL("/chrome/test/data/password/password_form.html"),
                        WebPageStation.newBuilder().withState(formPage));
        mHelper.focusPasswordField(false);
        mHelper.waitForKeyboardAccessoryToBeShown();
        mHelper.waitForKeyboardToShow();
        waitForView(isAssignableFrom(KeyboardAccessoryButtonGroupView.class))
                .performViewAction(
                        selectTabWithDescription(R.string.password_accessory_sheet_toggle));

        // Click the suggestion.
        waitForView(withText("ShorterPassword"))
                .clickTo()
                .waitFor(formPage.passwordField.valueIs("ShorterPassword"));
    }

    @Test
    @SmallTest
    public void testDisplaysEmptyStateMessageWithoutSavedPasswords() throws TimeoutException {
        mHelper.startAtTestPage(/* isRtl= */ false);
        // Mark the origin as denylisted to have a reason to show the accessory in the first place.
        mHelper.cacheCredentials(new String[0], new String[0], true);

        // Focus the field to bring up the accessory.
        mHelper.focusPasswordField();
        mHelper.waitForKeyboardAccessoryToBeShown();

        // Click the tab to show the sheet and hide the keyboard.
        waitForView(isAssignableFrom(KeyboardAccessoryButtonGroupView.class))
                .performViewAction(
                        selectTabWithDescription(R.string.password_accessory_sheet_toggle));
        mHelper.waitForKeyboardToDisappear();
        waitForView(withId(R.id.passwords_sheet));
        onView(withText(containsString("No saved passwords"))).check(matches(isDisplayed()));
    }

    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/40943503")
    public void testEnablesUndenylistingToggle() throws TimeoutException, InterruptedException {
        preparePasswordBridge();
        String url = mTestServer.getURL("/chrome/test/data/password/password_form.html");
        ThreadUtils.runOnUiThreadBlocking(() -> mPasswordStoreBridge.blocklistForTesting(url));
        mActivityTestRule.loadUrl(url);
        mHelper.focusPasswordField(false);
        mHelper.waitForKeyboardAccessoryToBeShown();
        mHelper.waitForKeyboardToShow();
        waitForView(isAssignableFrom(KeyboardAccessoryButtonGroupView.class))
                .performViewAction(
                        selectTabWithDescription(R.string.password_accessory_sheet_toggle));

        waitForView(withId(R.id.option_toggle_switch)).check(matches(isNotChecked()));
        onView(withId(R.id.option_toggle_subtitle)).check(matches(withText(R.string.text_off)));

        waitForView(withId(R.id.option_toggle_switch)).click();
        onView(withId(R.id.option_toggle_switch)).check(matches(isChecked()));
        onView(withId(R.id.option_toggle_subtitle)).check(matches(withText(R.string.text_on)));
    }
}
