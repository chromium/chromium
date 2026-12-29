// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.util;

import static org.junit.Assert.assertNotNull;

import static org.chromium.base.test.transit.Triggers.noopTo;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.content.Context;
import android.os.SystemClock;
import android.text.Editable;
import android.text.TextUtils;
import android.view.KeyCharacterMap;
import android.view.KeyEvent;
import android.view.View;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;

import androidx.test.platform.app.InstrumentationRegistry;

import org.hamcrest.Matcher;
import org.hamcrest.Matchers;
import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.ConditionStatus;
import org.chromium.base.test.transit.UiThreadCondition;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.KeyUtils;
import org.chromium.base.ui.KeyboardUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.app.ChromeActivity;
import org.chromium.chrome.browser.omnibox.LocationBar;
import org.chromium.chrome.browser.omnibox.LocationBarCoordinator;
import org.chromium.chrome.browser.omnibox.LocationBarLayout;
import org.chromium.chrome.browser.omnibox.LocationBarMediator;
import org.chromium.chrome.browser.omnibox.UrlBar;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteController.OnSuggestionsReceivedListener;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteCoordinator;
import org.chromium.chrome.browser.omnibox.suggestions.DropdownItemViewInfo;
import org.chromium.chrome.browser.omnibox.suggestions.OmniboxSuggestionsContainer;
import org.chromium.chrome.browser.omnibox.suggestions.OmniboxSuggestionsDropdown;
import org.chromium.chrome.browser.searchwidget.SearchActivity;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.toolbar.top.ToolbarLayout;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.AutocompleteMatch;
import org.chromium.components.omnibox.AutocompleteResult;
import org.chromium.components.omnibox.AutocompleteStopReason;
import org.chromium.components.omnibox.suggestions.OmniboxSuggestionUiType;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.concurrent.atomic.AtomicLong;
import java.util.concurrent.atomic.AtomicReference;
import java.util.function.Function;

/** Utility methods and classes for testing the Omnibox. */
@JNINamespace("chrome::android")
@NullMarked
public class OmniboxTestUtils {
    /** Value indicating that the index is not valid. */
    public static final int SUGGESTION_INDEX_INVALID = -1;

    private final Activity mActivity;
    private final LocationBarLayout mLocationBar;
    private final AutocompleteCoordinator mAutocomplete;
    private final UrlBar mUrlBar;
    private final @Nullable ToolbarLayout mToolbar;
    private final LocationBarCoordinator mLocationBarCoordinator;
    private final LocationBarMediator mLocationBarMediator;

    /**
     * Class describing individual suggestion, delivering access to broad range of information.
     *
     * @param <T> The type of suggestion view.
     */
    public static class SuggestionInfo<T extends View> {
        public final int index;
        public final @OmniboxSuggestionUiType int type;
        public final AutocompleteMatch suggestion;
        public final PropertyModel model;
        public final T view;

        protected SuggestionInfo(
                int index,
                @OmniboxSuggestionUiType int type,
                AutocompleteMatch suggestion,
                PropertyModel model,
                T view) {
            this.index = index;
            this.type = type;
            this.suggestion = suggestion;
            this.model = model;
            this.view = view;
        }
    }

    /**
     * Create a new OmniboxTestUtils instance from supplied activity.
     *
     * <p>This method should be called if the caller intends to retain the instance for a longer
     * period of time. For short or single-time uses, consider calling static method below.
     */
    public OmniboxTestUtils(Activity activity) {
        mActivity = activity;
        if (activity instanceof SearchActivity searchActivity) {
            mLocationBar = mActivity.findViewById(R.id.search_location_bar);
            mToolbar = null;
            mLocationBarCoordinator = searchActivity.getLocationBarCoordinatorForTesting();
        } else if (activity instanceof ChromeActivity chromeActivity) {
            mLocationBar = mActivity.findViewById(R.id.location_bar);
            mToolbar = mActivity.findViewById(R.id.toolbar);
            var toolbarManager = assumeNonNull(chromeActivity.getToolbarManager());
            mLocationBarCoordinator = (LocationBarCoordinator) toolbarManager.getLocationBar();
        } else {
            throw new RuntimeException("OmniboxTestUtils does not support this setup");
        }
        mAutocomplete = assumeNonNull(mLocationBar.getAutocompleteCoordinator());
        mUrlBar = mActivity.findViewById(R.id.url_bar);
        mLocationBarMediator = mLocationBarCoordinator.getMediatorForTesting();
    }

