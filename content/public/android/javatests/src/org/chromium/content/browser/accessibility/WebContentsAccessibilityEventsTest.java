// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content.browser.accessibility;

import static org.chromium.content.browser.accessibility.AccessibilityContentShellActivityTestRule.EVENTS_ERROR;
import static org.chromium.content.browser.accessibility.AccessibilityContentShellActivityTestRule.RESULTS_NULL;

import android.annotation.SuppressLint;
import android.os.Build;
import android.os.Build.VERSION_CODES_FULL;

import androidx.test.filters.SmallTest;

import org.junit.Assert;
import org.junit.Assume;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.base.test.util.TestAnimations;
import org.chromium.content.common.ContentInternalFeatures;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.content_public.browser.test.ContentJUnit4ClassRunner;
import org.chromium.content_public.common.ContentFeatures;
import org.chromium.ui.accessibility.AccessibilityFeatures;
import org.chromium.ui.test.util.DeviceRestriction;

import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;

/** Tests for WebContentsAccessibilityImpl integration with accessibility services. */
@RunWith(ContentJUnit4ClassRunner.class)
@SuppressLint("VisibleForTests")
@Batch(Batch.PER_CLASS)
@MinAndroidSdkLevel(Build.VERSION_CODES.TIRAMISU)
@Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
@DisableFeatures(ContentFeatures.ACCESSIBILITY_REQUEST_SCOPED_CONTENT_CHANGED_EVENTS)
@TestAnimations.EnableAnimations
public class WebContentsAccessibilityEventsTest {
    private WebContentsObserver mWebContentsObserver;

    // File path that holds all the relevant tests.
    private static final String BASE_FILE_PATH = "content/test/data/accessibility/event/";
    private static final String EMPTY_EXPECTATIONS_FILE = "EmptyExpectationsFile";

    @Rule
    public AccessibilityContentShellActivityTestRule mActivityTestRule =
            new AccessibilityContentShellActivityTestRule();

    /**
     *
     * <p>Equivalent to calling {@link #performTest(String, String, boolean)} with true
     *
     */
    private void performTest(String inputFile, String expectationFile) {
        performTest(
                inputFile,
                expectationFile,
                /* shouldFilterTrivialEvents= */ true);
    }

    /**
     * Perform a single test which will:
     *      1. Open the given HTML file
     *      2. Execute the javascript method "go()"
     *      3. Read expectations file and compare with results
     *
     * @param inputFile                     HTML test input file
     * @param expectationFile               TXT expectations file
     * @param shouldFilterTrivialEvents     Flag to filter out TYPE_WINDOW_CONTENT_CHANGED event
     */
    private void performTest(
            String inputFile, String expectationFile, boolean shouldFilterTrivialEvents) {
        performTestWithJavascriptMethod(
                inputFile,
                expectationFile,
                "go()",
                shouldFilterTrivialEvents,
                /* testServer= */ false);
    }

    private void performTestWithServer(
            String inputFile, String expectationFile, boolean shouldFilterTrivialEvents) {
        performTestWithJavascriptMethod(
                inputFile,
                expectationFile,
                "go()",
                shouldFilterTrivialEvents,
                /* testServer= */ true);
    }

    /**
     * Perform a single test which will:
     *
     * <ol>
     *   <li>Open the given HTML file
     *   <li>Execute the given javascript method until the javascript method returns false
     *   <li>Read expectations file and compare with results
     * </ol>
     *
     * @param inputFile HTML test input file
     * @param expectationFile TXT expectations file
     * @param javascriptMethod javascript method (e.g. "expand()" or "go()")
     * @param shouldFilterTrivialEvents Flag to filter out TYPE_WINDOW_CONTENT_CHANGED event
     * @param testServer Flag to indicate that the test server should be used
     */
    private void performTestWithJavascriptMethod(
            String inputFile,
            String expectationFile,
            String javascriptMethod,
            boolean shouldFilterTrivialEvents,
            boolean testServer) {
        performTestWithJavascriptMethod(
                inputFile,
                expectationFile,
                javascriptMethod,
                shouldFilterTrivialEvents,
                testServer,
                /* shouldFocusOnPageLoad= */ false);
    }

