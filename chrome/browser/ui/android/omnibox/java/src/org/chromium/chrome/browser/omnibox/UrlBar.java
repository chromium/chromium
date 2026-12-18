// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.Typeface;
import android.os.Build;
import android.os.Bundle;
import android.os.LocaleList;
import android.os.SystemClock;
import android.text.Editable;
import android.text.InputType;
import android.text.Layout;
import android.text.Selection;
import android.text.SpannableStringBuilder;
import android.text.TextUtils;
import android.text.method.MetaKeyKeyListener;
import android.text.style.ReplacementSpan;
import android.util.AttributeSet;
import android.util.SparseIntArray;
import android.util.TypedValue;
import android.view.ContextMenu;
import android.view.DragEvent;
import android.view.KeyEvent;
import android.view.Menu;
import android.view.MenuItem;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup.LayoutParams;
import android.view.accessibility.AccessibilityEvent;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.autofill.AutofillManager;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;
import android.view.textclassifier.TextClassifier;
import android.widget.TextView;

import androidx.annotation.IntDef;
import androidx.annotation.Px;
import androidx.annotation.VisibleForTesting;
import androidx.core.text.BidiFormatter;
import androidx.core.text.TextDirectionHeuristicsCompat;
import androidx.core.view.inputmethod.EditorInfoCompat;

import org.chromium.base.Callback;
import org.chromium.base.Log;
import org.chromium.base.MathUtils;
import org.chromium.base.SysUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.metrics.TimingMetric;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.CheckDiscard;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.UrlBarFocusChangeInfo.FocusDirection;
import org.chromium.chrome.browser.toolbar.ToolbarVariationUtils;
import org.chromium.components.browser_ui.share.ShareHelper;
import org.chromium.components.browser_ui.share.ShareHelper.ShareSourceAndroid;
import org.chromium.components.browser_ui.util.FirstDrawDetector;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.components.omnibox.OmniboxFeatures;
import org.chromium.components.omnibox.TextSelection;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.base.Clipboard;
import org.chromium.ui.base.KeyNavigationUtil;
import org.chromium.ui.base.MimeTypeUtils;
import org.chromium.ui.base.UiAndroidFeatureMap;
import org.chromium.ui.base.UiAndroidFeatures;
import org.chromium.ui.display.DisplayAndroid;
import org.chromium.ui.display.DisplayUtil;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.text.Bidi;
import java.text.BreakIterator;
import java.util.Objects;

/** The URL text entry view for the Omnibox. */
@NullMarked
public class UrlBar extends AutocompleteEditText {
    private static final String TAG = "UrlBar";
    private static final String ACCESSIBILITY_WARNING_FORMAT = "%s. %s";

    private static final boolean DEBUG = false;

    // TextView becomes very slow on long strings, so we limit maximum length
    // of what is displayed to the user, see limitDisplayableLength().
    private static final int MAX_DISPLAYABLE_LENGTH = 4000;
    private static final int MAX_DISPLAYABLE_LENGTH_LOW_END = 1000;

    // Stylus handwriting: Setting this ime option instructs stylus writing service to restrict
    // capturing writing events slightly outside the Url bar area. This is needed to prevent stylus
    // handwriting in inputs in web content area that are very close to url bar area, from being
    // committed to Url bar's Edit text. Ex: google.com search field.
    private static final String IME_OPTION_RESTRICT_STYLUS_WRITING_AREA =
            "restrictDirectWritingArea=true";

    // The text must be at least this long to be truncated. Safety measure to prevent accidentally
    // over truncating text for large tablets and external displays. Also, tests can continue to
    // check for text equality, instead of worrying about partial equality with truncated text.
    private static final int MIN_LENGTH_FOR_TRUNCATION = 100;

    // Longest text handed to the text shaper by getTextWidth(). Shaping arbitrarily long URLs on
    // the UI thread stalls layout and triggers HarfBuzz sanitization ANRs, so longer text is not
    // measured at all and is reported as MAX_REPORTED_TEXT_WIDTH_PX wide.
    @VisibleForTesting /* package */ static final int MAX_URL_LENGTH_FOR_MEASUREMENT = 150;

    // Ceiling for the width getTextWidth() reports, and the width it reports for text it does not
    // measure. Callers add padding to the result, so it must stay well clear of Integer.MAX_VALUE.
    // Any value far beyond the widest conceivable display signals overflow just as well, so the
    // exact ceiling is unimportant.
    @VisibleForTesting /* package */ static final int MAX_REPORTED_TEXT_WIDTH_PX = 1_000_000;

    @VisibleForTesting static final int MULTILINE_EDIT_MAX_LINES = 5;
    @VisibleForTesting static final int DESKTOP_MULTILINE_EDIT_MAX_LINES = 8;

    /**
     * The text direction of the URL or query: LAYOUT_DIRECTION_LOCALE, LAYOUT_DIRECTION_LTR, or
     * LAYOUT_DIRECTION_RTL.
     */
    private int mUrlDirection;

    private @Nullable UrlBarDelegate mUrlBarDelegate;
    // Waits for IME to settle and commit text. Used for driving autocomplete suggestions.
    private @Nullable Callback<String> mTextChangeListener;
    // Listens for each raw text change to drive site-search triggering.
    private @Nullable Callback<UrlBarTextChangeInfo> mRichTextChangeListener;
    private @Nullable Callback<UrlBarFocusChangeInfo> mFocusChangeCallback;
    private @Nullable OnKeyListener mKeyDownListener;
    private @Nullable UrlBarTextContextMenuDelegate mTextContextMenuDelegate;
    private @Nullable Callback<Integer> mUrlDirectionListener;
    private @Nullable Callback<Boolean> mUrlTextWrappingChangeListener;
    private @Nullable Runnable mDetectAndNotifyOnTextWrappingChanges;
    private boolean mWrapDetectionScheduled;
    private @Nullable Runnable mManageSearchEnginesCallback;
    private boolean mShowAiMode;
    private @Nullable String mShowAiModeLabel;
    private @Nullable Callback<Boolean> mShowAiModeCallback;
    private @Nullable UrlBarContextMenuHelper mContextMenuHelper;
    private boolean mListMenuShown;
    private boolean mIsPerformingLongClick;

    private final Rect mClipBounds = new Rect();

    /**
     * The platform default vertical handwriting bounds offset (as applied by {@link TextView}),
     * captured before it is overridden. Used to restore the bottom offset on demand.
     */
    private float mDefaultHandwritingBoundsOffsetVertical;

    private boolean mFocused;
    private boolean mDesiredCursorVisible = true;
    private boolean mFocusEventEmitted;
    private boolean mAllowFocus = true;
    private boolean mAllowMultilineInput;
    private boolean mCurrentInputCanBeWrapped;
    private boolean mUseNaturalTextDirection;
    private boolean mUseNaturalTextIme;

    /** Tracks whether a long-press was performed during the current touch gesture. */
    private boolean mLongPressPerformed;

    /** True while an unfocused press is in progress on desktop experience devices. */
    private boolean mPointerDragActive;

    private boolean mPendingScroll;

    // Whether an origin change was reported for a scroll request that had to be deferred until
    // the next layout pass. The deferred scroll performed from layout() has no origin change
    // information of its own, so the signal is latched here and consumed when the scroll runs.
    private boolean mPendingScrollOriginChanged;

    // Captures the current intended text scroll type.
    // This may not be effective if mPendingScroll is true.
    @ScrollType private int mCurrentScrollType;
    // Captures previously calculated text scroll type.
    @ScrollType private int mPreviousScrollType;
    private @Nullable String mPreviousScrollText;
    private int mPreviousScrollViewWidth;
    private int mPreviousScrollResultXPosition;
    private int mPreviousScrollOriginEndIndex;
    private float mPreviousScrollFontSize;
    private boolean mPreviousScrollWasRtl;
    private @Nullable CharSequence mVisibleTextPrefixHint;
    private @Nullable String mLastMeasuredText;
    private float mLastMeasuredTextSize;
    private int mLastMeasuredTextLength;
    private int mLastMeasuredTextWidth = -1;

    // Used as a hint to indicate the text may contain an ellipsize span.  This will be true if an
    // ellipsize span was applied the last time the text changed. A true value here does not
    // guarantee that the text does contain the span currently as newly set text may have cleared
    // this (and it the value will only be recalculated after the text has been changed).
    private boolean mDidEllipsizeTextHint;
    private boolean mBoundsEllipsisEnabled;

    /**
     * The character index in the displayed text where the origin ends. This is required to ensure
     * that the end of the origin is not scrolled out of view for long hostnames.
     */
    private int mOriginEndIndex;

    private boolean mUseSmallTextHeight;
    private boolean mTextIsWrapped;

    /** What scrolling action should be taken after the URL bar text changes. */
    @IntDef({ScrollType.NO_SCROLL, ScrollType.SCROLL_TO_TLD, ScrollType.SCROLL_TO_BEGINNING})
    @Retention(RetentionPolicy.SOURCE)
    public @interface ScrollType {
        int NO_SCROLL = 0;
        int SCROLL_TO_TLD = 1;
        int SCROLL_TO_BEGINNING = 2;
    }

    /**
     * An optional string to use with AccessibilityNodeInfo to report text content. This is
     * particularly important for auto-fill applications, such as password managers, that rely on
     * AccessibilityNodeInfo data to apply related form-fill data.
     */
    private @Nullable CharSequence mTextForAutofillServices;

    /**
     * An optional fallback hint text exposed to accessibility services when the visual hint is
     * hidden (e.g. while focused on desktop or when text is present).
     */
    private @Nullable CharSequence mAccessibilityHintText;

    /**
     * An optional accessibility warning message that is appended to the UrlBar's content
     * description when TalkBack is active (e.g., a warning for non-secure connections).
     */
    private @Nullable String mAccessibilityWarning;

    protected boolean mRequestingAutofillStructure;

    /** Delegate used to communicate with the content side and the parent layout. */
    public interface UrlBarDelegate {
        /**
         * @return The view to be focused on a backward focus traversal.
         */
        @Nullable View getViewForUrlBackFocus();

        /**
         * @return Whether the keyboard should be allowed to learn from the user input.
         */
        boolean allowKeyboardLearning();

        /** Called to notify that back key has been pressed while the URL bar has focus. */
        void backKeyPressed();

        /** Called to notify that UrlBar has been focused by touch. */
        void onFocusByTouch();

        /** Called to notify that UrlBar has been touched after focus. */
        void onTouchAfterFocus();

        /** Called to notify that a touch down event occurred on the UrlBar. */
        default void onUrlBarTouchDown() {}

        /**
         * Called when the IME signals a touch-down on its action key (e.g. Search/Go), before the
         * key is released and the editor action is performed.
         *
         * @param downTimeMs The validated touch-down time in the {@link SystemClock#uptimeMillis()}
         *     time base, or {@code null} if the IME did not provide a valid timestamp.
         */
        default void onImeActionKeyDown(@Nullable Long downTimeMs) {}

        /** Returns whether showing the keyboard should be suppressed. */
        default boolean isKeyboardSuppressed() {
            return false;
        }

        /**
         * Called when the 'Paste and go' action is performed.
         *
         * @param text The pasted text to be loaded.
         */
        default void onPerformPasteAndGo(String text) {}

        /**
         * Called when the share action is selected from the text context menu.
         *
         * @param text The text to be shared.
         */
        default void shareText(String text) {}

