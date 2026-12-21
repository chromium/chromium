// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content.browser.selection;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;

import android.content.Context;
import android.view.textclassifier.TextClassification;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.SelectionActionMenuClientWrapper.MenuType;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.content_public.browser.selection.SelectionActionMenuDelegate;
import org.chromium.content_public.browser.selection.SelectionClient;
import org.chromium.content_public.browser.selection.SelectionClient.Result;
import org.chromium.content_public.browser.selection.SelectionMenuItem;
import org.chromium.content_public.browser.test.util.TestSelectionActionMenuDelegate;
import org.chromium.ui.base.Clipboard;

/** Unit tests for {@link SelectionMenuCachedResult}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SelectionMenuCachedResultTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private TextClassification mTextClassification1;
    @Mock private TextClassification mTextClassification2;
    @Mock private Context mContext;
    private final SelectionClient.Result mClassificationResult1 = new Result();
    private final SelectionClient.Result mClassificationResult2 = new Result();

    private PendingSelectionMenu mMenuItems;
    private SelectionActionMenuDelegate mSelectionActionMenuDelegate;

    @Before
    public void setUp() {
        // Caching is enabled by default in the test delegate.
        mSelectionActionMenuDelegate = new TestSelectionActionMenuDelegate();
        mMenuItems =
                new PendingSelectionMenu(
                        mContext,
                        MenuType.FLOATING,
                        false,
                        true,
                        "test",
                        mSelectionActionMenuDelegate);
        mClassificationResult1.setTextClassificationForTesting(mTextClassification1);
        Mockito.when(mTextClassification1.getText()).thenReturn("phone");
    }

    @Test
    public void testCachedMenuResultGetter() {
        mMenuItems.addMenuItem(
                new SelectionMenuItem.Builder("Test")
                        .setOrderAndCategory(0, SelectionMenuItem.ItemGroupOffset.DEFAULT_ITEMS)
                        .build());

        SelectionMenuCachedResult menuParams = new SelectionMenuCachedResult(null, 0, mMenuItems);

        assertEquals(menuParams.getResult(), mMenuItems);
    }

    @Test
    public void testCanBeReusedForDifferentIsSelectionPassword() {
        SelectionMenuCachedResult menuParams = new SelectionMenuCachedResult(null, 0, mMenuItems);

        assertFalse(
                menuParams.canReuseResult(
                        null, true, true, "test", MenuType.FLOATING, mSelectionActionMenuDelegate));
    }

    @Test
    public void testCanBeReusedForDifferentIsSelectionReadOnly() {
        SelectionMenuCachedResult menuParams = new SelectionMenuCachedResult(null, 0, mMenuItems);

        assertFalse(
                menuParams.canReuseResult(
                        null,
                        false,
                        false,
                        "test",
                        MenuType.FLOATING,
                        mSelectionActionMenuDelegate));
    }

    @Test
    public void testCanBeReusedForDifferentSelectedText() {
        SelectionMenuCachedResult menuParams = new SelectionMenuCachedResult(null, 0, mMenuItems);

        assertFalse(
                menuParams.canReuseResult(
                        null,
                        false,
                        true,
                        "test2",
                        MenuType.FLOATING,
                        mSelectionActionMenuDelegate));
    }

    @Test
    public void testCanNotBeReusedForDifferentMenuTypes() {
        SelectionMenuCachedResult menuParams = new SelectionMenuCachedResult(null, 0, mMenuItems);

        assertFalse(
                menuParams.canReuseResult(
                        null,
                        false,
                        true,
                        "test",
                        MenuType.DROPDOWN,
                        mSelectionActionMenuDelegate));

        mMenuItems =
                new PendingSelectionMenu(
                        mContext,
                        MenuType.DROPDOWN,
                        false,
                        true,
                        "test",
                        mSelectionActionMenuDelegate);
        SelectionMenuCachedResult menuParams2 = new SelectionMenuCachedResult(null, 0, mMenuItems);

        assertFalse(
                menuParams2.canReuseResult(
                        null,
                        false,
                        true,
                        "test",
                        MenuType.FLOATING,
                        mSelectionActionMenuDelegate));
    }

    @Test
    public void testCanBeReusedForNullAndNonNullClassificationResult() {
        SelectionMenuCachedResult menuParams =
                new SelectionMenuCachedResult(mClassificationResult1, 0, mMenuItems);

        assertFalse(
                menuParams.canReuseResult(
                        null,
                        false,
                        true,
                        "test",
                        MenuType.FLOATING,
                        mSelectionActionMenuDelegate));
    }

    @Test
    public void testCanBeReusedForNullAndNonNullTextClassification() {
        SelectionMenuCachedResult menuParams =
                new SelectionMenuCachedResult(mClassificationResult1, 0, mMenuItems);

        assertFalse(
                menuParams.canReuseResult(
                        mClassificationResult2,
                        false,
                        true,
                        "test",
                        MenuType.FLOATING,
                        mSelectionActionMenuDelegate));
    }

    @Test
    public void testCanBeReusedForDifferentClassificationResultText() {
        Mockito.when(mTextClassification2.getText()).thenReturn("map");
        mClassificationResult2.setTextClassificationForTesting(mTextClassification2);

        SelectionMenuCachedResult menuParams =
                new SelectionMenuCachedResult(mClassificationResult1, 0, mMenuItems);

        assertFalse(
                menuParams.canReuseResult(
                        mClassificationResult2,
                        false,
                        true,
                        "test",
                        MenuType.FLOATING,
                        mSelectionActionMenuDelegate));
    }

    @Test
    public void testCanBeReusedForBothNullClassificationResultAndSimilarOtherParams() {
        SelectionMenuCachedResult menuParams = new SelectionMenuCachedResult(null, 0, mMenuItems);

        Assert.assertTrue(
                menuParams.canReuseResult(
                        null,
                        false,
                        true,
                        "test",
                        MenuType.FLOATING,
                        mSelectionActionMenuDelegate));
    }

    @Test
    public void testCanBeReusedForBothNullClassificationResultAndDifferentOtherParams() {
        SelectionMenuCachedResult menuParams = new SelectionMenuCachedResult(null, 0, mMenuItems);

        assertFalse(
                menuParams.canReuseResult(
                        null,
                        true,
                        false,
                        "test",
                        MenuType.FLOATING,
                        mSelectionActionMenuDelegate));
    }

    @Test
    public void testCanBeReusedForSimilarClassificationResultAndSimilarOtherParams() {
        SelectionMenuCachedResult menuParams =
                new SelectionMenuCachedResult(mClassificationResult1, 0, mMenuItems);

        Assert.assertTrue(
                menuParams.canReuseResult(
                        mClassificationResult1,
                        false,
                        true,
                        "test",
                        MenuType.FLOATING,
                        mSelectionActionMenuDelegate));
    }

    @Test
    public void
            testCanBeReusedForSimilarClassificationResultAndParamsIfCachingNotAllowedByDelegate() {
        mSelectionActionMenuDelegate =
                new TestSelectionActionMenuDelegate() {
                    @Override
                    public boolean canReuseCachedSelectionMenu(int menuType) {
                        return false;
                    }
                };
        mMenuItems =
                new PendingSelectionMenu(
                        mContext,
                        MenuType.FLOATING,
                        false,
                        true,
                        "test",
                        mSelectionActionMenuDelegate);
        SelectionMenuCachedResult menuParams =
                new SelectionMenuCachedResult(mClassificationResult1, 0, mMenuItems);

        Assert.assertFalse(
                menuParams.canReuseResult(
                        mClassificationResult1,
                        false,
                        true,
                        "test",
                        MenuType.FLOATING,
                        mSelectionActionMenuDelegate));
    }

    @Test
    public void testCanNotBeReusedForDifferentDelegate() {
        SelectionMenuCachedResult menuParams =
                new SelectionMenuCachedResult(mClassificationResult1, 0, mMenuItems);
        SelectionActionMenuDelegate otherDelegate = new TestSelectionActionMenuDelegate();

        assertFalse(
                menuParams.canReuseResult(
                        mClassificationResult1,
                        false,
                        true,
                        "test",
                        MenuType.FLOATING,
                        otherDelegate));
    }

    @Test
    public void testCanNotBeReusedForEmptyCachedResultAndNonEmptyResult() {
        SelectionMenuCachedResult menuParams =
                new SelectionMenuCachedResult(new Result(), 0, mMenuItems);

        // Both results are empty
        Assert.assertTrue(
                menuParams.canReuseResult(
                        new Result(),
                        false,
                        true,
                        "test",
                        MenuType.FLOATING,
                        mSelectionActionMenuDelegate));

        // Result with text only
        SelectionClient.Result textOnlyResult = new Result();
        textOnlyResult.text = "test";
        Assert.assertFalse(
                menuParams.canReuseResult(
                        textOnlyResult,
                        false,
                        true,
                        "test",
                        MenuType.FLOATING,
                        mSelectionActionMenuDelegate));
    }

    @Test
    public void testIsSameSelection() {
        SelectionMenuCachedResult menuParams = new SelectionMenuCachedResult(null, 10, mMenuItems);

        // Same params
        Assert.assertTrue(menuParams.isSameSelection("test", 10, false, true, MenuType.FLOATING));

        // Different text
        Assert.assertFalse(
                menuParams.isSameSelection("different", 10, false, true, MenuType.FLOATING));

        // Different offset
        Assert.assertFalse(menuParams.isSameSelection("test", 20, false, true, MenuType.FLOATING));

        // Different password
        Assert.assertFalse(menuParams.isSameSelection("test", 10, true, true, MenuType.FLOATING));

        // Different read only
        Assert.assertFalse(menuParams.isSameSelection("test", 10, false, false, MenuType.FLOATING));

        // Different menu type
        Assert.assertFalse(menuParams.isSameSelection("test", 10, false, true, MenuType.DROPDOWN));
    }

    @Test
    public void testCanSkipClassification() {
        // No classification result
        SelectionMenuCachedResult menuParams = new SelectionMenuCachedResult(null, 0, mMenuItems);
        Assert.assertFalse(menuParams.canSkipClassification());

        // Result with a text classification
        menuParams = new SelectionMenuCachedResult(mClassificationResult1, 0, mMenuItems);
        Assert.assertTrue(menuParams.canSkipClassification());

        // Result with text only
        SelectionClient.Result textOnlyResult = new Result();
        textOnlyResult.text = "test";
        menuParams = new SelectionMenuCachedResult(textOnlyResult, 0, mMenuItems);
        Assert.assertTrue(menuParams.canSkipClassification());

        // Empty result, delivered when classification failed or timed out
        menuParams = new SelectionMenuCachedResult(new Result(), 0, mMenuItems);
        Assert.assertFalse(menuParams.canSkipClassification());
    }

    @Test
    public void clipboardChangePreventsCacheReuse() {
        Clipboard testClipboard =
                new Clipboard() {
                    private String mText = "";

                    @Override
                    public boolean canPaste() {
                        return !"".equals(mText);
                    }

                    @Override
                    public void setText(String text) {
                        mText = text;
                    }
                };
        Clipboard.setInstanceForTesting(testClipboard);
        // Create params with empty clipboard.
        SelectionMenuCachedResult menuParams =
                new SelectionMenuCachedResult(mClassificationResult1, 0, mMenuItems);
        testClipboard.setText("Some text");
        // Check params with non-empty clipboard.
        Assert.assertFalse(
                menuParams.canReuseResult(
                        mClassificationResult1,
                        false,
                        true,
                        "test",
                        MenuType.FLOATING,
                        mSelectionActionMenuDelegate));

        // Create params with non-empty clipboard.
        SelectionMenuCachedResult menuParams2 =
                new SelectionMenuCachedResult(mClassificationResult1, 0, mMenuItems);
        testClipboard.setText("");
        // Check params with empty clipboard.
        Assert.assertFalse(
                menuParams2.canReuseResult(
                        mClassificationResult1,
                        false,
                        true,
                        "test",
                        MenuType.FLOATING,
                        mSelectionActionMenuDelegate));
    }
}