    /** Disables any live autocompletion, making Omnibox behave like a standard text field. */
    public void disableLiveAutocompletion() {
        ThreadUtils.runOnUiThreadBlocking(() -> mUrlBar.setTextChangeListener(null));
    }

    /**
     * Waits for all the animations to complete. Allows any preceding operation to kick off an
     * animation.
     */
    public void waitAnimationsComplete() {
        // Note: SearchActivity has no toolbar and no animations, but we still need to
        // give keyboard a bit of time to pop up (requested with delay).
        do {
            InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        } while (mToolbar != null && mToolbar.isAnimationRunningForTesting());
    }

    /**
     * Check that the Omnibox reaches the expected focus state.
     *
     * <p>Note: this is known to cause issues with tests that run animations.
     *
     * @param active Whether the Omnibox is expected to have focus or not.
     */
    public void checkFocus(boolean active) {
        noopTo().waitFor(
                        new UrlBarHasFocusCondition(mUrlBar, active),
                        active
                                ? new InputMethodManagerIsActiveCondition(
                                        mUrlBar, active) // Programmatic (Stable)
                                : new SoftKeyboardShowingCondition(
                                        mUrlBar, active)); // Physical (Bypasses Stickiness)
    }

    /**
     * Determines whether the UrlBar currently has focus.
     *
     * @return Whether the UrlBar has focus.
     */
    public boolean getFocus() {
        return ThreadUtils.runOnUiThreadBlocking(() -> mUrlBar.hasFocus());
    }

