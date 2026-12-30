// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.spellcheck;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.style.SuggestionSpan;
import android.view.textservice.SentenceSuggestionsInfo;
import android.view.textservice.SpellCheckerSession;
import android.view.textservice.SpellCheckerSession.SpellCheckerSessionListener;
import android.view.textservice.SuggestionsInfo;
import android.view.textservice.TextInfo;
import android.view.textservice.TextServicesManager;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.base.ContextUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.ArrayList;

/** JNI interface for native SpellCheckerSessionBridge to use Android's spellchecker. */
@NullMarked
public class SpellCheckerSessionBridge implements SpellCheckerSessionListener {
    @JniType("::SpellCheckerSessionBridge")
    interface NativeSpellCheckerSessionBridge extends JniTypeToken {}

    /* package */ static final String HISTOGRAM_COUNT_SPELLING =
            "SpellCheck.Android.Count.Spelling";
    /* package */ static final String HISTOGRAM_COUNT_GRAMMAR = "SpellCheck.Android.Count.Grammar";
    /* package */ static final String HISTOGRAM_REQUEST = "SpellCheck.Android.Request";
    /* package */ static final String HISTOGRAM_UNDERLINE_LENGTH_SPELLING =
            "SpellCheck.Android.UnderlineLength.Spelling";
    /* package */ static final String HISTOGRAM_UNDERLINE_LENGTH_GRAMMAR =
            "SpellCheck.Android.UnderlineLength.Grammar";

    private static final int UNDERLINE_LENGTH_MIN_BUCKET = 1;
    private static final int UNDERLINE_LENGTH_MAX_BUCKET = 1000;
    private static final int UNDERLINE_LENGTH_BUCKET_COUNT = 50;

    private @Nullable JniRawPtr<NativeSpellCheckerSessionBridge> mNativeSpellCheckerSessionBridge;
    private final boolean mAllowGrammarChecks;
    private final boolean mAllowHideSuggestionMenuAttribute;
    private final @Nullable SpellCheckerSession mSpellCheckerSession;

    /**
     * Constructs a SpellCheckerSessionBridge object as well as its SpellCheckerSession object.
     *
     * @param nativeSpellCheckerSessionBridge Pointer to the native SpellCheckerSessionBridge.
     * @param allowGrammarChecks Allows grammar errors to be processed.
     * @param allowHideSuggestionMenuAttribute Allows should_hide_suggestion_menu attribute to be
     *     processed.
     */
    private SpellCheckerSessionBridge(
            JniRawPtr<NativeSpellCheckerSessionBridge> nativeSpellCheckerSessionBridge,
            boolean allowGrammarChecks,
            boolean allowHideSuggestionMenuAttribute) {
        mNativeSpellCheckerSessionBridge = nativeSpellCheckerSessionBridge;
        mAllowGrammarChecks = allowGrammarChecks;
        mAllowHideSuggestionMenuAttribute = allowHideSuggestionMenuAttribute;

        Context context = ContextUtils.getApplicationContext();
        final TextServicesManager textServicesManager =
                (TextServicesManager)
                        context.getSystemService(Context.TEXT_SERVICES_MANAGER_SERVICE);

        // This combination of parameters will cause the spellchecker to be based off of
        // the language specified at "Settings > Language & input > Spell checker > Language".
        // If that setting is set to "Use system language" and the system language is not on the
        // list of supported spellcheck languages, this call will return null.  This call will also
        // return null if the user has turned spellchecking off at "Settings > Language & input >
        // Spell checker".
        mSpellCheckerSession = textServicesManager.newSpellCheckerSession(null, null, this, true);
    }

    /**
     * Returns a new SpellCheckerSessionBridge object if the internal SpellCheckerSession object was
     * able to be created.
     *
     * @param nativeSpellCheckerSessionBridge Pointer to the native SpellCheckerSessionBridge.
     * @param allowGrammarChecks Allows grammar errors to be processed.
     * @param allowHideSuggestionMenuAttribute Allows should_hide_suggestion_menu attribute to be
     *     processed.
     */
    @CalledByNative
    @VisibleForTesting
    protected static @Nullable SpellCheckerSessionBridge create(
            JniRawPtr<NativeSpellCheckerSessionBridge> nativeSpellCheckerSessionBridge,
            boolean allowGrammarChecks,
            boolean allowHideSuggestionMenuAttribute) {
        SpellCheckerSessionBridge bridge =
                new SpellCheckerSessionBridge(
                        nativeSpellCheckerSessionBridge,
                        allowGrammarChecks,
                        allowHideSuggestionMenuAttribute);
        if (bridge.mSpellCheckerSession == null) {
            nativeSpellCheckerSessionBridge.release();
            bridge.mNativeSpellCheckerSessionBridge = null;
            return null;
        }
        return bridge;
    }

