// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions.basic;

import android.text.Spanned;
import android.text.TextUtils;
import android.view.View;
import android.widget.TextView;

import androidx.annotation.VisibleForTesting;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.styles.SuggestionSpannable;
import org.chromium.chrome.browser.omnibox.suggestions.base.BaseSuggestionViewBinder;
import org.chromium.chrome.browser.omnibox.suggestions.basic.SuggestionViewProperties.TextLine2ContentDisplayType;
import org.chromium.ui.accessibility.AccessibilityState;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.function.Supplier;

/** Properties associated with the basic suggestion view. */
@NullMarked
public class SuggestionViewViewBinder extends BaseSuggestionViewBinder<TwoLineSuggestionView> {
    /**
     * @see PropertyModelChangeProcessor.ViewBinder#bind(Object, Object, Object)
     */
    @Override
    protected void bindContent(
            PropertyModel model, TwoLineSuggestionView view, PropertyKey propertyKey) {
        if (propertyKey == SuggestionViewProperties.CONTENT_DESCRIPTION_SUPPLIER) {
            view.setContentDescription(resolveContentDescription(model));
        } else if (propertyKey == SuggestionViewProperties.TEXT_LINE_1_TEXT) {
            setTextIfChanged(view.getLine1(), model.get(SuggestionViewProperties.TEXT_LINE_1_TEXT));
        } else if (propertyKey == SuggestionViewProperties.TEXT_LINE_1_WRAP) {
            updateSingleLineOrWrap(
                    view.getLine1(), model.get(SuggestionViewProperties.TEXT_LINE_1_WRAP));
        } else if (propertyKey == SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE) {
            final boolean isUrl =
                    model.get(SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE)
                            == TextLine2ContentDisplayType.URL;
            // https://crbug.com/40084252: ensure URLs are always composed LTR and that their
            // components are not re-ordered.
            final int direction =
                    isUrl ? TextView.TEXT_DIRECTION_LTR : TextView.TEXT_DIRECTION_INHERIT;
            TextView line2 = view.getLine2();
            if (line2.getTextDirection() != direction) {
                line2.setTextDirection(direction);
            }
            updateSingleLineOrWrap(
                    line2, !isUrl && model.get(SuggestionViewProperties.TEXT_LINE_2_WRAP));
        } else if (propertyKey == SuggestionViewProperties.TEXT_LINE_2_TEXT) {
            bindTextLine2Text(model, view);
        } else if (propertyKey == SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX) {
            view.setLine2ScrollOffset(
                    model.get(SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX));
        } else if (propertyKey == SuggestionViewProperties.TEXT_LINE_2_WRAP) {
            boolean isUrl =
                    model.get(SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE)
                            == TextLine2ContentDisplayType.URL;
            updateSingleLineOrWrap(
                    view.getLine2(),
                    !isUrl && model.get(SuggestionViewProperties.TEXT_LINE_2_WRAP));
        }
    }

    private void bindTextLine2Text(PropertyModel model, TwoLineSuggestionView view) {
        TextView line2 = view.getLine2();
        final SuggestionSpannable span = model.get(SuggestionViewProperties.TEXT_LINE_2_TEXT);
        final int minHeight;
        if (!TextUtils.isEmpty(span)) {
            if (setTextIfChanged(line2, span)) {
                view.onLine2TextChanged();
            }
            line2.setVisibility(View.VISIBLE);
            minHeight = getResourceProvider(model).getSuggestionMinHeight(2);
        } else {
            line2.setVisibility(View.GONE);
            minHeight = getResourceProvider(model).getSuggestionMinHeight(1);
        }
        if (view.getMinimumHeight() != minHeight) {
            view.setMinimumHeight(minHeight);
        }
    }

    /**
     * Apply {@code text} to {@code tv} unless the view already shows it. TextView never
     * short-circuits identical text (every setText copies the spannable and re-measures), and the
     * suggestion list is currently rebuilt wholesale several times per keystroke, so most rebinds
     * of a recycled view carry the same text it already displays. The comparison is against the
     * TextView's own copy of the previous text (which preserves span order), so there is no cached
     * state that could go stale.
     *
     * @param tv The TextView being bound.
     * @param text The text to show; null clears the view.
     * @return Whether {@code tv.setText(text)} was called.
     */
    @VisibleForTesting
    static boolean setTextIfChanged(TextView tv, @Nullable SuggestionSpannable text) {
        if (text != null
                && tv.getText() instanceof Spanned shown
                && SuggestionSpannable.contentEquals(shown, text)) {
            return false;
        }
        tv.setText(text);
        return true;
    }

    /**
     * Returns the content description for the suggestion, or {@code null} when it is not needed.
     *
     * <p>Content descriptions are only ever read by accessibility services, and formatting them is
     * comparatively expensive, so the supplier is resolved only while such a service is running.
     * Suggestion rows are rebuilt on every keystroke, so a service enabled mid-session picks up
     * descriptions on the next suggestion update.
     */
    private static @Nullable String resolveContentDescription(PropertyModel model) {
        Supplier<String> supplier =
                model.get(SuggestionViewProperties.CONTENT_DESCRIPTION_SUPPLIER);
        if (supplier == null || !AccessibilityState.isAccessibilityManagerEnabled()) return null;
        return supplier.get();
    }

    private static void updateSingleLineOrWrap(TextView tv, boolean allowWrapAround) {
        if (tv.isHorizontalFadingEdgeEnabled() != allowWrapAround) return;
        tv.setSingleLine(!allowWrapAround);
        tv.setEllipsize(allowWrapAround ? TextUtils.TruncateAt.END : null);
        tv.setHorizontalFadingEdgeEnabled(!allowWrapAround);
        if (allowWrapAround) {
            tv.setMaxLines(2);
        }
    }
}
