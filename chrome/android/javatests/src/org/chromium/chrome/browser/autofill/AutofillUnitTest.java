// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill;

import static org.junit.Assert.assertEquals;

import android.view.View;

import androidx.test.filters.SmallTest;

import org.hamcrest.Matchers;
import org.junit.Before;
import org.junit.BeforeClass;
import org.junit.ClassRule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.BaseActivityTestRule;
import org.chromium.base.test.BaseJUnit4ClassRunner;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.components.autofill.AutofillDelegate;
import org.chromium.components.autofill.AutofillPopup;
import org.chromium.components.autofill.AutofillPopup.AutofillDropdownItem;
import org.chromium.content_public.browser.test.util.TouchCommon;
import org.chromium.ui.base.ViewAndroidDelegate;
import org.chromium.ui.test.util.BlankUiTestActivity;

import java.util.concurrent.atomic.AtomicBoolean;

/**
 * Tests the Autofill's java code for creating the AutofillPopup object, opening and accepting
 * suggestions in popups.
 */
@RunWith(BaseJUnit4ClassRunner.class)
@Batch(Batch.UNIT_TESTS)
public class AutofillUnitTest {
    @ClassRule
    public static BaseActivityTestRule<BlankUiTestActivity> sActivityTestRule =
            new BaseActivityTestRule<>(BlankUiTestActivity.class);

    private AutofillPopup mAutofillPopup;
    private MockAutofillCallback mMockAutofillCallback;

    @BeforeClass
    public static void setupSuite() {
        sActivityTestRule.launchActivity(null);
    }

    @Before
    public void setUp() throws Exception {
        mMockAutofillCallback = new MockAutofillCallback();
        final ViewAndroidDelegate viewDelegate =
                ViewAndroidDelegate.createBasicDelegate(
                        sActivityTestRule.getActivity().findViewById(android.R.id.content));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    View anchorView = viewDelegate.acquireView();
                    viewDelegate.setViewPosition(anchorView, 50f, 500f, 500f, 500f, 10, 10);

                    mAutofillPopup =
                            new AutofillPopup(
                                    sActivityTestRule.getActivity(),
                                    anchorView,
                                    mMockAutofillCallback);
                    mAutofillPopup.filterAndShow(new AutofillDropdownItem[0], /* isRtl= */ false);
                });
    }

    private static final long CALLBACK_TIMEOUT_MS = 4000L;
    private static final int CHECK_INTERVAL_MS = 100;

    private class MockAutofillCallback implements AutofillDelegate {
        private final AtomicBoolean mGotPopupAcceptance = new AtomicBoolean(false);
        public int mListIndex = -1;

        @Override
        public void suggestionAccepted(int listIndex) {
            mListIndex = listIndex;
            // Signal before dismiss(), which can block the UI thread for seconds while the popup
            // window is torn down.
            mGotPopupAcceptance.set(true);
            mAutofillPopup.dismiss();
        }

        @Override
        public void deleteSuggestion(int listIndex) {}

        public void waitForCallback() {
            CriteriaHelper.pollInstrumentationThread(
                    mGotPopupAcceptance::get, CALLBACK_TIMEOUT_MS, CHECK_INTERVAL_MS);
        }

        @Override
        public void dismissed() {}

        @Override
        public void accessibilityFocusCleared() {}
    }

    private AutofillDropdownItem[] createTwoAutofillDropdownItemArray() {
        return new AutofillDropdownItem[] {
            new AutofillDropdownItem("Sherlock Holmes", "221B Baker Street"),
            new AutofillDropdownItem("Arthur Dent", "West Country")
        };
    }

    private AutofillDropdownItem[] createFiveAutofillDropdownItemArray() {
        return new AutofillDropdownItem[] {
            new AutofillDropdownItem("Sherlock Holmes", "221B Baker Street"),
            new AutofillDropdownItem("Arthur Dent", "West Country"),
            new AutofillDropdownItem("Arthos", "France"),
            new AutofillDropdownItem("Porthos", "France"),
            new AutofillDropdownItem("Aramis", "France")
        };
    }

    public void openAutofillPopupAndWaitUntilReady(final AutofillDropdownItem[] suggestions) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> mAutofillPopup.filterAndShow(suggestions, /* isRtl= */ false));
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            mAutofillPopup.getListView().getChildCount(), Matchers.greaterThan(0));
                    View firstChild = mAutofillPopup.getListView().getChildAt(0);
                    Criteria.checkThat(firstChild, Matchers.notNullValue());
                    Criteria.checkThat(firstChild.getWidth(), Matchers.greaterThan(0));
                    Criteria.checkThat(firstChild.getHeight(), Matchers.greaterThan(0));
                    Criteria.checkThat(
                            mAutofillPopup.getListView().isLayoutRequested(), Matchers.is(false));
                });
    }

    @Test
    @SmallTest
    @Feature({"autofill"})
    @DisabledTest(message = "https://crbug.com/567995896")
    public void testAutofillWithDifferentNumberSuggestions() {
        openAutofillPopupAndWaitUntilReady(createTwoAutofillDropdownItemArray());
        assertEquals(2, mAutofillPopup.getListView().getCount());

        openAutofillPopupAndWaitUntilReady(createFiveAutofillDropdownItemArray());
        assertEquals(5, mAutofillPopup.getListView().getCount());
    }

    @Test
    @SmallTest
    @Feature({"autofill"})
    public void testAutofillClickFirstSuggestion() {
        AutofillDropdownItem[] suggestions = createTwoAutofillDropdownItemArray();
        openAutofillPopupAndWaitUntilReady(suggestions);
        assertEquals(2, mAutofillPopup.getListView().getCount());

        TouchCommon.singleClickView(mAutofillPopup.getListView().getChildAt(0));
        mMockAutofillCallback.waitForCallback();

        assertEquals(0, mMockAutofillCallback.mListIndex);
    }
}
