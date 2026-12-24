// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content.browser.accessibility;

import static org.chromium.content.browser.accessibility.AccessibilityContentShellActivityTestRule.NODE_ERROR;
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
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.base.test.util.TestAnimations;
import org.chromium.content.common.ContentInternalFeatures;
import org.chromium.content_public.browser.test.ContentJUnit4ClassRunner;
import org.chromium.ui.accessibility.AccessibilityFeatures;
import org.chromium.ui.test.util.DeviceRestriction;

/** Tests for WebContentsAccessibilityImpl integration with accessibility services. */
@RunWith(ContentJUnit4ClassRunner.class)
@SuppressLint("VisibleForTests")
@Batch(Batch.PER_CLASS)
@Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
@TestAnimations.EnableAnimations
public class WebContentsAccessibilityTreeTest {
    // File path that holds all the relevant tests.
    private static final String BASE_ACCNAME_FILE_PATH = "content/test/data/accessibility/accname/";
    private static final String BASE_ARIA_FILE_PATH = "content/test/data/accessibility/aria/";
    private static final String BASE_APG_PATTERN_FILE_PATH =
            "content/test/data/accessibility/aria/apg-patterns/";
    private static final String BASE_APG_PATTERN_THIRDPARTY_INPUT_PATH =
            "third_party/aria-practices/src/content/patterns/";
    private static final String BASE_APG_PATTERN_THIRDPARTY_EXPECTATION_PATH =
            "content/test/data/accessibility/aria/apg-patterns-thirdparty/";
    private static final String BASE_CSS_FILE_PATH = "content/test/data/accessibility/css/";
    private static final String BASE_HTML_FILE_PATH = "content/test/data/accessibility/html/";
    private static final String BASE_MATHML_FILE_PATH = "content/test/data/accessibility/mathml/";
    private static final String DEFAULT_FILE_SUFFIX = "-expected-android-external.txt";
    private static final String ASSIST_DATA_FILE_SUFFIX = "-expected-android-assist-data.txt";

    // Debug flag to print bounding boxes etc which are normally excluded in test outputs.
    private static final boolean sIncludeScreenSizeDependentAttributes = false;

    @Rule
    public AccessibilityContentShellActivityTestRule mActivityTestRule =
            new AccessibilityContentShellActivityTestRule();

    /**
     * Perform a single test which will: 1. Open the given HTML file 2. Generate the full
     * AccessibilityNodeInfo tree 3. Generate the full AssistData tree 4. Read expectations file and
     * compare both trees with results
     *
     * @param inputFile HTML test input file
     * @param expectationFile TXT expectations file
     * @param expectationFilePath directory that holds the test files
     */
    private void performTest(String inputFile, String expectationFile, String expectationFilePath) {
        performTest(
                inputFile,
                expectationFilePath,
                expectationFile,
                expectationFilePath,
                /* waitForChildTrees= */ false);
    }

    private void performTest(
            String inputFile,
            String inputFilePath,
            String expectationFile,
            String expectationFilePath) {
        performTest(
                inputFile,
                inputFilePath,
                expectationFile,
                expectationFilePath,
                /* waitForChildTrees= */ false);
    }

    private void performTest(
            String inputFile,
            String inputFilePath,
            String expectationFile,
            String expectationFilePath,
            boolean waitForChildTrees) {
        // Build page from given file and enable testing framework.
        mActivityTestRule.setupTestFromFile(inputFilePath + inputFile);
        if (waitForChildTrees) {
            mActivityTestRule.waitForAllChildTreesLoaded();
        }

        // Create extra strings to print to logs along with potential error(s) for rebase tool.
        String accessibilityNodeInfoErrorPrefix =
                String.format(
                        "\n\nTesting: %s%s\nExpected output: %s%s",
                        inputFilePath,
                        inputFile,
                        expectationFilePath,
                        expectationFile + DEFAULT_FILE_SUFFIX);
        // String assistDataErrorPrefix =
        //         String.format(
        //                 "\n\nTesting: %s%s\nExpected output: %s%s",
        //                 inputFilePath,
        //                 inputFile,
        //                 expectationFilePath,
        //                 expectationFile + ASSIST_DATA_FILE_SUFFIX);

        // Generate full AccessibilityNodeInfo and AssistData trees.
        String accessibilityNodeInfoTree =
                mActivityTestRule.generateAccessibilityNodeInfoTree(
                        sIncludeScreenSizeDependentAttributes);
        String assistDataTree = generateViewStructureTree();
        Assert.assertNotNull(RESULTS_NULL, accessibilityNodeInfoTree);
        Assert.assertNotNull(RESULTS_NULL, assistDataTree);

        // Attempt to read expectation files (will throw an error if files do not exist).
        String accessibilityNodeInfoTreeExpectedResults =
                mActivityTestRule
                        .readExpectationFile(
                                expectationFilePath + expectationFile + DEFAULT_FILE_SUFFIX)
                        .trim();
        // String assistDataTreeExpectedResults =
        //         mActivityTestRule
        //                 .readExpectationFile(
        //                         expectationFilePath + expectationFile + ASSIST_DATA_FILE_SUFFIX)
        //                 .trim();

        // We want to test both trees so that the rebase tree only needs to be run once for newly
        // added tests, so we will first check equivalency without using Assert and create an error
        // message that can include results for both tree tests.
        String outputError = "";
        if (!accessibilityNodeInfoTree.equals(accessibilityNodeInfoTreeExpectedResults)) {
            outputError +=
                    NODE_ERROR
                            + accessibilityNodeInfoErrorPrefix
                            + "\n\nExpected\n--------\n"
                            + accessibilityNodeInfoTreeExpectedResults
                            + "\n\nActual\n------\n"
                            + accessibilityNodeInfoTree
                            + "\n<-- End-of-file -->\n\n\n";
        }
        // TODO(mschillaci): Re-enable once full unification path is complete.
        // if (!assistDataTree.equals(assistDataTreeExpectedResults)) {
        //     outputError +=
        //             NODE_ERROR
        //                     + assistDataErrorPrefix
        //                     + "\n\nExpected\n--------\n"
        //                     + assistDataTreeExpectedResults
        //                     + "\n\nActual\n------\n"
        //                     + assistDataTree
        //                     + "\n<-- End-of-file -->\n\n\n";
        // }

        // Assert expectations and print error if needed.
        Assert.assertEquals(
                outputError, accessibilityNodeInfoTreeExpectedResults, accessibilityNodeInfoTree);
        // TODO(mschillaci): Re-enable once full unification path is complete.
        // Assert.assertEquals(outputError, assistDataTreeExpectedResults, assistDataTree);
    }

    // Helper methods to pass-through to the performTest method so each individual test does
    // not need to include its own filepath.
    private void performAccnameTest(String input) {
        // Remove the '.html' from the input file, and append the standard suffix.
        performAccnameTest(input, input.substring(0, input.length() - 5));
    }

    private void performAccnameTest(String inputFile, String expectationFile) {
        performTest(inputFile, expectationFile, BASE_ACCNAME_FILE_PATH);
    }

    private void performAriaTest(String input) {
        // Remove the '.html' from the input file, and append the standard suffix.
        performAriaTest(input, input.substring(0, input.length() - 5));
    }

    private void performAriaTest(String inputFile, String expectationFile) {
        performTest(inputFile, expectationFile, BASE_ARIA_FILE_PATH);
    }

    private String removeHtmlSuffix(String input) {
        // ".html" has length 5.
        return input.substring(0, input.length() - 5);
    }

    private void performApgPatternTest(String input) {
        performApgPatternTest(input, removeHtmlSuffix(input));
    }

    private void performApgPatternTest(String inputFile, String expectationFile) {
        performTest(inputFile, expectationFile, BASE_APG_PATTERN_FILE_PATH);
    }

    private void performApgPatternThirdPartyTest(String input) {
        String filename = input.substring(input.lastIndexOf('/') + 1);
        performApgPatternThirdPartyTest(input, removeHtmlSuffix(filename));
    }

    private void performApgPatternThirdPartyTest(String inputFile, String expectationFile) {
        performTest(
                inputFile,
                BASE_APG_PATTERN_THIRDPARTY_INPUT_PATH,
                expectationFile,
                BASE_APG_PATTERN_THIRDPARTY_EXPECTATION_PATH);
    }

    private void performCssTest(String input) {
        performCssTest(input, removeHtmlSuffix(input));
    }

    private void performCssTest(String inputFile, String expectationFile) {
        performTest(inputFile, expectationFile, BASE_CSS_FILE_PATH);
    }

    private void performHtmlTest(String input) {
        performHtmlTest(input, removeHtmlSuffix(input));
    }

    private void performHtmlTest(String inputFile, String expectationFile) {
        performTest(inputFile, expectationFile, BASE_HTML_FILE_PATH);
    }

    private void performAriaIframeTest(String input) {
        performTest(
                input,
                BASE_ARIA_FILE_PATH,
                removeHtmlSuffix(input),
                BASE_ARIA_FILE_PATH,
                /* waitForChildTrees= */ true);
    }

    private void performHtmlIframeTest(String input) {
        performTest(
                input,
                BASE_HTML_FILE_PATH,
                removeHtmlSuffix(input),
                BASE_HTML_FILE_PATH,
                /* waitForChildTrees= */ true);
    }

    private void performMathmlTest(String input) {
        String expectationFile = removeHtmlSuffix(input);
        performTest(input, expectationFile, BASE_MATHML_FILE_PATH);
    }

    private String generateViewStructureTree() {
        TestViewStructure testViewStructure = new TestViewStructure();
        testViewStructure.setShouldIncludeScreenSizeDependentAttributes(
                sIncludeScreenSizeDependentAttributes);
        ThreadUtils.runOnUiThreadBlocking(
                () -> mActivityTestRule.mWcax.onProvideVirtualStructure(testViewStructure, false));
        CriteriaHelper.pollUiThread(
                mActivityTestRule.mWcax::hasFinishedLatestAccessibilitySnapshotForTesting,
                "Failed to get AssistData.");
        return testViewStructure.toString();
    }

    // ------------------ ACCNAME TESTS ------------------ //

    @Test
    @SmallTest
    public void test_descComboboxFocusable() {
        performAccnameTest("desc-combobox-focusable.html");
    }

    @Test
    @SmallTest
    public void test_descFromContentOfDescribedbyElement() {
        performAccnameTest("desc-from-content-of-describedby-element.html");
    }

    @Test
    @SmallTest
    public void test_nameComboboxFocusable() {
        performAccnameTest("name-combobox-focusable.html");
    }

    @Test
    @SmallTest
    public void test_nameDivContentOnly() {
        performAccnameTest("name-div-content-only.html");
    }

    @Test
    @SmallTest
    public void test_nameImgEmptyAltTitle() {
        performAccnameTest("name-img-empty-alt-title.html");
    }