    /** Reset the native bridge pointer, called when the native counterpart is destroyed. */
    @CalledByNative
    void disconnect() {
        if (mNativeSpellCheckerSessionBridge != null) {
            mNativeSpellCheckerSessionBridge.release();
            mNativeSpellCheckerSessionBridge = null;
        }
        assumeNonNull(mSpellCheckerSession);
        mSpellCheckerSession.cancel();
        mSpellCheckerSession.close();
    }

    /**
     * Queries the input text against the SpellCheckerSession.
     *
     * @param text Text to be queried.
     * @param spellingMarkers the existing spelling markers present in the given text.
     */
    @CalledByNative
    @VisibleForTesting
    protected void requestTextCheck(
            @JniType("std::u16string") String text,
            @JniType("std::vector<spellcheck::SpellingMarker>") SpellingMarker[] spellingMarkers) {
        // SpellCheckerSession thinks that any word ending with a period is a typo.
        // We trim the period off before sending the text for spellchecking in order to avoid
        // unnecessary red underlines when the user ends a sentence with a period.
        // Filed as an Android bug here: https://code.google.com/p/android/issues/detail?id=183294
        if (text == null) {
            return;
        }
        if (text.endsWith(".")) {
            text = text.substring(0, text.length() - 1);
        }
        if (text.length() == 0) {
            return;
        }
        SpannableString spannable = new SpannableString(text);
        for (SpellingMarker marker : spellingMarkers) {
            if (marker.start() > text.length() - 1 || marker.end() > text.length()) {
                continue;
            }
            spannable.setSpan(
                    new SuggestionSpan(
                            ContextUtils.getApplicationContext(),
                            new String[] {},
                            marker.type() == SpellingMarker.Decoration.GRAMMAR
                                    ? SuggestionSpan.FLAG_GRAMMAR_ERROR
                                    : SuggestionSpan.FLAG_MISSPELLED),
                    marker.start(),
                    marker.end(),
                    Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        }

        assumeNonNull(mSpellCheckerSession)
                .getSentenceSuggestions(
                        new TextInfo[] {new TextInfo(spannable, 0, spannable.length(), 0, 0)},
                        SuggestionSpan.SUGGESTIONS_MAX_SIZE);
        RecordHistogram.recordBooleanHistogram(HISTOGRAM_REQUEST, true);
    }

    /**
     * Checks for typos and sends results back to native through a JNI call.
     *
     * @param results Results returned by the Android spellchecker.
     */
    @Override
    public void onGetSentenceSuggestions(SentenceSuggestionsInfo[] results) {
        if (mNativeSpellCheckerSessionBridge == null) {
            return;
        }

        ArrayList<Integer> offsets = new ArrayList<Integer>();
        ArrayList<Integer> lengths = new ArrayList<Integer>();
        ArrayList<String[]> suggestions = new ArrayList<String[]>();
        ArrayList<Integer> spellCheckDecorations = new ArrayList<Integer>();
        ArrayList<Boolean> hideSuggestionMenuBooleans = new ArrayList<Boolean>();

        for (SentenceSuggestionsInfo result : results) {
            if (result == null) {
                // In some cases null can be returned by the selected spellchecking service,
                // see crbug.com/651458. In this case skip to next result to avoid a
                // NullPointerException later on.
                continue;
            }
            for (int i = 0; i < result.getSuggestionsCount(); i++) {
                SuggestionsInfo info = result.getSuggestionsInfoAt(i);

                final int grammarBitMask =
                        mAllowGrammarChecks
                                ? SuggestionsInfo.RESULT_ATTR_LOOKS_LIKE_GRAMMAR_ERROR
                                : 0;

                final int dontShowUiBitMask =
                        mAllowHideSuggestionMenuAttribute
                                ? SuggestionsInfo.RESULT_ATTR_DONT_SHOW_UI_FOR_SUGGESTIONS
                                : 0;

                final int attributes = info.getSuggestionsAttributes();
                // If a word looks like a typo or grammar error, record its offset and length.
                if ((attributes & (SuggestionsInfo.RESULT_ATTR_LOOKS_LIKE_TYPO | grammarBitMask))
                        != 0) {
                    final int length = result.getLengthAt(i);
                    offsets.add(result.getOffsetAt(i));
                    lengths.add(length);
                    // TODO(crbug.com/434080921): Verify which should take precedence if both are
                    // set.
                    final @SpellingMarker.Decoration int decoration =
                            (attributes & grammarBitMask) != 0
                                    ? SpellingMarker.Decoration.GRAMMAR
                                    : SpellingMarker.Decoration.SPELLING;
                    spellCheckDecorations.add(decoration);

                    if (decoration == SpellingMarker.Decoration.SPELLING) {
                        RecordHistogram.recordBooleanHistogram(HISTOGRAM_COUNT_SPELLING, true);
                        RecordHistogram.recordCustomCountHistogram(
                                HISTOGRAM_UNDERLINE_LENGTH_SPELLING,
                                length,
                                UNDERLINE_LENGTH_MIN_BUCKET,
                                UNDERLINE_LENGTH_MAX_BUCKET,
                                UNDERLINE_LENGTH_BUCKET_COUNT);
                    }

                    if (decoration == SpellingMarker.Decoration.GRAMMAR) {
                        RecordHistogram.recordBooleanHistogram(HISTOGRAM_COUNT_GRAMMAR, true);
                        RecordHistogram.recordCustomCountHistogram(
                                HISTOGRAM_UNDERLINE_LENGTH_GRAMMAR,
                                length,
                                UNDERLINE_LENGTH_MIN_BUCKET,
                                UNDERLINE_LENGTH_MAX_BUCKET,
                                UNDERLINE_LENGTH_BUCKET_COUNT);
                    }

                    ArrayList<String> suggestionsForWord = new ArrayList<String>();
                    for (int j = 0; j < info.getSuggestionsCount(); ++j) {
                        String suggestion = info.getSuggestionAt(j);
                        // Remove zero-length space from end of suggestion, if any
                        if (suggestion.charAt(suggestion.length() - 1) == 0x200b) {
                            suggestion = suggestion.substring(0, suggestion.length() - 1);
                        }
                        suggestionsForWord.add(suggestion);
                    }
                    suggestions.add(
                            suggestionsForWord.toArray(new String[suggestionsForWord.size()]));
                    hideSuggestionMenuBooleans.add((attributes & dontShowUiBitMask) != 0);
                }
            }
        }

        SpellCheckerSessionBridgeJni.get()
                .processSpellCheckResults(
                        mNativeSpellCheckerSessionBridge,
                        convertIntListToArray(offsets),
                        convertIntListToArray(lengths),
                        suggestions.toArray(new String[suggestions.size()][]),
                        convertIntListToArray(spellCheckDecorations),
                        convertBoolListToArray(hideSuggestionMenuBooleans));
    }

    /**
     * Helper method to convert an ArrayList of Integer objects into an array of primitive ints for
     * easier JNI handling of these objects on the native side.
     *
     * @param list List to be converted to an array.
     */
    private int[] convertIntListToArray(ArrayList<Integer> list) {
        int[] array = new int[list.size()];
        for (int index = 0; index < array.length; index++) {
            array[index] = list.get(index).intValue();
        }
        return array;
    }

    /**
     * Helper method to convert an ArrayList of Boolean objects into an array of primitive bools for
     * easier JNI handling of these objects on the native side.
     *
     * @param list List to be converted to an array.
     */
    private boolean[] convertBoolListToArray(ArrayList<Boolean> list) {
        boolean[] array = new boolean[list.size()];
        for (int index = 0; index < array.length; index++) {
            array[index] = list.get(index).booleanValue();
        }
        return array;
    }

    @CalledByNative
    private static @Nullable SpellingMarker createSpellingMarker(
            int start, int end, @SpellingMarker.Decoration int type) {
        try {
            return new SpellingMarker(start, end, type);
        } catch (IllegalArgumentException e) {
            return null;
        }
    }

    @Override
    public void onGetSuggestions(SuggestionsInfo[] results) {}

    @NativeMethods
    interface Natives {
        void processSpellCheckResults(
                JniPtr<NativeSpellCheckerSessionBridge> self,
                @JniType("std::vector<int32_t>") int[] offsets,
                @JniType("std::vector<int32_t>") int[] lengths,
                @JniType("std::vector<std::vector<std::u16string>>") String[][] suggestions,
                @JniType("std::vector<int32_t>") int[] spellCheckDecorations,
                @JniType("std::vector<bool>") boolean[] hideSuggestionMenuBooleans);
    }
}