    private void performTestWithJavascriptMethod(
            String inputFile,
            String expectationFile,
            String javascriptMethod,
            boolean shouldFilterTrivialEvents,
            boolean testServer,
            boolean shouldFocusOnPageLoad) {
        // Build page from given file and enable testing framework, set a tracker.
        mActivityTestRule.setupTestFromFile(
                BASE_FILE_PATH + inputFile,
                shouldFilterTrivialEvents,
                testServer,
                /* sendReadyForTestSignal= */ true);

        if (shouldFocusOnPageLoad) {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> mActivityTestRule.mWcax.setShouldFocusOnPageLoad(true));
        }

        // Inject a separator comment to separate initial page-load events from JS events
        mActivityTestRule.addCommentToTracker("=== END INITIAL PAGE LOAD ===");

        // Execute go() method until it's returning false.
        boolean runGoAgain;
        do {
            String result;
            try {
                result = mActivityTestRule.executeJSAndGetResult(javascriptMethod);
            } catch (Exception e) {
                Assert.fail("A timeout occurred during JavaScript execution.");
                return;
            }
            runGoAgain = Boolean.parseBoolean(result);
            if (runGoAgain) {
                mActivityTestRule.prepareToWaitForNextEvent();
                mActivityTestRule.sendReadyForTestSignal();
                mActivityTestRule.waitForNextEventToFire();
            }
        } while (runGoAgain);
        // Send an "end of test" signal, then check results.
        mActivityTestRule.sendEndOfTestSignal();
        assertResults(expectationFile);
    }

    /**
     * Helper method to compare test outputs with expected results. Reads content of expectations
     * file, asserts non-null, then compares with results.
     *
     * @param expectationFile Filename of the expectations for the given test.
     */
    private void assertResults(String expectationFile) {
        String expectedResults;
        // Test specified that the expected outcome should be empty, no file included.
        if (expectationFile.equals(EMPTY_EXPECTATIONS_FILE)) {
            expectedResults = "";
        } else {
            expectedResults =
                    mActivityTestRule.readExpectationFile(BASE_FILE_PATH + expectationFile).trim();
        }

        String actualResults = getTrackerResults();
        Assert.assertNotNull(RESULTS_NULL, actualResults);

        // Strip initial page-load events before "=== END INITIAL PAGE LOAD ===" to prevent
        // flakiness from OS-dependent initial window attachment and layout stabilization events.
        int expIndex = expectedResults.indexOf("=== END INITIAL PAGE LOAD ===");
        if (expIndex != -1) {
            expectedResults = expectedResults.substring(expIndex).trim();
        }
        int actIndex = actualResults.indexOf("=== END INITIAL PAGE LOAD ===");
        if (actIndex != -1) {
            actualResults = actualResults.substring(actIndex).trim();
        }

        Assert.assertEquals(
                EVENTS_ERROR
                        + "\n\nExpected:\n"
                        + expectedResults
                        + "\n\nActual:\n"
                        + actualResults
                        + "\n\n",
                expectedResults,
                actualResults);
    }

    private String getTrackerResults() {
        return mActivityTestRule.getTrackerResults();
    }

    @Test
    @SmallTest
    @MinAndroidSdkLevel(Build.VERSION_CODES.BAKLAVA)
    public void test_addAlert() {
        performTest("add-alert.html", "add-alert-expected-android.txt");
    }

    @Test
    @SmallTest
    public void test_addAlertWithRoleChange() {
        performTest(
                "add-alert-with-role-change.html",
                "add-alert-with-role-change-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    @DisabledTest(message = "crbug.com/578209512")
    public void test_addAlertContent() {
        performTest(
                "add-alert-content.html",
                "add-alert-content-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_alertShadowDomIgnoredChanged() {
        performTest(
                "alert-shadow-dom-ignored-changed.html",
                "alert-shadow-dom-ignored-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_alertShadowDomIgnoredReparented() {
        performTest(
                "alert-shadow-dom-ignored-reparented.html",
                "alert-shadow-dom-ignored-reparented-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_addChild() {
        performTest(
                "add-child.html",
                "add-child-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_addChildOfBody() {
        performTest(
                "add-child-of-body.html",
                "add-child-of-body-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_addDialog() {
        performTest("add-dialog.html", "add-dialog-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_addDialog_describedBy() {
        performTest("add-dialog-described-by.html", "add-dialog-described-by-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_addDialog_noInfo() {
        performTest("add-dialog-no-info.html", "add-dialog-no-info-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_addDialog_withFocus() {
        performTestWithJavascriptMethod(
                "add-dialog-with-focus.html",
                "add-dialog-with-focus-expected-android.txt",
                "go()",
                /* shouldFilterTrivialEvents= */ true,
                /* testServer= */ false,
                /* shouldFocusOnPageLoad= */ true);
    }

    @Test
    @SmallTest
    public void test_addHiddenAttribute() {
        performTest("add-hidden-attribute.html", "add-hidden-attribute-expected-android.txt");
    }

    @Test
    @SmallTest
    public void test_addHiddenAttributeSubtree() {
        performTest(
                "add-hidden-attribute-subtree.html",
                "add-hidden-attribute-subtree-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_addSubtree() {
        performTest(
                "add-subtree.html",
                "add-subtree-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_anonymousBlockChildrenChanged() {
        performTest(
                "anonymous-block-children-changed.html",
                "anonymous-block-children-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaAtomicChanged() {
        performTest(
                "aria-atomic-changed.html",
                "aria-atomic-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaAtomicChanged2() {
        performTest(
                "aria-atomic-changed2.html",
                "aria-atomic-changed2-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaBusyChanged() {
        performTest(
                "aria-busy-changed.html",
                "aria-busy-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaButtonExpand() {
        performTest(
                "aria-button-expand.html",
                "aria-button-expand-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaCheckedChanged() {
        performTest(
                "aria-checked-changed.html",
                "aria-checked-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaComboboxAutocompleteBoth() {
        performTest(
                "aria-combo-box-autocomplete-both.html",
                "aria-combo-box-autocomplete-both-expected-android.txt");
    }

    @Test
    @SmallTest
    public void test_ariaComboboxCollapse() {
        performTest(
                "aria-combo-box-collapse.html",
                "aria-combo-box-collapse-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaComboboxDelayAddList() {
        performTest(
                "aria-combo-box-delay-add-list.html",
                "aria-combo-box-delay-add-list-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaComboboxDelayShowList() {
        performTest(
                "aria-combo-box-delay-show-list.html",
                "aria-combo-box-delay-show-list-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaComboboxExpand() {
        performTest("aria-combo-box-expand.html", "aria-combo-box-expand-expected-android.txt");
    }

    @Test
    @SmallTest
    public void test_ariaComboboxFocus() {
        performTest("aria-combo-box-focus.html", "aria-combo-box-focus-expected-android.txt");
    }

    @Test
    @SmallTest
    public void test_ariaComboboxNext() {
        performTest(
                "aria-combo-box-next.html",
                "aria-combo-box-next-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaComboboxUneditable() {
        performTest(
                "aria-combo-box-uneditable.html",
                "aria-combo-box-uneditable-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaComboboxUneditableButton() {
        performTest(
                "aria-combo-box-uneditable-button.html",
                "aria-combo-box-uneditable-button-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaComboboxUneditableInputButton() {
        performTest(
                "aria-combo-box-uneditable-input-button.html",
                "aria-combo-box-uneditable-input-button-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaControlsChanged() {
        performTest(
                "aria-controls-changed.html",
                "aria-controls-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaCurrentChanged() {
        performTest(
                "aria-current-changed.html",
                "aria-current-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaDisabledChanged() {
        performTest("aria-disabled-changed.html", "aria-disabled-changed-expected-android.txt");
    }

    @Test
    @SmallTest
    public void test_ariaFlowTo() {
        performTest(
                "aria-flow-to.html",
                "aria-flow-to-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaHasPopupChanged() {
        performTest(
                "aria-haspopup-changed.html",
                "aria-haspopup-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaHiddenChanged() {
        performTest(
                "aria-hidden-changed.html",
                "aria-hidden-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaHiddenDescendantsAlreadyIgnored() {
        performTest(
                "aria-hidden-descendants-already-ignored.html",
                "aria-hidden-descendants-already-ignored-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaHiddenDescendants() {
        performTest(
                "aria-hidden-descendants.html",
                "aria-hidden-descendants-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaHiddenDescendantDisplayNone() {
        performTest(
                "aria-hidden-single-descendant-display-none.html",
                "aria-hidden-single-descendant-display-none-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaHiddenSingleDescendant() {
        performTest(
                "aria-hidden-single-descendant.html",
                "aria-hidden-single-descendant-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaHiddenSingleDescendantVisibilityHidden() {
        performTest(
                "aria-hidden-single-descendant-visibility-hidden.html",
                "aria-hidden-single-descendant-visibility-hidden-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaInvalidStatusChanged() {
        performTest(
                "aria-invalid-status-changed.html",
                "aria-invalid-status-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaLevelChanged() {
        performTest(
                "aria-level-changed.html",
                "aria-level-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaLiveChanged() {
        performTest(
                "aria-live-changed.html",
                "aria-live-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaMenuItemFocus() {
        performTest(
                "aria-menuitem-focus.html",
                "aria-menuitem-focus-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaMultilineChanged() {
        performTest(
                "aria-multiline-changed.html",
                "aria-multiline-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/549376305")
    public void test_ariaMeterValueChange() {
        performTest(
                "aria-meter-value-change.html",
                "aria-meter-value-change-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaMultiselectableChanged() {
        performTest(
                "aria-multiselectable-changed.html",
                "aria-multiselectable-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaPosinsetChanged() {
        performTest(
                "aria-posinset-changed.html",
                "aria-posinset-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaPressedChanged() {
        performTest(
                "aria-pressed-changed.html",
                "aria-pressed-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaPressedChangesButtonRole() {
        performTest(
                "aria-pressed-changes-button-role.html",
                "aria-pressed-changes-button-role-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaReadonlyChanged() {
        performTest(
                "aria-readonly-changed.html",
                "aria-readonly-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaRelevantChanged() {
        performTest(
                "aria-relevant-changed.html",
                "aria-relevant-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaRelevantChanged2() {
        performTest(
                "aria-relevant-changed2.html",
                "aria-relevant-changed2-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaRequiredChanged() {
        performTest(
                "aria-required-changed.html",
                "aria-required-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaSelectedChanged() {
        performTest(
                "aria-selected-changed.html",
                "aria-selected-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaSelectedChangedNewSubtree() {
        performTest(
                "aria-selected-changed-new-subtree.html",
                "aria-selected-changed-new-subtree-expected-android.txt",
                /* shouldFilterTrivialEvents= */ true);
    }

    @Test
    @SmallTest
    public void test_ariaSetsizeChanged() {
        performTest(
                "aria-setsize-changed.html",
                "aria-setsize-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaSliderValueBothChanged() {
        performTest(
                "aria-slider-value-both-change.html",
                "aria-slider-value-both-change-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaSliderValueChanged() {
        performTest(
                "aria-slider-value-change.html",
                "aria-slider-value-change-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaSliderValuetextChanged() {
        performTest(
                "aria-slider-valuetext-change.html",
                "aria-slider-valuetext-change-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    @MinAndroidSdkLevel(Build.VERSION_CODES.BAKLAVA)
    public void test_ariaSortChanged() {
        Assume.assumeTrue(
                "Requires Android 16 QPR2 (36.1) or higher",
                Build.VERSION.SDK_INT_FULL >= VERSION_CODES_FULL.BAKLAVA_1);
        performTest(
                "aria-sort-changed.html",
                "aria-sort-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/549376305")
    public void test_ariaSpinbuttonValueBothChanged() {
        performTest(
                "aria-spinbutton-value-both-change.html",
                "aria-spinbutton-value-both-change-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaSpinbuttonValueChanged() {
        performTest(
                "aria-spinbutton-value-change.html",
                "aria-spinbutton-value-change-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaSpinbuttonAppendingTextChanged() {
        performTest(
                "aria-spinbutton-appending-text-changed.html",
                "aria-spinbutton-appending-text-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/549376305")
    public void test_ariaSpinbuttonValuetextChanged() {
        performTest(
                "aria-spinbutton-valuetext-change.html",
                "aria-spinbutton-valuetext-change-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_nativeSpinbuttonAppendingTextChanged() {
        performTest(
                "native-spinbutton-appending-text-changed.html",
                "native-spinbutton-appending-text-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_nativeSpinbuttonArrowUpTextChanged() {
        performTest(
                "native-spinbutton-arrow-up-changed.html",
                "native-spinbutton-arrow-up-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaTextboxChildrenChange() {
        performTest(
                "aria-textbox-children-change.html",
                "aria-textbox-children-change-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/576400944")
    public void test_ariaTextboxEditabilityChanges() {
        performTest(
                "aria-textbox-editability-changes.html",
                "aria-textbox-editability-changes-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaTextboxWithFocusableChildren() {
        performTest(
                "aria-textbox-with-focusable-children.html",
                "aria-textbox-with-focusable-children-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    @DisabledTest(message = "crbug.com/578209512")
    public void test_ariaTreeCollapse() {
        performTest(
                "aria-tree-collapse.html",
                "aria-tree-collapse-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    @DisabledTest(message = "crbug.com/578209512")
    public void test_ariaTreeExpand() {
        performTest(
                "aria-tree-expand.html",
                "aria-tree-expand-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ariaTreeItemFocus() {
        performTest(
                "aria-treeitem-focus.html",
                "aria-treeitem-focus-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_buttonClick() {
        performTest(
                "button-click.html",
                "button-click-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_buttonRemoveChildren() {
        performTest(
                "button-remove-children.html",
                "button-remove-children-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_caretBrowsingDisabled() {
        performTest(
                "caret-browsing-disabled.html",
                "caret-browsing-disabled-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_caretBrowsingEnabled() {
        performTest(
                "caret-browsing-enabled.html",
                "caret-browsing-enabled-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_caretHide() {
        performTest(
                "caret-hide.html",
                "caret-hide-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_caretMoveHiddenInput() {
        performTest(
                "caret-move-hidden-input.html",
                "caret-move-hidden-input-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_caretMove() {
        performTest(
                "caret-move.html",
                "caret-move-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    @CommandLineFlags.Add({"enable-experimental-web-platform-features"})
    public void test_carouselWithTabs() {
        performTest("carousel-with-tabs.html", "carousel-with-tabs-expected-android.txt");
    }

    @Test
    @SmallTest
    @CommandLineFlags.Add({"enable-experimental-web-platform-features"})
    public void test_carouselWithLinks() {
        performTest("carousel-with-links.html", "carousel-with-links-expected-android.txt");
    }

    @Test
    @SmallTest
    public void test_checkboxValidity() {
        performTest(
                "checkbox-validity.html",
                "checkbox-validity-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_checkedMixedChanged() {
        performTest("checked-mixed-changed.html", "checked-mixed-changed-expected-android.txt");
    }

    @Test
    @SmallTest
    public void test_checkedStateChanged() {
        performTest("checked-state-changed.html", "checked-state-changed-expected-android.txt");
    }

    @Test
    @SmallTest
    public void test_childrenChangedOnlyOnAncestor() {
        performTest(
                "children-changed-only-on-ancestor.html",
                "children-changed-only-on-ancestor-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_cssDisplayDescendants() {
        performTest("css-display-descendants.html", "css-display-descendants-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_cssDisplay() {
        performTest("css-display.html", "css-display-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_cssFlexTextUpdate() {
        performTest("css-flex-text-update.html", "css-flex-text-update-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_cssVisibilityCollapse() {
        performTest("css-visibility-collapse.html", "css-visibility-collapse-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_cssVisibilityDescendants() {
        performTest(
                "css-visibility-descendants.html",
                "css-visibility-descendants-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_cssVisibility() {
        performTest("css-visibility.html", "css-visibility-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_deleteSubtree() {
        performTest(
                "delete-subtree.html",
                "delete-subtree-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_descriptionChanged() {
        performTest(
                "description-change.html",
                "description-change-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/549376305")
    public void test_descriptionChangedPaneTitle() {
        performTest(
                "description-changed-pane-title.html",
                "description-changed-pane-title-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_descriptionChangedSubtree() {
        performTest(
                "description-changed-subtree.html",
                "description-changed-subtree-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_descriptionChangedIndirect() {
        performTest(
                "description-change-indirect.html",
                "description-change-indirect-expected-android.txt");
    }

    @Test
    @SmallTest
    public void test_descriptionChangedNoRelation() {
        performTest(
                "description-change-no-relation.html",
                "description-change-no-relation-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/549376305")
    public void test_dialogPaneNameChanged() {
        performTest(
                "dialog-pane-name-change.html",
                "dialog-pane-name-change-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_disabledStateChanged() {
        performTest(
                "disabled-state-changed.html",
                "disabled-state-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_documentTitleChanged() {
        performTest("document-title-change.html", "document-title-change-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_expandedChanged() {
        performTest(
                "expanded-changed.html",
                "expanded-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    @DisabledTest(message = "crbug.com/578209512")
    public void test_popoverExpandedChanged() {
        performTest(
                "popover-expanded-changed.html",
                "popover-expanded-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_focusListbox() {
        performTest(
                "focus-listbox.html",
                "focus-listbox-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    @DisabledTest(message = "crbug.com/578209512")
    public void test_focusListboxMultiselect() {
        performTest(
                "focus-listbox-multiselect.html",
                "focus-listbox-multiselect-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_focusUnfocusableContainerFallback() {
        performTestWithJavascriptMethod(
                "focus-unfocusable-container-fallback.html",
                "focus-unfocusable-container-fallback-expected-android.txt",
                "go()",
                /* shouldFilterTrivialEvents= */ true,
                /* testServer= */ false,
                /* shouldFocusOnPageLoad= */ true);
    }

    @Test
    @SmallTest
    public void test_formDisabledChanged() {
        performTest(
                "form-disabled-changed.html",
                "form-disabled-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_formRequiredChanged() {
        performTest(
                "form-required-changed.html",
                "form-required-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/589606941")
    public void test_constantRefresh() throws TimeoutException {
        // This test differs from the rest given we cannot send the readyForTestSignal because
        // of the constant refreshing of the webpage. Instead, another parameter could've been added
        // to performTest(), but the assertion logic is also different given we call no go()
        // functions.
        mActivityTestRule.setupTestFromFile(
                BASE_FILE_PATH + "constant-refresh.html",
                /* shouldFilterTrivialEvents= */ true,
                /* testServer= */ false,
                /* sendReadyForTestSignal= */ false);

        // CallbackHelper detects when the navigation commits.
        CallbackHelper callbackHelper = new CallbackHelper();
        int currentCallCount = callbackHelper.getCallCount();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mWebContentsObserver =
                            new WebContentsObserver(mActivityTestRule.getWebContents()) {
                                @Override
                                public void didFinishNavigationInPrimaryMainFrame(
                                        NavigationHandle navigation) {
                                    if (navigation.hasCommitted() && !navigation.isSameDocument()) {
                                        callbackHelper.notifyCalled();
                                    }
                                }
                            };
                });

        // We wait for two refresh commits to verify a full navigation cycle has been covered.
        callbackHelper.waitForCallback(
                "Timed out waiting for refreshes",
                currentCallCount,
                /* numberOfCallsToWaitFor= */ 2,
                CallbackHelper.WAIT_TIMEOUT_SECONDS,
                TimeUnit.SECONDS);

        assertResults("constant-refresh-expected-android.txt");
    }

    @Test
    @SmallTest
    public void test_innerHtmlChanged() {
        performTest(
                "inner-html-change.html",
                "inner-html-change-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_iframeSrcChanged() {
        performTest("iframe-src-changed.html", "iframe-src-changed-expected-android.txt");
    }

    @Test
    @SmallTest
    public void test_inputCombobox() {
        performTest(
                "input-combobox.html",
                "input-combobox-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_inputComboboxAria1() {
        performTest(
                "input-combobox-aria1.html",
                "input-combobox-aria1-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_inputComboboxDialog() {
        performTest("input-combobox-dialog.html", "input-combobox-dialog-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_inputTypeTextValueChanged() {
        performTest(
                "input-type-text-value-changed.html",
                "input-type-text-value-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_listboxFocus() {
        performTest(
                "listbox-focus.html",
                "listbox-focus-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_listboxNext() {
        performTest(
                "listbox-next.html",
                "listbox-next-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_liveRegionAdd() {
        performTest(
                "live-region-add.html",
                "live-region-add-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_liveRegionAtomicAdd() {
        performTest(
                "live-region-atomic-add.html",
                "live-region-atomic-add-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_liveRegionAddLiveAttribute() {
        performTest(
                "live-region-add-live-attribute.html",
                "live-region-add-live-attribute-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_liveRegionChanged() {
        performTest(
                "live-region-change.html",
                "live-region-change-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_liveRegionChangedInnerHtml() {
        performTest(
                "live-region-change-innerhtml.html",
                "live-region-change-innerhtml-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_liveRegionChangedInnerText() {
        performTest(
                "live-region-change-innertext.html",
                "live-region-change-innertext-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    @DisabledTest(message = "crbug.com/578209512")
    public void test_liveRegionAtomicChangedInnerText() {
        performTest(
                "live-region-atomic-change-innertext.html",
                "live-region-atomic-change-innertext-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_liveRegionCreate() {
        performTest(
                "live-region-create.html",
                "live-region-create-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    @DisabledTest(message = "crbug.com/578209512")
    public void test_liveRegionElemReparent() {
        performTest(
                "live-region-elem-reparent.html",
                "live-region-elem-reparent-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_liveRegionIgnoresClick() {
        performTest(
                "live-region-ignores-click.html",
                "live-region-ignores-click-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_liveRegionOff() {
        performTest(
                "live-region-off.html",
                "live-region-off-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_liveRegionRemove() {
        performTest(
                "live-region-remove.html",
                "live-region-remove-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_liveRegionReparent() {
        performTest("live-region-reparent.html", "live-region-reparent-expected-android.txt");
    }

    @Test
    @SmallTest
    public void test_liveRegionReparentFromLiveRegion() {
        performTest(
                "live-region-reparent-from-live-region.html",
                "live-region-reparent-from-live-region-expected-android.txt");
    }

    @Test
    @SmallTest
    public void test_liveRegionReparentWithinLiveRegion() {
        performTest(
                "live-region-reparent-within-live-region.html",
                "live-region-reparent-within-live-region-expected-android.txt");
    }

    @Test
    @SmallTest
    @DisabledTest(message = "crbug.com/578209512")
    public void test_menuBarShowHideMenus() {
        performTest(
                "menubar-show-hide-menus.html",
                "menubar-show-hide-menus-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_menulistCollapse() {
        performTest(
                "menulist-collapse.html",
                "menulist-collapse-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_menulistCollapseNext() {
        performTest(
                "menulist-collapse-next.html",
                "menulist-collapse-next-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_menulistExpand() {
        performTest(
                "menulist-expand.html",
                "menulist-expand-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_menulistFocus() {
        performTest(
                "menulist-focus.html",
                "menulist-focus-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_menulistNext() {
        performTest(
                "menulist-next.html",
                "menulist-next-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_menuOpenedClosed() {
        performTest(
                "menu-opened-closed.html",
                "menu-opened-closed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_menuPopupCreated() {
        performTest(
                "menu-popup-created.html",
                "menu-popup-created-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_menuPopupStatic() {
        performTest(
                "menu-popup-static.html",
                "menu-popup-static-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_multipleAriaPropertiesChanged() {
        performTest(
                "multiple-aria-properties-changed.html",
                "multiple-aria-properties-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_nameChanged() {
        performTest(
                "name-change.html",
                "name-change-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_nameChangedIndirect() {
        performTest(
                "name-change-indirect.html",
                "name-change-indirect-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_nameChangedIndirect_newClass() {
        performTest(
                "name-change-indirect.html",
                "name-change-indirect-new-class-feature-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_navigationApi() {
        performTestWithServer(
                "navigation-api.html",
                "navigation-api-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_navigationApi_newClass() {
        performTestWithServer(
                "navigation-api.html",
                "navigation-api-new-class-feature-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/549376305")
    public void test_pressedStateChanged() {
        performTest(
                "pressed-state-changed.html",
                "pressed-state-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_rangeValueIsReadonlyChanged() {
        performTest(
                "range-value-is-readonly-changed.html",
                "range-value-is-readonly-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_rangeValueMaximumChanged() {
        performTest(
                "range-value-maximum-changed.html",
                "range-value-maximum-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_rangeValueMinimumChanged() {
        performTest(
                "range-value-minimum-changed.html",
                "range-value-minimum-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_rangeValueStepChanged() {
        performTest(
                "range-value-step-changed.html",
                "range-value-step-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_rangeValueValueChanged() {
        performTest(
                "range-value-value-changed.html",
                "range-value-value-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_removeChild() {
        performTest(
                "remove-child.html",
                "remove-child-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_removeHiddenAttribute() {
        performTest(
                "remove-hidden-attribute.html",
                "remove-hidden-attribute-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_removeHiddenAttributeSubtree() {
        performTest(
                "remove-hidden-attribute-subtree.html",
                "remove-hidden-attribute-subtree-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_removeSubtree() {
        performTest(
                "remove-subtree.html",
                "remove-subtree-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_reparentElementWithActiveDescendant() {
        performTest(
                "reparent-element-with-active-descendant.html",
                "reparent-element-with-active-descendant-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_reportValidityInvalidField() {
        performTest(
                "report-validity-invalid-field.html",
                "report-validity-invalid-field-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_samePageLinkNavigation() {
        performTest(
                "same-page-link-navigation.html", "same-page-link-navigation-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_scrollHorizontalScrollPercentChanged() {
        performTest(
                "scroll-horizontal-scroll-percent-change.html",
                "scroll-horizontal-scroll-percent-change-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_scrollVerticalScrollPercentChanged() {
        performTest(
                "scroll-vertical-scroll-percent-change.html",
                "scroll-vertical-scroll-percent-change-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    @DisabledTest(message = "crbug.com/578209512")
    public void test_selectSelectedAddRemove() {
        performTest(
                "select-selected-add-remove.html",
                "select-selected-add-remove-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_styleChanged() {
        performTest("style-changed.html", "style-changed-expected-android.txt");
    }

    @Test
    @SmallTest
    public void test_subtreeReparentedIgnoredChanged() {
        performTest(
                "subtree-reparented-ignored-changed.html",
                "subtree-reparented-ignored-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_subtreeReparentedViaAppendChild() {
        performTest(
                "subtree-reparented-via-append-child.html",
                "subtree-reparented-via-append-child-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_subtreeReparentedViaAriaOwns() {
        performTest(
                "subtree-reparented-via-aria-owns.html",
                "subtree-reparented-via-aria-owns-expected-android.txt",
                /* shouldFilterTrivialEvents= */ true);
    }

    @Test
    @SmallTest
    public void test_tabIndexAddedOnAriaHidden() {
        performTest(
                "tabindex-added-on-aria-hidden.html",
                "tabindex-added-on-aria-hidden-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_tabIndexAddedOnPlainDiv() {
        performTest(
                "tabindex-added-on-plain-div.html",
                "tabindex-added-on-plain-div-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_tabIndexRemoveOnAriaHidden() {
        performTest(
                "tabindex-removed-on-aria-hidden.html",
                "tabindex-removed-on-aria-hidden-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_tabIndexRemovedOnPlainDiv() {
        performTest(
                "tabindex-removed-on-plain-div.html",
                "tabindex-removed-on-plain-div-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_tbodyFocus() {
        performTest(
                "tbody-focus.html",
                "tbody-focus-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_textAlignChanged() {
        performTest(
                "text-align-changed.html",
                "text-align-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_textChangedContenteditable() {
        performTest(
                "text-changed-contenteditable.html",
                "text-changed-contenteditable-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_textChanged() {
        performTest(
                "text-changed.html",
                "text-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_textIndentChanged() {
        performTest(
                "text-indent-changed.html",
                "text-indent-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_textSelectionChanged() {
        performTest(
                "text-selection-changed.html",
                "text-selection-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_textSelectionInsideHiddenElement() {
        performTest(
                "text-selection-inside-hidden-element.html",
                "text-selection-inside-hidden-element-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_textSelectionInsideVideo() {
        performTest(
                "text-selection-inside-video.html",
                "text-selection-inside-video-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_tfootFocus() {
        performTest(
                "tfoot-focus.html",
                "tfoot-focus-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_theadFocus() {
        performTest(
                "thead-focus.html",
                "thead-focus-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_valudIsReadonlyChanged() {
        performTest(
                "value-is-readonly-changed.html",
                "value-is-readonly-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_ValueValueChanged() {
        performTest(
                "value-value-changed.html",
                "value-value-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    public void test_visibilityHiddenChanged() {
        performTest(
                "visibility-hidden-changed.html", "visibility-hidden-changed-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    @EnableFeatures(ContentInternalFeatures.ACCESSIBILITY_EXPOSE_NON_ATOMIC_TEXT_FIELD_CHILDREN)
    public void test_contenteditableSelectionRetargeting() {
        performTest(
                "contenteditable-selection-retargeting.html",
                "contenteditable-selection-retargeting-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    // Whenever ACCESSIBILITY_REQUEST_SCOPED_CONTENT_CHANGED_EVENTS is enabled, we perform parceling
    // on the node info, which requires tiramisu or higher.
    @MinAndroidSdkLevel(Build.VERSION_CODES.TIRAMISU)
    @EnableFeatures(ContentFeatures.ACCESSIBILITY_REQUEST_SCOPED_CONTENT_CHANGED_EVENTS)
    public void test_scopedContentChanged_enabled() {
        performTest(
                "scoped-content-changed.html",
                "scoped-content-changed-enabled-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }

    @Test
    @SmallTest
    @DisableFeatures(ContentFeatures.ACCESSIBILITY_REQUEST_SCOPED_CONTENT_CHANGED_EVENTS)
    public void test_scopedContentChanged_disabled() {
        performTest(
                "scoped-content-changed.html",
                "scoped-content-changed-disabled-expected-android.txt",
                /* shouldFilterTrivialEvents= */ false);
    }
}
