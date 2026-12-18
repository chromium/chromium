// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyFloat;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.nullable;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;

import static org.chromium.ui.test.util.MockitoHelper.clearInvocations;

import android.app.Activity;
import android.content.ClipDescription;
import android.content.Context;
import android.content.pm.ApplicationInfo;
import android.graphics.Color;
import android.graphics.Paint.FontMetrics;
import android.graphics.Rect;
import android.graphics.Typeface;
import android.os.Build;
import android.os.Bundle;
import android.os.LocaleList;
import android.text.Editable;
import android.text.InputType;
import android.text.SpannableStringBuilder;
import android.text.Spanned;
import android.text.TextPaint;
import android.text.TextUtils;
import android.text.method.MetaKeyKeyListener;
import android.util.AttributeSet;
import android.util.TypedValue;
import android.view.DragEvent;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.LayoutInflater;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewStructure;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.widget.FrameLayout;
import android.widget.FrameLayout.LayoutParams;

import androidx.core.view.inputmethod.EditorInfoCompat;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TestName;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;
import org.robolectric.shadows.DragEventBuilder;
import org.robolectric.shadows.ShadowChoreographer;
import org.robolectric.shadows.ShadowLooper;
import org.robolectric.shadows.ShadowSystemClock;

import org.chromium.base.Callback;
import org.chromium.base.MathUtils;
import org.chromium.base.SysUtils;
import org.chromium.base.TimeUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.BuildConfig;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.omnibox.UrlBar.BoundsEllipsisSpan;
import org.chromium.chrome.browser.omnibox.UrlBar.EllipsisSpan;
import org.chromium.chrome.browser.omnibox.UrlBar.ScrollType;
import org.chromium.chrome.browser.omnibox.UrlBar.UrlBarDelegate;
import org.chromium.chrome.browser.omnibox.UrlBar.UrlBarTextContextMenuDelegate;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.components.omnibox.OmniboxFeatureList;
import org.chromium.components.omnibox.OmniboxUrlEmphasizer.UrlEmphasisColorSpan;
import org.chromium.components.omnibox.TextSelection;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.base.Clipboard;
import org.chromium.ui.base.MimeTypeUtils;
import org.chromium.ui.base.UiAndroidFeatures;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.util.KeyEventUtils;