    /** Request the Omnibox focus and wait for soft keyboard to show. */
    public void requestFocus() {
        // During early startup (before completion of its first onDraw), the UrlBar
        // is not focusable. Tests have to wait for that to happen before trying to focus it.
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat("Omnibox not shown.", mUrlBar.isShown(), Matchers.is(true));
                    Criteria.checkThat(
                            "Omnibox not focusable.", mUrlBar.isFocusable(), Matchers.is(true));
                    if (!mUrlBar.hasFocus()) mUrlBar.requestFocus();
                    Criteria.checkThat(
                            "Omnibox is focused.", mUrlBar.hasFocus(), Matchers.is(true));
                });
        waitAnimationsComplete();
    }

    /**
     * Clear the Omnibox focus and wait until keyboard is dismissed. Performs no action if the
     * Omnibox is already unfocused.
     */
    public void clearFocus() {
        ThreadUtils.runOnUiThreadBlocking(mLocationBarMediator::clearUrlBarFocus);
        waitAnimationsComplete();
        // Needed to complete scrolling the UrlBar to TLD.
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        checkFocus(false);
    }

    /**
     * Notifies omnibox suggestion dropdown scroll listeners that the dropdown has been scrolled.
     */
    public void notifySuggestionDropdownScroll() {
        ThreadUtils.runOnUiThreadBlocking(mAutocomplete::dropdownScrolled);
    }

    /**
     * Notifies omnibox suggestion dropdown scroll listeners that the dropdown was overscrolled to
     * the top.
     */
    public void notifySuggestionDropdownOverscrolledToTop() {
        ThreadUtils.runOnUiThreadBlocking(mAutocomplete::dropdownOverscrolledToTop);
    }

    /**
     * Set the suggestions to the Omnibox to display.
     *
     * @param autocompleteResult The set of suggestions will be displayed on the Omnibox dropdown
     *     list.
     */
    public void setSuggestions(AutocompleteResult autocompleteResult) {
        checkFocus(true);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mAutocomplete.stopAutocompleteForTest(AutocompleteStopReason.INTERACTION);
                    OnSuggestionsReceivedListener listener =
                            mAutocomplete.getSuggestionsReceivedListenerForTest();
                    listener.onSuggestionsReceived(autocompleteResult, true);
                });
    }

    /** Waits for a non-empty list of omnibox suggestions to be shown. */
    public void checkSuggestionsShown() {
        noopTo().waitFor(new SuggestionsShownCondition(mLocationBar));
    }

    /**
     * Check that the suggestion at the specified index is selected, both in the selection model and
     * on the row view currently bound to that index.
     *
     * <p>The row view is looked up on every poll, because list updates and layout changes can
     * recycle and rebind rows, and recycled rows are deselected.
     *
     * @param expectedIndex The expected index of the selected suggestion.
     */
    public void checkSuggestionSelected(int expectedIndex) {
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            "Selected suggestion index does not match",
                            mAutocomplete.getSelectedIndex(),
                            Matchers.equalTo(expectedIndex));
                    // A non-null selected index implies that the dropdown exists.
                    OmniboxSuggestionsDropdown dropdown =
                            assumeNonNull(
                                    (OmniboxSuggestionsDropdown)
                                            mAutocomplete.getSuggestionsDropdown());
                    View view = dropdown.getDropdownItemViewForTest(expectedIndex);
                    Criteria.checkThat(
                            "Suggestion view is not bound", view, Matchers.notNullValue());
                    Criteria.checkThat(
                            "Suggestion view is not selected",
                            assumeNonNull(view).isSelected(),
                            Matchers.is(true));
                });
    }

    /**
     * Stops any subsequent AutocompleteResults from being generated. Ensures that no subsequent
     * asynchronous AutocompleteResults could tamper with test execution.
     */
    public void waitForAutocomplete() {
        AtomicLong previousId = new AtomicLong(-1);
        AtomicLong count = new AtomicLong();

        CriteriaHelper.pollUiThread(
                () -> {
                    long currentId = mAutocomplete.getCurrentNativeAutocompleteResult();
                    // Suggestions have changed as a result of a recent push.
                    // Reset the counter and monitor for possible updates.
                    if (currentId != previousId.get()) {
                        previousId.set(currentId);
                        count.set(0);
                        return false;
                    }

                    // Check that nothing has changed 3 times in a row, rejecting everything that
                    // arrives late. This guarantees that the suggestions will not change and the
                    // list can be used for testing purposes.
                    if (count.incrementAndGet() < 3) return false;
                    mAutocomplete.stopAutocompleteForTest(AutocompleteStopReason.INTERACTION);
                    return true;
                });
    }

    /**
     * Return the first suggestion of the specific type.
     *
     * @param type The type of suggestion to check.
     */
    public @Nullable <T extends View> SuggestionInfo<T> findSuggestionWithType(
            @OmniboxSuggestionUiType int type) {
        return findSuggestion(info -> info.type == type);
    }

    /**
     * Return the first suggestion that meets requirements set by supplied filter.
     *
     * @param filter The filter to use to identify appropriate suggestion type.
     */
    public @Nullable <T extends View> SuggestionInfo<T> findSuggestion(
            Function<DropdownItemViewInfo, Boolean> filter) {
        checkSuggestionsShown();
        AtomicReference<SuggestionInfo<T>> result = new AtomicReference<>();

        CriteriaHelper.pollUiThread(
                () -> {
                    OmniboxSuggestionsContainer container =
                            mAutocomplete.getSuggestionsContainerForTest();
                    assert container != null;
                    OmniboxSuggestionsDropdown dropdown =
                            container.findViewById(R.id.omnibox_suggestions_dropdown);
                    assert dropdown != null;

                    ModelList currentModels = mAutocomplete.getSuggestionModelListForTest();
                    for (int i = 0; i < currentModels.size(); i++) {
                        DropdownItemViewInfo info = (DropdownItemViewInfo) currentModels.get(i);
                        // Callers are responsible for ensuring the view type matches T.
                        @SuppressWarnings("unchecked")
                        T view = (T) dropdown.getDropdownItemViewForTest(i);
                        AutocompleteMatch suggestion = mAutocomplete.getSuggestionAtForTest(i);
                        if (filter.apply(info) && view != null && suggestion != null) {
                            result.set(
                                    new SuggestionInfo<>(
                                            i, info.type, suggestion, info.model, view));
                            return true;
                        }
                    }
                    return false;
                });

        return result.get();
    }

    /**
     * Type text in the Omnibox. Requires that the Omnibox is focused ahead of call.
     *
     * @param text Text to be "typed" in the Omnibox.
     * @param execute Whether to perform the default action after typing text (ie. press the "go"
     *     button/enter key).
     */
    public void typeText(String text, boolean execute) {
        checkFocus(true);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        KeyUtils.typeTextIntoView(
                                InstrumentationRegistry.getInstrumentation(), mUrlBar, text));

        if (execute) sendKey(KeyEvent.KEYCODE_ENTER);
    }

    /**
     * Send key event to the Omnibox. Requires that the Omnibox is focused.
     *
     * @param keyCode The Key code to send to the Omnibox.
     */
    public void sendKey(int keyCode) {
        sendKey(keyCode, 0);
    }

    /**
     * Send key event to the Omnibox. Requires that the Omnibox is focused.
     *
     * @param keyCode The Key code to send to the Omnibox.
     * @param modifiers Additional modifiers pressed with the key (shift, alt, ...).
     */
    public void sendKey(int keyCode, int modifiers) {
        checkFocus(true);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    var currentTime = SystemClock.uptimeMillis();
                    var event =
                            new KeyEvent(
                                    /* downTime= */ currentTime,
                                    /* eventTime= */ currentTime,
                                    KeyEvent.ACTION_DOWN,
                                    keyCode,
                                    /* repeat= */ 0,
                                    modifiers);
                    if (!mUrlBar.dispatchKeyEventPreIme(event)) mUrlBar.dispatchKeyEvent(event);

                    event =
                            new KeyEvent(
                                    /* downTime= */ currentTime,
                                    /* eventTime= */ currentTime,
                                    KeyEvent.ACTION_UP,
                                    keyCode,
                                    /* repeat= */ 0,
                                    modifiers);

                    if (!mUrlBar.dispatchKeyEventPreIme(event)) mUrlBar.dispatchKeyEvent(event);
                });
    }

    /**
     * Type text in the Omnibox with a latency delay between keystrokes.
     *
     * @param text Text to type into the Omnibox.
     * @param latencyMs Latency delay in milliseconds between key events.
     */
    public void typeTextWithLatency(String text, long latencyMs) {
        KeyCharacterMap characterMap = KeyCharacterMap.load(KeyCharacterMap.VIRTUAL_KEYBOARD);
        KeyEvent[] events = characterMap.getEvents(text.toCharArray());
        assertNotNull("Failed to map characters to key events", events);
        for (KeyEvent event : events) {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> mUrlBar.dispatchKeyEventPreIme(event) || mUrlBar.dispatchKeyEvent(event));
            if (latencyMs > 0) {
                SystemClock.sleep(latencyMs);
            }
        }
    }

    /**
     * Dispatches a key event pair (down/up) directly to the attached Activity.
     *
     * @param keyCode The key code to send.
     * @param metaState The flags indicating which meta keys are pressed.
     */
    public void sendShortcut(int keyCode, int metaState) {
        long now = SystemClock.uptimeMillis();
        KeyEvent down = new KeyEvent(now, now, KeyEvent.ACTION_DOWN, keyCode, 0, metaState);
        KeyEvent up = new KeyEvent(now, now, KeyEvent.ACTION_UP, keyCode, 0, metaState);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivity.dispatchKeyEvent(down);
                    mActivity.dispatchKeyEvent(up);
                });
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
    }

    /**
     * Specify the text to be shown in the Omnibox. Cancels all autocompletion. Use this to
     * initialize the state of the Omnibox, but avoid using this to validate any behavior.
     *
     * @param userText The text to be shown in the Omnibox.
     */
    public void setText(String userText) {
        checkFocus(true);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    InputConnection conn = mUrlBar.getInputConnection();
                    assert conn != null;
                    conn.setComposingRegion(0, mUrlBar.getText().length());
                    conn.commitText(userText, 1);
                });
        checkText(Matchers.equalTo(userText), null);
    }

    /**
     * Commit text to the Omnibox, as if it was supplied by the soft keyboard
     * autocorrect/autocomplete feature.
     *
     * @param textToCommit The text to supply as if it was supplied by Soft Keyboard.
     * @param commitAsAutocomplete Whether the text should be applied as autocompletion (true) or
     *     autocorrection (false). Note that autocorrection works only if the Omnibox is currently
     *     composing text.
     */
    public void commitText(String textToCommit, boolean commitAsAutocomplete) {
        checkFocus(true);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    InputConnection conn = mUrlBar.getInputConnection();
                    assert conn != null;
                    if (commitAsAutocomplete) conn.finishComposingText();
                    // Value of 1 always advance the cursor to the position after the full text
                    // being inserted.
                    conn.commitText(textToCommit, 1);
                });
    }

    /**
     * Specify the text to be offered as an inline autocompletion for the current user input.
     *
     * @param autocompleteText The suggested autocompletion for the text.
     * @param additionalText The additional autocompletion for the text.
     */
    public void setAutocompleteText(String autocompleteText, @Nullable String additionalText) {
        checkFocus(true);

        AtomicReference<String> userText = new AtomicReference<>();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    userText.set(mUrlBar.getTextWithoutAutocomplete());
                    mUrlBar.setAutocompleteText(
                            userText.get(), autocompleteText, additionalText, null);
                });
        checkText(
                Matchers.equalTo(userText.get()),
                Matchers.equalTo(userText.get() + autocompleteText));
    }

    /**
     * Verify the text content of the Omnibox matches the expected string.
     *
     * @param expectedText Expected text in the Omnibox.
     */
    public void checkText(String expectedText) {
        checkText(Matchers.equalTo(expectedText), null);
    }

    /**
     * Verify the text content of the Omnibox.
     *
     * @param textMatcher Matcher checking the content of the Omnibox.
     * @param autocompleteTextMatcher Optional Matcher for autocompletion.
     */
    public void checkText(
            Matcher<String> textMatcher, @Nullable Matcher<String> autocompleteTextMatcher) {
        checkText(textMatcher, autocompleteTextMatcher, null);
    }

    /**
     * Verify the text content of the Omnibox.
     *
     * @param textMatcher Matcher checking the content of the Omnibox.
     * @param autocompleteTextMatcher Optional Matcher for autocompletion.
     * @param additionalTextMatcher Optional Matcher for additional text.
     */
    public void checkText(
            Matcher<String> textMatcher,
            @Nullable Matcher<String> autocompleteTextMatcher,
            @Nullable Matcher<String> additionalTextMatcher) {
        checkText(textMatcher, autocompleteTextMatcher, additionalTextMatcher, null, null);
    }

    /**
     * Verify the text content of the Omnibox.
     *
     * @param textMatcher Matcher checking the content of the Omnibox.
     * @param autocompleteTextMatcher Optional Matcher for autocompletion.
     * @param additionalTextMatcher Optional Matcher for additional text.
     * @param autocompleteSelectionStart Matcher for Autocomplete's start position.
     * @param autocompleteSelectionEnd Matcher for Autocomplete's end position.
     */
    public void checkText(
            Matcher<String> textMatcher,
            @Nullable Matcher<String> autocompleteTextMatcher,
            @Nullable Matcher<String> additionalTextMatcher,
            int autocompleteSelectionStart,
            int autocompleteSelectionEnd) {
        checkText(
                textMatcher,
                autocompleteTextMatcher,
                additionalTextMatcher,
                Matchers.is(autocompleteSelectionStart),
                Matchers.is(autocompleteSelectionEnd));
    }

    /**
     * Verify the text content of the Omnibox.
     *
     * @param textMatcher Matcher checking the content of the Omnibox.
     * @param autocompleteTextMatcher Optional Matcher for autocompletion.
     * @param additionalTextMatcher Optional Matcher for additional text.
     * @param autocompleteSelectionStart Optional Matcher for Autocomplete's start position.
     * @param autocompleteSelectionEnd Optional Matcher for Autocomplete's end position.
     */
    public void checkText(
            Matcher<String> textMatcher,
            @Nullable Matcher<String> autocompleteTextMatcher,
            @Nullable Matcher<String> additionalTextMatcher,
            @Nullable Matcher<Integer> autocompleteSelectionStart,
            @Nullable Matcher<Integer> autocompleteSelectionEnd) {
        waitAnimationsComplete();
        CriteriaHelper.pollUiThread(
                () -> {
                    if (mUrlBar.hasFocus()) {
                        // URL bar is focused. Match against the edit state.
                        Criteria.checkThat(
                                "Text without autocomplete should match",
                                mUrlBar.getTextWithoutAutocomplete(),
                                textMatcher);

                        Criteria.checkThat(
                                "Unexpected Autocomplete state",
                                mUrlBar.hasAutocomplete(),
                                Matchers.is(autocompleteTextMatcher != null));

                        if (autocompleteTextMatcher != null) {
                            Criteria.checkThat(
                                    "Text with autocomplete should match",
                                    mUrlBar.getTextWithAutocomplete(),
                                    autocompleteTextMatcher);
                        }

                        if (additionalTextMatcher != null) {
                            String additionalText = mUrlBar.getAdditionalText();
                            Criteria.checkThat(
                                    "Additional Text should match",
                                    additionalText != null ? additionalText : "",
                                    additionalTextMatcher);
                        }

                        if (autocompleteSelectionStart != null) {
                            Criteria.checkThat(
                                    "Autocomplete Selection start",
                                    mUrlBar.getSelectionStart(),
                                    autocompleteSelectionStart);
                        }

                        // TODO(crbug.com/40211958): Investigate why AutocompleteSelectionEnd was
                        // never enforced and why it doesn't work, then possibly re-enable the
                        // logic below: if (autocompleteSelectionEnd != null) {
                        //     Criteria.checkThat("Autocomplete Selection end",
                        //             mUrlBar.getSelectionEnd(),
                        //             autocompleteSelectionEnd);
                        // }
                    } else {
                        // URL bar is not focused. Match against the content.
                        Criteria.checkThat(mUrlBar.getText().toString(), textMatcher);
                    }
                });
    }

    /**
     * @return The text contents of the omnibox (without the Autocomplete part).
     */
    public String getText() {
        return ThreadUtils.runOnUiThreadBlocking(() -> mUrlBar.getTextWithoutAutocomplete());
    }

    /**
     * Verify the Composing text in the Omnibox.
     *
     * <p>Unlike Autocomplete, Composing text enables more finegrained control of the edited text.
     * This is particularly relevant to certain family of languages and input connections, where
     * individual characters or sequences are modified with subsequent keystrokes (eg. T9).
     *
     * @param textMatcher Matcher for the Omnibox content containing composed text.
     * @param composingRangeStart Character index where the compose begins.
     * @param composingRangeEnd Character index where the compose ends.
     */
    public void checkComposingText(
            Matcher<String> textMatcher, int composingRangeStart, int composingRangeEnd) {
        checkFocus(true);
        CriteriaHelper.pollUiThread(
                () -> {
                    // Confirm no autocompletion during active compose.
                    Criteria.checkThat(
                            "Composing text should have no Autocompletion",
                            mUrlBar.hasAutocomplete(),
                            Matchers.is(false));

                    // Here getTextWithAutocomplete, getTextWithoutAutocomplete and getText should
                    // all return the same content. Since we already know there's no
                    // autocompletion, we can skip the additional validation.
                    Editable composingText = mUrlBar.getText();
                    Criteria.checkThat(composingText.toString(), textMatcher);

                    Criteria.checkThat(
                            "Composing Span Start",
                            BaseInputConnection.getComposingSpanStart(composingText),
                            Matchers.is(composingRangeStart));
                    Criteria.checkThat(
                            "Composing Span End",
                            BaseInputConnection.getComposingSpanEnd(composingText),
                            Matchers.is(composingRangeEnd));
                });
    }

    /**
     * Set the Composing text in the Omnibox.
     *
     * <p>Assumes that the supplied composingRegionStart is a valid text position (does not verify
     * test's sanity).
     *
     * @param composingText The composing text to apply.
     * @param composingRegionStart The placement inside the existing text where composing starts.
     * @param composingRegionEnd The placement inside the existing text where composing ends.
     */
    public void setComposingText(
            String composingText, int composingRegionStart, int composingRegionEnd) {
        checkFocus(true);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    InputConnection conn = mUrlBar.getInputConnection();
                    assert conn != null;
                    conn.setComposingRegion(composingRegionStart, composingRegionEnd);
                    conn.setComposingText(
                            composingText, /* newCursorPosition= */ composingText.length());
                });
    }

    /**
     * Loads a URL through the Omnibox on the current tab by typing and submitting.
     *
     * @param url The URL to load.
     */
    public void loadUrl(String url) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (mActivity instanceof ChromeTabbedActivity cta
                            && cta.getToolbarManager() != null) {
                        LocationBar locationBar = cta.getToolbarManager().getLocationBar();
                        if (locationBar != null && locationBar.getOmniboxStub() != null) {
                            locationBar.getOmniboxStub().beginInput(new AutocompleteInput());
                        }
                    }
                    mUrlBar.setText(url);
                    mAutocomplete.loadTypedOmniboxText(
                            SystemClock.uptimeMillis(),
                            AutocompleteCoordinator.NavigationTarget.CURRENT_TAB);
                });
    }

    /** Loads a URL through the Omnibox on the given TabModel by typing and submitting. */
    @CalledByNative
    public static void loadUrlFromOmnibox(
            TabModel targetModel, @JniType("std::string") String url) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Tab tab = TabModelUtils.getCurrentTab(targetModel);
                    assert tab != null;
                    assert tab.getWindowAndroid() != null;
                    Activity activity = tab.getWindowAndroid().getActivity().get();
                    assert activity != null;
                    new OmniboxTestUtils(activity).loadUrl(url);
                });
    }

    /** Checks that the suggestions dropdown is shown. */
    public static class SuggestionsShownCondition extends UiThreadCondition {
        private final LocationBarLayout mLocationBar;

        public SuggestionsShownCondition(LocationBarLayout locationBar) {
            mLocationBar = locationBar;
        }

        @Override
        protected ConditionStatus checkWithSuppliers() {
            AutocompleteCoordinator autocomplete = mLocationBar.getAutocompleteCoordinator();
            if (autocomplete == null) {
                return notFulfilled("autocomplete is null");
            }
            OmniboxSuggestionsContainer container = autocomplete.getSuggestionsContainerForTest();
            OmniboxSuggestionsDropdown dropdown =
                    (OmniboxSuggestionsDropdown) autocomplete.getSuggestionsDropdown();
            if (container == null || dropdown == null) {
                return notFulfilled("suggestion list is null");
            }
            if (!container.isShown() || !dropdown.isShown()) {
                return notFulfilled("suggestion list is not shown");
            }
            int count = dropdown.getDropdownItemViewCountForTest();
            int childCount = dropdown.getChildCount();
            boolean hasPendingAdapterUpdates = dropdown.hasPendingAdapterUpdates();
            boolean containerLayoutRequested = container.isLayoutRequested();
            boolean dropdownLayoutRequested = dropdown.isLayoutRequested();
            if (count <= 0
                    || childCount == 0
                    || hasPendingAdapterUpdates
                    || containerLayoutRequested
                    || dropdownLayoutRequested) {
                return notFulfilled(
                        "suggestion list has %d entries (children=%d, pendingAdapterUpdates=%b,"
                                + " containerLayoutRequested=%b, dropdownLayoutRequested=%b)",
                        count,
                        childCount,
                        hasPendingAdapterUpdates,
                        containerLayoutRequested,
                        dropdownLayoutRequested);
            }
            return fulfilled("suggestion list has %d entries", count);
        }

        @Override
        public String buildDescription() {
            return "Suggestions shown";
        }
    }

    /**
     * Checks that the suggestions currently held by autocomplete were received for the given typed
     * text, i.e. that the URL bar holds {@code typedText} and the text at the time the latest
     * suggestions were received (including inline autocompletion) matches the URL bar's current
     * text.
     *
     * <p>This is the same check {@code AutocompleteMediator#loadTypedOmniboxText} performs before
     * acting on the default match, so it is a prerequisite for pressing Enter after typing. Without
     * it, {@link SuggestionsShownCondition} alone is satisfied by zero-prefix suggestions that were
     * already showing before the text was typed.
     */
    public static class SuggestionsReceivedForTextCondition extends UiThreadCondition {
        private final LocationBarLayout mLocationBar;
        private final UrlBar mUrlBar;
        private final String mTypedText;

        public SuggestionsReceivedForTextCondition(
                LocationBarLayout locationBar, UrlBar urlBar, String typedText) {
            mLocationBar = locationBar;
            mUrlBar = urlBar;
            mTypedText = typedText;
        }

        @Override
        protected ConditionStatus checkWithSuppliers() {
            AutocompleteCoordinator autocomplete = mLocationBar.getAutocompleteCoordinator();
            if (autocomplete == null) {
                return notFulfilled("autocomplete is null");
            }
            String textWithoutAutocomplete = mUrlBar.getTextWithoutAutocomplete();
            if (!TextUtils.equals(textWithoutAutocomplete, mTypedText)) {
                return notFulfilled("URL bar text is \"%s\"", textWithoutAutocomplete);
            }
            String received = autocomplete.getUrlTextAfterSuggestionsReceivedForTesting();
            if (received == null) {
                return notFulfilled("no suggestions received yet");
            }
            String current = mUrlBar.getTextWithAutocomplete();
            return whether(
                    received.trim().equals(current.trim()),
                    "suggestions received for \"%s\"",
                    received);
        }

        @Override
        public String buildDescription() {
            return "Suggestions received for typed text \"" + mTypedText + "\"";
        }
    }

    /** Checks that the suggestions dropdown is hidden. */
    public static class SuggestionsNotShownCondition extends UiThreadCondition {
        private final LocationBarLayout mLocationBar;

        public SuggestionsNotShownCondition(LocationBarLayout locationBar) {
            mLocationBar = locationBar;
        }

        @Override
        protected ConditionStatus checkWithSuppliers() {
            AutocompleteCoordinator autocomplete = mLocationBar.getAutocompleteCoordinator();
            if (autocomplete == null) {
                return fulfilled();
            }
            OmniboxSuggestionsContainer container = autocomplete.getSuggestionsContainerForTest();
            OmniboxSuggestionsDropdown dropdown =
                    (OmniboxSuggestionsDropdown) autocomplete.getSuggestionsDropdown();
            // Suggestions list can't be showing if it's not constructed.
            if (container == null || dropdown == null) {
                return fulfilled();
            }
            if (container.isShown() && dropdown.isShown()) {
                return notFulfilled("suggestion list is shown");
            }
            int entries = dropdown.getDropdownItemViewCountForTest();
            if (dropdown.getDropdownItemViewCountForTest() > 0) {
                return notFulfilled("suggestion list has %d entries", entries);
            }
            return fulfilled();
        }

        @Override
        public String buildDescription() {
            return "Suggestions not shown";
        }
    }

    public static class UrlBarHasFocusCondition extends UiThreadCondition {
        private final UrlBar mUrlBar;
        private final boolean mExpectHasFocus;

        public UrlBarHasFocusCondition(UrlBar urlBar) {
            this(urlBar, /* expectHasFocus= */ true);
        }

        public UrlBarHasFocusCondition(UrlBar urlBar, boolean expectHasFocus) {
            mUrlBar = urlBar;
            mExpectHasFocus = expectHasFocus;
        }

        @Override
        protected ConditionStatus checkWithSuppliers() {
            return whether(mUrlBar.hasFocus() == mExpectHasFocus);
        }

        @Override
        public String buildDescription() {
            return mExpectHasFocus ? "UrlBar has focus" : "UrlBar does not have focus";
        }
    }

    public static class InputMethodManagerIsActiveCondition extends UiThreadCondition {
        private final View mView;
        private final boolean mExpectActive;

        public InputMethodManagerIsActiveCondition(View view) {
            this(view, /* expectActive= */ true);
        }

        public InputMethodManagerIsActiveCondition(View view, boolean expectActive) {
            mView = view;
            mExpectActive = expectActive;
        }

        @Override
        protected ConditionStatus checkWithSuppliers() {
            InputMethodManager imm =
                    (InputMethodManager)
                            mView.getContext().getSystemService(Context.INPUT_METHOD_SERVICE);
            return whether(imm.isActive(mView) == mExpectActive);
        }

        @Override
        public String buildDescription() {
            return mExpectActive
                    ? "InputMethodManager is active"
                    : "InputMethodManager is not active";
        }
    }

    public static class SoftKeyboardShowingCondition extends UiThreadCondition {
        private final View mView;
        private final boolean mExpectShowing;

        public SoftKeyboardShowingCondition(View view, boolean expectShowing) {
            mView = view;
            mExpectShowing = expectShowing;
        }

        @Override
        protected ConditionStatus checkWithSuppliers() {
            boolean isShowing = KeyboardUtils.isAndroidSoftKeyboardVisible(mView);
            return whether(isShowing == mExpectShowing, "Keyboard showing is %b", isShowing);
        }

        @Override
        public String buildDescription() {
            return mExpectShowing ? "Soft keyboard is showing" : "Soft keyboard is not showing";
        }
    }
}
