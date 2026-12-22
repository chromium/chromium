// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content.browser.input;

import android.graphics.Color;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.style.BackgroundColorSpan;
import android.text.style.CharacterStyle;
import android.text.style.ForegroundColorSpan;
import android.text.style.SuggestionSpan;
import android.text.style.UnderlineSpan;

import org.chromium.base.ContextUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.mojom.ImeTextSpanType;

/** Converts between Android text spans and Blink's {@link ImeTextSpan} representation. */
@NullMarked
final class ImeTextSpanConverter {
    private static final float SUGGESTION_HIGHLIGHT_BACKGROUND_TRANSPARENCY = 0.4f;

    private ImeTextSpanConverter() {}

    /**
     * Builds a {@link CharSequence} attaching Android {@link SuggestionSpan}s corresponding to
     * {@code imeTextSpans}, or returns {@code text} directly if there are no spans.
     */
    static CharSequence toSpannableText(
            String text, ImeTextSpan @Nullable [] imeTextSpans, boolean omitAutocorrectSpans) {
        if (imeTextSpans == null || imeTextSpans.length == 0) {
            return text;
        }
        SpannableString spannable = new SpannableString(text);
        for (ImeTextSpan info : imeTextSpans) {
            int flags = 0;

            // Autocorrect spans are intentionally omitted here. They are used internally for
            // rendering the underline but are not reported to the IME to prevent unexpected
            // behavior in the IME.
            if (omitAutocorrectSpans && info.getType() == ImeTextSpanType.AUTOCORRECT) {
                continue;
            }

            if (info.getType() == ImeTextSpanType.MISSPELLING_SUGGESTION) {
                flags = SuggestionSpan.FLAG_MISSPELLED;
            } else if (info.getType() == ImeTextSpanType.GRAMMAR_SUGGESTION) {
                flags = SuggestionSpan.FLAG_GRAMMAR_ERROR;
            }

            // When we decide to show the system's suggestion menu, then we should use
            // FLAG_EASY_CORRECT to tell the IME not to show their custom suggestion menu.
            if (!info.shouldHideSuggestionMenu()) {
                flags = flags | SuggestionSpan.FLAG_EASY_CORRECT;
            }

            SuggestionSpan suggestionSpan =
                    new SuggestionSpan(
                            ContextUtils.getApplicationContext(), info.getSuggestions(), flags);

            spannable.setSpan(
                    suggestionSpan,
                    info.getStartOffset(),
                    info.getEndOffset(),
                    Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        }
        return spannable;
    }

    /**
     * Extracts supported Android {@link CharacterStyle} spans from {@code text} and appends them to
     * the native {@code std::vector<ui::ImeTextSpan>} referenced by {@code imeTextSpans}.
     */
    static void populateNativeImeTextSpans(CharSequence text, long imeTextSpans) {
        if (!(text instanceof SpannableString)) return;

        SpannableString spannableString = (SpannableString) text;
        CharacterStyle[] spans = spannableString.getSpans(0, text.length(), CharacterStyle.class);

        for (CharacterStyle span : spans) {
            final int spanFlags = spannableString.getSpanFlags(span);
            if (span instanceof BackgroundColorSpan) {
                ImeAdapterImplJni.get()
                        .appendBackgroundColorSpan(
                                imeTextSpans,
                                spannableString.getSpanStart(span),
                                spannableString.getSpanEnd(span),
                                ((BackgroundColorSpan) span).getBackgroundColor());
            } else if (span instanceof ForegroundColorSpan) {
                ImeAdapterImplJni.get()
                        .appendForegroundColorSpan(
                                imeTextSpans,
                                spannableString.getSpanStart(span),
                                spannableString.getSpanEnd(span),
                                ((ForegroundColorSpan) span).getForegroundColor());
            } else if (span instanceof UnderlineSpan) {
                ImeAdapterImplJni.get()
                        .appendUnderlineSpan(
                                imeTextSpans,
                                spannableString.getSpanStart(span),
                                spannableString.getSpanEnd(span));
            } else if (span instanceof SuggestionSpan) {
                final SuggestionSpan suggestionSpan = (SuggestionSpan) span;
                // See android.text.Spanned#SPAN_COMPOSING. We are using this flag to determine if
                // we need to remove the SuggestionSpan after IMEs are done with composing state.
                final boolean removeOnFinishComposing = (spanFlags & Spanned.SPAN_COMPOSING) != 0;
                // We support all three flags of SuggestionSpans with caveat:
                // - FLAG_EASY_CORRECT, full support.
                // - FLAG_MISSPELLED, full support.
                // - FLAG_AUTO_CORRECTION, no animation support for this flag for
                //   commitCorrection().
                // Note that FLAG_AUTO_CORRECTION has precedence over the other two flags.
                // Ignore SuggestionSpans that do not have any of the supported flags set.
                final boolean isEasyCorrectSpan =
                        (suggestionSpan.getFlags() & SuggestionSpan.FLAG_EASY_CORRECT) != 0;
                final boolean isMisspellingSpan =
                        (suggestionSpan.getFlags() & SuggestionSpan.FLAG_MISSPELLED) != 0;
                final boolean isGrammarSpan =
                        (suggestionSpan.getFlags() & SuggestionSpan.FLAG_GRAMMAR_ERROR) != 0;
                final boolean isAutoCorrectionSpan =
                        (suggestionSpan.getFlags() & SuggestionSpan.FLAG_AUTO_CORRECTION) != 0;

                if (!isEasyCorrectSpan
                        && !isMisspellingSpan
                        && !isGrammarSpan
                        && !isAutoCorrectionSpan) {
                    continue;
                }

                // Copied from Android's Editor.java so we use the same colors
                // as the native Android text widget.
                final int underlineColor = suggestionSpan.getUnderlineColor();
                final int newAlpha =
                        (int)
                                (Color.alpha(underlineColor)
                                        * SUGGESTION_HIGHLIGHT_BACKGROUND_TRANSPARENCY);
                final int suggestionHighlightColor =
                        (underlineColor & 0x00FFFFFF) + (newAlpha << 24);

                // In native side, we treat FLAG_AUTO_CORRECTION span as kAutocorrect
                // marker with 0 suggestion.
                @ImeTextSpanType.EnumType int type = ImeTextSpanType.SUGGESTION;
                if (isAutoCorrectionSpan) {
                    type = ImeTextSpanType.AUTOCORRECT;
                } else if (isMisspellingSpan) {
                    type = ImeTextSpanType.MISSPELLING_SUGGESTION;
                } else if (isGrammarSpan) {
                    type = ImeTextSpanType.GRAMMAR_SUGGESTION;
                }

                ImeAdapterImplJni.get()
                        .appendSuggestionSpan(
                                imeTextSpans,
                                spannableString.getSpanStart(suggestionSpan),
                                spannableString.getSpanEnd(suggestionSpan),
                                type,
                                removeOnFinishComposing,
                                underlineColor,
                                suggestionHighlightColor,
                                isAutoCorrectionSpan
                                        ? new String[0]
                                        : suggestionSpan.getSuggestions(),
                                /* shouldHideSuggestionMenu= */ !isEasyCorrectSpan);
            }
        }
    }
}