import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/** Unit tests for {@link UrlBar}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(qualifiers = "w100dp-h50dp")
public class UrlBarUnitTest {
    private static final String IME_OPT_IN_SUFFIX = ".sendImeActionKeyDown";
    private static final String THIRD_PARTY_IME_COMMAND = "com.example.ime.IME_ACTION_KEY_DOWN";
    private static final String GBOARD_COMMAND =
            "com.google.android.inputmethod.latin.IME_ACTION_KEY_DOWN";

    // UrlBar has 4 px of padding on the left and right. Set this to url bar width + padding so
    // getVisibleMeasuredViewportWidth() returns 100. This ensures NUMBER_OF_VISIBLE_CHARACTERS
    // is accurate.
    private static final int URL_BAR_HORIZONTAL_PADDING = 8;
    private static final int VIEWPORT_WIDTH = 100;
    private static final int URL_BAR_WIDTH = VIEWPORT_WIDTH + URL_BAR_HORIZONTAL_PADDING;
    private static final int URL_BAR_HEIGHT = 50;
    // Wide enough to fit UrlBar.MAX_URL_LENGTH_FOR_MEASUREMENT (150) sampled chars while still
    // narrower than a full over-limit origin.
    private static final int WIDE_VIEWPORT_WIDTH = 3000;
    private static final int WIDE_URL_BAR_WIDTH = WIDE_VIEWPORT_WIDTH + URL_BAR_HORIZONTAL_PADDING;
    // UrlBar truncates the scroll position to whole pixels.
    private static final float SCROLL_ROUNDING_TOLERANCE_PX = 1f;
    private static final float FONT_HEIGHT_NOMINAL = 100f;
    private static final float FONT_HEIGHT_ACTUAL_TALL = 120f;
    private static final float FONT_HEIGHT_ACTUAL_SHORT = 80f;
    private static final float LINE_HEIGHT_ELEGANT_FACTOR = 1.6f;
    private static final float TOUCH_START_X = 5f;
    private static final float TOUCH_END_X = 40f;
    private static final float TOUCH_Y = 5f;

    // Screen width is set to 100px, with a default density of 1px per dp, and we estimate 5dp per
    // char, so there will be 20 visible characters.
    private static final int NUMBER_OF_VISIBLE_CHARACTERS = 20;

    // Separately declare a constant same as UrlBar.MIN_LENGTH_FOR_TRUNCATION so that one of these
    // tests will fail if it's accidentally changed.
    private static final int MIN_LENGTH_FOR_TRUNCATION = 100;

    private static final String SHORT_PATH = "/aaaa";
    private static final String LONG_PATH =
            "/" + TextUtils.join("", Collections.nCopies(MIN_LENGTH_FOR_TRUNCATION, "a"));
    private static final String SHORT_DOMAIN = "www.a.com";
    private static final String SHORT_SUBDOMAIN = "www.a.com.foo";
    // Unlike SHORT_DOMAIN, leaves room in the viewport for a few path characters.
    private static final String TINY_DOMAIN = "a.com";
    // A hostname that starts with a trusted-looking name and ends in the real registrable domain.
    private static final String SPOOF_DOMAIN = "accounts.google.com.evil.test";
    private static final String SPOOF_REGISTRABLE_DOMAIN = "evil.test";
    private static final String LONG_DOMAIN =
            "www."
                    + TextUtils.join("", Collections.nCopies(MIN_LENGTH_FOR_TRUNCATION, "a"))
                    + ".com";

    private static final int MAX_DISPLAYABLE_LENGTH = 4000;
    private static final int MAX_DISPLAYABLE_LENGTH_LOW_END = 1000;

    // SPOOF_DOMAIN padded so that the hostname alone exceeds MAX_DISPLAYABLE_LENGTH.
    private static final String SUPER_LONG_SPOOF_DOMAIN =
            "accounts.google.com."
                    + TextUtils.join("", Collections.nCopies(MAX_DISPLAYABLE_LENGTH, "a"))
                    + "."
                    + SPOOF_REGISTRABLE_DOMAIN;

    // Long enough that a middle length-limit ellipsis would cover the end of
    // SUPER_LONG_SPOOF_DOMAIN. The trailing Hebrew letter makes the URL contain RTL text.
    private static final String SUPER_LONG_RTL_PATH =
            "/" + TextUtils.join("", Collections.nCopies(MAX_DISPLAYABLE_LENGTH, "a")) + "\u05D0";

    private static final String SUPER_LONG_URL =
            "www.a.com/"
                    + TextUtils.join("", Collections.nCopies(MAX_DISPLAYABLE_LENGTH + 100, "a"));

    /** A supplementary-plane character, i.e. a surrogate pair rather than a single char. */
    private static final String GRINNING_FACE_EMOJI = "\uD83D\uDE00";

    private static class TestUrlBar extends UrlBarApi26 {
        TextPaint mCustomPaint;
        boolean mSuperOnKeyDownResult;
        boolean mRequestLayoutOnSetSelection;
        boolean mOverrideShowContextMenuResult;
        boolean mShowContextMenuResult;
        float mLastContextMenuX = Float.NaN;
        float mLastContextMenuY = Float.NaN;
        int mShowContextMenuCallCount;

        TestUrlBar(Context context, AttributeSet attrs) {
            super(context, attrs);
        }

        @Override
        public boolean showContextMenu(float x, float y) {
            mLastContextMenuX = x;
            mLastContextMenuY = y;
            mShowContextMenuCallCount++;
            if (mOverrideShowContextMenuResult) return mShowContextMenuResult;
            return super.showContextMenu(x, y);
        }

        @Override
        public TextPaint getPaint() {
            return mCustomPaint != null ? mCustomPaint : super.getPaint();
        }

        @Override
        public boolean super_onKeyDown(int keyCode, KeyEvent event) {
            return mSuperOnKeyDownResult;
        }

        @Override
        public void setSelection(int index) {
            super.setSelection(index);
            if (mRequestLayoutOnSetSelection) requestLayout();
        }
    }

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Rule public final TestName mTestName = new TestName();

    @Mock private UrlBarDelegate mUrlBarDelegate;
    @Mock private ViewStructure mViewStructure;
    @Mock private TextPaint mPaint;
    @Mock private Clipboard mClipboard;
    @Mock private UrlBarTextContextMenuDelegate mTextContextMenuDelegate;
    @Mock private View.OnKeyListener mViewOnKeyListener;
    @Mock private AutocompleteEditTextModelBase mAutocompleteEditTextModelBase;
    @Mock private Runnable mRunnable;
    @Mock private KeyboardVisibilityDelegate mKeyboardVisibilityDelegate;
    @Mock private Callback<Boolean> mTextWrappingCallback;
    @Mock private InputConnection mInputConnection;
    @Captor private ArgumentCaptor<SpannableStringBuilder> mHaveUrlCaptor;

    private ActivityController<Activity> mController;
    private Activity mActivity;
    private TestUrlBar mUrlBar;

    private final FontMetrics mFontMetrics = new FontMetrics();

    @Before
    public void setUp() {
        mController = Robolectric.buildActivity(Activity.class).setup();
        mActivity = mController.get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mActivity.getApplicationInfo().flags |= ApplicationInfo.FLAG_SUPPORTS_RTL;
        Clipboard.setInstanceForTesting(mClipboard);
        inflateAndSharedSetupUrlBar();
        setupUrlBarStubs();
    }

    private void inflateAndSharedSetupUrlBar() {
        FrameLayout layout = new FrameLayout(mActivity);
        mActivity.setContentView(layout);

        LayoutInflater inflater = LayoutInflater.from(mActivity).cloneInContext(mActivity);
        inflater.setFactory(
                (name, context, attrs) -> {
                    if (name.equals(UrlBarApi26.class.getName())) {
                        return new TestUrlBar(context, attrs);
                    }
                    return null;
                });
        mUrlBar =
                (TestUrlBar)
                        inflater.inflate(R.layout.url_bar, layout, /* attachToRoot= */ true)
                                .findViewById(R.id.url_bar);

        mUrlBar.setDelegate(mUrlBarDelegate);
        mUrlBar.setTextContextMenuDelegate(mTextContextMenuDelegate);
        mUrlBar.setSelected(true);
    }

    private void setupUrlBarStubs() {
        mUrlBar.mCustomPaint = mPaint;

        lenient()
                .doAnswer(invocation -> (int) ((float) invocation.getArguments()[6] / 5))
                .when(mPaint)
                .getOffsetForAdvance(
                        any(CharSequence.class),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        anyBoolean(),
                        anyFloat());
        lenient().doReturn(mFontMetrics).when(mPaint).getFontMetrics();
        lenient().doReturn(14f).when(mPaint).getTextSize();
        lenient()
                .doAnswer(invocation -> (float) ((String) invocation.getArgument(0)).length() * 10f)
                .when(mPaint)
                .measureText(any(String.class));
    }

    @After
    public void tearDown() {
        mController.close();
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
    }

    /** Force reset text layout. */
    private void resetTextLayout() {
        mUrlBar.nullLayouts();
        assertNull(mUrlBar.getLayout());
    }

    /**
     * Simulate measure() and layout() pass on the view. Ensures view size and text layout are
     * resolved.
     */
    private void measureAndLayoutUrlBarForSize(int width, int height) {
        // Measure and layout the Url bar.
        mUrlBar.setLayoutParams(new LayoutParams(width, height));
        RobolectricUtil.measureAndLayout(mUrlBar, width, height);

        // Confirmation check: new layout should be available.
        assertNotNull(mUrlBar.getLayout());
        assertFalse(mUrlBar.isLayoutRequested());
    }

    /** Resize the UrlBar to its default size for testing. */
    private void measureAndLayoutUrlBar() {
        measureAndLayoutUrlBarForSize(URL_BAR_WIDTH, URL_BAR_HEIGHT);
    }

    /** Measure, layout, and trigger the first draw callback of the UrlBar view. */
    private void measureLayoutAndTriggerFirstDraw() {
        measureAndLayoutUrlBar();
        ShadowChoreographer.setPaused(true);
        mUrlBar.getViewTreeObserver().dispatchOnPreDraw();
        ShadowSystemClock.advanceBy(ShadowChoreographer.getFrameDelay());
        ShadowLooper.idleMainLooper();
        ShadowChoreographer.setPaused(false);
    }

    /** Displays {@code url} in the unfocused, bounds-ellipsis-enabled state, then lays it out. */
    private void showUnfocusedUrlWithBoundsEllipsis(String url) {
        mUrlBar.mCustomPaint = null;
        mUrlBar.setBoundsEllipsisEnabled(true);
        mUrlBar.onFocusChanged(
                /* focused= */ false,
                /* direction= */ View.FOCUS_DOWN,
                /* previouslyFocusedRect= */ null);
        mUrlBar.setText(url);
        measureAndLayoutUrlBar();
    }

    /** Displays {@code url} with bounds ellipsis and scrolls it to {@code originEndIndex}. */
    private void showUnfocusedUrlScrolledToTld(String url, int originEndIndex) {
        showUnfocusedUrlWithBoundsEllipsis(url);
        mUrlBar.setScrollState(ScrollType.SCROLL_TO_TLD, originEndIndex, /* originChanged= */ true);
        measureAndLayoutUrlBar();
    }

    /** Displays {@code url} via setTextWithTruncation() followed by setScrollState(). */
    private void showUnfocusedUrlViaBinderPath(String url, int originEndIndex) {
        showUnfocusedUrlWithBoundsEllipsis(SHORT_DOMAIN);
        mUrlBar.setTextWithTruncation(url, ScrollType.SCROLL_TO_TLD, originEndIndex);
        mUrlBar.setScrollState(ScrollType.SCROLL_TO_TLD, originEndIndex, /* originChanged= */ true);
        measureAndLayoutUrlBar();
    }

    /** Returns the x position of {@code index} relative to the start of the visible viewport. */
    private float viewportXOf(int index) {
        return mUrlBar.getLayout().getPrimaryHorizontal(index) - mUrlBar.getScrollX();
    }

    /** Asserts disjoint middle origin length-limit and trailing bounds spans. */
    private void assertDisjointOriginAndBoundsSpans(int hostLength, int maxLength) {
        Editable text = mUrlBar.getText();
        int halfMax = maxLength / 2;
        assertEquals(halfMax, text.getSpanStart(EllipsisSpan.INSTANCE));
        assertEquals(hostLength - halfMax, text.getSpanEnd(EllipsisSpan.INSTANCE));
        assertEquals(hostLength, text.getSpanStart(BoundsEllipsisSpan.INSTANCE));
        assertEquals(text.length(), text.getSpanEnd(BoundsEllipsisSpan.INSTANCE));
    }

    private void verifySelectionState(
            String text,
            String inlineAutocomplete,
            String additionalText,
            int selectionStart,
            int selectionEnd,
            boolean expectedHasAutocomplete,
            String expectedTextWithoutAutocomplete,
            String expectedTextWithAutocomplete,
            String expectedAdditionalText) {
        mUrlBar.setText(text);
        mUrlBar.setSelection(text.length());
        try {
            Field modelField = AutocompleteEditText.class.getDeclaredField("mModel");
            modelField.setAccessible(true);
            AutocompleteEditTextModelBase model =
                    (AutocompleteEditTextModelBase) modelField.get(mUrlBar);
            if (model == null) {
                Method ensureModelMethod =
                        AutocompleteEditText.class.getDeclaredMethod("ensureModel");
                ensureModelMethod.setAccessible(true);
                ensureModelMethod.invoke(mUrlBar);
                model = (AutocompleteEditTextModelBase) modelField.get(mUrlBar);
            }
            model.onCreateInputConnection(mInputConnection);
        } catch (Exception e) {
            throw new RuntimeException(e);
        }
        mUrlBar.setAutocompleteText(text, inlineAutocomplete, additionalText, null);

        mUrlBar.setSelection(selectionStart, selectionEnd);
        mUrlBar.onSelectionChanged(selectionStart, selectionEnd);

        assertEquals("Has autocomplete", expectedHasAutocomplete, mUrlBar.hasAutocomplete());
        assertEquals(
                "Text w/o Autocomplete",
                expectedTextWithoutAutocomplete,
                mUrlBar.getTextWithoutAutocomplete());
        assertEquals(
                "Text w/ Autocomplete",
                expectedTextWithAutocomplete,
                mUrlBar.getTextWithAutocomplete());
        assertEquals(
                "Addition Text",
                expectedAdditionalText,
                mUrlBar.getAdditionalText() != null ? mUrlBar.getAdditionalText() : "");
    }

    private void focusUrlBar() {
        mUrlBar.setAllowFocus(true);
        mUrlBar.requestFocus();
    }

    private void setUpFocusedUrlBarWithText() {
        focusUrlBar();
        mUrlBar.setText(SHORT_DOMAIN);
        measureAndLayoutUrlBar();
        assertTrue(mUrlBar.isFocused());
    }

    /** Presses Shift through the key listener, which records it as meta state on the text. */
    private void pressShift() {
        mUrlBar.getKeyListener()
                .onKeyDown(
                        mUrlBar,
                        mUrlBar.getText(),
                        KeyEvent.KEYCODE_SHIFT_LEFT,
                        new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_SHIFT_LEFT));
        assertEquals(
                1,
                MetaKeyKeyListener.getMetaState(
                        mUrlBar.getText(), MetaKeyKeyListener.META_SHIFT_ON));
    }

    private static MotionEvent obtainTouchEvent(int action, float x) {
        return MotionEvent.obtain(
                /* downTime= */ 0, /* eventTime= */ 0, action, x, TOUCH_Y, /* metaState= */ 0);
    }

    private void setUpCursorVisible() {
        // Zero-sized views lose focus on layout.
        measureAndLayoutUrlBar();
        focusUrlBar();
        mController.windowFocusChanged(true);
        mUrlBar.setSelected(true);
        mUrlBar.setCursorVisible(true);
        assertTrue(mUrlBar.isCursorVisible());
    }

    @Test
    public void testAutofillStructureReceivesFullURL() {
        mUrlBar.setTextForAutofillServices("https://www.google.com");
        mUrlBar.setText("www.google.com");
        mUrlBar.onProvideAutofillStructure(mViewStructure, 0);

        verify(mViewStructure).setText(mHaveUrlCaptor.capture());
        assertEquals("https://www.google.com", mHaveUrlCaptor.getValue().toString());
    }

    @Test
    public void onCreateInputConnection_ensureNoAutocorrect() {
        mUrlBar.onFocusChanged(
                /* focused= */ true, /* direction= */ 0, /* previouslyFocusedRect= */ null);
        var info = new EditorInfo();
        mUrlBar.onCreateInputConnection(info);
        assertEquals(
                EditorInfo.TYPE_TEXT_VARIATION_URI,
                info.inputType & EditorInfo.TYPE_TEXT_VARIATION_URI);
        assertEquals(0, info.inputType & EditorInfo.TYPE_TEXT_FLAG_AUTO_CORRECT);
    }

    @Test
    public void onCreateInputConnection_disallowKeyboardLearningPassedToIme() {
        doReturn(true).when(mUrlBarDelegate).allowKeyboardLearning();

        mUrlBar.onFocusChanged(
                /* focused= */ true, /* direction= */ 0, /* previouslyFocusedRect= */ null);
        var info = new EditorInfo();
        mUrlBar.onCreateInputConnection(info);
        assertEquals(0, info.imeOptions & EditorInfoCompat.IME_FLAG_NO_PERSONALIZED_LEARNING);
    }

    @Test
    public void onCreateInputConnection_allowKeyboardLearningPassedToIme() {
        doReturn(false).when(mUrlBarDelegate).allowKeyboardLearning();

        mUrlBar.onFocusChanged(
                /* focused= */ true, /* direction= */ 0, /* previouslyFocusedRect= */ null);
        var info = new EditorInfo();
        mUrlBar.onCreateInputConnection(info);
        assertEquals(
                EditorInfoCompat.IME_FLAG_NO_PERSONALIZED_LEARNING,
                info.imeOptions & EditorInfoCompat.IME_FLAG_NO_PERSONALIZED_LEARNING);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_SEARCH_PREFETCH_ON_IME_ACTION_KEY_DOWN)
    public void onCreateInputConnection_imeActionKeyDownOptIn() {
        List<String> options = getPrivateImeOptions();
        // The opt-in is prefixed with the host app package, not with any IME package.
        assertTrue(options.contains(mUrlBar.getContext().getPackageName() + IME_OPT_IN_SUFFIX));
        // Existing options are preserved.
        assertTrue(options.contains("restrictDirectWritingArea=true"));
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_SEARCH_PREFETCH_ON_IME_ACTION_KEY_DOWN)
    public void onCreateInputConnection_imeActionKeyDownOptIn_usesEditorInfoPackageName() {
        var info = new EditorInfo();
        info.packageName = "com.example.host";
        createInputConnection(info);

        assertTrue(
                Arrays.asList(info.privateImeOptions.split(","))
                        .contains("com.example.host" + IME_OPT_IN_SUFFIX));
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_SEARCH_PREFETCH_ON_IME_ACTION_KEY_DOWN)
    public void onCreateInputConnection_imeActionKeyDownOptIn_featureDisabled() {
        for (String option : getPrivateImeOptions()) {
            assertFalse(option, option.endsWith(IME_OPT_IN_SUFFIX));
        }
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_SEARCH_PREFETCH_ON_IME_ACTION_KEY_DOWN)
    public void onPrivateIMECommand_imeActionKeyDown_anyImePackage() {
        long downTimeMs = TimeUtils.uptimeMillis();
        assertTrue(
                mUrlBar.onPrivateIMECommand(
                        THIRD_PARTY_IME_COMMAND, createDownTimeData(downTimeMs)));
        assertTrue(mUrlBar.onPrivateIMECommand(GBOARD_COMMAND, createDownTimeData(downTimeMs)));
        verify(mUrlBarDelegate, times(2)).onImeActionKeyDown(downTimeMs);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_SEARCH_PREFETCH_ON_IME_ACTION_KEY_DOWN)
    public void performPrivateCommand_imeActionKeyDown_reachesDelegate() {
        InputConnection connection = createInputConnection(new EditorInfo());
        long downTimeMs = TimeUtils.uptimeMillis();

        assertTrue(
                connection.performPrivateCommand(
                        THIRD_PARTY_IME_COMMAND, createDownTimeData(downTimeMs)));
        verify(mUrlBarDelegate).onImeActionKeyDown(downTimeMs);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_SEARCH_PREFETCH_ON_IME_ACTION_KEY_DOWN)
    public void onPrivateIMECommand_imeActionKeyDown_missingDownTime() {
        assertTrue(mUrlBar.onPrivateIMECommand(THIRD_PARTY_IME_COMMAND, null));
        verify(mUrlBarDelegate).onImeActionKeyDown(null);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_SEARCH_PREFETCH_ON_IME_ACTION_KEY_DOWN)
    public void onPrivateIMECommand_otherCommands() {
        Bundle data = createDownTimeData(TimeUtils.uptimeMillis());
        assertFalse(mUrlBar.onPrivateIMECommand("com.example.ime.OTHER_COMMAND", data));
        assertFalse(mUrlBar.onPrivateIMECommand("IME_ACTION_KEY_DOWN", data));
        assertFalse(mUrlBar.onPrivateIMECommand(".IME_ACTION_KEY_DOWN", data));
        assertFalse(mUrlBar.onPrivateIMECommand(null, data));
        verify(mUrlBarDelegate, never()).onImeActionKeyDown(nullable(Long.class));
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_SEARCH_PREFETCH_ON_IME_ACTION_KEY_DOWN)
    public void onPrivateIMECommand_imeActionKeyDown_featureDisabled() {
        assertFalse(
                mUrlBar.onPrivateIMECommand(
                        THIRD_PARTY_IME_COMMAND, createDownTimeData(TimeUtils.uptimeMillis())));
        verify(mUrlBarDelegate, never()).onImeActionKeyDown(nullable(Long.class));
    }

    @Test
    public void onCreateInputConnection_setDefaultsWhenDelegateNotPresent() {
        mUrlBar.setDelegate(null);

        mUrlBar.onFocusChanged(
                /* focused= */ true, /* direction= */ 0, /* previouslyFocusedRect= */ null);
        var info = new EditorInfo();
        mUrlBar.onCreateInputConnection(info);

        assertEquals(
                EditorInfoCompat.IME_FLAG_NO_PERSONALIZED_LEARNING,
                info.imeOptions & EditorInfoCompat.IME_FLAG_NO_PERSONALIZED_LEARNING);
        assertEquals(
                EditorInfo.TYPE_TEXT_VARIATION_URI,
                info.inputType & EditorInfo.TYPE_TEXT_VARIATION_URI);
        assertEquals(0, info.inputType & EditorInfo.TYPE_TEXT_FLAG_AUTO_CORRECT);
    }

    @Test
    public void urlBar_editorSetupPermitsWordSelection() {
        // This test verifies whether the Omnibox is set up so that it permits word selection. See:
        // https://cs.android.com/search?q=function:Editor.needsToSelectAllToSelectWordOrParagraph

        int klass = mUrlBar.getInputType() & InputType.TYPE_MASK_CLASS;
        int variation = mUrlBar.getInputType() & InputType.TYPE_MASK_VARIATION;
        int flags = mUrlBar.getInputType() & InputType.TYPE_MASK_FLAGS;
        assertEquals(InputType.TYPE_CLASS_TEXT, klass);
        assertEquals(InputType.TYPE_TEXT_VARIATION_NORMAL, variation);
        assertEquals(InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS, flags);
    }

    @Test
    public void testTruncation_LongUrl() {
        measureAndLayoutUrlBar();
        String url = SHORT_DOMAIN + LONG_PATH;
        mUrlBar.setTextWithTruncation(url, ScrollType.SCROLL_TO_TLD, SHORT_DOMAIN.length());
        Editable text = mUrlBar.getText();
        assertEquals(url, text.toString());
        BoundsEllipsisSpan[] spans = text.getSpans(0, text.length(), BoundsEllipsisSpan.class);
        assertEquals(1, spans.length);
        assertEquals(NUMBER_OF_VISIBLE_CHARACTERS, text.getSpanStart(spans[0]));
    }

    @Test
    public void testTruncation_LongUrlAfterOverLengthUrl() {
        measureAndLayoutUrlBar();
        mUrlBar.setText(SUPER_LONG_URL);

        String url = SHORT_DOMAIN + LONG_PATH;
        mUrlBar.setTextWithTruncation(url, ScrollType.SCROLL_TO_TLD, SHORT_DOMAIN.length());

        Editable text = mUrlBar.getText();
        assertEquals(NUMBER_OF_VISIBLE_CHARACTERS, text.getSpanStart(BoundsEllipsisSpan.INSTANCE));
    }

    @Test
    public void testTruncation_ShortUrl() {
        // Test with a url one character shorter than the minimum length for truncation so that this
        // test fails when the UrlBar.MIN_LENGTH_FOR_TRUCATION_V2 is changed to something smaller.
        String url = SHORT_DOMAIN + LONG_PATH;
        url = url.substring(0, 99);
        mUrlBar.setTextWithTruncation(url, ScrollType.SCROLL_TO_TLD, SHORT_DOMAIN.length());
        Editable text = mUrlBar.getText();
        assertEquals(url, text.toString());
        BoundsEllipsisSpan[] spans = text.getSpans(0, text.length(), BoundsEllipsisSpan.class);
        assertEquals(0, spans.length);
    }

    @Test
    public void testTruncation_LongTld_ScrollToTld() {
        measureAndLayoutUrlBar();
        String url = LONG_DOMAIN + SHORT_PATH;
        mUrlBar.setTextWithTruncation(url, ScrollType.SCROLL_TO_TLD, LONG_DOMAIN.length());
        Editable text = mUrlBar.getText();
        assertEquals(url, text.toString());
        BoundsEllipsisSpan[] spans = text.getSpans(0, text.length(), BoundsEllipsisSpan.class);
        assertEquals(1, spans.length);
        assertEquals(LONG_DOMAIN.length(), text.getSpanStart(spans[0]));
    }

    @Test
    public void testTruncation_LongTld_ScrollToBeginning() {
        measureAndLayoutUrlBar();
        String url = SHORT_DOMAIN + LONG_PATH;
        mUrlBar.setTextWithTruncation(url, ScrollType.SCROLL_TO_BEGINNING, 0);
        Editable text = mUrlBar.getText();
        assertEquals(url, text.toString());
        BoundsEllipsisSpan[] spans = text.getSpans(0, text.length(), BoundsEllipsisSpan.class);
        assertEquals(1, spans.length);
        assertEquals(NUMBER_OF_VISIBLE_CHARACTERS, text.getSpanStart(spans[0]));
    }

    @Test
    public void testTruncation_NoTruncationForWrapContent() {
        measureAndLayoutUrlBar();
        LayoutParams previousLayoutParams = (LayoutParams) mUrlBar.getLayoutParams();
        LayoutParams params =
                new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.MATCH_PARENT);
        mUrlBar.setLayoutParams(params);

        mUrlBar.setTextWithTruncation(LONG_DOMAIN, ScrollType.SCROLL_TO_BEGINNING, 0);
        Editable text = mUrlBar.getText();
        assertEquals(LONG_DOMAIN, text.toString());
        BoundsEllipsisSpan[] spans = text.getSpans(0, text.length(), BoundsEllipsisSpan.class);
        assertEquals(0, spans.length);

        mUrlBar.setLayoutParams(previousLayoutParams);
    }

    @Test
    public void testTruncation_RtlUrl() {
        measureAndLayoutUrlBar();
        String rtlUrl = SHORT_DOMAIN + SUPER_LONG_RTL_PATH;
        mUrlBar.setTextWithTruncation(rtlUrl, ScrollType.SCROLL_TO_TLD, SHORT_DOMAIN.length());
        Editable text = mUrlBar.getText();
        assertEquals(rtlUrl, text.toString());
        assertEquals(0, text.getSpans(0, text.length(), BoundsEllipsisSpan.class).length);
    }

    @Test
    public void testTruncation_NullLayoutParams() {
        TestUrlBar detachedUrlBar = new TestUrlBar(mActivity, null);
        assertNull(detachedUrlBar.getLayoutParams());

        String url = SHORT_DOMAIN + LONG_PATH;
        detachedUrlBar.setTextWithTruncation(url, ScrollType.SCROLL_TO_TLD, SHORT_DOMAIN.length());

        Editable text = detachedUrlBar.getText();
        assertEquals(url, text.toString());
        BoundsEllipsisSpan[] spans = text.getSpans(0, text.length(), BoundsEllipsisSpan.class);
        assertEquals(0, spans.length);
    }

    @Test
    public void performClick_emitsTouchEvents() {
        mUrlBar.performClick();
        verify(mUrlBarDelegate).onFocusByTouch();
        // No subsequent events.
        mUrlBar.performClick();
        verifyNoMoreInteractions(mUrlBarDelegate);

        // Simulate focus lost, then applied programmatically.
        // This will reset the internal state, and then enable alternative event.
        mUrlBar.onFocusChanged(
                /* focused= */ false, /* direction= */ 0, /* previouslyFocusedRect= */ null);
        mUrlBar.onFocusChanged(
                /* focused= */ true, /* direction= */ 0, /* previouslyFocusedRect= */ null);

        mUrlBar.performClick();
        verify(mUrlBarDelegate).onTouchAfterFocus();
        // No subsequent events.
        mUrlBar.performClick();
        verifyNoMoreInteractions(mUrlBarDelegate);
    }

    @Test
    public void onTouchEvent_touchDownEmitsOnUrlBarTouchDown() {
        mUrlBar.onFocusChanged(
                /* focused= */ true,
                /* direction= */ View.FOCUS_DOWN,
                /* previouslyFocusedRect= */ null);
        mUrlBar.onTouchEvent(
                MotionEvent.obtain(
                        /* downTime= */ 0,
                        /* eventTime= */ 0,
                        MotionEvent.ACTION_DOWN,
                        /* x= */ 0,
                        /* y= */ 0,
                        /* metaState= */ 0));
        verify(mUrlBarDelegate).onUrlBarTouchDown();
        verify(mUrlBarDelegate, never()).onTouchAfterFocus();
    }

    @Test
    public void onTouchEvent_touchUpEmitsTouchEvents() {
        mUrlBar.onTouchEvent(
                MotionEvent.obtain(
                        /* downTime= */ 0,
                        /* eventTime= */ 0,
                        MotionEvent.ACTION_UP,
                        /* x= */ 0,
                        /* y= */ 0,
                        /* metaState= */ 0));
        verify(mUrlBarDelegate).onFocusByTouch();
        // No subsequent events.
        mUrlBar.onTouchEvent(
                MotionEvent.obtain(
                        /* downTime= */ 0,
                        /* eventTime= */ 0,
                        MotionEvent.ACTION_UP,
                        /* x= */ 0,
                        /* y= */ 0,
                        /* metaState= */ 0));
        verifyNoMoreInteractions(mUrlBarDelegate);

        // Simulate focus lost, then applied programmatically.
        // This will reset the internal state, and then enable alternative event.
        mUrlBar.onFocusChanged(
                /* focused= */ false, /* direction= */ 0, /* previouslyFocusedRect= */ null);
        mUrlBar.onFocusChanged(
                /* focused= */ true, /* direction= */ 0, /* previouslyFocusedRect= */ null);

        mUrlBar.onTouchEvent(
                MotionEvent.obtain(
                        /* downTime= */ 0,
                        /* eventTime= */ 0,
                        MotionEvent.ACTION_UP,
                        /* x= */ 0,
                        /* y= */ 0,
                        /* metaState= */ 0));
        verify(mUrlBarDelegate).onTouchAfterFocus();
        // No subsequent events.
        mUrlBar.onTouchEvent(
                MotionEvent.obtain(
                        /* downTime= */ 0,
                        /* eventTime= */ 0,
                        MotionEvent.ACTION_UP,
                        /* x= */ 0,
                        /* y= */ 0,
                        /* metaState= */ 0));
        verifyNoMoreInteractions(mUrlBarDelegate);
    }

    @Test
    public void onTouchEvent_longPressDoesNotEmitClickEvents() {
        mUrlBar.setOnLongClickListener(v -> true);

        // Start gesture
        mUrlBar.onTouchEvent(
                MotionEvent.obtain(
                        /* downTime= */ 0,
                        /* eventTime= */ 0,
                        MotionEvent.ACTION_DOWN,
                        /* x= */ 0,
                        /* y= */ 0,
                        /* metaState= */ 0));

        // Trigger long click
        mUrlBar.performLongClick();

        // End gesture
        mUrlBar.onTouchEvent(
                MotionEvent.obtain(
                        /* downTime= */ 0,
                        /* eventTime= */ 0,
                        MotionEvent.ACTION_UP,
                        /* x= */ 0,
                        /* y= */ 0,
                        /* metaState= */ 0));

        // Verify click event was suppressed (delegate not notified)
        verify(mUrlBarDelegate, never()).onFocusByTouch();
    }

    @Test
    public void onTouchEvent_longPressFollowedByClickEmitsClickEvents() {
        mUrlBar.setOnLongClickListener(v -> true);

        // 1. Perform long-press gesture
        mUrlBar.onTouchEvent(
                MotionEvent.obtain(
                        /* downTime= */ 0,
                        /* eventTime= */ 0,
                        MotionEvent.ACTION_DOWN,
                        /* x= */ 0,
                        /* y= */ 0,
                        /* metaState= */ 0));
        mUrlBar.performLongClick();
        mUrlBar.onTouchEvent(
                MotionEvent.obtain(
                        /* downTime= */ 0,
                        /* eventTime= */ 0,
                        MotionEvent.ACTION_UP,
                        /* x= */ 0,
                        /* y= */ 0,
                        /* metaState= */ 0));
        verify(mUrlBarDelegate, never()).onFocusByTouch();

        // 2. Perform subsequent normal click gesture
        mUrlBar.onTouchEvent(
                MotionEvent.obtain(
                        /* downTime= */ 0,
                        /* eventTime= */ 0,
                        MotionEvent.ACTION_DOWN,
                        /* x= */ 0,
                        /* y= */ 0,
                        /* metaState= */ 0));
        mUrlBar.onTouchEvent(
                MotionEvent.obtain(
                        /* downTime= */ 0,
                        /* eventTime= */ 0,
                        MotionEvent.ACTION_UP,
                        /* x= */ 0,
                        /* y= */ 0,
                        /* metaState= */ 0));

        // Verify subsequent click is processed normally
        verify(mUrlBarDelegate).onFocusByTouch();
    }

    /**
     * Mouse and touchpad requires special handling for clicks. If we don't gain focus, we
     * explicitly fire focus for these input types.
     */
    @Test
    public void onTouchEvent_ensureTouchpadFocusFired() {
        List<Integer> sources =
                List.of(
                        InputDevice.SOURCE_MOUSE,
                        InputDevice.SOURCE_TOUCHPAD,
                        InputDevice.SOURCE_TOUCHSCREEN);

        for (var source : sources) {
            // 1. Fire a touchpad event
            MotionEvent evt =
                    MotionEvent.obtain(
                            /* downTime= */ 0,
                            /* eventTime= */ 0,
                            MotionEvent.ACTION_UP,
                            /* x= */ 0,
                            /* y= */ 0,
                            /* metaState= */ 0);
            evt.setSource(source);
            mUrlBar.onTouchEvent(evt);
            mUrlBar.onTouchEvent(evt);

            // 2. Confirm only one focus event emitted.
            verify(mUrlBarDelegate).onFocusByTouch();
            clearInvocations(mUrlBarDelegate);
            mUrlBar.onFocusChanged(
                    /* focused= */ false, /* direction= */ 0, /* previouslyFocusedRect= */ null);

            // 3. Verify focus event is re-emitted after focus was lost.
            mUrlBar.onTouchEvent(evt);
            verify(mUrlBarDelegate).onFocusByTouch();
            clearInvocations(mUrlBarDelegate);
            mUrlBar.onFocusChanged(
                    /* focused= */ false, /* direction= */ 0, /* previouslyFocusedRect= */ null);
        }
    }

    @Test
    public void onTouchEvent_ensureTouchpadFocusFiredSkipped() {
        focusUrlBar();
        clearInvocations(mUrlBarDelegate);

        // 1. Fire a touchpad event
        MotionEvent evt =
                MotionEvent.obtain(
                        /* downTime= */ 0,
                        /* eventTime= */ 0,
                        MotionEvent.ACTION_UP,
                        /* x= */ 0,
                        /* y= */ 0,
                        /* metaState= */ 0);
        evt.setSource(InputDevice.SOURCE_TOUCHPAD);
        mUrlBar.onTouchEvent(evt);

        // 2. Fire a mouse event
        evt.setSource(InputDevice.SOURCE_MOUSE);
        mUrlBar.onTouchEvent(evt);

        // 3. Fire a touchscreen event
        evt.setSource(InputDevice.SOURCE_TOUCHSCREEN);
        mUrlBar.onTouchEvent(evt);

        // Since we already have focus, expect zero explicit requests to gain focus.
        verify(mUrlBarDelegate, never()).onFocusByTouch();
    }

    @Test
    public void onTouchEvent_rightClickFocusesAndSelectsAll() {
        mUrlBar.setAllowFocus(true);
        MotionEvent evt =
                MotionEvent.obtain(
                        /* downTime= */ 0,
                        /* eventTime= */ 0,
                        MotionEvent.ACTION_DOWN,
                        /* x= */ 0,
                        /* y= */ 0,
                        /* metaState= */ 0);
        evt.setButtonState(MotionEvent.BUTTON_SECONDARY);

        mUrlBar.onTouchEvent(evt);

        verify(mUrlBarDelegate).onFocusByTouch();
        assertTrue(mUrlBar.isFocused());
    }

    @Test
    public void onTouchEvent_shiftPressedMidGestureDoesNotCrash() {
        setUpFocusedUrlBarWithText();

        mUrlBar.onTouchEvent(obtainTouchEvent(MotionEvent.ACTION_DOWN, TOUCH_START_X));
        pressShift();
        mUrlBar.onTouchEvent(obtainTouchEvent(MotionEvent.ACTION_UP, TOUCH_END_X));

        assertEquals(
                0,
                MetaKeyKeyListener.getMetaState(
                        mUrlBar.getText(), MetaKeyKeyListener.META_SHIFT_ON));
    }

    @Test
    public void onTouchEvent_shiftPressedMidDragDoesNotCrash() {
        setUpFocusedUrlBarWithText();

        mUrlBar.onTouchEvent(obtainTouchEvent(MotionEvent.ACTION_DOWN, TOUCH_START_X));
        pressShift();
        mUrlBar.onTouchEvent(obtainTouchEvent(MotionEvent.ACTION_MOVE, TOUCH_END_X));
        mUrlBar.onTouchEvent(obtainTouchEvent(MotionEvent.ACTION_UP, TOUCH_END_X));

        assertEquals(
                0,
                MetaKeyKeyListener.getMetaState(
                        mUrlBar.getText(), MetaKeyKeyListener.META_SHIFT_ON));
    }

    @Test
    public void performClick_emittedOnlyOnce() {
        mUrlBar.performClick();
        verify(mUrlBarDelegate).onFocusByTouch();

        clearInvocations(mUrlBarDelegate);

        mUrlBar.performClick();
        verifyNoMoreInteractions(mUrlBarDelegate);

        // Simulate focus lost. This should re-set recorded state and permit the UrlBar to emit
        // focus events once more.
        mUrlBar.onFocusChanged(
                /* focused= */ false, /* direction= */ 0, /* previouslyFocusedRect= */ null);

        mUrlBar.performClick();
        verify(mUrlBarDelegate).onFocusByTouch();
    }

    @Test
    public void performClick_safeWithNoDelegate() {
        mUrlBar.setDelegate(null);
        mUrlBar.performClick();
    }

    @Test
    public void testTruncation_NoTruncationWhileFocused() {
        mUrlBar.onFocusChanged(
                /* focused= */ true, /* direction= */ 0, /* previouslyFocusedRect= */ null);

        mUrlBar.setTextWithTruncation(LONG_DOMAIN, ScrollType.SCROLL_TO_BEGINNING, 0);
        String text = mUrlBar.getText().toString();
        assertEquals(LONG_DOMAIN, text);

        mUrlBar.onFocusChanged(
                /* focused= */ false, /* direction= */ 0, /* previouslyFocusedRect= */ null);
    }

    @Test
    public void
            scrollToBeginning_fallBackToDefaultWhenLayoutUnavailable_ltrLayout_noText_ltrHint() {
        // Explicitly invalidate text layouts. This could happen for a number of reasons.
        // This is also the implicit default value until text is measured, but don't rely on this.
        mUrlBar.setLayoutDirection(View.LAYOUT_DIRECTION_LTR);
        mUrlBar.setHint("hint text");
        mUrlBar.setScrollX(42);
        resetTextLayout();

        // As long as layouts are not available, no action should be taken.
        // This is typically the case when the text view or content is manipulated in some way and
        // has not yet completed the full measure/layout cycle.
        mUrlBar.scrollDisplayText(ScrollType.SCROLL_TO_BEGINNING, /* originChanged= */ false);
        assertEquals(42, mUrlBar.getScrollX());
        assertTrue(mUrlBar.hasPendingDisplayTextScrollForTesting());

        // LTR layout always scrolls to 0, because that's the natural origin of LTR text.
        measureAndLayoutUrlBar();
        assertEquals(0, mUrlBar.getScrollX());
        assertFalse(mUrlBar.hasPendingDisplayTextScrollForTesting());

        // Simulate request to update scroll type with no changes of scroll type, text, or view
        // size. This should avoid recalculations and simply re-set the scroll position.
        mUrlBar.setVisibleTextPrefixHintForTesting("");
        mUrlBar.setScrollX(42);
        mUrlBar.scrollDisplayText(ScrollType.SCROLL_TO_BEGINNING, /* originChanged= */ false);
        assertEquals("", mUrlBar.getVisibleTextPrefixHint());
        assertEquals(0, mUrlBar.getScrollX());
    }

    @Test
    public void
            scrollToBeginning_fallBackToDefaultWhenLayoutUnavailable_rtlLayout_noText_ltrHint() {
        // Explicitly invalidate text layouts. This could happen for a number of reasons.
        // This is also the implicit default value until text is measured, but don't rely on this.
        mUrlBar.setLayoutDirection(View.LAYOUT_DIRECTION_RTL);
        mUrlBar.setHint("hint text");
        mUrlBar.setScrollX(0);
        resetTextLayout();

        // As long as layouts are not available, no action should be taken.
        // This is typically the case when the text view or content is manipulated in some way and
        // has not yet completed the full measure/layout cycle.
        mUrlBar.scrollDisplayText(ScrollType.SCROLL_TO_BEGINNING, /* originChanged= */ false);
        assertEquals(0, mUrlBar.getScrollX());
        assertTrue(mUrlBar.hasPendingDisplayTextScrollForTesting());

        // RTL layout always positions hint text at the view start (right edge), even if the hint
        // text is LTR, because fixupTextDirection() sets TEXT_ALIGNMENT_VIEW_START when empty.
        measureAndLayoutUrlBar();
        int expectedScrollX =
                (int) mUrlBar.getLayout().getPrimaryHorizontal(0)
                        - (URL_BAR_WIDTH - mUrlBar.getPaddingLeft() - mUrlBar.getPaddingRight());
        assertNotEquals(0, expectedScrollX);
        assertEquals(expectedScrollX, mUrlBar.getScrollX());
        assertFalse(mUrlBar.hasPendingDisplayTextScrollForTesting());

        // Simulate request to update scroll type with no changes of scroll type, text, or view
        // size. This should avoid recalculations and simply re-set the scroll position.
        mUrlBar.setVisibleTextPrefixHintForTesting("");
        mUrlBar.setScrollX(0);
        mUrlBar.scrollDisplayText(ScrollType.SCROLL_TO_BEGINNING, /* originChanged= */ false);
        assertEquals("", mUrlBar.getVisibleTextPrefixHint());
        assertEquals(expectedScrollX, mUrlBar.getScrollX());
    }

    @Test
    public void
            scrollToBeginning_fallBackToDefaultWhenLayoutUnavailable_ltrLayout_noText_rtlHint() {
        // Explicitly invalidate text layouts. This could happen for a number of reasons.
        // This is also the implicit default value until text is measured, but don't rely on this.
        mUrlBar.setLayoutDirection(View.LAYOUT_DIRECTION_LTR);
        mUrlBar.setHint("טקסט רמז");
        mUrlBar.setScrollX(42);
        resetTextLayout();

        // As long as layouts are not available, no action should be taken.
        // This is typically the case when the text view or content is manipulated in some way and
        // has not yet completed the full measure/layout cycle.
        mUrlBar.scrollDisplayText(ScrollType.SCROLL_TO_BEGINNING, /* originChanged= */ false);
        assertEquals(42, mUrlBar.getScrollX());
        assertTrue(mUrlBar.hasPendingDisplayTextScrollForTesting());

        // LTR layout always scrolls to 0, even if the hint text is RTL. View hierarchy dictates the
        // layout direction.
        measureAndLayoutUrlBar();
        assertEquals(0, mUrlBar.getScrollX());
        assertFalse(mUrlBar.hasPendingDisplayTextScrollForTesting());

        // Simulate request to update scroll type with no changes of scroll type, text, or view
        // size. This should avoid recalculations and simply re-set the scroll position.
        mUrlBar.setVisibleTextPrefixHintForTesting("");
        mUrlBar.setScrollX(42);
        mUrlBar.scrollDisplayText(ScrollType.SCROLL_TO_BEGINNING, /* originChanged= */ false);
        assertEquals("", mUrlBar.getVisibleTextPrefixHint());
        assertEquals(0, mUrlBar.getScrollX());
    }

    @Test
    public void
            scrollToBeginning_fallBackToDefaultWhenLayoutUnavailable_rtlLayout_noText_rtlHint() {
        // Explicitly invalidate text layouts. This could happen for a number of reasons.
        // This is also the implicit default value until text is measured, but don't rely on this.
        mUrlBar.setLayoutDirection(View.LAYOUT_DIRECTION_RTL);
        mUrlBar.setHint("טקסט רמז");
        mUrlBar.setScrollX(0);
        resetTextLayout();

        // As long as layouts are not available, no action should be taken.
        // This is typically the case when the text view or content is manipulated in some way and
        // has not yet completed the full measure/layout cycle.
        mUrlBar.scrollDisplayText(ScrollType.SCROLL_TO_BEGINNING, /* originChanged= */ false);
        assertEquals(0, mUrlBar.getScrollX());
        assertTrue(mUrlBar.hasPendingDisplayTextScrollForTesting());

        // RTL layout should position RTL text at an appropriate offset relative to view end,
        // accounting for horizontal padding.
        measureAndLayoutUrlBar();
        int expectedScrollX =
                (int) mUrlBar.getLayout().getPrimaryHorizontal(0)
                        - (URL_BAR_WIDTH - mUrlBar.getPaddingLeft() - mUrlBar.getPaddingRight());
        assertNotEquals(0, expectedScrollX);
        assertEquals(expectedScrollX, mUrlBar.getScrollX());
        assertFalse(mUrlBar.hasPendingDisplayTextScrollForTesting());

        // Simulate request to update scroll type with no changes of scroll type, text, or view
        // size. This should avoid recalculations and simply re-set the scroll position.
        mUrlBar.setVisibleTextPrefixHintForTesting("");
        mUrlBar.setScrollX(0);
        mUrlBar.scrollDisplayText(ScrollType.SCROLL_TO_BEGINNING, /* originChanged= */ false);
        assertEquals("", mUrlBar.getVisibleTextPrefixHint());
        assertEquals(expectedScrollX, mUrlBar.getScrollX());
    }

    @Test
    public void onFocusChanged_unfocusRestoresRtlHintScrollAfterExpandedFocus() {
        mUrlBar.setLayoutDirection(View.LAYOUT_DIRECTION_RTL);
        mUrlBar.setHint("ابحث في Google أو اكتب عنوان URL");
        mUrlBar.scrollDisplayText(ScrollType.SCROLL_TO_BEGINNING, /* originChanged= */ false);
        measureAndLayoutUrlBar();

        int expectedScrollX =
                (int) mUrlBar.getLayout().getPrimaryHorizontal(0)
                        - (URL_BAR_WIDTH - mUrlBar.getPaddingLeft() - mUrlBar.getPaddingRight());
        assertNotEquals(0, expectedScrollX);
        assertEquals(expectedScrollX, mUrlBar.getScrollX());

        // Focus UrlBar, expand its width (as when entering Fusebox AI Mode), and alter scrollX.
        mUrlBar.onFocusChanged(
                /* focused= */ true,
                /* direction= */ View.FOCUS_DOWN,
                /* previouslyFocusedRect= */ null);
        mUrlBar.scrollDisplayText(ScrollType.NO_SCROLL, /* originChanged= */ false);
        measureAndLayoutUrlBarForSize(URL_BAR_WIDTH * 2, URL_BAR_HEIGHT);
        mUrlBar.setScrollX(0);

        // Unfocus UrlBar and shrink back to the original unfocused width.
        mUrlBar.onFocusChanged(
                /* focused= */ false,
                /* direction= */ View.FOCUS_DOWN,
                /* previouslyFocusedRect= */ null);
        measureAndLayoutUrlBarForSize(URL_BAR_WIDTH, URL_BAR_HEIGHT);

        assertEquals(expectedScrollX, mUrlBar.getScrollX());
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    public void scrollToTLD_rtlOriginWiderThanViewport_keepsOriginEndVisible() {
        // An origin whose final run is right-to-left and wider than the 100px viewport. Its
        // logical end (the registrable domain) is drawn at the run's visual left edge.
        String origin =
                "\u0627\u0644\u0631\u0626\u064a\u0633\u064a\u0629.\u0645\u0635\u0631\u0641"
                    + "\u0627\u0644\u0631\u0627\u062c\u062d\u064a.\u0627\u0644\u0633\u0639\u0648\u062f\u064a\u0629."
                        + TextUtils.join("", Collections.nCopies(10, "\u0627"))
                        + ".\u0634\u0628\u0643\u0629";
        showUnfocusedUrlScrolledToTld(origin + "/path", origin.length());
        int visibleWidth = VIEWPORT_WIDTH;
        float runWidth = mUrlBar.getLayout().getPaint().measureText(origin, 0, origin.length());
        assertTrue(
                "Precondition: the RTL origin must overflow the viewport", runWidth > visibleWidth);

        // In the LTR paragraph the RTL run is drawn right-to-left: the TLD label occupies the
        // run's visual left end, from the caret before its first character (its right edge) down
        // to the caret before the origin's last character. Both must be inside the viewport.
        float tldRightEdgeX = viewportXOf(origin.lastIndexOf(".") + 1);
        float lastCharX = viewportXOf(origin.length() - 1);
        assertTrue("TLD right edge out of view: " + tldRightEdgeX, tldRightEdgeX >= 0);
        assertTrue("TLD right edge out of view: " + tldRightEdgeX, tldRightEdgeX <= visibleWidth);
        assertTrue("Origin end out of view: " + lastCharX, lastCharX >= 0);
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    public void scrollToTLD_rtlOriginWithDigitsWiderThanViewport_keepsOriginEndVisible() {
        // Digits inside an RTL host (e.g. موقع24.مصر) resolve to an even bidi level (>= 2) and
        // must not terminate the RTL run scan early, otherwise only ".مصر" is measured.
        String origin =
                "\u0627\u0644\u0631\u0626\u064a\u0633\u064a\u0629."
                        + TextUtils.join("", Collections.nCopies(10, "\u0645"))
                        + ".\u0645\u0648\u0642\u063924.\u0645\u0635\u0631";
        showUnfocusedUrlScrolledToTld(origin + "/path", origin.length());
        int visibleWidth = VIEWPORT_WIDTH;
        float runWidth = mUrlBar.getLayout().getPaint().measureText(origin, 0, origin.length());
        assertTrue(
                "Precondition: the RTL origin must overflow the viewport", runWidth > visibleWidth);

        float tldRightEdgeX = viewportXOf(origin.lastIndexOf(".") + 1);
        float lastCharX = viewportXOf(origin.length() - 1);
        assertTrue("TLD right edge out of view: " + tldRightEdgeX, tldRightEdgeX >= 0);
        assertTrue("TLD right edge out of view: " + tldRightEdgeX, tldRightEdgeX <= visibleWidth);
        assertTrue("Origin end out of view: " + lastCharX, lastCharX >= 0);
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    public void scrollToTLD_rtlOriginWithRtlPath_keepsOriginEndVisible() {
        String origin =
                "\u0627\u0644\u0631\u0626\u064a\u0633\u064a\u0629.\u0645\u0635\u0631\u0641"
                    + "\u0627\u0644\u0631\u0627\u062c\u062d\u064a.\u0627\u0644\u0633\u0639\u0648\u062f\u064a\u0629."
                        + TextUtils.join("", Collections.nCopies(10, "\u0627"))
                        + ".\u0634\u0628\u0643\u0629";
        String rtlPath = "/" + TextUtils.join("", Collections.nCopies(20, "\u0645"));
        showUnfocusedUrlScrolledToTld(origin + rtlPath, origin.length());
        int visibleWidth = VIEWPORT_WIDTH;
        float tldRightEdgeX = viewportXOf(origin.lastIndexOf(".") + 1);
        float lastCharX = viewportXOf(origin.length() - 1);
        assertTrue("TLD right edge out of view: " + tldRightEdgeX, tldRightEdgeX >= 0);
        assertTrue("TLD right edge out of view: " + tldRightEdgeX, tldRightEdgeX <= visibleWidth);
        assertTrue("Origin end out of view: " + lastCharX, lastCharX >= 0);
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    public void scrollToTLD_rtlOriginWithPort_keepsHostEndVisible() {
        String host =
                "\u0627\u0644\u0631\u0626\u064a\u0633\u064a\u0629.\u0645\u0635\u0631\u0641"
                    + "\u0627\u0644\u0631\u0627\u062c\u062d\u064a.\u0627\u0644\u0633\u0639\u0648\u062f\u064a\u0629."
                        + TextUtils.join("", Collections.nCopies(10, "\u0627"))
                        + ".\u0634\u0628\u0643\u0629";
        String originWithPort = host + ":8080";
        showUnfocusedUrlScrolledToTld(originWithPort + "/path", originWithPort.length());

        float tldRightEdgeX = viewportXOf(host.lastIndexOf(".") + 1);
        float lastHostCharX = viewportXOf(host.length() - 1);
        assertTrue("TLD right edge out of view: " + tldRightEdgeX, tldRightEdgeX >= 0);
        assertTrue("TLD right edge out of view: " + tldRightEdgeX, tldRightEdgeX <= VIEWPORT_WIDTH);
        assertTrue("Host end out of view: " + lastHostCharX, lastHostCharX >= 0);
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void scrollToTLD_hostWithPort_prioritizesHostOverPort() {
        String host = "https://attacker-facebook.com";
        String originWithPort = host + ":55555";
        showUnfocusedUrlScrolledToTld(originWithPort + "/spoofing", originWithPort.length());

        Editable text = mUrlBar.getText();
        assertEquals(host.length(), text.getSpanStart(BoundsEllipsisSpan.INSTANCE));
        assertEquals(VIEWPORT_WIDTH, viewportXOf(host.length()), SCROLL_ROUNDING_TOLERANCE_PX);
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void scrollToTLD_ipv6HostWithPort_prioritizesHostOverPort() {
        String host = "https://[2001:db8:85a3::8a2e:370:7334]";
        String originWithPort = host + ":8080";
        showUnfocusedUrlScrolledToTld(originWithPort + "/spoofing", originWithPort.length());

        Editable text = mUrlBar.getText();
        assertEquals(host.length(), text.getSpanStart(BoundsEllipsisSpan.INSTANCE));
        assertEquals(VIEWPORT_WIDTH, viewportXOf(host.length()), SCROLL_ROUNDING_TOLERANCE_PX);
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void scrollToTLD_ipv6HostWithoutPort_keepsFullHostVisible() {
        String host = "https://[2001:db8:85a3::8a2e:370:1]";
        showUnfocusedUrlScrolledToTld(host + "/spoofing", host.length());

        Editable text = mUrlBar.getText();
        assertEquals(host.length(), text.getSpanStart(BoundsEllipsisSpan.INSTANCE));
        assertEquals(VIEWPORT_WIDTH, viewportXOf(host.length()), SCROLL_ROUNDING_TOLERANCE_PX);
    }

    @Test
    public void scrollToBeginning_rtlText_accountsForPadding() {
        String rtlText = "ابحث في Google أو اكتب عنوان URL";
        mUrlBar.setLayoutDirection(View.LAYOUT_DIRECTION_RTL);
        mUrlBar.setText(rtlText);
        measureAndLayoutUrlBar();

        mUrlBar.scrollDisplayText(ScrollType.SCROLL_TO_BEGINNING, /* originChanged= */ false);

        float endPointX = mUrlBar.getLayout().getPrimaryHorizontal(rtlText.length());
        int visibleViewportWidth =
                URL_BAR_WIDTH - mUrlBar.getPaddingLeft() - mUrlBar.getPaddingRight();
        float width = mUrlBar.getLayout().getPaint().measureText(rtlText);
        int expectedScrollX = (int) Math.max(0, endPointX - visibleViewportWidth + width);
        assertEquals(expectedScrollX, mUrlBar.getScrollX());
    }

    @Test
    public void layout_noScrollWithNoSizeChanges() {
        // Initialize the URL bar. Verify test conditions.
        mUrlBar.setText(SHORT_DOMAIN);
        mUrlBar.scrollDisplayText(ScrollType.SCROLL_TO_BEGINNING, /* originChanged= */ false);
        measureAndLayoutUrlBar();
        assertFalse(mUrlBar.hasPendingDisplayTextScrollForTesting());
        mUrlBar.setScrollX(42);

        // Simulate layout re-entry.
        // We know the url bar has no pending scroll request, and we apply the same size.
        measureAndLayoutUrlBar();
        assertEquals(42, mUrlBar.getScrollX());
    }

    @Test
    public void layout_noScrollWhenHeightChanges() {
        // Initialize the URL bar. Verify test conditions.
        mUrlBar.setText(SHORT_DOMAIN);
        mUrlBar.scrollDisplayText(ScrollType.SCROLL_TO_BEGINNING, /* originChanged= */ false);
        measureAndLayoutUrlBar();
        assertFalse(mUrlBar.hasPendingDisplayTextScrollForTesting());
        mUrlBar.setScrollX(42);

        // Simulate layout re-entry.
        // We change the height of the view which should not affect scroll position.
        measureAndLayoutUrlBarForSize(URL_BAR_WIDTH, URL_BAR_HEIGHT + 1);
        assertEquals(42, mUrlBar.getScrollX());
    }

    @Test
    public void layout_updateScrollWhenWidthChanges() {
        // Initialize the URL bar. Verify test conditions.
        mUrlBar.setText(SHORT_DOMAIN);
        mUrlBar.scrollDisplayText(ScrollType.SCROLL_TO_BEGINNING, /* originChanged= */ false);
        measureAndLayoutUrlBar();
        assertFalse(mUrlBar.hasPendingDisplayTextScrollForTesting());
        mUrlBar.setScrollX(42);

        // Simulate layout re-entry.
        // We change the width, which may impact scroll position.
        measureAndLayoutUrlBarForSize(URL_BAR_WIDTH + 1, URL_BAR_HEIGHT);
        assertEquals(0, mUrlBar.getScrollX());
    }

    @Test
    public void scrollDisplayText_clearsSelectionIfNeeded() {
        mUrlBar.setText(SHORT_DOMAIN);
        measureAndLayoutUrlBar();

        // Case 1: Cursor at 0, no selection.
        mUrlBar.setSelection(0);
        mUrlBar.scrollDisplayText(ScrollType.SCROLL_TO_BEGINNING, /* originChanged= */ false);
        assertEquals(0, mUrlBar.getSelectionStart());
        assertEquals(0, mUrlBar.getSelectionEnd());

        // Case 2: Cursor at non-zero, no selection.
        mUrlBar.setSelection(5);
        mUrlBar.scrollDisplayText(ScrollType.SCROLL_TO_BEGINNING, /* originChanged= */ false);
        assertEquals(0, mUrlBar.getSelectionStart());

        // Case 3: Selection exists.
        mUrlBar.setSelection(1, 3);
        mUrlBar.scrollDisplayText(ScrollType.SCROLL_TO_BEGINNING, /* originChanged= */ false);
        assertEquals(0, mUrlBar.getSelectionStart());
        assertEquals(0, mUrlBar.getSelectionEnd());
    }

    @Test
    public void scrollDisplayText_duringLayout_allowsRequestLayoutFromSetSelection() {
        mUrlBar.setText(SHORT_DOMAIN);
        mUrlBar.setSelection(5);
        mUrlBar.requestLayout();
        mUrlBar.scrollDisplayText(ScrollType.SCROLL_TO_BEGINNING, /* originChanged= */ false);
        assertTrue(mUrlBar.hasPendingDisplayTextScrollForTesting());

        mUrlBar.mRequestLayoutOnSetSelection = true;
        mUrlBar.setLayoutParams(new LayoutParams(URL_BAR_WIDTH, URL_BAR_HEIGHT));
        RobolectricUtil.measureAndLayout(mUrlBar, URL_BAR_WIDTH, URL_BAR_HEIGHT);

        assertEquals(0, mUrlBar.getSelectionStart());
        assertEquals(0, mUrlBar.getSelectionEnd());
    }

    private void setupInitialDomainScroll() {
        mUrlBar.setText(SHORT_DOMAIN);
        mUrlBar.setScrollState(
                ScrollType.SCROLL_TO_TLD,
                /* scrollToIndex= */ SHORT_DOMAIN.length(),
                /* originChanged= */ false);
        measureAndLayoutUrlBar();
        assertFalse(mUrlBar.hasPendingDisplayTextScrollForTesting());
        mUrlBar.setVisibleTextPrefixHintForTesting(SHORT_DOMAIN);
    }

    @Test
    public void scrollWhenOriginChanges() {
        setupInitialDomainScroll();

        mUrlBar.setText(SHORT_SUBDOMAIN);
        mUrlBar.setScrollState(
                ScrollType.SCROLL_TO_TLD,
                /* scrollToIndex= */ SHORT_SUBDOMAIN.length(),
                /* originChanged= */ true);
        assertNull(mUrlBar.getVisibleTextPrefixHint());
    }

    @Test
    public void scrollWhenOriginChanges_scrollDeferredUntilLayout() {
        setupInitialDomainScroll();

        // Simulate a text change that requests a new layout pass (e.g. a wrap_content view),
        // deferring the scroll request until the pass completes.
        mUrlBar.setText(SHORT_SUBDOMAIN);
        mUrlBar.requestLayout();
        mUrlBar.setScrollState(
                ScrollType.SCROLL_TO_TLD,
                /* scrollToIndex= */ SHORT_SUBDOMAIN.length(),
                /* originChanged= */ true);
        assertTrue(mUrlBar.hasPendingDisplayTextScrollForTesting());
        assertEquals(SHORT_DOMAIN, mUrlBar.getVisibleTextPrefixHint());

        // The deferred scroll must honor the origin change and recompute the scroll position
        // rather than restore the position computed for the previous origin.
        measureAndLayoutUrlBar();
        assertFalse(mUrlBar.hasPendingDisplayTextScrollForTesting());
        assertNull(mUrlBar.getVisibleTextPrefixHint());
    }

    @Test
    public void scrollWhenOriginEndIndexChanges() {
        setupInitialDomainScroll();

        // Even without the origin change signal, a scroll position computed for an origin that
        // ended at a different index must not be reused.
        mUrlBar.setText(SHORT_SUBDOMAIN);
        mUrlBar.setScrollState(
                ScrollType.SCROLL_TO_TLD,
                /* scrollToIndex= */ SHORT_SUBDOMAIN.length(),
                /* originChanged= */ false);
        assertNull(mUrlBar.getVisibleTextPrefixHint());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.ANDROID_BOTTOM_BAR})
    public void calculateVisibleHint_withEllipsis() {
        mUrlBar.setBoundsEllipsisEnabled(true);
        measureAndLayoutUrlBar();

        String urlText = SHORT_DOMAIN + SHORT_PATH;
        SpannableStringBuilder text = new SpannableStringBuilder(urlText);
        text.setSpan(
                EllipsisSpan.INSTANCE,
                SHORT_DOMAIN.length(),
                urlText.length(),
                Editable.SPAN_INCLUSIVE_EXCLUSIVE);
        mUrlBar.setText(text);

        CharSequence hint = mUrlBar.calculateVisibleHint();
        assertNotNull(hint);
        assertEquals("www.a.com/", hint.toString());
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    @EnableFeatures({ChromeFeatureList.ANDROID_BOTTOM_BAR})
    public void calculateVisibleHint_withLengthAndBoundsEllipsis() {
        showUnfocusedUrlWithBoundsEllipsis(SUPER_LONG_URL);

        Editable text = mUrlBar.getText();
        assertEquals(1, text.getSpans(0, text.length(), EllipsisSpan.class).length);
        int boundsStart = text.getSpanStart(BoundsEllipsisSpan.INSTANCE);

        CharSequence hint = mUrlBar.calculateVisibleHint();
        assertNotNull(hint);
        assertEquals(SUPER_LONG_URL.substring(0, boundsStart + 1), hint.toString());
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    @EnableFeatures({ChromeFeatureList.ANDROID_BOTTOM_BAR})
    public void boundsEllipsis_focusRestoresLengthLimit() {
        showUnfocusedUrlWithBoundsEllipsis(SUPER_LONG_URL);

        mUrlBar.onFocusChanged(
                /* focused= */ true,
                /* direction= */ View.FOCUS_DOWN,
                /* previouslyFocusedRect= */ null);

        Editable text = mUrlBar.getText();
        EllipsisSpan[] spans = text.getSpans(0, text.length(), EllipsisSpan.class);
        assertEquals(1, spans.length);
        assertEquals(EllipsisSpan.INSTANCE, spans[0]);
    }

    @Test
    public void keyEvents_letterActionDownKeyHandling() {
        var keysToCheck =
                List.of(
                        KeyEvent.KEYCODE_A,
                        KeyEvent.KEYCODE_B,
                        KeyEvent.KEYCODE_C,
                        KeyEvent.KEYCODE_D);

        mUrlBar.setKeyDownListener(mViewOnKeyListener);

        for (int keyCode : keysToCheck) {
            var event = new KeyEvent(KeyEvent.ACTION_DOWN, keyCode);

            mUrlBar.mSuperOnKeyDownResult = false;
            assertFalse(mUrlBar.onKeyDown(keyCode, event));
            verifyNoMoreInteractions(mViewOnKeyListener);

            clearInvocations(mViewOnKeyListener);

            mUrlBar.mSuperOnKeyDownResult = true;
            assertTrue(mUrlBar.onKeyDown(keyCode, event));
            verifyNoMoreInteractions(mViewOnKeyListener);

            clearInvocations(mViewOnKeyListener);
        }
    }

    @Test
    public void keyEvents_enterActionDownKeyHandling() {
        var keysToCheck = List.of(KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER);

        mUrlBar.setKeyDownListener(mViewOnKeyListener);

        for (int keyCode : keysToCheck) {
            var event = new KeyEvent(KeyEvent.ACTION_DOWN, keyCode);

            // Post-IME Key Down: consumed keys not passed to View.
            doReturn(true).when(mViewOnKeyListener).onKey(any(), anyInt(), any());
            mUrlBar.mSuperOnKeyDownResult = false;
            assertTrue(mUrlBar.onKeyDown(keyCode, event));
            verify(mViewOnKeyListener).onKey(mUrlBar, keyCode, event);
            verifyNoMoreInteractions(mViewOnKeyListener);

            clearInvocations(mViewOnKeyListener);

            // Post-IME Key Down: not consumed keys passed to View.
            doReturn(false).when(mViewOnKeyListener).onKey(any(), anyInt(), any());
            mUrlBar.mSuperOnKeyDownResult = true;
            assertTrue(mUrlBar.onKeyDown(keyCode, event));
            verify(mViewOnKeyListener).onKey(mUrlBar, keyCode, event);
            verifyNoMoreInteractions(mViewOnKeyListener);

            clearInvocations(mViewOnKeyListener);
        }
    }

    @Test
    public void keyEvents_tabAndDpadDownActionKeyHandling() {
        var keysToCheck =
                List.of(
                        KeyEvent.KEYCODE_TAB,
                        KeyEvent.KEYCODE_DPAD_UP,
                        KeyEvent.KEYCODE_DPAD_DOWN,
                        KeyEvent.KEYCODE_DPAD_LEFT,
                        KeyEvent.KEYCODE_DPAD_RIGHT,
                        KeyEvent.KEYCODE_DEL);

        mUrlBar.setKeyDownListener(mViewOnKeyListener);

        for (int keyCode : keysToCheck) {
            var event = new KeyEvent(KeyEvent.ACTION_DOWN, keyCode);

            doReturn(true).when(mViewOnKeyListener).onKey(any(), anyInt(), any());
            mUrlBar.mSuperOnKeyDownResult = false;
            assertTrue(mUrlBar.onKeyDown(keyCode, event));
            verify(mViewOnKeyListener).onKey(mUrlBar, keyCode, event);
            verifyNoMoreInteractions(mViewOnKeyListener);

            clearInvocations(mViewOnKeyListener);

            // Post-IME Key Down: not consumed keys passed to View.
            doReturn(false).when(mViewOnKeyListener).onKey(any(), anyInt(), any());
            mUrlBar.mSuperOnKeyDownResult = true;
            assertTrue(mUrlBar.onKeyDown(keyCode, event));
            verify(mViewOnKeyListener).onKey(mUrlBar, keyCode, event);
            verifyNoMoreInteractions(mViewOnKeyListener);

            clearInvocations(mViewOnKeyListener);
        }
    }

    /** Verifies that {@link UrlBar#dispatchKeyEvent} intercepts and handles the TAB key. */
    @Test
    public void dispatchKeyEvent_tabInterceptionByKeyDownListener() {
        var event = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_TAB);

        mUrlBar.setKeyDownListener(mViewOnKeyListener);

        // Scenario 1: Listener consumes the TAB event.
        // We verify that dispatchKeyEvent returns true and the listener is called.
        doReturn(true).when(mViewOnKeyListener).onKey(any(), anyInt(), any());
        assertTrue(mUrlBar.dispatchKeyEvent(event));
        verify(mViewOnKeyListener).onKey(mUrlBar, KeyEvent.KEYCODE_TAB, event);

        clearInvocations(mViewOnKeyListener);

        // Scenario 2: Listener does NOT consume the TAB event.
        // We verify that dispatchKeyEvent returns false, and the event falls through to standard
        // key handling (which might call the listener again in onKeyDown).
        doReturn(false).when(mViewOnKeyListener).onKey(any(), anyInt(), any());
        mUrlBar.mSuperOnKeyDownResult = false;
        assertFalse(mUrlBar.dispatchKeyEvent(event));
        // It gets called once in dispatchKeyEvent, and once in onKeyDown (via
        // super.dispatchKeyEvent).
        verify(mViewOnKeyListener, times(2)).onKey(mUrlBar, KeyEvent.KEYCODE_TAB, event);
    }

    @Test
    public void keyEvents_actionUpKeysBypassListenerCompletely() {
        var keysToCheck =
                List.of(
                        KeyEvent.KEYCODE_A,
                        KeyEvent.KEYCODE_TAB,
                        KeyEvent.KEYCODE_ENTER,
                        KeyEvent.KEYCODE_NUMPAD_ENTER,
                        KeyEvent.KEYCODE_DPAD_UP,
                        KeyEvent.KEYCODE_DPAD_DOWN,
                        KeyEvent.KEYCODE_DEL);

        mUrlBar.setKeyDownListener(mViewOnKeyListener);

        for (int keyCode : keysToCheck) {
            var event = new KeyEvent(KeyEvent.ACTION_UP, keyCode);

            assertFalse(mUrlBar.onKeyUp(keyCode, event));
            verifyNoMoreInteractions(mViewOnKeyListener);
        }
    }

    @Test
    public void horizontalFadingEdge_followsScrollWhenNotFocused() {
        // By default we show up unfocused.
        mUrlBar.setScrollX(0);
        assertTrue(mUrlBar.isHorizontalFadingEdgeEnabled());
        assertEquals(0.f, mUrlBar.getRightFadingEdgeStrength(), MathUtils.EPSILON);
        assertEquals(0.f, mUrlBar.getLeftFadingEdgeStrength(), MathUtils.EPSILON);

        // Scroll the view to the left. This should present fading edge now.
        mUrlBar.setScrollX(100);
        assertTrue(mUrlBar.isHorizontalFadingEdgeEnabled());
        assertEquals(0.f, mUrlBar.getRightFadingEdgeStrength(), MathUtils.EPSILON);
        assertEquals(1.f, mUrlBar.getLeftFadingEdgeStrength(), MathUtils.EPSILON);

        // Scroll back to initial position. Observe no fading.
        mUrlBar.setScrollX(0);
        assertTrue(mUrlBar.isHorizontalFadingEdgeEnabled());
        assertEquals(0.f, mUrlBar.getRightFadingEdgeStrength(), MathUtils.EPSILON);
        assertEquals(0.f, mUrlBar.getLeftFadingEdgeStrength(), MathUtils.EPSILON);
    }

    @Test
    public void horizontalFadingEdge_noFadeInWhenFocused() {
        measureAndLayoutUrlBar();
        mUrlBar.setScrollX(100);
        mUrlBar.onFocusChanged(
                /* focused= */ true,
                /* direction= */ View.LAYOUT_DIRECTION_LTR,
                /* previouslyFocusedRect= */ null);
        assertFalse(mUrlBar.isHorizontalFadingEdgeEnabled());

        // NOTE: defocusing should restore fading edge.
        mUrlBar.onFocusChanged(
                /* focused= */ false,
                /* direction= */ View.LAYOUT_DIRECTION_LTR,
                /* previouslyFocusedRect= */ null);
        assertTrue(mUrlBar.isHorizontalFadingEdgeEnabled());
    }

    /**
     * Simulate specific font metrics.
     *
     * @param fontActualHeight the desired actual difference between top and the bottom pixel ever
     *     drawn by the font
     */
    private void applyFontMetrics(float fontActualHeight) {
        mUrlBar.setTextSize(TypedValue.COMPLEX_UNIT_PX, FONT_HEIGHT_NOMINAL);
        mUrlBar.setLineSpacing((int) (FONT_HEIGHT_NOMINAL * LINE_HEIGHT_ELEGANT_FACTOR), 0f);
        // Respect the font height, but simulate that it's shifted 10px up.
        mFontMetrics.top = -10;
        mFontMetrics.bottom = fontActualHeight - 10;
        assertEquals(FONT_HEIGHT_NOMINAL, mUrlBar.getTextSize(), MathUtils.EPSILON);
        assertEquals(fontActualHeight, mUrlBar.getMaxHeightOfFont(), MathUtils.EPSILON);
    }

    /**
     * Compute the expected font height given the Url bar constraints.
     *
     * @param fontActualHeight the desired actual difference between top and the bottom pixel ever
     *     drawn by the font
     * @return Expected font height scaled to fit URL bar constraints.
     */
    private float computeExpectedFontHeight(float fontActualHeight) {
        float lineHeightScaleFactor = LINE_HEIGHT_ELEGANT_FACTOR;
        int urlBarHeight =
                mActivity.getResources().getDimensionPixelSize(R.dimen.location_bar_height);
        return FONT_HEIGHT_NOMINAL * (urlBarHeight / (fontActualHeight * lineHeightScaleFactor));
    }

    @Test
    public void enforceMaxTextHeight_shrinkTallFontToFit_withElegantText_noPadding() {
        measureAndLayoutUrlBar();
        applyFontMetrics(FONT_HEIGHT_ACTUAL_TALL);

        mUrlBar.setPaddingRelative(0, 0, 0, 0);
        mUrlBar.enforceMaxTextHeight();

        assertEquals(
                computeExpectedFontHeight(FONT_HEIGHT_ACTUAL_TALL),
                mUrlBar.getTextSize(),
                MathUtils.EPSILON);
    }

    @Test
    public void enforceMaxTextHeight_shrinkTallFontToFit_withElegantText_withPadding() {
        measureAndLayoutUrlBar();
        applyFontMetrics(FONT_HEIGHT_ACTUAL_TALL);

        mUrlBar.setPaddingRelative(0, 5, 0, 15);
        mUrlBar.enforceMaxTextHeight();

        assertEquals(
                computeExpectedFontHeight(FONT_HEIGHT_ACTUAL_TALL),
                mUrlBar.getTextSize(),
                MathUtils.EPSILON);
    }

    @Test
    public void enforceMaxTextHeight_shrinkShortFontToFit_withElegantText_noPadding() {
        measureAndLayoutUrlBar();
        applyFontMetrics(FONT_HEIGHT_ACTUAL_SHORT);

        mUrlBar.setPaddingRelative(0, 0, 0, 0);
        mUrlBar.enforceMaxTextHeight();

        assertEquals(
                computeExpectedFontHeight(FONT_HEIGHT_ACTUAL_SHORT),
                mUrlBar.getTextSize(),
                MathUtils.EPSILON);
    }

    @Test
    public void enforceMaxTextHeight_shrinkShortFontToFit_withElegantText_withPadding() {
        measureAndLayoutUrlBar();
        applyFontMetrics(FONT_HEIGHT_ACTUAL_SHORT);

        mUrlBar.setPaddingRelative(0, 5, 0, 15);
        mUrlBar.enforceMaxTextHeight();

        assertEquals(
                computeExpectedFontHeight(FONT_HEIGHT_ACTUAL_SHORT),
                mUrlBar.getTextSize(),
                MathUtils.EPSILON);
    }

    @Test
    public void fixupTextDirection_unfocusedWithText() {
        mUrlBar.onFocusChanged(
                /* focused= */ false, /* direction= */ 0, /* previouslyFocusedRect= */ null);
        mUrlBar.setText("test");
        assertEquals(View.TEXT_DIRECTION_LTR, mUrlBar.getTextDirection());
        assertEquals(View.TEXT_ALIGNMENT_TEXT_START, mUrlBar.getTextAlignment());
    }

    @Test
    public void fixupTextDirection_unfocusedWithText_useNaturalTextDirection() {
        mUrlBar.onFocusChanged(
                /* focused= */ true, /* direction= */ 0, /* previouslyFocusedRect= */ null);
        mUrlBar.setUseNaturalTextDirection(true);
        mUrlBar.setText("test");
        mUrlBar.onFocusChanged(
                /* focused= */ false, /* direction= */ 0, /* previouslyFocusedRect= */ null);
        assertEquals(View.TEXT_DIRECTION_FIRST_STRONG, mUrlBar.getTextDirection());
        assertEquals(View.TEXT_ALIGNMENT_TEXT_START, mUrlBar.getTextAlignment());

        mUrlBar.setUseNaturalTextDirection(false);
        assertEquals(View.TEXT_DIRECTION_LTR, mUrlBar.getTextDirection());
        assertEquals(View.TEXT_ALIGNMENT_TEXT_START, mUrlBar.getTextAlignment());
    }

    @Test
    public void fixupTextDirection_focusedWithText() {
        mUrlBar.onFocusChanged(
                /* focused= */ true, /* direction= */ 0, /* previouslyFocusedRect= */ null);
        mUrlBar.setText("test");
        assertEquals(View.TEXT_DIRECTION_FIRST_STRONG, mUrlBar.getTextDirection());
        assertEquals(View.TEXT_ALIGNMENT_TEXT_START, mUrlBar.getTextAlignment());
    }

    @Test
    public void fixupTextDirection_unfocusedWithoutText() {
        mUrlBar.setText("test");
        mUrlBar.onFocusChanged(
                /* focused= */ false, /* direction= */ 0, /* previouslyFocusedRect= */ null);
        mUrlBar.setText("");
        assertEquals(View.TEXT_DIRECTION_FIRST_STRONG, mUrlBar.getTextDirection());
        assertEquals(View.TEXT_ALIGNMENT_VIEW_START, mUrlBar.getTextAlignment());
    }

    @Test
    public void fixupTextDirection_unfocusedWithoutText_useNaturalTextDirection() {
        mUrlBar.setText("test");
        mUrlBar.setUseNaturalTextDirection(true);
        mUrlBar.onFocusChanged(
                /* focused= */ false, /* direction= */ 0, /* previouslyFocusedRect= */ null);
        mUrlBar.setText("");
        assertEquals(View.TEXT_DIRECTION_FIRST_STRONG, mUrlBar.getTextDirection());
        assertEquals(View.TEXT_ALIGNMENT_VIEW_START, mUrlBar.getTextAlignment());
    }

    @Test
    public void fixupTextDirection_focusedWithoutText() {
        mUrlBar.setText("test");
        mUrlBar.onFocusChanged(
                /* focused= */ true, /* direction= */ 0, /* previouslyFocusedRect= */ null);
        mUrlBar.setText("");
        assertEquals(View.TEXT_DIRECTION_FIRST_STRONG, mUrlBar.getTextDirection());
        assertEquals(View.TEXT_ALIGNMENT_VIEW_START, mUrlBar.getTextAlignment());
    }

    @Test
    public void getTextWithAutocomplete_modelNotInitialized() {
        mUrlBar.setText("some autocomplete text");
        assertNull(mUrlBar.getModelForTesting());
        assertEquals("some autocomplete text", mUrlBar.getTextWithAutocomplete());
    }

    @Test
    public void getTextWithoutAutocomplete_modelNotInitialized() {
        mUrlBar.setText("some text");
        assertNull(mUrlBar.getModelForTesting());
        assertEquals("some text", mUrlBar.getTextWithoutAutocomplete());
    }

    @Test
    public void getTextWithAutocomplete_modelInitialized() {
        doReturn("model autocomplete text")
                .when(mAutocompleteEditTextModelBase)
                .getTextWithAutocomplete();
        mUrlBar.setText("user input");
        mUrlBar.setModelForTesting(mAutocompleteEditTextModelBase);
        assertEquals("model autocomplete text", mUrlBar.getTextWithAutocomplete());
    }

    @Test
    public void getTextWithoutAutocomplete_modelInitialized() {
        doReturn("model non-autocomplete text")
                .when(mAutocompleteEditTextModelBase)
                .getTextWithoutAutocomplete();
        mUrlBar.setText("user input");
        mUrlBar.setModelForTesting(mAutocompleteEditTextModelBase);
        assertEquals("model non-autocomplete text", mUrlBar.getTextWithoutAutocomplete());
    }

    @Test
    public void setInputIsMultilineEligible() {
        mUrlBar.setAllowMultilineInput(true);
        // Mark current input as wrapping eligible.
        mUrlBar.setInputIsMultilineEligible(true);
        mUrlBar.onFocusChanged(
                /* focused= */ true,
                /* direction= */ View.LAYOUT_DIRECTION_LTR,
                /* previouslyFocusedRect= */ new Rect());
        assertFalse(mUrlBar.isHorizontallyScrollable());

        // Mark current input as wrapping ineligible.
        mUrlBar.setInputIsMultilineEligible(false);
        assertTrue(mUrlBar.isHorizontallyScrollable());

        // Defocused omnibox - never multiline
        mUrlBar.onFocusChanged(
                /* focused= */ false,
                /* direction= */ View.LAYOUT_DIRECTION_LTR,
                /* previouslyFocusedRect= */ new Rect());
        mUrlBar.setInputIsMultilineEligible(true);
        assertTrue(mUrlBar.isHorizontallyScrollable());

        // Disallow multiline input - never multiline
        mUrlBar.onFocusChanged(
                /* focused= */ true,
                /* direction= */ View.LAYOUT_DIRECTION_LTR,
                /* previouslyFocusedRect= */ new Rect());
        mUrlBar.setAllowMultilineInput(false);
        assertTrue(mUrlBar.isHorizontallyScrollable());

        // Re-allow multiline input while focused and eligible
        mUrlBar.setAllowMultilineInput(true);
        assertFalse(mUrlBar.isHorizontallyScrollable());
    }

    @Test
    public void testTextWrappingCallback_clearedOnDestroy() {
        mUrlBar.setUrlTextWrappingChangeListener(mTextWrappingCallback);

        mUrlBar.setAllowMultilineInput(true);
        mUrlBar.onFocusChanged(
                /* focused= */ true, /* direction= */ 0, /* previouslyFocusedRect= */ null);
        measureAndLayoutUrlBar();

        mUrlBar.onTextChanged(
                "longer text", /* start= */ 0, /* lengthBefore= */ 0, /* lengthAfter= */ 11);
        mUrlBar.destroy();

        RobolectricUtil.runAllBackgroundAndUi();
        verify(mTextWrappingCallback, never()).onResult(anyBoolean());
    }

    @Test
    public void testUrlBarWithoutLigatures() {
        assertEquals("liga=0, clig=0, calt=0, dlig=0", mUrlBar.getFontFeatureSettings());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    public void handwritingBounds_doNotExtendAboveUrlBar() {
        // The platform applies a non-zero vertical offset by default; we only drop the top one.
        float platformVerticalOffset = mUrlBar.getHandwritingBoundsOffsetBottom();
        assertTrue(platformVerticalOffset > 0);
        assertEquals(0, mUrlBar.getHandwritingBoundsOffsetTop(), 0f);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    public void setHandwritingBoundsExtendBelow_togglesOnlyBottomOffset() {
        float platformVerticalOffset = mUrlBar.getHandwritingBoundsOffsetBottom();
        float left = mUrlBar.getHandwritingBoundsOffsetLeft();
        float right = mUrlBar.getHandwritingBoundsOffsetRight();
        assertTrue(platformVerticalOffset > 0);

        mUrlBar.setHandwritingBoundsExtendBelow(false);
        assertEquals(0, mUrlBar.getHandwritingBoundsOffsetBottom(), 0f);
        assertEquals(0, mUrlBar.getHandwritingBoundsOffsetTop(), 0f);
        assertEquals(left, mUrlBar.getHandwritingBoundsOffsetLeft(), 0f);
        assertEquals(right, mUrlBar.getHandwritingBoundsOffsetRight(), 0f);

        // Restoring must bring back the platform default even though the top offset is now 0
        // (previously the bottom offset was derived from the top offset).
        mUrlBar.setHandwritingBoundsExtendBelow(true);
        assertEquals(platformVerticalOffset, mUrlBar.getHandwritingBoundsOffsetBottom(), 0f);
        assertEquals(0, mUrlBar.getHandwritingBoundsOffsetTop(), 0f);
        assertEquals(left, mUrlBar.getHandwritingBoundsOffsetLeft(), 0f);
        assertEquals(right, mUrlBar.getHandwritingBoundsOffsetRight(), 0f);
    }

    @Test
    public void onFocusChanged_MultilineEligibility() {
        mUrlBar.setAllowMultilineInput(true);
        mUrlBar.onFocusChanged(
                /* focused= */ false,
                /* direction= */ View.FOCUS_DOWN,
                /* previouslyFocusedRect= */ null);
        assertTrue(mUrlBar.isHorizontallyScrollable());

        mUrlBar.onFocusChanged(
                /* focused= */ true,
                /* direction= */ View.FOCUS_DOWN,
                /* previouslyFocusedRect= */ null);
        assertTrue(mUrlBar.isHorizontallyScrollable());

        mUrlBar.setInputIsMultilineEligible(true);
        assertFalse(mUrlBar.isHorizontallyScrollable());
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testApplyBoundsEllipsis_Enabled() {
        showUnfocusedUrlWithBoundsEllipsis(LONG_DOMAIN);

        Editable text = mUrlBar.getText();
        BoundsEllipsisSpan[] spans = text.getSpans(0, text.length(), BoundsEllipsisSpan.class);
        assertEquals(1, spans.length);
        int spanStart = text.getSpanStart(spans[0]);
        assertTrue(spanStart > 0 && spanStart < LONG_DOMAIN.length());
        float visibleWidth = mUrlBar.getPaint().measureText(text, 0, spanStart);
        int ellipsisWidth =
                spans[0].getSize(mUrlBar.getPaint(), text, spanStart, text.length(), null);
        assertTrue(visibleWidth + ellipsisWidth <= 100);
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testApplyBoundsEllipsis_StepsBackWholeSurrogatePair() {
        // Place emoji at every position near the cutoff boundary and verify the span start never
        // splits a UTF-16 surrogate pair.
        String emojiUrl =
                "www."
                        + TextUtils.join("", Collections.nCopies(20, GRINNING_FACE_EMOJI))
                        + LONG_PATH;
        showUnfocusedUrlWithBoundsEllipsis(emojiUrl);

        Editable text = mUrlBar.getText();
        BoundsEllipsisSpan[] spans = text.getSpans(0, text.length(), BoundsEllipsisSpan.class);
        assertEquals(1, spans.length);
        int spanStart = text.getSpanStart(spans[0]);
        assertFalse(Character.isLowSurrogate(text.charAt(spanStart)));
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testApplyBoundsEllipsis_NotAppliedWhenUrlFitsViewport() {
        showUnfocusedUrlWithBoundsEllipsis(LONG_DOMAIN);
        assertEquals(
                1,
                mUrlBar.getText()
                        .getSpans(0, mUrlBar.getText().length(), BoundsEllipsisSpan.class)
                        .length);

        mUrlBar.setText(SHORT_DOMAIN);
        mUrlBar.scrollDisplayText(ScrollType.SCROLL_TO_BEGINNING, /* originChanged= */ true);

        Editable text = mUrlBar.getText();
        assertEquals(0, text.getSpans(0, text.length(), BoundsEllipsisSpan.class).length);
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testApplyBoundsEllipsis_NeverHidesOverflowingHost() {
        showUnfocusedUrlScrolledToTld(LONG_DOMAIN + SHORT_PATH, LONG_DOMAIN.length());

        Editable text = mUrlBar.getText();
        BoundsEllipsisSpan[] spans = text.getSpans(0, text.length(), BoundsEllipsisSpan.class);
        assertEquals(1, spans.length);
        assertEquals(LONG_DOMAIN.length(), text.getSpanStart(spans[0]));
        assertEquals(
                VIEWPORT_WIDTH, viewportXOf(LONG_DOMAIN.length()), SCROLL_ROUNDING_TOLERANCE_PX);
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testApplyBoundsEllipsis_NeverHidesHostWhenScrollDeferredUntilLayout() {
        showUnfocusedUrlWithBoundsEllipsis(SHORT_DOMAIN);

        // Mirror UrlBarViewBinder: set the text, then the scroll state, and let layout() scroll.
        mUrlBar.setText(LONG_DOMAIN + SHORT_PATH);
        ViewUtils.requestLayout(mUrlBar, "UrlBarUnitTest");
        mUrlBar.setScrollState(
                ScrollType.SCROLL_TO_TLD, LONG_DOMAIN.length(), /* originChanged= */ true);
        assertTrue(mUrlBar.hasPendingDisplayTextScrollForTesting());
        measureAndLayoutUrlBar();

        Editable text = mUrlBar.getText();
        assertEquals(LONG_DOMAIN.length(), text.getSpanStart(BoundsEllipsisSpan.INSTANCE));
        assertEquals(
                VIEWPORT_WIDTH, viewportXOf(LONG_DOMAIN.length()), SCROLL_ROUNDING_TOLERANCE_PX);
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testApplyBoundsEllipsis_SpoofHostShowsRegistrableDomain() {
        showUnfocusedUrlScrolledToTld(SPOOF_DOMAIN, SPOOF_DOMAIN.length());

        Editable text = mUrlBar.getText();
        assertEquals(0, text.getSpans(0, text.length(), BoundsEllipsisSpan.class).length);
        assertTrue(viewportXOf(SPOOF_DOMAIN.indexOf(SPOOF_REGISTRABLE_DOMAIN)) >= 0);
        assertEquals(
                VIEWPORT_WIDTH, viewportXOf(SPOOF_DOMAIN.length()), SCROLL_ROUNDING_TOLERANCE_PX);
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testApplyBoundsEllipsis_LengthLimitNeverHidesEndOfSuperLongHost() {
        showUnfocusedUrlWithBoundsEllipsis(SHORT_DOMAIN);
        int hostLength = SUPER_LONG_SPOOF_DOMAIN.length();

        // Mirror UrlBarViewBinder: the length limit is applied before the origin end is known.
        mUrlBar.setText(SUPER_LONG_SPOOF_DOMAIN);
        ViewUtils.requestLayout(mUrlBar, "UrlBarUnitTest");
        mUrlBar.setScrollState(ScrollType.SCROLL_TO_TLD, hostLength, /* originChanged= */ true);
        measureAndLayoutUrlBar();

        Editable text = mUrlBar.getText();
        assertEquals(-1, text.getSpanStart(BoundsEllipsisSpan.INSTANCE));
        assertEquals(MAX_DISPLAYABLE_LENGTH / 2, text.getSpanStart(EllipsisSpan.INSTANCE));
        assertEquals(
                hostLength - MAX_DISPLAYABLE_LENGTH / 2, text.getSpanEnd(EllipsisSpan.INSTANCE));
        assertTrue(viewportXOf(SUPER_LONG_SPOOF_DOMAIN.indexOf(SPOOF_REGISTRABLE_DOMAIN)) >= 0);
        assertEquals(VIEWPORT_WIDTH, viewportXOf(hostLength), SCROLL_ROUNDING_TOLERANCE_PX);
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testApplyBoundsEllipsis_SuperLongHostWithRtlPathKeepsHostEndVisible() {
        int hostLength = SUPER_LONG_SPOOF_DOMAIN.length();
        // RTL text skips truncation in setTextWithTruncation(), so the length limit is applied
        // before the origin end is known.
        showUnfocusedUrlViaBinderPath(SUPER_LONG_SPOOF_DOMAIN + SUPER_LONG_RTL_PATH, hostLength);

        assertDisjointOriginAndBoundsSpans(hostLength, MAX_DISPLAYABLE_LENGTH);
        assertTrue(viewportXOf(SUPER_LONG_SPOOF_DOMAIN.indexOf(SPOOF_REGISTRABLE_DOMAIN)) >= 0);
        assertEquals(VIEWPORT_WIDTH, viewportXOf(hostLength), SCROLL_ROUNDING_TOLERANCE_PX);
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testApplyBoundsEllipsis_WideViewportStillKeepsOriginAndBoundsSpan() {
        int hostLength = SUPER_LONG_SPOOF_DOMAIN.length();
        showUnfocusedUrlWithBoundsEllipsis(SHORT_DOMAIN);
        mUrlBar.setTextWithTruncation(
                SUPER_LONG_SPOOF_DOMAIN + SUPER_LONG_RTL_PATH,
                ScrollType.SCROLL_TO_TLD,
                hostLength);
        mUrlBar.setScrollState(ScrollType.SCROLL_TO_TLD, hostLength, /* originChanged= */ true);
        measureAndLayoutUrlBarForSize(WIDE_URL_BAR_WIDTH, URL_BAR_HEIGHT);

        assertTrue(
                mUrlBar.getPaint()
                                .measureText(
                                        SUPER_LONG_SPOOF_DOMAIN,
                                        0,
                                        UrlBar.MAX_URL_LENGTH_FOR_MEASUREMENT)
                        <= WIDE_VIEWPORT_WIDTH);
        assertDisjointOriginAndBoundsSpans(hostLength, MAX_DISPLAYABLE_LENGTH);
        assertTrue(viewportXOf(SUPER_LONG_SPOOF_DOMAIN.indexOf(SPOOF_REGISTRABLE_DOMAIN)) >= 0);
        assertEquals(WIDE_VIEWPORT_WIDTH, viewportXOf(hostLength), SCROLL_ROUNDING_TOLERANCE_PX);
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testApplyBoundsEllipsis_SuperLongHostWithPathCapsOriginOnLowEndDevice() {
        SysUtils.setIsLowEndDeviceForTesting(true);
        int hostLength = SUPER_LONG_SPOOF_DOMAIN.length();
        showUnfocusedUrlViaBinderPath(SUPER_LONG_SPOOF_DOMAIN + LONG_PATH, hostLength);

        assertDisjointOriginAndBoundsSpans(hostLength, MAX_DISPLAYABLE_LENGTH_LOW_END);
        assertTrue(viewportXOf(SUPER_LONG_SPOOF_DOMAIN.indexOf(SPOOF_REGISTRABLE_DOMAIN)) >= 0);
        assertEquals(VIEWPORT_WIDTH, viewportXOf(hostLength), SCROLL_ROUNDING_TOLERANCE_PX);
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testLimitDisplayableLength_BottomBarDisabledCapsOverLimitOriginWithPath() {
        int hostLength = SUPER_LONG_SPOOF_DOMAIN.length();
        showUnfocusedUrlViaBinderPath(SUPER_LONG_SPOOF_DOMAIN + LONG_PATH, hostLength);

        assertDisjointOriginAndBoundsSpans(hostLength, MAX_DISPLAYABLE_LENGTH);
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testApplyBoundsEllipsis_FocusExpandsOriginLengthLimitToFullText() {
        int hostLength = SUPER_LONG_SPOOF_DOMAIN.length();
        showUnfocusedUrlViaBinderPath(SUPER_LONG_SPOOF_DOMAIN + SUPER_LONG_RTL_PATH, hostLength);
        assertDisjointOriginAndBoundsSpans(hostLength, MAX_DISPLAYABLE_LENGTH);

        mUrlBar.onFocusChanged(
                /* focused= */ true,
                /* direction= */ View.FOCUS_DOWN,
                /* previouslyFocusedRect= */ null);

        Editable text = mUrlBar.getText();
        assertEquals(-1, text.getSpanStart(BoundsEllipsisSpan.INSTANCE));
        assertEquals(MAX_DISPLAYABLE_LENGTH / 2, text.getSpanStart(EllipsisSpan.INSTANCE));
        assertEquals(
                text.length() - MAX_DISPLAYABLE_LENGTH / 2, text.getSpanEnd(EllipsisSpan.INSTANCE));
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testApplyBoundsEllipsis_UnfocusRestoresDisjointOriginAndBoundsSpans() {
        int hostLength = SUPER_LONG_SPOOF_DOMAIN.length();
        showUnfocusedUrlViaBinderPath(SUPER_LONG_SPOOF_DOMAIN + SUPER_LONG_RTL_PATH, hostLength);

        mUrlBar.onFocusChanged(
                /* focused= */ true,
                /* direction= */ View.FOCUS_DOWN,
                /* previouslyFocusedRect= */ null);
        mUrlBar.onFocusChanged(
                /* focused= */ false,
                /* direction= */ View.FOCUS_DOWN,
                /* previouslyFocusedRect= */ null);
        measureAndLayoutUrlBar();

        assertDisjointOriginAndBoundsSpans(hostLength, MAX_DISPLAYABLE_LENGTH);
    }

    @Test
    public void testLimitDisplayableLength_FocusedTypingAfterEllipsisPreservesSpan() {
        focusUrlBar();
        mUrlBar.setText(SUPER_LONG_URL);
        Editable text = mUrlBar.getText();
        int initialSpanEnd = text.getSpanEnd(EllipsisSpan.INSTANCE);
        assertEquals(SUPER_LONG_URL.length() - MAX_DISPLAYABLE_LENGTH / 2, initialSpanEnd);

        // Typing right after the ellipsis must stay visible instead of shifting span end over it.
        text.insert(initialSpanEnd, "x");
        assertEquals(MAX_DISPLAYABLE_LENGTH / 2, text.getSpanStart(EllipsisSpan.INSTANCE));
        assertEquals(initialSpanEnd, text.getSpanEnd(EllipsisSpan.INSTANCE));
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void calculateVisibleHint_withOriginLengthLimitAndBoundsEllipsis() {
        String url = SUPER_LONG_SPOOF_DOMAIN + SUPER_LONG_RTL_PATH;
        int hostLength = SUPER_LONG_SPOOF_DOMAIN.length();
        showUnfocusedUrlViaBinderPath(url, hostLength);

        CharSequence hint = mUrlBar.calculateVisibleHint();
        assertNotNull(hint);
        assertEquals(url.substring(0, hostLength + 1), hint.toString());
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void calculateVisibleHint_withMiddleOriginLengthLimitOnly() {
        showUnfocusedUrlViaBinderPath(SUPER_LONG_SPOOF_DOMAIN, SUPER_LONG_SPOOF_DOMAIN.length());

        Editable text = mUrlBar.getText();
        assertEquals(-1, text.getSpanStart(BoundsEllipsisSpan.INSTANCE));
        assertEquals(MAX_DISPLAYABLE_LENGTH / 2, text.getSpanStart(EllipsisSpan.INSTANCE));
        assertTrue(text.getSpanEnd(EllipsisSpan.INSTANCE) < text.length());

        CharSequence hint = mUrlBar.calculateVisibleHint();
        assertNotNull(hint);
        assertTrue(hint.length() < MAX_DISPLAYABLE_LENGTH / 2);
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testApplyBoundsEllipsis_ShortHostLongPathElidesPath() {
        // The host fits, so the viewport decides where the ellipsis starts, not the host end.
        showUnfocusedUrlScrolledToTld(TINY_DOMAIN + LONG_PATH, TINY_DOMAIN.length());

        Editable text = mUrlBar.getText();
        BoundsEllipsisSpan[] spans = text.getSpans(0, text.length(), BoundsEllipsisSpan.class);
        assertEquals(1, spans.length);
        int spanStart = text.getSpanStart(spans[0]);
        assertTrue(spanStart > TINY_DOMAIN.length());
        float visibleWidth = mUrlBar.getPaint().measureText(text, 0, spanStart);
        int ellipsisWidth =
                spans[0].getSize(mUrlBar.getPaint(), text, spanStart, text.length(), null);
        assertTrue(visibleWidth + ellipsisWidth <= VIEWPORT_WIDTH);
        assertEquals(0, mUrlBar.getScrollX());
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testApplyBoundsEllipsis_Disabled() {
        showUnfocusedUrlWithBoundsEllipsis(LONG_DOMAIN);

        Editable text = mUrlBar.getText();
        BoundsEllipsisSpan[] spans = text.getSpans(0, text.length(), BoundsEllipsisSpan.class);
        assertEquals(0, spans.length);
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testApplyBoundsEllipsis_NotEnabledByContext() {
        mUrlBar.setBoundsEllipsisEnabled(false);
        mUrlBar.onFocusChanged(
                /* focused= */ false,
                /* direction= */ View.FOCUS_DOWN,
                /* previouslyFocusedRect= */ null);
        mUrlBar.setText(LONG_DOMAIN);
        measureAndLayoutUrlBar();

        Editable text = mUrlBar.getText();
        BoundsEllipsisSpan[] spans = text.getSpans(0, text.length(), BoundsEllipsisSpan.class);
        assertEquals(0, spans.length);
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testApplyBoundsEllipsis_ClearOnFocus() {
        showUnfocusedUrlWithBoundsEllipsis(LONG_DOMAIN);

        Editable text = mUrlBar.getText();
        BoundsEllipsisSpan[] spans = text.getSpans(0, text.length(), BoundsEllipsisSpan.class);
        assertEquals(1, spans.length);

        mUrlBar.onFocusChanged(
                /* focused= */ true,
                /* direction= */ View.FOCUS_DOWN,
                /* previouslyFocusedRect= */ null);
        spans = text.getSpans(0, text.length(), BoundsEllipsisSpan.class);
        assertEquals(0, spans.length);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testLimitDisplayableLength_BoundsEllipsisAtEnd() {
        mUrlBar.setBoundsEllipsisEnabled(true);
        mUrlBar.onFocusChanged(
                /* focused= */ false,
                /* direction= */ View.FOCUS_DOWN,
                /* previouslyFocusedRect= */ null);
        mUrlBar.setText(SUPER_LONG_URL);

        Editable text = mUrlBar.getText();
        EllipsisSpan[] spans = text.getSpans(0, text.length(), EllipsisSpan.class);
        assertNotNull(spans);
        assertEquals(1, spans.length);

        int spanStart = text.getSpanStart(spans[0]);
        assertTrue(spanStart >= 1000);
    }

    @Test
    public void onTextContextMenuItem_copy_delegateOverrides() {
        focusUrlBar();
        mUrlBar.setText("original text");
        mUrlBar.setSelection(0, 8);
        doReturn("override text")
                .when(mTextContextMenuDelegate)
                .getReplacementCutCopyText(eq("original text"), any());

        assertTrue(mUrlBar.onTextContextMenuItem(android.R.id.copy));

        verify(mClipboard).setText("override text");
        assertEquals("original text", mUrlBar.getText().toString());
    }

    @Test
    public void onTextContextMenuItem_cut_delegateOverrides() {
        focusUrlBar();
        mUrlBar.setText("original text");
        mUrlBar.setSelection(0, 8);
        doReturn("override text")
                .when(mTextContextMenuDelegate)
                .getReplacementCutCopyText(eq("original text"), any());

        assertTrue(mUrlBar.onTextContextMenuItem(android.R.id.cut));

        verify(mClipboard).setText("override text");
        assertEquals(" text", mUrlBar.getText().toString());
    }

    @Test
    public void onTextContextMenuItem_copy_delegateDoesNotOverride() {
        focusUrlBar();
        mUrlBar.setText("original text");
        mUrlBar.setSelection(0, 8);
        doReturn(null).when(mTextContextMenuDelegate).getReplacementCutCopyText(any(), any());

        mUrlBar.onTextContextMenuItem(android.R.id.copy);
        // Expect control to be passed to TextView.
        verify(mClipboard, never()).setText(any());
    }

    @Test
    public void onTextContextMenuItem_cut_delegateDoesNotOverride() {
        mUrlBar.setText("original text");
        mUrlBar.setSelection(0, 8);
        doReturn(null).when(mTextContextMenuDelegate).getReplacementCutCopyText(any(), any());

        mUrlBar.onTextContextMenuItem(android.R.id.cut);

        // Expect control to be passed to TextView.
        verify(mClipboard, never()).setText(any());
    }

    @Test
    public void onTextContextMenuItem_copy_reverseSelection_delegateOverrides() {
        focusUrlBar();
        mUrlBar.setText("original text");
        mUrlBar.setSelection(8, 0); // Reverse selection
        doReturn("override text")
                .when(mTextContextMenuDelegate)
                .getReplacementCutCopyText(eq("original text"), any());

        assertTrue(mUrlBar.onTextContextMenuItem(android.R.id.copy));

        // Verify the delegate was called with raw selection indices
        verify(mTextContextMenuDelegate)
                .getReplacementCutCopyText("original text", new TextSelection(8, 0));
    }

    @Test
    public void onTextContextMenuItem_cut_reverseSelection_delegateOverrides() {
        focusUrlBar();
        mUrlBar.setText("original text");
        mUrlBar.setSelection(8, 0); // Reverse selection
        doReturn("override text")
                .when(mTextContextMenuDelegate)
                .getReplacementCutCopyText(eq("original text"), any());

        assertTrue(mUrlBar.onTextContextMenuItem(android.R.id.cut));

        verify(mClipboard).setText("override text");
        assertEquals(" text", mUrlBar.getText().toString());
    }

    @Test
    public void onTextContextMenuItem_shareText_delegateDoesNotOverride() {
        focusUrlBar();
        mUrlBar.setText("original text");
        mUrlBar.setSelection(0, 8);
        doReturn(null).when(mTextContextMenuDelegate).getReplacementCutCopyText(any(), any());

        assertTrue(mUrlBar.onTextContextMenuItem(android.R.id.shareText));

        verify(mUrlBarDelegate).shareText("original");
    }

    @Test
    public void onTextContextMenuItem_shareText_delegateOverrides() {
        focusUrlBar();
        mUrlBar.setText("original text");
        mUrlBar.setSelection(0, 8);
        doReturn("https://override.text")
                .when(mTextContextMenuDelegate)
                .getReplacementCutCopyText(eq("original text"), any());

        assertTrue(mUrlBar.onTextContextMenuItem(android.R.id.shareText));

        verify(mUrlBarDelegate).shareText("https://override.text");
    }

    @Test
    public void onTextContextMenuItem_shareText_reverseSelection() {
        focusUrlBar();
        mUrlBar.setText("original text");
        mUrlBar.setSelection(8, 0); // Reverse selection
        doReturn(null).when(mTextContextMenuDelegate).getReplacementCutCopyText(any(), any());

        assertTrue(mUrlBar.onTextContextMenuItem(android.R.id.shareText));

        verify(mTextContextMenuDelegate)
                .getReplacementCutCopyText("original text", new TextSelection(8, 0));
        verify(mUrlBarDelegate).shareText("original");
    }

    @Test
    public void onTextContextMenuItem_paste_reverseSelection() {
        focusUrlBar();
        mUrlBar.setText("original text");
        mUrlBar.setSelection(8, 0); // Reverse selection
        doReturn("pasted").when(mTextContextMenuDelegate).getTextToPaste();

        assertTrue(mUrlBar.onTextContextMenuItem(android.R.id.paste));

        assertEquals("pasted text", mUrlBar.getText().toString());
        assertEquals(6, mUrlBar.getSelectionStart());
        assertEquals(6, mUrlBar.getSelectionEnd());
    }

    @Test
    public void onTextContextMenuItem_pasteAndGo() {
        focusUrlBar();
        mUrlBar.setText("original text");
        mUrlBar.setSelection(0, 8);
        doReturn("pasted url").when(mTextContextMenuDelegate).getTextToPaste();

        assertTrue(mUrlBar.onTextContextMenuItem(R.id.url_bar_paste_and_go));

        assertEquals("pasted url", mUrlBar.getText().toString());
        assertEquals(10, mUrlBar.getSelectionStart());
        assertEquals(10, mUrlBar.getSelectionEnd());
        verify(mUrlBarDelegate).onPerformPasteAndGo("pasted url");
    }

    @Test
    public void onTextContextMenuItem_pasteAndGo_unfocused() {
        mUrlBar.clearFocus();
        mUrlBar.setText("original text");
        doReturn("pasted").when(mTextContextMenuDelegate).getTextToPaste();

        assertTrue(mUrlBar.onTextContextMenuItem(R.id.url_bar_paste_and_go));

        assertEquals("original text", mUrlBar.getText().toString());
        verify(mUrlBarDelegate, never()).onPerformPasteAndGo(any());
    }

    @Test
    public void onTextContextMenuItem_pasteAndGo_noTextToPaste() {
        focusUrlBar();
        mUrlBar.setText("original text");
        doReturn(null).when(mTextContextMenuDelegate).getTextToPaste();

        assertTrue(mUrlBar.onTextContextMenuItem(R.id.url_bar_paste_and_go));

        assertEquals("original text", mUrlBar.getText().toString());
        verify(mUrlBarDelegate, never()).onPerformPasteAndGo(any());
    }

    @Test
    public void onTextContextMenuItem_delete() {
        mUrlBar.setText("original text");
        mUrlBar.setSelection(0, 8);

        assertTrue(mUrlBar.onTextContextMenuItem(R.id.url_bar_delete));

        assertEquals(" text", mUrlBar.getText().toString());
    }

    @Test
    public void onTextContextMenuItem_delete_reverseSelection() {
        mUrlBar.setText("original text");
        mUrlBar.setSelection(8, 0);

        assertTrue(mUrlBar.onTextContextMenuItem(R.id.url_bar_delete));

        assertEquals(" text", mUrlBar.getText().toString());
    }

    @Test
    public void onTextContextMenuItem_manageSearchEngines() {
        mUrlBar.setManageSearchEnginesCallback(mRunnable);
        assertTrue(mUrlBar.onTextContextMenuItem(R.id.url_bar_manage_search_engines));
        verify(mRunnable).run();
    }

    @Test
    public void testClearTextSelection() {
        mUrlBar.setText("test selection");
        focusUrlBar();
        mUrlBar.setSelection(0, 4);
        assertEquals(0, mUrlBar.getSelectionStart());
        assertEquals(4, mUrlBar.getSelectionEnd());

        mUrlBar.clearTextSelection();

        // Selection should be collapsed to the end of the previous selection (4).
        assertEquals(4, mUrlBar.getSelectionStart());
        assertEquals(4, mUrlBar.getSelectionEnd());
    }

    @Test
    public void testWindowFocusChanged_keyboardSuppressed() {
        KeyboardVisibilityDelegate.setInstanceForTesting(mKeyboardVisibilityDelegate);

        focusUrlBar();
        doReturn(true).when(mUrlBarDelegate).isKeyboardSuppressed();

        mUrlBar.onWindowFocusChanged(/* hasWindowFocus= */ true);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        verify(mKeyboardVisibilityDelegate, never()).showKeyboard(any());
    }

    @Test
    public void testWindowFocusChanged_keyboardNotSuppressed() {
        KeyboardVisibilityDelegate.setInstanceForTesting(mKeyboardVisibilityDelegate);

        focusUrlBar();
        doReturn(false).when(mUrlBarDelegate).isKeyboardSuppressed();

        mUrlBar.onWindowFocusChanged(/* hasWindowFocus= */ true);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        verify(mKeyboardVisibilityDelegate).showKeyboard(mUrlBar);
    }

    @Test
    public void testCursorVisibility_WindowFocusChanges() {
        measureAndLayoutUrlBar();
        focusUrlBar();

        // Window gains focus
        mController.windowFocusChanged(true);
        mUrlBar.setCursorVisible(true);
        assertTrue(mUrlBar.isCursorVisible());

        // Window loses focus
        mController.windowFocusChanged(false);
        assertFalse(mUrlBar.isCursorVisible());

        // Window gains focus again
        mController.windowFocusChanged(true);
        assertTrue(mUrlBar.isCursorVisible());
    }

    @Test
    public void testCursorVisibility_WindowFocusGained_NotFocused() {
        mUrlBar.setAllowFocus(false);
        mController.windowFocusChanged(false);
        mUrlBar.setCursorVisible(true);
        assertFalse(mUrlBar.isCursorVisible());

        mController.windowFocusChanged(true);
        assertFalse(mUrlBar.isCursorVisible());
    }

    @Test
    public void testCursorVisibility_SetVisible_NoWindowFocus() {
        measureAndLayoutUrlBar();
        focusUrlBar();
        mController.windowFocusChanged(false);

        mUrlBar.setCursorVisible(true);
        assertFalse(mUrlBar.isCursorVisible());

        mController.windowFocusChanged(true);
        assertTrue(mUrlBar.isCursorVisible());
    }

    @Test
    public void testCursorVisibility_Selected() {
        setUpCursorVisible();

        mUrlBar.setSelected(false);
        assertFalse(mUrlBar.isCursorVisible());

        mUrlBar.setSelected(true);
        assertTrue(mUrlBar.isCursorVisible());
    }

    @Test
    public void testAutocompleteUpdatedOnSelection() {
        mUrlBar.setIgnoreTextChangesForAutocomplete(false);
        mUrlBar.requestFocus();

        // 1. Verify that setting a selection before the autocomplete clears it.
        verifySelectionState(
                "test",
                "ing is fun",
                "foo.com",
                /* selectionStart= */ 1,
                /* selectionEnd= */ 1,
                /* expectedHasAutocomplete= */ false,
                "test",
                "test",
                "foo.com");

        // 2. Verify that setting a selection range before the autocomplete clears it.
        verifySelectionState(
                "test",
                "ing is fun",
                "foo.com",
                /* selectionStart= */ 0,
                /* selectionEnd= */ 4,
                /* expectedHasAutocomplete= */ false,
                "test",
                "test",
                "foo.com");

        // 3. Verify that setting a selection range that covers a portion of the non-autocomplete
        // and autocomplete text does not delete the autocomplete text.
        verifySelectionState(
                "test",
                "ing_is_fun",
                "foo.com",
                /* selectionStart= */ 2,
                /* selectionEnd= */ 5,
                /* expectedHasAutocomplete= */ false,
                "testing_is_fun",
                "testing_is_fun",
                "foo.com");

        // 4. Verify that setting a selection range that over the entire string does not delete
        // the autocomplete text.
        verifySelectionState(
                "test",
                "ing_is_fun",
                "foo.com",
                /* selectionStart= */ 0,
                /* selectionEnd= */ 14,
                /* expectedHasAutocomplete= */ false,
                "testing_is_fun",
                "testing_is_fun",
                "foo.com");

        // 5. Verify that setting a selection at the end of the text does not delete the
        // autocomplete text.
        verifySelectionState(
                "test",
                "ing_is_fun",
                "foo.com",
                /* selectionStart= */ 14,
                /* selectionEnd= */ 14,
                /* expectedHasAutocomplete= */ false,
                "testing_is_fun",
                "testing_is_fun",
                "foo.com");

        // 6. Verify that setting a selection in the middle of the autocomplete text does not delete
        // the autocomplete text.
        verifySelectionState(
                "test",
                "ing_is_fun",
                "foo.com",
                /* selectionStart= */ 9,
                /* selectionEnd= */ 9,
                /* expectedHasAutocomplete= */ false,
                "testing_is_fun",
                "testing_is_fun",
                "foo.com");

        // 7. Verify that setting a selection range in the middle of the autocomplete text does not
        // delete the autocomplete text.
        verifySelectionState(
                "test",
                "ing_is_fun",
                "foo.com",
                /* selectionStart= */ 8,
                /* selectionEnd= */ 11,
                /* expectedHasAutocomplete= */ false,
                "testing_is_fun",
                "testing_is_fun",
                "foo.com");

        // 8. Select autocomplete text.
        verifySelectionState(
                "test",
                "ing_is_fun",
                "foo.com",
                /* selectionStart= */ 4,
                /* selectionEnd= */ 14,
                /* expectedHasAutocomplete= */ false,
                "testing_is_fun",
                "testing_is_fun",
                "foo.com");
    }

    @Test
    public void testMultilineMaxLines() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        // Recreate avoiding the spy, otherwise cannot trigger the first draw runnable.
        inflateAndSharedSetupUrlBar();
        measureLayoutAndTriggerFirstDraw();

        assertEquals(UrlBar.MULTILINE_EDIT_MAX_LINES, mUrlBar.getMaxLines());
    }

    @Test
    public void testMultilineMaxLines_desktop() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        // Recreate avoiding the spy, otherwise cannot trigger the first draw runnable.
        inflateAndSharedSetupUrlBar();
        measureLayoutAndTriggerFirstDraw();

        assertEquals(UrlBar.DESKTOP_MULTILINE_EDIT_MAX_LINES, mUrlBar.getMaxLines());
    }

    @Test
    public void testOnTouchEvent_UnfocusedSpanRemovedOnTouchDown() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);

        mUrlBar.onFocusChanged(
                /* focused= */ false, /* direction= */ 0, /* previouslyFocusedRect= */ null);
        assertFalse(mUrlBar.isFocused());

        String url = SHORT_DOMAIN + LONG_PATH;
        mUrlBar.setTextWithTruncation(url, ScrollType.SCROLL_TO_TLD, SHORT_DOMAIN.length());

        Editable text = mUrlBar.getText();
        BoundsEllipsisSpan[] spansBefore =
                text.getSpans(0, text.length(), BoundsEllipsisSpan.class);
        assertEquals(1, spansBefore.length);
        assertEquals(NUMBER_OF_VISIBLE_CHARACTERS, text.getSpanStart(spansBefore[0]));
        assertEquals(url.length(), text.getSpanEnd(spansBefore[0]));

        mUrlBar.onTouchEvent(
                MotionEvent.obtain(
                        /* downTime= */ 0,
                        /* eventTime= */ 0,
                        MotionEvent.ACTION_DOWN,
                        /* x= */ 0,
                        /* y= */ 0,
                        /* metaState= */ 0));

        BoundsEllipsisSpan[] spansAfter = text.getSpans(0, text.length(), BoundsEllipsisSpan.class);
        assertEquals(0, spansAfter.length);
    }

    @Test
    public void testOnTouchEvent_VeryLongUrlReTruncatedOnTouchDown() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);

        mUrlBar.onFocusChanged(
                /* focused= */ false, /* direction= */ 0, /* previouslyFocusedRect= */ null);
        assertFalse(mUrlBar.isFocused());

        mUrlBar.setTextWithTruncation(SUPER_LONG_URL, ScrollType.SCROLL_TO_TLD, 10);
        Editable text = mUrlBar.getText();
        BoundsEllipsisSpan[] spansBefore =
                text.getSpans(0, text.length(), BoundsEllipsisSpan.class);

        mUrlBar.onTouchEvent(
                MotionEvent.obtain(
                        /* downTime= */ 0,
                        /* eventTime= */ 0,
                        MotionEvent.ACTION_DOWN,
                        /* x= */ 0,
                        /* y= */ 0,
                        /* metaState= */ 0));

        EllipsisSpan[] spansAfter = text.getSpans(0, text.length(), EllipsisSpan.class);
        assertEquals(1, spansAfter.length);

        int spanStart = text.getSpanStart(spansAfter[0]);
        int spanEnd = text.getSpanEnd(spansAfter[0]);
        // SUPER_LONG_URL should still be truncated for performance.
        assertTrue(spanStart > NUMBER_OF_VISIBLE_CHARACTERS);
        assertEquals(SUPER_LONG_URL.length() - (MAX_DISPLAYABLE_LENGTH / 2), spanEnd);
    }

    @Test
    public void testSetTextWithTruncation_identicalText_noReset() {
        mUrlBar.setText("hello");
        Editable textBefore = mUrlBar.getText();
        mUrlBar.setTextWithTruncation("hello", ScrollType.SCROLL_TO_TLD, 5);
        Editable textAfter = mUrlBar.getText();
        assertSame(textBefore, textAfter);
    }

    @Test
    public void testSetTextWithTruncation_identicalUrlEmphasis_noReset() {
        SpannableStringBuilder firstText = new SpannableStringBuilder("hello");
        firstText.setSpan(
                new UrlEmphasisColorSpan(Color.BLACK),
                0,
                firstText.length(),
                Editable.SPAN_INCLUSIVE_EXCLUSIVE);
        mUrlBar.setText(firstText);
        Editable textBefore = mUrlBar.getText();

        SpannableStringBuilder secondText = new SpannableStringBuilder("hello");
        secondText.setSpan(
                new UrlEmphasisColorSpan(Color.BLACK),
                0,
                secondText.length(),
                Editable.SPAN_INCLUSIVE_EXCLUSIVE);
        mUrlBar.setTextWithTruncation(secondText, ScrollType.SCROLL_TO_TLD, 5);

        assertSame(textBefore, mUrlBar.getText());
    }

    @Test
    public void testSetTextWithTruncation_identicalLongFocusedText_noReset() {
        mUrlBar.onFocusChanged(
                /* focused= */ true, /* direction= */ 0, /* previouslyFocusedRect= */ null);
        mUrlBar.setText(SUPER_LONG_URL);
        Editable textBefore = mUrlBar.getText();
        assertEquals(1, textBefore.getSpans(0, textBefore.length(), EllipsisSpan.class).length);

        mUrlBar.setTextWithTruncation(
                SUPER_LONG_URL, ScrollType.SCROLL_TO_TLD, SHORT_DOMAIN.length());

        assertSame(textBefore, mUrlBar.getText());
    }

    @Test
    public void testSetTextWithTruncation_sameTextDifferentUrlEmphasis_updatesText() {
        SpannableStringBuilder blackText = new SpannableStringBuilder("hello");
        blackText.setSpan(
                new UrlEmphasisColorSpan(Color.BLACK),
                0,
                blackText.length(),
                Editable.SPAN_INCLUSIVE_EXCLUSIVE);
        mUrlBar.setText(blackText);

        SpannableStringBuilder whiteText = new SpannableStringBuilder("hello");
        whiteText.setSpan(
                new UrlEmphasisColorSpan(Color.WHITE),
                0,
                whiteText.length(),
                Editable.SPAN_INCLUSIVE_EXCLUSIVE);
        mUrlBar.setTextWithTruncation(whiteText, ScrollType.SCROLL_TO_TLD, 5);

        Editable textAfter = mUrlBar.getText();
        UrlEmphasisColorSpan[] spans =
                textAfter.getSpans(0, textAfter.length(), UrlEmphasisColorSpan.class);
        assertEquals(1, spans.length);
        assertEquals(Color.WHITE, spans[0].getForegroundColor());
    }

    @Test
    public void testSetTextWithTruncation_sameTextWithoutUrlEmphasis_updatesText() {
        SpannableStringBuilder emphasizedText = new SpannableStringBuilder("hello");
        emphasizedText.setSpan(
                new UrlEmphasisColorSpan(Color.BLACK),
                0,
                emphasizedText.length(),
                Editable.SPAN_INCLUSIVE_EXCLUSIVE);
        mUrlBar.setText(emphasizedText);

        mUrlBar.setTextWithTruncation("hello", ScrollType.SCROLL_TO_TLD, 5);

        Editable textAfter = mUrlBar.getText();
        assertEquals(
                0, textAfter.getSpans(0, textAfter.length(), UrlEmphasisColorSpan.class).length);
    }

    @Test
    public void testBringPointIntoView_unfocused_suppressedByDefault() {
        mUrlBar.onFocusChanged(false, 0, null);
        mUrlBar.setText("https://example.com");

        assertFalse(mUrlBar.bringPointIntoView(5));
    }

    @Test
    public void testBringPointIntoView_unfocused_pointerDragWithoutSelection_suppressed() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        mUrlBar.onFocusChanged(false, 0, null);
        mUrlBar.setText("https://example.com");

        // Touch down activates pointer drag.
        mUrlBar.onTouchEvent(MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 0, 0, 0));
        mUrlBar.setSelection(5, 5);

        assertFalse(mUrlBar.bringPointIntoView(5));
    }

    @Test
    public void testBringPointIntoView_unfocused_pointerDragWithSelection_allowed() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        mUrlBar.onFocusChanged(false, 0, null);
        mUrlBar.setText("https://example.com");

        // Touch down activates pointer drag, and non-empty selection allows drag-scrolling.
        mUrlBar.onTouchEvent(MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 0, 0, 0));
        mUrlBar.setSelection(0, 5);

        mUrlBar.bringPointIntoView(5);
    }

    @Test
    public void testBringPointIntoView_focused_selectAll_suppressed() {
        String text = "https://example.com";
        mUrlBar.onFocusChanged(true, 0, null);
        mUrlBar.setText(text);
        mUrlBar.setSelection(0, text.length());

        assertFalse(mUrlBar.bringPointIntoView(5));
    }

    @Test
    public void testBringPointIntoView_focused_partialSelection_allowed() {
        mUrlBar.onFocusChanged(true, 0, null);
        mUrlBar.setText("https://example.com");
        mUrlBar.setSelection(0, 5);

        mUrlBar.bringPointIntoView(5);
    }

    @Test
    public void testBringPointIntoView_focused_emptyText_allowed() {
        mUrlBar.onFocusChanged(true, 0, null);
        mUrlBar.setText("");
        mUrlBar.setSelection(0, 0);

        mUrlBar.bringPointIntoView(0);
    }

    @Test
    public void testTextWidth_withShortTextAndHintFallback() {
        mUrlBar.setText("");
        mUrlBar.setHint("Search or type URL");
        int hintWidth = mUrlBar.getTextWidth();
        assertTrue(hintWidth > 0);

        mUrlBar.setText("https://google.com");
        int textWidth = mUrlBar.getTextWidth();
        assertTrue(textWidth > 0);
    }

    @Test
    public void testTextWidth_ignoresBoundsEllipsisSpanToPreventLayoutLoop() {
        String text = "https://example.com/a_fairly_long_url_that_exceeds_screen_width";
        mUrlBar.setText(text);
        int unspannedWidth = mUrlBar.getTextWidth();

        SpannableStringBuilder spannable = new SpannableStringBuilder(text);
        spannable.setSpan(
                BoundsEllipsisSpan.INSTANCE, 10, text.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        mUrlBar.setText(spannable);
        int widthWithSpan = mUrlBar.getTextWidth();

        assertEquals(unspannedWidth, widthWithSpan);
    }

    @Test
    public void testTextWidth_doesNotShapeTextLongerThanMeasurementLimit() {
        mUrlBar.setText(SUPER_LONG_URL);

        mUrlBar.getTextWidth();

        verify(mPaint, never()).measureText(anyString());
    }

    @Test
    public void testTextWidth_measuresTextAtMeasurementLimitExactly() {
        String text = "a".repeat(UrlBar.MAX_URL_LENGTH_FOR_MEASUREMENT);
        mUrlBar.setText(text);

        // The stubbed paint reports 10px per character.
        assertEquals(text.length() * 10, mUrlBar.getTextWidth());
    }

    @Test
    public void testTextWidth_reportsCeilingForTextLongerThanMeasurementLimit() {
        mUrlBar.setText("a".repeat(UrlBar.MAX_URL_LENGTH_FOR_MEASUREMENT + 1));

        assertEquals(UrlBar.MAX_REPORTED_TEXT_WIDTH_PX, mUrlBar.getTextWidth());
    }

    @Test
    public void testTextWidth_cachingAndInvalidation() {
        mUrlBar.setText("https://google.com");
        int initialWidth = mUrlBar.getTextWidth();
        assertEquals(initialWidth, mUrlBar.getTextWidth());
        verify(mPaint).measureText("https://google.com");

        mUrlBar.setText("https://chromium.org/subpath");
        int newWidth = mUrlBar.getTextWidth();
        assertTrue(newWidth > initialWidth);
        verify(mPaint).measureText("https://chromium.org/subpath");
    }

    @Test
    public void testMultilineExit_resetsVerticalScroll() {
        focusUrlBar();
        mUrlBar.setAllowMultilineInput(true);
        mUrlBar.setInputIsMultilineEligible(true);
        assertFalse(mUrlBar.isHorizontallyScrollable());

        mUrlBar.setScrollY(48);
        mUrlBar.setAllowMultilineInput(false);
        assertTrue(mUrlBar.isHorizontallyScrollable());
        assertEquals(0, mUrlBar.getScrollY());
    }

    @Test
    public void onCreateInputConnection_naturalTextIme() {
        focusUrlBar();
        mUrlBar.setUseNaturalTextIme(true);
        assertFalse(mUrlBar.shouldAutocomplete());
        var info = new EditorInfo();
        mUrlBar.onCreateInputConnection(info);
        assertEquals(0, info.inputType & EditorInfo.TYPE_TEXT_VARIATION_URI);
        assertEquals(0, info.inputType & EditorInfo.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        assertEquals(
                EditorInfo.TYPE_TEXT_FLAG_AUTO_CORRECT,
                info.inputType & EditorInfo.TYPE_TEXT_FLAG_AUTO_CORRECT);
        assertEquals(
                EditorInfo.TYPE_TEXT_FLAG_CAP_SENTENCES,
                info.inputType & EditorInfo.TYPE_TEXT_FLAG_CAP_SENTENCES);
        assertEquals(
                TextUtils.getCapsMode(
                        mUrlBar.getText(), mUrlBar.getSelectionStart(), info.inputType),
                info.initialCapsMode);
        assertEquals(0, info.inputType & EditorInfo.TYPE_TEXT_FLAG_MULTI_LINE);

        mUrlBar.setUseNaturalTextIme(false);
        var urlInfo = new EditorInfo();
        mUrlBar.onCreateInputConnection(urlInfo);
        assertEquals(
                EditorInfo.TYPE_TEXT_VARIATION_URI,
                urlInfo.inputType & EditorInfo.TYPE_TEXT_VARIATION_URI);
        assertEquals(0, urlInfo.inputType & EditorInfo.TYPE_TEXT_FLAG_AUTO_CORRECT);
    }

    private static class MeasuringPaint extends TextPaint {
        float mWidth;
        int mMeasureCount;

        @Override
        public float measureText(String text) {
            assertEquals(EllipsisSpan.ELLIPSIS, text);
            mMeasureCount++;
            return mWidth;
        }
    }

    @Test
    public void testEllipsisSpan_cachesMeasuredWidthByTextSize() {
        EllipsisSpan span = new EllipsisSpan();
        MeasuringPaint paint = new MeasuringPaint();
        paint.setTextSize(16f);
        paint.mWidth = 12.3f;

        assertEquals(13, span.getSize(paint, "text", 0, 1, null));
        assertEquals(13, span.getSize(paint, "text", 0, 1, null));
        assertEquals(1, paint.mMeasureCount);

        paint.setTextSize(24f);
        paint.mWidth = 18.1f;
        assertEquals(19, span.getSize(paint, "text", 0, 1, null));
        assertEquals(19, span.getSize(paint, "text", 0, 1, null));
        assertEquals(2, paint.mMeasureCount);

        paint.setTextSize(16f);
        assertEquals(13, span.getSize(paint, "text", 0, 1, null));
        assertEquals(2, paint.mMeasureCount);
    }

    @Test
    public void testEllipsisSpan_invalidatesCacheOnTypefaceChange() {
        EllipsisSpan span = new EllipsisSpan();
        MeasuringPaint paint = new MeasuringPaint();
        paint.setTextSize(16f);
        paint.mWidth = 12.3f;
        assertEquals(13, span.getSize(paint, "text", 0, 1, null));

        paint.setTextSize(24f);
        paint.mWidth = 18.1f;
        assertEquals(19, span.getSize(paint, "text", 0, 1, null));
        assertEquals(2, paint.mMeasureCount);

        paint.setTypeface(Typeface.MONOSPACE);
        paint.mWidth = 15.0f;
        assertEquals(15, span.getSize(paint, "text", 0, 1, null));
        assertEquals(3, paint.mMeasureCount);

        paint.setTextSize(16f);
        paint.mWidth = 14.0f;
        assertEquals(14, span.getSize(paint, "text", 0, 1, null));
        assertEquals(4, paint.mMeasureCount);

        paint.setTypeface(null);
        paint.mWidth = 12.3f;
        assertEquals(13, span.getSize(paint, "text", 0, 1, null));
        assertEquals(5, paint.mMeasureCount);
    }

    @Test
    public void testEllipsisSpan_invalidatesCacheOnTextLocaleChange() {
        EllipsisSpan span = new EllipsisSpan();
        MeasuringPaint paint = new MeasuringPaint();
        paint.setTextSize(16f);
        paint.mWidth = 12.3f;
        assertEquals(13, span.getSize(paint, "text", 0, 1, null));
        assertEquals(1, paint.mMeasureCount);

        paint.setTextLocales(LocaleList.forLanguageTags("ar"));
        paint.mWidth = 14.5f;
        assertEquals(15, span.getSize(paint, "text", 0, 1, null));
        assertEquals(15, span.getSize(paint, "text", 0, 1, null));
        assertEquals(2, paint.mMeasureCount);
    }

    @Test
    public void testSetEllipsize_rejectsDisallowedTruncation() {
        for (TextUtils.TruncateAt disallowed :
                new TextUtils.TruncateAt[] {
                    TextUtils.TruncateAt.START,
                    TextUtils.TruncateAt.MIDDLE,
                    TextUtils.TruncateAt.MARQUEE
                }) {
            if (BuildConfig.ENABLE_ASSERTS) {
                assertThrows(AssertionError.class, () -> mUrlBar.setEllipsize(disallowed));
            } else {
                mUrlBar.setEllipsize(disallowed);
                assertEquals(TextUtils.TruncateAt.END, mUrlBar.getEllipsize());
            }
        }
        mUrlBar.setEllipsize(TextUtils.TruncateAt.END);
        assertEquals(TextUtils.TruncateAt.END, mUrlBar.getEllipsize());
        mUrlBar.setEllipsize(null);
        assertNull(mUrlBar.getEllipsize());
    }

    @Test
    public void testAccessibilityNodeInfo_usesFallbackHintWhenVisualHintEmpty() {
        mUrlBar.setText("");
        mUrlBar.setHint("");
        mUrlBar.setAccessibilityHintText("Search DuckDuckGo or type URL");

        AccessibilityNodeInfo info = mUrlBar.createAccessibilityNodeInfo();

        assertEquals("", mUrlBar.getHint());
        assertTrue(TextUtils.isEmpty(info.getText()));
        assertEquals("Search DuckDuckGo or type URL", info.getHintText());
        assertFalse(info.isShowingHintText());
    }

    @Test
    public void testAccessibilityNodeInfo_usesFallbackHintWhenVisualHintNullWithText() {
        mUrlBar.setText("https://example.com");
        mUrlBar.setHint(null);
        mUrlBar.setAccessibilityHintText("Search DuckDuckGo or type URL");

        AccessibilityNodeInfo info = mUrlBar.createAccessibilityNodeInfo();

        assertEquals("https://example.com", info.getText().toString());
        assertEquals("Search DuckDuckGo or type URL", info.getHintText());
        assertFalse(info.isShowingHintText());
    }

    @Test
    public void testAccessibilityNodeInfo_preservesNonEmptyVisualHint() {
        mUrlBar.setText("");
        mUrlBar.setHint("Visual hint");
        mUrlBar.setAccessibilityHintText("Fallback hint");

        AccessibilityNodeInfo info = mUrlBar.createAccessibilityNodeInfo();

        assertEquals("Visual hint", info.getHintText());
        assertTrue(info.isShowingHintText());
    }

    @Test
    public void testAccessibilityNodeInfo_clearsFallbackHintWhenNull() {
        mUrlBar.setText("");
        mUrlBar.setHint("");
        mUrlBar.setAccessibilityHintText("Search DuckDuckGo or type URL");
        mUrlBar.setAccessibilityHintText(null);

        AccessibilityNodeInfo info = mUrlBar.createAccessibilityNodeInfo();

        assertTrue(TextUtils.isEmpty(info.getHintText()));
    }

    @Test
    public void keyEvents_shiftF10OpensContextMenuWithAiMode() {
        enableAiModeContextMenuItem();

        KeyEvent event = createKeyDownEvent(KeyEvent.KEYCODE_F10, KeyEvent.META_SHIFT_ON);
        assertTrue(mUrlBar.onKeyDown(KeyEvent.KEYCODE_F10, event));
        assertEquals(1, mUrlBar.mShowContextMenuCallCount);
        assertTrue(hasContextMenuItem(R.id.url_bar_always_show_ai_mode));
    }

    @Test
    public void keyEvents_menuKeyFromAlphabeticKeyboardOpensContextMenu() {
        KeyEventUtils.setIsFromAlphabeticKeyboardForTesting(true);
        enableAiModeContextMenuItem();

        KeyEvent event = createKeyDownEvent(KeyEvent.KEYCODE_MENU);
        assertTrue(mUrlBar.onKeyDown(KeyEvent.KEYCODE_MENU, event));
        assertEquals(1, mUrlBar.mShowContextMenuCallCount);
        assertTrue(hasContextMenuItem(R.id.url_bar_always_show_ai_mode));
    }

    @Test
    public void keyEvents_ignoredContextMenuShortcutsDoNotOpenMenu() {
        enableAiModeContextMenuItem();

        assertFalse(
                mUrlBar.onKeyDown(KeyEvent.KEYCODE_F10, createKeyDownEvent(KeyEvent.KEYCODE_F10)));
        assertFalse(
                mUrlBar.onKeyDown(
                        KeyEvent.KEYCODE_F10,
                        createKeyDownEvent(
                                KeyEvent.KEYCODE_F10,
                                KeyEvent.META_SHIFT_ON | KeyEvent.META_CTRL_ON)));
        assertFalse(
                mUrlBar.onKeyDown(
                        KeyEvent.KEYCODE_F10,
                        createKeyDownEvent(
                                KeyEvent.KEYCODE_F10, KeyEvent.META_SHIFT_ON, /* repeat= */ 1)));

        KeyEventUtils.setIsFromAlphabeticKeyboardForTesting(false);
        assertFalse(
                mUrlBar.onKeyDown(
                        KeyEvent.KEYCODE_MENU, createKeyDownEvent(KeyEvent.KEYCODE_MENU)));
        KeyEventUtils.setIsFromAlphabeticKeyboardForTesting(true);
        assertFalse(
                mUrlBar.onKeyDown(
                        KeyEvent.KEYCODE_MENU,
                        createKeyDownEvent(KeyEvent.KEYCODE_MENU, KeyEvent.META_CTRL_ON)));
        assertFalse(
                mUrlBar.onKeyDown(
                        KeyEvent.KEYCODE_MENU,
                        createKeyDownEvent(
                                KeyEvent.KEYCODE_MENU, /* metaState= */ 0, /* repeat= */ 1)));
        assertEquals(0, mUrlBar.mShowContextMenuCallCount);
    }

    @Test
    public void keyEvents_shiftF10NotConsumedWhenMenuNotShownOrDisabledOrDetached() {
        KeyEvent event = createKeyDownEvent(KeyEvent.KEYCODE_F10, KeyEvent.META_SHIFT_ON);

        // When showContextMenu returns false, onKeyDown does not consume the key.
        mUrlBar.mOverrideShowContextMenuResult = true;
        mUrlBar.mShowContextMenuResult = false;
        assertFalse(mUrlBar.onKeyDown(KeyEvent.KEYCODE_F10, event));
        assertEquals(1, mUrlBar.mShowContextMenuCallCount);
        mUrlBar.mOverrideShowContextMenuResult = false;

        // Disabled UrlBar does not attempt to show the context menu.
        enableAiModeContextMenuItem();
        mUrlBar.setEnabled(false);
        assertFalse(mUrlBar.onKeyDown(KeyEvent.KEYCODE_F10, event));
        assertEquals(1, mUrlBar.mShowContextMenuCallCount);

        // Detached UrlBar does not attempt to show the context menu (avoids parent NPE).
        mUrlBar.setEnabled(true);
        ((FrameLayout) mUrlBar.getParent()).removeView(mUrlBar);
        assertFalse(mUrlBar.onKeyDown(KeyEvent.KEYCODE_F10, event));
        assertEquals(1, mUrlBar.mShowContextMenuCallCount);
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    public void keyEvents_shiftF10AnchorsAtCaretAndPreservesSelection() {
        enableAiModeContextMenuItem();
        mUrlBar.mCustomPaint = null;
        mUrlBar.setText("example.com");
        measureAndLayoutUrlBar();
        mUrlBar.setSelection(6);

        KeyEvent event = createKeyDownEvent(KeyEvent.KEYCODE_F10, KeyEvent.META_SHIFT_ON);
        assertTrue(mUrlBar.onKeyDown(KeyEvent.KEYCODE_F10, event));
        assertEquals(6, mUrlBar.getSelectionStart());
        assertEquals(6, mUrlBar.getSelectionEnd());
        float caret6X = mUrlBar.mLastContextMenuX;
        assertTrue(
                mUrlBar.mLastContextMenuY >= 0 && mUrlBar.mLastContextMenuY <= mUrlBar.getHeight());

        // Forward selection [0, 2] anchors at the active end (offset 2, left of offset 6) and
        // preserves selection and selection actions.
        mUrlBar.setSelection(0, 2);
        assertTrue(mUrlBar.onKeyDown(KeyEvent.KEYCODE_F10, event));
        assertTrue(mUrlBar.mLastContextMenuX < caret6X);
        assertEquals(0, mUrlBar.getSelectionStart());
        assertEquals(2, mUrlBar.getSelectionEnd());
        assertTrue(hasContextMenuItem(android.R.id.copy));

        // Backward selection [2, 0] anchors at the active end (offset 0, left of offset 2) and
        // preserves selection direction and selection actions.
        float offset2X = mUrlBar.mLastContextMenuX;
        mUrlBar.setSelection(2, 0);
        assertTrue(mUrlBar.onKeyDown(KeyEvent.KEYCODE_F10, event));
        assertTrue(mUrlBar.mLastContextMenuX < offset2X);
        assertEquals(2, mUrlBar.getSelectionStart());
        assertEquals(0, mUrlBar.getSelectionEnd());
        assertTrue(hasContextMenuItem(android.R.id.copy));
    }

    @Test
    public void showContextMenu_returnsTrueOnlyWhenListMenuShown() {
        assertFalse(mUrlBar.showContextMenu(10f, 10f));
        assertFalse(mUrlBar.showContextMenu());

        enableAiModeContextMenuItem();

        assertTrue(mUrlBar.showContextMenu(10f, 10f));
        assertTrue(mUrlBar.showContextMenu());
    }

    @Test
    public void performLongClick_doesNotShowUrlBarContextMenu() {
        enableAiModeContextMenuItem();
        mUrlBar.setManageSearchEnginesCallback(mRunnable);

        mUrlBar.performLongClick();
        assertFalse(hasContextMenuItem(R.id.url_bar_always_show_ai_mode));
        assertFalse(hasContextMenuItem(R.id.url_bar_manage_search_engines));
    }

    @Test
    @DisableFeatures(UiAndroidFeatures.ANDROID_BOOKMARK_DRAG_EXTERNAL_TARGETS)
    public void onDragEvent_bookmarkDrag_featureDisabled_declined() {
        setUpCursorVisible();
        // A focused UrlBar with a visible cursor accepts other drags via TextView's default
        // handling.
        assertTrue(mUrlBar.onDragEvent(createDragStartedEvent()));

        assertFalse(
                mUrlBar.onDragEvent(
                        createDragStartedEvent(MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_ITEM)));
        assertFalse(
                mUrlBar.onDragEvent(
                        createDragStartedEvent(MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_FOLDER)));
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.ANDROID_BOOKMARK_DRAG_EXTERNAL_TARGETS)
    public void onDragEvent_bookmarkDrag_featureEnabled_usesDefaultHandling() {
        setUpCursorVisible();
        assertTrue(mUrlBar.onDragEvent(createDragStartedEvent()));

        assertTrue(
                mUrlBar.onDragEvent(
                        createDragStartedEvent(MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_ITEM)));
        assertTrue(
                mUrlBar.onDragEvent(
                        createDragStartedEvent(MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_FOLDER)));
    }

    private static DragEvent createDragStartedEvent(String... mimeTypes) {
        return DragEventBuilder.newBuilder()
                .setAction(DragEvent.ACTION_DRAG_STARTED)
                .setClipDescription(new ClipDescription(/* label= */ null, mimeTypes))
                .build();
    }

    private void enableAiModeContextMenuItem() {
        mUrlBar.setShowAiMode(true);
        mUrlBar.setShowAiModeLabel("Always show AI Mode");
        mUrlBar.setShowAiModeCallback(_ -> {});
    }

    private static KeyEvent createKeyDownEvent(int keyCode) {
        return createKeyDownEvent(keyCode, /* metaState= */ 0, /* repeat= */ 0);
    }

    private static KeyEvent createKeyDownEvent(int keyCode, int metaState) {
        return createKeyDownEvent(keyCode, metaState, /* repeat= */ 0);
    }

    private static KeyEvent createKeyDownEvent(int keyCode, int metaState, int repeat) {
        return new KeyEvent(
                /* downTime= */ 0,
                /* eventTime= */ 0,
                KeyEvent.ACTION_DOWN,
                keyCode,
                repeat,
                metaState);
    }

    private boolean hasContextMenuItem(int itemId) {
        UrlBarContextMenuHelper helper = mUrlBar.getContextMenuHelperForTesting();
        assertNotNull(helper);
        ModelList items = helper.getModelListForTesting();
        for (int i = 0; i < items.size(); i++) {
            PropertyModel model = items.get(i).model;
            if (model.containsKey(ListMenuItemProperties.MENU_ITEM_ID)
                    && model.get(ListMenuItemProperties.MENU_ITEM_ID) == itemId) {
                return true;
            }
        }
        return false;
    }

    private InputConnection createInputConnection(EditorInfo info) {
        mUrlBar.onFocusChanged(
                /* focused= */ true, /* direction= */ 0, /* previouslyFocusedRect= */ null);
        InputConnection connection = mUrlBar.onCreateInputConnection(info);
        assertNotNull(connection);
        return connection;
    }

    private List<String> getPrivateImeOptions() {
        var info = new EditorInfo();
        createInputConnection(info);
        if (TextUtils.isEmpty(info.privateImeOptions)) return Collections.emptyList();
        return Arrays.asList(info.privateImeOptions.split(","));
    }

    private static Bundle createDownTimeData(long downTimeMs) {
        var data = new Bundle();
        data.putLong(ImeActionKeyDownSignal.EXTRA_DOWN_TIME_MS, downTimeMs);
        return data;
    }
}
