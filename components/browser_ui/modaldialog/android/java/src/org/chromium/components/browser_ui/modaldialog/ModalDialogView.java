// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.modaldialog;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.content.res.Resources;
import android.graphics.Rect;
import android.graphics.drawable.Drawable;
import android.text.TextUtils;
import android.util.AttributeSet;
import android.util.DisplayMetrics;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.LayoutInflater;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.CompoundButton;
import android.widget.ImageButton;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.Callback;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.TimeUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.widget.BoundedLinearLayout;
import org.chromium.components.browser_ui.widget.DualControlLayout;
import org.chromium.components.browser_ui.widget.FadingEdgeScrollView;
import org.chromium.ui.UiUtils;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.listmenu.ListMenuButton;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modaldialog.ModalDialogProperties.ButtonType;
import org.chromium.ui.widget.ButtonCompat;
import org.chromium.ui.widget.TextViewWithLeading;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/** Generic dialog view for app modal or tab modal alert dialogs. */
@NullMarked
public class ModalDialogView extends BoundedLinearLayout implements View.OnClickListener {
    private static final String TAG_PREFIX = "ModalDialogViewButton";
    static final int NOT_SPECIFIED = -1;

    private static boolean sDisableButtonTapProtectionForTesting;

    private FadingEdgeScrollView mTitleScrollView;

    private FadingEdgeScrollView mModalDialogScrollView;
    private ViewGroup mTitleContainer;
    private TextView mTitleView;
    private ImageView mTitleIcon;
    private ImageView mTitleEndIcon;
    private int mTitleEndIconGravity;
    private int mTitleDefaultHorizontalPadding;
    private int mTitleDefaultTopPadding;
    private ImageButton mTitleBackButton;
    private ImageButton mTitleCloseButton;
    private ListMenuButton mTitleMoreButton;
    private LinearLayout mMessageParagraphsContainer;
    private View mMessageParagraphsSpacer;

    private LinearLayout mMenuItemsContainer;
    private ViewGroup mCustomViewContainer;
    private ViewGroup mCustomButtonBarViewContainer;
    private DualControlLayout mButtonBar;
    private LinearLayout mButtonGroup;
    private Button mPositiveButton;
    private Button mNegativeButton;
    private CheckBox mCheckboxView;
    private @Nullable Callback<Integer> mOnButtonClickedCallback;
    private @Nullable Runnable mOnEscapeCallback;
    private boolean mTitleScrollable;
    private boolean mTitleCloseButtonVisible;
    private @Nullable OnClickListener mTitleCloseButtonListener;
    private boolean mTitleBackButtonVisible;
    private @Nullable OnClickListener mTitleBackButtonListener;
    private boolean mTitleMoreButtonVisible;
    private @Nullable OnClickListener mTitleMoreButtonListener;
    private boolean mShouldWrapCustomViewScrollable;
    private boolean mFilterTouchForSecurity;
    private @Nullable Runnable mOnTouchFilteredCallback;
    private final Set<View> mTouchFilterableViews = new HashSet<>();
    private ViewGroup mFooterContainer;
    private TextView mFooterMessageView;
    private View mDialogBottomSpacer;
    private long mStartProtectingButtonTimestamp = -1;
    // The duration for which dialog buttons should not react to any tap event after this view is
    // displayed to prevent potentially unintentional user interactions. A value of zero turns off
    // this kind of tap-jacking protection.
    private long mButtonTapProtectionDurationMs;
    private boolean mBlockInput;

    private int mHorizontalMargin = NOT_SPECIFIED;
    private int mVerticalMargin = NOT_SPECIFIED;

    // Padding around the content on desktop, or NOT_SPECIFIED to keep the padding from the layout.
    private int mDesktopContentPadding = NOT_SPECIFIED;

    /** Constructor for inflating from XML. */
    public ModalDialogView(Context context, AttributeSet attrs) {
        super(context, attrs);
    }

    @Override
    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
        if (DeviceFormFactor.isNonMultiDisplayContextOnTablet(getContext())) {
            // On tablets, we set the android:windowMinWidth* attrs in the modal dialog style to
            // 280dp, so a measure mode of AT_MOST applies this value if it is smaller than the
            // measured width (which would typically be the case), causing the dialog to be shorter
            // width-wise than expected. Use MeasureSpec.EXACTLY to ensure that the measured width
            // is used, as long as it doesn't violate other width constraints.
            // TODO (crbug/369842880): Remove the check when this attr is added for phones.
            widthMeasureSpec = MeasureSpec.makeMeasureSpec(widthMeasureSpec, MeasureSpec.EXACTLY);
        }

        boolean isLargeFormFactorUiEnabled =
                ModalDialogFeatureMap.isLargeFormFactorUiEnabled(getContext());

        // Nothing to bound the width or height against.
        if (mHorizontalMargin <= 0 && mVerticalMargin <= 0 && !isLargeFormFactorUiEnabled) {
            super.onMeasure(widthMeasureSpec, heightMeasureSpec);
            return;
        }

        DisplayMetrics metrics = getResources().getDisplayMetrics();

        // Both bounds below are constants, not this view's previous measured width. Deriving them
        // from the offered width shrinks the dialog on every pass (crbug.com/557352977).
        // The spec is only rewritten where a bound applies, so an unbounded width stays AT_MOST.
        int width = MeasureSpec.getSize(widthMeasureSpec);

