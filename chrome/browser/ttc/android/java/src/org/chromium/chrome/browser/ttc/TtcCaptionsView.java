// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.content.res.Resources;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.text.TextUtils;
import android.util.TypedValue;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewStub;
import android.view.accessibility.CaptioningManager;
import android.view.accessibility.CaptioningManager.CaptionStyle;
import android.widget.TextView;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;

/**
 * The TTC captions on large screens: a dark bar centered at the bottom of the content area showing
 * the current exchange, what the user said and the model's reply, newest text in view, see {@link
 * TtcCaptionsScrollView}. Follows the system caption style, as Live Caption does: its text size,
 * text and background colors, typeface and text edges. Shows only while it has text and {@link
 * #setShown} allows it.
 */
@NullMarked
class TtcCaptionsView {
    // About how many lines of text the captions show, beyond which they scroll.
    private static final int MAX_LINES = 3;

    private final ViewGroup mParent;
    private final TtcCaptionsScrollView mView;
    private final TextView mUserText;
    private final TextView mModelText;
    private final GradientDrawable mBackground;
    private final CaptioningManager mCaptioningManager;
    // The text size and typeface before the caption style is applied.
    private final float mTextSizePx;
    private final @Nullable Typeface mTypeface;
    private final CaptioningManager.CaptioningChangeListener mCaptioningListener =
            new CaptioningManager.CaptioningChangeListener() {
                @Override
                public void onUserStyleChanged(CaptionStyle userStyle) {
                    applyCaptionStyle();
                }

                @Override
                public void onFontScaleChanged(float fontScale) {
                    applyCaptionStyle();
                }
            };
    private boolean mShown;

    /**
     * Inflates the captions, hidden, in place of {@code stub}, so that they're drawn where it is
     * among its siblings, e.g. below the bottom sheet and the tab switcher.
     */
    static TtcCaptionsView create(ViewStub stub) {
        // Not ViewStub#inflate(), which would give the captions the stub's layout params, dropping
        // the gravity and margins from ttc_captions.xml.
        ViewGroup parent = (ViewGroup) stub.getParent();
        TtcCaptionsScrollView view =
                (TtcCaptionsScrollView)
                        LayoutInflater.from(parent.getContext())
                                .inflate(R.layout.ttc_captions, parent, false);
        int index = parent.indexOfChild(stub);
        parent.removeViewInLayout(stub);
        parent.addView(view, index);
        return new TtcCaptionsView(parent, view);
    }

    private TtcCaptionsView(ViewGroup parent, TtcCaptionsScrollView view) {
        mParent = parent;
        mView = view;
        mUserText = view.findViewById(R.id.ttc_captions_user);
        mModelText = view.findViewById(R.id.ttc_captions_model);
        mBackground = (GradientDrawable) assumeNonNull(view.getBackground()).mutate();
        mTextSizePx = mUserText.getTextSize();
        mTypeface = mUserText.getTypeface();
        Context context = view.getContext();
        mCaptioningManager = assumeNonNull(context.getSystemService(CaptioningManager.class));
        mCaptioningManager.addCaptioningChangeListener(mCaptioningListener);
        applyCaptionStyle();
    }

    /** Whether the captions may show, e.g. while the session UI shows in this window. */
    void setShown(boolean shown) {
        mShown = shown;
        updateVisibility();
    }

    /** Shows {@code userText} and {@code modelText}, each on its own line when non-empty. */
    void setTranscripts(String userText, String modelText) {
        Resources res = mView.getResources();
        setLine(mUserText, userText, R.string.ttc_captions_user, res);
        setLine(mModelText, modelText, R.string.ttc_captions_model, res);
        updateVisibility();
    }

    void destroy() {
        mCaptioningManager.removeCaptioningChangeListener(mCaptioningListener);
        mParent.removeView(mView);
    }

    View getViewForTesting() {
        return mView;
    }

    /**
     * Applies the system caption style, whether or not the system's own captions are on, since TTC
     * has its own setting. The style's background color fills the captions, as the default style is
     * light on dark. The captions show about {@link #MAX_LINES} lines at the style's text size.
     */
    private void applyCaptionStyle() {
        CaptionStyle style = mCaptioningManager.getUserStyle();
        // What the style leaves to the app, e.g. every color with "Set by app", looks like Live
        // Caption: dark text on a light surface, or the reverse in dark mode.
        Context context = mView.getContext();
        mBackground.setColor(getFillColor(style, context));
        int textColor =
                style.hasForegroundColor()
                        ? style.foregroundColor
                        : SemanticColorUtils.getColorOnSurface(context);
        float textSizePx = mTextSizePx * mCaptioningManager.getFontScale();
        for (TextView line : new TextView[] {mUserText, mModelText}) {
            line.setTextColor(textColor);
            line.setTextSize(TypedValue.COMPLEX_UNIT_PX, textSizePx);
            Typeface typeface = style.getTypeface();
            line.setTypeface(typeface != null ? typeface : mTypeface);
            setEdge(line, style);
        }
        Resources res = mView.getResources();
        mView.setMaxHeight(
                2 * res.getDimensionPixelSize(R.dimen.ttc_captions_padding_vertical)
                        + res.getDimensionPixelSize(R.dimen.ttc_captions_line_spacing)
                        + MAX_LINES * mUserText.getLineHeight());
    }

    /**
     * Returns the color that fills the captions: the style's background color. A transparent one,
     * e.g. "None", would leave the text on the page, which can make it unreadable, so the style's
     * window color fills them instead if it's visible, and otherwise the default style's black.
     */
    private static int getFillColor(CaptionStyle style, Context context) {
        if (!style.hasBackgroundColor()) {
            return SemanticColorUtils.getColorSurfaceContainerHighest(context);
        }
        if (Color.alpha(style.backgroundColor) != 0) return style.backgroundColor;
        if (style.hasWindowColor() && Color.alpha(style.windowColor) != 0) {
            return style.windowColor;
        }
        return Color.BLACK;
    }

    /**
     * Draws the style's text edge as a shadow: all around the text for an outline, and offset
     * otherwise, up and left for a raised edge.
     */
    private static void setEdge(TextView line, CaptionStyle style) {
        if (!style.hasEdgeType() || style.edgeType == CaptionStyle.EDGE_TYPE_NONE) {
            line.setShadowLayer(0, 0, 0, Color.TRANSPARENT);
            return;
        }
        float radius = line.getTextSize() / 8;
        float offset =
                switch (style.edgeType) {
                    case CaptionStyle.EDGE_TYPE_OUTLINE -> 0;
                    case CaptionStyle.EDGE_TYPE_RAISED -> -radius / 2;
                    default -> radius / 2;
                };
        line.setShadowLayer(
                radius, offset, offset, style.hasEdgeColor() ? style.edgeColor : Color.BLACK);
    }

    private void updateVisibility() {
        boolean hasText =
                mUserText.getVisibility() == View.VISIBLE
                        || mModelText.getVisibility() == View.VISIBLE;
        mView.setVisibility(mShown && hasText ? View.VISIBLE : View.GONE);
    }

    private static void setLine(TextView line, String text, int formatResId, Resources res) {
        boolean show = !TextUtils.isEmpty(text);
        line.setVisibility(show ? View.VISIBLE : View.GONE);
        line.setText(show ? res.getString(formatResId, text) : "");
    }
}