    // ------------------ ARIA TESTS ------------------ //

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_EDITORIAL_ANNOTATIONS_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_EDITORIAL_ANNOTATIONS_ROLE_DESCRIPTIONS
    })
    public void test_annotationRoles() {
        performAriaTest("annotation-roles.html");
    }

    @Test
    @SmallTest
    @EnableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_EDITORIAL_ANNOTATIONS_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_EDITORIAL_ANNOTATIONS_ROLE_DESCRIPTIONS
    })
    public void test_annotationRoles_newClass() {
        performAriaTest("annotation-roles.html", "annotation-roles-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_ariaAlert() {
        performAriaTest("aria-alert.html");
    }

    @Test
    @SmallTest
    public void test_ariaApplication() {
        performAriaTest("aria-application.html");
    }

    @Test
    @SmallTest
    public void test_ariaArticle() {
        performAriaTest("aria-article.html");
    }

    @Test
    @SmallTest
    public void test_ariaAtomic() {
        performAriaTest("aria-atomic.html");
    }

    @Test
    @SmallTest
    public void test_ariaAutocomplete() {
        performAriaTest("aria-autocomplete.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_ariaBanner() {
        performAriaTest("aria-banner.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_ariaBanner_newClass() {
        performAriaTest("aria-banner.html", "aria-banner-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_ariaBrailleLabel() {
        performAriaTest("aria-braillelabel.html");
    }

    @Test
    @SmallTest
    public void test_ariaBrailleRoleDescription() {
        performAriaTest("aria-brailleroledescription.html");
    }

    @Test
    @SmallTest
    public void test_ariaBusy() {
        performAriaTest("aria-busy.html");
    }

    @Test
    @SmallTest
    public void test_ariaButton() {
        performAriaTest("aria-button.html");
    }

    @Test
    @SmallTest
    public void test_ariaCaption() {
        performAriaTest("aria-caption.html");
    }

    @Test
    @SmallTest
    public void test_ariaCell() {
        performAriaTest("aria-cell.html");
    }

    @Test
    @SmallTest
    public void test_ariaCheckbox() {
        performAriaTest("aria-checkbox.html");
    }

    @Test
    @SmallTest
    public void test_ariaChecked() {
        performAriaTest("aria-checked.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_TEXT_FORMATTING_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_TEXT_FORMATTING_ROLE_DESCRIPTIONS
    })
    public void test_ariaCode() {
        performAriaTest("aria-code.html");
    }

    @Test
    @SmallTest
    @EnableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_TEXT_FORMATTING_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_TEXT_FORMATTING_ROLE_DESCRIPTIONS
    })
    public void test_ariaCode_newClass() {
        performAriaTest("aria-code.html", "aria-code-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_ariaColAttr() {
        performAriaTest("aria-col-attr.html");
    }

    @Test
    @SmallTest
    public void test_ariaColRowIndex() {
        performAriaTest("aria-col-row-index.html");
    }

    @Test
    @SmallTest
    public void test_ariaColRowIndexUndefined() {
        performAriaTest("aria-col-row-index-undefined.html");
    }

    @Test
    @SmallTest
    public void test_ariaColumnheader() {
        performAriaTest("aria-columnheader.html");
    }

    @Test
    @SmallTest
    public void test_ariaCombobox() {
        performAriaTest("aria-combobox.html");
    }

    @Test
    @SmallTest
    public void test_ariaComboboxImplicitHaspopup() {
        performAriaTest("aria-combobox-implicit-haspopup.html");
    }

    @Test
    @SmallTest
    public void test_ariaComboboxUneditable() {
        performAriaTest("aria-combobox-uneditable.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_ariaComplementary() {
        performAriaTest("aria-complementary.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_ariaComplementary_newClass() {
        performAriaTest("aria-complementary.html", "aria-complementary-new-class-feature");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_ariaContentinfo() {
        performAriaTest("aria-contentinfo.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_ariaContentinfo_newClass() {
        performAriaTest("aria-contentinfo.html", "aria-contentinfo-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_ariaControls() {
        performAriaTest("aria-controls.html");
    }

    @Test
    @SmallTest
    public void test_ariaCurrent() {
        performAriaTest("aria-current.html");
    }

    @Test
    @SmallTest
    public void test_ariaDefinition() {
        performAriaTest("aria-definition.html");
    }

    @Test
    @SmallTest
    public void test_ariaDescribedby() {
        performAriaTest("aria-describedby.html");
    }

    @Test
    @SmallTest
    @DisabledTest(message = "Mac-only test for fieldset description fallback")
    public void test_ariaFieldsetDescribedby() {
        performAriaTest("aria-fieldset-describedby.html");
    }

    @Test
    @SmallTest
    public void test_ariaDescription() {
        performAriaTest("aria-description.html");
    }

    @Test
    @SmallTest
    public void test_ariaDetails() {
        performAriaTest("aria-details.html");
    }

    @Test
    @SmallTest
    public void test_ariaDetailsMultiple() {
        performAriaTest("aria-details-multiple.html");
    }

    @Test
    @SmallTest
    public void test_ariaDialog() {
        performAriaTest("aria-dialog.html");
    }

    @Test
    @SmallTest
    public void test_ariaDirectory() {
        performAriaTest("aria-directory.html");
    }

    @Test
    @SmallTest
    public void test_ariaDisabled() {
        performAriaTest("aria-disabled.html");
    }

    @Test
    @SmallTest
    public void test_ariaDocument() {
        performAriaTest("aria-document.html");
    }

    @Test
    @SmallTest
    public void test_ariaEmphasis() {
        performAriaTest("aria-emphasis.html");
    }

    @Test
    @SmallTest
    public void test_ariaErrormessage() {
        performAriaTest("aria-errormessage.html");
    }

    @Test
    @SmallTest
    public void test_ariaExpanded() {
        performAriaTest("aria-expanded.html");
    }

    @Test
    @SmallTest
    public void test_ariaFigure() {
        performAriaTest("aria-figure.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_ariaFlowto() {
        performAriaTest("aria-flowto.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_ariaFlowto_newClass() {
        performAriaTest("aria-flowto.html", "aria-flowto-new-class-feature");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_ariaForm() {
        performAriaTest("aria-form.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_ariaForm_newClass() {
        performAriaTest("aria-form.html", "aria-form-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_ariaGeneric() {
        performAriaTest("aria-generic.html");
    }

    @Test
    @SmallTest
    public void test_ariaGridcell() {
        performAriaTest("aria-gridcell.html");
    }

    @Test
    @SmallTest
    public void test_ariaGrid() {
        performAriaTest("aria-grid.html");
    }

    @Test
    @SmallTest
    public void test_ariaGroup() {
        performAriaTest("aria-group.html");
    }

    @Test
    @SmallTest
    public void test_ariaHaspopup() {
        performAriaTest("aria-haspopup.html");
    }

    @Test
    @SmallTest
    public void test_ariaHeading() {
        performAriaTest("aria-heading.html");
    }

    @Test
    @SmallTest
    public void test_ariaHiddenDescribedBy() {
        performAriaTest("aria-hidden-described-by.html");
    }

    @Test
    @SmallTest
    public void test_ariaHidden() {
        performAriaTest("aria-hidden.html");
    }

    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/1286036")
    public void test_ariaHiddenIframe() {
        performAriaIframeTest("aria-hidden-iframe.html");
    }

    @Test
    @SmallTest
    public void test_ariaHiddenLabelledBy() {
        performAriaTest("aria-hidden-labelled-by.html");
    }

    @Test
    @SmallTest
    @MinAndroidSdkLevel(Build.VERSION_CODES.BAKLAVA)
    public void test_ariaIllegalVal() {
        Assume.assumeTrue(
                "Requires Android 16 QPR2 (36.1) or higher",
                Build.VERSION.SDK_INT_FULL >= VERSION_CODES_FULL.BAKLAVA_1);
        performAriaTest("aria-illegal-val.html");
    }

    @Test
    @SmallTest
    public void test_ariaImgChild() {
        performAriaTest("aria-img-child.html");
    }

    @Test
    @SmallTest
    public void test_ariaImg() {
        performAriaTest("aria-img.html");
    }

    @Test
    @SmallTest
    public void test_ariaInsertionDeletion() {
        performAriaTest("aria-insertion-deletion.html");
    }

    @Test
    @SmallTest
    public void test_ariaKeyshortcuts() {
        performAriaTest("aria-keyshortcuts.html");
    }

    @Test
    @SmallTest
    public void test_ariaLabel() {
        performAriaTest("aria-label.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_ariaLabelWithTabIndex() {
        performAriaTest("aria-label-with-tabindex.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_ariaLabelWithTabIndex_newClass() {
        performAriaTest(
                "aria-label-with-tabindex.html", "aria-label-with-tabindex-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_ariaLabelWithVisualContent() {
        performAriaTest("aria-label-with-visual-content.html");
    }

    @Test
    @SmallTest
    public void test_ariaLabelAugmentInnerText() {
        performAriaTest("aria-label-augment-inner-text.html");
    }

    @Test
    @SmallTest
    public void test_ariaLabelledbyHeading() {
        performAriaTest("aria-labelledby-heading.html");
    }

    @Test
    @SmallTest
    public void test_ariaLink() {
        performAriaTest("aria-link.html");
    }

    @Test
    @SmallTest
    public void test_ariaListboxAriaSelected() {
        performAriaTest("aria-listbox-aria-selected.html");
    }

    @Test
    @SmallTest
    public void test_ariaListboxDisabled() {
        performAriaTest("aria-listbox-disabled.html");
    }

    @Test
    @SmallTest
    public void test_ariaListbox() {
        performAriaTest("aria-listbox.html");
    }

    @Test
    @SmallTest
    public void test_ariaList() {
        performAriaTest("aria-list.html");
    }

    @Test
    @SmallTest
    public void test_ariaListLabeled() {
        performAriaTest("aria-list-labeled.html");
    }

    @Test
    @SmallTest
    public void test_ariaListitem() {
        performAriaTest("aria-listitem.html");
    }

    @Test
    @SmallTest
    public void test_ariaLive() {
        performAriaTest("aria-live.html");
    }

    @Test
    @SmallTest
    public void test_ariaLiveWithContent() {
        performAriaTest("aria-live-with-content.html");
    }

    @Test
    @SmallTest
    public void test_ariaLog() {
        performAriaTest("aria-log.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_ariaMain() {
        performAriaTest("aria-main.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_ariaMain_newClass() {
        performAriaTest("aria-main.html", "aria-main-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_ariaMarquee() {
        performAriaTest("aria-marquee.html");
    }

    @Test
    @SmallTest
    public void test_ariaMath() {
        performAriaTest("aria-math.html");
    }

    @Test
    @SmallTest
    public void test_ariaMenubar() {
        performAriaTest("aria-menubar.html");
    }

    @Test
    @SmallTest
    public void test_ariaMenu() {
        performAriaTest("aria-menu.html");
    }

    @Test
    @SmallTest
    public void test_ariaFocusableMenu() {
        performAriaTest("aria-focusable-menu.html");
    }

    @Test
    @SmallTest
    public void test_ariaMenuitemcheckbox() {
        performAriaTest("aria-menuitemcheckbox.html");
    }

    @Test
    @SmallTest
    public void test_ariaMenuitem() {
        performAriaTest("aria-menuitem.html");
    }

    @Test
    @SmallTest
    public void test_ariaMenuitemInGroup() {
        performAriaTest("aria-menuitem-in-group.html");
    }

    @Test
    @SmallTest
    public void test_ariaMenuitemradio() {
        performAriaTest("aria-menuitemradio.html");
    }

    @Test
    @SmallTest
    public void test_ariaMeter() {
        performAriaTest("aria-meter.html");
    }

    @Test
    @SmallTest
    public void test_ariaMismatchedTableAttr() {
        performAriaTest("aria-mismatched-table-attr.html");
    }

    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/517959931")
    public void test_ariaModal() {
        performAriaTest("aria-modal.html");
    }

    @Test
    @SmallTest
    public void test_ariaModalWithAriaOwns() {
        performAriaTest("aria-modal-with-aria-owns.html");
    }

    @Test
    @SmallTest
    public void test_ariaMultiline() {
        performAriaTest("aria-multiline.html");
    }

    @Test
    @SmallTest
    public void test_ariaMultiselectable() {
        performAriaTest("aria-multiselectable.html");
    }

    @Test
    @SmallTest
    public void test_ariaMultiselectableWithAriaLabelledBy() {
        performAriaTest("aria-multiselectable-aria-labelledby.html");
    }

    @Test
    @SmallTest
    public void test_ariaNavigation() {
        performAriaTest("aria-navigation.html");
    }

    @Test
    @SmallTest
    public void test_ariaNone() {
        performAriaTest("aria-none.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_DOCUMENT_STRUCTURE_ROLE_DESCRIPTIONS
    })
    public void test_ariaNote() {
        performAriaTest("aria-note.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES)
    @DisableFeatures(
            AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_DOCUMENT_STRUCTURE_ROLE_DESCRIPTIONS)
    public void test_ariaNote_newClass() {
        performAriaTest("aria-note.html", "aria-note-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_ariaOptionComplexChildren() {
        performAriaTest("aria-option-complex-children.html");
    }

    @Test
    @SmallTest
    public void test_ariaOption() {
        performAriaTest("aria-option.html");
    }

    @Test
    @SmallTest
    public void test_ariaOptionWithAriaChecked() {
        performAriaTest("aria-option-with-aria-checked.html");
    }

    @Test
    @SmallTest
    public void test_ariaOrientation() {
        performAriaTest("aria-orientation.html");
    }

    @Test
    @SmallTest
    public void test_ariaOwnsFromDisplayNone() {
        performAriaTest("aria-owns-from-display-none.html");
    }

    @Test
    @SmallTest
    public void test_ariaOwns() {
        performAriaTest("aria-owns.html");
    }

    @Test
    @SmallTest
    public void test_ariaOwnsIgnored() {
        performAriaTest("aria-owns-ignored.html");
    }

    @Test
    @SmallTest
    public void test_ariaOwnsList() {
        performAriaTest("aria-owns-list.html");
    }

    @Test
    @SmallTest
    public void test_ariaParagraph() {
        performAriaTest("aria-paragraph.html");
    }

    @Test
    @SmallTest
    public void test_ariaPosinset() {
        performAriaTest("aria-posinset.html");
    }

    @Test
    @SmallTest
    public void test_ariaPresentation() {
        performAriaTest("aria-presentation.html");
    }

    @Test
    @SmallTest
    public void test_ariaPresentationInList() {
        performAriaTest("aria-presentation-in-list.html");
    }

    @Test
    @SmallTest
    public void test_ariaPressed() {
        performAriaTest("aria-pressed.html");
    }

    @Test
    @SmallTest
    public void test_ariaProgressbar() {
        performAriaTest("aria-progressbar.html");
    }

    @Test
    @SmallTest
    public void test_ariaRadiogroup() {
        performAriaTest("aria-radiogroup.html");
    }

    @Test
    @SmallTest
    public void test_ariaRadio() {
        performAriaTest("aria-radio.html");
    }

    @Test
    @SmallTest
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES)
    public void test_radiosInRadiogroupsWithInterveningNonGenerics() {
        performAriaTest("radios-in-radiogroups-with-intervening-non-generics.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES)
    public void test_radiosInRadiogroupsWithInterveningNonGenerics_newClass() {
        performAriaTest(
                "radios-in-radiogroups-with-intervening-non-generics.html",
                "radios-in-radiogroups-with-intervening-non-generics-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_radioGroupCalculationWithIgnoredRadios() {
        performAriaTest("radio-group-calculation-with-ignored-radios.html");
    }

    @Test
    @SmallTest
    public void test_radioGroupPosinsetSetsizeOverrides() {
        performAriaTest("radio-group-posinset-setsize-overrides.html");
    }

    @Test
    @SmallTest
    public void test_ariaReadonly() {
        performAriaTest("aria-readonly.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_ariaRegion() {
        performAriaTest("aria-region.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_ariaRegion_newClass() {
        performAriaTest("aria-region.html", "aria-region-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_ariaRelevant() {
        performAriaTest("aria-relevant.html");
    }

    @Test
    @SmallTest
    public void test_ariaRequired() {
        performAriaTest("aria-required.html");
    }

    @Test
    @SmallTest
    public void test_ariaRoledescription() {
        performAriaTest("aria-roledescription.html");
    }

    @Test
    @SmallTest
    public void test_ariaRowAttr() {
        performAriaTest("aria-row-attr.html");
    }

    @Test
    @SmallTest
    public void test_ariaRowgroup() {
        performAriaTest("aria-rowgroup.html");
    }

    @Test
    @SmallTest
    public void test_ariaRowheader() {
        performAriaTest("aria-rowheader.html");
    }

    @Test
    @SmallTest
    public void test_ariaRow() {
        performAriaTest("aria-row.html");
    }

    @Test
    @SmallTest
    public void test_ariaScrollbar() {
        performAriaTest("aria-scrollbar.html");
    }

    @Test
    @SmallTest
    public void test_ariaSearch() {
        performAriaTest("aria-search.html");
    }

    @Test
    @SmallTest
    public void test_ariaSelected() {
        performAriaTest("aria-selected.html");
    }

    @Test
    @SmallTest
    public void test_ariaSeparator() {
        performAriaTest("aria-separator.html");
    }

    @Test
    @SmallTest
    public void test_ariaSetsize() {
        performAriaTest("aria-setsize.html");
    }

    @Test
    @SmallTest
    public void test_ariaSlider() {
        performAriaTest("aria-slider.html");
    }

    @Test
    @SmallTest
    @MinAndroidSdkLevel(Build.VERSION_CODES.BAKLAVA)
    public void test_ariaSortAriaGrid() {
        Assume.assumeTrue(
                "Requires Android 16 QPR2 (36.1) or higher",
                Build.VERSION.SDK_INT_FULL >= VERSION_CODES_FULL.BAKLAVA_1);
        performAriaTest("aria-sort-aria-grid.html");
    }

    @Test
    @SmallTest
    @MinAndroidSdkLevel(Build.VERSION_CODES.BAKLAVA)
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.BAKLAVA,
            message = "https://crbug.com/579553983")
    public void test_ariaSortHtmlTable() {
        Assume.assumeTrue(
                "Requires Android 16 QPR2 (36.1) or higher",
                Build.VERSION.SDK_INT_FULL >= VERSION_CODES_FULL.BAKLAVA_1);
        performAriaTest("aria-sort-html-table.html");
    }

    @Test
    @SmallTest
    public void test_ariaSpinbutton() {
        performAriaTest("aria-spinbutton.html");
    }

    @Test
    @SmallTest
    public void test_ariaStatus() {
        performAriaTest("aria-status.html");
    }

    @Test
    @SmallTest
    public void test_ariaStrong() {
        performAriaTest("aria-strong.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_TEXT_FORMATTING_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_TEXT_FORMATTING_ROLE_DESCRIPTIONS
    })
    public void test_ariaSubscript() {
        performAriaTest("aria-subscript.html");
    }

    @Test
    @SmallTest
    @EnableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_TEXT_FORMATTING_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_TEXT_FORMATTING_ROLE_DESCRIPTIONS
    })
    public void test_ariaSubscript_newClass() {
        performAriaTest("aria-subscript.html", "aria-subscript-new-class-feature");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_TEXT_FORMATTING_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_TEXT_FORMATTING_ROLE_DESCRIPTIONS
    })
    public void test_ariaSuperscript() {
        performAriaTest("aria-superscript.html");
    }

    @Test
    @SmallTest
    @EnableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_TEXT_FORMATTING_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_TEXT_FORMATTING_ROLE_DESCRIPTIONS
    })
    public void test_ariaSuperscript_newClass() {
        performAriaTest("aria-superscript.html", "aria-superscript-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_ariaSwitch() {
        performAriaTest("aria-switch.html");
    }

    @Test
    @SmallTest
    public void test_ariaTab() {
        performAriaTest("aria-tab.html");
    }

    @Test
    @SmallTest
    public void test_ariaTable() {
        performAriaTest("aria-table.html");
    }

    @Test
    @SmallTest
    public void test_ariaTablistAriaLevel() {
        performAriaTest("aria-tablist-aria-level.html");
    }

    @Test
    @SmallTest
    public void test_ariaTablist() {
        performAriaTest("aria-tablist.html");
    }

    @Test
    @SmallTest
    public void test_ariaTabNestedInLists() {
        performAriaTest("aria-tab-nested-in-lists.html");
    }

    @Test
    @SmallTest
    @MinAndroidSdkLevel(Build.VERSION_CODES.BAKLAVA)
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.BAKLAVA,
            message = "https://crbug.com/579553983")
    public void test_ariaTabpanel() {
        Assume.assumeTrue(
                "Requires Android 16 QPR2 (36.1) or higher",
                Build.VERSION.SDK_INT_FULL >= VERSION_CODES_FULL.BAKLAVA_1);
        performAriaTest("aria-tabpanel.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_DOCUMENT_STRUCTURE_ROLE_DESCRIPTIONS
    })
    public void test_ariaTerm() {
        performAriaTest("aria-term.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES)
    @DisableFeatures(
            AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_DOCUMENT_STRUCTURE_ROLE_DESCRIPTIONS)
    public void test_ariaTerm_newClass() {
        performAriaTest("aria-term.html", "aria-term-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_ariaTextbox() {
        performAriaTest("aria-textbox.html");
    }

    @Test
    @SmallTest
    public void test_ariaTextboxWithAriaTextboxChild() {
        performAriaTest("aria-textbox-with-aria-textbox-child.html");
    }

    @Test
    @SmallTest
    public void test_ariaTextboxWithNonTextChildren() {
        performAriaTest("aria-textbox-with-non-text-children.html");
    }

    @Test
    @SmallTest
    public void test_ariaTime() {
        performAriaTest("aria-time.html");
    }

    @Test
    @SmallTest
    public void test_ariaTimer() {
        performAriaTest("aria-timer.html");
    }

    @Test
    @SmallTest
    public void test_ariaTogglebutton() {
        performAriaTest("aria-togglebutton.html");
    }

    @Test
    @SmallTest
    public void test_ariaToolbar() {
        performAriaTest("aria-toolbar.html");
    }

    @Test
    @SmallTest
    public void test_ariaTooltip() {
        performAriaTest("aria-tooltip.html");
    }

    @Test
    @SmallTest
    public void test_ariaTreeDiscontinuous() {
        performAriaTest("aria-tree-discontinuous.html");
    }

    @Test
    @SmallTest
    public void test_ariaTreegrid() {
        performAriaTest("aria-treegrid.html");
    }

    @Test
    @SmallTest
    public void test_ariaTree() {
        performAriaTest("aria-tree.html");
    }

    @Test
    @SmallTest
    public void test_ariaTreeitemNestedInLists() {
        performAriaTest("aria-treeitem-nested-in-lists.html");
    }

    @Test
    @SmallTest
    public void test_ariaValuemax() {
        performAriaTest("aria-valuemax.html");
    }

    @Test
    @SmallTest
    public void test_ariaValuemin() {
        performAriaTest("aria-valuemin.html");
    }

    @Test
    @SmallTest
    public void test_ariaValuenow() {
        performAriaTest("aria-valuenow.html");
    }

    @Test
    @SmallTest
    public void test_ariaValuetext() {
        performAriaTest("aria-valuetext.html");
    }

    @Test
    @SmallTest
    public void test_dpubRoles() {
        performAriaTest("dpub-roles.html");
    }

    @Test
    @SmallTest
    public void test_graphicsRoles() {
        performAriaTest("graphics-roles.html");
    }

    @Test
    @SmallTest
    public void test_headingWithAriaLabel() {
        performAriaTest("heading-with-aria-label.html");
    }

    @Test
    @SmallTest
    public void test_hiddenDescribedBy() {
        performAriaTest("hidden-described-by.html");
    }

    @Test
    @SmallTest
    public void test_hidden() {
        performAriaTest("hidden.html");
    }

    @Test
    @SmallTest
    public void test_hiddenLabelledBy() {
        performAriaTest("hidden-labelled-by.html");
    }

    @Test
    @SmallTest
    public void test_inputTextAriaPlaceholder() {
        performAriaTest("input-text-aria-placeholder.html");
    }

    @Test
    @SmallTest
    public void test_presentational() {
        performAriaTest("presentational.html");
    }

    @Test
    @SmallTest
    public void test_supplementalDescriptionAnnotate() {
        performAriaTest("supplemental-description-annotate.html");
    }

    @Test
    @SmallTest
    public void test_supplementalDescriptionButtonLabel() {
        performAriaTest("supplemental-description-button-label.html");
    }

    @Test
    @SmallTest
    public void test_supplementalDescriptionImageButton() {
        performAriaTest("supplemental-description-image-button.html");
    }

    @Test
    @SmallTest
    public void test_supplementalDescriptionLinks() {
        performAriaTest("supplemental-description-links.html");
    }

    @Test
    @SmallTest
    public void test_supplementalDescriptionNav() {
        performAriaTest("supplemental-description-nav.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_supplementalDescriptionRegion() {
        performAriaTest("supplemental-description-region.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_supplementalDescriptionRegion_newClass() {
        performAriaTest(
                "supplemental-description-region.html",
                "supplemental-description-region-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_supplementalDescriptionSelect() {
        performAriaTest("supplemental-description-select.html");
    }

    @Test
    @SmallTest
    public void test_toggleButtonExpandCollapse() {
        performAriaTest("toggle-button-expand-collapse.html");
    }

    // ------------------ ARIA PATTERNS TESTS ------------------ //

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_ariaAccordion() {
        performApgPatternTest("aria-accordion.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_ariaAccordion_newClass() {
        performApgPatternTest("aria-accordion.html", "aria-accordion-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_ariaAlertdialog() {
        performApgPatternTest("aria-alertdialog.html");
    }

    @Test
    @SmallTest
    public void test_ariaBreadcrumb() {
        performApgPatternTest("aria-breadcrumb.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_ariaCarouselButtons() {
        performApgPatternTest("aria-carousel-buttons.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_ariaCarouselButtons_newClass() {
        performApgPatternTest(
                "aria-carousel-buttons.html", "aria-carousel-buttons-new-class-feature");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_ariaCarouselTabs() {
        performApgPatternTest("aria-carousel-tabs.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_ariaCarouselTabs_newClass() {
        performApgPatternTest("aria-carousel-tabs.html", "aria-carousel-tabs-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_ariaListboxGrouped() {
        performApgPatternTest("aria-listbox-grouped.html");
    }

    @Test
    @SmallTest
    public void test_ariaQuantitySpinbutton() {
        performApgPatternTest("aria-quantity-spinbutton.html");
    }

    @Test
    @SmallTest
    public void test_ariaSliderColorViewer() {
        performApgPatternTest("aria-slider-color-viewer.html");
    }

    @Test
    @SmallTest
    public void test_ariaSliderMultithumb() {
        performApgPatternTest("aria-slider-multithumb.html");
    }

    @Test
    @SmallTest
    public void test_ariaSliderRating() {
        performApgPatternTest("aria-slider-rating.html");
    }

    @Test
    @SmallTest
    public void test_ariaSliderVertical() {
        performApgPatternTest("aria-slider-vertical.html");
    }

    @Test
    @SmallTest
    public void test_ariaTreeviewFileDirectoryComputedProperties() {
        performApgPatternTest("aria-treeview-file-directory-computed-properties.html");
    }

    @Test
    @SmallTest
    public void test_ariaTreeviewFileDirectoryDeclaredProperties() {
        performApgPatternTest("aria-treeview-file-directory-declared-properties.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_ariaApgPatternThirdPartyAccordion() {
        performApgPatternThirdPartyTest("accordion/examples/accordion.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_ariaApgPatternThirdPartyAccordion_newClass() {
        performApgPatternThirdPartyTest(
                "accordion/examples/accordion.html", "accordion-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyAdvancedDataGrid() {
        performApgPatternThirdPartyTest("grid/examples/advanced-data-grid.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyAlert() {
        performApgPatternThirdPartyTest("alert/examples/alert.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyAlertdialog() {
        performApgPatternThirdPartyTest("alertdialog/examples/alertdialog.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyBreadcrumb() {
        performApgPatternThirdPartyTest("breadcrumb/examples/breadcrumb.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyButton() {
        performApgPatternThirdPartyTest("button/examples/button.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyButtonIdl() {
        performApgPatternThirdPartyTest("button/examples/button_idl.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_ariaApgPatternThirdPartyCarousel1PrevNext() {
        performApgPatternThirdPartyTest("carousel/examples/carousel-1-prev-next.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_ariaApgPatternThirdPartyCarousel1PrevNext_newClass() {
        performApgPatternThirdPartyTest(
                "carousel/examples/carousel-1-prev-next.html",
                "carousel-1-prev-next-new-class-feature");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_ariaApgPatternThirdPartyCarousel2Tablist() {
        performApgPatternThirdPartyTest("carousel/examples/carousel-2-tablist.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_ariaApgPatternThirdPartyCarousel2Tablist_newClass() {
        performApgPatternThirdPartyTest(
                "carousel/examples/carousel-2-tablist.html",
                "carousel-2-tablist-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyCheckbox() {
        performApgPatternThirdPartyTest("checkbox/examples/checkbox.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyCheckboxMixed() {
        performApgPatternThirdPartyTest("checkbox/examples/checkbox-mixed.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyComboboxAutocompleteBoth() {
        performApgPatternThirdPartyTest("combobox/examples/combobox-autocomplete-both.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyComboboxAutocompleteList() {
        performApgPatternThirdPartyTest("combobox/examples/combobox-autocomplete-list.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyComboboxAutocompleteNone() {
        performApgPatternThirdPartyTest("combobox/examples/combobox-autocomplete-none.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyComboboxDatepicker() {
        performApgPatternThirdPartyTest("combobox/examples/combobox-datepicker.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyComboboxSelectOnly() {
        performApgPatternThirdPartyTest("combobox/examples/combobox-select-only.html");
    }

    @Test
    @SmallTest
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.BAKLAVA,
            message = "https://crbug.com/579553983")
    public void test_ariaApgPatternThirdPartyDataGrids() {
        performApgPatternThirdPartyTest("grid/examples/data-grids.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyDatepickerDialog() {
        performApgPatternThirdPartyTest("dialog-modal/examples/datepicker-dialog.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyDatepickerSpinbuttons() {
        performApgPatternThirdPartyTest("spinbutton/examples/datepicker-spinbuttons.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyDialog() {
        performApgPatternThirdPartyTest("dialog-modal/examples/dialog.html");
    }

    @Test
    @SmallTest
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    public void test_ariaApgPatternThirdPartyDisclosureCard() {
        performApgPatternThirdPartyTest("disclosure/examples/disclosure-card.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    public void test_ariaApgPatternThirdPartyDisclosureCard_newClass() {
        performApgPatternThirdPartyTest(
                "disclosure/examples/disclosure-card.html", "disclosure-card-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyDisclosureFaq() {
        performApgPatternThirdPartyTest("disclosure/examples/disclosure-faq.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyDisclosureImageDescription() {
        performApgPatternThirdPartyTest("disclosure/examples/disclosure-image-description.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_ariaApgPatternThirdPartyDisclosureNavigation() {
        performApgPatternThirdPartyTest("disclosure/examples/disclosure-navigation.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_ariaApgPatternThirdPartyDisclosureNavigation_newClass() {
        performApgPatternThirdPartyTest(
                "disclosure/examples/disclosure-navigation.html",
                "disclosure-navigation-new-class-feature");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_ariaApgPatternThirdPartyDisclosureNavigationHybrid() {
        performApgPatternThirdPartyTest("disclosure/examples/disclosure-navigation-hybrid.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_ariaApgPatternThirdPartyDisclosureNavigationHybrid_newClass() {
        performApgPatternThirdPartyTest(
                "disclosure/examples/disclosure-navigation-hybrid.html",
                "disclosure-navigation-hybrid-new-class-feature");
    }

    // TODO(crbug.com/545647752): disabled due to flakiness
    @Test
    @SmallTest
    @DisabledTest(message = "b/545647752")
    public void test_ariaApgPatternThirdPartyFeed() {
        performApgPatternThirdPartyTest("feed/examples/feed.html");
    }

    // TODO(crbug.com/545647752): disabled due to flakiness
    @Test
    @SmallTest
    @DisabledTest(message = "b/545647752")
    public void test_ariaApgPatternThirdPartyFeedDisplay() {
        performApgPatternThirdPartyTest("feed/examples/feed-display.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyGridCombo() {
        performApgPatternThirdPartyTest("combobox/examples/grid-combo.html");
    }

    // TODO(crbug.com/545647752): disabled due to flakiness
    @Test
    @SmallTest
    @DisabledTest(message = "b/545647752")
    public void test_ariaApgPatternThirdPartyLayoutGrids() {
        performApgPatternThirdPartyTest("grid/examples/layout-grids.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyLink() {
        performApgPatternThirdPartyTest("link/examples/link.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyListboxCollapsible() {
        performApgPatternThirdPartyTest("listbox/examples/listbox-collapsible.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyListboxGrouped() {
        performApgPatternThirdPartyTest("listbox/examples/listbox-grouped.html");
    }

    // TODO(crbug.com/545647752): disabled due to flakiness
    @Test
    @SmallTest
    @DisabledTest(message = "b/545647752")
    public void test_ariaApgPatternThirdPartyListboxRearrangeable() {
        performApgPatternThirdPartyTest("listbox/examples/listbox-rearrangeable.html");
    }

    // TODO(crbug.com/545647752): disabled due to flakiness
    @Test
    @SmallTest
    @DisabledTest(message = "b/545647752")
    public void test_ariaApgPatternThirdPartyListboxScrollable() {
        performApgPatternThirdPartyTest("listbox/examples/listbox-scrollable.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyMenuButtonActions() {
        performApgPatternThirdPartyTest("menu-button/examples/menu-button-actions.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyMenuButtonActionsActiveDescendant() {
        performApgPatternThirdPartyTest(
                "menu-button/examples/menu-button-actions-active-descendant.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyMenuButtonLinks() {
        performApgPatternThirdPartyTest("menu-button/examples/menu-button-links.html");
    }

    // TODO(crbug.com/545647752): disabled due to flakiness
    @Test
    @SmallTest
    @DisabledTest(message = "b/545647752")
    public void test_ariaApgPatternThirdPartyMenubarEditor() {
        performApgPatternThirdPartyTest("menubar/examples/menubar-editor.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_ariaApgPatternThirdPartyMenubarNavigation() {
        performApgPatternThirdPartyTest("menubar/examples/menubar-navigation.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_ariaApgPatternThirdPartyMenubarNavigation_newClass() {
        performApgPatternThirdPartyTest(
                "menubar/examples/menubar-navigation.html", "menubar-navigation-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyMeter() {
        performApgPatternThirdPartyTest("meter/examples/meter.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyQuantitySpinbutton() {
        performApgPatternThirdPartyTest("spinbutton/examples/quantity-spinbutton.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyRadio() {
        performApgPatternThirdPartyTest("radio/examples/radio.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyRadioActivedescendant() {
        performApgPatternThirdPartyTest("radio/examples/radio-activedescendant.html");
    }

    // TODO(crbug.com/545647752): disabled due to flakiness
    @Test
    @SmallTest
    @DisabledTest(message = "b/545647752")
    public void test_ariaApgPatternThirdPartyRadioRating() {
        performApgPatternThirdPartyTest("radio/examples/radio-rating.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartySliderColorViewer() {
        performApgPatternThirdPartyTest("slider/examples/slider-color-viewer.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartySliderMultithumb() {
        performApgPatternThirdPartyTest("slider-multithumb/examples/slider-multithumb.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartySliderRating() {
        performApgPatternThirdPartyTest("slider/examples/slider-rating.html");
    }

    // TODO(crbug.com/545647752): disabled due to flakiness
    @Test
    @SmallTest
    @DisabledTest(message = "b/545647752")
    public void test_ariaApgPatternThirdPartySliderSeek() {
        performApgPatternThirdPartyTest("slider/examples/slider-seek.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartySliderTemperature() {
        performApgPatternThirdPartyTest("slider/examples/slider-temperature.html");
    }

    @Test
    @SmallTest
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.BAKLAVA,
            message = "https://crbug.com/579553983")
    public void test_ariaApgPatternThirdPartySortableTable() {
        performApgPatternThirdPartyTest("table/examples/sortable-table.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartySwitch() {
        performApgPatternThirdPartyTest("switch/examples/switch.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartySwitchButton() {
        performApgPatternThirdPartyTest("switch/examples/switch-button.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartySwitchCheckbox() {
        performApgPatternThirdPartyTest("switch/examples/switch-checkbox.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyTable() {
        performApgPatternThirdPartyTest("table/examples/table.html");
    }

    // TODO(crbug.com/545647752): disabled due to flakiness
    @Test
    @SmallTest
    @DisabledTest(message = "b/545647752")
    public void test_ariaApgPatternThirdPartyTabsActions() {
        performApgPatternThirdPartyTest("tabs/examples/tabs-actions.html");
    }

    // TODO(crbug.com/545647752): disabled due to flakiness
    @Test
    @SmallTest
    @DisabledTest(message = "b/545647752")
    public void test_ariaApgPatternThirdPartyTabsAutomatic() {
        performApgPatternThirdPartyTest("tabs/examples/tabs-automatic.html");
    }

    // TODO(crbug.com/545647752): disabled due to flakiness
    @Test
    @SmallTest
    @DisabledTest(message = "b/545647752")
    public void test_ariaApgPatternThirdPartyTabsManual() {
        performApgPatternThirdPartyTest("tabs/examples/tabs-manual.html");
    }

    // TODO(crbug.com/545647752): disabled due to flakiness
    @Test
    @SmallTest
    @DisabledTest(message = "b/545647752")
    public void test_ariaApgPatternThirdPartyToolbar() {
        performApgPatternThirdPartyTest("toolbar/examples/toolbar.html");
    }

    // TODO(crbug.com/545647752): disabled due to flakiness
    @Test
    @SmallTest
    @DisabledTest(message = "b/545647752")
    public void test_ariaApgPatternThirdPartyTreegrid1() {
        performApgPatternThirdPartyTest("treegrid/examples/treegrid-1.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyTreeview1a() {
        performApgPatternThirdPartyTest("treeview/examples/treeview-1a.html");
    }

    @Test
    @SmallTest
    public void test_ariaApgPatternThirdPartyTreeview1b() {
        performApgPatternThirdPartyTest("treeview/examples/treeview-1b.html");
    }

    // TODO(crbug.com/545647752): disabled due to flakiness
    @Test
    @SmallTest
    @DisabledTest(message = "b/545647752")
    public void test_ariaApgPatternThirdPartyTreeviewNavigation() {
        performApgPatternThirdPartyTest("treeview/examples/treeview-navigation.html");
    }

    // ------------------ CSS TESTS ------------------ //

    @Test
    @SmallTest
    public void test_altText() {
        performCssTest("alt-text.html");
    }

    @Test
    @SmallTest
    public void test_backgroundColorTransparent() {
        performCssTest("background-color-transparent.html");
    }

    @Test
    @SmallTest
    public void test_beforeAfterCode() {
        performCssTest("before-after-code.html");
    }

    @Test
    @SmallTest
    public void test_color() {
        performCssTest("color.html");
    }

    @Test
    @SmallTest
    public void test_domElementCssAlternativeText() {
        performCssTest("dom-element-css-alternative-text.html");
    }

    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/434253831")
    public void test_fontSize() {
        performCssTest("font-size.html");
    }

    @Test
    @SmallTest
    public void test_fontStyle() {
        performCssTest("font-style.html");
    }

    @Test
    @SmallTest
    public void test_language() {
        performCssTest("language.html");
    }

    @Test
    @SmallTest
    public void test_listMarkerStylesCustom() {
        performCssTest("list-marker-styles-custom.html");
    }

    @Test
    @SmallTest
    public void test_pseudoElementAlternativeText() {
        performCssTest("pseudo-element-alternative-text.html");
    }

    @Test
    @SmallTest
    public void test_pseudoElementPositioned() {
        performCssTest("pseudo-element-positioned.html");
    }

    @Test
    @SmallTest
    public void test_pseudoElements() {
        performCssTest("pseudo-elements.html");
    }

    // ------------------ HTML TESTS ------------------ //

    @Test
    @SmallTest
    public void test_aNameCalc() {
        performHtmlTest("a-name-calc.html");
    }

    @Test
    @SmallTest
    public void test_aEmptyPlaceholder() {
        performHtmlTest("a-empty-placeholder.html");
    }

    @Test
    @SmallTest
    public void test_aName() {
        performHtmlTest("a-name.html");
    }

    @Test
    @SmallTest
    public void test_aNestedStructure() {
        performHtmlTest("a-nested-structure.html");
    }

    @Test
    @SmallTest
    public void test_aNoText() {
        performHtmlTest("a-no-text.html");
    }

    @Test
    @SmallTest
    public void test_aWithImg() {
        performHtmlTest("a-with-img.html");
    }

    @Test
    @SmallTest
    public void test_a() {
        performHtmlTest("a.html");
    }

    @Test
    @SmallTest
    public void test_abbr() {
        performHtmlTest("abbr.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_accordion() {
        performHtmlTest("accordion.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_accordion_newClass() {
        performHtmlTest("accordion.html", "accordion-new-class-feature");
    }

    @Test
    @SmallTest
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES)
    public void test_actionVerbs() {
        performHtmlTest("action-verbs.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES)
    public void test_actionVerbs_newClass() {
        performHtmlTest("action-verbs.html", "action-verbs-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_actions() {
        performHtmlTest("actions.html");
    }

    @Test
    @SmallTest
    public void test_address() {
        performHtmlTest("address.html");
    }

    @Test
    @SmallTest
    public void test_area() {
        performHtmlTest("area.html");
    }

    @Test
    @SmallTest
    public void test_article() {
        performHtmlTest("article.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_aside() {
        performHtmlTest("aside.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_aside_newClass() {
        performHtmlTest("aside.html", "aside-new-class-feature");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_aside_inside_other_section() {
        performHtmlTest("aside-inside-other-section.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_aside_inside_other_section_newClass() {
        performHtmlTest(
                "aside-inside-other-section.html", "aside-inside-other-section-new-class-feature");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_aside_inside_section_role_generic() {
        performHtmlTest("aside-inside-section-role-generic.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_aside_inside_section_role_generic_newClass() {
        performHtmlTest(
                "aside-inside-section-role-generic.html",
                "aside-inside-section-role-generic-new-class-feature");
    }

    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/595570415")
    public void test_audio() {
        performHtmlTest("audio.html");
    }

    @Test
    @SmallTest
    public void test_b() {
        performHtmlTest("b.html");
    }

    @Test
    @SmallTest
    public void test_bdo() {
        performHtmlTest("bdo.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_TEXT_FORMATTING_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_TEXT_FORMATTING_ROLE_DESCRIPTIONS
    })
    public void test_blockquoteLevels() {
        performHtmlTest("blockquote-levels.html");
    }

    @Test
    @SmallTest
    @EnableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_TEXT_FORMATTING_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_TEXT_FORMATTING_ROLE_DESCRIPTIONS
    })
    public void test_blockquoteLevels_newClass() {
        performHtmlTest("blockquote-levels.html", "blockquote-levels-new-class-feature");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_TEXT_FORMATTING_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_TEXT_FORMATTING_ROLE_DESCRIPTIONS
    })
    public void test_blockquote() {
        performHtmlTest("blockquote.html");
    }

    @Test
    @SmallTest
    @EnableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_TEXT_FORMATTING_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_TEXT_FORMATTING_ROLE_DESCRIPTIONS
    })
    public void test_blockquote_newClass() {
        performHtmlTest("blockquote.html", "blockquote-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_body() {
        performHtmlTest("body.html");
    }

    @Test
    @SmallTest
    public void test_br() {
        performHtmlTest("br.html");
    }

    @Test
    @SmallTest
    public void test_buttonNameCalc() {
        performHtmlTest("button-name-calc.html");
    }

    @Test
    @SmallTest
    public void test_buttonWithListboxPopup() {
        performHtmlTest("button-with-listbox-popup.html");
    }

    @Test
    @SmallTest
    public void test_button() {
        performHtmlTest("button.html");
    }

    @Test
    @SmallTest
    @CommandLineFlags.Add({"enable-blink-features=CanvasDrawElement"})
    public void test_canvasComplexFallback() {
        performHtmlTest("canvas-complex-fallback.html");
    }

    @Test
    @SmallTest
    @CommandLineFlags.Add({"enable-blink-features=CanvasDrawElement"})
    public void test_canvasInteractiveFallback() {
        performHtmlTest("canvas-interactive-fallback.html");
    }

    @Test
    @SmallTest
    @CommandLineFlags.Add({"enable-blink-features=CanvasDrawElement"})
    public void test_canvasFallback() {
        performHtmlTest("canvas-fallback.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_CANVAS)
    @CommandLineFlags.Add({"enable-blink-features=CanvasDrawElement"})
    public void test_canvas() {
        performHtmlTest("canvas.html");
    }

    @Test
    @SmallTest
    public void test_caption() {
        performHtmlTest("caption.html");
    }

    @Test
    @SmallTest
    @CommandLineFlags.Add({"enable-experimental-web-platform-features"})
    public void test_carouselNoTabs() {
        performCssTest("carousel-no-tabs.html");
    }

    @Test
    @SmallTest
    @CommandLineFlags.Add({"enable-experimental-web-platform-features"})
    public void test_carouselWithTabs() {
        performCssTest("carousel-with-tabs.html");
    }

    @Test
    @SmallTest
    @CommandLineFlags.Add({"enable-experimental-web-platform-features"})
    public void test_carouselWithLinks() {
        performCssTest("carousel-with-links.html");
    }

    @Test
    @SmallTest
    public void test_characterLocations() {
        performHtmlTest("character-locations.html");
    }

    @Test
    @SmallTest
    public void test_checkboxNameCalc() {
        performHtmlTest("checkbox-name-calc.html");
    }

    @Test
    @SmallTest
    public void test_cite() {
        performHtmlTest("cite.html");
    }

    @Test
    @SmallTest
    public void test_clickableAncestor() {
        performHtmlTest("clickable-ancestor.html");
    }

    @Test
    @SmallTest
    public void test_clickableScore() {
        performHtmlTest("clickable-score.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_TEXT_FORMATTING_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_TEXT_FORMATTING_ROLE_DESCRIPTIONS
    })
    public void test_code() {
        performHtmlTest("code.html");
    }

    @Test
    @SmallTest
    @EnableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_TEXT_FORMATTING_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_TEXT_FORMATTING_ROLE_DESCRIPTIONS
    })
    public void test_code_newClass() {
        performHtmlTest("code.html", "code-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_col() {
        performHtmlTest("col.html");
    }

    @Test
    @SmallTest
    public void test_colgroup() {
        performHtmlTest("colgroup.html");
    }

    @Test
    @SmallTest
    public void test_comboboxItemVisibility() {
        performHtmlTest("combobox-item-visibility.html");
    }

    @Test
    @SmallTest
    public void test_comboboxWithRedundantAriaRole() {
        performHtmlTest("combobox-with-redundant-aria-role.html");
    }

    @Test
    @SmallTest
    public void test_comboboxOptgroup() {
        performHtmlTest("combobox-optgroup.html");
    }

    @Test
    @SmallTest
    @CommandLineFlags.Add({"enable-experimental-web-platform-features"})
    @DisabledTest(message = "https://crbug.com/598703829")
    public void test_commandforPopoverMenus() {
        performHtmlTest("commandfor-api-popover-menus.html");
    }

    @Test
    @SmallTest
    public void test_containerWithGenericDescendantsAndName() {
        performHtmlTest("container-with-generic-descendants-and-name.html");
    }

    @Test
    @SmallTest
    @DisableFeatures(ContentInternalFeatures.ACCESSIBILITY_EXPOSE_NON_ATOMIC_TEXT_FIELD_CHILDREN)
    public void test_contenteditableDescendants_ExposeNonAtomicTextFieldChildrenFeatureDisabled() {
        performHtmlTest("contenteditable-descendants.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(ContentInternalFeatures.ACCESSIBILITY_EXPOSE_NON_ATOMIC_TEXT_FIELD_CHILDREN)
    public void test_contenteditableDescendants_ExposeNonAtomicTextFieldChildrenFeatureEnabled() {
        performHtmlTest(
                "contenteditable-descendants.html",
                "contenteditable-descendants-expose-non-atomic-text-field-children-feature");
    }

    @Test
    @SmallTest
    public void test_contenteditableWithEmbeddedContenteditables() {
        performHtmlTest("contenteditable-with-embedded-contenteditables.html");
    }

    @Test
    @SmallTest
    @DisableFeatures(ContentInternalFeatures.ACCESSIBILITY_EXPOSE_NON_ATOMIC_TEXT_FIELD_CHILDREN)
    public void
            test_contenteditableWithNoDescendants_ExposeNonAtomicTextFieldChildrenFeatureDisabled() {
        performHtmlTest("contenteditable-with-no-descendants.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(ContentInternalFeatures.ACCESSIBILITY_EXPOSE_NON_ATOMIC_TEXT_FIELD_CHILDREN)
    public void
            test_contenteditableWithNoDescendants_ExposeNonAtomicTextFieldChildrenFeatureEnabled() {
        performHtmlTest("contenteditable-with-no-descendants.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(ContentInternalFeatures.ACCESSIBILITY_EXPOSE_NON_ATOMIC_TEXT_FIELD_CHILDREN)
    public void test_contenteditableMultiNode() {
        performHtmlTest("contenteditable-multi-node.html");
    }

    @Test
    @SmallTest
    @EnableFeatures({ContentInternalFeatures.ACCESSIBILITY_EXPOSE_NON_ATOMIC_TEXT_FIELD_CHILDREN})
    public void test_selectionInContenteditable() {
        performHtmlTest("selection-in-contenteditable.html");
    }

    @Test
    @SmallTest
    public void test_continuations() {
        performHtmlTest("continuations.html");
    }

    @Test
    @SmallTest
    public void test_customSelect() {
        performHtmlTest("custom-select.html");
    }

    @Test
    @SmallTest
    public void test_customSelectOpen() {
        performHtmlTest("custom-select-open.html");
    }

    @Test
    @SmallTest
    public void test_customSelectLabelElement() {
        performHtmlTest("custom-select-label-element.html");
    }

    @Test
    @SmallTest
    public void test_customSelectMixedOptions() {
        performHtmlTest("custom-select-mixed-options.html");
    }

    @Test
    @SmallTest
    public void test_customSelectSimple() {
        performHtmlTest("custom-select-simple.html");
    }

    @Test
    @SmallTest
    public void test_customSelectSimpleOpen() {
        performHtmlTest("custom-select-simple-open.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_DOCUMENT_STRUCTURE_ROLE_DESCRIPTIONS
    })
    public void test_dd() {
        performHtmlTest("dd.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES)
    @DisableFeatures(
            AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_DOCUMENT_STRUCTURE_ROLE_DESCRIPTIONS)
    public void test_dd_newClass() {
        performHtmlTest("dd.html", "dd-new-class-feature");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_EDITORIAL_ANNOTATIONS_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_EDITORIAL_ANNOTATIONS_ROLE_DESCRIPTIONS
    })
    public void test_del() {
        performHtmlTest("del.html");
    }

    @Test
    @SmallTest
    @EnableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_EDITORIAL_ANNOTATIONS_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_EDITORIAL_ANNOTATIONS_ROLE_DESCRIPTIONS
    })
    public void test_del_newClass() {
        performHtmlTest("del.html", "del-new-class-feature");
    }

    @Test
    @SmallTest
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES)
    public void test_details() {
        performHtmlTest("details.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES)
    public void test_details_newClass() {
        performHtmlTest("details.html", "details-new-class-feature");
    }

    @Test
    @SmallTest
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES)
    public void test_details_name() {
        performHtmlTest("details-name.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES)
    public void test_details_name_newClass() {
        performHtmlTest("details-name.html", "details-name-new-class-feature");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_DOCUMENT_STRUCTURE_ROLE_DESCRIPTIONS
    })
    public void test_dfn() {
        performHtmlTest("dfn.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES)
    @DisableFeatures(
            AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_DOCUMENT_STRUCTURE_ROLE_DESCRIPTIONS)
    public void test_dfn_newClass() {
        performHtmlTest("dfn.html", "dfn-new-class-feature");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_DOCUMENT_STRUCTURE_ROLE_DESCRIPTIONS
    })
    public void test_dfnAndAbbr() {
        performHtmlTest("dfn-and-abbr.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES)
    @DisableFeatures(
            AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_DOCUMENT_STRUCTURE_ROLE_DESCRIPTIONS)
    public void test_dfnAndAbbr_newClass() {
        performHtmlTest("dfn-and-abbr.html", "dfn-and-abbr-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_dialog() {
        performHtmlTest("dialog.html");
    }

    @Test
    @SmallTest
    public void test_disabled() {
        performHtmlTest("disabled.html");
    }

    @Test
    @SmallTest
    public void test_div() {
        performHtmlTest("div.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_DOCUMENT_STRUCTURE_ROLE_DESCRIPTIONS
    })
    public void test_dl() {
        performHtmlTest("dl.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES)
    @DisableFeatures(
            AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_DOCUMENT_STRUCTURE_ROLE_DESCRIPTIONS)
    public void test_dl_newClass() {
        performHtmlTest("dl.html", "dl-new-class-feature");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_DOCUMENT_STRUCTURE_ROLE_DESCRIPTIONS
    })
    public void test_dt() {
        performHtmlTest("dt.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES)
    @DisableFeatures(
            AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_DOCUMENT_STRUCTURE_ROLE_DESCRIPTIONS)
    public void test_dt_newClass() {
        performHtmlTest("dt.html", "dt-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_elementClassIdAttr() {
        performHtmlTest("element-class-id-attr.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_TEXT_FORMATTING_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_TEXT_FORMATTING_ROLE_DESCRIPTIONS
    })
    public void test_em() {
        performHtmlTest("em.html");
    }

    @Test
    @SmallTest
    @EnableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_TEXT_FORMATTING_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_TEXT_FORMATTING_ROLE_DESCRIPTIONS
    })
    public void test_em_newClass() {
        performHtmlTest("em.html", "em-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_embed() {
        performHtmlTest("embed.html");
    }

    @Test
    @SmallTest
    public void test_fieldset() {
        performHtmlTest("fieldset.html");
    }

    @Test
    @SmallTest
    public void test_figcaption() {
        performHtmlTest("figcaption.html");
    }

    @Test
    @SmallTest
    public void test_figure() {
        performHtmlTest("figure.html");
    }

    @Test
    @SmallTest
    public void test_fixedWidthText() {
        performHtmlTest("fixed-width-text.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_footerInsideOtherSection() {
        performHtmlTest("footer-inside-other-section.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_footerInsideOtherSection_newClass() {
        performHtmlTest(
                "footer-inside-other-section.html",
                "footer-inside-other-section-new-class-feature");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_footer() {
        performHtmlTest("footer.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_footer_newClass() {
        performHtmlTest("footer.html", "footer-new-class-feature");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_form() {
        performHtmlTest("form.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_form_newClass() {
        performHtmlTest("form.html", "form-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_frameset() {
        performHtmlIframeTest("frameset.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_headerInsideOtherSection() {
        performHtmlTest("header-inside-other-section.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_headerInsideOtherSection_newClass() {
        performHtmlTest(
                "header-inside-other-section.html",
                "header-inside-other-section-new-class-feature");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_header() {
        performHtmlTest("header.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_header_newClass() {
        performHtmlTest("header.html", "header-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_headingWithHeadingOffset() {
        performHtmlTest("heading-with-headingoffset.html");
    }

    @Test
    @SmallTest
    public void test_headingWithHeadingOffsetDialog() {
        performHtmlTest("heading-with-headingoffset-dialog.html");
    }

    @Test
    @SmallTest
    public void test_headingWithTabindex() {
        performHtmlTest("heading-with-tabIndex.html");
    }

    @Test
    @SmallTest
    public void test_heading() {
        performHtmlTest("heading.html");
    }

    @Test
    @SmallTest
    public void test_hr() {
        performHtmlTest("hr.html");
    }

    @Test
    @SmallTest
    public void test_html() {
        performHtmlTest("html.html");
    }

    @Test
    @SmallTest
    public void test_htmlVsAriaAttributes() {
        performHtmlTest("html-vs-aria-attributes.html");
    }

    @Test
    @SmallTest
    public void test_htmlAttributesAndTagNames() {
        performHtmlTest("html-attributes-and-tag-names.html");
    }

    @Test
    @SmallTest
    public void test_i() {
        performHtmlTest("i.html");
    }

    @Test
    @SmallTest
    public void test_id() {
        performHtmlTest("id.html");
    }

    @Test
    @SmallTest
    public void test_iframeAriaHidden() {
        performHtmlIframeTest("iframe-aria-hidden.html");
    }

    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/1286036")
    public void test_iframeCoordinatesCrossProcess() {
        performHtmlIframeTest("iframe-coordinates-cross-process.html");
    }

    @Test
    @SmallTest
    public void test_iframeCrossProcess() {
        performHtmlIframeTest("iframe-cross-process.html");
    }

    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/1379850")
    public void test_iframeEmptyPositioned() {
        performHtmlIframeTest("iframe-empty-positioned.html");
    }

    @Test
    @SmallTest
    public void test_iframeFocus() {
        performHtmlIframeTest("iframe-focus.html");
    }

    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/1286036")
    public void test_iframePresentational() {
        performHtmlIframeTest("iframe-presentational.html");
    }

    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/1286036")
    public void test_iframeTransform() {
        performHtmlIframeTest("iframe-transform.html");
    }

    @Test
    @SmallTest
    public void test_iframeTraversal() {
        performHtmlIframeTest("iframe-traversal.html");
    }

    @Test
    @SmallTest
    public void test_iframe() {
        performHtmlIframeTest("iframe.html");
    }

    @Test
    @SmallTest
    public void test_ignoredSelection() {
        performHtmlTest("ignored-selection.html");
    }

    @Test
    @SmallTest
    public void test_imgEmptyAlt() {
        performHtmlTest("img-empty-alt.html");
    }

    @Test
    @SmallTest
    public void test_imgLinkEmptyAlt() {
        performHtmlTest("img-link-empty-alt.html");
    }

    @Test
    @SmallTest
    public void test_img() {
        performHtmlTest("img.html");
    }

    @Test
    @SmallTest
    public void test_inPageLinks() {
        performHtmlTest("in-page-links.html");
    }

    @Test
    @SmallTest
    public void test_inputButton() {
        performHtmlTest("input-button.html");
    }

    @Test
    @SmallTest
    public void test_inputCheckboxLabel() {
        performHtmlTest("input-checkbox-label.html");
    }

    @Test
    @SmallTest
    public void test_inputColorWithPopupOpen() {
        performHtmlTest("input-color-with-popup-open.html");
    }

    @Test
    @SmallTest
    public void test_inputColor() {
        performHtmlTest("input-color.html");
    }

    @Test
    @SmallTest
    public void test_inputDateWithPopupOpenMultipleForWin() {
        performHtmlTest("input-date-with-popup-open-multiple-for-win.html");
    }

    @Test
    @SmallTest
    public void test_inputDateWithPopupOpenMultiple() {
        performHtmlTest("input-date-with-popup-open-multiple.html");
    }

    @Test
    @SmallTest
    public void test_inputDateWithPopupOpen() {
        performHtmlTest("input-date-with-popup-open.html");
    }

    @Test
    @SmallTest
    public void test_inputDate() {
        performHtmlTest("input-date.html");
    }

    @Test
    @SmallTest
    public void test_inputDatetimeLocal() {
        performHtmlTest("input-datetime-local.html");
    }

    @Test
    @SmallTest
    public void test_inputDatetime() {
        performHtmlTest("input-datetime.html");
    }

    @Test
    @SmallTest
    public void test_inputEmail() {
        performHtmlTest("input-email.html");
    }

    @Test
    @SmallTest
    public void test_inputFile() {
        performHtmlTest("input-file.html");
    }

    @Test
    @SmallTest
    public void test_inputImage() {
        performHtmlTest("input-image.html");
    }

    @Test
    @SmallTest
    public void test_inputList() {
        performHtmlTest("input-list.html");
    }

    @Test
    @SmallTest
    public void test_inputMonth() {
        performHtmlTest("input-month.html");
    }

    @Test
    @SmallTest
    public void test_inputNumber() {
        performHtmlTest("input-number.html");
    }

    @Test
    @SmallTest
    public void test_inputPasswordObscured() {
        performHtmlTest("input-password-obscured.html");
    }

    @Test
    @SmallTest
    public void test_inputRadioCheckboxLabel() {
        performHtmlTest("input-radio-checkbox-label.html");
    }

    @Test
    @SmallTest
    public void test_inputRadioInMenu() {
        performHtmlTest("input-radio-in-menu.html");
    }

    @Test
    @SmallTest
    public void test_inputRadioSiblingWithSpan() {
        performHtmlTest("input-radio-sibling-with-span.html");
    }

    @Test
    @SmallTest
    public void test_inputRadio() {
        performHtmlTest("input-radio.html");
    }

    @Test
    @SmallTest
    public void test_inputRange() {
        performHtmlTest("input-range.html");
    }

    @Test
    @SmallTest
    public void test_progressBar() {
        performHtmlTest("progress-bar.html");
    }

    @Test
    @SmallTest
    public void test_inputReset() {
        performHtmlTest("input-reset.html");
    }

    @Test
    @SmallTest
    public void test_inputSearch() {
        performHtmlTest("input-search.html");
    }

    @Test
    @SmallTest
    public void test_inputSubmit() {
        performHtmlTest("input-submit.html");
    }

    @Test
    @SmallTest
    public void test_inputSuggestionsSourceElement() {
        performHtmlTest("input-suggestions-source-element.html");
    }

    @Test
    @SmallTest
    public void test_inputTel() {
        performHtmlTest("input-tel.html");
    }

    @Test
    @SmallTest
    public void test_inputTextNameCalc() {
        performHtmlTest("input-text-name-calc.html");
    }

    @Test
    @SmallTest
    public void test_inputTextRange() {
        performHtmlTest("input-text-range.html");
    }

    @Test
    @SmallTest
    public void test_inputTextReadOnly() {
        performHtmlTest("input-text-read-only.html");
    }

    @Test
    @SmallTest
    public void test_inputTextValue() {
        performHtmlTest("input-text-value.html");
    }

    @Test
    @SmallTest
    public void test_inputText() {
        performHtmlTest("input-text.html");
    }

    @Test
    @SmallTest
    public void test_inputTimeWithPopupOpen() {
        performHtmlTest("input-time-with-popup-open.html");
    }

    @Test
    @SmallTest
    public void test_inputTime() {
        performHtmlTest("input-time.html");
    }

    @Test
    @SmallTest
    public void test_inputTypesWithPlaceholder() {
        performHtmlTest("input-types-with-placeholder.html");
    }

    @Test
    @SmallTest
    public void test_inputTypesWithValueAndPlaceholder() {
        performHtmlTest("input-types-with-value-and-placeholder.html");
    }

    @Test
    @SmallTest
    public void test_inputTypesWithValue() {
        performHtmlTest("input-types-with-value.html");
    }

    @Test
    @SmallTest
    public void test_inputTypes() {
        performHtmlTest("input-types.html");
    }

    @Test
    @SmallTest
    public void test_inputUrl() {
        performHtmlTest("input-url.html");
    }

    @Test
    @SmallTest
    public void test_inputWeek() {
        performHtmlTest("input-week.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_EDITORIAL_ANNOTATIONS_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_EDITORIAL_ANNOTATIONS_ROLE_DESCRIPTIONS
    })
    public void test_ins() {
        performHtmlTest("ins.html");
    }

    @Test
    @SmallTest
    @EnableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_EDITORIAL_ANNOTATIONS_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_EDITORIAL_ANNOTATIONS_ROLE_DESCRIPTIONS
    })
    public void test_ins_newClass() {
        performHtmlTest("ins.html", "ins-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_interactiveControlsWithLabels() {
        performHtmlTest("interactive-controls-with-labels.html");
    }

    @Test
    @SmallTest
    public void test_interestForExpanded() {
        performHtmlTest("interest-for-expanded.html");
    }

    @Test
    @SmallTest
    public void test_isInteresting() {
        performHtmlTest("isInteresting.html");
    }

    @Test
    @SmallTest
    public void test_label() {
        performHtmlTest("label.html");
    }

    @Test
    @SmallTest
    public void test_labelWithSelectedOption() {
        performHtmlTest("label-with-selected-option.html");
    }

    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/1258230")
    public void test_landmark() {
        performHtmlTest("landmark.html");
    }

    @Test
    @SmallTest
    public void test_legend() {
        performHtmlTest("legend.html");
    }

    @Test
    @SmallTest
    public void test_li() {
        performHtmlTest("li.html");
    }

    @Test
    @SmallTest
    public void test_linkInsideHeading() {
        performHtmlTest("link-inside-heading.html");
    }

    @Test
    @SmallTest
    public void test_listItemAriaSetsizeUnknownFlattened() {
        performHtmlTest("list-item-aria-setsize-unknown-flattened.html");
    }

    @Test
    @SmallTest
    public void test_listItemAriaSetsizeUnknown() {
        performHtmlTest("list-item-aria-setsize-unknown.html");
    }

    @Test
    @SmallTest
    public void test_listMarkers() {
        performHtmlTest("list-markers.html");
    }

    @Test
    @SmallTest
    public void test_list() {
        performHtmlTest("list.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_main() {
        performHtmlTest("main.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_main_newClass() {
        performHtmlTest("main.html", "main-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_mapAnyContents() {
        performHtmlTest("map-any-contents.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_EDITORIAL_ANNOTATIONS_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_EDITORIAL_ANNOTATIONS_ROLE_DESCRIPTIONS
    })
    public void test_mark() {
        performHtmlTest("mark.html");
    }

    @Test
    @SmallTest
    @EnableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_EDITORIAL_ANNOTATIONS_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_EDITORIAL_ANNOTATIONS_ROLE_DESCRIPTIONS
    })
    public void test_mark_newClass() {
        performHtmlTest("mark.html", "mark-new-class-feature");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_ANDROID_MATH)
    public void test_math() {
        performHtmlTest("math.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_ANDROID_MATH)
    @MinAndroidSdkLevel(Build.VERSION_CODES.CINNAMON_BUN)
    public void test_mathIntent() {
        performMathmlTest("intent.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_ANDROID_MATH)
    public void test_mathAriaLabel() {
        performMathmlTest("aria-label.html");
    }

    @Test
    @SmallTest
    public void test_menu() {
        performHtmlTest("menu.html");
    }

    @Test
    @SmallTest
    @MinAndroidSdkLevel(Build.VERSION_CODES.BAKLAVA)
    @CommandLineFlags.Add({"enable-blink-features=MenuElements"})
    public void test_menulistInvokerHaspopup() {
        Assume.assumeTrue(
                "Requires Android 16 QPR2 (36.1) or higher",
                Build.VERSION.SDK_INT_FULL >= VERSION_CODES_FULL.BAKLAVA_1);
        performHtmlTest("menulist-invoker-haspopup.html");
    }

    @Test
    @SmallTest
    public void test_meter() {
        performHtmlTest("meter.html");
    }

    @Test
    @SmallTest
    public void test_multi_selectable() {
        performHtmlTest("multi-selectable.html");
    }

    @Test
    @SmallTest
    public void test_navigation() {
        performHtmlTest("navigation.html");
    }

    @Test
    @SmallTest
    public void test_nestedlist() {
        performHtmlTest("nestedlist.html");
    }

    @Test
    @SmallTest
    public void test_nonTextSelection() {
        performHtmlTest("non-text-selection.html");
    }

    @Test
    @SmallTest
    public void test_object() {
        performHtmlTest("object.html");
    }

    @Test
    @SmallTest
    public void test_offscreenIframeContent() {
        performHtmlTest("offscreen-iframe-content.html");
    }

    @Test
    @SmallTest
    public void test_offscreenIframe() {
        performHtmlIframeTest("offscreen-iframe.html");
    }

    @Test
    @SmallTest
    public void test_offscreenSelect() {
        performHtmlTest("offscreen-select.html");
    }

    @Test
    @SmallTest
    public void test_ol() {
        performHtmlTest("ol.html");
    }

    @Test
    @SmallTest
    public void test_optgroup() {
        performHtmlTest("optgroup.html");
    }

    @Test
    @SmallTest
    public void test_optgroupMenulist() {
        performHtmlTest("optgroup-menulist.html");
    }

    @Test
    @SmallTest
    public void test_optgroupCustomMenulist() {
        performHtmlTest("optgroup-custom-menulist.html");
    }

    @Test
    @SmallTest
    public void test_optionInDatalist() {
        performHtmlTest("option-in-datalist.html");
    }

    @Test
    @SmallTest
    public void test_output() {
        performHtmlTest("output.html");
    }

    @Test
    @SmallTest
    public void test_overflowActions() {
        performHtmlTest("overflow-actions.html");
    }

    @Test
    @SmallTest
    public void test_p() {
        performHtmlTest("p.html");
    }

    @Test
    @SmallTest
    public void test_param() {
        performHtmlTest("param.html");
    }

    @Test
    @SmallTest
    public void test_picture() {
        performHtmlTest("picture.html");
    }

    @Test
    @SmallTest
    public void testNameFromRelatedFieldset() {
        performHtmlTest("name-from-related-fieldset.html");
    }

    @Test
    @SmallTest
    public void testNameFromRelatedLabelable() {
        performHtmlTest("name-from-related-labelable.html");
    }

    @Test
    @SmallTest
    public void testNameFromRelatedSvg() {
        performHtmlTest("name-from-related-svg.html");
    }

    @Test
    @SmallTest
    public void testNameFromRelatedTitle() {
        performHtmlTest("name-from-related-title.html");
    }

    @Test
    @SmallTest
    public void test_nameFromPopovertargetAndInterestfor() {
        performHtmlTest("name-from-popovertarget-and-interestfor.html");
    }

    @Test
    @SmallTest
    public void test_pre() {
        performHtmlTest("pre.html");
    }

    @Test
    @SmallTest
    public void test_progress() {
        performHtmlTest("progress.html");
    }

    @Test
    @SmallTest
    public void test_q() {
        performHtmlTest("q.html");
    }

    @Test
    @SmallTest
    public void test_replacedNodeAcrossTrees() {
        performHtmlIframeTest("replaced-node-across-trees.html");
    }

    @Test
    @SmallTest
    public void test_ruby() {
        performHtmlTest("ruby.html");
    }

    @Test
    @SmallTest
    public void test_s() {
        performHtmlTest("s.html");
    }

    @Test
    @SmallTest
    public void test_samp() {
        performHtmlTest("samp.html");
    }

    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/434253831")
    public void test_scrollableOverflow() {
        performHtmlTest("scrollable-overflow.html");
    }

    @Test
    @SmallTest
    public void test_scrollableTextarea() {
        performHtmlTest("scrollable-textarea.html");
    }

    @Test
    @SmallTest
    public void test_scrollable() {
        performHtmlTest("scrollable.html");
    }

    @Test
    @SmallTest
    public void test_search() {
        performHtmlTest("search.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS
    })
    public void test_section() {
        performHtmlTest("section.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES)
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS)
    public void test_section_newClass() {
        performHtmlTest("section.html", "section-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_select() {
        performHtmlTest("select.html");
    }

    @Test
    @SmallTest
    public void test_selectInCanvas() {
        performHtmlTest("select-in-canvas.html");
    }

    @Test
    @SmallTest
    public void test_selectOpen() {
        performHtmlTest("select-open.html");
    }

    @Test
    @SmallTest
    public void test_selectionContainer() {
        performHtmlTest("selection-container.html");
    }

    @Test
    @SmallTest
    public void test_selectionOverEditableWithFocus() {
        performHtmlTest("selection-over-editable-with-focus.html");
    }

    @Test
    @SmallTest
    public void test_selectionOverEditableWithoutFocus() {
        performHtmlTest("selection-over-editable-without-focus.html");
    }

    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/1280713")
    public void test_selectmenu() {
        performHtmlTest("selectmenu.html");
    }

    @Test
    @SmallTest
    public void test_simple_spans() {
        performHtmlTest("simple_spans.html");
    }

    @Test
    @SmallTest
    public void test_small() {
        performHtmlTest("small.html");
    }

    @Test
    @SmallTest
    public void test_span() {
        performHtmlTest("span.html");
    }

    @Test
    @SmallTest
    public void test_spansSeparatedBySpace() {
        performHtmlTest("spans-separated-by-space.html");
    }

    @Test
    @SmallTest
    public void test_staticList() {
        performHtmlTest("static-list.html");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_TEXT_FORMATTING_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_TEXT_FORMATTING_ROLE_DESCRIPTIONS
    })
    public void test_strong() {
        performHtmlTest("strong.html");
    }

    @Test
    @SmallTest
    @EnableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_TEXT_FORMATTING_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_TEXT_FORMATTING_ROLE_DESCRIPTIONS
    })
    public void test_strong_newClass() {
        performHtmlTest("strong.html", "strong-new-class-feature");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_TEXT_FORMATTING_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_TEXT_FORMATTING_ROLE_DESCRIPTIONS
    })
    public void test_sub() {
        performHtmlTest("sub.html");
    }

    @Test
    @SmallTest
    @EnableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_TEXT_FORMATTING_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_TEXT_FORMATTING_ROLE_DESCRIPTIONS
    })
    public void test_sub_newClass() {
        performHtmlTest("sub.html", "sub-new-class-feature");
    }

    @Test
    @SmallTest
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES)
    public void test_summary() {
        performHtmlTest("summary.html");
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES)
    public void test_summary_newClass() {
        performHtmlTest("summary.html", "summary-new-class-feature");
    }

    @Test
    @SmallTest
    @DisableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_TEXT_FORMATTING_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_TEXT_FORMATTING_ROLE_DESCRIPTIONS
    })
    public void test_sup() {
        performHtmlTest("sup.html");
    }

    @Test
    @SmallTest
    @EnableFeatures({
        AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_TEXT_FORMATTING_CLASS_NAMES,
        AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_TEXT_FORMATTING_ROLE_DESCRIPTIONS
    })
    public void test_sup_newClass() {
        performHtmlTest("sup.html", "sup-new-class-feature");
    }

    @Test
    @SmallTest
    public void test_svgAsObjectSource() {
        performHtmlTest("svg-as-object-source.html");
    }

    @Test
    @SmallTest
    public void test_svgChildOfButton() {
        performHtmlTest("svg-child-of-button.html");
    }

    @Test
    @SmallTest
    public void test_svgChildOfSvg() {
        performHtmlTest("svg-child-of-svg.html");
    }

    @Test
    @SmallTest
    public void test_svgDescInGroup() {
        performHtmlTest("svg-desc-in-group.html");
    }

    @Test
    @SmallTest
    public void test_svgSymbolWithRole() {
        performHtmlTest("svg-symbol-with-role.html");
    }

    @Test
    @SmallTest
    public void test_svgTextAlternativeComputation() {
        performHtmlTest("svg-text-alternative-computation.html");
    }

    @Test
    @SmallTest
    public void test_svgWithClickableRect() {
        performHtmlTest("svg-with-clickable-rect.html");
    }

    @Test
    @SmallTest
    public void test_svgWithForeignObject() {
        performHtmlTest("svg-with-foreign-object.html");
    }

    @Test
    @SmallTest
    public void test_svgWithLinkToDocument() {
        performHtmlTest("svg-with-link-to-document.html");
    }

    @Test
    @SmallTest
    public void test_svgWithNonLinkAnchors() {
        performHtmlTest("svg-with-non-link-anchors.html");
    }

    @Test
    @SmallTest
    public void test_svg() {
        performHtmlTest("svg.html");
    }

    @Test
    @SmallTest
    public void test_tabindexExposeChildren() {
        performHtmlTest("tabindex-expose-children.html");
    }

    @Test
    @SmallTest
    public void test_tabindexWithLinkChildren() {
        performHtmlTest("tabindex-with-link-children.html");
    }

    @Test
    @SmallTest
    public void test_tableFocusableSections() {
        performHtmlTest("table-focusable-sections.html");
    }

    @Test
    @SmallTest
    public void test_tableLayout() {
        performHtmlTest("table-layout.html");
    }

    @Test
    @SmallTest
    public void test_tablePresentation() {
        performHtmlTest("table-presentation.html");
    }

    @Test
    @SmallTest
    public void test_tableSimple2() {
        performHtmlTest("table-simple-2.html");
    }

    @Test
    @SmallTest
    public void test_tableSimple() {
        performHtmlTest("table-simple.html");
    }

    @Test
    @SmallTest
    public void test_tableSpans() {
        performHtmlTest("table-spans.html");
    }

    @Test
    @SmallTest
    public void test_tableThColheader() {
        performHtmlTest("table-th-colheader.html");
    }

    @Test
    @SmallTest
    public void test_tableThRowheader() {
        performHtmlTest("table-th-rowheader.html");
    }

    @Test
    @SmallTest
    public void test_tableTheadTbodyTfoot() {
        performHtmlTest("table-thead-tbody-tfoot.html");
    }

    @Test
    @SmallTest
    public void test_tabPanel() {
        performHtmlTest("tab-panel.html");
    }

    @Test
    @SmallTest
    public void test_textAlign() {
        performHtmlTest("text-align.html");
    }

    @Test
    @SmallTest
    public void test_textColorsAndStyles() {
        performHtmlTest("text-colors-and-styles.html");
    }

    @Test
    @SmallTest
    public void test_textIndent() {
        performHtmlTest("text-indent.html");
    }

    @Test
    @SmallTest
    public void test_textareaReadOnly() {
        performHtmlTest("textarea-read-only.html");
    }

    @Test
    @SmallTest
    public void test_textarea() {
        performHtmlTest("textarea.html");
    }

    @Test
    @SmallTest
    public void test_time() {
        performHtmlTest("time.html");
    }

    @Test
    @SmallTest
    public void test_ulContenteditable() {
        performHtmlTest("ul-contenteditable.html");
    }

    @Test
    @SmallTest
    public void test_ul() {
        performHtmlTest("ul.html");
    }

    @Test
    @SmallTest
    public void test_var() {
        performHtmlTest("var.html");
    }

    @Test
    @SmallTest
    public void test_wbr() {
        performHtmlTest("wbr.html");
    }
}
