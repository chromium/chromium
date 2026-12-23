// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.findinpage;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.matcher.ViewMatchers.withId;

import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.text.Spannable;
import android.text.style.StyleSpan;
import android.view.InputDevice;
import android.view.KeyCharacterMap;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.widget.EditText;
import android.widget.TextView;

import androidx.test.espresso.Espresso;
import androidx.test.filters.MediumTest;
import androidx.test.filters.SmallTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CloseableOnMainThread;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.KeyUtils;
import org.chromium.base.test.util.RequiresRestart;
import org.chromium.base.test.util.UrlUtils;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.ChromeTriggers;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.page.FindToolbarFacility;
import org.chromium.chrome.test.util.FullscreenTestUtils;
import org.chromium.content_public.browser.test.util.TouchCommon;
import org.chromium.ui.base.DeviceFormFactor;

/** Find in page tests. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class FindTest {
    private static final String FILEPATH = "/chrome/test/data/android/find/test.html";

    @Rule
    public final AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    private CtaPageStation mPage;
    private FindToolbarFacility mFindToolbar;

    @Before
    public void setUp() throws Exception {
        mActivityTestRule.waitForActivityNativeInitializationComplete();
        mPage = mActivityTestRule.startOnBlankPage();

        waitForFindInPageVisibility(false);
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivityTestRule
                            .getActivity()
                            .getTabModelSelector()
                            .getModel(true)
                            .getTabRemover()
                            .closeTabs(
                                    TabClosureParams.closeAllTabs().build(),
                                    /* allowDialog= */ false);
                });
    }

    /** Returns the FindResults text. */
    private String waitForFindResults(String expectedResult) {
        final FindToolbar findToolbar = getFindToolbar();
        final TextView findResults =
                (TextView) mActivityTestRule.getActivity().findViewById(R.id.find_status);
        Assert.assertNotNull(expectedResult);
        Assert.assertNotNull(findResults);
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(findResults.getText(), Matchers.is(expectedResult));
                    Criteria.checkThat(findToolbar.isAnimating(), Matchers.is(false));
                });
        return findResults.getText().toString();
    }

    /** Find in page by invoking the 'find in page' menu action. */
    private void findInPageFromMenu() {
        mFindToolbar =
                ChromeTriggers.invokeCustomMenuActionTo(R.id.find_in_page_id, mPage)
                        .enterFacility(new FindToolbarFacility());
    }

    private void waitForFindInPageVisibility(final boolean visible) {
        CriteriaHelper.pollUiThread(
                () -> {
                    FindToolbar findToolbar =
                            (FindToolbar)
                                    mActivityTestRule.getActivity().findViewById(R.id.find_toolbar);
                    if (visible) {
                        Criteria.checkThat(findToolbar, Matchers.notNullValue());
                        Criteria.checkThat(findToolbar.isShown(), Matchers.is(true));
                        Criteria.checkThat(findToolbar.isLaidOut(), Matchers.is(true));
                    } else {
                        if (findToolbar == null) return;
                        Criteria.checkThat(findToolbar.isShown(), Matchers.is(false));
                    }
                    Criteria.checkThat(findToolbar.isAnimating(), Matchers.is(false));
                });
    }

    private String findStringInPage(final String query, String expectedResult) {
        findInPageFromMenu();
        // FindToolbar should automatically get focus.
        final TextView findQueryText = getFindQueryText();
        Assert.assertTrue("FindToolbar should have focus", findQueryText.hasFocus());

        // We have to send each key 1-by-1 to trigger the right listeners in the toolbar.
        KeyCharacterMap keyCharacterMap = KeyCharacterMap.load(KeyCharacterMap.VIRTUAL_KEYBOARD);
        final KeyEvent[] events = keyCharacterMap.getEvents(query.toCharArray());
        Assert.assertNotNull(events);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    for (int i = 0; i < events.length; i++) {
                        if (!findQueryText.dispatchKeyEventPreIme(events[i])) {
                            findQueryText.dispatchKeyEvent(events[i]);
                        }
                    }
                });
        return waitForFindResults(expectedResult);
    }

    private void loadTestPage() {
        mPage =
                mPage.loadWebPageProgrammatically(
                        mActivityTestRule.getTestServer().getURL(FILEPATH));
    }

    private void triggerFindShortcut() {
        KeyUtils.singleKeyEventView(
                InstrumentationRegistry.getInstrumentation(),
                mActivityTestRule.getActivity().getWindow().getDecorView(),
                KeyEvent.KEYCODE_F,
                KeyEvent.META_CTRL_ON);
        waitForFindInPageVisibility(true);
    }

    private void loadTestAndVerifyFindInPage(String query, String expectedResult) {
        loadTestPage();
        String findResults = findStringInPage(query, expectedResult);
        Assert.assertTrue(
                "Expected: "
                        + expectedResult
                        + " Got: "
                        + findResults
                        + " for: "
                        + mActivityTestRule.getTestServer().getURL(FILEPATH),
                findResults.contains(expectedResult));
    }

    private FindToolbar getFindToolbar() {
        final FindToolbar findToolbar =
                (FindToolbar) mActivityTestRule.getActivity().findViewById(R.id.find_toolbar);
        Assert.assertNotNull("FindToolbar not found", findToolbar);
        return findToolbar;
    }

    private EditText getFindQueryText() {
        final EditText findQueryText =
                (EditText) mActivityTestRule.getActivity().findViewById(R.id.find_query);
        Assert.assertNotNull("FindQueryText not found", findQueryText);
        return findQueryText;
    }

    /** Verify Find In Page is not case sensitive. */
    @Test
    @MediumTest
    @Feature({"FindInPage", "Main"})
    public void testFind() {
        loadTestAndVerifyFindInPage("pitts", "1/7");
    }

    /** Verify Find In Page with just one result. */
    @Test
    @MediumTest
    @Feature({"FindInPage"})
    public void testFind101() {
        loadTestAndVerifyFindInPage("it", "1/101");
    }

    /** Verify Find In Page with a multi-line string. */
    @Test
    @MediumTest
    @Feature({"FindInPage"})
    public void testFindMultiLine() {
        String multiLineSearchTerm =
                "This is the text of this document.\n"
                        + " I am going to write the word \'Pitts\' 7 times. (That was one.)";
        loadTestAndVerifyFindInPage(multiLineSearchTerm, "1/1");
    }

    /**
     * Test for Find In Page with a multi-line string. Search string has an extra character added to
     * the end so it should not be found.
     */
    @Test
    @MediumTest
    @Feature({"FindInPage"})
    public void testFindMultiLineFalse() {
        String multiLineSearchTerm =
                "aThis is the text of this document.\n"
                        + " I am going to write the word \'Pitts\' 7 times. (That was one.)";
        loadTestAndVerifyFindInPage(multiLineSearchTerm, "0/0");
    }

    /** Verify Find In Page Next button. */
    @Test
    @MediumTest
    @Feature({"FindInPage"})
    public void testFindNext() {
        String query = "pitts";
        loadTestAndVerifyFindInPage(query, "1/7");
        onView(withId(R.id.find_next_button)).perform(click());
        waitForFindResults("2/7");
        for (int i = 2; i <= 7; i++) {
            onView(withId(R.id.find_next_button)).perform(click());
            waitForFindResults(i < 7 ? (i + 1) + "/7" : "1/7");
        }
    }

    /** Verify Find In Page Next/Previous button. */
    @Test
    @MediumTest
    @Feature({"FindInPage"})
    public void testFindNextPrevious() {
        String query = "pitts";
        loadTestAndVerifyFindInPage(query, "1/7");
        onView(withId(R.id.find_next_button)).perform(click());
        waitForFindResults("2/7");
        onView(withId(R.id.find_prev_button)).perform(click());
        waitForFindResults("1/7");
    }

    /** Verify that Find in page toolbar is dismissed on entering fullscreen. */
    @Test
    @MediumTest
    @Feature({"FindInPage"})
    public void testFullscreen() {
        loadTestAndVerifyFindInPage("pitts", "1/7");

        Tab tab = mActivityTestRule.getActivityTab();
        FullscreenTestUtils.togglePersistentFullscreenAndAssert(
                tab, true, mActivityTestRule.getActivity());
        waitForFindInPageVisibility(false);

        FullscreenTestUtils.togglePersistentFullscreenAndAssert(
                tab, false, mActivityTestRule.getActivity());
        waitForFindInPageVisibility(false);
    }

    @Test
    @MediumTest
    @Feature({"FindInPage"})
    public void testResultsBarInitiallyVisible() {
        loadTestPage();
        findInPageFromMenu();
        final FindToolbar findToolbar = getFindToolbar();
        final View resultBar = findToolbar.getFindResultBar();
        Assert.assertNotNull(resultBar);
        Assert.assertEquals(View.VISIBLE, resultBar.getVisibility());
    }

    @Test
    @MediumTest
    @Feature({"FindInPage"})
    @RequiresRestart("crbug.com/539532908")
    public void testResultsBarVisibleAfterTypingText() {
        loadTestPage();
        findInPageFromMenu();
        final FindToolbar findToolbar = getFindToolbar();
        final View resultBar = findToolbar.getFindResultBar();
        Assert.assertNotNull(resultBar);
        final TextView findQueryText = getFindQueryText();

        KeyUtils.singleKeyEventView(
                InstrumentationRegistry.getInstrumentation(), findQueryText, KeyEvent.KEYCODE_T);
        Assert.assertEquals(View.VISIBLE, resultBar.getVisibility());
        KeyUtils.singleKeyEventView(
                InstrumentationRegistry.getInstrumentation(), findQueryText, KeyEvent.KEYCODE_DEL);
        Assert.assertEquals(View.VISIBLE, resultBar.getVisibility());
    }

    @Test
    @MediumTest
    @Feature({"FindInPage"})
    @EnableFeatures({"BlockMouseEventsOnView"})
    public void testResultsBarGenericMotionEventConsumed() {
        loadTestPage();
        findInPageFromMenu();
        final FindToolbar findToolbar = getFindToolbar();
        final View resultBar = findToolbar.getFindResultBar();
        Assert.assertNotNull(resultBar);

        MotionEvent.PointerProperties pp = new MotionEvent.PointerProperties();
        pp.id = 0;
        pp.toolType = MotionEvent.TOOL_TYPE_MOUSE;

        MotionEvent.PointerCoords pc = new MotionEvent.PointerCoords();
        pc.x = 0f;
        pc.y = 0f;

        MotionEvent mouseEvent =
                MotionEvent.obtain(
                        0,
                        0,
                        MotionEvent.ACTION_BUTTON_PRESS,
                        1,
                        new MotionEvent.PointerProperties[] {pp},
                        new MotionEvent.PointerCoords[] {pc},
                        0,
                        MotionEvent.BUTTON_PRIMARY,
                        1.0f,
                        1.0f,
                        0,
                        0,
                        InputDevice.SOURCE_MOUSE,
                        0);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertTrue(
                            "FindResultBar should consume generic motion events for pointers",
                            resultBar.dispatchGenericMotionEvent(mouseEvent));
                });
    }

    @Test
    @MediumTest
    @Feature({"FindInPage"})
    @EnableFeatures({"BlockMouseEventsOnView"})
    public void testFindToolbarGenericMotionEventConsumed() {
        loadTestPage();
        findInPageFromMenu();
        final FindToolbar findToolbar = getFindToolbar();
        Assert.assertNotNull(findToolbar);

        MotionEvent.PointerProperties pp = new MotionEvent.PointerProperties();
        pp.id = 0;
        pp.toolType = MotionEvent.TOOL_TYPE_MOUSE;

        MotionEvent.PointerCoords pc = new MotionEvent.PointerCoords();
        pc.x = 0f;
        pc.y = 0f;

        MotionEvent mouseEvent =
                MotionEvent.obtain(
                        0,
                        0,
                        MotionEvent.ACTION_BUTTON_PRESS,
                        1,
                        new MotionEvent.PointerProperties[] {pp},
                        new MotionEvent.PointerCoords[] {pc},
                        0,
                        MotionEvent.BUTTON_PRIMARY,
                        1.0f,
                        1.0f,
                        0,
                        0,
                        InputDevice.SOURCE_MOUSE,
                        0);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertTrue(
                            "FindToolbar should consume generic motion events for pointers",
                            findToolbar.dispatchGenericMotionEvent(mouseEvent));
                });
    }

    /**
     * Verify Find In Page isn't dismissed and matches no results if invoked with an empty string.
     */
    @Test
    @MediumTest
    @Feature({"FindInPage"})
    public void testFindDismissOnEmptyString() {
        loadTestPage();
        findInPageFromMenu();

        final FindToolbar findToolbar = getFindToolbar();
        Assert.assertEquals(View.VISIBLE, findToolbar.getVisibility());
        final TextView findQueryText = getFindQueryText();
        KeyUtils.singleKeyEventView(
                InstrumentationRegistry.getInstrumentation(), findQueryText, KeyEvent.KEYCODE_T);
        KeyUtils.singleKeyEventView(
                InstrumentationRegistry.getInstrumentation(), findQueryText, KeyEvent.KEYCODE_DEL);
        KeyUtils.singleKeyEventView(
                InstrumentationRegistry.getInstrumentation(),
                findQueryText,
                KeyEvent.KEYCODE_ENTER);

        Assert.assertEquals(View.VISIBLE, findToolbar.getVisibility());

        String findResults = waitForFindResults("");
        Assert.assertEquals(0, findResults.length());
    }

    /** Verify "Find in page" is dismissed when ESCAPE is pressed w/o modifiers. */
    @Test
    @SmallTest
    @Feature({"FindInPage"})
    public void testFindDismissOnEscape() {
        loadTestPage();
        findInPageFromMenu();

        final FindToolbar findToolbar = getFindToolbar();
        Assert.assertEquals(View.VISIBLE, findToolbar.getVisibility());
        final TextView findQueryText = getFindQueryText();
        Assert.assertTrue(findQueryText.hasFocus());

        KeyUtils.singleKeyEventView(
                InstrumentationRegistry.getInstrumentation(),
                findQueryText,
                KeyEvent.KEYCODE_ESCAPE);

        Assert.assertEquals(View.GONE, findToolbar.getVisibility());
        Assert.assertFalse(findQueryText.hasFocus());
    }

    @Test
    @MediumTest
    @Feature({"FindInPage"})
    public void testFindQueryRetainsFocusOnEnter() {
        loadTestPage();
        findInPageFromMenu();

        final EditText findQueryText = getFindQueryText();
        Assert.assertTrue("FindQuery should have focus initially", findQueryText.hasFocus());

        KeyUtils.singleKeyEventView(
                InstrumentationRegistry.getInstrumentation(), findQueryText, KeyEvent.KEYCODE_T);

        KeyUtils.singleKeyEventView(
                InstrumentationRegistry.getInstrumentation(),
                findQueryText,
                KeyEvent.KEYCODE_ENTER);

        Assert.assertTrue("FindQuery should retain focus after Enter", findQueryText.hasFocus());
    }

    /** Verify "Find in page" isn't dismissed when ESCAPE is pressed w/ modifiers. */
    @Test
    @SmallTest
    @Feature({"FindInPage"})
    public void testFindDismissOnEscapeWithModifiers() {
        loadTestPage();
        findInPageFromMenu();

        final FindToolbar findToolbar = getFindToolbar();
        Assert.assertEquals(View.VISIBLE, findToolbar.getVisibility());
        final TextView findQueryText = getFindQueryText();
        Assert.assertTrue(findQueryText.hasFocus());

        KeyUtils.singleKeyEventView(
                InstrumentationRegistry.getInstrumentation(),
                findQueryText,
                KeyEvent.KEYCODE_ESCAPE,
                KeyEvent.META_CTRL_ON);

        Assert.assertEquals(View.VISIBLE, findToolbar.getVisibility());
        Assert.assertTrue(findQueryText.hasFocus());
    }

    /** Verify Ctrl+Enter dismisses Find in page and activates a highlighted link. */
    @Test
    @MediumTest
    @Feature({"FindInPage"})
    public void testFindCtrlEnterActivatesLink() {
        String targetUrl = mActivityTestRule.getTestServer().getURL(FILEPATH);
        mPage =
                mPage.loadWebPageProgrammatically(
                        UrlUtils.encodeHtmlDataUri(
                                "<html><body>Some text with a <a href=\""
                                        + targetUrl
                                        + "\">link</a>.</body></html>"));
        findStringInPage("link", "1/1");

        KeyUtils.singleKeyEventView(
                InstrumentationRegistry.getInstrumentation(),
                mActivityTestRule.getActivity().getWindow().getDecorView(),
                KeyEvent.KEYCODE_ENTER,
                KeyEvent.META_CTRL_ON);

        waitForFindInPageVisibility(false);
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            mActivityTestRule.getActivityTab().getUrl().getSpec(),
                            Matchers.is(targetUrl));
                });
    }

    /** Verify FIP in IncognitoTabs. */
    @Test
    @MediumTest
    @Feature({"FindInPage"})
    public void testFindNextPreviousIncognitoTab() {
        String query = "pitts";
        mPage = mPage.openNewIncognitoTabOrWindowFast();
        var incognitoActivity = mPage.getActivity();
        var prevActivity = mActivityTestRule.getActivity();
        // TODO(crbug.com/439491767): Remove this workaround in favor of accessing the activity
        // through the page.
        mActivityTestRule.getActivityTestRule().setActivity(incognitoActivity);
        try {
            loadTestAndVerifyFindInPage(query, "1/7");
            // TODO(jaydeepmehta): Verify number of results and match against boxes drawn.
            onView(withId(R.id.find_next_button)).perform(click());
            waitForFindResults("2/7");
            onView(withId(R.id.find_prev_button)).perform(click());
            waitForFindResults("1/7");
        } finally {
            if (incognitoActivity != prevActivity) {
                ApplicationTestUtils.finishActivity(incognitoActivity);
                mActivityTestRule.getActivityTestRule().setActivity(prevActivity);
            }
        }
    }

    /** Verify Find in Page text isnt restored on Incognito Tabs. */
    @Test
    @MediumTest
    @Feature({"FindInPage"})
    public void testFipTextNotRestoredIncognitoTab() {
        mPage = mPage.openNewIncognitoTabOrWindowFast();
        var incognitoActivity = mPage.getActivity();
        var prevActivity = mActivityTestRule.getActivity();
        // TODO(crbug.com/439491767): Remove this workaround in favor of accessing the activity
        // through the page.
        mActivityTestRule.getActivityTestRule().setActivity(incognitoActivity);
        try {
            loadTestAndVerifyFindInPage("pitts", "1/7");
            mFindToolbar.close();

            // Reopen and check the text.
            findInPageFromMenu();
            // Verify the text content.
            String myText =
                    ThreadUtils.runOnUiThreadBlocking(
                            () -> getFindQueryText().getText().toString());
            Assert.assertTrue("expected empty string : " + myText, myText.isEmpty());
        } finally {
            if (incognitoActivity != prevActivity) {
                ApplicationTestUtils.finishActivity(incognitoActivity);
                mActivityTestRule.getActivityTestRule().setActivity(prevActivity);
            }
        }
    }

    /** Verify pasted text in the FindQuery text box doesn't retain formatting */
    @Test
    @SmallTest
    @Feature({"FindInPage"})
    public void testPastedTextStylingRemoved() throws Throwable {
        loadTestPage();
        findInPageFromMenu();

        final FindToolbar findToolbar = getFindToolbar();
        Assert.assertEquals(View.VISIBLE, findToolbar.getVisibility());
        final EditText findQueryText = getFindQueryText();

        // Allow all thread policies temporarily in main thread to avoid
        // DiskWrite and UnBufferedIo violations during copying under
        // emulator environment.
        try (CloseableOnMainThread ignored =
                CloseableOnMainThread.StrictMode.allowAllThreadPolicies()) {
            // Emulate pasting the text into the find query text box
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        // Setup the clipboard with a selection of stylized text
                        ClipboardManager clipboard =
                                (ClipboardManager)
                                        InstrumentationRegistry.getInstrumentation()
                                                .getTargetContext()
                                                .getSystemService(Context.CLIPBOARD_SERVICE);
                        clipboard.setPrimaryClip(
                                ClipData.newHtmlText("label", "text", "<b>text</b>"));

                        findQueryText.onTextContextMenuItem(android.R.id.paste);
                    });
        }

        // Resulting text in the find query box should be unstyled
        final Spannable text = findQueryText.getText();
        final StyleSpan[] spans = text.getSpans(0, text.length(), StyleSpan.class);
        Assert.assertEquals(0, spans.length);
    }

    /**
     * Verify Find in page toolbar is dismissed when device back key is pressed when IME is not
     * present. First back key press itself will dismiss Find in page toolbar.
     */
    @Test
    @MediumTest
    @DisableIf.Device(DeviceFormFactor.DESKTOP)
    @Feature({"FindInPage"})
    public void testBackKeyDoesNotDismissFindWhenImeIsPresent() {
        loadTestPage();
        findInPageFromMenu();
        final TextView findQueryText = getFindQueryText();
        KeyUtils.singleKeyEventView(
                InstrumentationRegistry.getInstrumentation(), findQueryText, KeyEvent.KEYCODE_A);
        waitForIME(true);
        // IME is present at this moment, so IME will consume BACK key.
        Espresso.pressBack();
        waitForIME(false);
        waitForFindInPageVisibility(true);
        Espresso.pressBack();
        waitForFindInPageVisibility(false);
    }

    /**
     * Verify Find in page toolbar is dismissed when device back key is pressed when IME is not
     * present. First back key press itself will dismiss Find in page toolbar.
     */
    @Test
    @MediumTest
    @Feature({"FindInPage"})
    @DisabledTest(message = "https://crbug.com/40918821")
    public void testBackKeyDismissesFind() {
        loadTestAndVerifyFindInPage("pitts", "1/7");
        waitForIME(true);
        // Hide IME by clicking next button from find tool bar.
        TouchCommon.singleClickView(
                mActivityTestRule.getActivity().findViewById(R.id.find_next_button));
        waitForIME(false);
        Espresso.pressBack();
        waitForFindInPageVisibility(false);
    }

    /**
     * Verifies that triggering the Find in Page shortcut when the toolbar is already shown selects
     * the existing query text so typing overwrites it.
     */
    @Test
    @MediumTest
    @Feature({"FindInPage"})
    public void testFindRepeatedShortcutOverwritesQuery() {
        loadTestAndVerifyFindInPage("pitts", "1/7");
        EditText findQueryText = getFindQueryText();

        triggerFindShortcut();
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(findQueryText.hasFocus(), Matchers.is(true));
                    Criteria.checkThat(findQueryText.getSelectionStart(), Matchers.is(0));
                    Criteria.checkThat(findQueryText.getSelectionEnd(), Matchers.is(5));
                });

        KeyUtils.typeTextIntoView(
                InstrumentationRegistry.getInstrumentation(), findQueryText, "it");
        // Blink starts the replacement find from the active selection ("Pitts"), whose "it" is the
        // 2nd of 101 matches in test.html.
        waitForFindResults("2/101");
        ThreadUtils.runOnUiThreadBlocking(
                () -> Assert.assertEquals("it", findQueryText.getText().toString()));
    }

    private void waitForIME(final boolean imePresent) {
        // Wait for IME to appear.
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            mActivityTestRule
                                    .getKeyboardDelegate()
                                    .isKeyboardObscuring(getFindQueryText()),
                            Matchers.is(imePresent));
                });
    }
}
