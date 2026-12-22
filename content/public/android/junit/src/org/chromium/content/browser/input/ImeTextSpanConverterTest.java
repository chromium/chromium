// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content.browser.input;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertSame;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.graphics.Color;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.style.BackgroundColorSpan;
import android.text.style.ForegroundColorSpan;
import android.text.style.SuggestionSpan;
import android.text.style.UnderlineSpan;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.ui.mojom.ImeTextSpanType;

/** Unit tests for {@link ImeTextSpanConverter}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ImeTextSpanConverterTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private ImeAdapterImpl.Natives mImeAdapterImplJni;
    @Mock private ImeTextSpan mImeTextSpan;

    @Before
    public void setUp() {
        ImeAdapterImplJni.setInstanceForTesting(mImeAdapterImplJni);
    }

    @Test
    public void testToSpannableText_emptyOrNullReturnsOriginalString() {
        String text = "hello";
        assertSame(text, ImeTextSpanConverter.toSpannableText(text, null, false));
        assertSame(text, ImeTextSpanConverter.toSpannableText(text, new ImeTextSpan[0], false));
    }

    @Test
    public void testToSpannableText_omitsAutocorrectWhenRequested() {
        when(mImeTextSpan.getType()).thenReturn(ImeTextSpanType.AUTOCORRECT);
        CharSequence result =
                ImeTextSpanConverter.toSpannableText(
                        "hello", new ImeTextSpan[] {mImeTextSpan}, true);
        Spanned spanned = (Spanned) result;
        assertEquals(0, spanned.getSpans(0, result.length(), SuggestionSpan.class).length);
    }

    @Test
    public void testToSpannableText_attachesMisspellingSuggestionSpan() {
        String[] suggestions = new String[] {"world"};
        when(mImeTextSpan.getType()).thenReturn(ImeTextSpanType.MISSPELLING_SUGGESTION);
        when(mImeTextSpan.shouldHideSuggestionMenu()).thenReturn(false);
        when(mImeTextSpan.getSuggestions()).thenReturn(suggestions);
        when(mImeTextSpan.getStartOffset()).thenReturn(0);
        when(mImeTextSpan.getEndOffset()).thenReturn(5);

        CharSequence result =
                ImeTextSpanConverter.toSpannableText(
                        "wrld!", new ImeTextSpan[] {mImeTextSpan}, false);
        Spanned spanned = (Spanned) result;
        SuggestionSpan[] spans = spanned.getSpans(0, result.length(), SuggestionSpan.class);
        assertEquals(1, spans.length);
        assertEquals(
                SuggestionSpan.FLAG_MISSPELLED | SuggestionSpan.FLAG_EASY_CORRECT,
                spans[0].getFlags());
        assertArrayEquals(suggestions, spans[0].getSuggestions());
        assertEquals(0, spanned.getSpanStart(spans[0]));
        assertEquals(5, spanned.getSpanEnd(spans[0]));
    }

    @Test
    public void testPopulateNativeImeTextSpans_colorAndUnderlineSpans() {
        SpannableString text = new SpannableString("hello world");
        text.setSpan(new BackgroundColorSpan(Color.RED), 0, 5, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        text.setSpan(new ForegroundColorSpan(Color.BLUE), 6, 11, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        text.setSpan(new UnderlineSpan(), 0, 11, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);

        ImeTextSpanConverter.populateNativeImeTextSpans(text, 42L);

        verify(mImeAdapterImplJni).appendBackgroundColorSpan(eq(42L), eq(0), eq(5), eq(Color.RED));
        verify(mImeAdapterImplJni)
                .appendForegroundColorSpan(eq(42L), eq(6), eq(11), eq(Color.BLUE));
        verify(mImeAdapterImplJni).appendUnderlineSpan(eq(42L), eq(0), eq(11));
    }
}
