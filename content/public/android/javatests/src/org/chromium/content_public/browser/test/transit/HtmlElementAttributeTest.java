// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content_public.browser.test.transit;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import androidx.test.filters.MediumTest;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseJUnit4ClassRunner;
import org.chromium.base.test.transit.Condition;
import org.chromium.base.test.transit.ConditionStatus;
import org.chromium.base.test.transit.ConditionStatus.Status;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.UrlUtils;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.util.DOMUtils;
import org.chromium.content_shell_apk.ContentShellActivityTestRule;

/**
 * Instrumentation tests for {@link HtmlElement#attributeIs(String, String)}, {@link
 * HtmlConditions.StringPropertyCondition#forAttribute}, and {@link
 * DOMUtils#getNodeAttributeByJsOrNull}.
 */
@RunWith(BaseJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class HtmlElementAttributeTest {
    private static final String TEST_URL =
            UrlUtils.encodeHtmlDataUri(
                    "<html><body><div id=\"target\" data-state=\"ready\" data-empty=\"\""
                            + " data-a'b=\"single\" data-c\\d=\"slash\""
                            + " data-e\"f=\"double\"></div></body></html>");
    private static final String TARGET_JS = "document.querySelector('#target')";

    @Rule
    public ContentShellActivityTestRule mActivityTestRule = new ContentShellActivityTestRule();

    private WebContents mWebContents;
    private HtmlElement mTarget;

    @Before
    public void setUp() {
        mActivityTestRule.launchContentShellWithUrl(TEST_URL);
        mActivityTestRule.waitForActiveShellToBeDoneLoading();
        mWebContents = mActivityTestRule.getWebContents();
        mTarget = new HtmlElement(new HtmlElementSpec("#target"), () -> mWebContents);
    }

    @Test
    @MediumTest
    public void testMatchAndMismatch() throws Exception {
        assertEquals(
                "ready",
                DOMUtils.getNodeAttributeByJsOrNull(mWebContents, TARGET_JS, "data-state"));

        Condition match = mTarget.attributeIs("data-state", "ready");
        assertEquals(
                "DOM element with selector=\"#target\" has attribute \"data-state\" = \"ready\"",
                match.getDescription());
        assertTrue(match.check().isFulfilled());

        ConditionStatus mismatch = mTarget.attributeIs("data-state", "other").check();
        assertEquals(Status.NOT_FULFILLED, mismatch.getStatus());
        assertEquals("Expected: \"other\"; Actual: \"ready\"", mismatch.getMessage());
    }

    @Test
    @MediumTest
    public void testEmptyStringVsAbsentAndMissingElement() throws Exception {
        assertEquals(
                "", DOMUtils.getNodeAttributeByJsOrNull(mWebContents, TARGET_JS, "data-empty"));
        assertTrue(mTarget.attributeIs("data-empty", "").check().isFulfilled());

        ConditionStatus emptyMismatch = mTarget.attributeIs("data-empty", "nonempty").check();
        assertEquals(Status.NOT_FULFILLED, emptyMismatch.getStatus());
        assertEquals("Expected: \"nonempty\"; Actual: \"\"", emptyMismatch.getMessage());

        assertNull(DOMUtils.getNodeAttributeByJsOrNull(mWebContents, TARGET_JS, "data-missing"));
        ConditionStatus absent = mTarget.attributeIs("data-missing", "").check();
        assertEquals(Status.NOT_FULFILLED, absent.getStatus());
        assertEquals("Element not found or attribute data-missing is null", absent.getMessage());

        assertNull(
                DOMUtils.getNodeAttributeByJsOrNull(
                        mWebContents, "document.querySelector('#missing')", "data-state"));
        HtmlElement missing = new HtmlElement(new HtmlElementSpec("#missing"), () -> mWebContents);
        ConditionStatus missingStatus = missing.attributeIs("data-state", "ready").check();
        assertEquals(Status.NOT_FULFILLED, missingStatus.getStatus());
        assertEquals(
                "Element not found or attribute data-state is null", missingStatus.getMessage());
    }

    @Test
    @MediumTest
    public void testQuotedAndSpecialCharacterAttributeNames() throws Exception {
        // HTML5 tokenization keeps '\'', '\\', and '"' in attribute names, positively verifying
        // JSONObject.quote() escaping rather than conflating a JS syntax error with null.
        assertEquals(
                "single", DOMUtils.getNodeAttributeByJsOrNull(mWebContents, TARGET_JS, "data-a'b"));
        assertTrue(mTarget.attributeIs("data-a'b", "single").check().isFulfilled());

        assertEquals(
                "slash", DOMUtils.getNodeAttributeByJsOrNull(mWebContents, TARGET_JS, "data-c\\d"));
        assertTrue(mTarget.attributeIs("data-c\\d", "slash").check().isFulfilled());

        assertEquals(
                "double",
                DOMUtils.getNodeAttributeByJsOrNull(mWebContents, TARGET_JS, "data-e\"f"));
        assertTrue(mTarget.attributeIs("data-e\"f", "double").check().isFulfilled());

        // Unescaped single- or double-quote interpolation would break out and return "ready".
        String singleQuoteInjection = "data-state') || ('injected";
        assertNull(
                DOMUtils.getNodeAttributeByJsOrNull(mWebContents, TARGET_JS, singleQuoteInjection));
        assertEquals(
                Status.NOT_FULFILLED,
                mTarget.attributeIs(singleQuoteInjection, "ready").check().getStatus());

        String doubleQuoteInjection = "data-state\") || (\"injected";
        assertNull(
                DOMUtils.getNodeAttributeByJsOrNull(mWebContents, TARGET_JS, doubleQuoteInjection));
        assertEquals(
                Status.NOT_FULFILLED,
                mTarget.attributeIs(doubleQuoteInjection, "ready").check().getStatus());

        assertNull(DOMUtils.getNodeAttributeByJsOrNull(mWebContents, TARGET_JS, "data-a\nb"));
    }
}