        /** Returns the UrlBarData representing the current input session. */
        default UrlBarData getUrlBarDataForCurrentInput() {
            return UrlBarData.EMPTY;
        }
    }

    /** Delegate that provides the additional functionality to the textual context menus. */
    interface UrlBarTextContextMenuDelegate {
        /**
         * @return The text to be pasted into the UrlBar.
         */
        @Nullable String getTextToPaste();

        /**
         * Gets potential replacement text to be used instead of the current selected text for
         * cut/copy actions. If null is returned, the existing text will be cut or copied.
         *
         * @param currentText The current displayed text.
         * @param selection The current text selection range in the URL bar.
         * @return The text to be cut/copied instead of the currently selected text.
         */
        @Nullable String getReplacementCutCopyText(String currentText, TextSelection selection);
    }

    public UrlBar(Context context, AttributeSet attrs) {
        super(context, attrs);
        mUrlDirection = LAYOUT_DIRECTION_LOCALE;

        // The URL Bar is derived from an text edit class, and as such is focusable by
        // default. This means that if it is created before the first draw of the UI it
        // will (as the only focusable element of the UI) get focus on the first draw.
        // We react to this by greying out the tab area and bringing up the keyboard,
        // which we don't want to do at startup. Prevent this by disabling focus until
        // the first draw.
        setFocusable(false);
        setFocusableInTouchMode(false);
        setHorizontalFadingEdgeEnabled(true);
        setVerticalScrollBarEnabled(false);
        setElegantTextHeight(true);
        // Explanation of Settings applied below:
        // - liga=0 - disable conventional, standard ligatures (fi -> ﬀ ,fi -> ﬁ, ...)
        // - clig=0 - disable contextual ligatures (st->ﬆ, ft -> ﬅ, ...)
        // - calt=0 - disable contextual alternates (th, oo, tt, ...) - glyphs that may
        //            look differently at the beginning / middle / end of a word
        // - dlig=0 - disable decorative ligatures (sp, Th, ...)
        setFontFeatureSettings("liga=0, clig=0, calt=0, dlig=0");

        // Use a global draw instead of View#onDraw in case this View is not visible.
        FirstDrawDetector.waitForFirstDraw(
                this,
                () -> {
                    // We have now avoided the first draw problem (see the comments above) so we
                    // want to make the URL bar focusable so that touches etc. activate it.
                    setFocusable(mAllowFocus);
                    setFocusableInTouchMode(mAllowFocus);

                    // Override Android defaults that are applied by the OS as part of the text
                    // initialization. If applied directly from the constructor - Android will
                    // revert these settings to what it assumes is right.
                    // Android does that because the `inputType` is intentionally not set to
                    // `multiline`, however the moment we do that - Android applies other
                    // incompatible defaults (and starts wrapping URLs).
                    setSingleLine(false);
                    setMaxLines(
                            OmniboxCapabilities.isDesktopPlatform()
                                    ? DESKTOP_MULTILINE_EDIT_MAX_LINES
                                    : MULTILINE_EDIT_MAX_LINES);
                    setHorizontallyScrolling(true);
                });

        setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        int verticalPadding =
                getResources().getDimensionPixelSize(R.dimen.url_bar_vertical_padding);
        int endPadding = getResources().getDimensionPixelSize(R.dimen.url_bar_end_padding);
        setPaddingRelative(0, verticalPadding, endPadding, verticalPadding);

        setTextClassifier(TextClassifier.NO_OP);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            setIsHandwritingDelegate(true);
            mDefaultHandwritingBoundsOffsetVertical = getHandwritingBoundsOffsetBottom();
            // The platform extends the handwriting initiation area 40dp above an editable
            // TextView. On tablets this overlaps the tab strip, so a stylus drag on a tab
            // sitting above the omnibox starts handwriting instead of reaching the strip
            // (b/514550853). Nothing editable or handwriting-worthy lives above the URL
            // bar, so drop the top offset entirely.
            setHandwritingBoundsOffsets(
                    getHandwritingBoundsOffsetLeft(),
                    0,
                    getHandwritingBoundsOffsetRight(),
                    getHandwritingBoundsOffsetBottom());
        }
    }

    /**
     * Controls whether the stylus handwriting bounds extend below the URL bar.
     *
     * <p>While the URL bar is unfocused, the area directly below it is web content and should not
     * initiate omnibox handwriting. Once suggestions are showing the user is actively writing, so
     * the platform default offset is restored to tolerate slightly imprecise strokes.
     *
     * @param extend Whether the handwriting bounds should extend below the URL bar.
     */
    public void setHandwritingBoundsExtendBelow(boolean extend) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.UPSIDE_DOWN_CAKE) return;
        setHandwritingBoundsOffsets(
                getHandwritingBoundsOffsetLeft(),
                getHandwritingBoundsOffsetTop(),
                getHandwritingBoundsOffsetRight(),
                extend ? mDefaultHandwritingBoundsOffsetVertical : 0);
    }

    @Override
    protected void onDraw(Canvas canvas) {
        canvas.save();

        // Ensure glitch text does not render outside of the url bar bounds.
        // Glitch text can be generated online using glitch text generators.
        // Set the clipping bounds to the padding
        mClipBounds.left = getScrollX();
        mClipBounds.top = getPaddingTop() + getScrollY();
        mClipBounds.right = getScrollX() + getWidth();
        mClipBounds.bottom = getHeight() + getScrollY() - getPaddingBottom();
        canvas.clipRect(mClipBounds);

        super.onDraw(canvas);
        canvas.restore();

        // Notify listeners if the URL's direction has changed.
        updateUrlDirection();
    }

    public void destroy() {
        if (mDetectAndNotifyOnTextWrappingChanges != null) {
            removeCallbacks(mDetectAndNotifyOnTextWrappingChanges);
            mDetectAndNotifyOnTextWrappingChanges = null;
        }
        mWrapDetectionScheduled = false;
        mUrlTextWrappingChangeListener = null;
        if (mContextMenuHelper != null) {
            mContextMenuHelper.destroy();
            mContextMenuHelper = null;
        }
        setAllowFocus(false);
        mUrlBarDelegate = null;
        setOnFocusChangeListener(null);
        mTextContextMenuDelegate = null;
        mTextChangeListener = null;
        mManageSearchEnginesCallback = null;
        mShowAiModeLabel = null;
        mShowAiModeCallback = null;
        mLastMeasuredText = null;
        mLastMeasuredTextWidth = -1;
    }

    /**
     * Clears text selection, which also has the side effect of dismissing the Android selection
     * handles and context menu if showing.
     */
    public void clearTextSelection() {
        if (isFocused()) {
            int selectionEnd = getSelectionEnd();
            if (selectionEnd >= 0) {
                setSelection(selectionEnd);
            }
        }
    }

    /** Set the delegate to be used for text context menu actions. */
    public void setTextContextMenuDelegate(UrlBarTextContextMenuDelegate delegate) {
        mTextContextMenuDelegate = delegate;
    }

    /** Set the callback to trigger "Manage search engines" settings shortcut. */
    public void setManageSearchEnginesCallback(@Nullable Runnable callback) {
        mManageSearchEnginesCallback = callback;
    }

    /** Set the state of "Always Show AI Mode" option. */
    public void setShowAiMode(boolean showAiMode) {
        mShowAiMode = showAiMode;
    }

    /** Set the label of the "Always Show AI Mode" context menu option. */
    public void setShowAiModeLabel(@Nullable String label) {
        mShowAiModeLabel = label;
    }

    /** Set the callback when "Always Show AI Mode" is toggled. */
    public void setShowAiModeCallback(@Nullable Callback<Boolean> callback) {
        mShowAiModeCallback = callback;
    }

    @Override
    public boolean onKeyDown(int keyCode, KeyEvent event) {
        // Vertical text selection (Shift + DPAD_UP/DOWN) stays in the UrlBar; otherwise, key
        // listeners (which navigate the visible suggestions list) take precedence over cursor
        // movement across wrapped lines.
        boolean isShiftVerticalMove =
                KeyNavigationUtil.isGoUpOrDown(event) && event.hasModifiers(KeyEvent.META_SHIFT_ON);
        if (!isShiftVerticalMove
                && (KeyNavigationUtil.isEnter(event)
                        || KeyNavigationUtil.isGoAnyDirection(event)
                        || KeyNavigationUtil.isTabNavigation(event)
                        || event.getKeyCode() == KeyEvent.KEYCODE_DEL)
                && (mKeyDownListener != null && mKeyDownListener.onKey(this, keyCode, event))) {
            return true;
        }

        if (moveCursorVerticallyInWrappedText(keyCode, event)) return true;

        if (mContextMenuHelper != null && mContextMenuHelper.onKeyDown(keyCode, event)) {
            return true;
        }

        return super_onKeyDown(keyCode, event);
    }

    @CheckDiscard("exposed for testing; should be inlined")
    @VisibleForTesting
    public boolean super_onKeyDown(int keyCode, KeyEvent event) {
        return super.onKeyDown(keyCode, event);
    }

    /**
     * See {@link AutocompleteEditText#setIgnoreTextChangesForAutocomplete(boolean)}.
     *
     * <p>{@link #setDelegate(UrlBarDelegate)} must be called with a non-null instance prior to
     * enabling autocomplete.
     */
    @Override
    public void setIgnoreTextChangesForAutocomplete(boolean ignoreAutocomplete) {
        super.setIgnoreTextChangesForAutocomplete(ignoreAutocomplete);
    }

    @Override
    @VisibleForTesting(otherwise = VisibleForTesting.PROTECTED)
    public void onFocusChanged(
            boolean focused, @FocusDirection int direction, @Nullable Rect previouslyFocusedRect) {
        if (isReparenting()) {
            super.onFocusChanged(focused, direction, previouslyFocusedRect);
            return;
        }
        boolean wasFocused = mFocused;
        mFocused = focused;

        if (!mFocused) {
            mCurrentInputCanBeWrapped = false;
            mFocusEventEmitted = false;
        }
        super.onFocusChanged(focused, direction, previouslyFocusedRect);

        // Ensure the URL bar is ready to generate autocomplete suggestions on user input.
        if (focused) setIgnoreTextChangesForAutocomplete(false);

        updateCursorVisibility();

        updateUrlBarForMultilineInput();
        setHorizontalFadingEdgeEnabled(!focused);

        if (focused) {
            mPendingScroll = false;
            mPendingScrollOriginChanged = false;
        }
        fixupTextDirection();

        if (shouldApplyBoundsEllipsis()) {
            // While focused for editing, clear all ellipsis overrides so the raw URL stream remains
            // fully legible. When unfocused, append trailing ellipsis mapping against viewport
            // limits.
            setEllipsize(focused ? null : TextUtils.TruncateAt.END);
            if (focused) clearBoundsEllipsisSpans(getText());
        }

        if (wasFocused && !focused) {
            scrollDisplayText(mCurrentScrollType, /* originChanged= */ false);
        }

        if (mFocusChangeCallback != null) {
            mFocusChangeCallback.onResult(new UrlBarFocusChangeInfo(focused, direction));
        }
    }

    @Override
    public void setSelected(boolean selected) {
        super.setSelected(selected);
        updateCursorVisibility();
    }

    @Override
    public void setCursorVisible(boolean visible) {
        mDesiredCursorVisible = visible;
        updateCursorVisibility();
    }

    private void updateCursorVisibility() {
        super.setCursorVisible(
                mDesiredCursorVisible && hasWindowFocus() && isFocused() && isSelected());
    }

    @Override
    protected float getRightFadingEdgeStrength() {
        return 0.0f;
    }

    @Override
    protected float getLeftFadingEdgeStrength() {
        return getScrollX() > 0 ? 1.0f : 0.0f;
    }

    @Override
    public void onFinishInflate() {
        super.onFinishInflate();
        mContextMenuHelper = new UrlBarContextMenuHelper(this, this::onTextContextMenuItem);
        enforceMaxTextHeight();
        setPrivateImeOptions(IME_OPTION_RESTRICT_STYLUS_WRITING_AREA);
    }

    /** Sets whether this {@link UrlBar} should be focusable. */
    public void setAllowFocus(boolean allowFocus) {
        mAllowFocus = allowFocus;
        setFocusable(allowFocus);
        setFocusableInTouchMode(allowFocus);
    }

    /** Sets whether this {@link UrlBar} should enable bounds ellipsis. */
    public void setBoundsEllipsisEnabled(boolean enabled) {
        mBoundsEllipsisEnabled = enabled;
        setEllipsize(shouldApplyBoundsEllipsis() ? TextUtils.TruncateAt.END : null);
    }

    @Override
    public void setEllipsize(TextUtils.@Nullable TruncateAt where) {
        // Never allow non-END truncation on URLs: start/middle truncation or marquee scrolling
        // can hide or scroll away the displayed origin.
        if (where != null && where != TextUtils.TruncateAt.END) {
            assert false : "UrlBar only supports TruncateAt.END or null, got " + where;
            where = TextUtils.TruncateAt.END;
        }
        super.setEllipsize(where);
    }

    private boolean shouldApplyBoundsEllipsis() {
        return mBoundsEllipsisEnabled
                && ToolbarVariationUtils.isToolbarUiRefactorEnabled(getContext());
    }

    /** Sets whether this {@link UrlBar} should allow multiline input. */
    public void setAllowMultilineInput(boolean allowMultiline) {
        if (mAllowMultilineInput == allowMultiline) return;
        mAllowMultilineInput = allowMultiline;
        updateUrlBarForMultilineInput();
    }

    /**
     * Sets whether this {@link UrlBar} should configure the IME for natural text composition (e.g.
     * for AI Mode) rather than URL entry, restarting input if the view is active with the IME.
     */
    void setUseNaturalTextIme(boolean useNaturalTextIme) {
        if (mUseNaturalTextIme == useNaturalTextIme) return;
        mUseNaturalTextIme = useNaturalTextIme;
        if (useNaturalTextIme) {
            if (hasAutocomplete()) {
                setAutocompleteText(
                        getTextWithoutAutocomplete(),
                        /* inlineAutocompleteText= */ null,
                        /* additionalText= */ null,
                        /* siteSearchLabel= */ null);
            }
        } else {
            clearComposingText();
        }
        if (!mFocused) return;
        InputMethodManager imm =
                (InputMethodManager) getContext().getSystemService(Context.INPUT_METHOD_SERVICE);
        if (imm != null && imm.isActive(this)) {
            imm.restartInput(this);
        }
    }

    @Override
    public boolean shouldAutocomplete() {
        return !mUseNaturalTextIme && super.shouldAutocomplete();
    }

    boolean getUseNaturalTextImeForTesting() {
        return mUseNaturalTextIme;
    }

    private void updateUrlBarForMultilineInput() {
        boolean wantWrap = isMultilineInputActive();
        if (wantWrap == !isHorizontallyScrollable()) return;
        setHorizontallyScrolling(!wantWrap);
        if (!wantWrap) {
            setScrollY(0);
        }
    }

    /** Returns whether the {@link UrlBar} is presently configured to wrap long user input. */
    private boolean isMultilineInputActive() {
        return mAllowMultilineInput && mFocused && mCurrentInputCanBeWrapped;
    }

    /** Returns whether the currently laid out text spans more than a single line. */
    private boolean isTextWrapped() {
        Layout layout = getLayout();
        return layout != null && layout.getLineCount() > 1;
    }

    /**
     * Gives the underlying {@link android.widget.EditText} a chance to move the text cursor or
     * extend the selection vertically across the lines of wrapped, multiline user input when the
     * vertical DPAD keys are not consumed by the key listeners (e.g. when the suggestions list is
     * hidden or when selecting text with Shift).
     *
     * <p>Mimics the behavior of a conventional multiline text editor: the cursor first travels
     * between the wrapped lines (entirely handled by the EditText's movement method), and once the
     * top or the bottom line is reached, it snaps to the very beginning or the very end of the
     * text.
     *
     * @param keyCode the code of the pressed key
     * @param event the key event to evaluate
     * @return whether the cursor was moved, meaning the key event has been consumed
     */
    private boolean moveCursorVerticallyInWrappedText(int keyCode, KeyEvent event) {
        if (!KeyNavigationUtil.isGoUpOrDown(event)) return false;

        boolean hasNoModifiers = event.hasNoModifiers();
        boolean isShiftOnly = event.hasModifiers(KeyEvent.META_SHIFT_ON);
        if (!hasNoModifiers && !isShiftOnly) return false;
        if (!isMultilineInputActive() || !isTextWrapped()) return false;

        // Convert NUMPAD keys to DPAD keys so the underlying TextView movement method handles them.
        boolean goDown = KeyNavigationUtil.isGoDown(event);
        int dpadKeyCode = goDown ? KeyEvent.KEYCODE_DPAD_DOWN : KeyEvent.KEYCODE_DPAD_UP;
        KeyEvent dpadEvent =
                (keyCode == dpadKeyCode)
                        ? event
                        : new KeyEvent(
                                event.getDownTime(),
                                event.getEventTime(),
                                event.getAction(),
                                dpadKeyCode,
                                event.getRepeatCount(),
                                event.getMetaState());

        // Let the EditText move or extend the selection across the wrapped lines.
        if (super_onKeyDown(dpadKeyCode, dpadEvent)) return true;

        // The topmost / bottommost line is reached: place the cursor or extend selection to the
        // matching end of the text.
        int edgeOffset = goDown ? length() : 0;
        int activeEnd = getSelectionEnd();
        if (activeEnd == edgeOffset) {
            // When selecting with Shift, do not spill over into suggestions list navigation.
            return isShiftOnly;
        }

        if (isShiftOnly) {
            Selection.extendSelection(getText(), edgeOffset);
        } else {
            setSelection(edgeOffset);
        }
        return true;
    }

    /**
     * Sends an accessibility event to the URL bar to request accessibility focus on it (e.g. for
     * TalkBack).
     */
    public void requestAccessibilityFocus() {
        sendAccessibilityEvent(AccessibilityEvent.TYPE_VIEW_FOCUSED);
    }

    /**
     * Controls whether unfocused non-empty text should follow natural text direction instead of
     * forcing LTR for committed URLs.
     */
    void setUseNaturalTextDirection(boolean useNaturalTextDirection) {
        if (mUseNaturalTextDirection == useNaturalTextDirection) return;
        mUseNaturalTextDirection = useNaturalTextDirection;
        fixupTextDirection();
    }

    boolean getUseNaturalTextDirectionForTesting() {
        return mUseNaturalTextDirection;
    }

    /**
     * Sets the {@link UrlBar}'s text direction based on focus, input state, and contents.
     *
     * <p>Should be called whenever focus, natural text direction mode, or text contents change.
     */
    private void fixupTextDirection() {
        // 4 states to cover, depending on input state and text presence:
        // - focused or natural text direction with text -> follow the natural text direction
        // - unfocused committed URL with text           -> always LTR
        // - focus with no text                          -> follow the locale (Focused state hint)
        // - no focus and no text                        -> follow the locale (NTP hint text)
        if (length() == 0) {
            // Always language specific text direction to show hint text.
            setTextDirection(TEXT_DIRECTION_INHERIT);
            setTextAlignment(TEXT_ALIGNMENT_VIEW_START);
        } else if (mFocused || mUseNaturalTextDirection) {
            // Always input-specific text direction
            setTextDirection(TEXT_DIRECTION_INHERIT);
            setTextAlignment(TEXT_ALIGNMENT_TEXT_START);
        } else {
            // Always LTR (URL)
            setTextDirection(TEXT_DIRECTION_LTR);
            setTextAlignment(TEXT_ALIGNMENT_TEXT_START);
        }
    }

    @Override
    public void onWindowFocusChanged(boolean hasWindowFocus) {
        super.onWindowFocusChanged(hasWindowFocus);
        if (DEBUG) Log.i(TAG, "onWindowFocusChanged: " + hasWindowFocus);
        updateCursorVisibility();
        if (!hasWindowFocus || !isFocused()) return;
        if (mUrlBarDelegate != null && mUrlBarDelegate.isKeyboardSuppressed()) return;

        // Without the call to post(..), the keyboard was not getting shown when the
        // window regained focus despite this being the final call in the view system
        // flow.
        post(() -> KeyboardVisibilityDelegate.getInstance().showKeyboard(UrlBar.this));
    }

    @Override
    public View focusSearch(int direction) {
        if (mUrlBarDelegate != null
                && direction == View.FOCUS_BACKWARD
                && mUrlBarDelegate.getViewForUrlBackFocus() != null) {
            return mUrlBarDelegate.getViewForUrlBackFocus();
        } else {
            return super.focusSearch(direction);
        }
    }

    @Override
    protected void onTextChanged(CharSequence text, int start, int lengthBefore, int lengthAfter) {
        // Do not move this to the top of the method!
        // Make sure to emit the "TypingStarted" signal ahead of "onTextChanged", to allow the
        // Autocomplete session to begin.
        // This is particularly important on large form factor devices with physical keyboard and
        // precision pointer devices attached, where the UrlBar comes prefocused on NTP, but the
        // session remains inactive until typing begins.
        // See crbug.com/410642190
        super.onTextChanged(text, start, lengthBefore, lengthAfter);
        mLastMeasuredTextWidth = -1;

        // Due to crbug.com/40139311, Autofill had to be disabled on the UrlBar to work around
        // an issue on Android Q+. With Autofill disabled, the Autofill compat mode no longer
        // learns of changes to the UrlBar, which prevents it from cancelling the session if
        // the domain changes. We restore this behavior by mimicking the relevant part of
        // TextView.notifyListeningManagersAfterTextChanged().
        // https://cs.android.com/android/platform/superproject/+/5d123b67756dffcfdebdb936ab2de2b29c799321:frameworks/base/core/java/android/widget/TextView.java;l=10618;drc=master;bpv=0
        final AutofillManager afm = getContext().getSystemService(AutofillManager.class);
        if (afm != null) {
            afm.notifyValueChanged(this);
        }

        limitDisplayableLength(/* updateExistingSpan= */ false);
        // Notifies observers about text changes with rich context (e.g., whether it was an
        // insertion or deletion).
        if (mRichTextChangeListener != null) {
            mRichTextChangeListener.onResult(
                    new UrlBarTextChangeInfo(
                            getTextWithoutAutocomplete(), start, lengthBefore, lengthAfter));
        }

        if (mDetectAndNotifyOnTextWrappingChanges != null && !mWrapDetectionScheduled) {
            mWrapDetectionScheduled = true;
            post(mDetectAndNotifyOnTextWrappingChanges);
        }
    }

    private void detectAndNotifyOnTextWrappingChanges() {
        mWrapDetectionScheduled = false;
        boolean textIsWrapped = isTextWrapped();

        if (mTextIsWrapped == textIsWrapped) return;
        mTextIsWrapped = textIsWrapped;

        if (mUrlTextWrappingChangeListener == null) return;
        mUrlTextWrappingChangeListener.onResult(mTextIsWrapped);
    }

    @Override
    public void setInputIsMultilineEligible(boolean isMultilineEligible) {
        if (mCurrentInputCanBeWrapped == isMultilineEligible) return;

        mCurrentInputCanBeWrapped = isMultilineEligible;
        updateUrlBarForMultilineInput();
    }

    @Override
    public boolean performLongClick() {
        boolean wasPerformingLongClick = mIsPerformingLongClick;
        mIsPerformingLongClick = true;
        try {
            boolean handled = super.performLongClick();
            if (handled) {
                mLongPressPerformed = true;
            }
            return handled;
        } finally {
            mIsPerformingLongClick = wasPerformingLongClick;
        }
    }

    @Override
    public boolean performLongClick(float x, float y) {
        boolean wasPerformingLongClick = mIsPerformingLongClick;
        mIsPerformingLongClick = true;
        try {
            boolean handled = super.performLongClick(x, y);
            if (handled) {
                mLongPressPerformed = true;
            }
            return handled;
        } finally {
            mIsPerformingLongClick = wasPerformingLongClick;
        }
    }

    @Override
    public boolean onDragEvent(DragEvent event) {
        // Ignore any bookmark drags unless the feature flag is enabled. LocationBarDragDropHandler
        // declining isn't enough here: when this view is focused, TextView's default handling
        // would still accept the drag and handle the drop.
        // TODO(crbug.com/596994760): Handle bookmark drags when the feature flag is enabled.
        if (MimeTypeUtils.clipDescriptionHasBookmarkContent(event.getClipDescription())
                && !UiAndroidFeatureMap.isEnabled(
                        UiAndroidFeatures.ANDROID_BOOKMARK_DRAG_EXTERNAL_TARGETS)) {
            return false;
        }
        return super.onDragEvent(event);
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) {
            if (mUrlBarDelegate != null) {
                mUrlBarDelegate.onUrlBarTouchDown();
            }
            if ((event.getButtonState() & MotionEvent.BUTTON_SECONDARY) != 0) {
                if (isFocused()) {
                    selectWordAt(event.getX(), event.getY());
                } else {
                    performClick();
                }
            }

            mLongPressPerformed = false;
            // Reveal the full URL when an unfocused bar is pressed with desktop experience.
            mPointerDragActive =
                    !mFocused && OmniboxCapabilities.hasDesktopExperience(getContext());
            if (mPointerDragActive) {
                Editable text = getText();
                if (text != null) {
                    // Re-hide very long URLs to prevent crashes.
                    clearBoundsEllipsisSpans(text);
                }
            }
        } else if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) {
            mPointerDragActive = false;
        }

        // We need to suppress the OS from taking ownership of initial focus.
        // This is because the TextView not only requests focus, but also manipulates
        // selection and cursor placement.
        // This overrides any information we persisted in AutocompleteInput; if we
        // persist user selection ahead of suspending input, we cannot resume from where the
        // user left off.
        if (!isFocused() && action == MotionEvent.ACTION_UP && !mLongPressPerformed) {
            performClick();
            event = MotionEvent.obtain(event);
            event.setAction(MotionEvent.ACTION_CANCEL);
        }

        // Works around an Android bug (b/190156873): ArrowKeyMovementMethod extends a Shift+touch
        // selection from a tap-down anchor that it never recorded (e.g. Shift was pressed
        // mid-gesture, or TextView skipped ACTION_DOWN because it had no layout), which throws
        // from Selection.setSelection(buffer, -1, ...). Dropping the Shift/selecting meta state
        // before the event reaches TextView keeps the movement method off that path. The bug is
        // present on every API level Chrome supports, from 29 through 37 (the newest release), so
        // this cannot be gated on SDK_INT until an Android release has the fix.
        MetaKeyKeyListener.resetMetaState(getText());
        return super.onTouchEvent(event);
    }

    /**
     * Selects the word under the given coordinates using {@link BreakIterator}.
     *
     * @param x The x coordinate of the pointer.
     * @param y The y coordinate of the pointer.
     */
    private void selectWordAt(float x, float y) {
        int offset = getOffsetForPosition(x, y);

        // Out of bounds.
        CharSequence text = getText();
        if (text == null || offset < 0 || offset >= text.length()) {
            return;
        }

        // Within existing selection.
        int selectionStart = getSelectionStart();
        int selectionEnd = getSelectionEnd();
        int minSel = Math.min(selectionStart, selectionEnd);
        int maxSel = Math.max(selectionStart, selectionEnd);
        if (minSel != maxSel && offset >= minSel && offset < maxSel) {
            return;
        }

        BreakIterator iterator = BreakIterator.getWordInstance(getTextLocale());
        iterator.setText(text.toString());

        int start = iterator.preceding(offset + 1);
        int end = iterator.following(offset);

        if (start == BreakIterator.DONE || end == BreakIterator.DONE || start >= end) {
            return;
        }

        setSelection(start, end);
    }

    @Override
    public boolean performClick() {
        boolean result = super.performClick();
        if (mUrlBarDelegate == null) return result;

        // Don't emit subsequent events if we already notified the Delegate about how the Omnibox
        // was activated.
        if (mFocusEventEmitted) return result;
        mFocusEventEmitted = true;

        if (!mFocused) {
            // The Omnibox was inactive. This is the activation event.
            mUrlBarDelegate.onFocusByTouch();
        } else {
            // The Omnibox was was activated programmatically (e.g. on LFF devices with hardware
            // keyboard attached). Now, the user has explicitly clicked/touched the UrlBar.
            mUrlBarDelegate.onTouchAfterFocus();
        }

        requestFocus();
        return result;
    }

    /**
     * If the direction of the URL has changed, update mUrlDirection and notify the
     * UrlDirectionListeners.
     */
    private void updateUrlDirection() {
        Layout layout = getLayout();
        if (layout == null) return;

        int urlDirection;
        if (length() == 0) {
            urlDirection = LAYOUT_DIRECTION_LOCALE;
        } else if (layout.getParagraphDirection(0) == Layout.DIR_LEFT_TO_RIGHT) {
            urlDirection = LAYOUT_DIRECTION_LTR;
        } else {
            urlDirection = LAYOUT_DIRECTION_RTL;
        }

        if (urlDirection != mUrlDirection) {
            mUrlDirection = urlDirection;
            if (mUrlDirectionListener != null) {
                mUrlDirectionListener.onResult(urlDirection);
            }

            // Ensure the display text is visible after updating the URL direction.
            scrollDisplayText(mCurrentScrollType, /* originChanged= */ false);
        }
    }

    /**
     * @return The text direction of the URL, e.g. LAYOUT_DIRECTION_LTR.
     */
    public int getUrlDirection() {
        return mUrlDirection;
    }

    /**
     * Sets the listener for changes in the url bar's layout direction. Also calls
     * onUrlDirectionChanged() immediately on the listener.
     *
     * @param listener The UrlDirectionListener to receive callbacks when the url direction changes,
     *     or null to unregister any previously registered listener.
     */
    public void setUrlDirectionListener(Callback<Integer> listener) {
        mUrlDirectionListener = listener;
        if (mUrlDirectionListener != null) {
            mUrlDirectionListener.onResult(mUrlDirection);
        }
    }

    /**
     * Sets the listener to be notified when the URL text wraps.
     *
     * @param listener The listener to be notified, or null to unregister any previously registered
     *     listener.
     */
    /* package */ void setUrlTextWrappingChangeListener(@Nullable Callback<Boolean> listener) {
        if (mDetectAndNotifyOnTextWrappingChanges != null) {
            removeCallbacks(mDetectAndNotifyOnTextWrappingChanges);
        }
        mWrapDetectionScheduled = false;
        mUrlTextWrappingChangeListener = listener;
        mDetectAndNotifyOnTextWrappingChanges =
                listener == null ? null : this::detectAndNotifyOnTextWrappingChanges;
    }

    /**
     * Set the url delegate to handle communication from the {@link UrlBar} to the rest of the UI.
     *
     * @param delegate The {@link UrlBarDelegate} to be used.
     */
    public void setDelegate(UrlBarDelegate delegate) {
        mUrlBarDelegate = delegate;
    }

    /**
     * Set the listener to be notified when the URL text has changed (for autocomplete suggestions).
     *
     * @param listener The listener to be notified.
     */
    public void setTextChangeListener(@Nullable Callback<String> listener) {
        mTextChangeListener = listener;
    }

    /**
     * Set the listener to be notified when the URL text has changed with rich context (for
     * site-search triggering).
     *
     * @param listener The listener to be notified.
     */
    public void setRichTextChangeListener(@Nullable Callback<UrlBarTextChangeInfo> listener) {
        mRichTextChangeListener = listener;
    }

    /** Set the callback notified on focus changes, carrying the focus direction. */
    public void setFocusChangeCallback(@Nullable Callback<UrlBarFocusChangeInfo> callback) {
        mFocusChangeCallback = callback;
    }

    /**
     * Intercepts key events. We intercept the TAB key here to enable site-search triggering via the
     * TAB key in the Omnibox.
     */
    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (event.getKeyCode() == KeyEvent.KEYCODE_TAB && mKeyDownListener != null) {
            if (mKeyDownListener.onKey(this, event.getKeyCode(), event)) {
                return true;
            }
        }
        return super.dispatchKeyEvent(event);
    }

    /**
     * Set the listener to be notified on each UrlBar KeyEvent.
     *
     * @param listener The listener to be notified.
     */
    public void setKeyDownListener(OnKeyListener listener) {
        mKeyDownListener = listener;
    }

    /** Set the text to report to Autofill services upon call to onProvideAutofillStructure. */
    public void setTextForAutofillServices(CharSequence text) {
        mTextForAutofillServices = text;
    }

    /**
     * Sets the fallback hint text exposed via {@link AccessibilityNodeInfo#setHintText} when the
     * visual hint is hidden.
     */
    void setAccessibilityHintText(@Nullable CharSequence accessibilityHintText) {
        if (TextUtils.equals(mAccessibilityHintText, accessibilityHintText)) return;
        mAccessibilityHintText = accessibilityHintText;
        sendAccessibilityEvent(AccessibilityEvent.TYPE_WINDOW_CONTENT_CHANGED);
    }

    /** Sets the accessibility warning text to append to the TalkBack description. */
    public void setAccessibilityWarning(@Nullable String warning) {
        if (TextUtils.equals(mAccessibilityWarning, warning)) return;
        mAccessibilityWarning = warning;
        sendAccessibilityEvent(AccessibilityEvent.TYPE_WINDOW_CONTENT_CHANGED);
    }

    @Override
    public void onInitializeAccessibilityNodeInfo(AccessibilityNodeInfo info) {
        super.onInitializeAccessibilityNodeInfo(info);
        if (TextUtils.isEmpty(info.getHintText()) && !TextUtils.isEmpty(mAccessibilityHintText)) {
            // Do not call setShowingHintText(true): TalkBack suppresses hintText on ROLE_EDIT_TEXT
            // when isShowingHintText() is true (expecting the hint to be in info.getText()).
            info.setHintText(mAccessibilityHintText);
        }
        if (!TextUtils.isEmpty(mAccessibilityWarning)) {
            CharSequence text = info.getText();
            if (text != null) {
                info.setText(
                        String.format(ACCESSIBILITY_WARNING_FORMAT, text, mAccessibilityWarning));
            }
        }
    }

    @Override
    public boolean onTextContextMenuItem(int id) {
        if (id == R.id.url_bar_delete) {
            int selStart = Math.min(getSelectionStart(), getSelectionEnd());
            int selEnd = Math.max(getSelectionStart(), getSelectionEnd());
            if (selStart != selEnd && selStart >= 0) {
                getText().delete(selStart, selEnd);
            }
            return true;
        }

        if (id == R.id.url_bar_always_show_ai_mode) {
            if (mShowAiModeCallback != null) {
                mShowAiModeCallback.onResult(!mShowAiMode);
            }
            return true;
        }

        if (id == R.id.url_bar_manage_search_engines) {
            if (mManageSearchEnginesCallback != null) {
                mManageSearchEnginesCallback.run();
            }
            return true;
        }

        if (mTextContextMenuDelegate == null) return super.onTextContextMenuItem(id);

        boolean isCutOption = false;
        int selStart = isFocused() ? getSelectionStart() : 0;
        int selEnd = isFocused() ? getSelectionEnd() : getText().length();
        TextSelection selection = new TextSelection(selStart, selEnd);

        if (id == R.id.url_bar_paste_and_go) {
            String pasteString =
                    mTextContextMenuDelegate != null
                            ? mTextContextMenuDelegate.getTextToPaste()
                            : null;
            if (pasteString != null && isFocused()) {
                getText().replace(0, getText().length(), pasteString);
                Selection.setSelection(getText(), pasteString.length());
                RecordUserAction.record("Omnibox.LongPress.PasteAndGo");
                if (mUrlBarDelegate != null) {
                    mUrlBarDelegate.onPerformPasteAndGo(pasteString);
                }
            }
            return true;
        }

        switch (id) {
            case android.R.id.paste:
                String pasteString = mTextContextMenuDelegate.getTextToPaste();
                // Forbid pasting to unfocused Omnibox.
                if (pasteString == null || !isFocused()) return true;
                getText().replace(selection.getLower(), selection.getUpper(), pasteString);
                Selection.setSelection(getText(), selection.getLower() + pasteString.length());
                onPaste();
                return true;

            case android.R.id.cut:
                isCutOption = true; // Fall through.

            case android.R.id.copy:
                RecordUserAction.record(
                        isCutOption ? "Omnibox.LongPress.Cut" : "Omnibox.LongPress.Copy");

                // Detect and handle a Specific edge case: when the user selection should include
                // elided text (`https://`, `www` etc).
                // We intentionally omit the scheme of certain URLs, but we want to ensure these
                // parts are still present in the copied URL. When the Delegate returns a non-null
                // replacement text - we use it instead of the selection.
                String replacementCutCopyText =
                        mTextContextMenuDelegate.getReplacementCutCopyText(
                                getText().toString(), selection);

                // No text from the Delegate - let OS handle the action.
                if (replacementCutCopyText == null) break;

                Clipboard.getInstance().setText(replacementCutCopyText);
                if (isCutOption) getText().replace(selection.getLower(), selection.getUpper(), "");
                return true;

            case android.R.id.shareText:
                RecordUserAction.record("Omnibox.LongPress.Share");
                ShareHelper.recordShareSource(ShareSourceAndroid.ANDROID_SHARE_SHEET);
                if (mUrlBarDelegate != null) {
                    String replacementShareText =
                            mTextContextMenuDelegate != null
                                    ? mTextContextMenuDelegate.getReplacementCutCopyText(
                                            getText().toString(), selection)
                                    : null;
                    mUrlBarDelegate.shareText(
                            replacementShareText != null
                                    ? replacementShareText
                                    : getText()
                                            .toString()
                                            .substring(selection.getLower(), selection.getUpper()));
                    return true;
                }
                break;
        }

        return super.onTextContextMenuItem(id);
    }

    @Override
    protected void onCreateContextMenu(ContextMenu menu) {
        // Mirror Editor.onCreateContextMenu's mIsBeingLongClicked guard: touch long-press uses
        // TextView's selection/insertion action mode rather than the UrlBar popup context menu.
        // Showing our custom ListMenu here would make showContextMenu() return true and suppress
        // TextView's long-press handling.
        if (mIsPerformingLongClick) {
            super.onCreateContextMenu(menu);
            return;
        }

        int start = getSelectionStart();
        int end = getSelectionEnd();

        // Android's Editor collapses backwards selections during context menu creation.
        // Temporarily force a forward selection during context menu creation.
        if (start > end) setSelection(end, start);
        super.onCreateContextMenu(menu);
        // Restore backwards selection, or any caret/selection modified by Editor's hit-test during
        // keyboard-triggered context menu creation.
        boolean isKeyboardContextMenu =
                mContextMenuHelper != null && mContextMenuHelper.isKeyboardContextMenu();
        if (start > end || (isKeyboardContextMenu && start >= 0 && end >= 0)) {
            setSelection(start, end);
        }

        if (mShowAiModeCallback != null && !TextUtils.isEmpty(mShowAiModeLabel)) {
            if (menu.findItem(R.id.url_bar_always_show_ai_mode) == null) {
                MenuItem alwaysShowItem =
                        menu.add(
                                Menu.NONE,
                                R.id.url_bar_always_show_ai_mode,
                                Menu.CATEGORY_SECONDARY,
                                mShowAiModeLabel);
                alwaysShowItem.setCheckable(true);
                alwaysShowItem.setChecked(mShowAiMode);
                alwaysShowItem.setOnMenuItemClickListener(
                        clickedItem -> {
                            boolean newCheckedState = !clickedItem.isChecked();
                            clickedItem.setChecked(newCheckedState);
                            if (mShowAiModeCallback != null) {
                                mShowAiModeCallback.onResult(newCheckedState);
                            }
                            return true;
                        });
            }
        }

        if (getSelectionStart() != getSelectionEnd()
                && menu.findItem(R.id.url_bar_delete) == null) {
            MenuItem copyItem = menu.findItem(android.R.id.copy);
            if (copyItem != null) {
                menu.add(
                        copyItem.getGroupId(),
                        R.id.url_bar_delete,
                        copyItem.getOrder(),
                        R.string.omnibox_context_menu_delete);
            }
        }

        MenuItem pasteItem = menu.findItem(android.R.id.paste);
        if (pasteItem != null && isFocused() && menu.findItem(R.id.url_bar_paste_and_go) == null) {
            menu.add(
                    pasteItem.getGroupId(),
                    R.id.url_bar_paste_and_go,
                    pasteItem.getOrder(),
                    R.string.omnibox_context_menu_paste_and_go_to_copied_text);
        }

        if (mManageSearchEnginesCallback != null
                && menu.findItem(R.id.url_bar_manage_search_engines) == null) {
            int titleRes =
                    OmniboxFeatures.sOmniboxSiteSearch.isEnabled()
                            ? R.string.manage_search_engines_and_site_search
                            : R.string.manage_search_engines;
            menu.add(
                    Menu.NONE,
                    R.id.url_bar_manage_search_engines,
                    Menu.CATEGORY_SECONDARY,
                    titleRes);
        }

        if (mContextMenuHelper != null) {
            mListMenuShown = mContextMenuHelper.showListMenu(menu);
            menu.clear();
        }
    }

    /**
     * Estimates how many characters fit in the viewport and truncates {@link text} before calling
     * setText({@link text}.
     *
     * @param text The text to set.
     * @param scrollType What type of scroll should be applied to the text.
     * @param scrollToIndex The index that should be scrolled to, which only applies to {@link
     *     ScrollType#SCROLL_TO_TLD}.
     */
    public void setTextWithTruncation(
            CharSequence text, @ScrollType int scrollType, int scrollToIndex) {
        LayoutParams layoutParams = getLayoutParams();
        if (mFocused
                || TextUtils.isEmpty(text)
                || text.length() < MIN_LENGTH_FOR_TRUNCATION
                || layoutParams == null
                || layoutParams.width == LayoutParams.WRAP_CONTENT
                || containsRtl(text)) {
            setText(text);
            return;
        }

        // Find the width of the url bar in device independent pixels (dp), then guess how many
        // characters are able to fit.
        DisplayAndroid display = DisplayAndroid.getNonMultiDisplay(getContext());

        // Conservatively use the width/height of the entire screen while estimating how many
        // characters to truncate, to avoid dealing with changes in window size and orientation.
        int maxScreenDimension = Math.max(display.getDisplayHeight(), display.getDisplayWidth());
        int dp = DisplayUtil.pxToDp(display, maxScreenDimension);

        // Conservately estimates each char is 0.8mm on average.
        // 1 dp = 1/160 inches = ~0.158mm, so 5 dp = ~0.8mm.
        // This is a very rough estimate, chosen arbitrarily. The goal is not to truncate the url
        // so that it fits exactly in the url bar, but rather to truncate extremely long
        // (thousands of characters) urls down to something much shorter (tens or 100 characters).
        int truncationIndex = dp / 5;

        // We don't want to remove any part of the TLD. But, if we think that the TLD can fill up
        // the url bar, then we can truncate everything after the TLD, since nothing past the end of
        // the TLD is visible after scrolling.
        if (scrollType == ScrollType.SCROLL_TO_TLD) {
            truncationIndex = Math.max(scrollToIndex, truncationIndex);
        }

        truncationIndex = Math.min(text.length(), truncationIndex);
        if (truncationIndex < text.length()) {
            SpannableStringBuilder builder = new SpannableStringBuilder(text);
            builder.setSpan(
                    BoundsEllipsisSpan.INSTANCE,
                    truncationIndex,
                    text.length(),
                    Editable.SPAN_INCLUSIVE_EXCLUSIVE);
            setText(builder);
        } else {
            setText(text);
        }
    }

    /**
     * Specified how text should be scrolled within the UrlBar.
     *
     * @param scrollType What type of scroll should be applied to the text.
     * @param scrollToIndex The index that should be scrolled to, which only applies to {@link
     *     ScrollType#SCROLL_TO_TLD}.
     * @param originChanged Whether the origin has changed since the last call to setScrollState.
     */
    public void setScrollState(
            @ScrollType int scrollType, int scrollToIndex, boolean originChanged) {
        if (scrollType == ScrollType.SCROLL_TO_TLD) {
            mOriginEndIndex = scrollToIndex;
        } else {
            mOriginEndIndex = 0;
        }
        scrollDisplayText(scrollType, originChanged);
    }

    /**
     * Return a hint of the currently visible text displayed on screen.
     *
     * <p>The hint represents the substring of the full text from the first character to the last
     * visible character displayed on screen. Depending on the length of this prefix, not all of the
     * characters will e displayed on screen.
     *
     * <p>This will null if:
     *
     * <ul>
     *   <li>The width constraints have changed since the hint was calculated.
     *   <li>The hint could not be correctly calculated.
     *   <li>The visible text is narrower than the viewport.
     * </ul>
     */
    public @Nullable CharSequence getVisibleTextPrefixHint() {
        if (getVisibleMeasuredViewportWidth() != mPreviousScrollViewWidth) return null;
        return mVisibleTextPrefixHint;
    }

    private int getVisibleMeasuredViewportWidth() {
        return getMeasuredWidth() - (getPaddingLeft() + getPaddingRight());
    }

    private boolean isVisibleTextTheSame(Editable text) {
        if (text == null) {
            return false;
        }

        if (mVisibleTextPrefixHint != null) {
            return TextUtils.indexOf(text, mVisibleTextPrefixHint) == 0;
        }

        return TextUtils.equals(text, mPreviousScrollText);
    }

    /**
     * Scrolls the omnibox text to the position specified, based on the {@link ScrollType}.
     *
     * @param scrollType What type of scroll to perform. SCROLL_TO_TLD: Scrolls the omnibox text to
     *     bring the TLD into view. SCROLL_TO_BEGINNING: Scrolls text that's too long to fit in the
     *     omnibox to the beginning so we can see the first character.
     * @param originChanged Whether the origin has changed since the last call to scrollDisplayText
     */
    @VisibleForTesting
    public void scrollDisplayText(@ScrollType int scrollType, boolean originChanged) {
        // It's possible that text layout is not available right now. This could happen when the
        // call is made before the text could be measured. Fall back to safe defaults, even if not
        // correct for RTL layouts - this should be very rare (~10 cases per day worldwide).
        // The layout will likely be available after the view measures itself again.
        // Postpone scroll until we view and text layout are known.
        // Request scroll update in case scroll type or view dimensions have changed.
        mCurrentScrollType = scrollType;
        mPendingScroll = isLayoutRequested() || (getLayout() == null);
        if (mPendingScroll) {
            mPendingScrollOriginChanged |= originChanged;
            return;
        }
        originChanged |= mPendingScrollOriginChanged;
        mPendingScrollOriginChanged = false;

        if (mFocused) return;

        Editable text = getText();
        if (TextUtils.isEmpty(text)) scrollType = ScrollType.SCROLL_TO_BEGINNING;

        // Ensure any selection from the focus state is cleared.
        if (getSelectionStart() != 0 || getSelectionEnd() != 0) {
            setSelection(0);
        }

        float currentTextSize = getTextSize();
        boolean currentIsRtl = getLayoutDirection() == LAYOUT_DIRECTION_RTL;

        int measuredWidth = getVisibleMeasuredViewportWidth();

        applyBoundsEllipsis(text, measuredWidth);

        // If the origin changes, we should avoid applying this optimization, which could cause us
        // to fail to emphasize the tld in cases where we navigate from, e.g. domain.com to
        // domain.com.sub
        if (!originChanged
                && scrollType == mPreviousScrollType
                && measuredWidth == mPreviousScrollViewWidth
                // Font size is float but it changes in discrete range (eg small font, big font),
                // therefore false negative using regular equality is unlikely.
                && currentTextSize == mPreviousScrollFontSize
                && currentIsRtl == mPreviousScrollWasRtl
                // A previously computed scroll position is only valid for text whose origin ends
                // at the same index the position was computed for.
                && mOriginEndIndex == mPreviousScrollOriginEndIndex
                && isVisibleTextTheSame(text)) {
            scrollTo(mPreviousScrollResultXPosition, 0);

            return;
        }

        switch (scrollType) {
            case ScrollType.SCROLL_TO_TLD:
                final long startTime = SystemClock.elapsedRealtime();
                scrollToTLD();
                RecordHistogram.recordTimesHistogram(
                        "Omnibox.ScrollToTLD.Duration", SystemClock.elapsedRealtime() - startTime);
                break;
            case ScrollType.SCROLL_TO_BEGINNING:
                scrollToBeginning();
                break;
            default:
                // Intentional return to avoid clearing scroll state when no scroll was applied.
                return;
        }

        mPreviousScrollType = scrollType;
        mPreviousScrollText = text.toString();
        mPreviousScrollViewWidth = measuredWidth;
        mPreviousScrollFontSize = currentTextSize;
        mPreviousScrollResultXPosition = getScrollX();
        mPreviousScrollWasRtl = currentIsRtl;
        mPreviousScrollOriginEndIndex = mOriginEndIndex;
    }

    private void clearBoundsEllipsisSpans(Editable text) {
        text.removeSpan(BoundsEllipsisSpan.INSTANCE);
        // Recompute the length limit across the full text now that the bounds span is gone.
        limitDisplayableLength(/* updateExistingSpan= */ true);
    }

    /**
     * Elides text that overflows the viewport with a trailing {@link BoundsEllipsisSpan}. The span
     * never starts before the end of the origin. When the origin covers the whole text, no trailing
     * span is applied and scrollToTLD() brings the end of the origin into view instead.
     */
    private void applyBoundsEllipsis(Editable text, int measuredWidth) {
        if (!shouldApplyBoundsEllipsis()) return;

        int textLength = text.length();
        if (textLength == 0 || getLayout() == null) return;

        int originEndIndex =
                getOriginEndIndexWithoutPort(text, Math.min(mOriginEndIndex, textLength));
        if (originEndIndex >= textLength || getTextWidth() <= measuredWidth) {
            clearBoundsEllipsisSpans(text);
            return;
        }

        String measuredText = assumeNonNull(mLastMeasuredText);
        int offset;
        if (originEndIndex >= measuredText.length()) {
            // The sampled prefix lies within the origin, so the viewport ellipsis cannot start
            // before originEndIndex. Skip ellipsizing the sample so a narrow prefix fitting a
            // wide viewport cannot clear the bounds span on an overflowing URL.
            offset = originEndIndex;
        } else {
            CharSequence ellipsizedText =
                    TextUtils.ellipsize(
                            measuredText, getPaint(), measuredWidth, TextUtils.TruncateAt.END);
            if (TextUtils.equals(measuredText, ellipsizedText)) {
                clearBoundsEllipsisSpans(text);
                return;
            }
            // Never hide any part of the origin.
            offset = Math.max(ellipsizedText.length() - 1, originEndIndex);
        }

        if (text.getSpanStart(BoundsEllipsisSpan.INSTANCE) != offset
                || text.getSpanEnd(BoundsEllipsisSpan.INSTANCE) != textLength) {
            text.setSpan(
                    BoundsEllipsisSpan.INSTANCE,
                    offset,
                    textLength,
                    Editable.SPAN_INCLUSIVE_EXCLUSIVE);
        }
        // Reconcile the length limit with the bounds span: drop it when the bounds span hides
        // everything past maxLength, or bound it inside an origin longer than maxLength.
        limitDisplayableLength(/* updateExistingSpan= */ true);
    }

    /** Scrolls the omnibox text to show the very beginning of the text entered. */
    @VisibleForTesting
    void scrollToBeginning() {
        // Clear the visible text hint as this path is not used for normal browser navigation.
        // If that changes in the future, update this to actually calculate the visible text hints.
        mVisibleTextPrefixHint = null;

        Editable text = getText();
        int measuredWidth = getVisibleMeasuredViewportWidth();
        float scrollPos = 0f;
        Layout layout = assumeNonNull(getLayout());
        if (TextUtils.isEmpty(text)) {
            if (getLayoutDirection() == LAYOUT_DIRECTION_RTL && getHint() != null) {
                // Compared to below that uses getPrimaryHorizontal(1) due to 0 returning an
                // invalid value, if the text is empty, getPrimaryHorizontal(0) returns the actual
                // max scroll amount.
                scrollPos = (int) layout.getPrimaryHorizontal(0) - measuredWidth;
            }
        } else if (BidiFormatter.getInstance().isRtl(text)) {
            // RTL.
            float endPointX = layout.getPrimaryHorizontal(text.length());
            float width = layout.getPaint().measureText(text.toString());
            scrollPos = Math.max(0, endPointX - measuredWidth + width);
        }
        scrollTo((int) scrollPos, 0);
    }

    /**
     * The visible hint contains the visible portion of the text in the url bar. It is used to
     * reduce toolbar captures. For example, in the case of same document navigations, some prefix
     * of the text will remain unchanged. If the url bar can't display more characters than this
     * prefix, then the visible hint will remain the same, and we might not have to do another
     * capture.
     *
     * @return A prefix of getText(), up to and including the last visible character.
     */
    @VisibleForTesting
    @Nullable CharSequence calculateVisibleHint() {
        try (TimingMetric t = TimingMetric.shortUptime("Omnibox.CalculateVisibleHint.Duration")) {
            Editable url = getText();
            int measuredWidth = getVisibleMeasuredViewportWidth();
            int urlTextLength = url.length();

            Layout textLayout = assumeNonNull(getLayout());

            int trailingSpanStart = -1;
            if (shouldApplyBoundsEllipsis()) {
                int boundsStart = url.getSpanStart(BoundsEllipsisSpan.INSTANCE);
                int lengthLimitStart = url.getSpanStart(EllipsisSpan.INSTANCE);
                assert boundsStart < 0
                                || lengthLimitStart < 0
                                || url.getSpanEnd(EllipsisSpan.INSTANCE) <= boundsStart
                        : "EllipsisSpan and BoundsEllipsisSpan must not overlap";
                if (boundsStart >= 0) {
                    trailingSpanStart = boundsStart;
                } else if (url.getSpanEnd(EllipsisSpan.INSTANCE) == urlTextLength) {
                    trailingSpanStart = lengthLimitStart;
                }
            }

            boolean hasEllipsis = trailingSpanStart >= 0;
            int finalVisibleCharIndex;
            if (hasEllipsis) {
                finalVisibleCharIndex = trailingSpanStart;
            } else {
                finalVisibleCharIndex =
                        textLayout
                                .getPaint()
                                .getOffsetForAdvance(
                                        url,
                                        0,
                                        urlTextLength,
                                        0,
                                        urlTextLength,
                                        false,
                                        measuredWidth);
            }

            RecordHistogram.recordCount1000Histogram(
                    "Omnibox.NumberOfVisibleCharacters", finalVisibleCharIndex);

            int finalVisibleCharIndexExclusive = Math.min(finalVisibleCharIndex + 1, urlTextLength);
            boolean visibleUrlContainsRtl =
                    containsRtl(url.subSequence(0, finalVisibleCharIndexExclusive));
            if (visibleUrlContainsRtl) {
                // getOffsetForAdvance does not calculate the correct index if there is RTL
                // text before finalVisibleCharIndex, so clear the visible text hint. If RTL
                // or Bi-Di URLs become more prevalent, update this to correctly calculate
                // the hint.
                return null;
            } else {
                if (BuildConfig.ENABLE_ASSERTS && !hasEllipsis) {
                    float horizontal =
                            textLayout.getPrimaryHorizontal(finalVisibleCharIndexExclusive);
                    float width = (float) measuredWidth;

                    assert MathUtils.areFloatsEqual(horizontal, width) || horizontal > width
                            : "finalVisibleCharIndex is too small: "
                                    + String.valueOf(finalVisibleCharIndexExclusive)
                                    + " "
                                    + String.valueOf(horizontal)
                                    + " "
                                    + String.valueOf(width)
                                    + " "
                                    + ". If discovered locally please update crbug.com/40067648"
                                    + " with the url.";
                }

                // To avoid issues where a small portion of the character following
                // finalVisibleCharIndex is visible on screen, be more conservative and
                // extend the visual hint by an additional character. In testing,
                // getOffsetForHorizontal returns the last fully visible character on
                // screen. By extending the offset by an additional character, the risk is
                // of having visual artifacts from the subsequence character on screen is
                // mitigated.
                return url.subSequence(0, finalVisibleCharIndexExclusive);
            }
        }
    }

    /** Scrolls the omnibox text to bring the TLD into view. */
    @VisibleForTesting
    /* package */ void scrollToTLD() {
        Editable url = getText();
        int measuredWidth = getVisibleMeasuredViewportWidth();
        int urlTextLength = url.length();

        Layout textLayout = assumeNonNull(getLayout());

        if (mFocused) return;

        if (mOriginEndIndex > urlTextLength) {
            // If discovered locally, please update crbug.com/41398885 with the steps to reproduce.
            assert false
                    : "Attempting to scroll past the end of the URL: "
                            + url
                            + ", end index: "
                            + mOriginEndIndex;
        }
        final int originEndIndex =
                getOriginEndIndexWithoutPort(url, Math.min(mOriginEndIndex, urlTextLength));

        float endPointX = textLayout.getPrimaryHorizontal(originEndIndex);
        // Unfocused URL text is always laid out as an LTR paragraph (see fixupTextDirection()).
        // A nested LTR run (e.g. digits in "موقع24.مصر") inside an RTL host resolves to an even
        // bidi level >= 2, so Layout.isRtlCharAt() returns false for it even though it belongs to
        // the surrounding RTL directional run. Using Bidi with DIRECTION_LEFT_TO_RIGHT lets us
        // treat any level > 0 as part of the RTL run.
        Bidi bidi = new Bidi(url.toString(), Bidi.DIRECTION_LEFT_TO_RIGHT);
        boolean originEndsWithRtlRun =
                originEndIndex > 0 && bidi.getLevelAt(originEndIndex - 1) > 0;

        float scrollPos;
        if (!originEndsWithRtlRun) {
            // LTR
            scrollPos = Math.max(0, endPointX - measuredWidth);
            if (endPointX > measuredWidth) {
                // To avoid issues where a small portion of the character following originEndIndex
                // is visible on screen, be more conservative and extend the visual hint by an
                // additional character (this was not reproducible locally at time of authoring, but
                // the complexities of font rendering / measurement suggest a conservative approach
                // at the start).
                //
                // While this approach uses an additional character to ensure a conservative and
                // more reliable hint signal, this could also use pixel based padding to get the
                // visible character XX pixels past the end of the viewport. Potentially, utilizing
                // both the additional character and pixel based padding and using the more
                // conservative of the two could be done if this current approach is not always
                // reliable.
                mVisibleTextPrefixHint =
                        url.subSequence(0, Math.min(originEndIndex + 1, urlTextLength));
            } else if (textLayout.getPrimaryHorizontal(urlTextLength) <= measuredWidth) {
                // Only store the visibility hint if the text is wider than the viewport. Text
                // narrower than the viewport is not a useful hint because a consumer would not
                // understand if a subsequent character would be visible on screen or not.
                //
                // If issues arise where text that is very close to the visible viewport is
                // causing issues with the reliability of visible hint, consider checking that
                // the measured text is greater than the measured width plus a small additional
                // padding.
                mVisibleTextPrefixHint = null;
            } else {
                // TODO(b/357649034): revisit and simplify the logic, seek to obsolete
                // mPreviousScrollOriginEndIndex if possible.
                String previousTLD =
                        mPreviousScrollText == null
                                        || (mPreviousScrollText.length()
                                                < mPreviousScrollOriginEndIndex)
                                ? null
                                : mPreviousScrollText.substring(0, mPreviousScrollOriginEndIndex);
                if (!TextUtils.isEmpty(previousTLD) && TextUtils.indexOf(url, previousTLD) == 0) {
                    mVisibleTextPrefixHint = calculateVisibleHint();
                } else {
                    mVisibleTextPrefixHint = null;
                }
            }
        } else {
            // RTL
            // Clear the visible text hint due to the complexities of Bi-Di text handling. If
            // RTL or Bi-Di URLs become more prevalent, update this to correctly calculate the
            // hint.
            mVisibleTextPrefixHint = null;

            // The final RTL run of the origin is drawn right-to-left, so its logical end (the
            // registrable domain) sits at the run's visual left edge. If the RTL run continues
            // past originEndIndex into the path (e.g. '/' between two RTL segments), endPointX
            // is already that visual left edge; otherwise endPointX is the run's right edge.
            int rtlStartIndexForEndingRun = originEndIndex - 1;
            while (rtlStartIndexForEndingRun > 0
                    && bidi.getLevelAt(rtlStartIndexForEndingRun - 1) > 0) {
                rtlStartIndexForEndingRun--;
            }
            float runWidth =
                    textLayout
                            .getPaint()
                            .measureText(url, rtlStartIndexForEndingRun, originEndIndex);
            boolean rtlContinuesIntoPath =
                    originEndIndex < urlTextLength && textLayout.isRtlCharAt(originEndIndex);
            float runLeftX = rtlContinuesIntoPath ? endPointX : endPointX - runWidth;
            float runRightX = rtlContinuesIntoPath ? endPointX + runWidth : endPointX;
            if (runWidth < measuredWidth) {
                // The whole run fits: align its right edge with the end of the viewport.
                scrollPos = Math.max(0, runRightX - measuredWidth);
            } else {
                // The run overflows: anchor the viewport at the run's left edge so that the end
                // of the origin stays visible, matching the LTR behavior.
                scrollPos = Math.max(0, runLeftX);
            }
        }
        scrollTo((int) scrollPos, 0);
    }

    /**
     * Returns {@code originEndIndex} trimmed to exclude any trailing {@code :port} suffix so that
     * scrolling and elision prioritize the hostname over the port number.
     */
    private static int getOriginEndIndexWithoutPort(CharSequence text, int originEndIndex) {
        if (originEndIndex <= 0) return 0;

        int index = originEndIndex;
        while (index > 0 && isAsciiDigit(text.charAt(index - 1))) {
            index--;
        }
        // Require at least one port digit, a preceding ':', and a non-empty host character before
        // ':' (not '/' or ':', so "http://:8080" or "scheme:"-like prefixes are not stripped).
        if (index < originEndIndex
                && index > 1
                && text.charAt(index - 1) == ':'
                && text.charAt(index - 2) != '/'
                && text.charAt(index - 2) != ':') {
            return index - 1;
        }
        return originEndIndex;
    }

    private static boolean isAsciiDigit(char c) {
        return c >= '0' && c <= '9';
    }

    @Override
    public void layout(int left, int top, int right, int bottom) {
        super.layout(left, top, right, bottom);
        // Note: this must happen after the *entire* layout cycle completes.
        // Running this during onLayout guarantees that isLayoutRequested will remain true,
        // and the text layout will remain unresolved, suppressing resolution of display text
        // scroll position.
        if (mPendingScroll || mPreviousScrollViewWidth != getVisibleMeasuredViewportWidth()) {
            scrollDisplayText(mCurrentScrollType, /* originChanged= */ false);
        }
    }

    @Override
    public boolean bringPointIntoView(int offset) {
        // TextView internally attempts to keep the selection visible, but in the unfocused state
        // this class ensures that the TLD is visible.
        if (!mFocused) {
            boolean draggingSelection = getSelectionStart() != getSelectionEnd();
            if (!(mPointerDragActive && draggingSelection)) {
                return false;
            }
            // Suppress framework driven auto-scrolling if we're focused and currently selecting all
            // text so that the beginning of the url remains visible.
        } else if (!TextUtils.isEmpty(getText())
                && getSelectionStart() == 0
                && getSelectionEnd() == getText().length()) {
            return false;
        }
        assert !mPendingScroll || hasFocus();

        return super.bringPointIntoView(offset);
    }

    @Override
    public @Nullable InputConnection onCreateInputConnection(EditorInfo outAttrs) {
        // CAUTION: Avoid returning `null` from this method.
        // IMF lifecycle is different from android focus. IMF keeps an InputConnection alive
        // even after the View it is connected to loses focus.
        // Returning `null` from here will force IMF to bind a no-op input connection
        // (see https://crbug.com/512199013), which may result in users in select locales
        // be unable to work with locale-appropriate keyboards.

        InputConnection connection = super.onCreateInputConnection(outAttrs);
        if (mUrlBarDelegate == null || !mUrlBarDelegate.allowKeyboardLearning()) {
            outAttrs.imeOptions |= EditorInfoCompat.IME_FLAG_NO_PERSONALIZED_LEARNING;
        }
        if (mUseNaturalTextIme) {
            // Configure IME for natural text composition (e.g. AI Mode): allow auto-correct,
            // sentence capitalization, and dictionary suggestions (which also switches ',' in place
            // of '/' on soft keyboards).
            outAttrs.inputType &= ~EditorInfo.TYPE_TEXT_FLAG_NO_SUGGESTIONS;
            outAttrs.inputType |=
                    EditorInfo.TYPE_TEXT_FLAG_AUTO_CORRECT
                            | EditorInfo.TYPE_TEXT_FLAG_CAP_SENTENCES;
            Editable text = getText();
            int selectionStart = getSelectionStart();
            if (text != null && selectionStart >= 0) {
                outAttrs.initialCapsMode =
                        TextUtils.getCapsMode(text, selectionStart, outAttrs.inputType);
            }
        } else {
            // Note: we apply this text variation here (as opposed to Constructor), because we want
            // the Editor to behave slightly differently than Keyboards:
            // - we want Editor to permit word selection on long-press, and
            // - we want Soft keyboards to stop auto-correcting user input.
            // This happens with certain modern soft keyboards, such as SwiftKey, that corrects
            // spelling of some urls (e.g. "flipkart.com" -> "flip cart. com" or "flipkart. com")
            // despite TYPE_TEXT_FLAG_NO_SUGGESTIONS and lack of TYPE_TEXT_FLAG_AUTO_CORRECT.
            outAttrs.inputType |= EditorInfo.TYPE_TEXT_VARIATION_URI;
        }
        outAttrs.inputType &= ~EditorInfo.TYPE_TEXT_FLAG_MULTI_LINE;
        outAttrs.imeOptions &= ~EditorInfo.IME_FLAG_NO_ENTER_ACTION;
        if (OmniboxFeatures.sOmniboxSearchPrefetchOnImeActionKeyDown.isEnabled()) {
            // IMEs match the opt-in against EditorInfo#packageName, which the framework sets
            // before calling this method.
            String hostPackageName =
                    TextUtils.isEmpty(outAttrs.packageName)
                            ? getContext().getPackageName()
                            : outAttrs.packageName;
            outAttrs.privateImeOptions =
                    ImeActionKeyDownSignal.appendOptIn(outAttrs.privateImeOptions, hostPackageName);
        }
        return connection;
    }

    @Override
    public boolean onPrivateIMECommand(@Nullable String action, @Nullable Bundle data) {
        if (!OmniboxFeatures.sOmniboxSearchPrefetchOnImeActionKeyDown.isEnabled()
                || !ImeActionKeyDownSignal.isCommand(action)) {
            return super.onPrivateIMECommand(action, data);
        }
        if (mUrlBarDelegate != null) {
            mUrlBarDelegate.onImeActionKeyDown(ImeActionKeyDownSignal.getDownTimeMs(data));
        }
        return true;
    }

    @Override
    public void setText(CharSequence text, BufferType type) {
        if (DEBUG) Log.i(TAG, "setText -- text: %s", text);
        super.setText(text, type);

        fixupTextDirection();

        if (mVisibleTextPrefixHint != null
                && (text == null || TextUtils.indexOf(text, mVisibleTextPrefixHint) != 0)) {
            mVisibleTextPrefixHint = null;
        }
    }

    private void limitDisplayableLength(boolean updateExistingSpan) {
        // To limit displayable length we replace the middle portion of the string with an ellipsis
        // (or the end of the string when the toolbar variation is enabled). That affects only
        // presentation of the text, and doesn't affect other aspects like copying to the clipboard,
        // getting text with getText(), etc.
        final int maxLength =
                SysUtils.isLowEndDevice() ? MAX_DISPLAYABLE_LENGTH_LOW_END : MAX_DISPLAYABLE_LENGTH;

        Editable text = getText();
        int textLength = text.length();
        int boundsStart =
                textLength > maxLength && text.getSpanEnd(BoundsEllipsisSpan.INSTANCE) == textLength
                        ? text.getSpanStart(BoundsEllipsisSpan.INSTANCE)
                        : -1;
        int visibleLength = boundsStart >= 0 ? boundsStart : textLength;
        if (visibleLength <= maxLength) {
            // Only drop the length-limit span; setTextWithTruncation() or applyBoundsEllipsis()
            // may have attached a BoundsEllipsisSpan.
            if (mDidEllipsizeTextHint) text.removeSpan(EllipsisSpan.INSTANCE);
            mDidEllipsizeTextHint = false;
            return;
        }

        mDidEllipsizeTextHint = true;

        // Avoid shifting an existing span during focused edits so typing adjacent to the ellipsis
        // does not get swallowed or trigger extra relayouts on every keystroke.
        if (!updateExistingSpan && mFocused && text.getSpanStart(EllipsisSpan.INSTANCE) >= 0) {
            return;
        }

        int targetStart;
        int targetEnd;
        int originEndIndex =
                getOriginEndIndexWithoutPort(text, Math.min(mOriginEndIndex, textLength));
        // A trailing ellipsis must never hide the end of the origin. When a bounds span already
        // covers the path or the origin exceeds the limit, collapse the middle of the visible
        // prefix so the end of the origin stays visible and layout stays capped at maxLength.
        if (shouldApplyBoundsEllipsis()
                && !mFocused
                && boundsStart < 0
                && originEndIndex <= maxLength) {
            targetStart = maxLength;
            targetEnd = textLength;
        } else {
            int spanLeft = maxLength / 2;
            targetStart = spanLeft;
            targetEnd = visibleLength - spanLeft;
        }

        if (text.getSpanStart(EllipsisSpan.INSTANCE) != targetStart
                || text.getSpanEnd(EllipsisSpan.INSTANCE) != targetEnd) {
            text.setSpan(
                    EllipsisSpan.INSTANCE,
                    targetStart,
                    targetEnd,
                    Editable.SPAN_INCLUSIVE_EXCLUSIVE);
        }
    }

    @Override
    public Editable getText() {
        if (mRequestingAutofillStructure) {
            // crbug.com/40141623: mTextForAutofillServices must not be null here, but Autofill
            // requests can be triggered before it is initialized.
            return new SpannableStringBuilder(
                    mTextForAutofillServices != null ? mTextForAutofillServices : "");
        }
        Editable superText = super.getText();
        return superText == null ? new SpannableStringBuilder("") : superText;
    }

    @Override
    public CharSequence getAccessibilityClassName() {
        // When UrlBar is used as a read-only TextView, force Talkback to pronounce it like
        // TextView. Otherwise Talkback will say "Edit box, http://...". crbug.com/40480292
        if (isEnabled()) {
            return super.getAccessibilityClassName();
        } else {
            return TextView.class.getName();
        }
    }

    @Override
    public void replaceAllTextFromAutocomplete(String text) {
        if (DEBUG) Log.i(TAG, "replaceAllTextFromAutocomplete: " + text);
        setText(text);
    }

    @Override
    public void onAutocompleteTextStateChanged(boolean updateDisplay) {
        if (mTextChangeListener != null) {
            mTextChangeListener.onResult(getTextWithoutAutocomplete());
        }
    }

    private boolean containsRtl(CharSequence text) {
        return TextDirectionHeuristicsCompat.ANYRTL_LTR.isRtl(text, 0, text.length());
    }

    @VisibleForTesting
    void enforceMaxTextHeight() {
        if (mUseSmallTextHeight) return;

        int viewHeight = getResources().getDimensionPixelSize(R.dimen.location_bar_height);
        // Don't touch the text size if the view has not measured and shown yet, or if it's a
        // subject to custom layout constraints (e.g. CCT) that might result with font size being
        // too small.
        if (viewHeight <= 0) return;

        float effectiveFontHeightPx = getMaxHeightOfFont();

        // http://go/ui-font-deprecation: when enabled, line height will be increased by up to
        // 60%.
        effectiveFontHeightPx *= getLineHeight() / getTextSize();

        if (effectiveFontHeightPx > viewHeight) {
            // we need to shrink the text to fit in the text field.
            var scaleRatio = viewHeight / effectiveFontHeightPx;
            setTextSize(TypedValue.COMPLEX_UNIT_PX, getTextSize() * scaleRatio);
        }
    }

    void setUseSmallTextHeight(boolean useSmallTextHeight) {
        mUseSmallTextHeight = useSmallTextHeight;
    }

    @VisibleForTesting
    @Px
    float getMaxHeightOfFont() {
        var fontMetrics = getPaint().getFontMetrics();
        return fontMetrics.bottom - fontMetrics.top;
    }

    /**
     * Returns the measured width of the displayed text in pixels, caching the result across
     * repeated measurement passes to avoid UI thread layout stalls.
     *
     * <p>Text of up to {@link #MAX_URL_LENGTH_FOR_MEASUREMENT} characters is measured exactly.
     * Longer text is not handed to the text shaper and is reported as {@link
     * #MAX_REPORTED_TEXT_WIDTH_PX} wide. Callers only use the value to decide whether the text
     * overflows the available width, and then clamp it to that width, so the only requirement is
     * that the width is never under-reported: text reported as fitting is laid out without
     * scrolling. A width estimated from part of the text cannot meet that requirement, because the
     * advance of a character says nothing about the advance of the characters after it.
     */
    /* package */ @Px
    int getTextWidth() {
        CharSequence textToMeasure = getText();
        if (TextUtils.isEmpty(textToMeasure)) {
            textToMeasure = getHint();
            if (TextUtils.isEmpty(textToMeasure)) {
                return 0;
            }
        }

        int totalLength = textToMeasure.length();
        int lengthToMeasure = Math.min(totalLength, MAX_URL_LENGTH_FOR_MEASUREMENT);
        // Never hand the shaper half of a surrogate pair; it would render as a replacement glyph.
        if (lengthToMeasure < totalLength
                && Character.isHighSurrogate(textToMeasure.charAt(lengthToMeasure - 1))) {
            lengthToMeasure--;
        }
        float textSize = getPaint().getTextSize();

        // Checked before building the substring so that repeated measure passes allocate nothing.
        if (mLastMeasuredTextWidth >= 0
                && textSize == mLastMeasuredTextSize
                && totalLength == mLastMeasuredTextLength
                && mLastMeasuredText != null
                && mLastMeasuredText.length() == lengthToMeasure
                && TextUtils.regionMatches(
                        textToMeasure, 0, mLastMeasuredText, 0, lengthToMeasure)) {
            return mLastMeasuredTextWidth;
        }

        // The prefix of unmeasured text is still recorded: it keys the cache and is the sample
        // applyBoundsEllipsis() works with.
        String measuredSubstr = textToMeasure.subSequence(0, lengthToMeasure).toString();
        int width = MAX_REPORTED_TEXT_WIDTH_PX;
        if (lengthToMeasure == totalLength) {
            width = (int) Math.min(width, Math.ceil(getPaint().measureText(measuredSubstr)));
        }
        mLastMeasuredText = measuredSubstr;
        mLastMeasuredTextSize = textSize;
        mLastMeasuredTextLength = totalLength;
        mLastMeasuredTextWidth = width;
        return width;
    }

    /* package */ @Px
    int getWidthWithoutCompoundPadding() {
        return getWidth() - getCompoundPaddingLeft() - getCompoundPaddingRight();
    }

    /**
     * Span that displays ellipsis instead of the text. Used to hide portion of very large string to
     * get decent performance from TextView.
     */
    /* package */ static class EllipsisSpan extends ReplacementSpan {
        static final String ELLIPSIS = "\u2026";

        public static final EllipsisSpan INSTANCE = new EllipsisSpan();

        private final SparseIntArray mEllipsisWidthByTextSize = new SparseIntArray();
        private @Nullable Typeface mCachedTypeface;
        private @Nullable LocaleList mCachedTextLocales;

        @Override
        public int getSize(
                Paint paint,
                CharSequence text,
                int start,
                int end,
                Paint.@Nullable FontMetricsInt fm) {
            Typeface typeface = paint.getTypeface();
            LocaleList textLocales = paint.getTextLocales();
            if (!Objects.equals(mCachedTypeface, typeface)
                    || !Objects.equals(mCachedTextLocales, textLocales)) {
                mEllipsisWidthByTextSize.clear();
                mCachedTypeface = typeface;
                mCachedTextLocales = textLocales;
            }
            int key = Float.floatToRawIntBits(paint.getTextSize());
            int cached = mEllipsisWidthByTextSize.get(key, -1);
            if (cached >= 0) {
                return cached;
            }
            int width = (int) Math.ceil(paint.measureText(ELLIPSIS));
            mEllipsisWidthByTextSize.put(key, width);
            return width;
        }

        @Override
        public void draw(
                Canvas canvas,
                CharSequence text,
                int start,
                int end,
                float x,
                int top,
                int y,
                int bottom,
                Paint paint) {
            canvas.drawText(ELLIPSIS, x, y, paint);
        }
    }

    /* package */ static class BoundsEllipsisSpan extends EllipsisSpan {
        public static final BoundsEllipsisSpan INSTANCE = new BoundsEllipsisSpan();
    }

    /* package */ @Nullable Runnable getManageSearchEnginesCallback() {
        return mManageSearchEnginesCallback;
    }

    @Override
    public boolean showContextMenu(float x, float y) {
        if (mContextMenuHelper != null) {
            mContextMenuHelper.setTouchCoordinates(x, y);
        }
        mListMenuShown = false;
        try {
            return super.showContextMenu(x, y) || mListMenuShown;
        } finally {
            mListMenuShown = false;
        }
    }

    @Override
    public boolean showContextMenu() {
        if (mContextMenuHelper != null) {
            mContextMenuHelper.clearTouchCoordinates();
        }
        mListMenuShown = false;
        try {
            return super.showContextMenu() || mListMenuShown;
        } finally {
            mListMenuShown = false;
        }
    }

    /* package */ boolean hasPendingDisplayTextScrollForTesting() {
        return mPendingScroll;
    }

    /* package */ void setVisibleTextPrefixHintForTesting(CharSequence hintForTesting) {
        mVisibleTextPrefixHint = hintForTesting;
    }

    @Nullable UrlBarContextMenuHelper getContextMenuHelperForTesting() {
        return mContextMenuHelper;
    }
}
