// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content.browser.accessibility;

import static android.content.Context.CLIPBOARD_SERVICE;

import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.ACTION_ARGUMENT_EXTEND_SELECTION_BOOLEAN;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.ACTION_ARGUMENT_HTML_ELEMENT_STRING;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.ACTION_ARGUMENT_MOVEMENT_GRANULARITY_INT;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.ACTION_ARGUMENT_PROGRESS_VALUE;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.ACTION_ARGUMENT_SELECTION_END_INT;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.ACTION_ARGUMENT_SELECTION_START_INT;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.ACTION_ARGUMENT_SET_TEXT_CHARSEQUENCE;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_ACCESSIBILITY_FOCUS;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_CLEAR_ACCESSIBILITY_FOCUS;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_CLEAR_FOCUS;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_CLICK;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_COLLAPSE;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_COPY;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_CUT;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_EXPAND;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_FOCUS;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_IME_ENTER;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_LONG_CLICK;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_NEXT_AT_MOVEMENT_GRANULARITY;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_NEXT_HTML_ELEMENT;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_PASTE;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_PREVIOUS_HTML_ELEMENT;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_SCROLL_BACKWARD;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_SCROLL_DOWN;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_SCROLL_FORWARD;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_SCROLL_LEFT;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_SCROLL_RIGHT;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_SCROLL_UP;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_SET_PROGRESS;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_SET_SELECTION;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_SET_TEXT;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_SHOW_ON_SCREEN;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.EXTRA_DATA_TEXT_CHARACTER_LOCATION_ARG_LENGTH;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.EXTRA_DATA_TEXT_CHARACTER_LOCATION_ARG_START_INDEX;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.EXTRA_DATA_TEXT_CHARACTER_LOCATION_IN_WINDOW_KEY;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.EXTRA_DATA_TEXT_CHARACTER_LOCATION_KEY;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.MOVEMENT_GRANULARITY_CHARACTER;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.MOVEMENT_GRANULARITY_LINE;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.MOVEMENT_GRANULARITY_PARAGRAPH;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.MOVEMENT_GRANULARITY_WORD;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.timeout;
import static org.mockito.Mockito.verify;

import static org.chromium.content.browser.accessibility.AccessibilityContentShellTestUtils.NODE_TIMEOUT_ERROR;
import static org.chromium.content.browser.accessibility.AccessibilityContentShellTestUtils.sClassNameMatcher;
import static org.chromium.content.browser.accessibility.AccessibilityContentShellTestUtils.sInputTypeMatcher;
import static org.chromium.content.browser.accessibility.AccessibilityContentShellTestUtils.sRangeInfoMatcher;
import static org.chromium.content.browser.accessibility.AccessibilityContentShellTestUtils.sTextMatcher;
import static org.chromium.content.browser.accessibility.AccessibilityContentShellTestUtils.sViewIdResourceNameMatcher;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.ACCESSIBILITY_CREATE_ACCESSIBILITY_NODE_INFO_TOTAL_TIME;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.ACCESSIBILITY_FAKE_CACHE_PERCENTAGE_STALE_NODES;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.ACCESSIBILITY_INLINE_TEXT_BOXES_BUNDLE;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.ACCESSIBILITY_INLINE_TEXT_BOXES_COUNT;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.ACCESSIBILITY_TIME_UNTIL_FIRST_ACCESSIBILITY_FOCUS;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.AUTO_DISABLE_ACCESSIBILITY_DISABLED_TIME_INITIAL;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.AUTO_DISABLE_ACCESSIBILITY_DISABLED_TIME_SUCCESSIVE;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.AUTO_DISABLE_ACCESSIBILITY_DISABLE_METHOD_CALLED_INITIAL;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.AUTO_DISABLE_ACCESSIBILITY_DISABLE_METHOD_CALLED_SUCCESSIVE;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.AUTO_DISABLE_ACCESSIBILITY_ENABLED_TIME_INITIAL;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.AUTO_DISABLE_ACCESSIBILITY_ENABLED_TIME_SUCCESSIVE;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.AUTO_DISABLE_ACCESSIBILITY_REENABLE_METHOD_CALLED_INITIAL;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.AUTO_DISABLE_ACCESSIBILITY_REENABLE_METHOD_CALLED_SUCCESSIVE;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.CACHE_MAX_NODES_HISTOGRAM;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.CACHE_PERCENTAGE_RETRIEVED_FROM_CACHE_HISTOGRAM;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.EVENTS_DROPPED_HISTOGRAM;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.ONE_HUNDRED_PERCENT_HISTOGRAM;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.ONE_HUNDRED_PERCENT_HISTOGRAM_AXMODE_BASIC;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.ONE_HUNDRED_PERCENT_HISTOGRAM_AXMODE_COMPLETE;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.ONE_HUNDRED_PERCENT_HISTOGRAM_AXMODE_FORM_CONTROLS;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.PERCENTAGE_DROPPED_HISTOGRAM;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.PERCENTAGE_DROPPED_HISTOGRAM_AXMODE_BASIC;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.PERCENTAGE_DROPPED_HISTOGRAM_AXMODE_COMPLETE;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.PERCENTAGE_DROPPED_HISTOGRAM_AXMODE_FORM_CONTROLS;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.USAGE_ACCESSIBILITY_ALWAYS_ON_TIME;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.USAGE_FOREGROUND_TIME;
import static org.chromium.content.browser.accessibility.AccessibilityHistogramRecorder.USAGE_NATIVE_INITIALIZED_TIME;
import static org.chromium.content.browser.accessibility.AccessibilityNodeInfoBuilder.EXTRAS_DATA_REQUEST_IMAGE_DATA_KEY;
import static org.chromium.content.browser.accessibility.AccessibilityNodeInfoBuilder.EXTRAS_KEY_CHROME_ROLE;
import static org.chromium.content.browser.accessibility.AccessibilityNodeInfoBuilder.EXTRAS_KEY_IMAGE_DATA;
import static org.chromium.content.browser.accessibility.AccessibilityNodeInfoBuilder.EXTRAS_KEY_OFFSCREEN;
import static org.chromium.content.browser.accessibility.AccessibilityNodeInfoBuilder.EXTRAS_KEY_UNCLIPPED_BOTTOM;
import static org.chromium.content.browser.accessibility.AccessibilityNodeInfoBuilder.EXTRAS_KEY_UNCLIPPED_TOP;
import static org.chromium.content.browser.accessibility.WebContentsAccessibilityImpl.EXTRA_DATA_ABSOLUTE_DRAWING_ORDER_KEY;
import static org.chromium.ui.accessibility.AccessibilityState.EVENT_TYPE_MASK_NONE;
import static org.chromium.ui.accessibility.AccessibilityState.SAMSUNG_TALKBACK_PACKAGE_NAME;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.os.Build;
import android.os.Bundle;
import android.text.InputType;
import android.text.ParcelableSpan;
import android.text.Spannable;
import android.text.SpannableString;
import android.text.TextUtils;
import android.text.style.AbsoluteSizeSpan;
import android.text.style.BackgroundColorSpan;
import android.text.style.ForegroundColorSpan;
import android.text.style.LocaleSpan;
import android.text.style.StrikethroughSpan;
import android.text.style.StyleSpan;
import android.text.style.SubscriptSpan;
import android.text.style.SuggestionSpan;
import android.text.style.SuperscriptSpan;
import android.text.style.TypefaceSpan;
import android.text.style.UnderlineSpan;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.accessibility.AccessibilityEvent;
import android.widget.Button;

import androidx.core.view.accessibility.AccessibilityNodeInfoCompat;
import androidx.core.view.accessibility.AccessibilityNodeInfoCompat.SelectionCompat;
import androidx.core.view.accessibility.AccessibilityNodeInfoCompat.SelectionPositionCompat;
import androidx.test.filters.LargeTest;
import androidx.test.filters.MediumTest;
import androidx.test.filters.SmallTest;
import androidx.test.platform.app.InstrumentationRegistry;

import com.google.common.truth.Expect;

import org.hamcrest.Matchers;
import org.junit.Assert;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mockito;

import org.chromium.base.Log;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.base.test.util.TestAnimations;
import org.chromium.base.test.util.UrlUtils;
import org.chromium.build.annotations.Nullable;
import org.chromium.content.browser.webcontents.WebContentsImpl;
import org.chromium.content_public.browser.HostZoomMap;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.NavigationController;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.ContentJUnit4ClassRunner;
import org.chromium.content_public.browser.test.util.JavaScriptUtils;
import org.chromium.content_public.browser.test.util.TestCallbackHelperContainer;
import org.chromium.content_public.common.ContentFeatures;
import org.chromium.ui.accessibility.AccessibilityFeatures;
import org.chromium.ui.accessibility.AccessibilityStateTestHelper;
import org.chromium.ui.accessibility.AccessibilitySwitches;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.DeviceRestriction;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Map.Entry;
import java.util.Objects;
import java.util.concurrent.Callable;
import java.util.concurrent.ExecutionException;

/**
 * Tests for WebContentsAccessibility. Actually tests WebContentsAccessibilityImpl that implements
 * the interface.
 */
@RunWith(ContentJUnit4ClassRunner.class)
// TODO(crbug.com/344676953): Failing when batched, batch this again.
@SuppressLint("VisibleForTests")
@Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
@TestAnimations.EnableAnimations
public class WebContentsAccessibilityTest {
    private static final String TAG = "WebContentsAXTest";

    // Extended selection offset types, defined in:
    // androidx.view.accessibility.AccessibilityNodeInfoCompat
    private static final int OFFSET_TYPE_TEXT = 0;
    private static final int OFFSET_TYPE_CHILD = 1;

    // Test output error messages
    private static final String DISABLED_COMBOBOX_ERROR =
            "disabled combobox child elements should not be clickable";
    private static final String THRESHOLD_ERROR =
            "Too many TYPE_WINDOW_CONTENT_CHANGED events received in an atomic update.";
    private static final String THRESHOLD_LOW_EVENT_COUNT_ERROR =
            "Expected more TYPE_WINDOW_CONTENT_CHANGED events"
                    + "in an atomic update, is throttling still necessary?";
    private static final String SPELLING_ERROR =
            "node should have a Spannable with spelling correction for given text.";
    private static final String INPUT_RANGE_VALUE_MISMATCH =
            "Value for <input type='range'> is incorrect, did you honor 'step' value?";
    private static final String CACHING_ERROR = "AccessibilityNodeInfo cache has stale data";
    private static final String NODE_EXTRAS_UNCLIPPED_ERROR =
            "AccessibilityNodeInfo object should have unclipped bounds in extras bundle";
    private static final String TEXT_TRAVERSAL_ERROR = "Expected to receive a traversal event";
    private static final String TEXT_SELECTION_ERROR = "Expected to receive a selection text event";
    // A paragraph in the root frame, followed by a subframe with another paragraph.
    private static final String PARAGRAPH_AND_SUBFRAME_HTML =
            """
            <p id='p1'>Paragraph 1</p>
            <iframe id='f1' srcdoc="<p id='p2'>Paragraph 2</p>"></iframe>
            """;
    private static final String TEXT_SELECTION_AND_TRAVERSAL_ERROR =
            "Expected to receive both a traversal and selection text event";
    private static final String BOUNDING_BOX_ERROR =
            "Expected bounding box to have updated values.";
    private static final String UMA_HISTOGRAM_ERROR =
            "Expected UMA histograms did not match recorded value.";
    private static final String VISIBLE_TO_USER_ERROR =
            "AccessibilityNodeInfo object has incorrect visibleToUser value";
    private static final String OFFSCREEN_BUNDLE_EXTRA_ERROR =
            "AccessibilityNodeInfo object has incorrect Bundle extras for offscreen boolean.";
    private static final String PERFORM_ACTION_ERROR =
            "performAction did not update node as expected.";
    private static final String IMAGE_DATA_BUNDLE_EXTRA_ERROR =
            "AccessibilityNodeInfo object does not have Bundle extra containing image data.";
    private static final String FOCUSING_ERROR =
            "Expected focus to be on a different node than it is.";
    private static final String WINDOW_CONTENT_CHANGED_EVENT_ERROR =
            "Did not receive enough WindowContentChanged events.";

    // Constant values for unit tests
    private static final int UNSUPPRESSED_EXPECTED_COUNT = 15;

    // Text formatting histogram names
    private static final String HISTO_TEXT_FORMATTING_TOTAL_DURATION =
            "Accessibility.Android.TextFormatting.Performance.TotalDuration";
    private static final String HISTO_TEXT_FORMATTING_TOTAL_DURATION_NO_STYLE =
            "Accessibility.Android.TextFormatting.Performance.TotalDuration.NoStyleData";
    private static final String HISTO_TEXT_FORMATTING_CHECK_AX_FOCUS_DURATION =
            "Accessibility.Android.TextFormatting.Performance.CheckAXFocusDuration";
    private static final String HISTO_TEXT_FORMATTING_CHECK_AX_FOCUS_DURATION_NO_STYLE =
            "Accessibility.Android.TextFormatting.Performance.CheckAXFocusDuration.NoStyleData";
    private static final String HISTO_TEXT_FORMATTING_GET_TEXT_CONTENT_DURATION =
            "Accessibility.Android.TextFormatting.Performance.GetTextContentDuration";
    private static final String HISTO_TEXT_FORMATTING_GET_TEXT_CONTENT_DURATION_NO_STYLE =
            "Accessibility.Android.TextFormatting.Performance.GetTextContentDuration.NoStyleData";
    private static final String HISTO_TEXT_FORMATTING_TO_JAVA_DATA_DURATION =
            "Accessibility.Android.TextFormatting.Performance.ToJavaDataDuration";
    private static final String HISTO_TEXT_FORMATTING_TO_JAVA_DATA_DURATION_NO_STYLE =
            "Accessibility.Android.TextFormatting.Performance.ToJavaDataDuration.NoStyleData";
    private static final String HISTO_TEXT_FORMATTING_SET_ANI_TEXT_DURATION =
            "Accessibility.Android.TextFormatting.Performance.SetAniTextDuration";
    private static final String HISTO_TEXT_FORMATTING_SET_ANI_TEXT_DURATION_NO_STYLE =
            "Accessibility.Android.TextFormatting.Performance.SetAniTextDuration.NoStyleData";
    private static final String HISTO_TEXT_FORMATTING_DURATION_FOR_RANGE_COUNT_11_TO_20 =
            "Accessibility.Android.TextFormatting.Performance.DurationForRangeCount.11To20";
    private static final String HISTO_TEXT_FORMATTING_RANGES_TOTAL_COUNT =
            "Accessibility.Android.TextFormatting.Ranges.TotalCount";
    private static final String HISTO_TEXT_FORMATTING_RANGES_COUNT_FOR_TEXT_LENGTH_26_TO_50 =
            "Accessibility.Android.TextFormatting.Ranges.CountForTextLength.26To50";
    private static final String HISTO_TEXT_FORMATTING_TEXT_LENGTH =
            "Accessibility.Android.TextFormatting.TextLength";
    private static final String HISTO_TEXT_FORMATTING_TEXT_LENGTH_NO_STYLE =
            "Accessibility.Android.TextFormatting.TextLength.NoStyleData";

    private AccessibilityNodeInfoCompat mNodeInfo;
    private AccessibilityContentShellTestData mTestData;

    @Rule
    public AccessibilityContentShellActivityTestRule mActivityTestRule =
            new AccessibilityContentShellActivityTestRule();

    @Rule public final Expect expect = Expect.create();

    /**
     * Helper methods for setup of a basic web contents accessibility unit test.
     *
     * <p>These methods replace the usual setUp() method annotated with @Before because we wish to
     * load different data with each test, but the process is the same for all tests.
     *
     * <p>Leaving a commented @Before annotation on each method as a reminder/context clue.
     */
    /* @Before */
    protected void setupTestWithHTML(String html) {
        // To prevent flakes, suppress window content change events from page load.
        WebContentsAccessibilityImpl.suppressLoadCompleteEventForTesting(true);

        mActivityTestRule.launchContentShellWithUrl(UrlUtils.encodeHtmlDataUri(html));
        mActivityTestRule.waitForActiveShellToBeDoneLoading();
        mActivityTestRule.setupTestFramework();
        setupTestBase();
    }

    /* @Before */
    protected void setupTestWithHTMLForFormControlsMode(
            String html, boolean includeEventMaskByDefault) {
        // To prevent flakes, suppress window content change events from page load.
        WebContentsAccessibilityImpl.suppressLoadCompleteEventForTesting(true);

        mActivityTestRule.launchContentShellWithUrl(UrlUtils.encodeHtmlDataUri(html));
        mActivityTestRule.waitForActiveShellToBeDoneLoading();
        mActivityTestRule.setupTestFrameworkForFormControlsMode(includeEventMaskByDefault);
        setupTestBase();
    }

    /* @Before */
    protected void setupTestWithHTMLForBasicMode(String html, boolean includeEventMaskByDefault) {
        // To prevent flakes, suppress window content change events from page load.
        WebContentsAccessibilityImpl.suppressLoadCompleteEventForTesting(true);

        mActivityTestRule.launchContentShellWithUrl(UrlUtils.encodeHtmlDataUri(html));
        mActivityTestRule.waitForActiveShellToBeDoneLoading();
        mActivityTestRule.setupTestFrameworkForBasicMode(includeEventMaskByDefault);
        setupTestBase();
    }

    /* @Before */
    protected void setupTestWithHTMLForCompleteMode(
            String html, boolean includeEventMaskByDefault) {
        // To prevent flakes, suppress window content change events from page load.
        WebContentsAccessibilityImpl.suppressLoadCompleteEventForTesting(true);

        mActivityTestRule.launchContentShellWithUrl(UrlUtils.encodeHtmlDataUri(html));
        mActivityTestRule.waitForActiveShellToBeDoneLoading();
        mActivityTestRule.setupTestFrameworkForCompleteMode(includeEventMaskByDefault);
        setupTestBase();
    }

    /* @Before */
    protected void setupTestFromFile(String filepath) {
        mActivityTestRule.launchContentShellWithUrlSync(filepath);
        mActivityTestRule.setupTestFramework();
        setupTestBase();
    }

    private void setupTestBase() {
        mActivityTestRule.setAccessibilityDelegate();

        // To prevent flakes, do not disable accessibility mid tests.
        mActivityTestRule.mWcax.setIsAutoDisableAccessibilityCandidateForTesting(false);

        mTestData = AccessibilityContentShellTestData.getInstance();
        mActivityTestRule.sendReadyForTestSignal();
    }

    // Helper pass-through methods to make tests easier to read.
    private <T> int waitForNodeMatching(
            AccessibilityContentShellTestUtils.AccessibilityNodeInfoMatcher<T> matcher, T element) {
        return mActivityTestRule.waitForNodeMatching(matcher, element);
    }

    private boolean performActionOnUiThread(
            int viewId, AccessibilityNodeInfoCompat.AccessibilityActionCompat action, Bundle args)
            throws ExecutionException {
        return mActivityTestRule.performActionOnUiThread(viewId, action.getId(), args);
    }

    private boolean performActionOnUiThread(
            int viewId,
            AccessibilityNodeInfoCompat.AccessibilityActionCompat action,
            Bundle args,
            Callable<Boolean> criteria)
            throws ExecutionException, Throwable {
        return mActivityTestRule.performActionOnUiThread(viewId, action.getId(), args, criteria);
    }

    private boolean performActionOnUiThread(
            int viewId,
            AccessibilityNodeInfoCompat.AccessibilityActionCompat action,
            Bundle args,
            Callable<Boolean> criteria,
            String errorMsg)
            throws ExecutionException, Throwable {
        return mActivityTestRule.performActionOnUiThread(
                viewId, action.getId(), args, criteria, errorMsg);
    }

    /**
     * Helper method to perform ACTION_SET_SELECTION and wait for selection to be updated.
     *
     * @param viewId int virtualViewId of the node.
     * @param start int start index of the selection.
     * @param end int end index of the selection.
     * @return boolean true if action was performed and selection was updated successfully.
     */
    private boolean setSelection(int viewId, int start, int end) throws Throwable {
        Bundle bundle = new Bundle();
        bundle.putInt(ACTION_ARGUMENT_SELECTION_START_INT, start);
        bundle.putInt(ACTION_ARGUMENT_SELECTION_END_INT, end);
        return performActionOnUiThread(
                viewId,
                ACTION_SET_SELECTION,
                bundle,
                () -> {
                    AccessibilityNodeInfoCompat nodeInfo = createAccessibilityNodeInfo(viewId);
                    return nodeInfo != null
                            && nodeInfo.getTextSelectionStart() == start
                            && nodeInfo.getTextSelectionEnd() == end;
                });
    }

    /**
     * Helper method to perform ACTION_SET_TEXT and wait for text to be updated.
     *
     * @param viewId int virtualViewId of the node.
     * @param text CharSequence text to set.
     * @return boolean true if action was performed and text was updated successfully.
     */
    private boolean setText(int viewId, CharSequence text) throws Throwable {
        Bundle bundle = new Bundle();
        bundle.putCharSequence(ACTION_ARGUMENT_SET_TEXT_CHARSEQUENCE, text);
        return performActionOnUiThread(
                viewId,
                ACTION_SET_TEXT,
                bundle,
                () -> {
                    AccessibilityNodeInfoCompat nodeInfo = createAccessibilityNodeInfo(viewId);
                    return nodeInfo != null && TextUtils.equals(text, nodeInfo.getText());
                });
    }

    /**
     * Helper method to perform ACTION_SET_PROGRESS, wait for progress to be updated, and assert
     * success.
     *
     * @param viewId int virtualViewId of the node.
     * @param value float progress value to set.
     */
    private void setProgress(int viewId, float value) throws Throwable {
        setProgress(viewId, value, /* expectedValue= */ value);
    }

    /**
     * Helper method to perform ACTION_SET_PROGRESS, wait for progress to be updated, and assert
     * success.
     *
     * @param viewId int virtualViewId of the node.
     * @param value float progress value to set.
     * @param expectedValue float expected value after possible clamping.
     */
    private void setProgress(int viewId, float value, float expectedValue) throws Throwable {
        Bundle bundle = new Bundle();
        bundle.putFloat(ACTION_ARGUMENT_PROGRESS_VALUE, value);
        Assert.assertTrue(
                performActionOnUiThread(
                        viewId,
                        ACTION_SET_PROGRESS,
                        bundle,
                        () -> {
                            AccessibilityNodeInfoCompat nodeInfo =
                                    createAccessibilityNodeInfo(viewId);
                            return nodeInfo != null
                                    && nodeInfo.getRangeInfo() != null
                                    && Math.abs(
                                                    nodeInfo.getRangeInfo().getCurrent()
                                                            - expectedValue)
                                            < 0.01;
                        }));
    }

    /**
     * Helper method to perform a scroll action on a range node and wait for the value to be
     * updated.
     *
     * @param viewId int virtualViewId of the node.
     * @param scrollAction AccessibilityActionCompat scroll action to perform.
     */
    private void scrollRange(
            int viewId, AccessibilityNodeInfoCompat.AccessibilityActionCompat scrollAction)
            throws Throwable {
        float initialValue = createAccessibilityNodeInfo(viewId).getRangeInfo().getCurrent();
        Assert.assertTrue(
                performActionOnUiThread(
                        viewId,
                        scrollAction,
                        new Bundle(),
                        () -> {
                            AccessibilityNodeInfoCompat nodeInfo =
                                    createAccessibilityNodeInfo(viewId);
                            return nodeInfo != null
                                    && nodeInfo.getRangeInfo() != null
                                    && nodeInfo.getRangeInfo().getCurrent() != initialValue;
                        }));
    }

    private ClipboardManager getClipboardManager() {
        return ThreadUtils.runOnUiThreadBlocking(
                () ->
                        (ClipboardManager)
                                mActivityTestRule
                                        .getActivity()
                                        .getSystemService(CLIPBOARD_SERVICE));
    }

    private void executeJS(String method) {
        mActivityTestRule.executeJS(method);
    }

    private void focusNode(int virtualViewId) throws Throwable {
        mActivityTestRule.focusNode(virtualViewId);
    }

    private boolean isNodeAccessibilityFocused(int virtualViewId) {
        return createAccessibilityNodeInfo(virtualViewId).isAccessibilityFocused();
    }

    /**
     * Set focus to the node and wait until a selection event is received.
     *
     * <p>When focus is changed, native eventually sends a selection update event to the focused
     * node. Tests that rely on receiving one selection event may become flaky if this event is not
     * received before they start waiting for their own event.
     *
     * @param virtualViewId int virtualViewId of the node to focus.
     */
    private void focusNodeAndWaitForSelection(int virtualViewId) throws Throwable {
        mTestData.setReceivedSelectionEvent(false);
        mActivityTestRule.focusNode(virtualViewId);
        CriteriaHelper.pollUiThread(
                () -> {
                    return mTestData.hasReceivedSelectionEvent();
                },
                NODE_TIMEOUT_ERROR);
    }

    public AccessibilityNodeInfoCompat createAccessibilityNodeInfo(int virtualViewId) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> mActivityTestRule.mNodeProvider.createAccessibilityNodeInfo(virtualViewId));
    }

    private void clearNodeInfoCacheForGivenId(int virtualViewId) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> mActivityTestRule.mWcax.clearNodeInfoCacheForGivenId(virtualViewId));
    }

    private Object[] getExtendedSelectionOnUiThread(int rootVvid) throws ExecutionException {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> mActivityTestRule.mWcax.getExtendedSelection(rootVvid));
    }

    /**
     * Helper method for sending text related events and confirming that the associated text
     * selection and traversal events have been dispatched before continuing with test.
     *
     * @param viewId int virtualViewId of the text field
     * @param action AccessibilityActionCompat action to perform
     * @param args Bundle optional arguments
     * @throws ExecutionException Error
     */
    private void performTextActionOnUiThreadAndWaitForTraversalAndSelectionEvents(
            int viewId, AccessibilityNodeInfoCompat.AccessibilityActionCompat action, Bundle args)
            throws ExecutionException {
        // Reset values for traversal and selection events.
        mTestData.setReceivedTraversalEvent(false);
        mTestData.setReceivedSelectionEvent(false);

        // Perform our text selection/traversal action.
        mActivityTestRule.performActionOnUiThread(viewId, action.getId(), args);

        // Poll until both events have been confirmed as received
        CriteriaHelper.pollUiThread(
                () -> {
                    return mTestData.hasReceivedTraversalEvent()
                            && mTestData.hasReceivedSelectionEvent();
                },
                TEXT_SELECTION_AND_TRAVERSAL_ERROR);
    }

    /**
     * Helper method for sending text related events and confirming that the associated traversal
     * event have been dispatched before continuing with test.
     *
     * @param viewId int virtualViewId of the text field
     * @param action AccessibilityActionCompat action to perform
     * @param args Bundle optional arguments
     * @throws ExecutionException Error
     */
    private void performTextActionOnUiThreadAndWaitForTraversalEvent(
            int viewId, AccessibilityNodeInfoCompat.AccessibilityActionCompat action, Bundle args)
            throws ExecutionException {
        // Reset values for traversal event.
        mTestData.setReceivedTraversalEvent(false);

        // Perform our text action.
        mActivityTestRule.performActionOnUiThread(viewId, action.getId(), args);

        // Poll until the event has been confirmed as received.
        CriteriaHelper.pollUiThread(
                () -> {
                    return mTestData.hasReceivedTraversalEvent();
                },
                TEXT_TRAVERSAL_ERROR);
    }

    /**
     * Helper method for performing a movement-at-granularity action and asserting the resulting
     * traversal.
     *
     * @param viewId int virtualViewId of the target node.
     * @param moveAtGranularityAction AccessibilityActionCompat movement action to perform.
     * @param granularity int movement granularity (e.g. MOVEMENT_GRANULARITY_CHARACTER).
     * @param extendSelection boolean whether to extend selection or move cursor.
     * @param expectedTraverseFrom int expected start index of the traversed character/word range.
     * @param expectedTraverseTo int expected end index of the traversed character/word range.
     * @throws ExecutionException Error during UI-thread action dispatch.
     */
    private void moveAtGranularityAndAssertBounds(
            int viewId,
            AccessibilityNodeInfoCompat.AccessibilityActionCompat moveAtGranularityAction,
            int granularity,
            boolean extendSelection,
            int expectedTraverseFrom,
            int expectedTraverseTo)
            throws ExecutionException {
        Bundle args = new Bundle();
        args.putInt(ACTION_ARGUMENT_MOVEMENT_GRANULARITY_INT, granularity);
        args.putBoolean(ACTION_ARGUMENT_EXTEND_SELECTION_BOOLEAN, extendSelection);
        performTextActionOnUiThreadAndWaitForTraversalEvent(viewId, moveAtGranularityAction, args);
        Assert.assertEquals(expectedTraverseFrom, mTestData.getTraverseFromIndex());
        Assert.assertEquals(expectedTraverseTo, mTestData.getTraverseToIndex());
    }

    /**
     * Helper method for performing a movement-at-granularity action and asserting the resulting
     * traversal and selection bounds. Selection bounds are changed only on editable nodes.
     *
     * @param viewId int virtualViewId of the target node.
     * @param moveAtGranularityAction AccessibilityActionCompat movement action to perform.
     * @param granularity int movement granularity (e.g. MOVEMENT_GRANULARITY_CHARACTER).
     * @param extendSelection boolean whether to extend selection or move cursor.
     * @param expectedTraverseFrom int expected start index of the traversed character/word range.
     * @param expectedTraverseTo int expected end index of the traversed character/word range.
     * @param expectedSelectionFrom int expected start index of the resulting selection.
     * @param expectedSelectionTo int expected end index of the resulting selection.
     * @throws ExecutionException Error during UI-thread action dispatch.
     */
    private void moveAtGranularityAndAssertBounds(
            int viewId,
            AccessibilityNodeInfoCompat.AccessibilityActionCompat moveAtGranularityAction,
            int granularity,
            boolean extendSelection,
            int expectedTraverseFrom,
            int expectedTraverseTo,
            int expectedSelectionFrom,
            int expectedSelectionTo)
            throws ExecutionException {
        Assert.assertTrue(createAccessibilityNodeInfo(viewId).isEditable());
        Bundle args = new Bundle();
        args.putInt(ACTION_ARGUMENT_MOVEMENT_GRANULARITY_INT, granularity);
        args.putBoolean(ACTION_ARGUMENT_EXTEND_SELECTION_BOOLEAN, extendSelection);
        performTextActionOnUiThreadAndWaitForTraversalAndSelectionEvents(
                viewId, moveAtGranularityAction, args);
        Assert.assertEquals(expectedTraverseFrom, mTestData.getTraverseFromIndex());
        Assert.assertEquals(expectedTraverseTo, mTestData.getTraverseToIndex());
        Assert.assertEquals(expectedSelectionFrom, mTestData.getSelectionFromIndex());
        Assert.assertEquals(expectedSelectionTo, mTestData.getSelectionToIndex());
    }

    /**
     * Helper method for performing paragraph navigation and waiting for accessibility focus event.
     *
     * @param viewId int virtualViewId of the target node.
     * @param action AccessibilityActionCompat movement action to perform.
     * @throws ExecutionException Error during UI-thread action dispatch.
     */
    private void navigateAtParagraphGranularityAndWaitForFocus(
            int viewId, AccessibilityNodeInfoCompat.AccessibilityActionCompat action)
            throws ExecutionException {
        Bundle args = new Bundle();
        args.putInt(ACTION_ARGUMENT_MOVEMENT_GRANULARITY_INT, MOVEMENT_GRANULARITY_PARAGRAPH);
        args.putBoolean(ACTION_ARGUMENT_EXTEND_SELECTION_BOOLEAN, false);
        mTestData.setReceivedAccessibilityFocusEvent(false);
        performActionOnUiThread(viewId, action, args);
        CriteriaHelper.pollUiThread(() -> mTestData.hasReceivedAccessibilityFocusEvent());
    }

    /**
     * Helper method for sending extended selection request and confirming that the associated text
     * selection event have been dispatched before continuing with test.
     *
     * @param viewId int virtualViewId of the node to which selection is assigned.
     * @param startNodeId int virtualViewId of the start node.
     * @param startNodeOffset int offset of the start node.
     * @param endNodeId int virtualViewId of the end node.
     * @param endNodeOffset int offset of the end node.
     * @return boolean return value of setting selection.
     * @throws ExecutionException Error
     */
    private boolean selectTextOnUiThreadAndWaitForSelectionEvent(
            int viewId,
            int startNodeId,
            int startNodeOffset,
            int startOffsetType,
            int endNodeId,
            int endNodeOffset,
            int endOffsetType)
            throws ExecutionException {
        // Reset value for selection event.
        mTestData.setReceivedSelectionEvent(false);

        boolean successful =
                mActivityTestRule.setSelectionOnUiThread(
                        viewId,
                        startNodeId,
                        startNodeOffset,
                        startOffsetType,
                        endNodeId,
                        endNodeOffset,
                        endOffsetType);

        if (!successful) {
            return false;
        }
        // Poll until selection event is received.
        CriteriaHelper.pollUiThread(
                () -> {
                    return mTestData.hasReceivedSelectionEvent();
                },
                TEXT_SELECTION_ERROR);
        return true;
    }

    private boolean selectTextOnUiThreadAndWaitForSelectionEvent(int viewId, @Nullable Bundle args)
            throws ExecutionException {
        // Reset value for selection event.
        mTestData.setReceivedSelectionEvent(false);

        boolean successful = mActivityTestRule.setSelectionOnUiThread(viewId, args);

        if (!successful) {
            return false;
        }
        // Poll until selection event is received.
        CriteriaHelper.pollUiThread(
                () -> {
                    return mTestData.hasReceivedSelectionEvent();
                },
                TEXT_SELECTION_ERROR);
        return true;
    }

    /**
     * Helper method for clearing extended selection and confirming that the associated text
     * selection event have been dispatched before continuing with test.
     *
     * @param viewId int virtualViewId of the node from which selection is cleared.
     * @throws ExecutionException Error
     */
    private void clearSelectionOnUiThreadAndWaitForSelectionEvent(int viewId)
            throws ExecutionException {
        // Reset value for selection event.
        mTestData.setReceivedSelectionEvent(false);

        mActivityTestRule.clearSelectionOnUiThread(viewId);

        // Poll until selection event is received.
        CriteriaHelper.pollUiThread(
                () -> {
                    return mTestData.hasReceivedSelectionEvent();
                },
                TEXT_SELECTION_ERROR);
    }

    /**
     * Clears the extended selection from the root of the main frame's tree, and asserts that no
     * selection is reported afterwards.
     */
    private void clearAndAssertNoExtendedSelection(int rootVvid) throws ExecutionException {
        clearSelectionOnUiThreadAndWaitForSelectionEvent(rootVvid);
        Assert.assertNull(getExtendedSelectionOnUiThread(rootVvid));
    }

    /** Runs `script` in the page, and waits for the selection changed event that it causes. */
    private void executeJSAndWaitForSelectionEvent(String script) throws Exception {
        mTestData.setReceivedSelectionEvent(false);
        JavaScriptUtils.executeJavaScriptAndWaitForResult(
                mActivityTestRule.getWebContents(), script);
        CriteriaHelper.pollUiThread(
                () -> mTestData.hasReceivedSelectionEvent(), TEXT_SELECTION_ERROR);
    }

    private void setAndAssertExtendedSelection(
            int rootVvid,
            int startNodeId,
            int startOffset,
            int startOffsetType,
            int endNodeId,
            int endOffset,
            int endOffsetType)
            throws ExecutionException {
        setAndAssertExtendedSelection(
                rootVvid,
                startNodeId,
                startOffset,
                startOffsetType,
                endNodeId,
                endOffset,
                endOffsetType,
                startNodeId,
                startOffset,
                startOffsetType,
                endNodeId,
                endOffset,
                endOffsetType);
    }

    private void setAndAssertExtendedSelection(
            int rootVvid,
            int startNodeId,
            int startOffset,
            int startOffsetType,
            int endNodeId,
            int endOffset,
            int endOffsetType,
            int expectedStartNodeId,
            int expectedStartOffset,
            int expectedStartOffsetType,
            int expectedEndNodeId,
            int expectedEndOffset,
            int expectedEndOffsetType)
            throws ExecutionException {
        Assert.assertEquals(
                true,
                selectTextOnUiThreadAndWaitForSelectionEvent(
                        rootVvid,
                        startNodeId,
                        startOffset,
                        startOffsetType,
                        endNodeId,
                        endOffset,
                        endOffsetType));

        assertExtendedSelection(
                rootVvid,
                expectedStartNodeId,
                expectedStartOffset,
                expectedStartOffsetType,
                expectedEndNodeId,
                expectedEndOffset,
                expectedEndOffsetType);
    }

    private void assertExtendedSelection(
            int rootVvid,
            int expectedStartNodeId,
            int expectedStartOffset,
            int expectedStartOffsetType,
            int expectedEndNodeId,
            int expectedEndOffset,
            int expectedEndOffsetType)
            throws ExecutionException {
        // Setting a selection in a frame that is not focused also moves the focus to that frame.
        // The selection changed event of that frame can be received before the focused frame of
        // the root is updated, so the exposed selection is polled rather than read once.
        //
        // Both mWcax.getExtendedSelection and createAccessibilityNodeInfo are checked:
        // 1. getExtendedSelection directly verifies the native extended selection data
        //    (endpoint nodes, offsets, and offset types), which is necessary on Android
        //    versions below API 36.1 where AccessibilityNodeInfoCompat.getSelection()
        //    returns null and extras only expose the offset types.
        // 2. createAccessibilityNodeInfo verifies that the AccessibilityNodeInfo attributes
        //    exposed to accessibility services are populated and that the root node's
        //    cache entry was properly invalidated when the selection changed.
        CriteriaHelper.pollUiThreadLongTimeout(
                null,
                () -> {
                    Object[] selection = mActivityTestRule.mWcax.getExtendedSelection(rootVvid);
                    Criteria.checkThat(PERFORM_ACTION_ERROR, selection, Matchers.notNullValue());
                    checkExtendedSelectionEndpoint(
                            "Start",
                            (AccessibilityNodeInfoCompat)
                                    selection[WebContentsAccessibilityImpl.EXT_SEL_START_NODE],
                            (int) selection[WebContentsAccessibilityImpl.EXT_SEL_START_OFFSET],
                            (int) selection[WebContentsAccessibilityImpl.EXT_SEL_START_OFFSET_TYPE],
                            expectedStartNodeId,
                            expectedStartOffset,
                            expectedStartOffsetType);
                    checkExtendedSelectionEndpoint(
                            "End",
                            (AccessibilityNodeInfoCompat)
                                    selection[WebContentsAccessibilityImpl.EXT_SEL_END_NODE],
                            (int) selection[WebContentsAccessibilityImpl.EXT_SEL_END_OFFSET],
                            (int) selection[WebContentsAccessibilityImpl.EXT_SEL_END_OFFSET_TYPE],
                            expectedEndNodeId,
                            expectedEndOffset,
                            expectedEndOffsetType);

                    // Verify that the values are also correctly read from the root node.
                    AccessibilityNodeInfoCompat rootNode = createAccessibilityNodeInfo(rootVvid);
                    Criteria.checkThat("Root node", rootNode, Matchers.notNullValue());
                    Criteria.checkThat(
                            "Start offset type in root extras",
                            rootNode.getExtras()
                                    .getInt(
                                            AccessibilityNodeInfoBuilder
                                                    .EXTRA_SELECTION_START_OFFSET_TYPE),
                            Matchers.is(expectedStartOffsetType));
                    Criteria.checkThat(
                            "End offset type in root extras",
                            rootNode.getExtras()
                                    .getInt(
                                            AccessibilityNodeInfoBuilder
                                                    .EXTRA_SELECTION_END_OFFSET_TYPE),
                            Matchers.is(expectedEndOffsetType));
                    SelectionCompat selectionCompat = rootNode.getSelection();
                    if (selectionCompat != null) {
                        Criteria.checkThat(
                                "Root selection start offset",
                                selectionCompat.getStart().getOffset(),
                                Matchers.is(expectedStartOffset));
                        Criteria.checkThat(
                                "Root selection start offset type",
                                selectionCompat.getStart().getOffsetType(),
                                Matchers.is(expectedStartOffsetType));
                        Criteria.checkThat(
                                "Root selection end offset",
                                selectionCompat.getEnd().getOffset(),
                                Matchers.is(expectedEndOffset));
                        Criteria.checkThat(
                                "Root selection end offset type",
                                selectionCompat.getEnd().getOffsetType(),
                                Matchers.is(expectedEndOffsetType));
                    }
                });
    }

    private static void checkExtendedSelectionEndpoint(
            String endpoint,
            AccessibilityNodeInfoCompat node,
            int offset,
            int offsetType,
            int expectedNodeId,
            int expectedOffset,
            int expectedOffsetType) {
        Criteria.checkThat(endpoint + " node", node, Matchers.notNullValue());
        Criteria.checkThat(
                endpoint + " node id",
                node.getUniqueId(),
                Matchers.is(String.valueOf(expectedNodeId)));
        Criteria.checkThat(endpoint + " offset", offset, Matchers.is(expectedOffset));
        Criteria.checkThat(endpoint + " offset type", offsetType, Matchers.is(expectedOffsetType));
        if (offsetType == OFFSET_TYPE_TEXT) {
            Criteria.checkThat(
                    endpoint + " node is text selectable",
                    node.isTextSelectable(),
                    Matchers.is(true));
        }
    }

    private void printAccessibilityNodeInfoTree() {
        Log.d(TAG, "AccessibilityNodeInfo tree:");
        String tree = mActivityTestRule.generateAccessibilityNodeInfoTree();
        for (String line : tree.split("\n")) {
            Log.d(TAG, line);
        }
    }

    // ------------------ Tests of WebContentsAccessibilityImpl methods ------------------ //

    /** Test that setNativeHelperForTesting works. */
    @Test
    @SmallTest
    public void testWCAIisWrappedByMock() throws Throwable {
        setupTestWithHTML("<button id='button' onclick='this.focus()'>Button</button>");

        executeJS("document.getElementById('button').click()");

        CriteriaHelper.pollUiThread(
                () -> {
                    try {
                        org.mockito.Mockito.verify(
                                        mActivityTestRule.getWebContentsAccessibility(),
                                        Mockito.atLeastOnce())
                                .sendAccessibilityEvent(
                                        org.mockito.ArgumentMatchers.anyInt(),
                                        org.mockito.ArgumentMatchers.anyInt());
                        return true;
                    } catch (Throwable e) {
                        return false;
                    }
                });
    }

    /** Ensure we throttle TYPE_WINDOW_CONTENT_CHANGED events for large tree updates. */
    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    @DisabledTest(message = "https://crbug.com/406871375")
    public void testMaxContentChangedEventsFired_default() throws Throwable {
        // Build a simple web page with complex visibility change.
        setupTestFromFile("content/test/data/android/type_window_content_changed_events.html");

        // Determine the current max events to fire.
        int maxEvents =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mActivityTestRule.mWcax.getMaxContentChangedEventsToFireForTesting());

        // Find the button node.
        int vvid = waitForNodeMatching(sClassNameMatcher, "android.widget.Button");
        mNodeInfo = createAccessibilityNodeInfo(vvid);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);
        Assert.assertEquals(NODE_TIMEOUT_ERROR, "Expand All", mNodeInfo.getText().toString());

        // Run JS code to expand comboboxes.
        executeJS("expandComboboxes()");

        // Poll until the JS method is confirmed to have finished.
        CriteriaHelper.pollUiThread(
                () -> {
                    return createAccessibilityNodeInfo(vvid).getText().toString().equals("Done");
                },
                NODE_TIMEOUT_ERROR);

        // Signal end of test
        mActivityTestRule.sendEndOfTestSignal();

        // Verify number of events processed, allow for multiple atomic updates.
        int eventCount = mTestData.getTypeWindowContentChangedCount();
        Assert.assertTrue(thresholdError(eventCount, maxEvents), eventCount <= (maxEvents * 3));
    }

    /**
     * Ensure we need to throttle TYPE_WINDOW_CONTENT_CHANGED events for some large tree updates.
     */
    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    public void testMaxContentChangedEventsFired_largeLimit() throws Throwable {
        // Build a simple web page with complex visibility change.
        setupTestFromFile("content/test/data/android/type_window_content_changed_events.html");

        // "Disable" event suppression by setting an arbitrarily high max events value.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mActivityTestRule.mWcax.setMaxContentChangedEventsToFireForTesting(
                                Integer.MAX_VALUE));

        // Find the button node.
        int vvid = waitForNodeMatching(sClassNameMatcher, "android.widget.Button");
        mNodeInfo = createAccessibilityNodeInfo(vvid);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);
        Assert.assertEquals(NODE_TIMEOUT_ERROR, "Expand All", mNodeInfo.getText().toString());

        // Run JS code to expand comboboxes.
        executeJS("expandComboboxes()");

        // Poll until the JS method is confirmed to have finished.
        CriteriaHelper.pollUiThread(
                () -> {
                    return createAccessibilityNodeInfo(vvid).getText().toString().equals("Done");
                },
                NODE_TIMEOUT_ERROR);

        // Signal end of test
        mActivityTestRule.sendEndOfTestSignal();

        // Verify number of events processed
        int eventCount = mTestData.getTypeWindowContentChangedCount();
        Assert.assertTrue(lowThresholdError(eventCount), eventCount > UNSUPPRESSED_EXPECTED_COUNT);
    }

    @Test
    @SmallTest
    @MinAndroidSdkLevel(Build.VERSION_CODES.TIRAMISU)
    @EnableFeatures(ContentFeatures.ACCESSIBILITY_REQUEST_SCOPED_CONTENT_CHANGED_EVENTS)
    public void testStaleNode_LabeledBy() throws Throwable {
        ThreadUtils.runOnUiThreadBlocking(
                () -> AccessibilityStateTestHelper.setIsAccessibilityToolPresentForTesting(true));

        // HTML from description.
        String html =
                """
                <html>
                  <body>
                    <span id="label1">Add Item</span>
                    <div id="info_panel_1">Status:OK</div>
                    <div id="info_panel_2">Items: 5</div>
                    <div id="info_panel_3">Ready</div>
                    <div id="button1" role="button" aria-labelledby="label1"></div>
                    <button id="trigger" onclick="update()"></button>
                    <script>
                      function update() {
                        document.getElementById("label1").textContent = "Remove Item";
                        document.getElementById("info_panel_1").textContent = "Status: Done";
                        document.getElementById("info_panel_2").textContent = "Items: 6";
                        document.getElementById("info_panel_3").textContent = "Processing...";
                      }
                    </script>
                  </body>
                </html>
                """;
        setupTestWithHTML(html);

        // To avoid targeting root node
        ThreadUtils.runOnUiThreadBlocking(
                () -> mActivityTestRule.mWcax.setMaxContentChangedEventsToFireForTesting(10));

        int label1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "label1");
        int infoPanel1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "info_panel_1");
        int infoPanel2Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "info_panel_2");
        int infoPanel3Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "info_panel_3");
        int buttonVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "button1");
        int triggerVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "trigger");

        mNodeInfo = createAccessibilityNodeInfo(buttonVvid);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);

        performActionOnUiThread(triggerVvid, ACTION_CLICK, null);

        // Poll until all events have been confirmed as received
        CriteriaHelper.pollUiThread(
                () -> {
                    // we expect to receive 5 events (1 for each node, even for button because of
                    // its dependency to the label)
                    return mTestData.getTypeWindowContentChangedCount() == 5;
                },
                WINDOW_CONTENT_CHANGED_EVENT_ERROR);

        // Signal end of test to trigger validation.
        mActivityTestRule.sendEndOfTestSignal();

        // Record histograms on UI thread to match experiment callback threading.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    var histogramWatcher =
                            HistogramWatcher.newBuilder()
                                    .expectIntRecord(
                                            ACCESSIBILITY_FAKE_CACHE_PERCENTAGE_STALE_NODES, 0)
                                    .build();
                    mActivityTestRule.mWcax.forceRecordFakeCacheHistogramsForTesting();
                    histogramWatcher.assertExpected();
                });
    }

    /** Test that UMA histograms are recorded for AX Mode Complete. */
    @Test
    @SmallTest
    public void testUMAHistograms_AXModeComplete() throws Throwable {
        // Build a simple web page with a few nodes to traverse.
        setupTestWithHTMLForCompleteMode(
                """
                <p>This is a test 1</p>
                <p>This is a test 2</p>
                <p>This is a test 3</p>
                """,
                true);

        // Set the relevant features and accessibility state.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AccessibilityStateTestHelper
                            .setIsComplexUserInteractionServiceEnabledForTesting(true);
                    AccessibilityStateTestHelper.setIsOnlyPasswordManagersEnabledForTesting(false);
                });

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(PERCENTAGE_DROPPED_HISTOGRAM, 0)
                        .expectIntRecord(PERCENTAGE_DROPPED_HISTOGRAM_AXMODE_COMPLETE, 0)
                        .expectNoRecords(PERCENTAGE_DROPPED_HISTOGRAM_AXMODE_FORM_CONTROLS)
                        .expectNoRecords(PERCENTAGE_DROPPED_HISTOGRAM_AXMODE_BASIC)
                        .expectIntRecord(EVENTS_DROPPED_HISTOGRAM, 0)
                        .expectNoRecords(ONE_HUNDRED_PERCENT_HISTOGRAM)
                        .expectNoRecords(ONE_HUNDRED_PERCENT_HISTOGRAM_AXMODE_COMPLETE)
                        .expectNoRecords(ONE_HUNDRED_PERCENT_HISTOGRAM_AXMODE_FORM_CONTROLS)
                        .expectNoRecords(ONE_HUNDRED_PERCENT_HISTOGRAM_AXMODE_BASIC)
                        .build();
        performHistogramActions();

        histogramWatcher.assertExpected();
    }

    /** Test that UMA histograms are recorded for AX Mode Form Controls. */
    @Test
    @SmallTest
    public void testUMAHistograms_AXModeFormControls() throws Throwable {
        // Build a simple web page with a few nodes to traverse.
        setupTestWithHTMLForFormControlsMode(
                """
                <p>This is a test 1</p>
                <p>This is a test 2</p>
                <p>This is a test 3</p>
                """,
                true);

        // Set the relevant features and accessibility state.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AccessibilityStateTestHelper
                            .setIsComplexUserInteractionServiceEnabledForTesting(false);
                    AccessibilityStateTestHelper.setIsOnlyPasswordManagersEnabledForTesting(true);
                });

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(PERCENTAGE_DROPPED_HISTOGRAM, 0)
                        .expectNoRecords(PERCENTAGE_DROPPED_HISTOGRAM_AXMODE_COMPLETE)
                        .expectIntRecord(PERCENTAGE_DROPPED_HISTOGRAM_AXMODE_FORM_CONTROLS, 0)
                        .expectNoRecords(PERCENTAGE_DROPPED_HISTOGRAM_AXMODE_BASIC)
                        .expectIntRecord(EVENTS_DROPPED_HISTOGRAM, 0)
                        .expectNoRecords(ONE_HUNDRED_PERCENT_HISTOGRAM)
                        .expectNoRecords(ONE_HUNDRED_PERCENT_HISTOGRAM_AXMODE_COMPLETE)
                        .expectNoRecords(ONE_HUNDRED_PERCENT_HISTOGRAM_AXMODE_FORM_CONTROLS)
                        .expectNoRecords(ONE_HUNDRED_PERCENT_HISTOGRAM_AXMODE_BASIC)
                        .build();

        performHistogramActions();

        histogramWatcher.assertExpected();
    }

    /** Test that UMA histograms are recorded for AX Mode Basic. */
    @Test
    @SmallTest
    public void testUMAHistograms_AXModeBasic() throws Throwable {
        // Build a simple web page with a few nodes to traverse.
        setupTestWithHTMLForBasicMode(
                """
                <p>This is a test 1</p>
                <p>This is a test 2</p>
                <p>This is a test 3</p>
                """,
                true);

        // Set the relevant features and screen reader state.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AccessibilityStateTestHelper
                            .setIsComplexUserInteractionServiceEnabledForTesting(false);
                    AccessibilityStateTestHelper.setIsOnlyPasswordManagersEnabledForTesting(false);
                });

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(PERCENTAGE_DROPPED_HISTOGRAM, 0)
                        .expectNoRecords(PERCENTAGE_DROPPED_HISTOGRAM_AXMODE_COMPLETE)
                        .expectNoRecords(PERCENTAGE_DROPPED_HISTOGRAM_AXMODE_FORM_CONTROLS)
                        .expectIntRecord(PERCENTAGE_DROPPED_HISTOGRAM_AXMODE_BASIC, 0)
                        .expectIntRecord(EVENTS_DROPPED_HISTOGRAM, 0)
                        .expectNoRecords(ONE_HUNDRED_PERCENT_HISTOGRAM)
                        .expectNoRecords(ONE_HUNDRED_PERCENT_HISTOGRAM_AXMODE_COMPLETE)
                        .expectNoRecords(ONE_HUNDRED_PERCENT_HISTOGRAM_AXMODE_FORM_CONTROLS)
                        .expectNoRecords(ONE_HUNDRED_PERCENT_HISTOGRAM_AXMODE_BASIC)
                        .build();

        performHistogramActions();

        histogramWatcher.assertExpected();
    }

    /**
     * Test that UMA histograms are recorded for AX Mode Complete when 100% of events are dropped.
     */
    @Test
    @SmallTest
    public void testUMAHistograms_AXModeComplete_100Percent() throws Throwable {
        // Build a simple web page with a few nodes to traverse.
        setupTestWithHTMLForCompleteMode(
                """
                <p>This is a test 1</p>
                <p>This is a test 2</p>
                <p>This is a test 3</p>
                """,
                false);

        // Set the relevant features and screen reader state, set event type masks to empty.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AccessibilityStateTestHelper.setEventMaskForTesting(EVENT_TYPE_MASK_NONE);
                    AccessibilityStateTestHelper
                            .setIsComplexUserInteractionServiceEnabledForTesting(true);
                    AccessibilityStateTestHelper.setIsOnlyPasswordManagersEnabledForTesting(false);
                });

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(PERCENTAGE_DROPPED_HISTOGRAM, 100)
                        .expectIntRecord(PERCENTAGE_DROPPED_HISTOGRAM_AXMODE_COMPLETE, 100)
                        .expectNoRecords(PERCENTAGE_DROPPED_HISTOGRAM_AXMODE_FORM_CONTROLS)
                        .expectNoRecords(PERCENTAGE_DROPPED_HISTOGRAM_AXMODE_BASIC)
                        .expectIntRecord(EVENTS_DROPPED_HISTOGRAM, 3)
                        .expectIntRecord(ONE_HUNDRED_PERCENT_HISTOGRAM, 3)
                        .expectIntRecord(ONE_HUNDRED_PERCENT_HISTOGRAM_AXMODE_COMPLETE, 3)
                        .expectNoRecords(ONE_HUNDRED_PERCENT_HISTOGRAM_AXMODE_FORM_CONTROLS)
                        .expectNoRecords(ONE_HUNDRED_PERCENT_HISTOGRAM_AXMODE_BASIC)
                        .build();

        performHistogramActions();

        histogramWatcher.assertExpected();
    }

    /**
     * Test that UMA histograms are recorded for AX Mode Form Controls when 100% of events are
     * dropped.
     */
    @Test
    @SmallTest
    public void testUMAHistograms_AXModeFormControls_100Percent() throws Throwable {
        // Build a simple web page with a few nodes to traverse.
        setupTestWithHTMLForFormControlsMode(
                """
                <p>This is a test 1</p>
                <p>This is a test 2</p>
                <p>This is a test 3</p>
                """,
                false);

        // Set the relevant features and screen reader state, set event type masks to empty.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AccessibilityStateTestHelper.setEventMaskForTesting(EVENT_TYPE_MASK_NONE);
                    AccessibilityStateTestHelper
                            .setIsComplexUserInteractionServiceEnabledForTesting(false);
                    AccessibilityStateTestHelper.setIsOnlyPasswordManagersEnabledForTesting(true);
                });

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(PERCENTAGE_DROPPED_HISTOGRAM, 100)
                        .expectNoRecords(PERCENTAGE_DROPPED_HISTOGRAM_AXMODE_COMPLETE)
                        .expectIntRecord(PERCENTAGE_DROPPED_HISTOGRAM_AXMODE_FORM_CONTROLS, 100)
                        .expectNoRecords(PERCENTAGE_DROPPED_HISTOGRAM_AXMODE_BASIC)
                        .expectIntRecord(EVENTS_DROPPED_HISTOGRAM, 3)
                        .expectIntRecord(ONE_HUNDRED_PERCENT_HISTOGRAM, 3)
                        .expectNoRecords(ONE_HUNDRED_PERCENT_HISTOGRAM_AXMODE_COMPLETE)
                        .expectIntRecord(ONE_HUNDRED_PERCENT_HISTOGRAM_AXMODE_FORM_CONTROLS, 3)
                        .expectNoRecords(ONE_HUNDRED_PERCENT_HISTOGRAM_AXMODE_BASIC)
                        .build();

        performHistogramActions();

        histogramWatcher.assertExpected();
    }

    /** Test that UMA histograms are recorded for AX Mode Basic when 100% of events are dropped. */
    @Test
    @SmallTest
    public void testUMAHistograms_AXModeBasic_100Percent() throws Throwable {
        // Build a simple web page with a few nodes to traverse.
        setupTestWithHTMLForBasicMode(
                """
                <p>This is a test 1</p>
                <p>This is a test 2</p>
                <p>This is a test 3</p>
                """,
                false);

        // Set the relevant features and screen reader state, set event type masks to empty.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AccessibilityStateTestHelper.setEventMaskForTesting(EVENT_TYPE_MASK_NONE);
                    AccessibilityStateTestHelper
                            .setIsComplexUserInteractionServiceEnabledForTesting(false);
                    AccessibilityStateTestHelper.setIsOnlyPasswordManagersEnabledForTesting(false);
                });

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(PERCENTAGE_DROPPED_HISTOGRAM, 100)
                        .expectNoRecords(PERCENTAGE_DROPPED_HISTOGRAM_AXMODE_COMPLETE)
                        .expectNoRecords(PERCENTAGE_DROPPED_HISTOGRAM_AXMODE_FORM_CONTROLS)
                        .expectIntRecord(PERCENTAGE_DROPPED_HISTOGRAM_AXMODE_BASIC, 100)
                        .expectIntRecord(EVENTS_DROPPED_HISTOGRAM, 3)
                        .expectIntRecord(ONE_HUNDRED_PERCENT_HISTOGRAM, 3)
                        .expectNoRecords(ONE_HUNDRED_PERCENT_HISTOGRAM_AXMODE_COMPLETE)
                        .expectNoRecords(ONE_HUNDRED_PERCENT_HISTOGRAM_AXMODE_FORM_CONTROLS)
                        .expectIntRecord(ONE_HUNDRED_PERCENT_HISTOGRAM_AXMODE_BASIC, 3)
                        .build();

        performHistogramActions();

        histogramWatcher.assertExpected();
    }

    @Test
    @SmallTest
    public void testAccessibilityFocusOnscreenDoesNotScroll() throws Throwable {
        // Build a simple page with a button at the top (fully onscreen).
        setupTestWithHTML("<button id='button'>Target Button</button>");

        int buttonVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "button");

        // Perform accessibility focus action.
        performActionOnUiThread(buttonVvid, ACTION_ACCESSIBILITY_FOCUS, null);

        mActivityTestRule.sendEndOfTestSignal();

        String results = mActivityTestRule.getTrackerResults();
        // We expect focus events but NO scroll events!
        Assert.assertFalse(
                "Focusing an onscreen node should not trigger scrolling:\n" + results,
                results.contains("TYPE_VIEW_SCROLLED"));
    }

    @Test
    @SmallTest
    public void testAccessibilityFocusDoesNotScrollToTop() throws Throwable {
        // Build a very tall page with a button at the bottom.
        setupTestWithHTML(
                """
                <div style="height: 2000px;"></div>
                <button id="button">Request Samsung Pay notification</button>
                """);

        int buttonVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "button");

        // Initial scroll Y should be 0.
        Assert.assertEquals(0f, mActivityTestRule.mWcax.getScrollYForTesting(), 0.01f);

        // Perform accessibility focus action.
        performActionOnUiThread(buttonVvid, ACTION_ACCESSIBILITY_FOCUS, null);

        // Poll until scroll Y is updated. If it over-scrolls to top, scroll Y will remain 0.
        // If it scrolls correctly to make visible, scroll Y will become > 0.
        CriteriaHelper.pollUiThread(
                () -> {
                    return mActivityTestRule.mWcax.getScrollYForTesting() > 0f;
                },
                "Expected view to scroll down to make button visible.");
    }

    @Test
    @SmallTest
    public void testAccessibilityFocusPartiallyOffscreenBottomScrollsIntoView() throws Throwable {
        // Build a page where a target element's top edge is visible near the bottom of the
        // viewport (`90vh`) and its height (`20vh`) extends below the viewport (`110vh`), with
        // trailing content below so the page has room to scroll further down and center the target.
        setupTestWithHTML(
                """
                <body style="margin: 0;">
                  <div style="height: 90vh;"></div>
                  <div id="target" style="height: 20vh; background: red;">Partially offscreen</div>
                  <div style="height: 200vh;"></div>
                </body>
                """);

        int targetVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "target");
        mNodeInfo = createAccessibilityNodeInfo(targetVvid);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);
        Rect initialBounds = new Rect();
        mNodeInfo.getBoundsInScreen(initialBounds);

        // Initial scroll Y should be 0.
        Assert.assertEquals(0f, mActivityTestRule.mWcax.getScrollYForTesting(), 0.01f);

        // Perform accessibility focus action.
        performActionOnUiThread(targetVvid, ACTION_ACCESSIBILITY_FOCUS, null);

        // Poll until scroll Y centers the target in the viewport (`scrollY ~= 50vh`), rather than
        // stopping as soon as the bottom edge enters the viewport (`scrollY ~= 10vh`).
        CriteriaHelper.pollUiThread(
                () -> {
                    float scrollY = mActivityTestRule.mWcax.getScrollYForTesting();
                    Criteria.checkThat(scrollY, Matchers.greaterThan(0f));
                    Rect currentBounds = new Rect();
                    AccessibilityNodeInfoCompat info = createAccessibilityNodeInfo(targetVvid);
                    Criteria.checkThat(info, Matchers.notNullValue());
                    info.getBoundsInScreen(currentBounds);
                    // `#target` has height `20vh`. When centered in the viewport, `#target`'s top
                    // moves up by `50vh` (`2.5 * height`), whereas `kClosestEdge` only moves
                    // `#target`'s top up by `10vh` (`0.5 * height`).
                    Criteria.checkThat(
                            initialBounds.top - currentBounds.top,
                            Matchers.greaterThan(initialBounds.height() * 2));
                });
    }

    /**
     * Test that UMA histograms are recorded for the cache statistics, including the max number of
     * nodes stored in the cache, and percentage of requests retrieved from the cache.
     */
    @Test
    @SmallTest
    @DisableFeatures(ContentFeatures.ACCESSIBILITY_DEPRECATE_JAVA_NODE_CACHE)
    public void testUMAHistograms_Cache() throws Throwable {
        // Build a simple web page with a few nodes to traverse.
        setupTestWithHTML(
                """
                <p>This is a test 1</p>
                <p>This is a test 2</p>
                <p>This is a test 3</p>
                """);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(CACHE_MAX_NODES_HISTOGRAM, 4)
                        .expectAnyRecord(CACHE_PERCENTAGE_RETRIEVED_FROM_CACHE_HISTOGRAM)
                        .build();

        performHistogramActions();

        histogramWatcher.assertExpected();
    }

    /**
     * Test that UMA histograms are recorded when an instance has disabled/re-enabled accessibility
     * with the Auto-disable Accessibility feature.
     */
    @Test
    @SmallTest
    public void testUMAHistograms_AutoDisableAccessibilityV2() throws Throwable {
        setupTestWithHTML("<p>This is a test</p>");
        waitForNodeMatching(sTextMatcher, "This is a test");

        // Explicitly enable auto-disable capabilities for this test.
        mActivityTestRule.mWcax.setIsAutoDisableAccessibilityCandidateForTesting(true);

        // The test suite always initializes native, so first we will disable it manually.
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectAnyRecord(AUTO_DISABLE_ACCESSIBILITY_ENABLED_TIME_INITIAL)
                        .expectAnyRecord(AUTO_DISABLE_ACCESSIBILITY_DISABLE_METHOD_CALLED_INITIAL)
                        .expectAnyRecord(USAGE_NATIVE_INITIALIZED_TIME)
                        .expectNoRecords(USAGE_ACCESSIBILITY_ALWAYS_ON_TIME)
                        .expectNoRecords(AUTO_DISABLE_ACCESSIBILITY_ENABLED_TIME_SUCCESSIVE)
                        .expectNoRecords(
                                AUTO_DISABLE_ACCESSIBILITY_DISABLE_METHOD_CALLED_SUCCESSIVE)
                        .expectNoRecords(USAGE_FOREGROUND_TIME)
                        .build();

        // The test suite always initializes native, so mock a call to disable accessibility. We
        // must update AccessibilityStateTestHelper to ensure the AXMode is propagated through to
        // C++.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivityTestRule.mWcax.forceAutoDisableAccessibilityForTesting();
                    AccessibilityStateTestHelper.setIsAnyAccessibilityServiceEnabledForTesting(
                            false);
                    AccessibilityStateTestHelper
                            .setIsComplexUserInteractionServiceEnabledForTesting(false);
                });

        // Assert that we record initial enabled time and that disabled was called once.
        histogramWatcher.assertExpected();

        histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectAnyRecord(AUTO_DISABLE_ACCESSIBILITY_DISABLED_TIME_INITIAL)
                        .expectAnyRecord(AUTO_DISABLE_ACCESSIBILITY_REENABLE_METHOD_CALLED_INITIAL)
                        .expectNoRecords(USAGE_FOREGROUND_TIME)
                        .expectNoRecords(USAGE_NATIVE_INITIALIZED_TIME)
                        .expectNoRecords(USAGE_ACCESSIBILITY_ALWAYS_ON_TIME)
                        .expectNoRecords(AUTO_DISABLE_ACCESSIBILITY_DISABLED_TIME_SUCCESSIVE)
                        .expectNoRecords(
                                AUTO_DISABLE_ACCESSIBILITY_REENABLE_METHOD_CALLED_SUCCESSIVE)
                        .build();

        // To re-enable native accessibility, we need to make a request from the framework.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AccessibilityStateTestHelper
                            .setIsComplexUserInteractionServiceEnabledForTesting(true);
                    AccessibilityStateTestHelper.setIsAnyAccessibilityServiceEnabledForTesting(
                            true);
                    mActivityTestRule.mWcax.getAccessibilityNodeProvider();
                });

        // Assert that we record initial disabled time and that re-enabled was called once.
        histogramWatcher.assertExpected();

        // We can disable accessibility again, and see entries in the 'successive' histograms.
        histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(AUTO_DISABLE_ACCESSIBILITY_ENABLED_TIME_INITIAL)
                        .expectNoRecords(AUTO_DISABLE_ACCESSIBILITY_DISABLE_METHOD_CALLED_INITIAL)
                        .expectAnyRecord(USAGE_NATIVE_INITIALIZED_TIME)
                        .expectNoRecords(USAGE_ACCESSIBILITY_ALWAYS_ON_TIME)
                        .expectAnyRecord(AUTO_DISABLE_ACCESSIBILITY_ENABLED_TIME_SUCCESSIVE)
                        .expectAnyRecord(
                                AUTO_DISABLE_ACCESSIBILITY_DISABLE_METHOD_CALLED_SUCCESSIVE)
                        .expectNoRecords(USAGE_FOREGROUND_TIME)
                        .build();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivityTestRule.mWcax.forceAutoDisableAccessibilityForTesting();
                    AccessibilityStateTestHelper
                            .setIsComplexUserInteractionServiceEnabledForTesting(false);
                    AccessibilityStateTestHelper.setIsAnyAccessibilityServiceEnabledForTesting(
                            false);
                });
        histogramWatcher.assertExpected();

        // Finally re-enable accessibility again to verify 'successive' histograms.
        histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(AUTO_DISABLE_ACCESSIBILITY_DISABLED_TIME_INITIAL)
                        .expectNoRecords(AUTO_DISABLE_ACCESSIBILITY_REENABLE_METHOD_CALLED_INITIAL)
                        .expectNoRecords(USAGE_FOREGROUND_TIME)
                        .expectNoRecords(USAGE_NATIVE_INITIALIZED_TIME)
                        .expectNoRecords(USAGE_ACCESSIBILITY_ALWAYS_ON_TIME)
                        .expectAnyRecord(AUTO_DISABLE_ACCESSIBILITY_DISABLED_TIME_SUCCESSIVE)
                        .expectAnyRecord(
                                AUTO_DISABLE_ACCESSIBILITY_REENABLE_METHOD_CALLED_SUCCESSIVE)
                        .build();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AccessibilityStateTestHelper
                            .setIsComplexUserInteractionServiceEnabledForTesting(true);
                    AccessibilityStateTestHelper.setIsAnyAccessibilityServiceEnabledForTesting(
                            true);
                    mActivityTestRule.mWcax.getAccessibilityNodeProvider();
                });
        histogramWatcher.assertExpected();
    }

    /**
     * Test that UMA histograms are recorded when a node receives accessibility focus, and that
     * there are text boxes included in the resulting AXTreeUpdates.
     */
    @Test
    @SmallTest
    public void testUMAHistograms_InlineTextBoxes() throws Throwable {
        setupTestWithHTML("<p>This is a test</p>");

        int paragraphId = waitForNodeMatching(sTextMatcher, "This is a test");
        mNodeInfo = createAccessibilityNodeInfo(paragraphId);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);
        Assert.assertEquals(NODE_TIMEOUT_ERROR, "This is a test", mNodeInfo.getText().toString());

        // Set the relevant features and accessibility state.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AccessibilityStateTestHelper
                            .setIsComplexUserInteractionServiceEnabledForTesting(true);
                    AccessibilityStateTestHelper.setIsOnlyPasswordManagersEnabledForTesting(false);
                });

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(ACCESSIBILITY_INLINE_TEXT_BOXES_BUNDLE, 3)
                        .expectIntRecord(ACCESSIBILITY_INLINE_TEXT_BOXES_COUNT, 1)
                        .build();

        performActionOnUiThread(paragraphId, ACTION_ACCESSIBILITY_FOCUS, new Bundle());

        // Send end of test signal.
        mActivityTestRule.sendEndOfTestSignal();

        // Assert that we recorded histograms and there was a count present.
        histogramWatcher.assertExpected();
    }

    /**
     * Test that UMA histograms are recorded for the total time an instance spends construction
     * nodes in the createAccessibilityNodeInfo method.
     */
    @Test
    @SmallTest
    public void testUMAHistograms_createAccessibilityNodeInfoTotalTime() throws Throwable {
        setupTestWithHTML("<p>This is a test</p><input type='text'/><div>Generic node</div>");

        int paragraphId = waitForNodeMatching(sTextMatcher, "This is a test");
        int inputId = waitForNodeMatching(sInputTypeMatcher, InputType.TYPE_CLASS_TEXT);
        int divId = waitForNodeMatching(sTextMatcher, "Generic node");
        mNodeInfo = createAccessibilityNodeInfo(paragraphId);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);
        Assert.assertEquals(NODE_TIMEOUT_ERROR, "This is a test", mNodeInfo.getText().toString());

        // Set the relevant features and accessibility state.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AccessibilityStateTestHelper
                            .setIsComplexUserInteractionServiceEnabledForTesting(true);
                    AccessibilityStateTestHelper.setIsOnlyPasswordManagersEnabledForTesting(false);
                });

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectAnyRecordTimes(
                                ACCESSIBILITY_CREATE_ACCESSIBILITY_NODE_INFO_TOTAL_TIME, 1)
                        .build();

        mNodeInfo = createAccessibilityNodeInfo(paragraphId);
        mNodeInfo = createAccessibilityNodeInfo(inputId);
        mNodeInfo = createAccessibilityNodeInfo(divId);

        // Send end of test signal.
        mActivityTestRule.sendEndOfTestSignal();

        mActivityTestRule.mWcax
                .forceRecordCreateAccessibilityNodeInfoTotalTimeHistogramsForTesting();

        // Assert that we recorded histograms and there was a count present.
        histogramWatcher.assertExpected();
    }

    /**
     * Test that UMA histograms are recorded for the time it takes for a node to receive
     * accessibility focus.
     */
    @Test
    @SmallTest
    public void testUMAHistograms_timeToFirstAccessibilityFocus() throws Throwable {
        setupTestWithHTML("<p>This is a test</p>");

        int paragraphId = waitForNodeMatching(sTextMatcher, "This is a test");
        mNodeInfo = createAccessibilityNodeInfo(paragraphId);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);
        Assert.assertEquals(NODE_TIMEOUT_ERROR, "This is a test", mNodeInfo.getText().toString());

        // Set the relevant features and accessibility state.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AccessibilityStateTestHelper.setIsKnownScreenReaderEnabledForTesting(true);
                    AccessibilityStateTestHelper.setIsOnlyPasswordManagersEnabledForTesting(false);
                    AccessibilityStateTestHelper.setServiceIdsForTesting(
                            SAMSUNG_TALKBACK_PACKAGE_NAME + "/.TalkbackService", true);
                });

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectAnyRecordTimes(ACCESSIBILITY_TIME_UNTIL_FIRST_ACCESSIBILITY_FOCUS, 1)
                        .build();

        focusNode(paragraphId);

        // Send end of test signal.
        mActivityTestRule.sendEndOfTestSignal();

        // Assert that we recorded histograms and there was a count present.
        histogramWatcher.assertExpected();
    }

    /** Test that the {resetFocus} method performs as expected with accessibility enabled. */
    @Test
    @SmallTest
    public void testResetFocus() throws Throwable {
        // Setup test page with example paragraphs.
        setupTestWithHTML("<p id='id1'>Example Paragraph 1</p><p>Example Paragraph 2</p>");

        // Find the root node, and a paragraph node, then focus the paragraph.
        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "id1");
        AccessibilityNodeInfoCompat rootNodeInfo = createAccessibilityNodeInfo(rootVvid);
        mNodeInfo = createAccessibilityNodeInfo(vvid);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, rootNodeInfo);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);

        focusNode(vvid);
        mNodeInfo = createAccessibilityNodeInfo(vvid);

        // Verify the root is not focused, and the paragraph is focused.
        Assert.assertFalse(FOCUSING_ERROR, rootNodeInfo.isAccessibilityFocused());
        Assert.assertTrue(FOCUSING_ERROR, mNodeInfo.isAccessibilityFocused());

        // Use the public {resetFocus} method and verify focus has been removed.
        ThreadUtils.runOnUiThreadBlocking(() -> mActivityTestRule.mWcax.resetFocus());
        CriteriaHelper.pollUiThread(
                () -> !createAccessibilityNodeInfo(vvid).isAccessibilityFocused());
        rootNodeInfo = createAccessibilityNodeInfo(rootVvid);
        mNodeInfo = createAccessibilityNodeInfo(vvid);

        Assert.assertFalse(FOCUSING_ERROR, rootNodeInfo.isAccessibilityFocused());
        Assert.assertFalse(FOCUSING_ERROR, mNodeInfo.isAccessibilityFocused());
    }

    /** Test restoring focus of the latest focused element with the {restoreFocus} method. */
    @Test
    @SmallTest
    public void testRestoreFocus() throws Throwable {
        // Setup test page with example paragraphs.
        setupTestWithHTML("<input id='id1'><input id='id2'>");

        // Find the root node, and a paragraph node, then focus the paragraph.
        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int vvid1 = waitForNodeMatching(sViewIdResourceNameMatcher, "id1");
        int vvid2 = waitForNodeMatching(sViewIdResourceNameMatcher, "id2");

        Assert.assertNotNull(NODE_TIMEOUT_ERROR, createAccessibilityNodeInfo(rootVvid));
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, createAccessibilityNodeInfo(vvid1));
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, createAccessibilityNodeInfo(vvid2));

        Assert.assertFalse(
                FOCUSING_ERROR, createAccessibilityNodeInfo(vvid1).isAccessibilityFocused());
        focusNode(vvid1);

        // Reset focus explicitly.
        ThreadUtils.runOnUiThreadBlocking(() -> mActivityTestRule.mWcax.resetFocus());
        CriteriaHelper.pollUiThread(
                () -> !createAccessibilityNodeInfo(vvid1).isAccessibilityFocused());

        // Restore focus, verify that it gets back.
        ThreadUtils.runOnUiThreadBlocking(() -> mActivityTestRule.mWcax.restoreFocus());
        CriteriaHelper.pollUiThread(
                () -> createAccessibilityNodeInfo(vvid1).isAccessibilityFocused());

        focusNode(vvid1);
        focusNode(vvid2);

        // Reset focus by performing an action, it covers one more way of losing focus.
        Assert.assertTrue(
                performActionOnUiThread(
                        vvid2,
                        ACTION_CLEAR_ACCESSIBILITY_FOCUS,
                        null,
                        () -> !createAccessibilityNodeInfo(vvid2).isAccessibilityFocused()));

        // Restore focus, verify that the second (latest focused) element gets focus.
        ThreadUtils.runOnUiThreadBlocking(() -> mActivityTestRule.mWcax.restoreFocus());
        CriteriaHelper.pollUiThread(
                () -> createAccessibilityNodeInfo(vvid2).isAccessibilityFocused());
    }

    /**
     * Tests that Auto-disable Accessibility timers are not set for instances that are not
     * candidates for the feature (e.g. WebView, CCT).
     */
    @Test
    @SmallTest
    public void testAutoDisableAccessibility_candidatesCheck() throws Throwable {
        setupTestWithHTML("<p>This is a test</p>");
        waitForNodeMatching(sTextMatcher, "This is a test");

        // Set this instance as not a candidate.
        mActivityTestRule.mWcax.setIsAutoDisableAccessibilityCandidateForTesting(false);

        // Changing the accessibility state will refresh the native state.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AccessibilityStateTestHelper.setIsTextShowPasswordEnabledForTesting(true);
                });

        Assert.assertFalse(mActivityTestRule.mWcax.hasAnyPendingTimersForTesting());
    }

    /**
     * Tests that requesting an AccessibilityNodeProvider initializes native accessibility only when
     * an accessibility service or password manager is enabled (e.g. not when only UiAutomation
     * queries the view hierarchy).
     */
    @Test
    @SmallTest
    public void testGetAccessibilityNodeProvider_initializesNativeOnlyWithClients() {
        mActivityTestRule.launchContentShellWithUrl(
                UrlUtils.encodeHtmlDataUri("<p>This is a test</p>"));
        mActivityTestRule.waitForActiveShellToBeDoneLoading();
        mActivityTestRule.mockWebContentsAccessibilityImpl();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    WebContentsAccessibilityImpl wcax =
                            mActivityTestRule.getWebContentsAccessibility();
                    mActivityTestRule.mWcax = wcax;
                    wcax.setIsAutoDisableAccessibilityCandidateForTesting(true);

                    AccessibilityStateTestHelper.setIsOnlyPasswordManagersEnabledForTesting(false);
                    AccessibilityStateTestHelper.setIsAnyAccessibilityServiceEnabledForTesting(
                            false);
                    Assert.assertNull(wcax.getAccessibilityNodeProviderCompat());
                    Assert.assertFalse(wcax.isNativeInitialized());

                    // Returns null since the root manager is not connected yet.
                    AccessibilityStateTestHelper.setIsOnlyPasswordManagersEnabledForTesting(true);
                    Assert.assertNull(wcax.getAccessibilityNodeProviderCompat());
                    Assert.assertTrue(wcax.isNativeInitialized());
                });
    }

    /**
     * Tests that --force-renderer-accessibility exempts an auto-disable candidate from the client
     * check in getAccessibilityNodeProviderCompat() and does not schedule an auto-disable timer.
     */
    @Test
    @SmallTest
    @CommandLineFlags.Add({AccessibilitySwitches.FORCE_RENDERER_ACCESSIBILITY})
    public void testGetAccessibilityNodeProvider_forceRendererAccessibilityBypassesClientCheck() {
        mActivityTestRule.launchContentShellWithUrl(
                UrlUtils.encodeHtmlDataUri("<p>This is a test</p>"));
        mActivityTestRule.waitForActiveShellToBeDoneLoading();
        mActivityTestRule.mockWebContentsAccessibilityImpl();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    WebContentsAccessibilityImpl wcax =
                            mActivityTestRule.getWebContentsAccessibility();
                    mActivityTestRule.mWcax = wcax;
                    wcax.setIsAutoDisableAccessibilityCandidateForTesting(true);

                    AccessibilityStateTestHelper.setIsOnlyPasswordManagersEnabledForTesting(false);
                    AccessibilityStateTestHelper.setIsAnyAccessibilityServiceEnabledForTesting(
                            false);
                    Assert.assertFalse(wcax.isNativeInitialized());
                    wcax.getAccessibilityNodeProviderCompat();
                    Assert.assertTrue(wcax.isNativeInitialized());
                });

        CriteriaHelper.pollUiThread(
                () -> mActivityTestRule.mWcax.getAccessibilityNodeProviderCompat() != null);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AccessibilityStateTestHelper.setIsAnyAccessibilityServiceEnabledForTesting(
                            false);
                    Assert.assertFalse(mActivityTestRule.mWcax.hasAnyPendingTimersForTesting());
                });
    }

    /**
     * Tests that --disable-renderer-accessibility overrides --force-renderer-accessibility when
     * both switches are present, so getAccessibilityNodeProviderCompat() returns null without
     * initializing native.
     */
    @Test
    @SmallTest
    @CommandLineFlags.Add({
        AccessibilitySwitches.FORCE_RENDERER_ACCESSIBILITY,
        AccessibilitySwitches.DISABLE_RENDERER_ACCESSIBILITY
    })
    public void testGetAccessibilityNodeProvider_disableRendererAccessibilityOverridesForce() {
        mActivityTestRule.launchContentShellWithUrl(
                UrlUtils.encodeHtmlDataUri("<p>This is a test</p>"));
        mActivityTestRule.waitForActiveShellToBeDoneLoading();
        mActivityTestRule.mockWebContentsAccessibilityImpl();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    WebContentsAccessibilityImpl wcax =
                            mActivityTestRule.getWebContentsAccessibility();
                    wcax.setIsAutoDisableAccessibilityCandidateForTesting(true);

                    AccessibilityStateTestHelper.setIsOnlyPasswordManagersEnabledForTesting(false);
                    AccessibilityStateTestHelper.setIsAnyAccessibilityServiceEnabledForTesting(
                            false);
                    Assert.assertFalse(wcax.isNativeInitialized());
                    Assert.assertNull(wcax.getAccessibilityNodeProviderCompat());
                    Assert.assertFalse(wcax.isNativeInitialized());
                });
    }

    /**
     * Tests that once accessibility is auto-disabled and no accessibility services or password
     * managers are enabled, neither refreshing native state nor requesting an
     * AccessibilityNodeProvider re-enables renderer accessibility or sets an AXMode.
     */
    @Test
    @SmallTest
    public void testAutoDisableAccessibility_noClientsDoesNotReEnableOrSetAXMode()
            throws Throwable {
        setupTestWithHTML("<p>This is a test</p>");
        waitForNodeMatching(sTextMatcher, "This is a test");

        mActivityTestRule.mWcax.setIsAutoDisableAccessibilityCandidateForTesting(true);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(AUTO_DISABLE_ACCESSIBILITY_REENABLE_METHOD_CALLED_INITIAL)
                        .build();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    WebContentsAccessibilityImpl wcax = mActivityTestRule.mWcax;
                    wcax.forceAutoDisableAccessibilityForTesting();
                    Assert.assertFalse(wcax.hasScopedAXModeForTesting());

                    // The state change refreshes native state, which must not restore an AXMode.
                    AccessibilityStateTestHelper.setIsAnyAccessibilityServiceEnabledForTesting(
                            false);
                    Assert.assertFalse(wcax.hasScopedAXModeForTesting());

                    // Nor may requesting the node provider.
                    Assert.assertNull(wcax.getAccessibilityNodeProviderCompat());
                    Assert.assertFalse(wcax.hasScopedAXModeForTesting());
                });

        histogramWatcher.assertExpected();

        // Non-candidates (e.g. WebView) re-enable and restore basic AXMode even without services.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivityTestRule.mWcax.setIsAutoDisableAccessibilityCandidateForTesting(false);
                    mActivityTestRule.mWcax.getAccessibilityNodeProviderCompat();
                    Assert.assertTrue(mActivityTestRule.mWcax.hasScopedAXModeForTesting());
                });
    }

    /**
     * Tests that re-enabling renderer accessibility after an auto-disable restores the AXMode that
     * was cleared when disabling.
     */
    @Test
    @SmallTest
    public void testAutoDisableAccessibility_reEnableRestoresAXMode() throws Throwable {
        setupTestWithHTML("<p>This is a test</p>");
        waitForNodeMatching(sTextMatcher, "This is a test");

        mActivityTestRule.mWcax.setIsAutoDisableAccessibilityCandidateForTesting(true);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    WebContentsAccessibilityImpl wcax = mActivityTestRule.mWcax;
                    wcax.forceAutoDisableAccessibilityForTesting();
                    Assert.assertFalse(wcax.hasScopedAXModeForTesting());

                    // Refreshing native state while auto-disabled (even with a service enabled)
                    // must not restore the AXMode before renderer accessibility is re-enabled.
                    // Note: AccessibilityStateTestHelper notifies AccessibilityState listeners
                    // (and thus calls refreshNativeState()) synchronously on the calling thread.
                    AccessibilityStateTestHelper.setIsAnyAccessibilityServiceEnabledForTesting(
                            false);
                    AccessibilityStateTestHelper.setIsAnyAccessibilityServiceEnabledForTesting(
                            true);
                    Assert.assertFalse(wcax.hasScopedAXModeForTesting());

                    // Requesting the node provider re-enables renderer accessibility and restores
                    // the AXMode.
                    wcax.getAccessibilityNodeProviderCompat();
                    Assert.assertTrue(wcax.hasScopedAXModeForTesting());
                });
    }

    // ------------------ Tests of AccessibilityNodeInfo caching mechanism ------------------ //

    /**
     * Test our internal cache of |AccessibilityNodeInfo| objects for proper focus/action updates.
     */
    @Test
    @SmallTest
    public void testNodeInfoCache_AccessibilityFocusAndActions() throws Throwable {
        // Build a simple web page with two paragraphs that can be focused.
        setupTestWithHTML(
                """
                <div>
                  <p>Example Paragraph 1</p>
                  <p>Example Paragraph 2</p>
                </div>
                """);

        // Define our root node and paragraph node IDs by looking for their text.
        int vvIdP1 = waitForNodeMatching(sTextMatcher, "Example Paragraph 1");
        int vvIdP2 = waitForNodeMatching(sTextMatcher, "Example Paragraph 2");

        // Get the |AccessibilityNodeInfoCompat| objects for our nodes.
        AccessibilityNodeInfoCompat nodeInfoP1 = createAccessibilityNodeInfo(vvIdP1);
        AccessibilityNodeInfoCompat nodeInfoP2 = createAccessibilityNodeInfo(vvIdP2);

        // Assert we have the correct nodes.
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfoP1);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfoP2);

        // Assert neither node has been focused, and both have a accessibility focusable action.
        Assert.assertFalse(nodeInfoP1.isAccessibilityFocused());
        Assert.assertFalse(nodeInfoP2.isAccessibilityFocused());
        Assert.assertTrue(nodeInfoP1.getActionList().contains(ACTION_ACCESSIBILITY_FOCUS));
        Assert.assertFalse(nodeInfoP1.getActionList().contains(ACTION_CLEAR_ACCESSIBILITY_FOCUS));
        Assert.assertTrue(nodeInfoP2.getActionList().contains(ACTION_ACCESSIBILITY_FOCUS));
        Assert.assertFalse(nodeInfoP2.getActionList().contains(ACTION_CLEAR_ACCESSIBILITY_FOCUS));

        // Now focus each paragraph in turn and check available actions.
        focusNode(vvIdP1);
        nodeInfoP1 = createAccessibilityNodeInfo(vvIdP1);
        nodeInfoP2 = createAccessibilityNodeInfo(vvIdP2);
        Assert.assertTrue(nodeInfoP1.isAccessibilityFocused());
        Assert.assertFalse(nodeInfoP1.getActionList().contains(ACTION_ACCESSIBILITY_FOCUS));
        Assert.assertTrue(nodeInfoP1.getActionList().contains(ACTION_CLEAR_ACCESSIBILITY_FOCUS));
        Assert.assertFalse(nodeInfoP2.isAccessibilityFocused());
        Assert.assertTrue(nodeInfoP2.getActionList().contains(ACTION_ACCESSIBILITY_FOCUS));
        Assert.assertFalse(nodeInfoP2.getActionList().contains(ACTION_CLEAR_ACCESSIBILITY_FOCUS));

        // Focus second paragraph to confirm proper cache updates.
        focusNode(vvIdP2);
        nodeInfoP1 = createAccessibilityNodeInfo(vvIdP1);
        nodeInfoP2 = createAccessibilityNodeInfo(vvIdP2);
        Assert.assertFalse(nodeInfoP1.isAccessibilityFocused());
        Assert.assertTrue(nodeInfoP1.getActionList().contains(ACTION_ACCESSIBILITY_FOCUS));
        Assert.assertFalse(nodeInfoP1.getActionList().contains(ACTION_CLEAR_ACCESSIBILITY_FOCUS));
        Assert.assertTrue(nodeInfoP2.isAccessibilityFocused());
        Assert.assertFalse(nodeInfoP2.getActionList().contains(ACTION_ACCESSIBILITY_FOCUS));
        Assert.assertTrue(nodeInfoP2.getActionList().contains(ACTION_CLEAR_ACCESSIBILITY_FOCUS));
    }

    /** Test our internal cache of |AccessibilityNodeInfo| objects for proper leaf node updates. */
    @Test
    @SmallTest
    public void testNodeInfoCache_LeafNodeText() throws Throwable {
        // Build a simple web page with a text node inside a leaf node.
        setupTestFromFile("content/test/data/android/leaf_node_updates.html");

        // Find the encompassing <div> node.
        int vvIdDiv = waitForNodeMatching(sViewIdResourceNameMatcher, "test");
        mNodeInfo = createAccessibilityNodeInfo(vvIdDiv);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);
        Assert.assertEquals(NODE_TIMEOUT_ERROR, "Example text 1", mNodeInfo.getText().toString());

        // Focus the encompassing node.
        focusNode(vvIdDiv);

        // Run JS code to update the text.
        executeJS("updateText()");

        // Signal end of test.
        mActivityTestRule.sendEndOfTestSignal();

        // Check whether the text of the encompassing node has been updated.
        mNodeInfo = createAccessibilityNodeInfo(vvIdDiv);
        Assert.assertEquals(CACHING_ERROR, "Example text 2", mNodeInfo.getText().toString());
    }

    /**
     * Test our internal cache of |AccessibilityNodeInfo| objects for updates to the bounding boxes
     * of nodes during window resizes.
     */
    @Test
    @SmallTest
    public void testNodeInfoCache_BoundingBoxUpdatesOnWindowResize() {
        // Build a simple web page with a flex and a will-change: transform button.
        setupTestWithHTML(
                """
                <div style="display: flex; min-height: 90vh">
                  <div style="display: flex; flex-grow: 1; align-items: flex-end">
                    <div>
                      <button style="display: inline-flex; will-change: transform">Next</button>
                    </div>
                  </div>
                </div>
                """);

        // Find the button and get the current bounding box.
        int buttonvvId = waitForNodeMatching(sClassNameMatcher, "android.widget.Button");
        mNodeInfo = createAccessibilityNodeInfo(buttonvvId);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);
        Assert.assertEquals(NODE_TIMEOUT_ERROR, "Next", mNodeInfo.getText().toString());

        Rect beforeBounds = new Rect();
        mNodeInfo.getBoundsInScreen(beforeBounds);

        // Resize the web contents.
        ThreadUtils.runOnUiThreadBlocking(
                () -> mActivityTestRule.getWebContents().setSize(1080, beforeBounds.top / 3));

        // Send end of test signal.
        mActivityTestRule.sendEndOfTestSignal();

        // Fetch the bounding box again and assert top has shrunk by at least half.
        mNodeInfo = createAccessibilityNodeInfo(buttonvvId);
        Rect afterBounds = new Rect();
        mNodeInfo.getBoundsInScreen(afterBounds);

        Assert.assertTrue(BOUNDING_BOX_ERROR, afterBounds.top < (beforeBounds.top / 2));
    }

    // ------------------ Tests of AccessibilityEvents ------------------ //
    // These tests are included here rather than in WebContentsAccessibilityEventsTest because
    // they test the AccessibilityEvent over a series of actions, rather than one method.

    /** Ensure that disabled comboboxes and children are not shadow clickable. */
    @Test
    @SmallTest
    public void testEvent_Combobox_disabled() throws Throwable {
        // Build a simple web page with a disabled combobox.
        setupTestWithHTML(
                """
                <select disabled>
                  <option>Volvo</option>
                  <option>Saab</option>
                  <option>Mercedes</option>
                </select>
                """);

        // Find the disabled option node and set a delegate to track focus.
        int disabledNodeId = waitForNodeMatching(sTextMatcher, "Volvo");
        mNodeInfo = createAccessibilityNodeInfo(disabledNodeId);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);

        focusNode(disabledNodeId);
        mTestData.setReceivedAccessibilityFocusEvent(false);

        // Perform a click on the node.
        Assert.assertFalse(performActionOnUiThread(disabledNodeId, ACTION_CLICK, null));

        // Signal end of test
        mActivityTestRule.sendEndOfTestSignal();

        // Check we did not receive any events.
        Assert.assertFalse(DISABLED_COMBOBOX_ERROR, mTestData.hasReceivedAccessibilityFocusEvent());
    }

    /**
     * Ensure traverse events and selection events are properly indexed when navigating an edit
     * field by character with selection mode off
     */
    @Test
    @SmallTest
    public void testEvent_SelectionOFF_CharacterGranularity() throws Throwable {
        // Build a simple web page with an input and the text "Testing"
        setupTestWithHTML("<input id=\"fn\" type=\"text\" value=\"Testing\">");

        // Find a node in the accessibility tree with input type TYPE_CLASS_TEXT.
        int editTextVirtualViewId =
                waitForNodeMatching(sInputTypeMatcher, InputType.TYPE_CLASS_TEXT);
        mNodeInfo = createAccessibilityNodeInfo(editTextVirtualViewId);
        Assert.assertNotEquals(mNodeInfo, null);

        focusNodeAndWaitForSelection(editTextVirtualViewId);

        // Simulate swiping right (forward)
        for (int i = 0; i < 7; i++) {
            moveAtGranularityAndAssertBounds(
                    editTextVirtualViewId,
                    ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                    MOVEMENT_GRANULARITY_CHARACTER,
                    /* extendSelection= */ false,
                    /* expectedTraverseFrom= */ i,
                    /* expectedTraverseTo= */ i + 1,
                    /* expectedSelectionFrom= */ i + 1,
                    /* expectedSelectionTo= */ i + 1);
        }

        // Simulate swiping left (backward)
        for (int i = 7; i > 0; i--) {
            moveAtGranularityAndAssertBounds(
                    editTextVirtualViewId,
                    ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY,
                    MOVEMENT_GRANULARITY_CHARACTER,
                    /* extendSelection= */ false,
                    /* expectedTraverseFrom= */ i - 1,
                    /* expectedTraverseTo= */ i,
                    /* expectedSelectionFrom= */ i - 1,
                    /* expectedSelectionTo= */ i - 1);
        }
    }

    /**
     * Ensure traverse events and selection events are properly indexed when navigating an edit
     * field by character with selection mode on
     */
    @Test
    @LargeTest
    public void testEvent_SelectionON_CharacterGranularity() throws Throwable {
        // Build a simple web page with an input and the text "Testing"
        setupTestWithHTML("<input id=\"fn\" type=\"text\" value=\"Testing\">");

        // Find a node in the accessibility tree with input type TYPE_CLASS_TEXT.
        int editTextVirtualViewId =
                waitForNodeMatching(sInputTypeMatcher, InputType.TYPE_CLASS_TEXT);
        mNodeInfo = createAccessibilityNodeInfo(editTextVirtualViewId);
        Assert.assertNotEquals(mNodeInfo, null);

        focusNodeAndWaitForSelection(editTextVirtualViewId);

        // Simulate swiping right (forward) (adds to selections).
        for (int i = 0; i < 7; i++) {
            moveAtGranularityAndAssertBounds(
                    editTextVirtualViewId,
                    ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                    MOVEMENT_GRANULARITY_CHARACTER,
                    /* extendSelection= */ true,
                    /* expectedTraverseFrom= */ i,
                    /* expectedTraverseTo= */ i + 1,
                    /* expectedSelectionFrom= */ 0,
                    /* expectedSelectionTo= */ i + 1);
        }

        // Simulate swiping left (backward) (removes from selection).
        for (int i = 7; i > 0; i--) {
            moveAtGranularityAndAssertBounds(
                    editTextVirtualViewId,
                    ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY,
                    MOVEMENT_GRANULARITY_CHARACTER,
                    /* extendSelection= */ true,
                    /* expectedTraverseFrom= */ i - 1,
                    /* expectedTraverseTo= */ i,
                    /* expectedSelectionFrom= */ 0,
                    /* expectedSelectionTo= */ i - 1);
        }

        // Turn selection mode off and traverse to the end so we can select backward.
        for (int i = 0; i < 7; i++) {
            moveAtGranularityAndAssertBounds(
                    editTextVirtualViewId,
                    ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                    MOVEMENT_GRANULARITY_CHARACTER,
                    /* extendSelection= */ false,
                    /* expectedTraverseFrom= */ i,
                    /* expectedTraverseTo= */ i + 1,
                    /* expectedSelectionFrom= */ i + 1,
                    /* expectedSelectionTo= */ i + 1);
        }

        // Simulate swiping left (backward) (adds to selection)
        for (int i = 7; i > 0; i--) {
            moveAtGranularityAndAssertBounds(
                    editTextVirtualViewId,
                    ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY,
                    MOVEMENT_GRANULARITY_CHARACTER,
                    /* extendSelection= */ true,
                    /* expectedTraverseFrom= */ i - 1,
                    /* expectedTraverseTo= */ i,
                    /* expectedSelectionFrom= */ 7,
                    /* expectedSelectionTo= */ i - 1);
        }

        // Simulate swiping right (forward) (removes from selections)
        for (int i = 0; i < 7; i++) {
            moveAtGranularityAndAssertBounds(
                    editTextVirtualViewId,
                    ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                    MOVEMENT_GRANULARITY_CHARACTER,
                    /* extendSelection= */ true,
                    /* expectedTraverseFrom= */ i,
                    /* expectedTraverseTo= */ i + 1,
                    /* expectedSelectionFrom= */ 7,
                    /* expectedSelectionTo= */ i + 1);
        }
    }

    /**
     * Ensure traverse starts from the end of existing selection for an editable node. Note that
     * traverse without existing selection is covered in other tests.
     */
    @Test
    @SmallTest
    public void testEvent_MovementInitialization_WithExistingSelection() throws Throwable {
        // Build a simple web page with an input and the text "Testing"
        setupTestWithHTML("<input id='id1' type=\"text\" value=\"Testing\"><p id='id2'>Text1</p>");

        // Find a node in the accessibility tree with input type TYPE_CLASS_TEXT.
        int vvid = waitForNodeMatching(sInputTypeMatcher, InputType.TYPE_CLASS_TEXT);
        mNodeInfo = createAccessibilityNodeInfo(vvid);
        Assert.assertNotEquals(mNodeInfo, null);

        for (boolean forward : new boolean[] {false, true}) {
            // Select text and wait for result.
            Assert.assertTrue(setSelection(vvid, /* start= */ 2, /* end= */ 5));

            focusNode(vvid);

            if (forward) {
                Log.d(TAG, "Performing action next at granularity.");
                // Simulate swiping right (forward)
                moveAtGranularityAndAssertBounds(
                        vvid,
                        ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                        MOVEMENT_GRANULARITY_CHARACTER,
                        /* extendSelection= */ false,
                        /* expectedTraverseFrom= */ 5,
                        /* expectedTraverseTo= */ 6,
                        /* expectedSelectionFrom= */ 6,
                        /* expectedSelectionTo= */ 6);
            } else {
                Log.d(TAG, "Performing action previous at granularity.");
                // Simulate swiping left (backward)
                moveAtGranularityAndAssertBounds(
                        vvid,
                        ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY,
                        MOVEMENT_GRANULARITY_CHARACTER,
                        /* extendSelection= */ false,
                        /* expectedTraverseFrom= */ 4,
                        /* expectedTraverseTo= */ 5,
                        /* expectedSelectionFrom= */ 4,
                        /* expectedSelectionTo= */ 4);
            }

            // Focus on another node to reset the status for the next case.
            if (!forward) {
                int vvid2 = waitForNodeMatching(sViewIdResourceNameMatcher, "id2");
                Assert.assertNotEquals(createAccessibilityNodeInfo(vvid2), null);
                focusNode(vvid2);
            }
        }
    }

    /**
     * Ensure that when moving at granularity with extend selection set to true on an editable node
     * with an existing selection, the selection anchor is initialized from the existing selection
     * start and maintained during subsequent granularity movements.
     */
    @Test
    @SmallTest
    public void testEvent_MovementInitialization_WithExistingSelection_ExtendSelection()
            throws Throwable {
        // Build a simple web page with an input and the text "Testing"
        setupTestWithHTML("<input id='id1' type=\"text\" value=\"Testing\"><p id='id2'>Text1</p>");

        // Find a node in the accessibility tree with input type TYPE_CLASS_TEXT.
        int vvid = waitForNodeMatching(sInputTypeMatcher, InputType.TYPE_CLASS_TEXT);
        mNodeInfo = createAccessibilityNodeInfo(vvid);
        Assert.assertNotEquals(mNodeInfo, null);

        for (boolean forward : new boolean[] {false, true}) {
            // Select text (indices 2 to 5) and wait for result.
            Assert.assertTrue(setSelection(vvid, /* start= */ 2, /* end= */ 5));

            focusNode(vvid);

            if (forward) {
                // Simulate swiping right (forward): extends selection from [2, 5] to [2, 6].
                moveAtGranularityAndAssertBounds(
                        vvid,
                        ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                        MOVEMENT_GRANULARITY_CHARACTER,
                        /* extendSelection= */ true,
                        /* expectedTraverseFrom= */ 5,
                        /* expectedTraverseTo= */ 6,
                        /* expectedSelectionFrom= */ 2,
                        /* expectedSelectionTo= */ 6);
            } else {
                // Simulate swiping left (backward): shrinks selection from [2, 5] to [2, 4].
                moveAtGranularityAndAssertBounds(
                        vvid,
                        ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY,
                        MOVEMENT_GRANULARITY_CHARACTER,
                        /* extendSelection= */ true,
                        /* expectedTraverseFrom= */ 4,
                        /* expectedTraverseTo= */ 5,
                        /* expectedSelectionFrom= */ 2,
                        /* expectedSelectionTo= */ 4);
            }

            // Focus on another node to reset the status for the next case.
            if (!forward) {
                int vvid2 = waitForNodeMatching(sViewIdResourceNameMatcher, "id2");
                Assert.assertNotEquals(createAccessibilityNodeInfo(vvid2), null);
                focusNode(vvid2);
            }
        }
    }

    /**
     * Ensure granularity movement state is reset and properly re-initialized when selection in an
     * editable node changes independently of granularity movement.
     */
    @Test
    @SmallTest
    public void testEvent_MovementAtGranularity_ResetOnSelectionChange() throws Throwable {
        // Build a simple web page with an input and the text "Editable Text"
        setupTestWithHTML("<input id=\"fn\" type=\"text\" value=\"Editable Text\">");

        // Find a node in the accessibility tree with input type TYPE_CLASS_TEXT.
        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int editTextVirtualViewId =
                waitForNodeMatching(sInputTypeMatcher, InputType.TYPE_CLASS_TEXT);
        mNodeInfo = createAccessibilityNodeInfo(editTextVirtualViewId);
        Assert.assertNotEquals(mNodeInfo, null);

        focusNodeAndWaitForSelection(editTextVirtualViewId);

        // 1. Move forward by 1 character with extended selection (0 -> 1).
        moveAtGranularityAndAssertBounds(
                editTextVirtualViewId,
                ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                MOVEMENT_GRANULARITY_CHARACTER,
                /* extendSelection= */ true,
                /* expectedTraverseFrom= */ 0,
                /* expectedTraverseTo= */ 1,
                /* expectedSelectionFrom= */ 0,
                /* expectedSelectionTo= */ 1);

        // 2. Change selection independently (selection from 3 to 8).
        setAndAssertExtendedSelection(
                rootVvid,
                editTextVirtualViewId,
                3,
                OFFSET_TYPE_TEXT,
                editTextVirtualViewId,
                8,
                OFFSET_TYPE_TEXT);

        // 3. Move forward with extended selection again. Verify that movement resumes from the
        // new selection endpoint (8 -> 9) and maintains the selection anchor at 3 (3 -> 9).
        moveAtGranularityAndAssertBounds(
                editTextVirtualViewId,
                ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                MOVEMENT_GRANULARITY_CHARACTER,
                /* extendSelection= */ true,
                /* expectedTraverseFrom= */ 8,
                /* expectedTraverseTo= */ 9,
                /* expectedSelectionFrom= */ 3,
                /* expectedSelectionTo= */ 9);
    }

    /**
     * Ensure that when moving backward at granularity with extend selection after a "Select All"
     * action on an editable node, the selection anchor is preserved at 0 and the selection shrinks
     * rather than resetting the anchor to the end.
     */
    @Test
    @SmallTest
    public void testEvent_MovementAtGranularity_SelectAllAndDeselect() throws Throwable {
        // Build a simple web page with an input and the text "Editable Text" (length 13)
        setupTestWithHTML("<input id=\"fn\" type=\"text\" value=\"Editable Text\">");

        int editTextVirtualViewId =
                waitForNodeMatching(sInputTypeMatcher, InputType.TYPE_CLASS_TEXT);
        mNodeInfo = createAccessibilityNodeInfo(editTextVirtualViewId);
        Assert.assertNotEquals(mNodeInfo, null);

        focusNodeAndWaitForSelection(editTextVirtualViewId);

        // 1. Move cursor to beginning (0, 0).
        Assert.assertTrue(setSelection(editTextVirtualViewId, /* start= */ 0, /* end= */ 0));

        // 2. Select all (0, 13).
        Assert.assertTrue(setSelection(editTextVirtualViewId, /* start= */ 0, /* end= */ 13));

        // 3. Move backward by character with extended selection.
        // Deselect the last character 't' (13 -> 12), maintaining anchor at 0 (0 -> 12).
        moveAtGranularityAndAssertBounds(
                editTextVirtualViewId,
                ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY,
                MOVEMENT_GRANULARITY_CHARACTER,
                /* extendSelection= */ true,
                /* expectedTraverseFrom= */ 12,
                /* expectedTraverseTo= */ 13,
                /* expectedSelectionFrom= */ 0,
                /* expectedSelectionTo= */ 12);

        // 4. Move forward by character with extended selection.
        // Re-select 't' (12 -> 13), maintaining anchor at 0 (0 -> 13).
        moveAtGranularityAndAssertBounds(
                editTextVirtualViewId,
                ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                MOVEMENT_GRANULARITY_CHARACTER,
                /* extendSelection= */ true,
                /* expectedTraverseFrom= */ 12,
                /* expectedTraverseTo= */ 13,
                /* expectedSelectionFrom= */ 0,
                /* expectedSelectionTo= */ 13);
    }

    /**
     * Ensure granularity movement state is reset and properly re-initialized when text in an
     * editable node changes independently of granularity movement.
     */
    @Test
    @SmallTest
    public void testEvent_MovementAtGranularity_ResetOnTextChange() throws Throwable {
        // Build a simple web page with an input and the text "Editable Text"
        setupTestWithHTML("<input id=\"fn\" type=\"text\" value=\"Editable Text\">");

        // Find a node in the accessibility tree with input type TYPE_CLASS_TEXT.
        int editTextVirtualViewId =
                waitForNodeMatching(sInputTypeMatcher, InputType.TYPE_CLASS_TEXT);
        mNodeInfo = createAccessibilityNodeInfo(editTextVirtualViewId);
        Assert.assertNotEquals(mNodeInfo, null);

        focusNodeAndWaitForSelection(editTextVirtualViewId);

        // 1. Move forward by 1 character with extended selection.
        moveAtGranularityAndAssertBounds(
                editTextVirtualViewId,
                ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                MOVEMENT_GRANULARITY_CHARACTER,
                /* extendSelection= */ true,
                /* expectedTraverseFrom= */ 0,
                /* expectedTraverseTo= */ 1,
                /* expectedSelectionFrom= */ 0,
                /* expectedSelectionTo= */ 1);

        // 2. Change the text content independently.
        Assert.assertTrue(setText(editTextVirtualViewId, "ABC"));

        // ACTION_SET_TEXT places the cursor at the end of the text (index 3).
        // Verify that moving previous at character granularity starts from the updated cursor
        // position and extends selection backwards 3 -> 2.
        moveAtGranularityAndAssertBounds(
                editTextVirtualViewId,
                ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY,
                MOVEMENT_GRANULARITY_CHARACTER,
                /* extendSelection= */ true,
                /* expectedTraverseFrom= */ 2,
                /* expectedTraverseTo= */ 3,
                /* expectedSelectionFrom= */ 3,
                /* expectedSelectionTo= */ 2);
    }

    /**
     * Ensure granularity movement state is properly updated when extended selection spans across
     * non-editable nodes.
     */
    @Test
    @SmallTest
    public void testEvent_MovementAtGranularity_ExtendedSelectionOnNonEditable() throws Throwable {
        setupTestWithHTML(
                """
                <p id="p1">FirstParagraph</p>
                <p id="p2">SecondParagraph</p>
                """);

        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int p1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p1");
        int p2Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p2");

        focusNode(p2Vvid);

        // 1. Move forward by 1 character on p2 with extended selection (0 -> 1).
        moveAtGranularityAndAssertBounds(
                p2Vvid,
                ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                MOVEMENT_GRANULARITY_CHARACTER,
                /* extendSelection= */ true,
                /* expectedTraverseFrom= */ 0,
                /* expectedTraverseTo= */ 1);

        // 2. Set selection from p1 (offset 2) to p2 (offset 6).
        setAndAssertExtendedSelection(
                rootVvid, p1Vvid, 2, OFFSET_TYPE_TEXT, p2Vvid, 6, OFFSET_TYPE_TEXT);

        // 3. Move forward at character granularity again with extended selection. Verify that
        // movement resumes from the new selection endpoint on p2 (6 -> 7).
        moveAtGranularityAndAssertBounds(
                p2Vvid,
                ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                MOVEMENT_GRANULARITY_CHARACTER,
                /* extendSelection= */ true,
                /* expectedTraverseFrom= */ 6,
                /* expectedTraverseTo= */ 7);
    }

    /**
     * Ensure granularity movement correctly resolves child offsets when an editable node is
     * included in a multi-node extended selection.
     */
    @Test
    @SmallTest
    public void testEvent_MovementAtGranularity_WithExtendedSelectionOverEditableNode()
            throws Throwable {
        setupTestWithHTML(
                """
                <p id="p1">FirstParagraph</p>
                <input id="input1" type="text" value="EditableText">
                <p id="p2">SecondParagraph</p>
                """);

        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int p1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p1");
        int input1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "input1");
        int p2Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p2");

        int input1Index = 1;

        // 1. Set focus to editable.
        focusNodeAndWaitForSelection(input1Vvid);

        // 2. Movement with selection on editable to select one character (0 -> 1).
        moveAtGranularityAndAssertBounds(
                input1Vvid,
                ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                MOVEMENT_GRANULARITY_CHARACTER,
                /* extendSelection= */ true,
                /* expectedTraverseFrom= */ 0,
                /* expectedTraverseTo= */ 1,
                /* expectedSelectionFrom= */ 0,
                /* expectedSelectionTo= */ 1);

        // 3. Set extended selection from beginning of p1 to the end of editable. Since the next
        // node is a text-selectable node, a text offset is used.
        setAndAssertExtendedSelection(
                rootVvid, p1Vvid, 0, OFFSET_TYPE_TEXT, p2Vvid, 0, OFFSET_TYPE_TEXT);

        // 4. Set accessibility focus to p2 since selection end is on p2.
        performActionOnUiThread(p2Vvid, ACTION_ACCESSIBILITY_FOCUS, null);

        // 5. Move forward with extended selection on p2 succeeds (0 -> 1).
        moveAtGranularityAndAssertBounds(
                p2Vvid,
                ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                MOVEMENT_GRANULARITY_CHARACTER,
                /* extendSelection= */ true,
                /* expectedTraverseFrom= */ 0,
                /* expectedTraverseTo= */ 1);
    }

    /**
     * Test forward movement at character granularity with extended selection across a
     * non-text-selectable node.
     */
    @Test
    @SmallTest
    public void
            testEvent_MovementAtGranularity_WithExtendedSelectionForwardOverNonTextSelectableNode()
                    throws Throwable {
        setupTestWithHTML(
                """
                <p id="p1">P1</p>
                <a id="link" href="https://en.wikipedia.org/wiki/Wikipedia" title="Wikipedia">Wikipedia</a>
                <p id="p2">P2</p>
                """);

        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int p1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p1");
        int linkVvid = waitForNodeMatching(sClassNameMatcher, "android.view.View");
        int p2Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p2");

        int linkIndex = 1;

        // Focus on the link node and send a forward movement request to it.
        focusNode(linkVvid);
        moveAtGranularityAndAssertBounds(
                linkVvid,
                ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                MOVEMENT_GRANULARITY_CHARACTER,
                /* extendSelection= */ true,
                /* expectedTraverseFrom= */ 0,
                /* expectedTraverseTo= */ 1);

        // Since the user extended selection forward into the link (non-text-selectable node), the
        // selection end is set to the end of the link node.
        setAndAssertExtendedSelection(
                rootVvid,
                rootVvid,
                linkIndex,
                OFFSET_TYPE_CHILD,
                rootVvid,
                linkIndex + 1,
                OFFSET_TYPE_CHILD);

        // Send another forward movement on the link node.
        // Since the link is already fully selected, forward movement fails.
        Bundle args = new Bundle();
        args.putInt(ACTION_ARGUMENT_MOVEMENT_GRANULARITY_INT, MOVEMENT_GRANULARITY_CHARACTER);
        args.putBoolean(ACTION_ARGUMENT_EXTEND_SELECTION_BOOLEAN, true);
        Assert.assertFalse(
                performActionOnUiThread(linkVvid, ACTION_NEXT_AT_MOVEMENT_GRANULARITY, args));

        // Focus on P2 and move forward again. The first character of P2 should be selected.
        focusNode(p2Vvid);
        moveAtGranularityAndAssertBounds(
                p2Vvid,
                ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                MOVEMENT_GRANULARITY_CHARACTER,
                /* extendSelection= */ true,
                /* expectedTraverseFrom= */ 0,
                /* expectedTraverseTo= */ 1);
    }

    /**
     * Test backward movement at character granularity with extended selection across a
     * non-text-selectable node.
     */
    @Test
    @SmallTest
    public void
            testEvent_MovementAtGranularity_WithExtendedSelectionBackwardOverNonTextSelectableNode()
                    throws Throwable {
        setupTestWithHTML(
                """
                <p id="p1">P1</p>
                <a id="link" href="https://en.wikipedia.org/wiki/Wikipedia" title="Wikipedia">Wikipedia</a>
                <p id="p2">P2</p>
                """);

        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int p1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p1");
        int linkVvid = waitForNodeMatching(sClassNameMatcher, "android.view.View");
        int p2Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p2");

        int linkIndex = 1;

        // Focus on P2 and set selection to the beginning of P2.
        focusNode(p2Vvid);
        setAndAssertExtendedSelection(
                rootVvid, p2Vvid, 0, OFFSET_TYPE_TEXT, p2Vvid, 0, OFFSET_TYPE_TEXT);

        // Send backward movement request to P2.
        // The request should fail since the cursor is at the beginning of P2 (offset 0).
        Bundle args = new Bundle();
        args.putInt(ACTION_ARGUMENT_MOVEMENT_GRANULARITY_INT, MOVEMENT_GRANULARITY_CHARACTER);
        args.putBoolean(ACTION_ARGUMENT_EXTEND_SELECTION_BOOLEAN, true);
        Assert.assertFalse(
                performActionOnUiThread(p2Vvid, ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY, args));

        // Focus on the link node and send another backward movement request.
        focusNode(linkVvid);
        moveAtGranularityAndAssertBounds(
                linkVvid,
                ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY,
                MOVEMENT_GRANULARITY_CHARACTER,
                /* extendSelection= */ true,
                /* expectedTraverseFrom= */ 8,
                /* expectedTraverseTo= */ 9);

        // Since the user extended selection backward into the link (non-text-selectable node), the
        // selection end is set to the beginning of the link node.
        setAndAssertExtendedSelection(
                rootVvid, p2Vvid, 0, OFFSET_TYPE_TEXT, rootVvid, linkIndex, OFFSET_TYPE_CHILD);

        // Send another backward movement on the link node.
        // Since the link is already fully selected from offset 0, backward movement fails.
        Assert.assertFalse(
                performActionOnUiThread(linkVvid, ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY, args));

        // Focus on P1 and move backward again. The last character of P1 should be selected.
        focusNode(p1Vvid);
        moveAtGranularityAndAssertBounds(
                p1Vvid,
                ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY,
                MOVEMENT_GRANULARITY_CHARACTER,
                /* extendSelection= */ true,
                /* expectedTraverseFrom= */ 1,
                /* expectedTraverseTo= */ 2);
    }

    /**
     * Ensure granularity movement state is preserved when restoring focus to the previous node, but
     * reset when moving focus to a new node.
     */
    @Test
    @SmallTest
    public void testEvent_MovementAtGranularity_FocusRestoration() throws Throwable {
        setupTestWithHTML(
                """
                <p id="p1">Hello World</p>
                <p id="p2">Another Paragraph</p>
                """);

        int p1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p1");
        int p2Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p2");

        focusNode(p1Vvid);

        // Move 2 characters forward on p1 (0 -> 1 -> 2).
        moveAtGranularityAndAssertBounds(
                p1Vvid,
                ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                MOVEMENT_GRANULARITY_CHARACTER,
                /* extendSelection= */ false,
                /* expectedTraverseFrom= */ 0,
                /* expectedTraverseTo= */ 1);
        moveAtGranularityAndAssertBounds(
                p1Vvid,
                ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                MOVEMENT_GRANULARITY_CHARACTER,
                /* extendSelection= */ false,
                /* expectedTraverseFrom= */ 1,
                /* expectedTraverseTo= */ 2);

        // Clear accessibility focus on p1.
        performActionOnUiThread(p1Vvid, ACTION_CLEAR_ACCESSIBILITY_FOCUS, null);

        // Restore focus back to p1 (restoring focus preserves previous granularity position 2).
        focusNode(p1Vvid);
        moveAtGranularityAndAssertBounds(
                p1Vvid,
                ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                MOVEMENT_GRANULARITY_CHARACTER,
                /* extendSelection= */ false,
                /* expectedTraverseFrom= */ 2,
                /* expectedTraverseTo= */ 3);

        // Move focus to p2 (new node: granularity index resets for p2).
        focusNode(p2Vvid);
        moveAtGranularityAndAssertBounds(
                p2Vvid,
                ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                MOVEMENT_GRANULARITY_CHARACTER,
                /* extendSelection= */ false,
                /* expectedTraverseFrom= */ 0,
                /* expectedTraverseTo= */ 1);
    }

    /**
     * Ensure traverse events are properly indexed when navigating a non-editable node by character.
     */
    @Test
    @LargeTest
    public void testEvent_NonEditableNode_CharacterGranularity() throws Throwable {
        setupTestWithHTML("<p id='id1'>Text1</p>");

        // Find the text node.
        int nodeVirtualViewId = waitForNodeMatching(sViewIdResourceNameMatcher, "id1");
        mNodeInfo = createAccessibilityNodeInfo(nodeVirtualViewId);
        Assert.assertNotEquals(mNodeInfo, null);

        focusNode(nodeVirtualViewId);

        for (boolean extendSelection : new boolean[] {false, true}) {
            // Movement with granularity on non-editable nodes does not update selection, hence
            // the argument should have no effect on the result.
            for (int i = 0; i < 5; i++) {
                moveAtGranularityAndAssertBounds(
                        nodeVirtualViewId,
                        ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                        MOVEMENT_GRANULARITY_CHARACTER,
                        extendSelection,
                        /* expectedTraverseFrom= */ i,
                        /* expectedTraverseTo= */ i + 1);
            }

            for (int i = 5; i > 0; i--) {
                moveAtGranularityAndAssertBounds(
                        nodeVirtualViewId,
                        ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY,
                        MOVEMENT_GRANULARITY_CHARACTER,
                        extendSelection,
                        /* expectedTraverseFrom= */ i - 1,
                        /* expectedTraverseTo= */ i);
            }
        }
    }

    /**
     * Ensure traverse events are properly indexed when navigating backward on a non-editable node
     * by character.
     */
    @Test
    @LargeTest
    public void testEvent_SelectionOFF_NonEditableNode_CharacterGranularity_BackwardInitilization()
            throws Throwable {
        setupTestWithHTML("<p id='id1'>Text1</p>");

        // Find the text node.
        int nodeVirtualViewId = waitForNodeMatching(sViewIdResourceNameMatcher, "id1");
        mNodeInfo = createAccessibilityNodeInfo(nodeVirtualViewId);
        Assert.assertNotEquals(mNodeInfo, null);

        focusNode(nodeVirtualViewId);

        moveAtGranularityAndAssertBounds(
                nodeVirtualViewId,
                ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY,
                MOVEMENT_GRANULARITY_CHARACTER,
                /* extendSelection= */ false,
                /* expectedTraverseFrom= */ 4,
                /* expectedTraverseTo= */ 5);
    }

    /**
     * Ensure traverse events and selection events are properly indexed when navigating an edit
     * field by word with selection mode off
     */
    @Test
    @SmallTest
    public void testEvent_SelectionOFF_WordGranularity() throws Throwable {
        // Build a simple web page with an input and the text "Testing this output is correct"
        setupTestWithHTML(
                "<input id=\"fn\" type=\"text\" value=\"Testing this output is correct\">");

        // Find a node in the accessibility tree with input type TYPE_CLASS_TEXT.
        int editTextVirtualViewId =
                waitForNodeMatching(sInputTypeMatcher, InputType.TYPE_CLASS_TEXT);
        mNodeInfo = createAccessibilityNodeInfo(editTextVirtualViewId);
        Assert.assertNotEquals(mNodeInfo, null);

        focusNodeAndWaitForSelection(editTextVirtualViewId);

        int[] wordStarts = new int[] {0, 8, 13, 20, 23};
        int[] wordEnds = new int[] {7, 12, 19, 22, 30};

        // Simulate swiping right (forward) through all 5 words, check indices along the way
        for (int i = 0; i < 5; ++i) {
            moveAtGranularityAndAssertBounds(
                    editTextVirtualViewId,
                    ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                    MOVEMENT_GRANULARITY_WORD,
                    /* extendSelection= */ false,
                    /* expectedTraverseFrom= */ wordStarts[i],
                    /* expectedTraverseTo= */ wordEnds[i],
                    /* expectedSelectionFrom= */ wordEnds[i],
                    /* expectedSelectionTo= */ wordEnds[i]);
        }

        // Simulate swiping left (backward) through all 5 words, check indices along the way
        for (int i = 4; i >= 0; --i) {
            moveAtGranularityAndAssertBounds(
                    editTextVirtualViewId,
                    ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY,
                    MOVEMENT_GRANULARITY_WORD,
                    /* extendSelection= */ false,
                    /* expectedTraverseFrom= */ wordStarts[i],
                    /* expectedTraverseTo= */ wordEnds[i],
                    /* expectedSelectionFrom= */ wordStarts[i],
                    /* expectedSelectionTo= */ wordStarts[i]);
        }
    }

    /**
     * Ensure traverse events and selection events are properly indexed when navigating an edit
     * field by word with selection mode on
     */
    @Test
    @LargeTest
    public void testEvent_SelectionON_WordGranularity() throws Throwable {
        setupTestWithHTML(
                "<input id=\"fn\" type=\"text\" value=\"Testing this output is correct\">");

        // Find a node in the accessibility tree with input type TYPE_CLASS_TEXT.
        int editTextVirtualViewId =
                waitForNodeMatching(sInputTypeMatcher, InputType.TYPE_CLASS_TEXT);
        mNodeInfo = createAccessibilityNodeInfo(editTextVirtualViewId);
        Assert.assertNotEquals(mNodeInfo, null);

        focusNodeAndWaitForSelection(editTextVirtualViewId);

        int[] wordStarts = new int[] {0, 8, 13, 20, 23};
        int[] wordEnds = new int[] {7, 12, 19, 22, 30};

        // Simulate swiping right (forward, adds to selection) through all 5 words, check indices.
        for (int i = 0; i < 5; ++i) {
            moveAtGranularityAndAssertBounds(
                    editTextVirtualViewId,
                    ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                    MOVEMENT_GRANULARITY_WORD,
                    /* extendSelection= */ true,
                    /* expectedTraverseFrom= */ wordStarts[i],
                    /* expectedTraverseTo= */ wordEnds[i],
                    /* expectedSelectionFrom= */ 0,
                    /* expectedSelectionTo= */ wordEnds[i]);
        }

        // Simulate swiping left (backward, removes selection) through all 5 words, check indices.
        for (int i = 4; i >= 0; --i) {
            moveAtGranularityAndAssertBounds(
                    editTextVirtualViewId,
                    ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY,
                    MOVEMENT_GRANULARITY_WORD,
                    /* extendSelection= */ true,
                    /* expectedTraverseFrom= */ wordStarts[i],
                    /* expectedTraverseTo= */ wordEnds[i],
                    /* expectedSelectionFrom= */ 0,
                    /* expectedSelectionTo= */ wordStarts[i]);
        }

        // Turn selection mode off and traverse to the end so we can select backwards.
        for (int i = 0; i < 5; ++i) {
            moveAtGranularityAndAssertBounds(
                    editTextVirtualViewId,
                    ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                    MOVEMENT_GRANULARITY_WORD,
                    /* extendSelection= */ false,
                    /* expectedTraverseFrom= */ wordStarts[i],
                    /* expectedTraverseTo= */ wordEnds[i],
                    /* expectedSelectionFrom= */ wordEnds[i],
                    /* expectedSelectionTo= */ wordEnds[i]);
        }

        // Simulate swiping left (backward) (adds to selection).
        for (int i = 4; i >= 0; --i) {
            moveAtGranularityAndAssertBounds(
                    editTextVirtualViewId,
                    ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY,
                    MOVEMENT_GRANULARITY_WORD,
                    /* extendSelection= */ true,
                    /* expectedTraverseFrom= */ wordStarts[i],
                    /* expectedTraverseTo= */ wordEnds[i],
                    /* expectedSelectionFrom= */ 30,
                    /* expectedSelectionTo= */ wordStarts[i]);
        }

        // Simulate swiping right (forward) (removes from selections).
        for (int i = 0; i < 5; ++i) {
            moveAtGranularityAndAssertBounds(
                    editTextVirtualViewId,
                    ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                    MOVEMENT_GRANULARITY_WORD,
                    /* extendSelection= */ true,
                    /* expectedTraverseFrom= */ wordStarts[i],
                    /* expectedTraverseTo= */ wordEnds[i],
                    /* expectedSelectionFrom= */ 30,
                    /* expectedSelectionTo= */ wordEnds[i]);
        }
    }

    /**
     * Ensure traverse events and selection events are properly indexed when navigating a
     * contenteditable by character with selection mode on.
     */
    @Test
    @LargeTest
    @DisabledTest(message = "https://crbug.com/1360585")
    public void testEvent_contenteditable_SelectionON_CharacterGranularity() throws Throwable {
        setupTestWithHTML("<div contenteditable>Testing</div>");

        // Find a node in the accessibility tree with input type TYPE_CLASS_TEXT.
        int contentEditableVirtualViewId =
                waitForNodeMatching(sClassNameMatcher, "android.widget.EditText");
        mNodeInfo = createAccessibilityNodeInfo(contentEditableVirtualViewId);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);

        focusNodeAndWaitForSelection(contentEditableVirtualViewId);

        // Send an end of test signal to ensure test page has fully started since some bots
        // seem to flake when the page has not fully loaded before testing begins.
        mActivityTestRule.sendEndOfTestSignal();

        // Simulate swiping right (forward) (adds to selection)
        for (int i = 0; i < 7; i++) {
            moveAtGranularityAndAssertBounds(
                    contentEditableVirtualViewId,
                    ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                    MOVEMENT_GRANULARITY_CHARACTER,
                    /* extendSelection= */ true,
                    /* expectedTraverseFrom= */ i,
                    /* expectedTraverseTo= */ i + 1,
                    /* expectedSelectionFrom= */ 0,
                    /* expectedSelectionTo= */ i + 1);
        }

        // Simulate swiping left (backward) (removes from selections)
        for (int i = 7; i > 0; i--) {
            moveAtGranularityAndAssertBounds(
                    contentEditableVirtualViewId,
                    ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY,
                    MOVEMENT_GRANULARITY_CHARACTER,
                    /* extendSelection= */ true,
                    /* expectedTraverseFrom= */ i - 1,
                    /* expectedTraverseTo= */ i,
                    /* expectedSelectionFrom= */ 0,
                    /* expectedSelectionTo= */ i - 1);
        }

        // Turn selection mode off and traverse to end so we can select backwards
        for (int i = 0; i < 7; i++) {
            moveAtGranularityAndAssertBounds(
                    contentEditableVirtualViewId,
                    ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                    MOVEMENT_GRANULARITY_CHARACTER,
                    /* extendSelection= */ false,
                    /* expectedTraverseFrom= */ i,
                    /* expectedTraverseTo= */ i + 1,
                    /* expectedSelectionFrom= */ i + 1,
                    /* expectedSelectionTo= */ i + 1);
        }

        // Simulate swiping left (backward) (adds to selections)
        for (int i = 7; i > 0; i--) {
            moveAtGranularityAndAssertBounds(
                    contentEditableVirtualViewId,
                    ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY,
                    MOVEMENT_GRANULARITY_CHARACTER,
                    /* extendSelection= */ true,
                    /* expectedTraverseFrom= */ i - 1,
                    /* expectedTraverseTo= */ i,
                    /* expectedSelectionFrom= */ 7,
                    /* expectedSelectionTo= */ i - 1);
        }

        // Simulate swiping right (forward) (removes from selection)
        for (int i = 0; i < 7; i++) {
            moveAtGranularityAndAssertBounds(
                    contentEditableVirtualViewId,
                    ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                    MOVEMENT_GRANULARITY_CHARACTER,
                    /* extendSelection= */ true,
                    /* expectedTraverseFrom= */ i,
                    /* expectedTraverseTo= */ i + 1,
                    /* expectedSelectionFrom= */ 7,
                    /* expectedSelectionTo= */ i + 1);
        }
    }

    /**
     * Ensures paragraph navigation actions correctly navigate to the next paragraph and stop at the
     * last paragraph.
     */
    @Test
    @SmallTest
    public void testEvent_paragraphGranularity() throws Throwable {
        setupTestWithHTML(
                """
                <p>Paragraph 1</p>
                <p>Paragraph 2</p>
                <p>Paragraph 3</p>
                <p>Paragraph 4</p>
                <p>Paragraph 5</p>
                """);

        int[] paragraphs = new int[5];
        for (int i = 0; i < 5; i++) {
            paragraphs[i] = waitForNodeMatching(sTextMatcher, "Paragraph " + (i + 1));
        }

        // Simulate swiping forward
        for (int i = 0; i < 4; i++) {
            navigateAtParagraphGranularityAndWaitForFocus(
                    paragraphs[i], ACTION_NEXT_AT_MOVEMENT_GRANULARITY);
        }

        // Ensure the last paragraph has accessibility focus
        AccessibilityNodeInfoCompat lastParagraphNodeInfo =
                createAccessibilityNodeInfo(paragraphs[4]);
        Assert.assertTrue(lastParagraphNodeInfo.isAccessibilityFocused());
    }

    /**
     * Tests paragraph navigation when HTML contains div wrappers around controls (like buttons).
     * Regression test for b/544096062. Paragraph navigation should skip unlabelled generic
     * container divs and navigate directly to actual paragraphs / headings.
     */
    @Test
    @SmallTest
    public void testEvent_paragraphGranularity_buttonsInDivContainers() throws Throwable {
        setupTestWithHTML(
                """
                <h2>Buttons</h2>
                <div>
                  <button id="button">Button</button>
                </div>
                <div>
                  <input id="submit" type="submit" value="Submit button">
                </div>
                <h2>Editable text</h2>
                """);

        int heading1Vvid = waitForNodeMatching(sTextMatcher, "Buttons");
        int heading2Vvid = waitForNodeMatching(sTextMatcher, "Editable text");

        // Perform paragraph navigation starting from "Buttons" heading.
        navigateAtParagraphGranularityAndWaitForFocus(
                heading1Vvid, ACTION_NEXT_AT_MOVEMENT_GRANULARITY);

        // Accessibility focus should move to "Editable text" (or next paragraph), NOT an unlabelled
        // wrapper div.
        AccessibilityNodeInfoCompat heading2NodeInfo = createAccessibilityNodeInfo(heading2Vvid);
        Assert.assertTrue(heading2NodeInfo.isAccessibilityFocused());
    }

    /** Tests initializeMovementAtGranularityOnSetAccessibilityFocus with selection offset types. */
    @Test
    @SmallTest
    public void testEvent_initializeMovementAtGranularity_withExtendedSelectionOffsetTypes()
            throws Throwable {
        // Build a simple web page with a focused container node containing children.
        setupTestWithHTML(
                """
                <p id="text">Some text</p>
                <img id="image" src="pipe.jpg" alt="pipe" />
                """);

        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int textVvId = waitForNodeMatching(sViewIdResourceNameMatcher, "text");
        int imageVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "image");

        // 1. Set extended selection on the text node.
        setAndAssertExtendedSelection(
                rootVvid, textVvId, 1, OFFSET_TYPE_TEXT, textVvId, 3, OFFSET_TYPE_TEXT);

        // Perform focus action to trigger initializeMovementAtGranularityOnSetAccessibilityFocus.
        performActionOnUiThread(textVvId, ACTION_ACCESSIBILITY_FOCUS, null);

        // Swipe forward. Since selection was on the text node, start index should be initialized to
        // 3.
        moveAtGranularityAndAssertBounds(
                textVvId,
                ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                MOVEMENT_GRANULARITY_CHARACTER,
                /* extendSelection= */ false,
                /* expectedTraverseFrom= */ 3,
                /* expectedTraverseTo= */ 4);

        // Focus away to clean up.
        performActionOnUiThread(rootVvid, ACTION_ACCESSIBILITY_FOCUS, null);

        // 2. Set selection on the image node with child offset types.
        setAndAssertExtendedSelection(
                rootVvid, rootVvid, 1, OFFSET_TYPE_CHILD, rootVvid, 2, OFFSET_TYPE_CHILD);

        // Focus on the text node.
        performActionOnUiThread(textVvId, ACTION_ACCESSIBILITY_FOCUS, null);

        // Clear previous event stats.
        mTestData.setReceivedTraversalEvent(false);

        // Swipe forward on the text node. Since the selection focus node was the image node,
        // it shouldn't initialize the granularity index (which remains -1).
        moveAtGranularityAndAssertBounds(
                textVvId,
                ACTION_NEXT_AT_MOVEMENT_GRANULARITY,
                MOVEMENT_GRANULARITY_CHARACTER,
                /* extendSelection= */ false,
                /* expectedTraverseFrom= */ 0,
                /* expectedTraverseTo= */ 1);
    }

    // ------------------ Tests of AccessibilityNodeInfo objects ------------------ //
    // These tests are included here rather than in WebContentsAccessibilityTreeTest because
    // they test the AccessibilityNodeInfo over a series of actions/events, rather than statically.

    /**
     * Test <input type="range"> nodes and events for incrementing/decrementing value with actions.
     */
    @Test
    @SmallTest
    public void testNodeInfo_inputTypeRange() throws Throwable {
        // Create a basic input range, and find the associated |AccessibilityNodeInfo| object.
        setupTestWithHTML("<input type='range' min='0' max='40'>");

        // Find the input range and assert we have the correct node.
        int inputNodeVirtualViewId = waitForNodeMatching(sRangeInfoMatcher, "");
        mNodeInfo = createAccessibilityNodeInfo(inputNodeVirtualViewId);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);
        Assert.assertEquals(NODE_TIMEOUT_ERROR, 0, mNodeInfo.getRangeInfo().getMin(), 0.001);
        Assert.assertEquals(NODE_TIMEOUT_ERROR, 40, mNodeInfo.getRangeInfo().getMax(), 0.001);

        // Perform a series of slider increments and check results.
        for (int i = 1; i <= 10; i++) {
            // Perform scroll action on the UI thread to increment the slider.
            scrollRange(inputNodeVirtualViewId, ACTION_SCROLL_FORWARD);

            // Refresh our node info to get the latest RangeInfo child object.
            mNodeInfo = createAccessibilityNodeInfo(inputNodeVirtualViewId);

            // Confirm slider values.
            Assert.assertEquals(
                    INPUT_RANGE_VALUE_MISMATCH,
                    20 + i,
                    mNodeInfo.getRangeInfo().getCurrent(),
                    0.001);
        }

        // Perform a series of slider decrements and check results.
        for (int i = 1; i <= 20; i++) {
            // Perform scroll action on the UI thread to decrement the slider.
            scrollRange(inputNodeVirtualViewId, ACTION_SCROLL_BACKWARD);

            // Refresh our node info to get the latest RangeInfo child object.
            mNodeInfo = createAccessibilityNodeInfo(inputNodeVirtualViewId);

            // Confirm slider values.
            Assert.assertEquals(
                    INPUT_RANGE_VALUE_MISMATCH,
                    30 - i,
                    mNodeInfo.getRangeInfo().getCurrent(),
                    0.001);
        }
    }

    /**
     * Test <input type="range"> nodes and events for incrementing/decrementing value with actions.
     */
    @Test
    @SmallTest
    public void testNodeInfo_inputTypeRangeSmall() throws Throwable {
        // Create a basic input range, and find the associated |AccessibilityNodeInfo| object.
        setupTestWithHTML("<input type='range' min='0' max='10' value='0'>");

        // Find the input range and assert we have the correct node.
        int inputNodeVirtualViewId = waitForNodeMatching(sRangeInfoMatcher, "");
        mNodeInfo = createAccessibilityNodeInfo(inputNodeVirtualViewId);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);
        Assert.assertEquals(NODE_TIMEOUT_ERROR, 0, mNodeInfo.getRangeInfo().getMin(), 0.001);
        Assert.assertEquals(NODE_TIMEOUT_ERROR, 10, mNodeInfo.getRangeInfo().getMax(), 0.001);

        // Perform a series of slider increments and check results.
        for (int i = 1; i <= 10; i++) {
            scrollRange(inputNodeVirtualViewId, ACTION_SCROLL_FORWARD);
            mNodeInfo = createAccessibilityNodeInfo(inputNodeVirtualViewId);
            Assert.assertEquals(
                    INPUT_RANGE_VALUE_MISMATCH, i, mNodeInfo.getRangeInfo().getCurrent(), 0.001);
        }

        // Perform a series of slider decrements and check results.
        for (int i = 1; i <= 10; i++) {
            scrollRange(inputNodeVirtualViewId, ACTION_SCROLL_BACKWARD);
            mNodeInfo = createAccessibilityNodeInfo(inputNodeVirtualViewId);
            Assert.assertEquals(
                    INPUT_RANGE_VALUE_MISMATCH,
                    10 - i,
                    mNodeInfo.getRangeInfo().getCurrent(),
                    0.001);
        }
    }

    /** Test <input type="range"> nodes move by a minimum value with increment/decrement actions. */
    @Test
    @SmallTest
    public void testNodeInfo_inputTypeRange_withRequiredMin() throws Throwable {
        // Create a basic input range, and find the associated |AccessibilityNodeInfo| object.
        setupTestWithHTML("<input type='range' min='0' max='1000' step='50'>");

        // Find the input range and assert we have the correct node.
        int inputNodeVirtualViewId = waitForNodeMatching(sRangeInfoMatcher, "");
        mNodeInfo = createAccessibilityNodeInfo(inputNodeVirtualViewId);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);
        Assert.assertEquals(NODE_TIMEOUT_ERROR, 0, mNodeInfo.getRangeInfo().getMin(), 0.001);
        Assert.assertEquals(NODE_TIMEOUT_ERROR, 1000, mNodeInfo.getRangeInfo().getMax(), 0.001);

        // Perform a series of slider increments and check results.
        for (int i = 1; i <= 10; i++) {
            scrollRange(inputNodeVirtualViewId, ACTION_SCROLL_FORWARD);
            mNodeInfo = createAccessibilityNodeInfo(inputNodeVirtualViewId);
            Assert.assertEquals(
                    INPUT_RANGE_VALUE_MISMATCH,
                    500 + (50 * i),
                    mNodeInfo.getRangeInfo().getCurrent(),
                    0.001);
        }

        // Perform a series of slider decrements and check results.
        for (int i = 1; i <= 20; i++) {
            scrollRange(inputNodeVirtualViewId, ACTION_SCROLL_BACKWARD);
            mNodeInfo = createAccessibilityNodeInfo(inputNodeVirtualViewId);
            Assert.assertEquals(
                    INPUT_RANGE_VALUE_MISMATCH,
                    1000 - (50 * i),
                    mNodeInfo.getRangeInfo().getCurrent(),
                    0.001);
        }
    }

    /**
     * Test |AccessibilityNodeInfo| object for node with spelling error, and ensure the spelling
     * error is encoded as a Spannable.
     */
    @Test
    @SmallTest
    @DisabledTest(message = "crbug.com/521495846")
    public void testNodeInfo_spellingError() throws Throwable {
        setupTestWithHTML("<input type='text' value='one wordd has an error'>");

        // Call a test API to explicitly add a spelling error in the same format as
        // would be generated if spelling correction was enabled. Clear our cache for this node.
        int textNodeVirtualViewId =
                waitForNodeMatching(sClassNameMatcher, "android.widget.EditText");
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivityTestRule.mWcax.addSpellingErrorForTesting(textNodeVirtualViewId, 4, 9);
                });
        clearNodeInfoCacheForGivenId(textNodeVirtualViewId);

        // Focus on the node so the suggestions get populated.
        focusNode(textNodeVirtualViewId);

        // Get |AccessibilityNodeInfo| object and confirm it is not null.
        mNodeInfo = createAccessibilityNodeInfo(textNodeVirtualViewId);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);

        // Assert that the node's text has a SuggestionSpan surrounding the proper word.
        CharSequence text = mNodeInfo.getText();
        Assert.assertTrue(SPELLING_ERROR, text instanceof Spannable);

        Spannable spannable = (Spannable) text;
        SuggestionSpan[] spans = spannable.getSpans(0, text.length(), SuggestionSpan.class);
        Assert.assertNotNull(SPELLING_ERROR, spans);
        Assert.assertEquals(SPELLING_ERROR, 1, spans.length);
        Assert.assertEquals(SPELLING_ERROR, 4, spannable.getSpanStart(spans[0]));
        Assert.assertEquals(SPELLING_ERROR, 9, spannable.getSpanEnd(spans[0]));
    }

    /** Test |AccessibilityNodeInfo| object for character bounds for a node in Android O. */
    @Test
    @SmallTest
    public void testNodeInfo_extraDataAdded_characterLocations() {
        setupTestWithHTML("<h1>Simple test page</h1><section><p>Text</p></section>");

        // Wait until we find a node in the accessibility tree with the text "Text".
        int textNodeVirtualViewId = waitForNodeMatching(sTextMatcher, "Text");
        mNodeInfo = createAccessibilityNodeInfo(textNodeVirtualViewId);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);

        // Call the API we want to test - addExtraDataToAccessibilityNodeInfo.
        final Bundle arguments = new Bundle();
        arguments.putInt(EXTRA_DATA_TEXT_CHARACTER_LOCATION_ARG_START_INDEX, 0);
        arguments.putInt(EXTRA_DATA_TEXT_CHARACTER_LOCATION_ARG_LENGTH, 4);

        // addExtraDataToAccessibilityNodeInfo() will end up calling RenderFrameHostImpl's method
        // AccessibilityPerformAction() in the C++ code, which needs to be run from the UI thread.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivityTestRule.mNodeProvider.addExtraDataToAccessibilityNodeInfo(
                            textNodeVirtualViewId,
                            mNodeInfo,
                            EXTRA_DATA_TEXT_CHARACTER_LOCATION_KEY,
                            arguments);
                });

        // It should return a result, but all of the rects will be the same because it hasn't
        // loaded inline text boxes yet.
        Bundle extras = mNodeInfo.getExtras();
        RectF[] result =
                (RectF[]) extras.getParcelableArray(EXTRA_DATA_TEXT_CHARACTER_LOCATION_KEY);
        Assert.assertNotEquals(result, null);
        Assert.assertEquals(4, result.length);
        Assert.assertEquals(result[0], result[1]);
        Assert.assertEquals(result[0], result[2]);
        Assert.assertEquals(result[0], result[3]);

        // The role string should be a camel cased programmatic identifier.
        CharSequence roleString = extras.getCharSequence(EXTRAS_KEY_CHROME_ROLE);
        Assert.assertEquals("paragraph", roleString.toString());

        // The data needed for text character locations loads asynchronously. Block until
        // it successfully returns the character bounds.
        CriteriaHelper.pollUiThread(
                () -> {
                    AccessibilityNodeInfoCompat textNode =
                            createAccessibilityNodeInfo(textNodeVirtualViewId);
                    mActivityTestRule.mNodeProvider.addExtraDataToAccessibilityNodeInfo(
                            textNodeVirtualViewId,
                            textNode,
                            EXTRA_DATA_TEXT_CHARACTER_LOCATION_KEY,
                            arguments);
                    Bundle textNodeExtras = textNode.getExtras();
                    RectF[] textNodeResults =
                            (RectF[])
                                    textNodeExtras.getParcelableArray(
                                            EXTRA_DATA_TEXT_CHARACTER_LOCATION_KEY);
                    Criteria.checkThat(textNodeResults, Matchers.arrayWithSize(4));
                    Criteria.checkThat(textNodeResults[0], Matchers.not(textNodeResults[1]));
                });

        // The final result should be the separate bounding box of all four characters.
        mNodeInfo = createAccessibilityNodeInfo(textNodeVirtualViewId);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivityTestRule.mNodeProvider.addExtraDataToAccessibilityNodeInfo(
                            textNodeVirtualViewId,
                            mNodeInfo,
                            EXTRA_DATA_TEXT_CHARACTER_LOCATION_KEY,
                            arguments);
                });

        extras = mNodeInfo.getExtras();
        result = (RectF[]) extras.getParcelableArray(EXTRA_DATA_TEXT_CHARACTER_LOCATION_KEY);
        Assert.assertNotEquals(result[0], result[1]);
        Assert.assertNotEquals(result[0], result[2]);
        Assert.assertNotEquals(result[0], result[3]);

        // All four should have nonzero left, top, width, and height
        for (int i = 0; i < 4; ++i) {
            Assert.assertTrue(result[i].left > 0);
            Assert.assertTrue(result[i].top > 0);
            Assert.assertTrue(result[i].width() > 0);
            Assert.assertTrue(result[i].height() > 0);
        }

        // They should be in order.
        Assert.assertTrue(result[0].left < result[1].left);
        Assert.assertTrue(result[1].left < result[2].left);
        Assert.assertTrue(result[2].left < result[3].left);
    }

    /** Test |AccessibilityNodeInfo| object for character bounds for a text field node. */
    @Test
    @SmallTest
    public void testNodeInfo_extraDataAdded_characterLocationsInTextField() {
        final String text = "Some text that is long so it wraps";
        final int linebreakIndex = 18;
        setupTestWithHTML("<textarea rows=\"2\" cols=\"20\">" + text + "</textarea>");

        // Wait until we find a node in the accessibility tree with the text "Text".
        int textNodeVirtualViewId = waitForNodeMatching(sTextMatcher, text);
        mNodeInfo = createAccessibilityNodeInfo(textNodeVirtualViewId);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);

        // Call the API we want to test - addExtraDataToAccessibilityNodeInfo.
        final Bundle arguments = new Bundle();
        arguments.putInt(EXTRA_DATA_TEXT_CHARACTER_LOCATION_ARG_START_INDEX, 0);
        arguments.putInt(EXTRA_DATA_TEXT_CHARACTER_LOCATION_ARG_LENGTH, text.length());

        // addExtraDataToAccessibilityNodeInfo() will end up calling RenderFrameHostImpl's method
        // AccessibilityPerformAction() in the C++ code, which needs to be run from the UI thread.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivityTestRule.mNodeProvider.addExtraDataToAccessibilityNodeInfo(
                            textNodeVirtualViewId,
                            mNodeInfo,
                            EXTRA_DATA_TEXT_CHARACTER_LOCATION_KEY,
                            arguments);
                });

        // The data needed for text character locations loads asynchronously. Block until
        // it successfully returns the character bounds.
        CriteriaHelper.pollUiThread(
                () -> {
                    AccessibilityNodeInfoCompat textNode =
                            createAccessibilityNodeInfo(textNodeVirtualViewId);
                    mActivityTestRule.mNodeProvider.addExtraDataToAccessibilityNodeInfo(
                            textNodeVirtualViewId,
                            textNode,
                            EXTRA_DATA_TEXT_CHARACTER_LOCATION_KEY,
                            arguments);
                    Bundle textNodeExtras = textNode.getExtras();
                    RectF[] textNodeResults =
                            (RectF[])
                                    textNodeExtras.getParcelableArray(
                                            EXTRA_DATA_TEXT_CHARACTER_LOCATION_KEY);
                    Criteria.checkThat(textNodeResults, Matchers.arrayWithSize(text.length()));
                    Criteria.checkThat(textNodeResults[0], Matchers.not(textNodeResults[1]));
                });

        // The final result should be the separate bounding box of all four characters.
        mNodeInfo = createAccessibilityNodeInfo(textNodeVirtualViewId);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivityTestRule.mNodeProvider.addExtraDataToAccessibilityNodeInfo(
                            textNodeVirtualViewId,
                            mNodeInfo,
                            EXTRA_DATA_TEXT_CHARACTER_LOCATION_KEY,
                            arguments);
                });

        Bundle extras = mNodeInfo.getExtras();
        // The role string should be a camel cased programmatic identifier.
        CharSequence roleString = extras.getCharSequence(EXTRAS_KEY_CHROME_ROLE);
        Assert.assertEquals("textField", roleString.toString());

        RectF[] result =
                (RectF[]) extras.getParcelableArray(EXTRA_DATA_TEXT_CHARACTER_LOCATION_KEY);
        Assert.assertNotEquals(result, null);
        Assert.assertEquals(text.length(), result.length);

        StringBuilder sb = new StringBuilder();
        for (RectF rect : result) {
            sb.append(rect.toString());
            sb.append(" ");
        }
        Log.d(TAG, "result: [%s]", sb.toString());

        for (int i = 1; i < text.length(); i++) {
            Assert.assertNotEquals("For index=" + i, result[0], result[i]);
        }

        // All bounds should have nonzero left, top, width, and height
        for (RectF rect : result) {
            String msg = "For RectF=" + rect.toString();
            Assert.assertTrue(msg, rect.left > 0);
            Assert.assertTrue(msg, rect.top > 0);
            Assert.assertTrue(msg, rect.width() > 0);
            Assert.assertTrue(msg, rect.height() > 0);
        }

        // They should be in order.
        float prevX = result[0].left;
        float prevY = result[0].top;
        for (int i = 1; i < result.length; i++) {
            String msg = "For index=" + i + " char=\"" + text.charAt(i) + "\"";
            if (i == linebreakIndex) {
                Assert.assertTrue(msg, prevX > result[i].left);
                Assert.assertTrue(msg, prevY < result[i].top);
                prevX = result[i].left;
                prevY = result[i].top;
                continue;
            }
            Assert.assertTrue(msg, prevX < result[i].left);
            Assert.assertEquals(msg, prevY, result[i].top, /* delta= */ 0);
            prevX = result[i].left;
        }
    }

    /**
     * Test |AccessibilityNodeInfo| object for character bounds in screen coordinates should be
     * different in window coordinates.
     */
    @Test
    @SmallTest
    public void testNodeInfo_extraDataAdded_characterLocationsInScreenDiffersFromInWindow() {
        setupTestWithHTML("<h1>Simple test page</h1><section><p>Text</p></section>");

        // Wait until we find a node in the accessibility tree with the text "Text".
        int textNodeVirtualViewId = waitForNodeMatching(sTextMatcher, "Text");
        mNodeInfo = createAccessibilityNodeInfo(textNodeVirtualViewId);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);

        // Call the API we want to test - addExtraDataToAccessibilityNodeInfo.
        final Bundle arguments = new Bundle();
        arguments.putInt(EXTRA_DATA_TEXT_CHARACTER_LOCATION_ARG_START_INDEX, 0);
        arguments.putInt(EXTRA_DATA_TEXT_CHARACTER_LOCATION_ARG_LENGTH, 4);

        // Load bounds in screen coordinates.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivityTestRule.mNodeProvider.addExtraDataToAccessibilityNodeInfo(
                            textNodeVirtualViewId,
                            mNodeInfo,
                            EXTRA_DATA_TEXT_CHARACTER_LOCATION_KEY,
                            arguments);
                });

        Bundle extrasInScreen = mNodeInfo.getExtras();
        RectF[] resultInScreen =
                (RectF[]) extrasInScreen.getParcelableArray(EXTRA_DATA_TEXT_CHARACTER_LOCATION_KEY);
        RectF boundsInScreen = resultInScreen[0];

        // Load bounds in window coordinates.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivityTestRule.mNodeProvider.addExtraDataToAccessibilityNodeInfo(
                            textNodeVirtualViewId,
                            mNodeInfo,
                            EXTRA_DATA_TEXT_CHARACTER_LOCATION_IN_WINDOW_KEY,
                            arguments);
                });
        Bundle extrasInWindow = mNodeInfo.getExtras();
        RectF[] resultInWindow =
                (RectF[])
                        extrasInWindow.getParcelableArray(
                                EXTRA_DATA_TEXT_CHARACTER_LOCATION_IN_WINDOW_KEY);
        RectF boundsInWindow = resultInWindow[0];

        // Bounds in window should be no larger than bounds in screen, since coordinates in screen
        // is the coordinates in window plus the location of the window.
        Assert.assertTrue(boundsInWindow.left <= boundsInScreen.left);
        Assert.assertTrue(boundsInWindow.top <= boundsInScreen.top);
    }

    /** Test |AccessibilityNodeInfo| object for image data for a node in Android O. */
    @Test
    @SmallTest
    public void testNodeInfo_extraDataAdded_imageData() {
        // Setup test page with example image (20px red square).
        setupTestWithHTML(
                """
                <img
                  id="id1"
                  src="data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAABQAAAAUCAIAAAAC64paAAAAGElEQVR4AWOsZiAfDLDmUc2jmkc1j2oGADloCbFEqE6LAAAAAElFTkSuQmCC"
                />
                """);

        // Find the image node.
        int imageViewId = waitForNodeMatching(sViewIdResourceNameMatcher, "id1");
        mNodeInfo = createAccessibilityNodeInfo(imageViewId);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);

        // There should be no image data in the node currently.
        Assert.assertFalse(
                NODE_TIMEOUT_ERROR, mNodeInfo.getExtras().containsKey(EXTRAS_KEY_IMAGE_DATA));

        // The image data is added asynchronously, call the API and poll until it has been added.
        CriteriaHelper.pollUiThread(
                () -> {
                    mActivityTestRule.mNodeProvider.addExtraDataToAccessibilityNodeInfo(
                            imageViewId,
                            mNodeInfo,
                            EXTRAS_DATA_REQUEST_IMAGE_DATA_KEY,
                            new Bundle());
                    return mNodeInfo.getExtras().containsKey(EXTRAS_KEY_IMAGE_DATA);
                });

        // Verify a byte array of sufficient size has been added to the node.
        Assert.assertTrue(
                IMAGE_DATA_BUNDLE_EXTRA_ERROR,
                mNodeInfo.getExtras().containsKey(EXTRAS_KEY_IMAGE_DATA));
        Assert.assertNotNull(
                IMAGE_DATA_BUNDLE_EXTRA_ERROR,
                mNodeInfo.getExtras().getByteArray(EXTRAS_KEY_IMAGE_DATA));
        Assert.assertTrue(
                IMAGE_DATA_BUNDLE_EXTRA_ERROR,
                mNodeInfo.getExtras().getByteArray(EXTRAS_KEY_IMAGE_DATA).length > 50);
    }

    private int getAbsoluteDrawingOrderForId(String id) {
        // Wait until we find a node in the accessibility tree with the specified text.
        int textNodeVirtualViewId = waitForNodeMatching(sViewIdResourceNameMatcher, id);
        mNodeInfo = createAccessibilityNodeInfo(textNodeVirtualViewId);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);

        // Call the API we want to test - addExtraDataToAccessibilityNodeInfo.
        // This needs to run on the UI thread.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivityTestRule.mNodeProvider.addExtraDataToAccessibilityNodeInfo(
                            textNodeVirtualViewId,
                            mNodeInfo,
                            EXTRA_DATA_ABSOLUTE_DRAWING_ORDER_KEY,
                            null);
                });

        Bundle extras = mNodeInfo.getExtras();
        return extras.getInt(EXTRA_DATA_ABSOLUTE_DRAWING_ORDER_KEY);
    }

    /** Test |AccessibilityNodeInfo| object for correct paint order values. */
    @Test
    @SmallTest
    @EnableFeatures("XrDevice") // Paint order only available on XR devices for performance reasons
    @CommandLineFlags.Add({"force-renderer-accessibility"})
    public void testNodeInfo_extraDataAdded_paintOrder() {
        // Green box with a red box on top of it, and a blue box on top of both.
        // We include JS handlers in case we optimize out non-interactable regions in the future.
        setupTestWithHTML(
                """
                <div id="red" style="position: absolute; top: 10px;
                                     left: 10px; width: 60px; height: 60px;
                                     background: red; z-index: 1;">red</div>
                <div id="blue" style="position: absolute; top: 30px;
                                      left: 30px; width: 60px; height: 60px;
                                      background: blue; z-index: 1;">blue</div>
                <div id="green" style="width: 100px; height: 100px;
                                       background: lightgreen;">green</div>
                <script>
                    red.onclick = () => alert('red');
                    blue.onclick = () => alert('blue');
                    green.onclick = () => alert('green');
                </script>
                """);

        int resultRed = getAbsoluteDrawingOrderForId("red");
        int resultBlue = getAbsoluteDrawingOrderForId("blue");
        int resultGreen = getAbsoluteDrawingOrderForId("green");

        // They should be in correct order.
        Assert.assertTrue(resultGreen < resultRed);
        Assert.assertTrue(resultRed < resultBlue);
    }

    /**
     * Test |AccessibilityNodeInfo| object for correct paint order values, this time adding
     * "will-change: transform" to each of the divs to force Chromium to put them on different
     * cc::Layers.
     */
    @Test
    @SmallTest
    @EnableFeatures("XrDevice") // Paint order only available on XR devices for performance reasons
    @CommandLineFlags.Add({"force-renderer-accessibility"})
    public void testNodeInfo_extraDataAdded_paintOrderWillChangeTransform() {
        // Green box with a red box on top of it, and a blue box on top of both.
        // We include JS handlers in case we optimize out non-interactable regions in the future.
        setupTestWithHTML(
                """
                <div id="red" style="position: absolute; top: 10px;
                                     left: 10px; width: 60px; height: 60px;
                                     background: red; z-index: 1;
                                     will-change: transform;">red</div>
                <div id="blue" style="position: absolute; top: 30px;
                                      left: 30px; width: 60px; height: 60px;
                                      background: blue; z-index: 1;
                                      will-change: transform;">blue</div>
                <div id="green" style="width: 100px; height: 100px;
                                       background: lightgreen;
                                       will-change: transform;">green</div>
                <script>
                    red.onclick = () => alert('red');
                    blue.onclick = () => alert('blue');
                    green.onclick = () => alert('green');
                </script>
                """);

        int resultRed = getAbsoluteDrawingOrderForId("red");
        int resultBlue = getAbsoluteDrawingOrderForId("blue");
        int resultGreen = getAbsoluteDrawingOrderForId("green");

        // They should be in correct order.
        Assert.assertTrue(resultGreen < resultRed);
        Assert.assertTrue(resultRed < resultBlue);
    }

    @Test
    @SmallTest
    public void testNodeInfo_extras_unclippedBounds() throws Throwable {
        // Build a simple web page with a scrollable view and wait for all paragraphs to load.
        setupTestFromFile("content/test/data/android/scroll_element_offscreen.html");
        int vvIdDiv = waitForNodeMatching(sViewIdResourceNameMatcher, "scroll_view");
        waitForChildCount(vvIdDiv, 100);

        // Accessibility-focus the root WebView so auto-focus does not scroll back up.
        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        focusAccessibilityNode(rootVvid);

        // Scroll the bottom paragraph onto screen so the container top moves above the viewport.
        int lastParagraphVvid = waitForNodeMatching(sTextMatcher, "Example Text 99");
        scrollNodeOnScreenAndWaitForContainerTopOffscreen(lastParagraphVvid, vvIdDiv);

        mActivityTestRule.sendEndOfTestSignal();

        mNodeInfo = createAccessibilityNodeInfo(vvIdDiv);
        Assert.assertNotNull(NODE_EXTRAS_UNCLIPPED_ERROR, mNodeInfo.getExtras());
        Assert.assertTrue(
                NODE_EXTRAS_UNCLIPPED_ERROR,
                mNodeInfo.getExtras().getInt(EXTRAS_KEY_UNCLIPPED_TOP) < 0);
        Assert.assertTrue(
                NODE_EXTRAS_UNCLIPPED_ERROR,
                mNodeInfo.getExtras().getInt(EXTRAS_KEY_UNCLIPPED_BOTTOM) > 0);
    }

    /**
     * Test |AccessibilityNodeInfo| object actions for node is specifically user scrollable, and not
     * just programmatically scrollable.
     */
    @Test
    @SmallTest
    public void testNodeInfo_Actions_OverflowHidden() throws Throwable {
        // Build a simple web page with a div and overflow:hidden
        setupTestWithHTML(
                """
                <div role="group" title="1234" style="overflow: hidden; width: 200px; height: 50px">
                  <p>Example Paragraph 1</p>
                  <p>Example Paragraph 2</p>
                </div>
                """);

        // Define our root node and paragraph node IDs by looking for their text.
        int vvIdDiv = waitForNodeMatching(sTextMatcher, "1234");
        int vvIdP1 = waitForNodeMatching(sTextMatcher, "Example Paragraph 1");
        int vvIdP2 = waitForNodeMatching(sTextMatcher, "Example Paragraph 2");

        // Get the |AccessibilityNodeInfo| objects for our nodes.
        AccessibilityNodeInfoCompat nodeInfoDiv = createAccessibilityNodeInfo(vvIdDiv);
        AccessibilityNodeInfoCompat nodeInfoP1 = createAccessibilityNodeInfo(vvIdP1);
        AccessibilityNodeInfoCompat nodeInfoP2 = createAccessibilityNodeInfo(vvIdP2);

        // Assert we have the correct nodes.
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfoDiv);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfoP1);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfoP2);

        // Assert the scroll actions are not present in any of the objects.
        assertActionsContainNoScrolls(nodeInfoDiv);
        assertActionsContainNoScrolls(nodeInfoP1);
        assertActionsContainNoScrolls(nodeInfoP2);

        // Traverse to the next node, then re-assert.
        performActionOnUiThread(vvIdDiv, ACTION_NEXT_HTML_ELEMENT, new Bundle());
        assertActionsContainNoScrolls(nodeInfoDiv);
        assertActionsContainNoScrolls(nodeInfoP1);
        assertActionsContainNoScrolls(nodeInfoP2);

        // Repeat.
        performActionOnUiThread(vvIdP1, ACTION_NEXT_HTML_ELEMENT, new Bundle());
        assertActionsContainNoScrolls(nodeInfoDiv);
        assertActionsContainNoScrolls(nodeInfoP1);
        assertActionsContainNoScrolls(nodeInfoP2);
    }

    /** Test |AccessibilityNodeInfo| object actions for node is user scrollable. */
    @Test
    @SmallTest
    public void testNodeInfo_Actions_OverflowScroll() throws Throwable {
        // Build a simple web page with a div and overflow:scroll
        setupTestWithHTML(
                """
                <div id="div1" title="1234" style="overflow: scroll; width: 200px; height: 50px">
                  <p id="p1" tabindex="0">Example Paragraph 1</p>
                  <p id="p2" tabindex="0">Example Paragraph 2</p>
                </div>
                """);

        // Define our root node and paragraph node IDs by looking for their ids.
        int vvIdDiv = waitForNodeMatching(sViewIdResourceNameMatcher, "div1");
        int vvIdP1 = waitForNodeMatching(sViewIdResourceNameMatcher, "p1");
        int vvIdP2 = waitForNodeMatching(sViewIdResourceNameMatcher, "p2");

        // Get the |AccessibilityNodeInfo| objects for our nodes.
        AccessibilityNodeInfoCompat nodeInfoDiv = createAccessibilityNodeInfo(vvIdDiv);
        AccessibilityNodeInfoCompat nodeInfoP1 = createAccessibilityNodeInfo(vvIdP1);
        AccessibilityNodeInfoCompat nodeInfoP2 = createAccessibilityNodeInfo(vvIdP2);

        // Assert we have the correct nodes.
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfoDiv);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfoP1);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfoP2);

        // Assert the scroll actions ARE present for our div node, but not the others.
        Assert.assertTrue(nodeInfoDiv.getActionList().contains(ACTION_SCROLL_FORWARD));
        Assert.assertTrue(nodeInfoDiv.getActionList().contains(ACTION_SCROLL_DOWN));
        assertActionsContainNoScrolls(nodeInfoP1);
        assertActionsContainNoScrolls(nodeInfoP2);

        // Traverse to the next node, then re-assert.
        performActionOnUiThread(vvIdDiv, ACTION_NEXT_HTML_ELEMENT, new Bundle());
        Assert.assertTrue(nodeInfoDiv.getActionList().contains(ACTION_SCROLL_FORWARD));
        Assert.assertTrue(nodeInfoDiv.getActionList().contains(ACTION_SCROLL_DOWN));
        assertActionsContainNoScrolls(nodeInfoP1);
        assertActionsContainNoScrolls(nodeInfoP2);

        // Repeat.
        performActionOnUiThread(vvIdP1, ACTION_NEXT_HTML_ELEMENT, new Bundle());
        Assert.assertTrue(nodeInfoDiv.getActionList().contains(ACTION_SCROLL_FORWARD));
        Assert.assertTrue(nodeInfoDiv.getActionList().contains(ACTION_SCROLL_DOWN));
        assertActionsContainNoScrolls(nodeInfoP1);
        assertActionsContainNoScrolls(nodeInfoP2);
    }

    /** Test that isVisibleToUser and offscreen extra are properly reflecting obscured views. */
    @Test
    @SmallTest
    public void testNodeInfo_isVisibleToUser_offscreenCSS() {
        // Build a simple web page with nodes that are clipped by CSS.
        setupTestFromFile("content/test/data/android/hide_visible_elements_with_css.html");

        // Find relevant nodes in the list.
        int vvIdText1 = waitForNodeMatching(sTextMatcher, "1");
        int vvIdText2 = waitForNodeMatching(sTextMatcher, "6");
        int vvIdText3 = waitForNodeMatching(sTextMatcher, "9");
        AccessibilityNodeInfoCompat nodeInfo1 = createAccessibilityNodeInfo(vvIdText1);
        AccessibilityNodeInfoCompat nodeInfo2 = createAccessibilityNodeInfo(vvIdText2);
        AccessibilityNodeInfoCompat nodeInfo3 = createAccessibilityNodeInfo(vvIdText3);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo1);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo2);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo3);

        // Signal end of test.
        mActivityTestRule.sendEndOfTestSignal();

        // Check visibility of each element, all text nodes should be visible.
        Assert.assertTrue(VISIBLE_TO_USER_ERROR, nodeInfo1.isVisibleToUser());
        Assert.assertTrue(VISIBLE_TO_USER_ERROR, nodeInfo2.isVisibleToUser());
        Assert.assertTrue(VISIBLE_TO_USER_ERROR, nodeInfo3.isVisibleToUser());

        // Check for offscreen Bundle extra, the second two texts should contain.
        Assert.assertFalse(
                OFFSCREEN_BUNDLE_EXTRA_ERROR,
                nodeInfo1.getExtras().containsKey(EXTRAS_KEY_OFFSCREEN));
        Assert.assertTrue(
                OFFSCREEN_BUNDLE_EXTRA_ERROR,
                nodeInfo2.getExtras().containsKey(EXTRAS_KEY_OFFSCREEN));
        Assert.assertTrue(
                OFFSCREEN_BUNDLE_EXTRA_ERROR,
                nodeInfo2.getExtras().getBoolean(EXTRAS_KEY_OFFSCREEN));
        Assert.assertTrue(
                OFFSCREEN_BUNDLE_EXTRA_ERROR,
                nodeInfo3.getExtras().containsKey(EXTRAS_KEY_OFFSCREEN));
        Assert.assertTrue(
                OFFSCREEN_BUNDLE_EXTRA_ERROR,
                nodeInfo3.getExtras().getBoolean(EXTRAS_KEY_OFFSCREEN));
    }

    /** Test that occluded views are not visible to accessibility. */
    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_HANDLE_OCCLUDING_VIEWS)
    public void testOcclusion() throws Throwable {
        setupTestWithHTML(
                """
                <button id="button1"
                    style="position: absolute; left: 10px; top: 10px; width: 100px; height: 50px">
                  Button 1
                </button>
                <button id="button2"
                    style="position: absolute; left: 10px; top: 70px; width: 100px; height: 50px">
                  Button 2
                </button>
                """);

        // Find the buttons.
        int button1VvId = waitForNodeMatching(sViewIdResourceNameMatcher, "button1");
        int button2VvId = waitForNodeMatching(sViewIdResourceNameMatcher, "button2");

        AccessibilityNodeInfoCompat button1NodeInfo = createAccessibilityNodeInfo(button1VvId);
        AccessibilityNodeInfoCompat button2NodeInfo = createAccessibilityNodeInfo(button2VvId);

        Assert.assertNotNull(NODE_TIMEOUT_ERROR, button1NodeInfo);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, button2NodeInfo);

        // Both buttons should be visible initially.
        Assert.assertTrue(VISIBLE_TO_USER_ERROR, button1NodeInfo.isVisibleToUser());
        Assert.assertTrue(VISIBLE_TO_USER_ERROR, button2NodeInfo.isVisibleToUser());

        // Get bounds for button 1 to occlude it.
        Rect button1Bounds = new Rect();
        button1NodeInfo.getBoundsInScreen(button1Bounds);

        int occluderViewId = 1;

        // Occlude button 1.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivityTestRule.mWcax.setOccludingRect(button1Bounds, occluderViewId);
                });

        // Button 1 should now be invisible, button 2 should still be visible.
        button1NodeInfo = createAccessibilityNodeInfo(button1VvId);
        button2NodeInfo = createAccessibilityNodeInfo(button2VvId);
        Assert.assertFalse(VISIBLE_TO_USER_ERROR, button1NodeInfo.isVisibleToUser());
        Assert.assertTrue(VISIBLE_TO_USER_ERROR, button2NodeInfo.isVisibleToUser());

        // Remove occlusion.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivityTestRule.mWcax.setOccludingRect(null, occluderViewId);
                });

        // Button 1 should be visible again.
        button1NodeInfo = createAccessibilityNodeInfo(button1VvId);
        Assert.assertTrue(VISIBLE_TO_USER_ERROR, button1NodeInfo.isVisibleToUser());
    }

    /** Test that handleHover does not fire events for occluded nodes. */
    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_HANDLE_OCCLUDING_VIEWS)
    public void testHandleHover_occludedNode() throws Throwable {
        setupTestWithHTML(
                """
                <button id="button1"
                    style="position: absolute; left: 10px; top: 10px; width: 100px; height: 50px">
                  Button 1
                </button>
                """);

        int button1VvId = waitForNodeMatching(sViewIdResourceNameMatcher, "button1");
        AccessibilityNodeInfoCompat button1NodeInfo = createAccessibilityNodeInfo(button1VvId);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, button1NodeInfo);

        // Get bounds for button 1 to occlude it.
        Rect button1Bounds = new Rect();
        button1NodeInfo.getBoundsInScreen(button1Bounds);

        int occluderViewId = 1;

        // Set hover state to true so handleHover can process events.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AccessibilityStateTestHelper.setIsTouchExplorationEnabledForTesting(true);
                    mActivityTestRule.mWcax.onHoverEventNoRenderer(
                            android.view.MotionEvent.obtain(
                                    0, 0, android.view.MotionEvent.ACTION_HOVER_ENTER, 0, 0, 0));
                });

        // Test hover when not occluded.
        mTestData.setReceivedHoverEvent(false);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivityTestRule.mWcax.handleHover(button1VvId);
                });
        CriteriaHelper.pollUiThread(() -> mTestData.hasReceivedHoverEvent());

        // Clear events.
        mTestData.setReceivedHoverEvent(false);

        // Hover another node to clear mLastHoverId
        int rootId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mActivityTestRule.mWcax.getRootIdForTesting());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivityTestRule.mWcax.handleHover(rootId);
                });
        CriteriaHelper.pollUiThread(() -> mTestData.hasReceivedHoverEvent());
        mTestData.setReceivedHoverEvent(false);

        // Occlude button 1.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivityTestRule.mWcax.setOccludingRect(button1Bounds, occluderViewId);
                });

        // Hover button 1 again.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivityTestRule.mWcax.handleHover(button1VvId);
                });

        // We shouldn't receive any event.
        // Check for a short time to verify no event was received.
        long startTime = System.currentTimeMillis();
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            "Hover event should not be received for an occluded node",
                            mTestData.hasReceivedHoverEvent(),
                            Matchers.is(false));
                    return System.currentTimeMillis() - startTime >= 3000;
                });
    }

    /** Test that partially occluded views are handled correctly by accessibility. */
    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_HANDLE_OCCLUDING_VIEWS)
    public void testPartialOcclusion() throws Throwable {
        setupTestWithHTML(
                """
                <button id="button1"
                    style="position: absolute; left: 10px; top: 10px; width: 100px; height: 50px">
                  Button 1
                </button>
                """);

        int button1VvId = waitForNodeMatching(sViewIdResourceNameMatcher, "button1");
        AccessibilityNodeInfoCompat button1NodeInfo = createAccessibilityNodeInfo(button1VvId);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, button1NodeInfo);

        // Button should be visible initially.
        Assert.assertTrue(VISIBLE_TO_USER_ERROR, button1NodeInfo.isVisibleToUser());

        // Get bounds for button 1 to occlude it.
        Rect button1Bounds = new Rect();
        button1NodeInfo.getBoundsInScreen(button1Bounds);

        // Occlude 50% of the button.
        Rect partialOcclusionRect = new Rect(button1Bounds);
        partialOcclusionRect.right = partialOcclusionRect.left + (partialOcclusionRect.width() / 2);

        int minorOccluderViewId = 1;
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivityTestRule.mWcax.setOccludingRect(
                            partialOcclusionRect, minorOccluderViewId);
                });

        // Button 1 should still be visible.
        button1NodeInfo = createAccessibilityNodeInfo(button1VvId);
        Assert.assertTrue(VISIBLE_TO_USER_ERROR, button1NodeInfo.isVisibleToUser());

        // Now occlude 80% of the button.
        Rect largeOcclusionRect = new Rect(button1Bounds);
        largeOcclusionRect.right =
                largeOcclusionRect.left + (int) (largeOcclusionRect.width() * 0.8);

        int majorOccluderViewId = 1;
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // First remove the old rect, then add the new one.
                    mActivityTestRule.mWcax.setOccludingRect(null, minorOccluderViewId);
                    mActivityTestRule.mWcax.setOccludingRect(
                            largeOcclusionRect, majorOccluderViewId);
                });

        // Button 1 should now be invisible.
        button1NodeInfo = createAccessibilityNodeInfo(button1VvId);
        Assert.assertFalse(VISIBLE_TO_USER_ERROR, button1NodeInfo.isVisibleToUser());
    }

    // ------------------ Tests of performAction method ------------------ //

    /** Test that the performAction for ACTION_SET_TEXT works properly with accessibility. */
    @Test
    @SmallTest
    public void testPerformAction_setText() throws Throwable {
        // Build a simple web page with an input node to interact with.
        setupTestWithHTML("<input type='text'><button>Button</button>");

        // Find input node and button node.
        int vvid = waitForNodeMatching(sInputTypeMatcher, InputType.TYPE_CLASS_TEXT);
        mNodeInfo = createAccessibilityNodeInfo(vvid);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);
        int vvidButton = waitForNodeMatching(sTextMatcher, "Button");
        AccessibilityNodeInfoCompat buttonNodeInfo = createAccessibilityNodeInfo(vvidButton);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, buttonNodeInfo);

        // Verify that bad requests have no effect.
        Assert.assertFalse(performActionOnUiThread(vvidButton, ACTION_SET_TEXT, null));
        Assert.assertFalse(performActionOnUiThread(vvid, ACTION_SET_TEXT, null));
        Bundle bundle = new Bundle();
        bundle.putCharSequence(ACTION_ARGUMENT_SET_TEXT_CHARSEQUENCE, null);
        Assert.assertFalse(performActionOnUiThread(vvid, ACTION_SET_TEXT, bundle));

        // Send a proper action and poll for update.
        Assert.assertTrue(setText(vvid, "new text"));

        // Send end of test signal and update node.
        mActivityTestRule.sendEndOfTestSignal();
        mNodeInfo = createAccessibilityNodeInfo(vvid);

        // Verify results.
        Assert.assertEquals(PERFORM_ACTION_ERROR, "new text", mNodeInfo.getText().toString());
    }

    /** Test that the performAction for ACTION_SET_SELECTION works properly with accessibility. */
    @Test
    @SmallTest
    public void testPerformAction_setSelection() throws Throwable {
        // Build a simple web page with an input node to interact with.
        setupTestWithHTML("<input type='text' value='test text'><button>Button</button>");

        // Find input node and button node.
        int vvid = waitForNodeMatching(sInputTypeMatcher, InputType.TYPE_CLASS_TEXT);
        mNodeInfo = createAccessibilityNodeInfo(vvid);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);
        int vvidButton = waitForNodeMatching(sTextMatcher, "Button");
        AccessibilityNodeInfoCompat buttonNodeInfo = createAccessibilityNodeInfo(vvidButton);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, buttonNodeInfo);

        // Verify that a bad request has no effect.
        Assert.assertFalse(performActionOnUiThread(vvidButton, ACTION_SET_SELECTION, null));

        // Send a proper action and poll for update.
        Assert.assertTrue(setSelection(vvid, /* start= */ 2, /* end= */ 5));

        // Send end of test signal and update node.
        mActivityTestRule.sendEndOfTestSignal();
        mNodeInfo = createAccessibilityNodeInfo(vvid);

        // Verify results.
        Assert.assertEquals(PERFORM_ACTION_ERROR, 2, mNodeInfo.getTextSelectionStart());
        Assert.assertEquals(PERFORM_ACTION_ERROR, 5, mNodeInfo.getTextSelectionEnd());
    }

    /** Test extended selection on non-editable text nodes. */
    @Test
    @SmallTest
    public void testPerformAction_setExtendedSelection_nonEditable() throws Throwable {
        setupTestWithHTML(
                """
                <p id="paragraph1">Paragraph1</p>
                <p id="paragraph2">Paragraph2</p>
                <p id="paragraph3">Paragraph3</p>
                """);

        // Find nodes.
        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int paragraph1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "paragraph1");
        int paragraph2Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "paragraph2");
        int paragraph3Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "paragraph3");

        // Select all.
        setAndAssertExtendedSelection(
                rootVvid, paragraph1Vvid, 0, OFFSET_TYPE_TEXT, paragraph3Vvid, 5, OFFSET_TYPE_TEXT);

        // Some of the first two paragraphs.
        setAndAssertExtendedSelection(
                rootVvid, paragraph1Vvid, 1, OFFSET_TYPE_TEXT, paragraph2Vvid, 3, OFFSET_TYPE_TEXT);

        // Reverse selection.
        setAndAssertExtendedSelection(
                rootVvid,
                paragraph3Vvid,
                0,
                OFFSET_TYPE_TEXT,
                paragraph1Vvid,
                10,
                OFFSET_TYPE_TEXT);

        // Invalid id, root.
        Assert.assertEquals(
                false,
                selectTextOnUiThreadAndWaitForSelectionEvent(
                        -1,
                        paragraph1Vvid,
                        0,
                        OFFSET_TYPE_TEXT,
                        paragraph1Vvid,
                        1,
                        OFFSET_TYPE_TEXT));

        // Invalid id, selection start.
        Assert.assertEquals(
                false,
                selectTextOnUiThreadAndWaitForSelectionEvent(
                        rootVvid, -1, 0, OFFSET_TYPE_TEXT, paragraph1Vvid, 1, OFFSET_TYPE_TEXT));

        // Invalid id, selection end.
        Assert.assertEquals(
                false,
                selectTextOnUiThreadAndWaitForSelectionEvent(
                        rootVvid, paragraph1Vvid, 0, OFFSET_TYPE_TEXT, -1, 1, OFFSET_TYPE_TEXT));
    }

    private void runTestPerformAction_setExtendedSelection_emptyParagraph() throws Throwable {
        setupTestWithHTML(
                """
                <p id="empty_p" tabindex="0"></p>
                <p id="paragraph">Hello</p>
                """);

        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int emptyPVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "empty_p");
        int paragraphVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "paragraph");

        AccessibilityNodeInfoCompat emptyPNode = createAccessibilityNodeInfo(emptyPVvid);
        Assert.assertTrue(emptyPNode.isTextSelectable());

        setAndAssertExtendedSelection(
                rootVvid, emptyPVvid, 0, OFFSET_TYPE_TEXT, paragraphVvid, 2, OFFSET_TYPE_TEXT);
    }

    /** Test extended selection on empty text selectable node. */
    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_SELECTION_OFFSET_TYPES)
    public void testPerformAction_setExtendedSelection_emptyParagraph() throws Throwable {
        runTestPerformAction_setExtendedSelection_emptyParagraph();
    }

    /**
     * Legacy fallback counterpart to {@link #testPerformAction_setExtendedSelection_emptyParagraph}
     * when {@code kAccessibilitySelectionOffsetTypes} is disabled.
     */
    @Test
    @SmallTest
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_SELECTION_OFFSET_TYPES)
    public void testPerformAction_setExtendedSelection_emptyParagraph_flagDisabled()
            throws Throwable {
        runTestPerformAction_setExtendedSelection_emptyParagraph();
    }

    /** Test extended selection on non-text-selectable nodes. */
    @Test
    @SmallTest
    public void testPerformAction_setExtendedSelection_nonTextSelectableNodes() throws Throwable {
        setupTestWithHTML(
                """
                <p id="paragraph">Paragraph</p>
                <img id="image" src="pipe.jpg" alt="pipe" />
                <button id="button1">Button</button>
                <button id="button2" aria-label="Button">Button!</button>
                <input id="button3" type="button" value="Click">
                <input id="color" type="color" value="#00ff00">
                <select id="collapsed_select">
                  <option>Apple</option>
                </select>
                <select id="list_select" size="5">
                  <option id="option1">Apple</option>
                  <option>Orange</option>
                  <option>Banana</option>
                </select>
                <video id="video" aria-label="Video"></video>
                """);

        // Find nodes.
        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int paragraphVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "paragraph");
        int imageVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "image");
        int button1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "button1");
        int button2Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "button2");
        int button3Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "button3");
        int colorVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "color");
        int collapsedSelectVvid =
                waitForNodeMatching(sViewIdResourceNameMatcher, "collapsed_select");
        int listSelectVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "list_select");
        int option1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "option1");
        int videoVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "video");

        // A) Text selection inside non-text-selectable nodes with text offsets is not possible.
        // Image.
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        rootVvid, imageVvid, 0, OFFSET_TYPE_TEXT, imageVvid, 1, OFFSET_TYPE_TEXT));

        // Buttons.
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        rootVvid,
                        button1Vvid,
                        1,
                        OFFSET_TYPE_TEXT,
                        button1Vvid,
                        3,
                        OFFSET_TYPE_TEXT));
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        rootVvid,
                        button2Vvid,
                        1,
                        OFFSET_TYPE_TEXT,
                        button2Vvid,
                        3,
                        OFFSET_TYPE_TEXT));
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        rootVvid,
                        button3Vvid,
                        1,
                        OFFSET_TYPE_TEXT,
                        button3Vvid,
                        3,
                        OFFSET_TYPE_TEXT));

        // Color input.
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        rootVvid, colorVvid, 0, OFFSET_TYPE_TEXT, colorVvid, 3, OFFSET_TYPE_TEXT));

        // Collapsed select and list select.
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        rootVvid,
                        collapsedSelectVvid,
                        0,
                        OFFSET_TYPE_TEXT,
                        collapsedSelectVvid,
                        1,
                        OFFSET_TYPE_TEXT));
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        rootVvid,
                        listSelectVvid,
                        0,
                        OFFSET_TYPE_TEXT,
                        listSelectVvid,
                        1,
                        OFFSET_TYPE_TEXT));

        // Listbox options.
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        rootVvid,
                        option1Vvid,
                        0,
                        OFFSET_TYPE_TEXT,
                        option1Vvid,
                        3,
                        OFFSET_TYPE_TEXT));

        // Video.
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        rootVvid, videoVvid, 0, OFFSET_TYPE_TEXT, videoVvid, 3, OFFSET_TYPE_TEXT));

        // B) Selection from the beginning of paragraph1 to the middle of non-text-selectable nodes
        // with text offsets is not possible.
        // Image.
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        rootVvid,
                        paragraphVvid,
                        0,
                        OFFSET_TYPE_TEXT,
                        imageVvid,
                        1,
                        OFFSET_TYPE_TEXT));

        // Buttons.
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        rootVvid,
                        paragraphVvid,
                        0,
                        OFFSET_TYPE_TEXT,
                        button1Vvid,
                        2,
                        OFFSET_TYPE_TEXT));
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        rootVvid,
                        paragraphVvid,
                        0,
                        OFFSET_TYPE_TEXT,
                        button2Vvid,
                        2,
                        OFFSET_TYPE_TEXT));
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        rootVvid,
                        paragraphVvid,
                        0,
                        OFFSET_TYPE_TEXT,
                        button3Vvid,
                        2,
                        OFFSET_TYPE_TEXT));

        // Color input.
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        rootVvid,
                        paragraphVvid,
                        0,
                        OFFSET_TYPE_TEXT,
                        colorVvid,
                        3,
                        OFFSET_TYPE_TEXT));

        // Collapsed select and list select.
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        rootVvid,
                        paragraphVvid,
                        0,
                        OFFSET_TYPE_TEXT,
                        collapsedSelectVvid,
                        1,
                        OFFSET_TYPE_TEXT));
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        rootVvid,
                        paragraphVvid,
                        0,
                        OFFSET_TYPE_TEXT,
                        listSelectVvid,
                        1,
                        OFFSET_TYPE_TEXT));

        // Listbox options.
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        rootVvid,
                        paragraphVvid,
                        0,
                        OFFSET_TYPE_TEXT,
                        option1Vvid,
                        2,
                        OFFSET_TYPE_TEXT));

        // Video.
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        rootVvid,
                        paragraphVvid,
                        0,
                        OFFSET_TYPE_TEXT,
                        videoVvid,
                        3,
                        OFFSET_TYPE_TEXT));

        // C) Verify that all direct non-text-selectable child nodes can be selected individually
        // using child offsets.
        int totalRootChildren = 9;
        for (int i = 1; i < totalRootChildren; i++) {
            Assert.assertTrue(
                    mActivityTestRule.setSelectionOnUiThread(
                            rootVvid,
                            rootVvid,
                            i,
                            OFFSET_TYPE_CHILD,
                            rootVvid,
                            i + 1,
                            OFFSET_TYPE_CHILD));
        }
    }

    /**
     * Test that attempting to set extended selection on an ignored node does not crash and safely
     * returns false.
     */
    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/592684022")
    public void testPerformAction_setExtendedSelection_ignoredNodes() throws Throwable {
        setupTestWithHTML("<p id=\"target\">Selectable text</p>");

        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int targetVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "target");

        // Dynamically hide the element so it becomes ignored in the accessibility tree while
        // retaining its unique virtual view ID.
        mTestData.setTypeWindowContentChangedCount(0);
        executeJS("document.getElementById('target').setAttribute('aria-hidden', 'true');");

        // Wait for the window content changed event to ensure the browser has received
        // and processed the accessibility update marking the node as ignored.
        CriteriaHelper.pollUiThread(
                () -> mTestData.getTypeWindowContentChangedCount() > 0,
                "TYPE_WINDOW_CONTENT_CHANGED event not received before timeout.");

        // Verify that setting extended selection on an ignored node safely returns false.
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        rootVvid,
                        targetVvid,
                        0,
                        OFFSET_TYPE_TEXT,
                        targetVvid,
                        5,
                        OFFSET_TYPE_TEXT));
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        rootVvid, targetVvid, 0, OFFSET_TYPE_TEXT, rootVvid, 1, OFFSET_TYPE_CHILD));
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        rootVvid, rootVvid, 0, OFFSET_TYPE_CHILD, targetVvid, 0, OFFSET_TYPE_TEXT));
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        rootVvid, rootVvid, 0, OFFSET_TYPE_CHILD, rootVvid, 1, OFFSET_TYPE_CHILD));
    }

    /** Test extended selection on editable node. */
    @Test
    @SmallTest
    public void testPerformAction_setExtendedSelection_simpleEditable() throws Throwable {
        setupTestWithHTML(
                """
                <p id="paragraph1">Paragraph1</p>
                <input id='input1' type='text' value='EditableText'>
                <input id='input2' type='text' value='EditableText'>
                <p id="paragraph2">Paragraph2</p>
                """);

        // Find nodes.
        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int paragraph1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "paragraph1");
        int input1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "input1");
        int input2Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "input2");
        int paragraph2Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "paragraph2");

        int input1Index = 1;
        int input2Index = 2;

        // Selection inside one editable with text offset.
        setAndAssertExtendedSelection(
                rootVvid, input1Vvid, 1, OFFSET_TYPE_TEXT, input1Vvid, 5, OFFSET_TYPE_TEXT);

        // Selection including some editables.
        setAndAssertExtendedSelection(
                rootVvid, paragraph1Vvid, 1, OFFSET_TYPE_TEXT, paragraph2Vvid, 5, OFFSET_TYPE_TEXT);

        // Selection from the beginning of one editable to the end of another.
        // This is supported since the editables are fully selected, but because the node after the
        // second editable is text-selectable, selection is done using text offsets.
        setAndAssertExtendedSelection(
                rootVvid,
                rootVvid,
                input1Index,
                OFFSET_TYPE_CHILD,
                paragraph2Vvid,
                0,
                OFFSET_TYPE_TEXT);

        // Selection from non-editable to the beginning of the editable.
        setAndAssertExtendedSelection(
                rootVvid,
                paragraph1Vvid,
                1,
                OFFSET_TYPE_TEXT,
                rootVvid,
                input1Index,
                OFFSET_TYPE_CHILD);

        // Selection from non-editable to the end of the editable.
        setAndAssertExtendedSelection(
                rootVvid,
                paragraph1Vvid,
                1,
                OFFSET_TYPE_TEXT,
                rootVvid,
                input2Index + 1,
                OFFSET_TYPE_CHILD);

        // Selection from the beginning of the editable to to a non-editable.
        setAndAssertExtendedSelection(
                rootVvid,
                rootVvid,
                input1Index,
                OFFSET_TYPE_CHILD,
                paragraph2Vvid,
                10,
                OFFSET_TYPE_TEXT);

        // Selection from inside one editable to inside another.
        Assert.assertEquals(
                false,
                selectTextOnUiThreadAndWaitForSelectionEvent(
                        rootVvid,
                        input1Vvid,
                        1,
                        OFFSET_TYPE_TEXT,
                        input2Vvid,
                        1,
                        OFFSET_TYPE_TEXT));

        // Selection from inside one editable to a non-editable.
        Assert.assertEquals(
                false,
                selectTextOnUiThreadAndWaitForSelectionEvent(
                        rootVvid,
                        input1Vvid,
                        1,
                        OFFSET_TYPE_TEXT,
                        paragraph2Vvid,
                        1,
                        OFFSET_TYPE_TEXT));

        // Selection from a non-editable to inside one editable.
        Assert.assertEquals(
                false,
                selectTextOnUiThreadAndWaitForSelectionEvent(
                        rootVvid,
                        paragraph1Vvid,
                        1,
                        OFFSET_TYPE_TEXT,
                        input2Vvid,
                        1,
                        OFFSET_TYPE_TEXT));
    }

    /** Test that clearing extended selection clears the selection on the root node. */
    @Test
    @SmallTest
    public void testPerformAction_clearExtendedSelection() throws Throwable {
        setupTestWithHTML("<p id='p1'>Paragraph1</p>");

        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int paragraph1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p1");

        // Select.
        setAndAssertExtendedSelection(
                rootVvid, paragraph1Vvid, 1, OFFSET_TYPE_TEXT, paragraph1Vvid, 5, OFFSET_TYPE_TEXT);

        // Clear selection.
        clearSelectionOnUiThreadAndWaitForSelectionEvent(rootVvid);

        // Expected result: root#getSelection should be null
        Object[] selection = getExtendedSelectionOnUiThread(rootVvid);
        Assert.assertNull(selection);

        // The previous calls invoke native C++ JNI methods directly and work on all Android
        // versions. The following test cases exercise performAction(ACTION_SET_EXTENDED_SELECTION)
        // and the underlying AccessibilityNodeInfo.Selection parcelable, which are only supported
        // starting from Android 16.1 (BAKLAVA_1).
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.BAKLAVA
                || Build.VERSION.SDK_INT_FULL < Build.VERSION_CODES_FULL.BAKLAVA_1) {
            return;
        }

        // Select and clear with null arguments.
        setAndAssertExtendedSelection(
                rootVvid, paragraph1Vvid, 1, OFFSET_TYPE_TEXT, paragraph1Vvid, 5, OFFSET_TYPE_TEXT);
        Assert.assertTrue(selectTextOnUiThreadAndWaitForSelectionEvent(rootVvid, null));
        Assert.assertNull(getExtendedSelectionOnUiThread(rootVvid));

        // Select and clear with missing selection argument (empty bundle).
        setAndAssertExtendedSelection(
                rootVvid, paragraph1Vvid, 1, OFFSET_TYPE_TEXT, paragraph1Vvid, 5, OFFSET_TYPE_TEXT);
        Assert.assertTrue(selectTextOnUiThreadAndWaitForSelectionEvent(rootVvid, new Bundle()));
        Assert.assertNull(getExtendedSelectionOnUiThread(rootVvid));

        // Select without explicit offset types does not clear the selection and defaults to
        // OFFSET_TYPE_TEXT.
        Bundle defaultOffsetTypeArgs = new Bundle();
        SelectionCompat selectionCompat =
                new SelectionCompat(
                        new SelectionPositionCompat(
                                mActivityTestRule.getContainerView(), paragraph1Vvid, 1),
                        new SelectionPositionCompat(
                                mActivityTestRule.getContainerView(), paragraph1Vvid, 5));
        defaultOffsetTypeArgs.putParcelable(
                AccessibilityNodeInfoCompat.ACTION_ARGUMENT_SELECTION_PARCELABLE,
                selectionCompat.unwrap());
        Assert.assertTrue(
                selectTextOnUiThreadAndWaitForSelectionEvent(rootVvid, defaultOffsetTypeArgs));
        assertExtendedSelection(
                rootVvid, paragraph1Vvid, 1, OFFSET_TYPE_TEXT, paragraph1Vvid, 5, OFFSET_TYPE_TEXT);
    }

    /** Test extended selection cross frames. */
    @Test
    @SmallTest
    public void testPerformAction_setExtendedSelection_crossFrame() throws Throwable {
        setupTestWithHTML(
                """
                  <p id='p1'>Paragraph 1</p>
                  <iframe id='f1' srcdoc="<p id='p2'>Paragraph 2</p>"></iframe>
                """);

        // Find nodes.
        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int p1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p1");
        int p2Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p2");

        // Selection across frame boundaries.
        Assert.assertEquals(
                false,
                selectTextOnUiThreadAndWaitForSelectionEvent(
                        rootVvid, p1Vvid, 1, OFFSET_TYPE_TEXT, p2Vvid, 5, OFFSET_TYPE_TEXT));
    }

    /** Test extended selection on contenteditable. */
    @Test
    @SmallTest
    public void testPerformAction_setExtendedSelection_contentEditable() throws Throwable {
        setupTestWithHTML(
                """
                <p id='p1'>Paragraph 1</p>
                <div id="contenteditable1" contenteditable>
                  <p>Some Text</p>
                  <img src="pipe.jpg" alt="pipe" />
                </div>
                <p id='p2'>Paragraph 2</p>
                <div id="contenteditable2" contenteditable>
                  <p>Some Text</p>
                </div>
                """);

        // Find nodes.
        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int p1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p1");
        int contenteditable1Vvid =
                waitForNodeMatching(sViewIdResourceNameMatcher, "contenteditable1");
        int p2Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p2");
        int contenteditable2Vvid =
                waitForNodeMatching(sViewIdResourceNameMatcher, "contenteditable2");

        int contenteditable1Index = 1;

        // From the beginning of a contenteditable to somewhere inside it.
        setAndAssertExtendedSelection(
                rootVvid,
                contenteditable1Vvid,
                0,
                OFFSET_TYPE_TEXT,
                contenteditable1Vvid,
                5,
                OFFSET_TYPE_TEXT);

        // From outside a contenteditable to inside it.
        Assert.assertEquals(
                false,
                selectTextOnUiThreadAndWaitForSelectionEvent(
                        rootVvid,
                        p1Vvid,
                        1,
                        OFFSET_TYPE_TEXT,
                        contenteditable1Vvid,
                        5,
                        OFFSET_TYPE_TEXT));

        // From outside a contenteditable to the beginning of it.
        setAndAssertExtendedSelection(
                rootVvid,
                p1Vvid,
                1,
                OFFSET_TYPE_TEXT,
                rootVvid,
                contenteditable1Index,
                OFFSET_TYPE_CHILD);

        // From the end of a contenteditable to outside it.
        setAndAssertExtendedSelection(
                rootVvid,
                rootVvid,
                contenteditable1Index + 1,
                OFFSET_TYPE_CHILD,
                p2Vvid,
                5,
                OFFSET_TYPE_TEXT);

        // From inside one contenteditable to inside another.
        Assert.assertEquals(
                false,
                selectTextOnUiThreadAndWaitForSelectionEvent(
                        rootVvid,
                        contenteditable1Vvid,
                        5,
                        OFFSET_TYPE_TEXT,
                        contenteditable2Vvid,
                        5,
                        OFFSET_TYPE_TEXT));
    }

    /** Test extended selection on a multiline paragraph. */
    @Test
    @SmallTest
    public void testPerformAction_setExtendedSelection_multilineParagraph() throws Throwable {
        setupTestWithHTML(
                """
                <p id="paragraph">
                  Text1
                  <br>
                  Text2
                  <br>
                  Text3
                </p>
                """);

        // Find nodes.
        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int paragraphVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "paragraph");

        setAndAssertExtendedSelection(
                rootVvid, paragraphVvid, 0, OFFSET_TYPE_TEXT, paragraphVvid, 4, OFFSET_TYPE_TEXT);

        setAndAssertExtendedSelection(
                rootVvid, paragraphVvid, 4, OFFSET_TYPE_TEXT, paragraphVvid, 14, OFFSET_TYPE_TEXT);
    }

    /** Test selection on a multiline content editable imitating Ctrl+A. */
    @Test
    @SmallTest
    public void testPerformAction_selectAll_multilineContentEditable() throws Throwable {
        setupTestWithHTML(
                """
                <div id="contenteditable" contenteditable>
                  <div>test</div>
                  <div><br></div>
                  <div>tester</div>
                  <div>testing</div>
                </div>
                """);

        // Find nodes.
        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int contenteditableVvid =
                waitForNodeMatching(sViewIdResourceNameMatcher, "contenteditable");

        // Focus the content editable node.
        focusNodeAndWaitForSelection(contenteditableVvid);

        // Select all using WebContents.selectAll() to imitate Ctrl+A.
        mTestData.setReceivedSelectionEvent(false);
        ThreadUtils.runOnUiThreadBlocking(
                () -> ((WebContentsImpl) mActivityTestRule.getWebContents()).selectAll());
        CriteriaHelper.pollUiThread(
                () -> mTestData.hasReceivedSelectionEvent(), TEXT_SELECTION_ERROR);

        assertExtendedSelection(
                rootVvid,
                contenteditableVvid,
                0,
                OFFSET_TYPE_TEXT,
                contenteditableVvid,
                18,
                OFFSET_TYPE_TEXT);

        // Verify that the editable node itself reports the full selection.
        AccessibilityNodeInfoCompat contentEditableNode =
                createAccessibilityNodeInfo(contenteditableVvid);
        Assert.assertEquals(
                "The editable node must report the full text selection start.",
                0,
                contentEditableNode.getTextSelectionStart());
        Assert.assertEquals(
                "The editable node must report the full text selection end.",
                18,
                contentEditableNode.getTextSelectionEnd());
    }

    /** Test extended selection at the beginning and end of an anchor (e.g. image). */
    @Test
    @SmallTest
    public void testPerformAction_setExtendedSelection_atBeginningAndEndOfAnchor()
            throws Throwable {
        setupTestWithHTML(
                """
                <p id="paragraph1">Paragraph1</p>
                <img id="image" src="pipe.jpg" alt="" tabIndex="0" />
                """);

        // Find nodes.
        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int paragraph1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "paragraph1");
        int imageVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "image");

        int imageIndex = 1;

        // Select before and after the image using root child offsets.
        setAndAssertExtendedSelection(
                rootVvid,
                rootVvid,
                imageIndex,
                OFFSET_TYPE_CHILD,
                rootVvid,
                imageIndex + 1,
                OFFSET_TYPE_CHILD);
    }

    /** Test extended selection when inline text boxes. */
    @Test
    @LargeTest
    public void testPerformAction_setExtendedSelection_inlineTextBoxes() throws Throwable {
        setupTestWithHTML("<p>Line one<br /><br />Line two</p>");

        // Find HTML nodes.
        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int pVvid = waitForNodeMatching(sTextMatcher, "Line one\n\nLine two");

        // To optimize memory and performance, inline text boxes (Role::kInlineTextBox) are loaded
        // asynchronously only for the node that currently has accessibility focus.
        focusNode(pVvid);

        setAndAssertExtendedSelection(
                rootVvid, pVvid, 0, OFFSET_TYPE_TEXT, pVvid, 8, OFFSET_TYPE_TEXT);
    }

    /** Test extended selection with a leaf node at the end of root to trigger at_end_of_anchor. */
    @Test
    @SmallTest
    public void testPerformAction_setExtendedSelection_atEndOfEmptyTextAnchor() throws Throwable {
        setupTestWithHTML(
                """
                <p id="paragraph1">Paragraph1</p>
                <div id="empty" tabIndex="0"></div>
                """);

        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int emptyVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "empty");

        // Select after the empty div using root child offsets.
        // The empty div is text-selectable, but since it is empty, the selection is set using
        // child offsets.
        setAndAssertExtendedSelection(
                rootVvid, rootVvid, 2, OFFSET_TYPE_CHILD, rootVvid, 2, OFFSET_TYPE_CHILD);
    }

    /** Test extended selection with a contentEditable and a non-text-selectable image. */
    @Test
    @SmallTest
    public void testPerformAction_setExtendedSelection_editableWithImage() throws Throwable {
        setupTestWithHTML(
                """
                <div id="editable" contenteditable>
                  <img id="image" src="pipe.jpg" alt="" tabIndex="0" />
                </div>
                """);

        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int editableVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "editable");
        waitForNodeMatching(sViewIdResourceNameMatcher, "image");

        // Select the image within the contentEditable.
        setAndAssertExtendedSelection(
                rootVvid, editableVvid, 0, OFFSET_TYPE_CHILD, editableVvid, 1, OFFSET_TYPE_CHILD);
    }

    /**
     * Test setting extended selection using child offsets on an ancestor container when the
     * targeted child is a non-leaf node (e.g., a link containing text) wrapped inside an
     * intermediate ignored container (e.g., display: contents).
     *
     * <p>Structurally, when resolving unignored selection positions, Chrome descends into the child
     * subtree. This test verifies that Android conversion bubbles the start boundary position
     * upward through intermediate ignored containers back to the ancestor container, maintaining
     * the position as a child offset at the ancestor level without losing precision or dropping
     * into descendant text nodes.
     */
    @Test
    @SmallTest
    public void testPerformAction_setExtendedSelection_childOffsetAcrossIgnoredContainer()
            throws Throwable {
        setupTestWithHTML(
                """
                <div id="container">
                  <span style="display: contents">
                    <p id="paragraph1">Text before</p>
                    <a id="link" href="#">Link text</a>
                    <p id="paragraph2">Text after</p>
                  </span>
                </div>
                """);

        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int containerVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "container");
        waitForNodeMatching(sViewIdResourceNameMatcher, "link");

        int linkIndex = 1;

        // Select the link using child offsets on the container.
        setAndAssertExtendedSelection(
                rootVvid,
                containerVvid,
                linkIndex,
                OFFSET_TYPE_CHILD,
                containerVvid,
                linkIndex + 1,
                OFFSET_TYPE_CHILD);
    }

    /**
     * Test setting extended selection using child offsets on an ancestor container when the
     * targeted child is a non-text container (e.g., a div wrapping an image) inside an intermediate
     * ignored container.
     */
    @Test
    @SmallTest
    public void testPerformAction_setExtendedSelection_nonTextContainerInIgnoredContainer()
            throws Throwable {
        setupTestWithHTML(
                """
                <div id="container">
                  <span style="display: contents">
                    <p id="paragraph1">Paragraph1</p>
                    <div id="image_wrapper">
                      <img id="image" src="pipe.jpg" alt="pipe" tabIndex="0" />
                    </div>
                    <p id="paragraph2">Paragraph2</p>
                  </span>
                </div>
                """);

        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int containerVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "container");
        waitForNodeMatching(sViewIdResourceNameMatcher, "image");

        int wrapperIndex = 1;

        // Select the image wrapper using child offsets on the container.
        setAndAssertExtendedSelection(
                rootVvid,
                containerVvid,
                wrapperIndex,
                OFFSET_TYPE_CHILD,
                containerVvid,
                wrapperIndex + 1,
                OFFSET_TYPE_CHILD);
    }

    /**
     * Test setting extended selection on an ancestor container to select a non-text container
     * wrapping multiple non-text elements (e.g., images).
     */
    @Test
    @SmallTest
    public void testPerformAction_setExtendedSelection_nonTextContainerWrappingImages()
            throws Throwable {
        setupTestWithHTML(
                """
                <div id="container">
                  <img id="image1" src="pipe.jpg" alt="" tabIndex="0" />
                  <img id="image2" src="pipe.jpg" alt="" tabIndex="0" />
                </div>
                """);

        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        waitForNodeMatching(sViewIdResourceNameMatcher, "container");
        waitForNodeMatching(sViewIdResourceNameMatcher, "image1");
        waitForNodeMatching(sViewIdResourceNameMatcher, "image2");

        int containerIndex = 0;

        // Select the container using child offsets on the root (from 0 to 1, where 1 is after
        // container).
        setAndAssertExtendedSelection(
                rootVvid,
                rootVvid,
                containerIndex,
                OFFSET_TYPE_CHILD,
                rootVvid,
                containerIndex + 1,
                OFFSET_TYPE_CHILD);
    }

    /**
     * Test extended selection when an ignored tree position adjusts backward into a childless
     * iframe root whose unignored parent within its own AXTree is null.
     *
     * <p>The adjusted position is in the tree of the subframe, and is moved back to the frame that
     * owns the selection, where it is reported as a child offset after the subframe.
     */
    @Test
    @SmallTest
    public void testGetExtendedSelection_adjustedIntoChildlessSubframeRoot() throws Throwable {
        setupTestWithHTML(
                """
                <iframe id='f' srcdoc='<script>document.documentElement.remove()</script>'></iframe>
                <p id='p' aria-hidden='true'>Hello</p>
                """);

        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");

        executeJSAndWaitForSelectionEvent(
                "window.getSelection().collapse(document.getElementById('p'), 0);");

        // The collapsed selection is reported as a child offset after the subframe, on the
        // root of the frame that owns it.
        assertExtendedSelection(
                rootVvid, rootVvid, 1, OFFSET_TYPE_CHILD, rootVvid, 1, OFFSET_TYPE_CHILD);
    }

    /**
     * Test setting and clearing the extended selection when both endpoints are inside the same
     * subframe.
     *
     * <p>The actions are performed on the root of the main frame's tree, while the selection
     * belongs to the subframe. The selection must still be applied, reported back, and cleared.
     */
    @Test
    @SmallTest
    public void testPerformAction_setAndClearExtendedSelection_withinSubframe() throws Throwable {
        setupTestWithHTML(PARAGRAPH_AND_SUBFRAME_HTML);

        // Find nodes.
        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int p2Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p2");

        // Selection fully contained in the subframe.
        setAndAssertExtendedSelection(
                rootVvid, p2Vvid, 1, OFFSET_TYPE_TEXT, p2Vvid, 5, OFFSET_TYPE_TEXT);

        // Clear the selection from the root of the main frame's tree.
        clearAndAssertNoExtendedSelection(rootVvid);
    }

    /**
     * Test that a selection that moves from a subframe to the root frame is reported on the root
     * frame afterwards, and that the previous selection of the subframe is not reported once the
     * selection is cleared.
     */
    @Test
    @SmallTest
    public void testPerformAction_setExtendedSelection_movingAcrossFrames() throws Throwable {
        setupTestWithHTML(PARAGRAPH_AND_SUBFRAME_HTML);

        // Find nodes.
        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int p1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p1");
        int p2Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p2");

        // Selection in the subframe.
        setAndAssertExtendedSelection(
                rootVvid, p2Vvid, 1, OFFSET_TYPE_TEXT, p2Vvid, 5, OFFSET_TYPE_TEXT);

        // Selection moved to the root frame.
        setAndAssertExtendedSelection(
                rootVvid, p1Vvid, 1, OFFSET_TYPE_TEXT, p1Vvid, 5, OFFSET_TYPE_TEXT);

        // The subframe keeps its previous selection, which must not be reported once the
        // selection of the root frame is cleared.
        clearAndAssertNoExtendedSelection(rootVvid);
    }

    /**
     * Test clearing the extended selection when the first content of the focused frame is a
     * subframe.
     *
     * <p>The first leaf of the focused frame is in the tree of the subframe. The selection must
     * still be cleared from the focused frame, both when the root frame and when the subframe owns
     * the selection.
     */
    @Test
    @SmallTest
    public void testPerformAction_clearExtendedSelection_subframeFirst() throws Throwable {
        setupTestWithHTML(
                """
                  <iframe id='f1' srcdoc="<p id='p2'>Paragraph 2</p>"></iframe>
                  <p id='p1'>Paragraph 1</p>
                """);

        // Find nodes. The content of the subframe is awaited, since the first leaf of the root
        // frame is inside it.
        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int p1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p1");
        int p2Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p2");

        // Selection in the root frame, cleared from the root frame.
        setAndAssertExtendedSelection(
                rootVvid, p1Vvid, 1, OFFSET_TYPE_TEXT, p1Vvid, 5, OFFSET_TYPE_TEXT);
        clearAndAssertNoExtendedSelection(rootVvid);

        // Selection in the subframe, cleared from the subframe.
        setAndAssertExtendedSelection(
                rootVvid, p2Vvid, 1, OFFSET_TYPE_TEXT, p2Vvid, 5, OFFSET_TYPE_TEXT);
        clearAndAssertNoExtendedSelection(rootVvid);
    }

    /** Test clearing the extended selection when no selection exists on the page. */
    @Test
    @SmallTest
    public void testPerformAction_clearExtendedSelection_noSelection() throws Throwable {
        setupTestWithHTML(PARAGRAPH_AND_SUBFRAME_HTML);

        // Find nodes.
        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        Assert.assertNull(getExtendedSelectionOnUiThread(rootVvid));

        // Clearing an empty selection succeeds without error.
        Assert.assertTrue(mActivityTestRule.clearSelectionOnUiThread(rootVvid));
        Assert.assertNull(getExtendedSelectionOnUiThread(rootVvid));
    }

    /**
     * Test that the selection of a subframe is not exposed while another frame is focused, and that
     * it is exposed after the focus moves to the subframe, including in the node info of the root
     * of the main frame's tree that was cached before the focus moved.
     */
    @Test
    @SmallTest
    public void testExtendedSelection_focusMovingToSubframeExposesItsSelection() throws Throwable {
        setupTestWithHTML("<button id='b'>Button</button>" + PARAGRAPH_AND_SUBFRAME_HTML);

        // Find nodes.
        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int buttonVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "b");
        int p2Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p2");

        // Focus an element of the root frame other than its root. Otherwise the root would be the
        // previously focused node when the focus moves to the subframe, and its node info would
        // be invalidated as such, regardless of the frame change.
        Assert.assertTrue(
                performActionOnUiThread(
                        buttonVvid,
                        ACTION_FOCUS,
                        null,
                        () -> createAccessibilityNodeInfo(buttonVvid).isFocused()));

        // Select in the subframe while the root frame is focused, and don't wait for the
        // selection to be exposed.
        JavaScriptUtils.executeJavaScriptAndWaitForResult(
                mActivityTestRule.getWebContents(),
                """
                const p2 = document.getElementById('f1').contentDocument.getElementById('p2');
                p2.ownerDocument.getSelection().setBaseAndExtent(
                    p2.firstChild, 1, p2.firstChild, 5);
                """);
        Assert.assertNull(getExtendedSelectionOnUiThread(rootVvid));

        // Pre-cache the root node info while focus is on the button in the main frame.
        createAccessibilityNodeInfo(rootVvid);

        // Move the focus to the subframe, and wait until its selection is exposed.
        // TODO(crbug.com/481134054): Moving the focus to another frame should fire a selection
        // changed event, since it changes the exposed selection.
        JavaScriptUtils.executeJavaScriptAndWaitForResult(
                mActivityTestRule.getWebContents(),
                "document.getElementById('f1').contentWindow.focus();");
        assertExtendedSelection(rootVvid, p2Vvid, 1, OFFSET_TYPE_TEXT, p2Vvid, 5, OFFSET_TYPE_TEXT);
    }

    /**
     * Test that setting the extended selection is rejected when the action is performed on a node
     * other than the root of the main frame's tree.
     */
    @Test
    @SmallTest
    public void testPerformAction_setExtendedSelection_rejectedOnNonMainFrameRoot()
            throws Throwable {
        setupTestWithHTML(PARAGRAPH_AND_SUBFRAME_HTML);

        // Find nodes.
        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int p1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p1");
        int p2Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p2");
        int frameVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "f1");

        // The selection of the page is only exposed on the root of the main frame's tree, so the
        // action is only accepted on that node, whether the other node belongs to the root
        // frame or to a subframe.
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        p1Vvid, p1Vvid, 1, OFFSET_TYPE_TEXT, p1Vvid, 5, OFFSET_TYPE_TEXT));
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        p2Vvid, p2Vvid, 1, OFFSET_TYPE_TEXT, p2Vvid, 5, OFFSET_TYPE_TEXT));
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        frameVvid, p2Vvid, 1, OFFSET_TYPE_TEXT, p2Vvid, 5, OFFSET_TYPE_TEXT));

        // No selection was applied.
        Assert.assertNull(getExtendedSelectionOnUiThread(rootVvid));
    }

    /**
     * Test that setting the extended selection across frame boundaries from a subframe to the main
     * frame is rejected.
     */
    @Test
    @SmallTest
    public void testPerformAction_setExtendedSelection_crossFrame_subframeToMain()
            throws Throwable {
        setupTestWithHTML(PARAGRAPH_AND_SUBFRAME_HTML);

        // Find nodes.
        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int p1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p1");
        int p2Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p2");

        // Setting selection from subframe node p2 to main frame node p1 must be rejected.
        Assert.assertFalse(
                mActivityTestRule.setSelectionOnUiThread(
                        rootVvid, p2Vvid, 1, OFFSET_TYPE_TEXT, p1Vvid, 5, OFFSET_TYPE_TEXT));
        Assert.assertNull(getExtendedSelectionOnUiThread(rootVvid));
    }

    /**
     * Test that clearing the extended selection is rejected when the action is performed on a node
     * other than the root of the main frame's tree.
     */
    @Test
    @SmallTest
    public void testPerformAction_clearExtendedSelection_rejectedOnNonMainFrameRoot()
            throws Throwable {
        setupTestWithHTML(PARAGRAPH_AND_SUBFRAME_HTML);

        // Find nodes.
        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int p1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p1");
        int p2Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p2");
        int frameVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "f1");

        setAndAssertExtendedSelection(
                rootVvid, p1Vvid, 1, OFFSET_TYPE_TEXT, p1Vvid, 5, OFFSET_TYPE_TEXT);

        // The action is rejected and the selection is left untouched.
        Assert.assertFalse(mActivityTestRule.clearSelectionOnUiThread(p1Vvid));
        Assert.assertFalse(mActivityTestRule.clearSelectionOnUiThread(p2Vvid));
        Assert.assertFalse(mActivityTestRule.clearSelectionOnUiThread(frameVvid));
        assertExtendedSelection(rootVvid, p1Vvid, 1, OFFSET_TYPE_TEXT, p1Vvid, 5, OFFSET_TYPE_TEXT);
    }

    /**
     * Test that a selection endpoint that normalizes into a subframe is reported on the frame that
     * owns the selection.
     *
     * <p>A selection never spans frames, but normalizing an endpoint to a leaf position can move it
     * into a subframe. Such an endpoint has to be moved back to the frame that owns the selection,
     * otherwise the reported selection is rejected when it is set back, since the endpoints of a
     * selection cannot be in two frames.
     */
    @Test
    @SmallTest
    public void testExtendedSelection_endpointNormalizingIntoSubframe() throws Throwable {
        setupTestWithHTML(PARAGRAPH_AND_SUBFRAME_HTML);

        // Find nodes. The content of the subframe is awaited, since the anchor of the selection
        // normalizes into it.
        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int p1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p1");
        waitForNodeMatching(sViewIdResourceNameMatcher, "p2");

        // Select backwards, from just after the subframe to the start of the paragraph of the
        // root frame. The anchor can be normalized into the text of the subframe, but is reported
        // back unchanged on the root of the frame that owns the selection.
        setAndAssertExtendedSelection(
                rootVvid, rootVvid, 2, OFFSET_TYPE_CHILD, p1Vvid, 0, OFFSET_TYPE_TEXT);
    }

    /**
     * Test that the node info of the root of the main frame's tree exposes a selection that is
     * within a single text field of a subframe.
     *
     * <p>The selection changed event for such a selection is sent to the text field rather than to
     * the root, while the selection is exposed on the root of the main frame's tree, so the node
     * info of that root that was cached before must still be invalidated. The text field is in a
     * subframe, since the content changed event that comes with any selection change is sent on the
     * root of the frame that owns the selection, which would invalidate the node info of the root
     * on its own if that frame were the main frame.
     */
    @Test
    @SmallTest
    public void testExtendedSelection_withinTextFieldInSubframeRefreshesRootNodeInfo()
            throws Throwable {
        setupTestWithHTML(
                """
                <iframe id='f1' srcdoc="<button id='b'>Button</button>
                    <input id='input1' type='text' value='EditableText'>"></iframe>
                """);

        // Find nodes.
        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int buttonVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "b");
        int inputVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "input1");

        // Focus an element of the subframe other than its root. This focuses the subframe, so
        // that setting the selection does not move the focus to another frame, which would
        // invalidate the node info of the root on its own. Setting the selection may still move
        // the focus to the text field, which stays within the subframe and has no effect on the
        // node info of the root of the main frame's tree.
        Assert.assertTrue(
                performActionOnUiThread(
                        buttonVvid,
                        ACTION_FOCUS,
                        null,
                        () -> createAccessibilityNodeInfo(buttonVvid).isFocused()));

        // Pre-cache the root node info while focus is on the subframe button.
        createAccessibilityNodeInfo(rootVvid);

        // A selection within the text field, whose event is sent to the text field.
        setAndAssertExtendedSelection(
                rootVvid, inputVvid, 1, OFFSET_TYPE_TEXT, inputVvid, 5, OFFSET_TYPE_TEXT);
    }

    private void runTestGetExtendedSelection_containerWithAriaHiddenChild(
            boolean expectChildOffsetOnRoot) throws Throwable {
        setupTestWithHTML(
                """
                <div id="box"><span id="hidden" aria-hidden="true">Hidden</span></div>
                <p id="p" aria-describedby="hidden">Visible</p>
                """);

        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int boxVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "box");
        int pVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p");

        executeJSAndWaitForSelectionEvent(
                "const box = document.getElementById('box');"
                        + "const p = document.getElementById('p');"
                        + "window.getSelection().setBaseAndExtent(box, 1, p.firstChild, 3);");

        if (expectChildOffsetOnRoot) {
            assertExtendedSelection(
                    rootVvid, rootVvid, 1, OFFSET_TYPE_CHILD, pVvid, 3, OFFSET_TYPE_TEXT);
        } else {
            assertExtendedSelection(
                    rootVvid, boxVvid, 1, OFFSET_TYPE_TEXT, pVvid, 3, OFFSET_TYPE_TEXT);
        }
    }

    /**
     * Test reading an extended selection anchored at the end of a container whose children are all
     * ignored (`aria-hidden="true"` referenced by `aria-describedby`, which keeps the hidden child
     * included in Blink's AXTree as ignored).
     *
     * <p>Blink serializes `(box, 1)` as a child-index offset (`OffsetType::kChild`). Android must
     * report the anchor as a child offset after `box` on `root` (`(root, 1, OFFSET_TYPE_CHILD)`),
     * rather than misinterpreting child index 1 as an out-of-bounds character offset on `box`.
     */
    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_SELECTION_OFFSET_TYPES)
    public void testGetExtendedSelection_containerWithAriaHiddenChild() throws Throwable {
        runTestGetExtendedSelection_containerWithAriaHiddenChild(
                /* expectChildOffsetOnRoot= */ true);
    }

    /**
     * Legacy fallback counterpart to {@link #testGetExtendedSelection_containerWithAriaHiddenChild}
     * when {@code kAccessibilitySelectionOffsetTypes} is disabled.
     */
    @Test
    @SmallTest
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_SELECTION_OFFSET_TYPES)
    public void testGetExtendedSelection_containerWithAriaHiddenChild_flagDisabled()
            throws Throwable {
        runTestGetExtendedSelection_containerWithAriaHiddenChild(
                /* expectChildOffsetOnRoot= */ false);
    }

    /**
     * Test extending selection right past a trailing {@code <br>} line break ({@code (br, 1,
     * kText)}), both before and after inline text boxes are loaded. The trailing {@code
     * aria-hidden} span keeps a valid DOM position after {@code <br>} while making {@code <br>} the
     * last child of {@code p} in the accessibility tree so offset 7 resolves to {@code (br, 1)}.
     */
    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_SELECTION_OFFSET_TYPES)
    public void testPerformAction_setExtendedSelection_acrossLineBreak() throws Throwable {
        setupTestWithHTML("<p id='p'>Line 1<br><span aria-hidden='true'>Hidden</span></p>");

        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int pVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p");

        // Offset 6 is before `<br>`; offset 7 is immediately after `<br>`. Select up to 6 first so
        // advancing to 7 changes the selection and dispatches a selection event.
        setAndAssertExtendedSelection(
                rootVvid, pVvid, 0, OFFSET_TYPE_TEXT, pVvid, 6, OFFSET_TYPE_TEXT);
        setAndAssertExtendedSelection(
                rootVvid, pVvid, 0, OFFSET_TYPE_TEXT, pVvid, 7, OFFSET_TYPE_TEXT);

        // Repeat with inline text boxes loaded on `p`.
        focusNode(pVvid);
        setAndAssertExtendedSelection(
                rootVvid, pVvid, 0, OFFSET_TYPE_TEXT, pVvid, 6, OFFSET_TYPE_TEXT);
        setAndAssertExtendedSelection(
                rootVvid, pVvid, 0, OFFSET_TYPE_TEXT, pVvid, 7, OFFSET_TYPE_TEXT);
    }

    /**
     * End-to-end smoke test for legacy {@code ACTION_SET_SELECTION} on a {@code contenteditable}
     * starting with a void {@code <img>} element, where {@code CreatePositionForSelectionAt(0)}
     * sends {@code (img, 0, OffsetType::kText)}. Since {@code <img>} has text length 0 on Android,
     * this verifies the action succeeds without hitting the {@code DUMP_WILL_BE_CHECK} in {@code
     * WebAXObject::SetSelection()}, rather than distinguishing before vs. after {@code <img>}
     * (covered by {@code WebAXObjectSetSelectionOnVoidLeafAndEmptyContainer} in Blink).
     */
    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_SELECTION_OFFSET_TYPES)
    public void testPerformAction_setSelection_contentEditableStartingWithImage() throws Throwable {
        setupTestWithHTML("<div id='ce' contenteditable='true'><img alt='pic'>Hello</div>");

        int ceVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "ce");
        Assert.assertTrue(setSelection(ceVvid, /* start= */ 0, /* end= */ 3));

        mActivityTestRule.sendEndOfTestSignal();
        AccessibilityNodeInfoCompat ceNodeInfo = createAccessibilityNodeInfo(ceVvid);
        Assert.assertEquals(PERFORM_ACTION_ERROR, 0, ceNodeInfo.getTextSelectionStart());
        Assert.assertEquals(PERFORM_ACTION_ERROR, 3, ceNodeInfo.getTextSelectionEnd());
    }

    /** Test that the performAction for ACTION_CUT works properly with accessibility. */
    @Test
    @SmallTest
    @DisableIf.Build(sdk_equals = Build.VERSION_CODES.S, message = "crbug.com/40213937")
    @DisableIf.Build(sdk_equals = Build.VERSION_CODES.S_V2, message = "crbug.com/40213937")
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.TIRAMISU,
            message = "crbug.com/40213937")
    public void testPerformAction_cut() throws Throwable {
        // Build a simple web page with an input field.
        setupTestWithHTML("<input type='text' value='test text'>");

        // Find the relevant node.
        int vvid = waitForNodeMatching(sInputTypeMatcher, InputType.TYPE_CLASS_TEXT);
        mNodeInfo = createAccessibilityNodeInfo(vvid);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);

        // Select a given portion of the text.
        Assert.assertTrue(setSelection(vvid, /* start= */ 2, /* end= */ 7));

        // Perform the "cut" action, and poll for clipboard to be non-null.
        ClipboardManager clipboardManager = getClipboardManager();
        Assert.assertTrue(
                performActionOnUiThread(
                        vvid, ACTION_CUT, null, () -> clipboardManager.getPrimaryClip() != null));

        // Send end of test signal and refresh input node.
        mActivityTestRule.sendEndOfTestSignal();
        mNodeInfo = createAccessibilityNodeInfo(vvid);

        // Verify text has been properly added to the clipboard.
        Assert.assertNotNull(PERFORM_ACTION_ERROR, clipboardManager.getPrimaryClip());
        Assert.assertEquals(
                PERFORM_ACTION_ERROR, 1, clipboardManager.getPrimaryClip().getItemCount());
        Assert.assertEquals(
                PERFORM_ACTION_ERROR,
                "st te",
                clipboardManager.getPrimaryClip().getItemAt(0).getText().toString());

        // Verify input node was changed by the cut action.
        Assert.assertEquals(PERFORM_ACTION_ERROR, "text", mNodeInfo.getText().toString());
    }

    /** Test that the performAction for ACTION_COPY works properly with accessibility. */
    @Test
    @SmallTest
    @DisableIf.Build(sdk_equals = Build.VERSION_CODES.S, message = "crbug.com/40213937")
    @DisableIf.Build(sdk_equals = Build.VERSION_CODES.S_V2, message = "crbug.com/40213937")
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.TIRAMISU,
            message = "crbug.com/40213937")
    public void testPerformAction_copy() throws Throwable {
        // Build a simple web page with an input field.
        setupTestWithHTML("<input type='text' value='test text'>");

        // Find the relevant node.
        int vvid = waitForNodeMatching(sInputTypeMatcher, InputType.TYPE_CLASS_TEXT);
        mNodeInfo = createAccessibilityNodeInfo(vvid);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);

        // Select a given portion of the text.
        Assert.assertTrue(setSelection(vvid, /* start= */ 2, /* end= */ 7));

        // Perform the "copy" action, and poll for clipboard to be non-null.
        ClipboardManager clipboardManager = getClipboardManager();
        Assert.assertTrue(
                performActionOnUiThread(
                        vvid, ACTION_COPY, null, () -> clipboardManager.getPrimaryClip() != null));

        // Send end of test signal and refresh input node.
        mActivityTestRule.sendEndOfTestSignal();
        mNodeInfo = createAccessibilityNodeInfo(vvid);

        // Verify text has been properly added to the clipboard.
        Assert.assertNotNull(PERFORM_ACTION_ERROR, clipboardManager.getPrimaryClip());
        Assert.assertEquals(
                PERFORM_ACTION_ERROR, 1, clipboardManager.getPrimaryClip().getItemCount());
        Assert.assertEquals(
                PERFORM_ACTION_ERROR,
                "st te",
                clipboardManager.getPrimaryClip().getItemAt(0).getText().toString());

        // Verify input node was not changed by the copy action.
        Assert.assertEquals(PERFORM_ACTION_ERROR, "test text", mNodeInfo.getText().toString());
    }

    /** Test that the performAction for ACTION_PASTE works properly with accessibility. */
    @Test
    @SmallTest
    @DisabledTest(message = "crbug.com/40213937")
    public void testPerformAction_paste() throws Throwable {
        // Build a simple web page with an input field.
        setupTestWithHTML("<input type='text'>");

        // Find the relevant node.
        int vvid = waitForNodeMatching(sInputTypeMatcher, InputType.TYPE_CLASS_TEXT);
        mNodeInfo = createAccessibilityNodeInfo(vvid);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);

        // Add some ClipData to the ClipboardManager to paste.
        ClipboardManager clipboardManager = getClipboardManager();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    clipboardManager.setPrimaryClip(
                            ClipData.newPlainText("test text", "test text"));
                });

        // Focus the input field node.
        focusNode(vvid);

        // Perform a paste action and poll for the text to change.
        Assert.assertTrue(
                performActionOnUiThread(
                        vvid,
                        ACTION_PASTE,
                        null,
                        () -> !createAccessibilityNodeInfo(vvid).getText().toString().isEmpty()));

        // Send end of test signal and update node info.
        mActivityTestRule.sendEndOfTestSignal();
        mNodeInfo = createAccessibilityNodeInfo(vvid);

        // Verify text has not been removed from the clipboard.
        Assert.assertNotNull(PERFORM_ACTION_ERROR, clipboardManager.getPrimaryClip());
        Assert.assertEquals(
                PERFORM_ACTION_ERROR, 1, clipboardManager.getPrimaryClip().getItemCount());
        Assert.assertEquals(
                PERFORM_ACTION_ERROR,
                "test text",
                clipboardManager.getPrimaryClip().getItemAt(0).getText().toString());

        // Verify text has been properly pasted into the input field.
        Assert.assertEquals(PERFORM_ACTION_ERROR, "test text", mNodeInfo.getText().toString());
    }

    private void setupLayoutChurnTestHtml(String bodyHtml) {
        setupTestWithHTML(
                "<div id='churn'>0</div>"
                        + bodyHtml
                        + """
                        <script>
                          let __n = 0;
                          function __tick() {
                            const c = document.getElementById('churn');
                            c.style.paddingLeft = (++__n % 20) + 'px';
                            c.textContent = String(__n);
                            requestAnimationFrame(__tick);
                          }
                          requestAnimationFrame(__tick);
                        </script>
                        """);
    }

    private void pollJsEquals(String expression, String expectedJson) {
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    try {
                        String actual =
                                JavaScriptUtils.executeJavaScriptAndWaitForResult(
                                        mActivityTestRule.getWebContents(), expression);
                        Criteria.checkThat(actual, Matchers.is(expectedJson));
                    } catch (Exception e) {
                        throw new AssertionError(e);
                    }
                });
    }

    private static Bundle selectionBundle(int start, int end) {
        Bundle args = new Bundle();
        args.putInt(ACTION_ARGUMENT_SELECTION_START_INT, start);
        args.putInt(ACTION_ARGUMENT_SELECTION_END_INT, end);
        return args;
    }

    /**
     * Regression test verifying that back-to-back edit actions (ACTION_SET_SELECTION followed
     * immediately by ACTION_COPY + ACTION_SET_SELECTION or ACTION_CUT) preserve FIFO order under
     * continuous rAF layout churn when AccessibilityAsyncActions is enabled.
     */
    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_ASYNC_ACTIONS)
    public void testPerformAction_asyncActions_selectionCopyRestoreAndCutOrdering()
            throws Throwable {
        setupLayoutChurnTestHtml(
                """
                <input id='edit' type='text' value='alpha bravo charlie'>
                <script>
                  window.__copied = '';
                  const edit = document.getElementById('edit');
                  edit.addEventListener('copy', () => {
                    window.__copied = edit.value.slice(edit.selectionStart, edit.selectionEnd);
                  });
                </script>
                """);

        int vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "edit");
        focusNode(vvid);

        // 3-step sequence mirroring Voice Access CopySelectedTextAction:
        // SET_SELECTION(6, 11) -> COPY -> SET_SELECTION(0, 0) in one UI-thread turn (0ms gap).
        Bundle selectBravo = selectionBundle(6, 11);
        Bundle restoreSelection = selectionBundle(0, 0);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertTrue(
                            mActivityTestRule.mWcax.performAction(
                                    vvid, ACTION_SET_SELECTION.getId(), selectBravo));
                    Assert.assertTrue(
                            mActivityTestRule.mWcax.performAction(vvid, ACTION_COPY.getId(), null));
                    Assert.assertTrue(
                            mActivityTestRule.mWcax.performAction(
                                    vvid, ACTION_SET_SELECTION.getId(), restoreSelection));
                });

        pollJsEquals(
                "window.__copied + '|' + edit.selectionStart + ':' + edit.selectionEnd",
                "\"bravo|0:0\"");

        // 2-step sequence: SET_SELECTION(6, 11) -> CUT in one UI-thread turn (0ms gap).
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertTrue(
                            mActivityTestRule.mWcax.performAction(
                                    vvid, ACTION_SET_SELECTION.getId(), selectBravo));
                    Assert.assertTrue(
                            mActivityTestRule.mWcax.performAction(vvid, ACTION_CUT.getId(), null));
                });

        pollJsEquals("edit.value", "\"alpha  charlie\"");
    }

    /**
     * Regression test verifying ACTION_SET_SELECTION -> ACTION_PASTE -> ACTION_CLICK preserves FIFO
     * order under continuous rAF layout churn when AccessibilityAsyncActions is enabled.
     */
    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_ASYNC_ACTIONS)
    public void testPerformAction_asyncActions_pasteAndClickOrdering() throws Throwable {
        setupLayoutChurnTestHtml(
                """
                <input id='edit' type='text' value='alpha bravo charlie'>
                <button id='submit' onclick='window.__clickedVal = edit.value;'>Submit</button>
                <script>
                  window.__clickedVal = '';
                  const edit = document.getElementById('edit');
                </script>
                """);

        int editVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "edit");
        int submitVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "submit");

        // Wait for the activity to hold window focus so Android allows the browser to read the
        // system clipboard during ACTION_PASTE (crbug.com/40213937).
        CriteriaHelper.pollUiThread(
                () -> mActivityTestRule.getActivity().hasWindowFocus(),
                "Activity must have window focus for clipboard access.");

        ClipboardManager clipboardManager = getClipboardManager();
        ThreadUtils.runOnUiThreadBlocking(
                () -> clipboardManager.setPrimaryClip(ClipData.newPlainText("paste", "OMEGA")));
        focusNode(editVvid);

        Bundle selectBravo = selectionBundle(6, 11);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertTrue(
                            mActivityTestRule.mWcax.performAction(
                                    editVvid, ACTION_SET_SELECTION.getId(), selectBravo));
                    Assert.assertTrue(
                            mActivityTestRule.mWcax.performAction(
                                    editVvid, ACTION_PASTE.getId(), null));
                    Assert.assertTrue(
                            mActivityTestRule.mWcax.performAction(
                                    submitVvid, ACTION_CLICK.getId(), null));
                });

        pollJsEquals("window.__clickedVal", "\"alpha OMEGA charlie\"");
    }

    /**
     * Verifies that root-targeted ACTION_COPY and ACTION_CUT redirect to the focused same-process
     * iframe, ACTION_IME_ENTER works on the iframe input directly, and invalid virtualViewIds are
     * rejected before dispatch.
     */
    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_ASYNC_ACTIONS)
    public void testPerformAction_asyncActions_rootEditActionTargetsFocusedIframe()
            throws Throwable {
        setupLayoutChurnTestHtml(
                """
                <p id='p1'>Main paragraph</p>
                <iframe id='f1' srcdoc="
                  <form onsubmit='parent.__iframeSubmitted = iframeEdit.value; return false;'>
                    <input id='iframeEdit' type='text' value='alpha bravo charlie'>
                  </form>
                  <script>
                    const iframeEdit = document.getElementById('iframeEdit');
                    document.addEventListener('copy', () => {
                      parent.__iframeCopied =
                          iframeEdit.value.slice(iframeEdit.selectionStart, iframeEdit.selectionEnd);
                    });
                  </script>
                "></iframe>
                <script>
                  window.__iframeCopied = '';
                  window.__iframeSubmitted = '';
                </script>
                """);

        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int iframeEditVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "iframeEdit");

        // Focus an input inside the iframe, select text, and invoke ACTION_COPY, ACTION_CUT, and
        // ACTION_IME_ENTER on the main frame root / iframe input.
        focusNode(iframeEditVvid);
        Bundle selectBravo = selectionBundle(6, 11);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertTrue(
                            mActivityTestRule.mWcax.performAction(
                                    iframeEditVvid, ACTION_SET_SELECTION.getId(), selectBravo));
                    Assert.assertTrue(
                            mActivityTestRule.mWcax.performAction(
                                    rootVvid, ACTION_COPY.getId(), null));
                    Assert.assertTrue(
                            mActivityTestRule.mWcax.performAction(
                                    rootVvid, ACTION_CUT.getId(), null));
                    Assert.assertTrue(
                            mActivityTestRule.mWcax.performAction(
                                    iframeEditVvid, ACTION_IME_ENTER.getId(), null));
                });

        pollJsEquals("window.__iframeCopied", "\"bravo\"");
        pollJsEquals("window.__iframeSubmitted", "\"alpha  charlie\"");

        // An invalid virtualViewId is rejected before dispatching to WebContentsImpl.
        Assert.assertFalse(performActionOnUiThread(Integer.MAX_VALUE, ACTION_CUT, null));
    }

    /**
     * Regression test verifying that back-to-back ACTION_SET_TEXT -> ACTION_IME_ENTER preserves
     * FIFO order under continuous rAF layout churn when AccessibilityAsyncActions is enabled.
     */
    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_ASYNC_ACTIONS)
    public void testPerformAction_asyncActions_setTextAndImeEnterOrdering() throws Throwable {
        setupLayoutChurnTestHtml(
                """
                <form id='searchForm' onsubmit='window.__submitted = search.value; return false;'>
                  <input id='search' type='search' value=''>
                </form>
                <script>
                  window.__submitted = '';
                  const search = document.getElementById('search');
                </script>
                """);

        int vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "search");
        focusNode(vvid);

        Bundle textArgs = new Bundle();
        textArgs.putCharSequence(ACTION_ARGUMENT_SET_TEXT_CHARSEQUENCE, "hello async");
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertTrue(
                            mActivityTestRule.mWcax.performAction(
                                    vvid, ACTION_SET_TEXT.getId(), textArgs));
                    Assert.assertTrue(
                            mActivityTestRule.mWcax.performAction(
                                    vvid, ACTION_IME_ENTER.getId(), null));
                });

        pollJsEquals("window.__submitted", "\"hello async\"");
    }

    /**
     * Verifies cut, copy, paste, and IME enter continue to work synchronously when the
     * AccessibilityAsyncActions kill switch is disabled.
     */
    @Test
    @SmallTest
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_ASYNC_ACTIONS)
    public void testPerformAction_asyncActionsDisabled_cutAndImeEnterWork() throws Throwable {
        setupTestWithHTML(
                """
                <input id='edit' type='text' value='alpha bravo charlie'>
                <form id='searchForm' onsubmit='window.__submitted = search.value; return false;'>
                  <input id='search' type='search' value=''>
                </form>
                <script>
                  window.__submitted = '';
                  window.__copied = '';
                  window.__pasted = false;
                  const edit = document.getElementById('edit');
                  const search = document.getElementById('search');
                  edit.addEventListener('copy', () => {
                    window.__copied = edit.value.slice(edit.selectionStart, edit.selectionEnd);
                  });
                  edit.addEventListener('paste', () => {
                    window.__pasted = true;
                  });
                </script>
                """);

        int editVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "edit");
        focusNode(editVvid);
        Assert.assertTrue(setSelection(editVvid, /* start= */ 6, /* end= */ 11));
        Assert.assertTrue(performActionOnUiThread(editVvid, ACTION_COPY, null));
        pollJsEquals("window.__copied", "\"bravo\"");
        Assert.assertTrue(performActionOnUiThread(editVvid, ACTION_CUT, null));
        pollJsEquals("edit.value", "\"alpha  charlie\"");
        Assert.assertTrue(performActionOnUiThread(editVvid, ACTION_PASTE, null));
        pollJsEquals("window.__pasted", "true");

        int searchVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "search");
        focusNode(searchVvid);
        Assert.assertTrue(setText(searchVvid, "sync query"));
        Assert.assertTrue(performActionOnUiThread(searchVvid, ACTION_IME_ENTER, null));
        pollJsEquals("window.__submitted", "\"sync query\"");
    }

    /** Test that the performAction for ACTION_SET_PROGRESS works properly with accessibility. */
    @Test
    @SmallTest
    public void testPerformAction_setProgress() throws Throwable {
        // Build a simple web page with an element that supports range values.
        setupTestWithHTML("<input id='id1' type='range' min='0' max='50' value='10'>");

        // Find the relevant node.
        int vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "id1");
        mNodeInfo = createAccessibilityNodeInfo(vvid);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);

        // Verify that bad requests have no effect.
        Assert.assertFalse(performActionOnUiThread(vvid, ACTION_SET_PROGRESS, null));
        Bundle bundle = new Bundle();
        Assert.assertFalse(performActionOnUiThread(vvid, ACTION_SET_PROGRESS, bundle));

        // Send a proper action and poll for update.
        setProgress(vvid, /* value= */ 20);

        // Update node.
        mNodeInfo = createAccessibilityNodeInfo(vvid);

        // Verify results.
        Assert.assertEquals(PERFORM_ACTION_ERROR, 20, mNodeInfo.getRangeInfo().getCurrent(), 0.01);
        Assert.assertEquals(PERFORM_ACTION_ERROR, 0, mNodeInfo.getRangeInfo().getMin(), 0.01);
        Assert.assertEquals(PERFORM_ACTION_ERROR, 50, mNodeInfo.getRangeInfo().getMax(), 0.01);

        // Send action that exceeds max value to test clamping.
        setProgress(vvid, /* value= */ 55, /* expectedValue= */ 50);

        // Update node.
        mNodeInfo = createAccessibilityNodeInfo(vvid);

        // Verify results.
        Assert.assertEquals(PERFORM_ACTION_ERROR, 50, mNodeInfo.getRangeInfo().getCurrent(), 0.01);
        Assert.assertEquals(PERFORM_ACTION_ERROR, 0, mNodeInfo.getRangeInfo().getMin(), 0.01);
        Assert.assertEquals(PERFORM_ACTION_ERROR, 50, mNodeInfo.getRangeInfo().getMax(), 0.01);

        // Send action that is less than minimum value to test clamping.
        setProgress(vvid, /* value= */ -5, /* expectedValue= */ 0);

        // Update node.
        mNodeInfo = createAccessibilityNodeInfo(vvid);

        // Verify results.
        Assert.assertEquals(PERFORM_ACTION_ERROR, 0, mNodeInfo.getRangeInfo().getCurrent(), 0.01);
        Assert.assertEquals(PERFORM_ACTION_ERROR, 0, mNodeInfo.getRangeInfo().getMin(), 0.01);
        Assert.assertEquals(PERFORM_ACTION_ERROR, 50, mNodeInfo.getRangeInfo().getMax(), 0.01);
    }

    /**
     * Test that performAction for ACTION_EXPAND and ACTION_COLLAPSE on ARIA treeitems, especially
     * when the item is also an anchor link.
     */
    @Test
    @SmallTest
    public void testPerformAction_ariaExpandCollapseTreeItem() throws Throwable {
        // Because AXObject::RequestExpandAction (in Blink) maps kExpand to ArrowRight and
        // kCollapse to ArrowLeft for ARIA treeitems, we use an onkeydown listener to
        // mock the response.
        setupTestWithHTML(
                """
                <ul role='tree'>
                  <li role='none'>
                    <a id='node' role='treeitem' aria-expanded='false'
                       href='#placeholder' onkeydown='expandLogic(event)'>
                      Expandable Link
                    </a>
                  </li>
                </ul>
                <script>
                  function expandLogic(e) {
                    if (e.key === 'ArrowRight') {
                      e.preventDefault();
                      e.target.setAttribute('aria-expanded', 'true');
                    } else if (e.key === 'ArrowLeft') {
                      e.preventDefault();
                      e.target.setAttribute('aria-expanded', 'false');
                    }
                  }
                </script>
                """);

        // Find the treeitem node.
        int vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "node");
        mNodeInfo = createAccessibilityNodeInfo(vvid);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);

        // Verify initial state is collapsed.
        Assert.assertTrue(
                "Node should initially have ACTION_EXPAND",
                mNodeInfo.getActionList().contains(ACTION_EXPAND));
        Assert.assertFalse(
                "Node should NOT have ACTION_COLLAPSE",
                mNodeInfo.getActionList().contains(ACTION_COLLAPSE));

        // 1. Send ACTION_EXPAND and poll for the state to update.
        Assert.assertTrue(
                performActionOnUiThread(
                        vvid,
                        ACTION_EXPAND,
                        null,
                        () ->
                                createAccessibilityNodeInfo(vvid)
                                        .getActionList()
                                        .contains(ACTION_COLLAPSE)));
        mNodeInfo = createAccessibilityNodeInfo(vvid);
        Assert.assertFalse(PERFORM_ACTION_ERROR, mNodeInfo.getActionList().contains(ACTION_EXPAND));

        // 2. Send ACTION_COLLAPSE and poll for the state to update.
        Assert.assertTrue(
                performActionOnUiThread(
                        vvid,
                        ACTION_COLLAPSE,
                        null,
                        () ->
                                createAccessibilityNodeInfo(vvid)
                                        .getActionList()
                                        .contains(ACTION_EXPAND)));
        mNodeInfo = createAccessibilityNodeInfo(vvid);
        Assert.assertFalse(
                PERFORM_ACTION_ERROR, mNodeInfo.getActionList().contains(ACTION_COLLAPSE));
    }

    /**
     * Test that the performAction for ACTION_NEXT_HTML_ELEMENT works properly with accessibility.
     */
    @Test
    @SmallTest
    public void testPerformAction_nextHtmlElement() throws Throwable {
        // Build a simple web page with elements that can be traversed.
        setupTestWithHTML("<p id='id1'>Example1</p><p id='id2'>Example2</p>");

        // Find the relevant nodes.
        int vvid1 = waitForNodeMatching(sViewIdResourceNameMatcher, "id1");
        int vvid2 = waitForNodeMatching(sViewIdResourceNameMatcher, "id2");
        AccessibilityNodeInfoCompat nodeInfo1 = createAccessibilityNodeInfo(vvid1);
        AccessibilityNodeInfoCompat nodeInfo2 = createAccessibilityNodeInfo(vvid2);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo1);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo2);

        // Focus our first node.
        focusNode(vvid1);

        // Verify that bad requests have no effect.
        Assert.assertFalse(performActionOnUiThread(vvid1, ACTION_NEXT_HTML_ELEMENT, null));
        Bundle bundle = new Bundle();
        bundle.putString(ACTION_ARGUMENT_HTML_ELEMENT_STRING, null);
        Assert.assertFalse(performActionOnUiThread(vvid1, ACTION_NEXT_HTML_ELEMENT, bundle));
        bundle.putString(ACTION_ARGUMENT_HTML_ELEMENT_STRING, "landmark");
        Assert.assertFalse(performActionOnUiThread(vvid1, ACTION_NEXT_HTML_ELEMENT, bundle));

        // Send a proper action and poll for update.
        bundle.putString(ACTION_ARGUMENT_HTML_ELEMENT_STRING, "p");
        Assert.assertTrue(
                performActionOnUiThread(
                        vvid1,
                        ACTION_NEXT_HTML_ELEMENT,
                        bundle,
                        () -> isNodeAccessibilityFocused(vvid2)));

        // Send end of test signal and update node.
        mActivityTestRule.sendEndOfTestSignal();
        nodeInfo1 = createAccessibilityNodeInfo(vvid1);
        nodeInfo2 = createAccessibilityNodeInfo(vvid2);

        // Verify results.
        Assert.assertFalse(PERFORM_ACTION_ERROR, nodeInfo1.isAccessibilityFocused());
        Assert.assertTrue(PERFORM_ACTION_ERROR, nodeInfo2.isAccessibilityFocused());
    }

    /**
     * Test that the performAction for ACTION_PREVIOUS_HTML_ELEMENT works properly with
     * accessibility.
     */
    @Test
    @SmallTest
    public void testPerformAction_previousHtmlElement() throws Throwable {
        // Build a simple web page with elements that can be traversed.
        setupTestWithHTML("<p id='id1'>Example1</p><p id='id2'>Example2</p>");

        // Find the relevant nodes.
        int vvid1 = waitForNodeMatching(sViewIdResourceNameMatcher, "id1");
        int vvid2 = waitForNodeMatching(sViewIdResourceNameMatcher, "id2");
        AccessibilityNodeInfoCompat nodeInfo1 = createAccessibilityNodeInfo(vvid1);
        AccessibilityNodeInfoCompat nodeInfo2 = createAccessibilityNodeInfo(vvid2);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo1);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo2);

        // Focus our second node.
        focusNode(vvid2);

        // Verify that bad requests have no effect.
        Assert.assertFalse(performActionOnUiThread(vvid2, ACTION_PREVIOUS_HTML_ELEMENT, null));
        Bundle bundle = new Bundle();
        bundle.putString(ACTION_ARGUMENT_HTML_ELEMENT_STRING, null);
        Assert.assertFalse(performActionOnUiThread(vvid2, ACTION_PREVIOUS_HTML_ELEMENT, bundle));
        bundle.putString(ACTION_ARGUMENT_HTML_ELEMENT_STRING, "landmark");
        Assert.assertFalse(performActionOnUiThread(vvid2, ACTION_PREVIOUS_HTML_ELEMENT, bundle));

        // Send a proper action and poll for update.
        bundle.putString(ACTION_ARGUMENT_HTML_ELEMENT_STRING, "p");
        Assert.assertTrue(
                performActionOnUiThread(
                        vvid2,
                        ACTION_PREVIOUS_HTML_ELEMENT,
                        bundle,
                        () -> isNodeAccessibilityFocused(vvid1)));

        // Send end of test signal and update node.
        mActivityTestRule.sendEndOfTestSignal();
        nodeInfo1 = createAccessibilityNodeInfo(vvid1);
        nodeInfo2 = createAccessibilityNodeInfo(vvid2);

        // Verify results.
        Assert.assertTrue(PERFORM_ACTION_ERROR, nodeInfo1.isAccessibilityFocused());
        Assert.assertFalse(PERFORM_ACTION_ERROR, nodeInfo2.isAccessibilityFocused());
    }

    /**
     * Test that the performAction for ACTION_ACCESSIBILITY_FOCUS works properly with accessibility.
     */
    @Test
    @SmallTest
    public void testPerformAction_accessibilityFocus() throws Throwable {
        // Build a simple web page with elements that can be traversed.
        setupTestWithHTML("<p id='id1'>Example1</p><p id='id2'>Example2</p>");

        // Find the relevant nodes.
        int vvid1 = waitForNodeMatching(sViewIdResourceNameMatcher, "id1");
        int vvid2 = waitForNodeMatching(sViewIdResourceNameMatcher, "id2");
        AccessibilityNodeInfoCompat nodeInfo1 = createAccessibilityNodeInfo(vvid1);
        AccessibilityNodeInfoCompat nodeInfo2 = createAccessibilityNodeInfo(vvid2);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo1);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo2);

        // Send an action and poll for update.
        Assert.assertTrue(
                performActionOnUiThread(
                        vvid1,
                        ACTION_ACCESSIBILITY_FOCUS,
                        null,
                        () -> isNodeAccessibilityFocused(vvid1)));

        // Update nodes and verify results.
        nodeInfo1 = createAccessibilityNodeInfo(vvid1);
        nodeInfo2 = createAccessibilityNodeInfo(vvid2);
        Assert.assertTrue(PERFORM_ACTION_ERROR, nodeInfo1.isAccessibilityFocused());
        Assert.assertFalse(PERFORM_ACTION_ERROR, nodeInfo2.isAccessibilityFocused());
    }

    /**
     * Test that the performAction for ACTION_CLEAR_ACCESSIBILITY_FOCUS works properly with
     * accessibility.
     */
    @Test
    @SmallTest
    public void testPerformAction_accessibilityClearFocus() throws Throwable {
        // Build a simple web page with elements that can be traversed.
        setupTestWithHTML("<p id='id1'>Example1</p><p id='id2'>Example2</p>");

        // Find the relevant nodes.
        int vvid1 = waitForNodeMatching(sViewIdResourceNameMatcher, "id1");
        int vvid2 = waitForNodeMatching(sViewIdResourceNameMatcher, "id2");
        AccessibilityNodeInfoCompat nodeInfo1 = createAccessibilityNodeInfo(vvid1);
        AccessibilityNodeInfoCompat nodeInfo2 = createAccessibilityNodeInfo(vvid2);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo1);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo2);

        // Send an action and poll for update.
        Assert.assertTrue(
                performActionOnUiThread(
                        vvid1,
                        ACTION_ACCESSIBILITY_FOCUS,
                        null,
                        () -> isNodeAccessibilityFocused(vvid1)));

        // Update nodes and verify results.
        nodeInfo1 = createAccessibilityNodeInfo(vvid1);
        nodeInfo2 = createAccessibilityNodeInfo(vvid2);
        Assert.assertTrue(PERFORM_ACTION_ERROR, nodeInfo1.isAccessibilityFocused());
        Assert.assertFalse(PERFORM_ACTION_ERROR, nodeInfo2.isAccessibilityFocused());

        // Clear accessibility focus from the node and verify.
        Assert.assertTrue(
                performActionOnUiThread(
                        vvid1,
                        ACTION_CLEAR_ACCESSIBILITY_FOCUS,
                        null,
                        () -> !isNodeAccessibilityFocused(vvid1)));

        nodeInfo1 = createAccessibilityNodeInfo(vvid1);
        nodeInfo2 = createAccessibilityNodeInfo(vvid2);
        Assert.assertFalse(PERFORM_ACTION_ERROR, nodeInfo1.isAccessibilityFocused());
        Assert.assertFalse(PERFORM_ACTION_ERROR, nodeInfo2.isAccessibilityFocused());
    }

    /** Test that the performAction for ACTION_FOCUS works properly with accessibility. */
    @Test
    @SmallTest
    public void testPerformAction_focus() throws Throwable {
        // Build a simple web page with elements that can be focused.
        setupTestWithHTML("<input type='text' id='id1'><input type='text' id='id2'>");

        // Find the relevant nodes.
        int vvid1 = waitForNodeMatching(sViewIdResourceNameMatcher, "id1");
        int vvid2 = waitForNodeMatching(sViewIdResourceNameMatcher, "id2");
        AccessibilityNodeInfoCompat nodeInfo1 = createAccessibilityNodeInfo(vvid1);
        AccessibilityNodeInfoCompat nodeInfo2 = createAccessibilityNodeInfo(vvid2);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo1);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo2);

        // Send an action and poll for update.
        Assert.assertTrue(
                performActionOnUiThread(
                        vvid1,
                        ACTION_FOCUS,
                        null,
                        () -> createAccessibilityNodeInfo(vvid1).isFocused()));

        // Update nodes and verify results.
        nodeInfo1 = createAccessibilityNodeInfo(vvid1);
        nodeInfo2 = createAccessibilityNodeInfo(vvid2);
        Assert.assertTrue(PERFORM_ACTION_ERROR, nodeInfo1.isFocused());
        Assert.assertFalse(PERFORM_ACTION_ERROR, nodeInfo2.isFocused());
    }

    /** Test that the findFocus method works properly with accessibility. */
    @Test
    @SmallTest
    public void testFindFocus() throws Throwable {
        // Build a simple web page with elements that can be focused.
        setupTestWithHTML("<input type='text' id='id1'><input type='text' id='id2'>");

        // Find the relevant nodes.
        int vvid1 = waitForNodeMatching(sViewIdResourceNameMatcher, "id1");
        int vvid2 = waitForNodeMatching(sViewIdResourceNameMatcher, "id2");
        AccessibilityNodeInfoCompat nodeInfo1 = createAccessibilityNodeInfo(vvid1);
        AccessibilityNodeInfoCompat nodeInfo2 = createAccessibilityNodeInfo(vvid2);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo1);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo2);

        // Send an action to focus the first input using ACTION_ACCESSIBILITY_FOCUS
        Assert.assertTrue(
                performActionOnUiThread(
                        vvid1,
                        ACTION_ACCESSIBILITY_FOCUS,
                        null,
                        () -> isNodeAccessibilityFocused(vvid1)));

        // Use findFocus to get the accessibility focused node
        AccessibilityNodeInfoCompat accessibilityFocusedNode =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                mActivityTestRule.mNodeProvider.findFocus(
                                        AccessibilityNodeInfoCompat.FOCUS_ACCESSIBILITY));
        Assert.assertNotNull(FOCUSING_ERROR, accessibilityFocusedNode);
        Assert.assertEquals(
                FOCUSING_ERROR, "id1", accessibilityFocusedNode.getViewIdResourceName());

        // Send an action to focus the second input using ACTION_FOCUS
        Assert.assertTrue(
                performActionOnUiThread(
                        vvid2,
                        ACTION_FOCUS,
                        null,
                        () -> createAccessibilityNodeInfo(vvid2).isFocused()));

        // Use findFocus to get the input focused node
        AccessibilityNodeInfoCompat inputFocusedNode =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                mActivityTestRule.mNodeProvider.findFocus(
                                        AccessibilityNodeInfoCompat.FOCUS_INPUT));
        Assert.assertNotNull(FOCUSING_ERROR, inputFocusedNode);
        Assert.assertEquals(FOCUSING_ERROR, "id2", inputFocusedNode.getViewIdResourceName());
    }

    /** Test that the performAction for ACTION_CLEAR_FOCUS works properly with accessibility. */
    @Test
    @SmallTest
    public void testPerformAction_clearFocus() throws Throwable {
        // Build a simple web page with elements that can be focused.
        setupTestWithHTML("<input type='text' id='id1'><input type='text' id='id2'>");

        // Find the relevant nodes.
        int vvid1 = waitForNodeMatching(sViewIdResourceNameMatcher, "id1");
        int vvid2 = waitForNodeMatching(sViewIdResourceNameMatcher, "id2");
        AccessibilityNodeInfoCompat nodeInfo1 = createAccessibilityNodeInfo(vvid1);
        AccessibilityNodeInfoCompat nodeInfo2 = createAccessibilityNodeInfo(vvid2);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo1);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo2);

        // Send an action and poll for update.
        Assert.assertTrue(
                performActionOnUiThread(
                        vvid1,
                        ACTION_FOCUS,
                        null,
                        () -> createAccessibilityNodeInfo(vvid1).isFocused()));

        // Update nodes and verify results.
        nodeInfo1 = createAccessibilityNodeInfo(vvid1);
        nodeInfo2 = createAccessibilityNodeInfo(vvid2);
        Assert.assertTrue(PERFORM_ACTION_ERROR, nodeInfo1.isFocused());
        Assert.assertFalse(PERFORM_ACTION_ERROR, nodeInfo2.isFocused());

        // Clear focus from the node and verify.
        Assert.assertTrue(
                performActionOnUiThread(
                        vvid1,
                        ACTION_CLEAR_FOCUS,
                        null,
                        () -> !createAccessibilityNodeInfo(vvid1).isFocused()));

        nodeInfo1 = createAccessibilityNodeInfo(vvid1);
        nodeInfo2 = createAccessibilityNodeInfo(vvid2);
        Assert.assertFalse(PERFORM_ACTION_ERROR, nodeInfo1.isFocused());
        Assert.assertFalse(PERFORM_ACTION_ERROR, nodeInfo2.isFocused());
    }

    /** Test that the performAction for ACTION_LONG_CLICK works properly with accessibility. */
    @Test
    @SmallTest
    public void testPerformAction_showContextMenu() throws Throwable {
        setupTestWithHTML("<button id='btn'>Click Me</button>");

        int btnId = waitForNodeMatching(sViewIdResourceNameMatcher, "btn");
        mNodeInfo = createAccessibilityNodeInfo(btnId);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);

        // Send a proper action and verify it returns true.
        Assert.assertTrue(performActionOnUiThread(btnId, ACTION_LONG_CLICK, null));

        // Verify that invalid ID returns false.
        Assert.assertFalse(performActionOnUiThread(-999, ACTION_LONG_CLICK, null));
    }

    /** Test that the performAction for ACTION_SHOW_ON_SCREEN works properly with accessibility. */
    @Test
    @SmallTest
    public void testPerformAction_showOnScreen() throws Throwable {
        // Build a simple web page with a scrollable view.
        setupTestFromFile("content/test/data/android/scroll_element_offscreen.html");

        // Find a node offscreen, which should have the Bundle extra and large Bounds.
        int vvid = waitForNodeMatching(sTextMatcher, "Example Text 77");
        mNodeInfo = createAccessibilityNodeInfo(vvid);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);
        Rect originalBounds = new Rect(-1, -1, -1, -1);
        mNodeInfo.getBoundsInScreen(originalBounds);
        Assert.assertTrue(BOUNDING_BOX_ERROR, originalBounds.top > 0);
        Assert.assertTrue(BOUNDING_BOX_ERROR, originalBounds.bottom > 0);
        Assert.assertTrue(
                OFFSCREEN_BUNDLE_EXTRA_ERROR,
                mNodeInfo.getExtras().containsKey(EXTRAS_KEY_OFFSCREEN));

        // Send an action and poll until scroll offset, bounds, and offscreen state converge.
        Assert.assertTrue(performActionOnUiThread(vvid, ACTION_SHOW_ON_SCREEN, null));
        CriteriaHelper.pollUiThread(
                () -> {
                    float scrollY = mActivityTestRule.mWcax.getScrollYForTesting();
                    Criteria.checkThat(scrollY, Matchers.greaterThan(0f));
                    AccessibilityNodeInfoCompat info = createAccessibilityNodeInfo(vvid);
                    Criteria.checkThat(NODE_TIMEOUT_ERROR, info, Matchers.notNullValue());
                    Criteria.checkThat(
                            OFFSCREEN_BUNDLE_EXTRA_ERROR,
                            info.getExtras().containsKey(EXTRAS_KEY_OFFSCREEN),
                            Matchers.is(false));
                    Rect updatedBounds = new Rect();
                    info.getBoundsInScreen(updatedBounds);
                    Criteria.checkThat(
                            BOUNDING_BOX_ERROR,
                            updatedBounds.top,
                            Matchers.lessThan(originalBounds.top));
                    Criteria.checkThat(
                            BOUNDING_BOX_ERROR,
                            updatedBounds.bottom,
                            Matchers.lessThan(originalBounds.bottom));
                });
    }

    /**
     * Focuses {@code fromVirtualViewId}. Performs an action and checks that focus does not change.
     *
     * @param fromVirtualViewId The view to focus initially.
     * @param action The {@link AccessibilityActionCompat} action to perform.
     * @param htmlElementString The {@link
     *     AccessibilityNodeInfo#ACTION_ARGUMENT_HTML_ELEMENT_STRING}.
     */
    private void assertAccessibilityFocusDoesNotMove(
            int fromVirtualViewId,
            AccessibilityNodeInfoCompat.AccessibilityActionCompat action,
            String htmlElementString)
            throws Throwable {
        focusNode(fromVirtualViewId);

        Bundle bundle = new Bundle();
        bundle.putString(ACTION_ARGUMENT_HTML_ELEMENT_STRING, htmlElementString);
        Assert.assertFalse(performActionOnUiThread(fromVirtualViewId, action, bundle));
    }

    /**
     * Focuses {@code fromVirtualViewId}. Performs an action and checks that the expected view is
     * focused.
     *
     * @param fromVirtualViewId The view to focus initially.
     * @param action The {@link AccessibilityActionCompat} action to perform.
     * @param htmlElementString The {@link
     *     AccessibilityNodeInfo#ACTION_ARGUMENT_HTML_ELEMENT_STRING}.
     * @param expectedNewFocusedVirtualViewId The view which is expected to gain focus.
     */
    private void assertAccessibilityFocusMoves(
            int fromVirtualViewId,
            AccessibilityNodeInfoCompat.AccessibilityActionCompat action,
            String htmlElementString,
            int expectedNewFocusedVirtualViewId)
            throws Throwable {
        focusNode(fromVirtualViewId);

        Bundle bundle = new Bundle();
        bundle.putString(ACTION_ARGUMENT_HTML_ELEMENT_STRING, htmlElementString);
        Assert.assertTrue(
                performActionOnUiThread(
                        fromVirtualViewId,
                        action,
                        bundle,
                        () -> isNodeAccessibilityFocused(expectedNewFocusedVirtualViewId)));
    }

    /**
     * Focuses the first element in {@code expectedIdSequence}. Performs {@link
     * AccessibilityActionCompat#ACTION_NEXT_HTML_ELEMENT} and checks that each of the subsequent
     * elements in {@code expectedIdSequence} gets accessibility focus. Differs from {@link
     * assertAccessibilityFocusMoves} in that it passes an empty {@link
     * AccessibilityNodeInfo#ACTION_ARGUMENT_HTML_ELEMENT_STRING}.
     */
    private void assertNextMovesAccessibilityFocusInSequence(String[] expectedIdSequence)
            throws Throwable {
        Assert.assertTrue(expectedIdSequence.length > 1);

        String fromId = expectedIdSequence[0];
        int fromVirtualViewId = waitForNodeMatching(sViewIdResourceNameMatcher, fromId);
        focusNode(fromVirtualViewId);

        for (int i = 1; i < expectedIdSequence.length; ++i) {
            fromId = expectedIdSequence[i - 1];
            fromVirtualViewId = waitForNodeMatching(sViewIdResourceNameMatcher, fromId);
            String expectedToId = expectedIdSequence[i];
            int expectedToVirtualViewId =
                    waitForNodeMatching(sViewIdResourceNameMatcher, expectedToId);
            Bundle bundle = new Bundle();
            bundle.putString(ACTION_ARGUMENT_HTML_ELEMENT_STRING, "");
            String errorMsg =
                    String.format(
                            "Expected ACTION_NEXT_HTML_ELEMENT to move focus from %s to %s",
                            fromId, expectedToId);

            Assert.assertTrue(
                    performActionOnUiThread(
                            fromVirtualViewId,
                            ACTION_NEXT_HTML_ELEMENT,
                            bundle,
                            () -> isNodeAccessibilityFocused(expectedToVirtualViewId),
                            errorMsg));
        }
    }

    /**
     * Tests that TalkBack's Browse Mode table navigation (e.g., Ctrl + Alt + Arrows) correctly
     * delegates focus to the interactive widget inside a gridcell. This ensures the inner link
     * receives focus and can be activated, rather than focus getting trapped on the non-interactive
     * cell wrapper.
     */
    @Test
    @SmallTest
    public void testPerformAction_nextHtmlElement_gridCellDelegation() throws Throwable {
        // Build an ARIA grid where each cell contains a single interactive link.
        setupTestWithHTML(
                """
                <div role="grid">
                  <div role="row">
                    <span role="gridcell" id="cell1">
                      <a id="link1" href="#">Link 1</a>
                    </span>
                    <span role="gridcell" id="cell2">
                      <a id="link2" href="#">Link 2</a>
                    </span>
                  </div>
                </div>
                """);

        // Find the inner link nodes
        int vvid1 = waitForNodeMatching(sViewIdResourceNameMatcher, "link1");
        int vvid2 = waitForNodeMatching(sViewIdResourceNameMatcher, "link2");
        AccessibilityNodeInfoCompat nodeInfo1 = createAccessibilityNodeInfo(vvid1);
        AccessibilityNodeInfoCompat nodeInfo2 = createAccessibilityNodeInfo(vvid2);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo1);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo2);

        // Assert that the action successfully delegates focus to the inner link of the next cell,
        // rather than the gridcell wrapper.
        assertAccessibilityFocusMoves(
                /* fromVirtualViewId= */ vvid1,
                ACTION_NEXT_HTML_ELEMENT,
                "COLUMN",
                /* expectedNewFocusedVirtualViewId= */ vvid2);

        // Update nodes and verify results.
        mActivityTestRule.sendEndOfTestSignal();
        Assert.assertFalse(PERFORM_ACTION_ERROR, isNodeAccessibilityFocused(vvid1));
        Assert.assertTrue(PERFORM_ACTION_ERROR, isNodeAccessibilityFocused(vvid2));
    }

    @Test
    @MediumTest
    public void testPerformAction_nextHtmlElement_tableNavigation() throws Throwable {
        setupTestWithHTML(
                "<table role='table'>"
                        + "  <tr>"
                        + "    <td id='topleft'>topleft</td>"
                        + "    <td id='topright'>topright</td>"
                        + "  </tr>"
                        + "  <tr>"
                        + "    <td id='bottomleft' tabindex='0'>bottomleft</td>"
                        + "    <td id='bottomright' tabindex='0'>bottomright</td>"
                        + "  </tr>"
                        + "</table>");

        int topLeftVirtualViewId = waitForNodeMatching(sViewIdResourceNameMatcher, "topleft");
        int topRightVirtualViewId = waitForNodeMatching(sViewIdResourceNameMatcher, "topright");
        int bottomLeftVirtualViewId = waitForNodeMatching(sViewIdResourceNameMatcher, "bottomleft");
        int bottomRightVirtualViewId =
                waitForNodeMatching(sViewIdResourceNameMatcher, "bottomright");

        // Check navigation where top-left cell initially has focus.
        assertAccessibilityFocusMoves(
                topLeftVirtualViewId, ACTION_NEXT_HTML_ELEMENT, "COLUMN", topRightVirtualViewId);
        assertAccessibilityFocusMoves(
                topLeftVirtualViewId, ACTION_NEXT_HTML_ELEMENT, "ROW", bottomLeftVirtualViewId);

        // Check navigation where bottom-right cell initially has focus.
        assertAccessibilityFocusDoesNotMove(
                bottomRightVirtualViewId, ACTION_NEXT_HTML_ELEMENT, "COLUMN");
        assertAccessibilityFocusDoesNotMove(
                bottomRightVirtualViewId, ACTION_NEXT_HTML_ELEMENT, "ROW");
    }

    @Test
    @MediumTest
    public void testPerformAction_previousHtmlElement_tableNavigation() throws Throwable {
        setupTestWithHTML(
                "<table role='table'>"
                        + "  <tr>"
                        + "    <td id='topleft'>topleft</td>"
                        + "    <td id='topright'>topright</td>"
                        + "  </tr>"
                        + "  <tr>"
                        + "    <td id='bottomleft'>bottomleft</td>"
                        + "    <td id='bottomright'>bottomright</td>"
                        + "  </tr>"
                        + "</table>");

        int topLeftVirtualViewId = waitForNodeMatching(sViewIdResourceNameMatcher, "topleft");
        int topRightVirtualViewId = waitForNodeMatching(sViewIdResourceNameMatcher, "topright");
        int bottomLeftVirtualViewId = waitForNodeMatching(sViewIdResourceNameMatcher, "bottomleft");
        int bottomRightVirtualViewId =
                waitForNodeMatching(sViewIdResourceNameMatcher, "bottomright");

        // Check navigation where top-left cell initially has focus.
        assertAccessibilityFocusDoesNotMove(
                topLeftVirtualViewId, ACTION_PREVIOUS_HTML_ELEMENT, "COLUMN");
        assertAccessibilityFocusDoesNotMove(
                topLeftVirtualViewId, ACTION_PREVIOUS_HTML_ELEMENT, "ROW");

        // Check navigation where bottom-right cell initially has focus.
        assertAccessibilityFocusMoves(
                bottomRightVirtualViewId,
                ACTION_PREVIOUS_HTML_ELEMENT,
                "COLUMN",
                bottomLeftVirtualViewId);
        assertAccessibilityFocusMoves(
                bottomRightVirtualViewId,
                ACTION_PREVIOUS_HTML_ELEMENT,
                "ROW",
                topRightVirtualViewId);
    }

    /** Tests that navigating to the next row/column takes the column span into account. */
    @Test
    @MediumTest
    public void testPerformAction_nextHtmlElement_tableNavigationWithColspan() throws Throwable {
        // Build table with cell which spans multiple columns.
        setupTestWithHTML(
                "<table role='table'>"
                        + "  <tr>"
                        + "    <td colspan=2 id='topleft'>topleft</td>"
                        + "    <td colspan=2 id='topright'>topright</td>"
                        + "  </tr>"
                        + "  <tr>"
                        + "    <td colspan=2 id='bottomleft'>bottomleft</td>"
                        + "    <td id='bottomcenter'>bottomcenter</td>"
                        + "    <td id='bottomright'>bottomright</td>"
                        + "  </tr>"
                        + "</table>");

        int topLeftVirtualViewId = waitForNodeMatching(sViewIdResourceNameMatcher, "topleft");
        int topRightVirtualViewId = waitForNodeMatching(sViewIdResourceNameMatcher, "topright");
        int bottomLeftVirtualViewId = waitForNodeMatching(sViewIdResourceNameMatcher, "bottomleft");
        int bottomCenterVirtualViewId =
                waitForNodeMatching(sViewIdResourceNameMatcher, "bottomcenter");

        assertAccessibilityFocusMoves(
                topLeftVirtualViewId, ACTION_NEXT_HTML_ELEMENT, "COLUMN", topRightVirtualViewId);

        assertAccessibilityFocusDoesNotMove(
                topRightVirtualViewId, ACTION_NEXT_HTML_ELEMENT, "COLUMN");
        assertAccessibilityFocusMoves(
                topRightVirtualViewId, ACTION_NEXT_HTML_ELEMENT, "ROW", bottomCenterVirtualViewId);

        assertAccessibilityFocusMoves(
                bottomLeftVirtualViewId,
                ACTION_NEXT_HTML_ELEMENT,
                "COLUMN",
                bottomCenterVirtualViewId);
    }

    /** Tests that navigating to the previous row/column takes the column span into account. */
    @Test
    @MediumTest
    public void testPerformAction_previousHtmlElement_tableNavigationWithColspan()
            throws Throwable {
        // Build table with cell which spans multiple columns.
        setupTestWithHTML(
                "<table role='table'>"
                        + "  <tr>"
                        + "    <td colspan=2 id='topleft'>topleft</td>"
                        + "    <td colspan=2 id='topright'>topright</td>"
                        + "  </tr>"
                        + "  <tr>"
                        + "    <td colspan=2 id='bottomleft'>bottomleft</td>"
                        + "    <td id='bottomcenter'>bottomcenter</td>"
                        + "    <td id='bottomright'>bottomright</td>"
                        + "  </tr>"
                        + "</table>");

        int topLeftVirtualViewId = waitForNodeMatching(sViewIdResourceNameMatcher, "topleft");
        int topRightVirtualViewId = waitForNodeMatching(sViewIdResourceNameMatcher, "topright");
        int bottomRightVirtualViewId =
                waitForNodeMatching(sViewIdResourceNameMatcher, "bottomright");

        assertAccessibilityFocusMoves(
                topRightVirtualViewId,
                ACTION_PREVIOUS_HTML_ELEMENT,
                "COLUMN",
                topLeftVirtualViewId);

        assertAccessibilityFocusMoves(
                bottomRightVirtualViewId,
                ACTION_PREVIOUS_HTML_ELEMENT,
                "ROW",
                topRightVirtualViewId);
    }

    /** Tests that navigating to the next row/column takes the row span into account. */
    @Test
    @MediumTest
    public void testPerformAction_nextHtmlElement_tableNavigationWithRowspan() throws Throwable {
        // Build table with cell which spans 2 rows.
        setupTestWithHTML(
                "<table role='table'>"
                        + "  <tr>"
                        + "    <td id='topleft'>topleft</td>"
                        + "    <td rowspan=2 id='right'>right</td>"
                        + "  </tr>"
                        + "  <tr>"
                        + "    <td id='bottomleft'>bottomleft</td>"
                        + "  </tr>"
                        + "</table>");

        int topLeftVirtualViewId = waitForNodeMatching(sViewIdResourceNameMatcher, "topleft");
        int bottomLeftVirtualViewId = waitForNodeMatching(sViewIdResourceNameMatcher, "bottomleft");
        int rightVirtualViewId = waitForNodeMatching(sViewIdResourceNameMatcher, "right");

        assertAccessibilityFocusMoves(
                topLeftVirtualViewId, ACTION_NEXT_HTML_ELEMENT, "COLUMN", rightVirtualViewId);

        assertAccessibilityFocusMoves(
                bottomLeftVirtualViewId, ACTION_NEXT_HTML_ELEMENT, "COLUMN", rightVirtualViewId);

        assertAccessibilityFocusDoesNotMove(rightVirtualViewId, ACTION_NEXT_HTML_ELEMENT, "ROW");
    }

    /** Test that ANDROID_NEXT_HTML_ELEMENT skips all MathML nodes under that math root. */
    @Test
    @MediumTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_ANDROID_MATH)
    public void testPerformAction_nextHtmlElement_mathRoot() throws Throwable {
        setupTestWithHTML(
"""
<button id='before_button'>before</button>
<math id='math_root'>
  <mrow intent='point($x, $y)'>
    <mo>(</mo>
    <mi arg='x'>0</mi>
    <mo>,</mo>
    <mi arg='y'>5</mi>
    <mo>)</mo>"
  </mrow>
</math>
<button id='after_button'>after</button>\
""");
        assertNextMovesAccessibilityFocusInSequence(
                new String[] {"before_button", "math_root", "after_button"});
    }

    /** Test that ANDROID_NEXT_HTML_ELEMENT visits non-MathML (HTML) nodes under MathML root. */
    @Test
    @MediumTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_ANDROID_MATH)
    public void testPerformAction_nextHtmlElement_visitHtmlUnderMathRoot() throws Throwable {
        setupTestWithHTML(
"""
<button id='before_button'>before</button>
<math id='math_root'>
  <msqrt>
    <mn>2</mn>
    <mtext>
      <button id='edit_button'>edit</button>
      <button id='reset_button'>edit</button>
    </mtext>
  </msqrt>
</math>
<button id='after_button'>after</button>\
""");
        assertNextMovesAccessibilityFocusInSequence(
                new String[] {
                    "before_button", "math_root", "edit_button", "reset_button", "after_button"
                });
    }

    /**
     * Test that ANDROID_NEXT_HTML_ELEMENT skips the <mtext> node when the <mtext> node has a child
     * <br>
     * node.
     */
    @Test
    @MediumTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_ANDROID_MATH)
    public void testPerformAction_nextHtmlElement_mtextHasBr() throws Throwable {
        setupTestWithHTML(
"""
<button id='before_button'>before</button>
<math id='math_root'>
  <mtext>
    Hello<br/>world
  </mtext>
</math>
<button id='after_button'>after</button>\
""");
        assertNextMovesAccessibilityFocusInSequence(
                new String[] {"before_button", "math_root", "after_button"});
    }

    /** Test that ANDROID_NEXT_HTML_ELEMENTS can skip a large amount of MathML elements. */
    @Test
    @MediumTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_ANDROID_MATH)
    public void testPerformAction_nextHtmlElement_largeMathMlMatrix() throws Throwable {
        // Generate MathML for 10x10 matrix.
        StringBuilder mtable = new StringBuilder();
        mtable.append("<mtable>");
        for (int i = 0; i < 10; ++i) {
            mtable.append("<mtr>");
            for (int j = 0; j < 10; ++j) {
                mtable.append("<mtd><mn>1</mn></mtd>");
            }
            mtable.append("</mtr>");
        }
        mtable.append("</mtable>");

        setupTestWithHTML(
"""
<button id='before_button'>before</button>
<math id='math_root'>
  <mrow>
    <mo>[</mo>\
"""
                        + mtable.toString()
                        +
"""
    <mo>]</mo>
  </mrow>
</math>
<button id='after_button'>after</button>\
""");
        assertNextMovesAccessibilityFocusInSequence(
                new String[] {"before_button", "math_root", "after_button"});
    }

    /**
     * Test that ANDROID_NEXT_HTML_ELEMENT visits children of a node with role="math" when the
     * ACCESSIBILITY_ANDROID_MATH feature is enabled.
     */
    @Test
    @MediumTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_ANDROID_MATH)
    public void testPerformAction_nextHtmlElement_roleMath() throws Throwable {
        setupTestWithHTML(
"""
<button id='before_button'>before</button>
<div role='math' id='aria_math'><span id='span_x'>x</span><sup id='sup_2'>2</sup></div>
<button id='after_button'>after</button>\
""");
        assertNextMovesAccessibilityFocusInSequence(
                new String[] {"before_button", "span_x", "sup_2", "after_button"});
    }

    /**
     * Test that ANDROID_NEXT_HTML_ELEMENT visits a node with role="math" when the
     * ACCESSIBILITY_ANDROID_MATH feature is enabled and node is a leaf.
     */
    @Test
    @MediumTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_ANDROID_MATH)
    public void testPerformAction_nextHtmlElement_roleMathLeaf() throws Throwable {
        setupTestWithHTML(
"""
<button id='before_button'>before</button>
<div role='math' id='aria_math'>x+2</div>
<button id='after_button'>after</button>\
""");
        assertNextMovesAccessibilityFocusInSequence(
                new String[] {"before_button", "aria_math", "after_button"});
    }

    /** Test that a screen reader can request Chromium to programmatically focus a MathML node. */
    @Test
    @MediumTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_ANDROID_MATH)
    public void testMathMlCanBeProgrammaticallyFocused() throws Throwable {
        setupTestWithHTML(
"""
<math>
  <mn id='mn1'>1</mn>
  <mn>2</mn>
  </math>
<button id='button_id'>button</button>\
""");
        int mn1VirtualViewId = waitForNodeMatching(sViewIdResourceNameMatcher, "mn1");
        int buttonId = waitForNodeMatching(sViewIdResourceNameMatcher, "button_id");

        Assert.assertTrue(
                performActionOnUiThread(mn1VirtualViewId, ACTION_ACCESSIBILITY_FOCUS, null));
        CriteriaHelper.pollUiThread(() -> isNodeAccessibilityFocused(mn1VirtualViewId));

        // ACTION_NEXT_HTML_ELEMENT should still ignore MathML nodes.
        assertAccessibilityFocusMoves(
                mn1VirtualViewId, ACTION_NEXT_HTML_ELEMENT, /* htmlElementString= */ "", buttonId);
    }

    // ------------------ Misc tests that cannot be done as tree/event tests ------------------ //

    /** Container class to hold a span and its range over a spannable text. */
    private static class SpanRange {
        // Placeholder value for the end of a range.
        // This should be replaced with the actual text's length before using.
        public static final int UNSPECIFIED_RANGE = -1;

        public final ParcelableSpan span;
        public final int start;
        public int end;

        public SpanRange(ParcelableSpan span) {
            this(span, 0, UNSPECIFIED_RANGE);
        }

        public SpanRange(ParcelableSpan span, int start, int end) {
            this.span = span;
            this.start = start;
            this.end = end;
        }

        @Override
        public String toString() {
            StringBuilder sb = new StringBuilder(getClass().getSimpleName());
            sb.append("{");
            sb.append("from=");
            sb.append(start);
            sb.append(", to=");
            sb.append(end);
            sb.append(", span=");
            if (span != null) {
                sb.append(span.toString());
            } else {
                sb.append("null");
            }
            sb.append("}");
            return sb.toString();
        }

        @Override
        public boolean equals(Object obj) {
            return obj instanceof SpanRange && compareSpanRanges((SpanRange) obj, this);
        }

        @Override
        public int hashCode() {
            return Objects.hash(span, start, end);
        }
    }

    private static boolean compareSpanRanges(SpanRange actual, SpanRange expected) {
        if (actual == null && expected == null) {
            return true;
        }
        if (actual == null || expected == null) {
            return false;
        }
        if (actual.start != expected.start || actual.end != expected.end) {
            return false;
        }
        return compareSpans(actual.span, expected.span);
    }

    /** Compares subclasses of ParcelableSpans using the attributes that are actually used. */
    private static boolean compareSpans(ParcelableSpan actual, ParcelableSpan expected) {
        if (actual == null && expected == null) {
            return true;
        }
        if (actual == null || expected == null) {
            return false;
        }
        if (!expected.getClass().isInstance(actual)) {
            return false;
        }

        if (expected instanceof StyleSpan) {
            StyleSpan actualSpan = (StyleSpan) actual;
            StyleSpan expectedSpan = (StyleSpan) expected;
            return actualSpan.getStyle() == expectedSpan.getStyle();
        }
        for (Class<?> cls :
                List.of(
                        UnderlineSpan.class,
                        StrikethroughSpan.class,
                        SubscriptSpan.class,
                        SuperscriptSpan.class)) {
            if (cls.isInstance(expected)) {
                return true;
            }
        }
        if (expected instanceof TypefaceSpan) {
            TypefaceSpan actualSpan = (TypefaceSpan) actual;
            TypefaceSpan expectedSpan = (TypefaceSpan) expected;
            return actualSpan.getFamily().startsWith(expectedSpan.getFamily());
        }
        if (expected instanceof ForegroundColorSpan) {
            ForegroundColorSpan actualSpan = (ForegroundColorSpan) actual;
            ForegroundColorSpan expectedSpan = (ForegroundColorSpan) expected;
            return actualSpan.getForegroundColor() == expectedSpan.getForegroundColor();
        }
        if (expected instanceof BackgroundColorSpan) {
            BackgroundColorSpan actualSpan = (BackgroundColorSpan) actual;
            BackgroundColorSpan expectedSpan = (BackgroundColorSpan) expected;
            return actualSpan.getBackgroundColor() == expectedSpan.getBackgroundColor();
        }
        if (expected instanceof AbsoluteSizeSpan) {
            AbsoluteSizeSpan actualSpan = (AbsoluteSizeSpan) actual;
            AbsoluteSizeSpan expectedSpan = (AbsoluteSizeSpan) expected;
            return actualSpan.getSize() == expectedSpan.getSize();
        }
        if (expected instanceof LocaleSpan) {
            LocaleSpan actualSpan = (LocaleSpan) actual;
            LocaleSpan expectedSpan = (LocaleSpan) expected;
            return actualSpan.getLocale().equals(expectedSpan.getLocale());
        }

        return actual.equals(expected);
    }

    private static <T> void addSpansToList(
            List<SpanRange> spanRanges, SpannableString spannableString, Class<T> spanClass) {
        Arrays.asList(spannableString.getSpans(0, spannableString.length(), spanClass))
                .forEach(
                        (span) -> {
                            spanRanges.add(
                                    new SpanRange(
                                            (ParcelableSpan) span,
                                            spannableString.getSpanStart(span),
                                            spannableString.getSpanEnd(span)));
                        });
    }

    @Test
    @SmallTest
    @DisabledTest(message = "Flaky, see https://crbug.com/491123600")
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_TEXT_FORMATTING)
    public void testAccessibilityNodeInfo_textFormatting() throws Throwable {
        // Build a web page with a variety of text formatting options.
        setupTestFromFile("content/test/data/android/accessibility_text_formatting_examples.html");

        // This page has a lot of content, so it needs more time to render.
        mActivityTestRule.waitForNodeMatching(
                sTextMatcher,
                "Accessibility Text Formatting Examples",
                CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL * 5,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL * 4);

        String serifFont = "Noto Serif";
        String sansSerifFont = "Roboto";
        String monospaceFont = "Droid Sans Mono";

        // Define test cases
        Map<String, List<SpanRange>> testCases = new LinkedHashMap<>();
        testCases.put(
                "Example Text - Serif Font", List.of(new SpanRange(new TypefaceSpan(serifFont))));
        testCases.put(
                "Example Text - Sans-Serif Font",
                List.of(new SpanRange(new TypefaceSpan(sansSerifFont))));
        testCases.put(
                "Example Text - Monospace Font",
                List.of(new SpanRange(new TypefaceSpan(monospaceFont))));

        testCases.put(
                "Example Text - Small Font Size", List.of(new SpanRange(new AbsoluteSizeSpan(13))));
        testCases.put(
                "Example Text - Large Font Size", List.of(new SpanRange(new AbsoluteSizeSpan(24))));
        testCases.put(
                "Example Text - Font Size in Pixels",
                List.of(new SpanRange(new AbsoluteSizeSpan(20))));

        testCases.put(
                "Example Text - Red Text Color",
                List.of(new SpanRange(new ForegroundColorSpan(0xFFFF0000))));
        testCases.put(
                "Example Text - Hex Code Text Color",
                List.of(new SpanRange(new ForegroundColorSpan(0xFF008000))));
        testCases.put(
                "Example Text - RGBA Text Color",
                // Expect the final blended color.
                List.of(new SpanRange(new ForegroundColorSpan(0xFF0000E8))));

        testCases.put(
                "Example Text - Yellow Background Color",
                List.of(new SpanRange(new BackgroundColorSpan(0xFFFFFF00))));
        testCases.put(
                "Example Text - Yellow Background Color (Hex)",
                List.of(new SpanRange(new BackgroundColorSpan(0xFFFFFF00))));

        testCases.put(
                "Example Text - Bold Text", List.of(new SpanRange(new StyleSpan(Typeface.BOLD))));
        testCases.put(
                "Example Text - Italic Text",
                List.of(new SpanRange(new StyleSpan(Typeface.ITALIC))));

        testCases.put(
                "Example Text - Underlined Text", List.of(new SpanRange(new UnderlineSpan())));
        testCases.put(
                "Example Text - Strikethrough Text",
                List.of(new SpanRange(new StrikethroughSpan())));
        testCases.put("Superscripted Text", List.of(new SpanRange(new SuperscriptSpan())));
        testCases.put("Subscripted Text", List.of(new SpanRange(new SubscriptSpan())));
        // TODO: aluh - Super/Sub-scripted nodes are not being merged yet.
        // testCases.put(
        //         "Example Text - Superscripted Text",
        //         List.of(new SpanRange(new SuperscriptSpan(), 15, 33)));
        // testCases.put(
        //         "Example Text - Subscripted Text",
        //         List.of(new SpanRange(new SuperscriptSpan(), 15, 31)));

        testCases.put(
                "Example Text - Bold and Italic",
                List.of(
                        new SpanRange(new StyleSpan(Typeface.BOLD)),
                        new SpanRange(new StyleSpan(Typeface.ITALIC))));
        testCases.put(
                "Example Text - Underline and Strikethrough",
                List.of(
                        new SpanRange(new UnderlineSpan()),
                        new SpanRange(new StrikethroughSpan())));
        testCases.put(
                "Example Text - Red and Bold",
                List.of(
                        new SpanRange(new ForegroundColorSpan(0xFFFF0000)),
                        new SpanRange(new StyleSpan(Typeface.BOLD))));
        testCases.put(
                "Example Text - Sans-Serif, Large, Blue",
                List.of(
                        new SpanRange(new TypefaceSpan(sansSerifFont)),
                        new SpanRange(new ForegroundColorSpan(0xFF0000FF))));
        testCases.put(
                "Example Text - Yellow Background, Bold, Italic",
                List.of(
                        new SpanRange(new BackgroundColorSpan(0xFFFFFF00)),
                        new SpanRange(new StyleSpan(Typeface.BOLD)),
                        new SpanRange(new StyleSpan(Typeface.ITALIC))));
        testCases.put(
                "Example Text - Monospace, RGBA, BG Hex, Bold",
                List.of(
                        new SpanRange(new TypefaceSpan(monospaceFont)),
                        new SpanRange(new ForegroundColorSpan(0xFF0000E8)),
                        new SpanRange(new BackgroundColorSpan(0xFFFFFF00)),
                        new SpanRange(new StyleSpan(Typeface.BOLD))));
        // TODO: aluh - URL nodes are not being merged yet.
        // testCases.put(
        //         "Example Text - An example link",
        //         List.of(new SpanRange(new URLSpan("https://www.example.com/"), 18, 25)));
        testCases.put(
                "Example Text - Nested bolded text",
                List.of(new SpanRange(new StyleSpan(Typeface.BOLD), 22, 28)));
        testCases.put(
                "Example Text - Overlapping text styling",
                List.of(
                        new SpanRange(new StyleSpan(Typeface.ITALIC), 15, 27),
                        new SpanRange(new StyleSpan(Typeface.BOLD), 27, 31),
                        new SpanRange(new StyleSpan(Typeface.ITALIC), 27, 31),
                        new SpanRange(new StyleSpan(Typeface.ITALIC), 31, 39)));
        testCases.put(
                "Example Text - Same style multiple times",
                List.of(
                        new SpanRange(new StyleSpan(Typeface.ITALIC), 15, 19),
                        new SpanRange(new StyleSpan(Typeface.ITALIC), 26, 34)));
        testCases.put(
                "Example Text - Consecutive same style not merged",
                List.of(
                        new SpanRange(new StyleSpan(Typeface.ITALIC), 27, 31),
                        new SpanRange(new StyleSpan(Typeface.ITALIC), 31, 37)));
        testCases.put(
                "Example Text - Mixed italic, underline, and strikethrough styles",
                List.of(
                        new SpanRange(new StyleSpan(Typeface.ITALIC), 21, 29),
                        new SpanRange(new StyleSpan(Typeface.ITALIC), 29, 44),
                        new SpanRange(new StyleSpan(Typeface.ITALIC), 44, 57),
                        new SpanRange(new UnderlineSpan(), 29, 44),
                        new SpanRange(new UnderlineSpan(), 44, 57),
                        new SpanRange(new StrikethroughSpan(), 44, 57)));
        testCases.put(
                "Example Text - Nested monospace font text",
                List.of(new SpanRange(new TypefaceSpan(monospaceFont), 22, 36)));
        testCases.put(
                "Example Text - Nested pixel font size text",
                List.of(new SpanRange(new AbsoluteSizeSpan(20), 22, 37)));
        testCases.put(
                "Example Text - Nested red color text",
                List.of(new SpanRange(new ForegroundColorSpan(0xFFFF0000), 22, 31)));
        testCases.put(
                "Example Text - Nested yellow background color text",
                List.of(new SpanRange(new BackgroundColorSpan(0xFFFFFF00), 22, 45)));

        testCases.put(
                "Example Text - Nested 繁體中文 text",
                List.of(new SpanRange(new LocaleSpan(Locale.TRADITIONAL_CHINESE), 22, 26)));

        // TODO: crbug.com/421462039 - Update wrong background color span after fix.
        testCases.put(
                "Example Text - Nested foreground and background colors with font sizes and styles",
                List.of(
                        new SpanRange(new ForegroundColorSpan(0xFF000000), 0, 22),
                        new SpanRange(new ForegroundColorSpan(0xFFFF0000), 22, 37),
                        new SpanRange(new ForegroundColorSpan(0xFFFF0000), 37, 48),
                        new SpanRange(new ForegroundColorSpan(0xFFFF0000), 48, 55),
                        new SpanRange(new ForegroundColorSpan(0xFFFF0000), 55, 59),
                        new SpanRange(new ForegroundColorSpan(0xFFFF0000), 59, 64),
                        new SpanRange(new ForegroundColorSpan(0xFFFF0000), 64, 65),
                        new SpanRange(new ForegroundColorSpan(0xFFFF0000), 65, 70),
                        new SpanRange(new ForegroundColorSpan(0xFFFF0000), 70, 81),
                        new SpanRange(new BackgroundColorSpan(0xFFFFFFFF), 0, 22),
                        new SpanRange(new BackgroundColorSpan(0xFFFFFFFF), 22, 37),
                        new SpanRange(new BackgroundColorSpan(0xFFFFFF00), 37, 48),
                        new SpanRange(new BackgroundColorSpan(0xFFFFFFFF), 48, 55),
                        new SpanRange(new BackgroundColorSpan(0xFFFFFFFF), 55, 59),
                        new SpanRange(new BackgroundColorSpan(0xFFFFFF00), 59, 64),
                        new SpanRange(new BackgroundColorSpan(0xFFFFFFFF), 64, 65),
                        new SpanRange(new BackgroundColorSpan(0xFFFFFFFF), 65, 70),
                        new SpanRange(new BackgroundColorSpan(0xFFFFFFFF), 70, 81),
                        new SpanRange(new AbsoluteSizeSpan(16), 0, 22),
                        new SpanRange(new AbsoluteSizeSpan(16), 22, 37),
                        new SpanRange(new AbsoluteSizeSpan(16), 37, 48),
                        new SpanRange(new AbsoluteSizeSpan(16), 48, 55),
                        new SpanRange(new AbsoluteSizeSpan(20), 55, 59),
                        new SpanRange(new AbsoluteSizeSpan(16), 59, 64),
                        new SpanRange(new AbsoluteSizeSpan(16), 64, 65),
                        new SpanRange(new AbsoluteSizeSpan(16), 65, 70),
                        new SpanRange(new AbsoluteSizeSpan(16), 70, 81),
                        new SpanRange(new StyleSpan(Typeface.ITALIC), 48, 55),
                        new SpanRange(new StyleSpan(Typeface.ITALIC), 55, 59),
                        new SpanRange(new StyleSpan(Typeface.BOLD), 65, 70)));

        // TODO: crbug.com/421462039 - Update wrong background color span after fix.
        testCases.put(
                "Example Text - Some background color and italic text",
                List.of(
                        new SpanRange(new BackgroundColorSpan(0xFFFFFFFF), 0, 20),
                        new SpanRange(new BackgroundColorSpan(0xFFFFFF00), 20, 41),
                        new SpanRange(new BackgroundColorSpan(0xFFFFFFFF), 41, 47),
                        new SpanRange(new BackgroundColorSpan(0xFFFFFF00), 47, 52),
                        new SpanRange(new StyleSpan(Typeface.ITALIC), 41, 47)));

        testCases.put(
                "Example Text - Nested invisible text",
                List.of(
                        new SpanRange(new AbsoluteSizeSpan(16), 0, 22),
                        new SpanRange(new AbsoluteSizeSpan(0), 22, 31),
                        new SpanRange(new AbsoluteSizeSpan(16), 31, 36)));

        testCases.put("Italic text field", List.of(new SpanRange(new StyleSpan(Typeface.ITALIC))));

        StringBuilder sb = new StringBuilder();
        sb.append("Simple contenteditable example with bold, italic, and underline text.\n");
        sb.append("Also monospace, big, and red text with yellow background and bold style.");
        String simpleContentEditableText = sb.toString();
        testCases.put(
                simpleContentEditableText,
                List.of(
                        new SpanRange(new StyleSpan(Typeface.BOLD), 36, 40),
                        new SpanRange(new StyleSpan(Typeface.ITALIC), 42, 48),
                        new SpanRange(new UnderlineSpan(), 54, 63),
                        new SpanRange(new TypefaceSpan(monospaceFont), 75, 86),
                        new SpanRange(new TypefaceSpan(monospaceFont), 86, 89),
                        new SpanRange(new AbsoluteSizeSpan(20), 86, 89),
                        new SpanRange(new TypefaceSpan(monospaceFont), 95, 109),
                        new SpanRange(new ForegroundColorSpan(0xFFFF0000), 95, 109),
                        new SpanRange(new TypefaceSpan(monospaceFont), 109, 131),
                        new SpanRange(new ForegroundColorSpan(0xFFFF0000), 109, 131),
                        new SpanRange(new BackgroundColorSpan(0xFFFFFF00), 109, 131),
                        new SpanRange(new StyleSpan(Typeface.BOLD), 131, 135),
                        new SpanRange(new TypefaceSpan(monospaceFont), 131, 135),
                        new SpanRange(new ForegroundColorSpan(0xFFFF0000), 131, 135)
                        // TODO: crbug.com/421462039 - Update wrong background color span after fix.
                        // new SpanRange(new BackgroundColorSpan(0xFFFFFF00), 131, 135)
                        ));

        // TODO: crbug.com/399652531 - Add contenteditable test cases.
        sb.setLength(0);
        sb.append("Example ContentEditable - Monospace Font\n");
        sb.append("Example ContentEditable - Bold Text\n");
        sb.append("Example ContentEditable - Small red superscript\n");
        sb.append("Example ContentEditable - Large bold italic strikethrough underlined serif");
        String complexContentEditableText = sb.toString();
        testCases.put(complexContentEditableText, List.of());

        // Iterate over test cases
        for (Entry<String, List<SpanRange>> entry : testCases.entrySet()) {
            String testString = entry.getKey();
            List<SpanRange> expectedSpans = entry.getValue();
            expectedSpans.forEach(
                    (spanRange) -> {
                        if (spanRange != null && spanRange.end == SpanRange.UNSPECIFIED_RANGE) {
                            spanRange.end = testString.length();
                        }
                    });

            // Find node matching test string for this test case
            int vvid = waitForNodeMatching(sTextMatcher, testString);
            expect.withMessage("Could not find node for: %s", testString)
                    .that(vvid)
                    .isNotEqualTo(View.NO_ID);
            if (vvid == View.NO_ID) {
                // Don't stop other test cases.
                continue;
            }
            focusNode(vvid);
            mNodeInfo = createAccessibilityNodeInfo(vvid);
            expect.withMessage("Could not create ANI for: %s", testString)
                    .that(mNodeInfo)
                    .isNotNull();
            if (mNodeInfo == null) {
                // Don't stop other test cases.
                continue;
            }
            SpannableString spannableUnderTest = new SpannableString(mNodeInfo.getText());

            // Get all the spans we care about.
            List<SpanRange> actualSpans = new ArrayList<>();
            addSpansToList(actualSpans, spannableUnderTest, StyleSpan.class);
            addSpansToList(actualSpans, spannableUnderTest, UnderlineSpan.class);
            addSpansToList(actualSpans, spannableUnderTest, StrikethroughSpan.class);
            addSpansToList(actualSpans, spannableUnderTest, SubscriptSpan.class);
            addSpansToList(actualSpans, spannableUnderTest, SuperscriptSpan.class);
            addSpansToList(actualSpans, spannableUnderTest, TypefaceSpan.class);
            addSpansToList(actualSpans, spannableUnderTest, ForegroundColorSpan.class);
            addSpansToList(actualSpans, spannableUnderTest, BackgroundColorSpan.class);
            addSpansToList(actualSpans, spannableUnderTest, AbsoluteSizeSpan.class);
            addSpansToList(actualSpans, spannableUnderTest, LocaleSpan.class);

            expect.withMessage("Verify spans on text: %s", testString)
                    .that(actualSpans)
                    .containsAtLeastElementsIn(expectedSpans);
            expect.withMessage("Duplicate spans on text: %s", testString)
                    .that(actualSpans)
                    .containsNoDuplicates();
        }

        if (expect.hasFailures()) {
            printAccessibilityNodeInfoTree();
        }
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_TEXT_FORMATTING)
    public void testAccessibilityNodeInfo_textFormatting_histogramsWithStyleData()
            throws Throwable {
        setupTestWithHTML("<div>Some text with <b>bold</b> styling.</div>");
        String expectedString = "Some text with bold styling.";
        int expectedRangeCount = 16;

        int vvid = waitForNodeMatching(sTextMatcher, expectedString);
        focusNode(vvid);
        clearNodeInfoCacheForGivenId(vvid);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectAnyRecord(HISTO_TEXT_FORMATTING_TOTAL_DURATION)
                        .expectNoRecords(HISTO_TEXT_FORMATTING_TOTAL_DURATION_NO_STYLE)
                        .expectAnyRecord(HISTO_TEXT_FORMATTING_CHECK_AX_FOCUS_DURATION)
                        .expectNoRecords(HISTO_TEXT_FORMATTING_CHECK_AX_FOCUS_DURATION_NO_STYLE)
                        .expectAnyRecord(HISTO_TEXT_FORMATTING_GET_TEXT_CONTENT_DURATION)
                        .expectNoRecords(HISTO_TEXT_FORMATTING_GET_TEXT_CONTENT_DURATION_NO_STYLE)
                        .expectAnyRecord(HISTO_TEXT_FORMATTING_TO_JAVA_DATA_DURATION)
                        .expectNoRecords(HISTO_TEXT_FORMATTING_TO_JAVA_DATA_DURATION_NO_STYLE)
                        .expectAnyRecord(HISTO_TEXT_FORMATTING_SET_ANI_TEXT_DURATION)
                        .expectNoRecords(HISTO_TEXT_FORMATTING_SET_ANI_TEXT_DURATION_NO_STYLE)
                        .expectAnyRecord(HISTO_TEXT_FORMATTING_DURATION_FOR_RANGE_COUNT_11_TO_20)
                        .expectIntRecord(
                                HISTO_TEXT_FORMATTING_RANGES_TOTAL_COUNT, expectedRangeCount)
                        .expectIntRecord(
                                HISTO_TEXT_FORMATTING_RANGES_COUNT_FOR_TEXT_LENGTH_26_TO_50,
                                expectedRangeCount)
                        .expectIntRecord(HISTO_TEXT_FORMATTING_TEXT_LENGTH, expectedString.length())
                        .expectNoRecords(HISTO_TEXT_FORMATTING_TEXT_LENGTH_NO_STYLE)
                        .build();

        mNodeInfo = createAccessibilityNodeInfo(vvid);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);

        histogramWatcher.assertExpected();
    }

    @Test
    @SmallTest
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_TEXT_FORMATTING)
    public void testAccessibilityNodeInfo_textFormatting_histogramsWithoutStyleData() {
        setupTestWithHTML("<p>Example Text</p>");
        String expectedText = "Example Text";

        int vvid = waitForNodeMatching(sTextMatcher, expectedText);
        clearNodeInfoCacheForGivenId(vvid);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(HISTO_TEXT_FORMATTING_TOTAL_DURATION)
                        .expectAnyRecord(HISTO_TEXT_FORMATTING_TOTAL_DURATION_NO_STYLE)
                        .expectNoRecords(HISTO_TEXT_FORMATTING_CHECK_AX_FOCUS_DURATION)
                        .expectAnyRecord(HISTO_TEXT_FORMATTING_CHECK_AX_FOCUS_DURATION_NO_STYLE)
                        .expectNoRecords(HISTO_TEXT_FORMATTING_GET_TEXT_CONTENT_DURATION)
                        .expectAnyRecord(HISTO_TEXT_FORMATTING_GET_TEXT_CONTENT_DURATION_NO_STYLE)
                        .expectNoRecords(HISTO_TEXT_FORMATTING_TO_JAVA_DATA_DURATION)
                        .expectAnyRecord(HISTO_TEXT_FORMATTING_TO_JAVA_DATA_DURATION_NO_STYLE)
                        .expectNoRecords(HISTO_TEXT_FORMATTING_SET_ANI_TEXT_DURATION)
                        .expectAnyRecord(HISTO_TEXT_FORMATTING_SET_ANI_TEXT_DURATION_NO_STYLE)
                        .expectNoRecords(HISTO_TEXT_FORMATTING_TEXT_LENGTH)
                        .expectIntRecord(
                                HISTO_TEXT_FORMATTING_TEXT_LENGTH_NO_STYLE, expectedText.length())
                        .build();

        mNodeInfo = createAccessibilityNodeInfo(vvid);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);

        histogramWatcher.assertExpected();
    }

    @Test
    @SmallTest
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_TEXT_FORMATTING)
    public void testAccessibilityNodeInfo_textFormatting_histogramsWithFeatureOff()
            throws Throwable {
        setupTestWithHTML("<p>Example <b>bold</b> text</p>");
        String expectedText = "Example bold text";

        int vvid = waitForNodeMatching(sTextMatcher, expectedText);
        focusNode(vvid);
        clearNodeInfoCacheForGivenId(vvid);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectAnyRecord(HISTO_TEXT_FORMATTING_TOTAL_DURATION)
                        .expectNoRecords(HISTO_TEXT_FORMATTING_TOTAL_DURATION_NO_STYLE)
                        .expectAnyRecord(HISTO_TEXT_FORMATTING_CHECK_AX_FOCUS_DURATION)
                        .expectNoRecords(HISTO_TEXT_FORMATTING_CHECK_AX_FOCUS_DURATION_NO_STYLE)
                        .expectAnyRecord(HISTO_TEXT_FORMATTING_TO_JAVA_DATA_DURATION)
                        .expectNoRecords(HISTO_TEXT_FORMATTING_TO_JAVA_DATA_DURATION_NO_STYLE)
                        .expectAnyRecord(HISTO_TEXT_FORMATTING_GET_TEXT_CONTENT_DURATION)
                        .expectNoRecords(HISTO_TEXT_FORMATTING_GET_TEXT_CONTENT_DURATION_NO_STYLE)
                        .expectAnyRecord(HISTO_TEXT_FORMATTING_SET_ANI_TEXT_DURATION)
                        .expectNoRecords(HISTO_TEXT_FORMATTING_SET_ANI_TEXT_DURATION_NO_STYLE)
                        .expectIntRecord(HISTO_TEXT_FORMATTING_TEXT_LENGTH, expectedText.length())
                        .expectNoRecords(HISTO_TEXT_FORMATTING_TEXT_LENGTH_NO_STYLE)
                        .build();

        mNodeInfo = createAccessibilityNodeInfo(vvid);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, mNodeInfo);

        histogramWatcher.assertExpected();
    }

    private void assertActionsContainNoScrolls(AccessibilityNodeInfoCompat nodeInfo) {
        Assert.assertFalse(nodeInfo.getActionList().contains(ACTION_SCROLL_FORWARD));
        Assert.assertFalse(nodeInfo.getActionList().contains(ACTION_SCROLL_BACKWARD));
        Assert.assertFalse(nodeInfo.getActionList().contains(ACTION_SCROLL_UP));
        Assert.assertFalse(nodeInfo.getActionList().contains(ACTION_SCROLL_DOWN));
        Assert.assertFalse(nodeInfo.getActionList().contains(ACTION_SCROLL_LEFT));
        Assert.assertFalse(nodeInfo.getActionList().contains(ACTION_SCROLL_RIGHT));
    }

    private String thresholdError(int count, int max) {
        return THRESHOLD_ERROR + " Received " + count + ", but expected no more than: " + max;
    }

    private String lowThresholdError(int count) {
        return THRESHOLD_LOW_EVENT_COUNT_ERROR
                + " Received "
                + count
                + ", but expected at least: "
                + UNSUPPRESSED_EXPECTED_COUNT;
    }

    /**
     * Helper method to perform a series of events that trigger histograms being tracked.
     *
     * @throws Throwable error on focusNode
     */
    private void performHistogramActions() throws Throwable {
        // Find the three text nodes.
        int vvId1 = waitForNodeMatching(sTextMatcher, "This is a test 1");
        int vvId2 = waitForNodeMatching(sTextMatcher, "This is a test 2");
        int vvId3 = waitForNodeMatching(sTextMatcher, "This is a test 3");
        AccessibilityNodeInfoCompat nodeInfo1 = createAccessibilityNodeInfo(vvId1);
        AccessibilityNodeInfoCompat nodeInfo2 = createAccessibilityNodeInfo(vvId2);
        AccessibilityNodeInfoCompat nodeInfo3 = createAccessibilityNodeInfo(vvId3);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo1);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo2);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo3);

        // Flush an atomic update so mMaxNodesInCache records all 4 cached nodes (root + 3
        // paragraphs) before focusNode() evicts entries from mNodeInfoCache.
        mActivityTestRule.sendReadyForTestSignal();

        // Focus each node in turn to generate events.
        focusNode(vvId1);
        focusNode(vvId2);
        focusNode(vvId3);

        // Signal end of test.
        mActivityTestRule.sendEndOfTestSignal();

        // Force recording of UMA histograms.
        mActivityTestRule.mWcax.forceRecordUMAHistogramsForTesting();
        mActivityTestRule.mWcax.forceRecordCacheUMAHistogramsForTesting();
    }

    private Button addFocusedNativeButtonBeforeWebView() {
        Button button =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Activity activity = mActivityTestRule.getActivity();
                            ViewGroup rootView = activity.findViewById(android.R.id.content);
                            Button btn = new Button(activity);
                            btn.setId(View.generateViewId());
                            btn.setText("Native Button");
                            btn.setFocusable(true);
                            btn.setFocusableInTouchMode(true);
                            rootView.addView(btn, 0);

                            View containerView = mActivityTestRule.getContainerView();
                            containerView.setFocusable(true);
                            containerView.setFocusableInTouchMode(true);
                            int containerId = containerView.getId();
                            if (containerId == View.NO_ID) {
                                containerId = View.generateViewId();
                                containerView.setId(containerId);
                            }
                            btn.setNextFocusForwardId(containerId);

                            btn.requestFocus();
                            return btn;
                        });
        CriteriaHelper.pollUiThread(() -> button.isFocused());
        return button;
    }

    private void loadUrlMidTest(String targetHtml) throws Throwable {
        WebContents webContents = mActivityTestRule.getWebContents();
        NavigationController navigationController = webContents.getNavigationController();
        TestCallbackHelperContainer testCallbackHelperContainer =
                new TestCallbackHelperContainer(webContents);
        String url = UrlUtils.encodeHtmlDataUri(targetHtml);

        mActivityTestRule.loadUrl(
                navigationController, testCallbackHelperContainer, new LoadUrlParams(url));
    }

    @Test
    @LargeTest
    public void testFocusSyncFromNativeToWebView() throws Throwable {
        // Boot the activity with a simple blank page.
        setupTestWithHTML("<html><body></body></html>");
        WebContentsAccessibilityImpl.suppressLoadCompleteEventForTesting(false);

        // Setup a focused native button in front of the WebView.
        final Button nativeButton = addFocusedNativeButtonBeforeWebView();

        try {
            // Clear the initial boot focus invocation records to avoid false verification failures.
            clearInvocations(mActivityTestRule.getWebContentsAccessibility());

            // Navigate to target page.
            loadUrlMidTest("<input id='input' type='text' value='Focus me'>");

            // Wait for C++ manager connection.
            CriteriaHelper.pollUiThread(
                    () -> mActivityTestRule.mWcax.getAccessibilityNodeProviderCompat() != null,
                    "Timed out waiting for root manager to connect after navigation");

            int inputVvId = waitForNodeMatching(sClassNameMatcher, "android.widget.EditText");
            assertNotEquals(View.NO_ID, inputVvId);

            // VERIFY: Focus is still on the native button, not the WebView.
            assertTrue(nativeButton.isFocused());
            assertFalse(mActivityTestRule.getContainerView().hasFocus());

            // VERIFY: No focus events have been sent yet.
            verify(mActivityTestRule.getWebContentsAccessibility(), never())
                    .sendAccessibilityEvent(anyInt(), eq(AccessibilityEvent.TYPE_VIEW_FOCUSED));
            verify(mActivityTestRule.getWebContentsAccessibility(), never())
                    .sendAccessibilityEvent(
                            anyInt(), eq(AccessibilityEvent.TYPE_VIEW_ACCESSIBILITY_FOCUSED));

            // ACT: Tab into WebView.
            InstrumentationRegistry.getInstrumentation().sendKeyDownUpSync(KeyEvent.KEYCODE_TAB);

            // Wait for WebView to gain focus.
            CriteriaHelper.pollUiThread(() -> mActivityTestRule.getContainerView().hasFocus());
            int rootId =
                    ThreadUtils.runOnUiThreadBlocking(
                            () -> mActivityTestRule.mWcax.getRootIdForTesting());

            // VERIFY: We expect TYPE_VIEW_ACCESSIBILITY_FOCUSED to be sent.
            verify(
                            mActivityTestRule.getWebContentsAccessibility(),
                            timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL))
                    .sendAccessibilityEvent(
                            eq(rootId), eq(AccessibilityEvent.TYPE_VIEW_ACCESSIBILITY_FOCUSED));
        } finally {
            // Clean up views.
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        ViewGroup rootView =
                                mActivityTestRule.getActivity().findViewById(android.R.id.content);
                        rootView.removeView(nativeButton);
                    });
        }
    }

    /**
     * Test that when an element becomes disabled and DOM focus is reset to root, accessibility
     * focus is not moved to the root if an element was already accessibility focused.
     */
    @Test
    @SmallTest
    public void testDisabledElementDoesNotMoveAccessibilityFocusToRoot() throws Throwable {
        setupTestWithHTML(
                "<button id='btn' onclick='this.disabled = true;'>Click me</button>"
                        + "<p id='text'>Description</p>");

        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int btnVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "btn");

        Assert.assertNotNull(NODE_TIMEOUT_ERROR, createAccessibilityNodeInfo(rootVvid));
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, createAccessibilityNodeInfo(btnVvid));

        // Focus the button.
        focusNode(btnVvid);

        AccessibilityNodeInfoCompat btnNodeInfo = createAccessibilityNodeInfo(btnVvid);
        AccessibilityNodeInfoCompat rootNodeInfo = createAccessibilityNodeInfo(rootVvid);
        Assert.assertTrue(FOCUSING_ERROR, btnNodeInfo.isAccessibilityFocused());
        Assert.assertFalse(FOCUSING_ERROR, rootNodeInfo.isAccessibilityFocused());

        // Perform click action on the button, which disables the button and clears DOM focus.
        Assert.assertTrue(performActionOnUiThread(btnVvid, ACTION_CLICK, null, () -> true));

        // Verify that root does not gain accessibility focus and the button retains accessibility
        // focus.
        CriteriaHelper.pollUiThread(
                () -> {
                    AccessibilityNodeInfoCompat currentRoot = createAccessibilityNodeInfo(rootVvid);
                    return currentRoot != null && !currentRoot.isAccessibilityFocused();
                });

        btnNodeInfo = createAccessibilityNodeInfo(btnVvid);
        rootNodeInfo = createAccessibilityNodeInfo(rootVvid);
        Assert.assertFalse(FOCUSING_ERROR, rootNodeInfo.isAccessibilityFocused());
        Assert.assertTrue(FOCUSING_ERROR, btnNodeInfo.isAccessibilityFocused());
    }

    /**
     * Test that replacing the content of a child frame does not clear accessibility focus held by a
     * node outside of that frame. Android has no notion of child frames, so accessibility focus is
     * tracked per WebContents, and work done for a navigation of the root frame must not be
     * repeated for a child frame.
     */
    @Test
    @SmallTest
    public void testChildFrameContentReplacedWithAccessibilityFocusOutsideFrame() throws Throwable {
        setupTestWithHTML(
                """
                <p id='p1'>Paragraph 1</p>
                <iframe id='f1' srcdoc="<p id='p2'>Paragraph 2</p>"></iframe>
                """);

        int p1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p1");
        int p2Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "p2");

        // Focus a node outside of the child frame.
        focusNode(p1Vvid);
        Assert.assertTrue(FOCUSING_ERROR, isNodeAccessibilityFocused(p1Vvid));

        // Replace the content of the child frame, and wait until its previous content is removed
        // from the accessibility tree.
        JavaScriptUtils.executeJavaScriptAndWaitForResult(
                mActivityTestRule.getWebContents(),
                """
                var doc = document.getElementById('f1').contentDocument;
                doc.open();
                doc.write("<p id='p3'>Paragraph 3</p>");
                doc.close();
                """);
        CriteriaHelper.pollUiThread(
                () -> createAccessibilityNodeInfo(p2Vvid) == null,
                "Child frame content was not removed from the accessibility tree");

        // The focused node is outside of the child frame, so it keeps accessibility focus.
        Assert.assertTrue(FOCUSING_ERROR, isNodeAccessibilityFocused(p1Vvid));
    }

    /**
     * Test that when an element is removed from DOM and DOM focus is reset to root, accessibility
     * focus is moved to the root.
     */
    @Test
    @SmallTest
    public void testRemovedElementMovesAccessibilityFocusToRoot() throws Throwable {
        setupTestWithHTML(
                "<button id='btn' onclick='this.remove();'>Click to remove</button>"
                        + "<p id='text'>Description</p>");

        int rootVvid = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        int btnVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "btn");

        Assert.assertNotNull(NODE_TIMEOUT_ERROR, createAccessibilityNodeInfo(rootVvid));
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, createAccessibilityNodeInfo(btnVvid));

        // Focus the button.
        focusNode(btnVvid);

        AccessibilityNodeInfoCompat btnNodeInfo = createAccessibilityNodeInfo(btnVvid);
        AccessibilityNodeInfoCompat rootNodeInfo = createAccessibilityNodeInfo(rootVvid);
        Assert.assertTrue(FOCUSING_ERROR, btnNodeInfo.isAccessibilityFocused());
        Assert.assertFalse(FOCUSING_ERROR, rootNodeInfo.isAccessibilityFocused());

        // Perform click action on the button, which removes the button and clears DOM focus.
        Assert.assertTrue(performActionOnUiThread(btnVvid, ACTION_CLICK, null, () -> true));

        // Verify that root gains accessibility focus once the button is removed.
        CriteriaHelper.pollUiThread(
                () -> {
                    AccessibilityNodeInfoCompat currentRoot = createAccessibilityNodeInfo(rootVvid);
                    return currentRoot != null && currentRoot.isAccessibilityFocused();
                });

        rootNodeInfo = createAccessibilityNodeInfo(rootVvid);
        Assert.assertTrue(FOCUSING_ERROR, rootNodeInfo.isAccessibilityFocused());
    }

    /**
     * Test that when content height dynamically expands via JavaScript, the updated scroll
     * dimensions cause ACTION_SCROLL_FORWARD and ACTION_SCROLL_DOWN to be added to the
     * AccessibilityNodeInfo.
     */
    @Test
    @SmallTest
    public void testNodeInfo_Actions_DynamicScrollHeight() throws Throwable {
        setupTestWithHTML(
                """
                <div id="container" style="overflow: scroll; width: 200px; height: 50px;">
                  <div id="inner" style="height: 30px;">Initial Short Content</div>
                </div>
                """);

        int vvId = waitForNodeMatching(sViewIdResourceNameMatcher, "container");
        AccessibilityNodeInfoCompat nodeInfo = createAccessibilityNodeInfo(vvId);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo);
        Assert.assertFalse(nodeInfo.getActionList().contains(ACTION_SCROLL_FORWARD));
        Assert.assertFalse(nodeInfo.getActionList().contains(ACTION_SCROLL_DOWN));

        // Dynamically expand inner content height via JavaScript.
        JavaScriptUtils.executeJavaScriptAndWaitForResult(
                mActivityTestRule.getWebContents(),
                "document.getElementById('inner').style.height = '1000px';");

        // Verify that the container node's scroll actions are updated to include scroll forward and
        // down.
        CriteriaHelper.pollUiThread(
                () -> {
                    AccessibilityNodeInfoCompat updated = createAccessibilityNodeInfo(vvId);
                    return updated != null
                            && updated.getActionList().contains(ACTION_SCROLL_FORWARD)
                            && updated.getActionList().contains(ACTION_SCROLL_DOWN);
                },
                "Scroll forward action was not added after expanding content height");
    }

    @Test
    @SmallTest
    public void testFocusableContainerWithAriaLabelAndTextChildrenIsLeaf() throws Throwable {
        setupTestWithHTML(
                """
                <div id="ex1" tabindex="0" aria-label="Custom Graph Label">Default Text</div>
                <div id="ex2" tabindex="0">Only Tabindex Text</div>
                """);

        int ex1Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "ex1");
        int ex2Vvid = waitForNodeMatching(sViewIdResourceNameMatcher, "ex2");

        AccessibilityNodeInfoCompat ex1NodeInfo = createAccessibilityNodeInfo(ex1Vvid);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, ex1NodeInfo);
        Assert.assertEquals(
                "Focusable div with aria-label and only text children should have 0 children",
                0,
                ex1NodeInfo.getChildCount());

        AccessibilityNodeInfoCompat ex2NodeInfo = createAccessibilityNodeInfo(ex2Vvid);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, ex2NodeInfo);
        Assert.assertEquals(
                "Focusable div with only text children should have 0 children",
                0,
                ex2NodeInfo.getChildCount());
    }

    @Test
    @SmallTest
    public void testZoomUpdatesFocusBounds_withCacheEnabled() throws Throwable {
        setupTestWithHTML(
                "<div>"
                        + "<button id='button1'>Button 1</button>"
                        + "<button id='button2'>Button 2</button>"
                        + "<button id='button3'>Button 3</button>"
                        + "<button id='button4'>Button 4</button>"
                        + "</div>");

        int buttonVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "button1");
        performActionOnUiThread(buttonVvid, ACTION_ACCESSIBILITY_FOCUS, null);

        AccessibilityNodeInfoCompat initialNodeInfo = createAccessibilityNodeInfo(buttonVvid);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, initialNodeInfo);

        Rect initialBounds = new Rect();
        initialNodeInfo.getBoundsInScreen(initialBounds);

        clearInvocations(mActivityTestRule.getWebContentsAccessibility());

        // Simulate page zoom.
        ThreadUtils.runOnUiThreadBlocking(
                () -> HostZoomMap.setZoomLevel(mActivityTestRule.getWebContents(), 2.22));

        // When multiple elements change bounds at once (e.g. during page zoom), updates are batched
        // and the focused node is cleared from `mNodeInfoCache`.
        verify(
                        mActivityTestRule.getWebContentsAccessibility(),
                        timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL).atLeastOnce())
                .clearNodeInfoCacheForGivenId(eq(buttonVvid));

        // Wait for the bounds of the focused node to update.
        CriteriaHelper.pollUiThread(
                () -> {
                    AccessibilityNodeInfoCompat zoomedNodeInfo =
                            createAccessibilityNodeInfo(buttonVvid);
                    if (zoomedNodeInfo == null) return false;
                    Rect zoomedBounds = new Rect();
                    zoomedNodeInfo.getBoundsInScreen(zoomedBounds);
                    return !initialBounds.equals(zoomedBounds);
                },
                "Expected focus bounds to change after zoom.");
    }

    @Test
    @SmallTest
    public void testZoomUpdatesFocusBounds_withCacheDisabled() throws Throwable {
        setupTestWithHTML(
                "<div>"
                        + "<button id='button1'>Button 1</button>"
                        + "<button id='button2'>Button 2</button>"
                        + "<button id='button3'>Button 3</button>"
                        + "<button id='button4'>Button 4</button>"
                        + "</div>");

        doReturn(false)
                .when(mActivityTestRule.getWebContentsAccessibility())
                .isNodeInfoCacheEnabled();

        int buttonVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "button1");
        performActionOnUiThread(buttonVvid, ACTION_ACCESSIBILITY_FOCUS, null);

        AccessibilityNodeInfoCompat initialNodeInfo = createAccessibilityNodeInfo(buttonVvid);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, initialNodeInfo);

        Rect initialBounds = new Rect();
        initialNodeInfo.getBoundsInScreen(initialBounds);

        clearInvocations(mActivityTestRule.getWebContentsAccessibility());

        // Simulate page zoom.
        ThreadUtils.runOnUiThreadBlocking(
                () -> HostZoomMap.setZoomLevel(mActivityTestRule.getWebContents(), 2.22));

        CriteriaHelper.pollUiThread(
                () -> {
                    AccessibilityNodeInfoCompat zoomedNodeInfo =
                            createAccessibilityNodeInfo(buttonVvid);
                    if (zoomedNodeInfo == null) return false;
                    Rect zoomedBounds = new Rect();
                    zoomedNodeInfo.getBoundsInScreen(zoomedBounds);
                    return !initialBounds.equals(zoomedBounds);
                },
                "Expected focus bounds to change after zoom with cache disabled.");

        // When cache is disabled, clearNodeInfoCache() should not be called.
        verify(mActivityTestRule.getWebContentsAccessibility(), never()).clearNodeInfoCache();
    }

    @Test
    @SmallTest
    public void testZoomUpdatesFocusBounds_singleElement() throws Throwable {
        setupTestWithHTML("<button id='button'>Target Button</button>");

        int buttonVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "button");
        performActionOnUiThread(buttonVvid, ACTION_ACCESSIBILITY_FOCUS, null);

        AccessibilityNodeInfoCompat initialNodeInfo = createAccessibilityNodeInfo(buttonVvid);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, initialNodeInfo);

        Rect initialBounds = new Rect();
        initialNodeInfo.getBoundsInScreen(initialBounds);

        clearInvocations(mActivityTestRule.getWebContentsAccessibility());

        // Simulate page zoom.
        ThreadUtils.runOnUiThreadBlocking(
                () -> HostZoomMap.setZoomLevel(mActivityTestRule.getWebContents(), 2.22));

        // The focused node should be cleared from `mNodeInfoCache`.
        verify(
                        mActivityTestRule.getWebContentsAccessibility(),
                        timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL).atLeastOnce())
                .clearNodeInfoCacheForGivenId(eq(buttonVvid));

        // Wait for the bounds of the focused node to update.
        CriteriaHelper.pollUiThread(
                () -> {
                    AccessibilityNodeInfoCompat zoomedNodeInfo =
                            createAccessibilityNodeInfo(buttonVvid);
                    if (zoomedNodeInfo == null) return false;
                    Rect zoomedBounds = new Rect();
                    zoomedNodeInfo.getBoundsInScreen(zoomedBounds);
                    return !initialBounds.equals(zoomedBounds);
                },
                "Expected focus bounds to change after zoom.");
    }

    @Test
    @SmallTest
    public void testSendDelayedWindowContentChangedEvent_clearsCache() throws Throwable {
        setupTestWithHTML("<button id='button'>Target Button</button>");

        int buttonVvid = waitForNodeMatching(sViewIdResourceNameMatcher, "button");
        performActionOnUiThread(buttonVvid, ACTION_ACCESSIBILITY_FOCUS, null);

        AccessibilityNodeInfoCompat initialNodeInfo = createAccessibilityNodeInfo(buttonVvid);
        Assert.assertNotNull(NODE_TIMEOUT_ERROR, initialNodeInfo);

        clearInvocations(mActivityTestRule.getWebContentsAccessibility());

        // Call sendDelayedWindowContentChangedEvent directly on UI thread.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mActivityTestRule
                                .getWebContentsAccessibility()
                                .sendDelayedWindowContentChangedEvent());

        verify(
                        mActivityTestRule.getWebContentsAccessibility(),
                        timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL))
                .clearNodeInfoCache();
    }

    @Test
    @SmallTest
    public void testANIBuilder_movementGranularityForNodesWithVisibleText() throws Throwable {
        setupTestWithHTML(
                """
                <p id="paragraph">Hello world</p>
                <button id="visible_text_button">Submit</button>
                <input id="text_input" type="text" value="Typed text">
                """);

        int expectedTextGranularities =
                MOVEMENT_GRANULARITY_CHARACTER
                        | MOVEMENT_GRANULARITY_WORD
                        | MOVEMENT_GRANULARITY_LINE
                        | MOVEMENT_GRANULARITY_PARAGRAPH;

        // The AccessibilityNodeInfo of nodes with valid text content (visible text) should have:
        // (1) character, word, line, and paragraph movement granularities and (2)
        // NEXT/PREVIOUS_AT_MOVEMENT_GRANULARITY actions.
        String[] idsOfTextNodes = new String[] {"paragraph", "visible_text_button", "text_input"};
        for (String id : idsOfTextNodes) {
            int vvId = waitForNodeMatching(sViewIdResourceNameMatcher, id);
            AccessibilityNodeInfoCompat nodeInfo = createAccessibilityNodeInfo(vvId);
            Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo);
            Assert.assertEquals(
                    "Node '" + id + "' with visible text should have movement granularities.",
                    expectedTextGranularities,
                    nodeInfo.getMovementGranularities());
            Assert.assertTrue(
                    "Node '"
                            + id
                            + "' with visible text should have"
                            + " ACTION_NEXT_AT_MOVEMENT_GRANULARITY.",
                    nodeInfo.getActionList().contains(ACTION_NEXT_AT_MOVEMENT_GRANULARITY));
            Assert.assertTrue(
                    "Node '"
                            + id
                            + "' with visible text should have"
                            + " ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY.",
                    nodeInfo.getActionList().contains(ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY));
        }
    }

    @Test
    @SmallTest
    public void testANIBuilder_noMovementGranularityOnNodesWithoutVisibleText() throws Throwable {
        setupTestWithHTML(
                """
                <div id="empty_group" role="group"></div>
                <button id="aria_label_button" aria-label="Close"></button>
                <img id="alt_text_image" alt="Logo">
                <input id="checkbox_input" type="checkbox">
                """);

        // The AccessibilityNodeInfo of nodes without valid text content (visible text) should have:
        // (1) an empty bitmask of movement granularities and (2) no
        // NEXT/PREVIOUS_AT_MOVEMENT_GRANULARITY actions.
        String[] nodesWithoutTextIds =
                new String[] {
                    "empty_group", "aria_label_button", "alt_text_image", "checkbox_input"
                };
        for (String id : nodesWithoutTextIds) {
            int vvId = waitForNodeMatching(sViewIdResourceNameMatcher, id);
            AccessibilityNodeInfoCompat nodeInfo = createAccessibilityNodeInfo(vvId);
            Assert.assertNotNull(NODE_TIMEOUT_ERROR, nodeInfo);
            Assert.assertEquals(
                    "Node '"
                            + id
                            + "' without visible text should not have movement granularities.",
                    0,
                    nodeInfo.getMovementGranularities());
            Assert.assertFalse(
                    "Node '"
                            + id
                            + "' without visible text should not have"
                            + " ACTION_NEXT_AT_MOVEMENT_GRANULARITY.",
                    nodeInfo.getActionList().contains(ACTION_NEXT_AT_MOVEMENT_GRANULARITY));
            Assert.assertFalse(
                    "Node '"
                            + id
                            + "' without visible text should not have"
                            + " ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY.",
                    nodeInfo.getActionList().contains(ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY));
        }
    }

    private void waitForChildCount(int viewId, int expectedChildCount) {
        CriteriaHelper.pollUiThread(
                () -> {
                    AccessibilityNodeInfoCompat nodeInfo = createAccessibilityNodeInfo(viewId);
                    Criteria.checkThat(nodeInfo, Matchers.notNullValue());
                    Criteria.checkThat(nodeInfo.getChildCount(), Matchers.is(expectedChildCount));
                });
    }

    private void focusAccessibilityNode(int viewId) throws Throwable {
        Assert.assertTrue(
                PERFORM_ACTION_ERROR,
                performActionOnUiThread(viewId, ACTION_ACCESSIBILITY_FOCUS, null));
        CriteriaHelper.pollUiThreadLongTimeout(
                "Timed out waiting for node to acquire accessibility focus.",
                () -> {
                    AccessibilityNodeInfoCompat nodeInfo = createAccessibilityNodeInfo(viewId);
                    Criteria.checkThat(nodeInfo, Matchers.notNullValue());
                    Criteria.checkThat(nodeInfo.isAccessibilityFocused(), Matchers.is(true));
                });
    }

    private void scrollNodeOnScreenAndWaitForContainerTopOffscreen(
            int targetViewId, int containerViewId) throws Throwable {
        Assert.assertTrue(
                PERFORM_ACTION_ERROR,
                performActionOnUiThread(targetViewId, ACTION_SHOW_ON_SCREEN, null));
        CriteriaHelper.pollUiThreadLongTimeout(
                "Timed out waiting for container to scroll offscreen.",
                () -> {
                    AccessibilityNodeInfoCompat containerInfo =
                            createAccessibilityNodeInfo(containerViewId);
                    Criteria.checkThat(containerInfo, Matchers.notNullValue());
                    Criteria.checkThat(containerInfo.getExtras(), Matchers.notNullValue());
                    Criteria.checkThat(
                            containerInfo.getExtras().getInt(EXTRAS_KEY_UNCLIPPED_TOP),
                            Matchers.lessThan(0));
                });
    }

    /**
     * Test that hover events are only consumed by accessibility when touch exploration is enabled
     * and running services listen for TYPE_VIEW_HOVER_ENTER (when AccessibilityState is
     * initialized), while preserving hover consumption when AccessibilityState is not initialized.
     */
    @Test
    @SmallTest
    public void testOnHoverEvent_requiresTouchExplorationEnabled() throws Throwable {
        setupTestWithHTMLForBasicMode("<button id=\"button1\">Button 1</button>", true);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AccessibilityStateTestHelper.setIsInitializedForTesting(true);
                    AccessibilityStateTestHelper.setIsTouchExplorationEnabledForTesting(true);
                    AccessibilityStateTestHelper.setEventMaskForTesting(
                            AccessibilityEvent.TYPE_VIEW_HOVER_ENTER);
                    Assert.assertTrue(
                            "Hover enter should be consumed when touch exploration and"
                                    + " TYPE_VIEW_HOVER_ENTER are enabled.",
                            mActivityTestRule.mWcax.onHoverEvent(
                                    android.view.MotionEvent.ACTION_HOVER_ENTER));
                    Assert.assertTrue(
                            "Hover exit should be consumed when touch exploration and"
                                    + " TYPE_VIEW_HOVER_ENTER are enabled.",
                            mActivityTestRule.mWcax.onHoverEvent(
                                    android.view.MotionEvent.ACTION_HOVER_EXIT));

                    AccessibilityStateTestHelper.setIsTouchExplorationEnabledForTesting(false);
                    Assert.assertFalse(
                            "Hover events should not be consumed when touch exploration is"
                                    + " disabled.",
                            mActivityTestRule.mWcax.onHoverEvent(
                                    android.view.MotionEvent.ACTION_HOVER_ENTER));

                    AccessibilityStateTestHelper.setIsInitializedForTesting(false);
                    Assert.assertTrue(
                            "Hover events should still be consumed when AccessibilityState is not"
                                    + " initialized.",
                            mActivityTestRule.mWcax.onHoverEvent(
                                    android.view.MotionEvent.ACTION_HOVER_ENTER));

                    AccessibilityStateTestHelper.setIsInitializedForTesting(true);
                    AccessibilityStateTestHelper.setIsTouchExplorationEnabledForTesting(true);
                    AccessibilityStateTestHelper.setEventMaskForTesting(
                            AccessibilityEvent.TYPE_VIEW_CLICKED);
                    Assert.assertFalse(
                            "Hover events should not be consumed when TYPE_VIEW_HOVER_ENTER is"
                                    + " not relevant.",
                            mActivityTestRule.mWcax.onHoverEvent(
                                    android.view.MotionEvent.ACTION_HOVER_ENTER));
                });
    }
}