        // Only dialogs owning their window set a margin here; they have no parent to take one from.
        if (mHorizontalMargin > 0) {
            width = Math.min(width, Math.max(0, metrics.widthPixels - 2 * mHorizontalMargin));
            widthMeasureSpec = MeasureSpec.makeMeasureSpec(width, MeasureSpec.EXACTLY);
        }

        if (isLargeFormFactorUiEnabled) {
            width =
                    Math.min(
                            width,
                            getResources()
                                    .getDimensionPixelSize(R.dimen.modal_dialog_max_width_lff));
            widthMeasureSpec = MeasureSpec.makeMeasureSpec(width, MeasureSpec.EXACTLY);
        }

        if (mVerticalMargin > 0) {
            int dialogHeight = MeasureSpec.getSize(heightMeasureSpec);
            int maxHeight = Math.max(0, metrics.heightPixels - 2 * mVerticalMargin);
            int height = Math.min(dialogHeight, maxHeight);
            heightMeasureSpec = MeasureSpec.makeMeasureSpec(height, MeasureSpec.AT_MOST);
        }

        super.onMeasure(widthMeasureSpec, heightMeasureSpec);
    }

    @Override
    protected void onFinishInflate() {
        super.onFinishInflate();

        mTitleScrollView = findViewById(R.id.modal_dialog_title_scroll_view);
        mTitleScrollView.disableScrollbarOnTablet();
        mModalDialogScrollView = findViewById(R.id.modal_dialog_scroll_view);
        mModalDialogScrollView.disableScrollbarOnTablet();
        mTitleContainer = findViewById(R.id.title_container);
        mTitleView = mTitleContainer.findViewById(R.id.title);
        mTitleIcon = mTitleContainer.findViewById(R.id.title_icon);
        mTitleEndIcon = mTitleContainer.findViewById(R.id.title_end_icon);
        mTitleDefaultHorizontalPadding = mTitleContainer.getPaddingLeft();
        mTitleDefaultTopPadding = mTitleContainer.getPaddingTop();
        mTitleBackButton = mTitleContainer.findViewById(R.id.title_back);
        mTitleCloseButton = mTitleContainer.findViewById(R.id.title_close_button);
        mTitleMoreButton = mTitleContainer.findViewById(R.id.title_more_button);
        mMessageParagraphsContainer = findViewById(R.id.message_paragraphs_container);
        mMessageParagraphsSpacer = findViewById(R.id.message_paragraphs_bottom_spacer);
        mMenuItemsContainer = findViewById(R.id.menu_items_container);
        mCustomViewContainer = findViewById(R.id.custom_view_not_in_scrollable);
        mCustomButtonBarViewContainer = findViewById(R.id.custom_button_bar);
        mCheckboxView = findViewById(R.id.modal_dialog_checkbox);
        mButtonBar = findViewById(R.id.button_bar);
        mPositiveButton = findViewById(R.id.positive_button);
        mNegativeButton = findViewById(R.id.negative_button);
        setupClickableView(mPositiveButton, ButtonType.POSITIVE);
        setupClickableView(mNegativeButton, ButtonType.NEGATIVE);

        mFooterContainer = findViewById(R.id.footer);
        mFooterMessageView = findViewById(R.id.footer_message);
        mButtonGroup = findViewById(R.id.button_group);
        mFooterContainer.setBackgroundColor(
                SemanticColorUtils.getColorSurfaceContainerLow(getContext()));
        mDialogBottomSpacer = findViewById(R.id.dialog_bottom_spacer);

        if (ModalDialogFeatureMap.sModalDialogUiPolish.isEnabled()) {
            applyTitleAndButtonBarSpacing();
        }
        if (ModalDialogFeatureMap.isDesktopUiEnabled(getContext())) {
            mDesktopContentPadding =
                    getResources()
                            .getDimensionPixelSize(R.dimen.modal_dialog_content_padding_desktop);
            mTitleDefaultHorizontalPadding = mDesktopContentPadding;
            mTitleDefaultTopPadding = mDesktopContentPadding;
            applyDesktopPadding();
        }

        updateContentVisibility();
        updateCheckboxVisibility();
        updateButtonVisibility();

        // If a scroll view can not be scrolled, make it not focusable so that the focusing
        // behavior for hardware keyboard is less confusing.
        // See https://codereview.chromium.org/2939883002.
        View.OnLayoutChangeListener focusableOnlyWhenScrollable =
                (v, left, top, right, bottom, oldLeft, oldTop, oldRight, oldBottom) -> {
                    boolean isScrollable = v.canScrollVertically(-1) || v.canScrollVertically(1);
                    v.setFocusable(isScrollable);
                };
        mTitleScrollView.addOnLayoutChangeListener(focusableOnlyWhenScrollable);
        mModalDialogScrollView.addOnLayoutChangeListener(focusableOnlyWhenScrollable);
    }

    @VisibleForTesting
    public static String getTagForButtonType(@ButtonType int buttonType) {
        return TAG_PREFIX + buttonType;
    }

    private @ButtonType int getButtonTypeForTag(Object tag) {
        assert tag instanceof String;
        String tagString = (String) tag;
        Integer buttonType = Integer.parseInt(tagString.substring(TAG_PREFIX.length()));
        assert buttonType != null;
        return buttonType;
    }

    private void setupClickableView(View view, @ButtonType int buttonType) {
        setFilterTouchForSecurityIfNecessary(view);
        view.setTag(getTagForButtonType(buttonType));
        view.setOnClickListener(this);
    }

    // View.OnClickListener implementation.
    @Override
    public void onClick(View v) {
        if (isWithinButtonTapProtectionPeriod()) return;
        assumeNonNull(mOnButtonClickedCallback).onResult(getButtonTypeForTag(v.getTag()));
    }

    // Dialog buttons will not react to any tap event for a short period after this view is
    // displayed. This is to prevent potentially unintentional user interactions.
    private boolean isWithinButtonTapProtectionPeriod() {
        if (sDisableButtonTapProtectionForTesting) return false;

        // Not set by feature clients.
        if (mButtonTapProtectionDurationMs == 0) return false;

        // The view has not even started animating yet.
        if (mStartProtectingButtonTimestamp < 0) return true;

        // Calculate whether we are still within the button protection period and reset the timer to
        // prevent further tapjacking vectors.
        long timestamp = TimeUtils.elapsedRealtimeMillis();
        boolean shortEventAfterLastEvent =
                timestamp <= mStartProtectingButtonTimestamp + mButtonTapProtectionDurationMs;
        mStartProtectingButtonTimestamp = timestamp;

        // True if not showing for sufficient time.
        return shortEventAfterLastEvent;
    }

    @Override
    protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        // If the dialog is shown without animation, onEnterAnimationStarted will not be called.
        // We start the tap protection period here when the view is attached to ensure buttons
        // are not permanently blocked. If there is an animation, onEnterAnimationStarted will
        // be called later and will override this timestamp.
        if (mStartProtectingButtonTimestamp < 0) {
            mStartProtectingButtonTimestamp = TimeUtils.elapsedRealtimeMillis();
        }
    }

    @Override
    protected void onDetachedFromWindow() {
        super.onDetachedFromWindow();
        // Reset the timestamp when detached so that it can be correctly re-initialized
        // when the view is attached again.
        mStartProtectingButtonTimestamp = -1;
    }

    /**
     * Callback when view is starting to appear on screen.
     *
     * @param animationDuration Duration of enter animation.
     */
    void onEnterAnimationStarted(long animationDuration) {
        // Start button protection as soon as dialog is presented, but timer is kicked off in the
        // middle of the animation.
        mStartProtectingButtonTimestamp = TimeUtils.elapsedRealtimeMillis() + animationDuration / 2;
    }

    /**
     * Replays the button tap protection period from now. This should be called when the dialog
     * becomes visible to the user later than when it was presented, e.g. when the hosting
     * activity's enter animation completes.
     */
    void replayButtonTapProtection() {
        if (mStartProtectingButtonTimestamp < 0) return;

        mStartProtectingButtonTimestamp =
                Math.max(mStartProtectingButtonTimestamp, TimeUtils.elapsedRealtimeMillis());
    }

    /**
     * @param callback The {@link Callback<Integer>} when a button on the dialog button bar is
     *     clicked. The {@link Integer} indicates the button type.
     */
    void setOnButtonClickedCallback(Callback<Integer> callback) {
        mOnButtonClickedCallback = callback;
    }

    /**
     * @param callback The {@link Runnable} to invoke when the keyboard escape key is pressed.
     */
    void setOnEscapeCallback(@Nullable Runnable callback) {
        mOnEscapeCallback = callback;
    }

    /**
     * @param title The title of the dialog.
     */
    public void setTitle(CharSequence title) {
        mTitleView.setText(title);
        updateContentVisibility();
    }

    /**
     * @param listener The listener for the title's close button.
     */
    void setTitleCloseButtonClickListener(OnClickListener listener) {
        mTitleCloseButtonListener = listener;
        if (mTitleCloseButton != null) {
            mTitleCloseButton.setOnClickListener(listener);
        }
    }

    /**
     * @param visible Whether the title's close button should be visible.
     */
    void setTitleCloseButtonVisible(boolean visible) {
        mTitleCloseButtonVisible = visible;
        if (mTitleCloseButton != null) {
            mTitleCloseButton.setVisibility(visible ? View.VISIBLE : View.GONE);
        }
        updateContentVisibility();
    }

    /**
     * @param maxLines The maximum number of title lines.
     */
    public void setTitleMaxLines(int maxLines) {
        mTitleView.setMaxLines(maxLines);
    }

    /**
     * @param drawable The icon drawable on the title.
     */
    public void setTitleIcon(Drawable drawable) {
        mTitleIcon.setImageDrawable(drawable);
        updateContentVisibility();
    }

    /**
     * @param drawable The icon drawable on the title at the end.
     */
    public void setTitleEndIcon(Drawable drawable) {
        mTitleEndIcon.setImageDrawable(drawable);
        updateTitleEndIconLayoutParams();
        updateContentVisibility();
    }

    /**
     * @param gravity The {@link Gravity} of the icon at the end of the title.
     */
    public void setTitleEndIconGravity(int gravity) {
        mTitleEndIconGravity = gravity;
        updateTitleEndIconLayoutParams();
    }

    private void updateTitleEndIconLayoutParams() {
        ViewGroup.LayoutParams layoutParams = mTitleEndIcon.getLayoutParams();
        if (!(layoutParams instanceof LinearLayout.LayoutParams)) return;

        LinearLayout.LayoutParams params = (LinearLayout.LayoutParams) layoutParams;
        params.gravity =
                mTitleEndIconGravity != Gravity.NO_GRAVITY
                        ? mTitleEndIconGravity
                        : Gravity.CENTER_VERTICAL;
        int startMargin = 0;
        int topMargin = 0;
        if (params.gravity == Gravity.TOP) {
            startMargin =
                    getContext()
                            .getResources()
                            .getDimensionPixelSize(
                                    R.dimen.modal_dialog_title_end_icon_start_margin);
            Drawable drawable = mTitleEndIcon.getDrawable();
            if (drawable != null) {
                // Vertically center the icon against the first line of the title text.
                int iconHeight = drawable.getIntrinsicHeight();
                int lineHeight = mTitleView.getLineHeight();
                if (iconHeight > 0 && lineHeight > iconHeight) {
                    topMargin = (lineHeight - iconHeight) / 2;
                }
            }
        }
        params.setMarginStart(startMargin);
        params.topMargin = topMargin;
        mTitleEndIcon.setLayoutParams(params);
    }

    /**
     * @param titleScrollable Whether the title is scrollable with the message.
     */
    void setTitleScrollable(boolean titleScrollable) {
        if (mTitleScrollable == titleScrollable) return;

        mTitleScrollable = titleScrollable;
        CharSequence title = mTitleView.getText();
        Drawable icon = mTitleIcon.getDrawable();
        Drawable endIcon = mTitleEndIcon.getDrawable();

        // Hide the previous title container since the scrollable and non-scrollable title container
        // should not be shown at the same time.
        mTitleContainer.setVisibility(View.GONE);

        mTitleContainer =
                findViewById(
                        titleScrollable ? R.id.scrollable_title_container : R.id.title_container);
        mTitleView = mTitleContainer.findViewById(R.id.title);
        mTitleIcon = mTitleContainer.findViewById(R.id.title_icon);
        mTitleEndIcon = mTitleContainer.findViewById(R.id.title_end_icon);
        updateTitleEndIconLayoutParams();
        mTitleCloseButton = mTitleContainer.findViewById(R.id.title_close_button);
        if (mTitleCloseButton != null) {
            mTitleCloseButton.setVisibility(mTitleCloseButtonVisible ? View.VISIBLE : View.GONE);
            mTitleCloseButton.setOnClickListener(mTitleCloseButtonListener);
        }

        mTitleBackButton = mTitleContainer.findViewById(R.id.title_back);
        if (mTitleBackButton != null) {
            mTitleBackButton.setVisibility(mTitleBackButtonVisible ? View.VISIBLE : View.GONE);
            mTitleBackButton.setOnClickListener(mTitleBackButtonListener);
        }

        mTitleMoreButton = mTitleContainer.findViewById(R.id.title_more_button);
        if (mTitleMoreButton != null) {
            mTitleMoreButton.setVisibility(mTitleMoreButtonVisible ? View.VISIBLE : View.GONE);
            mTitleMoreButton.setOnClickListener(mTitleMoreButtonListener);
        }
        setTitle(title);
        setTitleIcon(icon);
        setTitleEndIcon(endIcon);

        LayoutParams layoutParams = (LayoutParams) mCustomViewContainer.getLayoutParams();
        if (titleScrollable) {
            layoutParams.height = LayoutParams.WRAP_CONTENT;
            layoutParams.weight = 0;
            mTitleScrollView.setEdgeVisibility(
                    FadingEdgeScrollView.EdgeType.FADING, FadingEdgeScrollView.EdgeType.FADING);
        } else {
            layoutParams.height = 0;
            layoutParams.weight = 1;
            mTitleScrollView.setEdgeVisibility(
                    FadingEdgeScrollView.EdgeType.NONE, FadingEdgeScrollView.EdgeType.NONE);
        }
        mCustomViewContainer.setLayoutParams(layoutParams);
    }

    void setWrapCustomViewInScrollable(boolean shouldWrapCustomViewInScrollable) {
        if (mShouldWrapCustomViewScrollable == shouldWrapCustomViewInScrollable) return;
        mShouldWrapCustomViewScrollable = shouldWrapCustomViewInScrollable;

        List<View> storedChildViews = new ArrayList<>();
        int wasVisible = mCustomViewContainer.getVisibility();
        for (int i = 0; i < mCustomViewContainer.getChildCount(); i++) {
            storedChildViews.add(mCustomViewContainer.getChildAt(0));
        }

        mCustomViewContainer.setVisibility(View.GONE);
        mCustomViewContainer =
                findViewById(
                        mShouldWrapCustomViewScrollable
                                ? R.id.custom_view_in_scrollable
                                : R.id.custom_view_not_in_scrollable);
        mCustomViewContainer.removeAllViews();
        for (View view : storedChildViews) {
            UiUtils.removeViewFromParent(view);
            mCustomViewContainer.addView(view);
        }
        mCustomViewContainer.setVisibility(wasVisible);
        updateContentVisibility();
    }

    /**
     * @param filterTouchForSecurity Whether button touch events should be filtered when buttons are
     *                               obscured by another visible window.
     */
    void setFilterTouchForSecurity(boolean filterTouchForSecurity) {
        if (mFilterTouchForSecurity == filterTouchForSecurity) return;

        mFilterTouchForSecurity = filterTouchForSecurity;
        if (filterTouchForSecurity) {
            mTouchFilterableViews.forEach(this::setupFilterTouchForView);
        } else {
            assert false : "Shouldn't remove touch filter after setting it up";
        }
    }

    /**
     * @param duration The duration for which dialog buttons should not react to any tap event after
     *         this view is displayed to prevent potentially unintentional user interactions.
     */
    void setButtonTapProtectionDurationMs(long duration) {
        mButtonTapProtectionDurationMs = duration;
    }

    private void setFilterTouchForSecurityIfNecessary(View view) {
        if (mFilterTouchForSecurity) {
            setupFilterTouchForView(view);
        } else {
            mTouchFilterableViews.add(view);
        }
    }

    /** Setup touch filters to block events when buttons are obscured by another window. */
    private void setupFilterTouchForView(View view) {
        view.setFilterTouchesWhenObscured(true);
        view.setOnTouchListener(
                (View v, MotionEvent ev) -> {
                    boolean shouldBlockTouchEvent =
                            (ev.getFlags() & MotionEvent.FLAG_WINDOW_IS_PARTIALLY_OBSCURED) != 0;
                    if (shouldBlockTouchEvent
                            && mOnTouchFilteredCallback != null
                            && ev.getAction() == MotionEvent.ACTION_DOWN) {
                        mOnTouchFilteredCallback.run();
                    }
                    return shouldBlockTouchEvent;
                });
    }


    /**
     * @param callback The callback is called when touch event is filtered because of an overlay
     *                 window.
     */
    void setOnTouchFilteredCallback(Runnable callback) {
        mOnTouchFilteredCallback = callback;
    }

    void setupButtonGroup(ModalDialogProperties.ModalDialogButtonSpec[] buttonSpecList) {
        // There are flows can dynamically change the button, so remove all the previous buttons
        // before adding new ones.
        if (mButtonGroup.getChildCount() > 0) {
            mButtonGroup.removeAllViews();
        }
        int numButtons = buttonSpecList != null ? buttonSpecList.length : 0;
        mButtonGroup.setVisibility(numButtons > 0 ? View.VISIBLE : View.GONE);

        for (int i = 0; i < numButtons; i++) {
            ModalDialogProperties.ModalDialogButtonSpec spec = buttonSpecList[i];
            // We can get rid of the button by just leaving the text blank.
            if (TextUtils.isEmpty(spec.getText())) {
                continue;
            }

            int style = 0;
            if (numButtons == 1) {
                style = R.style.FilledButton_Tonal_ThemeOverlay_SingleButton;
            } else {
                if (i == 0) {
                    style = R.style.FilledButton_Tonal_ThemeOverlay_TopButton;
                } else if (i == numButtons - 1) {
                    style = R.style.FilledButton_Tonal_ThemeOverlay_BottomButton;
                } else {
                    style = R.style.FilledButton_Tonal_ThemeOverlay_MiddleButton;
                }
            }

            Button button = new ButtonCompat(mButtonGroup.getContext(), style);
            button.setText(spec.getText());
            button.setContentDescription(spec.getContentDescription());

            int buttonPaddingPx =
                    getContext()
                            .getResources()
                            .getDimensionPixelSize(R.dimen.modal_dialog_button_group_padding);
            button.setPadding(buttonPaddingPx, buttonPaddingPx, buttonPaddingPx, buttonPaddingPx);

            setupClickableView(button, spec.getButtonType());
            setFilterTouchForSecurityIfNecessary(button);
            mButtonGroup.addView(button);
        }
        updateContentVisibility();
    }

    /**
     * Fills the dialog's message area with multiple paragraphs of text. This will clear any message
     * text previously set by other methods.
     *
     * @param paragraphs An {@link ArrayList} of {@link CharSequence} to display as paragraphs.
     */
    public void setMessageParagraphs(@Nullable ArrayList<CharSequence> paragraphs) {
        mMessageParagraphsContainer.removeAllViews();

        if (paragraphs == null || paragraphs.isEmpty()) {
            updateContentVisibility();
            return;
        }

        LayoutInflater inflater = LayoutInflater.from(getContext());

        for (CharSequence paragraphText : paragraphs) {
            TextViewWithLeading paragraphView =
                    (TextViewWithLeading)
                            inflater.inflate(
                                    R.layout.modal_dialog_paragraph_view,
                                    mMessageParagraphsContainer,
                                    false);
            paragraphView.setText(paragraphText);
            UiUtils.maybeSetLinkMovementMethod(paragraphView);
            maybeApplyDesktopPadding(paragraphView);
            mMessageParagraphsContainer.addView(paragraphView);
        }
        updateContentVisibility();
    }

    public TextView getMessageParagraphAtIndexForTesting(int index) {
        int childCount = mMessageParagraphsContainer.getChildCount();
        assert index >= 0 && index < childCount
                : "Index "
                        + index
                        + " is out of bounds. The container has "
                        + childCount
                        + " children.";
        return (TextView) mMessageParagraphsContainer.getChildAt(index);
    }

    /**
     * Fills the dialog with menu items. This will clear any previously set menu items.
     *
     * @param menuItems An {@link ArrayList} of {@link ModalDialogProperties.ModalDialogMenuItem} to
     *     display.
     */
    public void setMenuItems(
            @Nullable ArrayList<ModalDialogProperties.ModalDialogMenuItem> menuItems) {
        mMenuItemsContainer.removeAllViews();

        if (menuItems == null || menuItems.isEmpty()) {
            updateContentVisibility();
            return;
        }

        LayoutInflater inflater = LayoutInflater.from(getContext());
        for (ModalDialogProperties.ModalDialogMenuItem item : menuItems) {
            TextView itemView =
                    (TextView)
                            inflater.inflate(
                                    R.layout.modal_dialog_menu_item_view,
                                    mMenuItemsContainer,
                                    false);
            itemView.setText(item.getText());
            itemView.setCompoundDrawablesRelativeWithIntrinsicBounds(
                    item.getIcon(), null, null, null);
            itemView.setOnClickListener((v) -> item.getCallback().run());
            maybeApplyDesktopPadding(itemView);
            mMenuItemsContainer.addView(itemView);
        }
        updateContentVisibility();
    }

    /** Sets the listener for the checkbox. */
    void setOnCheckboxCheckedChangeListener(
            CompoundButton.@Nullable OnCheckedChangeListener listener) {
        mCheckboxView.setOnCheckedChangeListener(listener);
    }

    /**
     * @param text The text of the checkbox.
     */
    void setCheckboxText(CharSequence text) {
        mCheckboxView.setText(text);
        updateCheckboxVisibility();
    }

    /**
     * @param checked The checked state of the checkbox.
     */
    void setCheckboxChecked(boolean checked) {
        if (mCheckboxView.isChecked() != checked) {
            mCheckboxView.setChecked(checked);
        }
    }

    /**
     * @return Whether the checkbox is checked.
     */
    public boolean isCheckboxChecked() {
        return mCheckboxView.isChecked();
    }

    /**
     * @param view The customized view in the dialog content.
     */
    void setCustomView(View view) {
        if (mCustomViewContainer.getChildCount() > 0) mCustomViewContainer.removeAllViews();

        if (view != null) {
            UiUtils.removeViewFromParent(view);
            mCustomViewContainer.addView(view);
            mCustomViewContainer.setVisibility(View.VISIBLE);
        } else {
            mCustomViewContainer.setVisibility(View.GONE);
        }
        updateContentVisibility();
    }

    /** @param view The customized button bar for the dialog. */
    void setCustomButtonBar(View view) {
        if (mCustomButtonBarViewContainer.getChildCount() > 0) {
            mCustomButtonBarViewContainer.removeAllViews();
        }

        if (view != null) {
            UiUtils.removeViewFromParent(view);
            mCustomButtonBarViewContainer.addView(view);
            mCustomButtonBarViewContainer.setVisibility(View.VISIBLE);
            assert mCustomButtonBarViewContainer.getChildCount() > 0
                    : "The CustomButtonBar cannot be empty.";

        } else {
            mCustomButtonBarViewContainer.setVisibility(View.GONE);
        }
        updateButtonVisibility();
    }

    /**
     * @param buttonType Indicates which button should be returned.
     */
    private Button getButton(@ButtonType int buttonType) {
        Button button = findViewWithTag(getTagForButtonType(buttonType));
        assert button != null : "Tried to retrieve a button that doesn't exist.";
        return button;
    }

    /**
     * Sets button text for the specified button. If {@code buttonText} is empty or null, the
     * specified button will not be visible.
     *
     * @param buttonType The {@link ButtonType} of the button.
     * @param buttonText The text to be set on the specified button.
     */
    void setButtonText(@ButtonType int buttonType, String buttonText) {
        getButton(buttonType).setText(buttonText);
        updateButtonVisibility();
    }

    /**
     * Sets the minimum horizontal margin relative to the window that this view can assume. This
     * method does not trigger a measure pass, and it is expected that this value is set before the
     * view is measured.
     *
     * @param margin The horizontal margin (in px) that the dialog should use.
     */
    void setHorizontalMargin(int margin) {
        mHorizontalMargin = margin;
    }

    int getHorizontalMarginForTesting() {
        return mHorizontalMargin;
    }

    /**
     * Sets the minimum vertical margin relative to the window that this view can assume. This
     * method does not trigger a measure pass, and it is expected that this value is set before the
     * view is measured.
     *
     * @param margin The vertical margin (in px) that the dialog should use.
     */
    void setVerticalMargin(int margin) {
        mVerticalMargin = margin;
    }

    int getVerticalMarginForTesting() {
        return mVerticalMargin;
    }

    /**
     * Set padding to the dialog view.
     *
     * @param padding The padding to be applied to the dialog view.
     */
    void setPadding(Rect padding) {
        setPadding(padding.left, padding.top, padding.right, padding.bottom);
        updateContentVisibility();
    }

    /**
     * Sets content description for the specified button.
     *
     * @param buttonType The {@link ButtonType} of the button.
     * @param contentDescription The content description to be set for the specified button.
     */
    void setButtonContentDescription(@ButtonType int buttonType, String contentDescription) {
        getButton(buttonType).setContentDescription(contentDescription);
    }

    /**
     * @param buttonType The {@link ButtonType} of the button.
     * @param enabled Whether the specified button should be enabled.
     */
    void setButtonEnabled(@ButtonType int buttonType, boolean enabled) {
        getButton(buttonType).setEnabled(enabled);
    }

    /**
     * @param message The message in the dialog footer.
     */
    void setFooterMessage(CharSequence message) {
        mFooterMessageView.setText(message);
        UiUtils.maybeSetLinkMovementMethod(mFooterMessageView);
        updateContentVisibility();
    }

    /**
     * @param shouldBlockInputs Whether all inputs on the modal dialog should be blocked.
     */
    void blockInputs(boolean shouldBlockInputs) {
        mBlockInput = shouldBlockInputs;
    }

    public boolean isBlockInputForTesting() {
        return mBlockInput;
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent e) {
        if (mBlockInput) return true;

        return super.dispatchTouchEvent(e);
    }

    private void updateContentVisibility() {
        boolean titleVisible = !TextUtils.isEmpty(mTitleView.getText());
        boolean titleIconVisible = mTitleIcon.getDrawable() != null;
        boolean titleCloseVisible =
                mTitleCloseButton != null && mTitleCloseButton.getVisibility() == View.VISIBLE;
        boolean titleEndIconVisible = mTitleEndIcon.getDrawable() != null;
        boolean titleContainerVisible =
                titleVisible || titleIconVisible || titleEndIconVisible || titleCloseVisible;
        boolean messageParagraphsVisible = mMessageParagraphsContainer.getChildCount() > 0;
        boolean menuItemsVisible = mMenuItemsContainer.getChildCount() > 0;
        boolean multipleParagraphsVisible = mMessageParagraphsContainer.getChildCount() > 1;

        boolean scrollViewVisible =
                (mTitleScrollable && titleContainerVisible)
                        || messageParagraphsVisible
                        || menuItemsVisible;

        boolean footerMessageVisible = !TextUtils.isEmpty(mFooterMessageView.getText());
        boolean modalDialogScrollViewVisible =
                mShouldWrapCustomViewScrollable || mButtonGroup.getVisibility() == View.VISIBLE;

        final int titleHorizontalPadding;
        if (mTitleBackButton.getVisibility() == View.VISIBLE) {
            titleHorizontalPadding =
                    getContext()
                            .getResources()
                            .getDimensionPixelSize(R.dimen.modal_dialog_title_with_icons_padding);
        } else {
            titleHorizontalPadding = mTitleDefaultHorizontalPadding;
        }
        // The close button's 48dp box is larger than its icon. With it, smaller top and end
        // paddings keep the icon at the content padding and vertically centered with the title.
        int titleTopPadding = mTitleDefaultTopPadding;
        int titleEndPadding = mTitleDefaultHorizontalPadding;
        // TODO(crbug.com/552592781): Drop the flag check once ModalDialogUiPolish is removed.
        if (mTitleCloseButtonVisible && ModalDialogFeatureMap.sModalDialogUiPolish.isEnabled()) {
            Resources resources = getResources();
            titleTopPadding -=
                    resources.getDimensionPixelSize(
                            R.dimen.modal_dialog_title_close_button_top_inset);
            titleEndPadding -=
                    resources.getDimensionPixelSize(
                            R.dimen.modal_dialog_title_close_button_end_inset);
        }
        mTitleContainer.setPaddingRelative(
                titleHorizontalPadding,
                titleTopPadding,
                titleEndPadding,
                mTitleContainer.getPaddingBottom());
        // The title is the row's only weighted view. Keep it INVISIBLE while the row is shown, so
        // views after it, like the close button, stay at the end.
        mTitleView.setVisibility(
                titleVisible ? View.VISIBLE : (titleContainerVisible ? View.INVISIBLE : View.GONE));
        mTitleIcon.setVisibility(titleIconVisible ? View.VISIBLE : View.GONE);
        mTitleEndIcon.setVisibility(titleEndIconVisible ? View.VISIBLE : View.GONE);
        mTitleContainer.setVisibility(titleContainerVisible ? View.VISIBLE : View.GONE);
        mMessageParagraphsContainer.setVisibility(
                messageParagraphsVisible ? View.VISIBLE : View.GONE);
        mMessageParagraphsSpacer.setVisibility(
                multipleParagraphsVisible ? View.VISIBLE : View.GONE);
        mMenuItemsContainer.setVisibility(menuItemsVisible ? View.VISIBLE : View.GONE);
        mTitleScrollView.setVisibility(scrollViewVisible ? View.VISIBLE : View.GONE);
        mModalDialogScrollView.setVisibility(
                modalDialogScrollViewVisible ? View.VISIBLE : View.GONE);
        mFooterContainer.setVisibility(footerMessageVisible ? View.VISIBLE : View.GONE);

        boolean buttonBarVisible = mButtonBar.getVisibility() == View.VISIBLE;
        boolean customButtonBarVisible =
                mCustomButtonBarViewContainer.getVisibility() == View.VISIBLE;
        boolean buttonGroupVisible = mButtonGroup.getVisibility() == View.VISIBLE;
        boolean customViewVisible = mCustomViewContainer.getVisibility() == View.VISIBLE;
        boolean checkboxVisible = mCheckboxView.getVisibility() == View.VISIBLE;

        // The footer, button bars, and custom views are responsible for their own bottom padding.
        boolean bottomPaddingExists =
                buttonBarVisible
                        || customButtonBarVisible
                        || buttonGroupVisible
                        || footerMessageVisible
                        || (customViewVisible && !checkboxVisible);
        // The title, paragraph views, and checkbox views are not. So if the lowest view in the
        // dialog is one of these, add additional padding to the bottom of the dialog.
        int bottomSpacerHeight =
                getContext()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.modal_dialog_bottom_spacer_height);
        boolean spacerVisible = !bottomPaddingExists && getPaddingBottom() < bottomSpacerHeight;
        mDialogBottomSpacer.setVisibility(spacerVisible ? View.VISIBLE : View.GONE);
    }

    private void updateCheckboxVisibility() {
        if (mCheckboxView == null) return;
        boolean checkboxVisible = !TextUtils.isEmpty(mCheckboxView.getText());
        mCheckboxView.setVisibility(checkboxVisible ? View.VISIBLE : View.GONE);
        updateContentVisibility();
    }

    private void updateButtonVisibility() {
        boolean positiveButtonVisible = !TextUtils.isEmpty(mPositiveButton.getText());
        boolean negativeButtonVisible = !TextUtils.isEmpty(mNegativeButton.getText());
        boolean customButtonBarViewVisible =
                mCustomButtonBarViewContainer.getVisibility() == View.VISIBLE;
        boolean defaultButtonBarVisible =
                (positiveButtonVisible || negativeButtonVisible) && !customButtonBarViewVisible;

        mPositiveButton.setVisibility(positiveButtonVisible ? View.VISIBLE : View.GONE);
        mNegativeButton.setVisibility(negativeButtonVisible ? View.VISIBLE : View.GONE);
        mButtonBar.setVisibility(defaultButtonBarVisible ? View.VISIBLE : View.GONE);
        updateContentVisibility();
    }

    /**
     * Sets the title row and button bar spacing, replacing the values from the layout.
     *
     * <p>TODO(crbug.com/552592781): Move these values into modal_dialog_title.xml and
     * modal_dialog_view.xml, and remove this method, once ModalDialogUiPolish is removed.
     */
    private void applyTitleAndButtonBarSpacing() {
        Resources resources = getResources();
        mTitleDefaultTopPadding =
                resources.getDimensionPixelSize(R.dimen.modal_dialog_title_top_padding);

        int iconSize = resources.getDimensionPixelSize(R.dimen.modal_dialog_title_icon_size);
        int iconEndMargin =
                resources.getDimensionPixelSize(R.dimen.modal_dialog_title_icon_end_margin);
        applyTitleIconLayout(mTitleIcon, iconSize, iconEndMargin);
        View scrollableTitleContainer = findViewById(R.id.scrollable_title_container);
        if (scrollableTitleContainer != null) {
            ImageView scrollableTitleIcon = scrollableTitleContainer.findViewById(R.id.title_icon);
            if (scrollableTitleIcon != null) {
                applyTitleIconLayout(scrollableTitleIcon, iconSize, iconEndMargin);
            }
        }

        int buttonBarHorizontalPadding =
                resources.getDimensionPixelSize(R.dimen.modal_dialog_button_bar_horizontal_padding);
        mButtonBar.setPaddingRelative(
                buttonBarHorizontalPadding,
                resources.getDimensionPixelSize(R.dimen.modal_dialog_button_bar_top_padding),
                buttonBarHorizontalPadding,
                resources.getDimensionPixelSize(R.dimen.modal_dialog_button_bar_bottom_padding));
        mButtonBar.setHorizontalMarginBetweenViews(
                resources.getDimensionPixelSize(R.dimen.modal_dialog_button_bar_spacing));
    }

    private static void applyTitleIconLayout(ImageView icon, int size, int endMargin) {
        MarginLayoutParams params = (MarginLayoutParams) icon.getLayoutParams();
        params.width = size;
        params.height = size;
        params.setMarginEnd(endMargin);
        icon.setLayoutParams(params);
    }

    /**
     * Applies the tighter desktop spacing to the rows below the title. The title row takes its
     * padding from {@link #updateContentVisibility}.
     */
    private void applyDesktopPadding() {
        int padding = mDesktopContentPadding;
        setHorizontalPadding(mButtonGroup, padding);
        setHorizontalPadding(mFooterMessageView, padding);

        MarginLayoutParams checkboxParams = (MarginLayoutParams) mCheckboxView.getLayoutParams();
        checkboxParams.setMarginStart(padding);
        checkboxParams.setMarginEnd(padding);
        mCheckboxView.setLayoutParams(checkboxParams);

        mButtonBar.setPaddingRelative(
                padding,
                mButtonBar.getPaddingTop(),
                padding,
                getResources()
                        .getDimensionPixelSize(
                                R.dimen.modal_dialog_button_bar_bottom_padding_desktop));
    }

    /** Applies the desktop horizontal padding to a row added after inflation, if needed. */
    private void maybeApplyDesktopPadding(View view) {
        if (mDesktopContentPadding == NOT_SPECIFIED) return;
        setHorizontalPadding(view, mDesktopContentPadding);
    }

    private static void setHorizontalPadding(View view, int padding) {
        view.setPaddingRelative(padding, view.getPaddingTop(), padding, view.getPaddingBottom());
    }

    public static void disableButtonTapProtectionForTesting() {
        boolean oldValue = sDisableButtonTapProtectionForTesting;
        sDisableButtonTapProtectionForTesting = true;
        ResettersForTesting.register(() -> sDisableButtonTapProtectionForTesting = oldValue);
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (mBlockInput) {
            // Do not block system keys
            if (event.isSystem()) {
                return super.dispatchKeyEvent(event);
            }
            return true;
        }

        if (mOnEscapeCallback != null
                && event.getKeyCode() == KeyEvent.KEYCODE_ESCAPE
                && event.getAction() == KeyEvent.ACTION_DOWN
                && event.getRepeatCount() == 0) {
            mOnEscapeCallback.run();
            return true;
        }
        return super.dispatchKeyEvent(event);
    }

    void setTitleMoreButtonClickListener(OnClickListener listener) {
        mTitleMoreButtonListener = listener;
        mTitleMoreButton.setOnClickListener(listener);
    }

    void setTitleBackButtonClickListener(OnClickListener listener) {
        mTitleBackButtonListener = listener;
        mTitleBackButton.setOnClickListener(listener);
    }

    void setTitleBackButtonVisible(boolean visible) {
        mTitleBackButtonVisible = visible;
        mTitleBackButton.setVisibility(visible ? View.VISIBLE : View.GONE);
        updateContentVisibility();
    }

    void setMoreMenuVisible(boolean visible) {
        mTitleMoreButtonVisible = visible;
        mTitleMoreButton.setVisibility(visible ? View.VISIBLE : View.GONE);
        updateContentVisibility();
    }
}
