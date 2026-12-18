// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.enterprise.connectors.analysis;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;

import android.text.Spanned;
import android.text.style.ClickableSpan;
import android.view.View;
import android.widget.EditText;
import android.widget.TextView;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import com.google.android.material.progressindicator.CircularProgressIndicator;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.JniOnceCallback;
import org.chromium.base.JniRepeatingCallback;
import org.chromium.base.JniRepeatingRunnable;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.test.util.modaldialog.FakeModalDialogManager;

/** Unit tests for {@link ContentAnalysisDialogBridge}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ContentAnalysisDialogBridgeTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private WindowAndroid mWindowAndroid;
    @Mock private JniOnceCallback<Integer> mOnDismissed;
    @Mock private JniRepeatingCallback<String> mOnJustificationChanged;
    @Mock private JniRepeatingCallback<Integer> mOnMessageLinkClicked;
    @Mock private JniRepeatingRunnable mOnLearnMoreLinkClicked;

    private TestActivity mActivity;
    private FakeModalDialogManager mModalDialogManager;
    private ContentAnalysisDialogBridge mBridge;

    @Before
    public void setUp() {
        mModalDialogManager = new FakeModalDialogManager(ModalDialogManager.ModalDialogType.TAB);
        doReturn(mModalDialogManager).when(mWindowAndroid).getModalDialogManager();

        mActivityScenarioRule
                .getScenario()
                .onActivity(
                        activity -> {
                            mActivity = activity;
                            mBridge =
                                    new ContentAnalysisDialogBridge(
                                            mWindowAndroid,
                                            activity,
                                            mOnDismissed,
                                            mOnJustificationChanged,
                                            mOnMessageLinkClicked,
                                            mOnLearnMoreLinkClicked);
                        });
    }

    @After
    public void tearDown() {
        mBridge.destroy();
    }

    @Test
    public void testShow_setsModalProperties() {
        mBridge.show();

        PropertyModel model = mModalDialogManager.getShownDialogModel();
        assertNotNull(model);
        assertFalse(model.get(ModalDialogProperties.CANCEL_ON_TOUCH_OUTSIDE));
        assertTrue(model.get(ModalDialogProperties.FILTER_TOUCH_FOR_SECURITY));
        assertEquals(
                ModalDialogProperties.ButtonStyles.PRIMARY_OUTLINE_NEGATIVE_FILLED,
                model.get(ModalDialogProperties.BUTTON_STYLES));
        assertNotNull(model.get(ModalDialogProperties.CUSTOM_VIEW));
        assertTrue(model.get(ModalDialogProperties.WRAP_CUSTOM_VIEW_IN_SCROLLABLE));
    }

    @Test
    public void testSetTitle_setsOrClearsTitleAndUpdatesTopPadding() {
        mBridge.show();
        PropertyModel model = mModalDialogManager.getShownDialogModel();
        View contentView = model.get(ModalDialogProperties.CUSTOM_VIEW);
        int untitledTopPadding = contentView.getPaddingTop();
        int titledTopPadding =
                mActivity.getResources().getDimensionPixelSize(R.dimen.dialog_padding_top);

        mBridge.setTitle("Paste blocked");
        assertEquals("Paste blocked", model.get(ModalDialogProperties.TITLE));
        assertEquals(titledTopPadding, contentView.getPaddingTop());

        // Empty title must be stored as null so TabModalPresenter falls back to
        // CONTENT_DESCRIPTION for the accessibility pane title.
        mBridge.setTitle("");
        assertNull(model.get(ModalDialogProperties.TITLE));
        assertEquals(untitledTopPadding, contentView.getPaddingTop());
    }

    @Test
    public void testSetState_togglesSpinnerVisibility() {
        mBridge.show();
        View contentView =
                mModalDialogManager.getShownDialogModel().get(ModalDialogProperties.CUSTOM_VIEW);
        CircularProgressIndicator spinner = contentView.findViewById(R.id.content_analysis_spinner);

        mBridge.setState(ContentAnalysisDialogState.PENDING);
        assertEquals(View.VISIBLE, spinner.getVisibility());

        mBridge.setState(ContentAnalysisDialogState.SUCCESS);
        assertEquals(View.GONE, spinner.getVisibility());

        mBridge.setState(ContentAnalysisDialogState.WARNING);
        assertEquals(View.GONE, spinner.getVisibility());

        mBridge.setState(ContentAnalysisDialogState.FAILURE);
        assertEquals(View.GONE, spinner.getVisibility());

        mBridge.setState(ContentAnalysisDialogState.FORCE_SAVE_TO_CLOUD);
        assertEquals(View.GONE, spinner.getVisibility());
    }

    @Test
    public void testSetMessage_rendersLinksAndForwardsClicks() {
        mBridge.show();
        View contentView =
                mModalDialogManager.getShownDialogModel().get(ModalDialogProperties.CUSTOM_VIEW);
        TextView messageView = contentView.findViewById(R.id.content_analysis_message);

        // Include one out-of-bounds range to ensure it is safely skipped.
        mBridge.setMessage(
                "See link1 and link2", new int[] {4, 14, -1, 15}, new int[] {9, 19, 2, 100});

        assertEquals("See link1 and link2", messageView.getText().toString());
        Spanned spanned = (Spanned) messageView.getText();
        ClickableSpan[] spans = spanned.getSpans(0, spanned.length(), ClickableSpan.class);
        assertEquals(2, spans.length);

        spans[0].onClick(messageView);
        verify(mOnMessageLinkClicked).onResult(0);

        spans[1].onClick(messageView);
        verify(mOnMessageLinkClicked).onResult(1);
    }

    @Test
    public void testSetLearnMoreLink_showsClicksAndHides() {
        mBridge.show();
        View contentView =
                mModalDialogManager.getShownDialogModel().get(ModalDialogProperties.CUSTOM_VIEW);
        TextView learnMore = contentView.findViewById(R.id.content_analysis_learn_more);

        mBridge.setLearnMoreLink("Learn more");
        assertEquals(View.VISIBLE, learnMore.getVisibility());
        assertEquals("Learn more", learnMore.getText().toString());

        learnMore.performClick();
        verify(mOnLearnMoreLinkClicked).run();

        mBridge.setLearnMoreLink("");
        assertEquals(View.GONE, learnMore.getVisibility());
    }

    @Test
    public void testJustification_visibilityTextWatcherAndLength() {
        mBridge.show();
        View contentView =
                mModalDialogManager.getShownDialogModel().get(ModalDialogProperties.CUSTOM_VIEW);
        TextView label = contentView.findViewById(R.id.content_analysis_justification_label);
        EditText input = contentView.findViewById(R.id.content_analysis_justification);
        TextView length = contentView.findViewById(R.id.content_analysis_justification_length);

        mBridge.setJustification("Explain why");
        assertEquals(View.VISIBLE, label.getVisibility());
        assertEquals("Explain why", label.getText().toString());
        assertEquals(View.VISIBLE, input.getVisibility());
        assertEquals(View.VISIBLE, length.getVisibility());

        mBridge.setJustificationLength("0 / 280", /* valid= */ false);
        assertEquals("0 / 280", length.getText().toString());

        mBridge.setJustificationText("business need");
        assertEquals("business need", input.getText().toString());
        assertEquals("business need".length(), input.getSelectionStart());
        verify(mOnJustificationChanged).onResult("business need");

        mBridge.setJustificationLength("13 / 280", /* valid= */ true);
        assertEquals("13 / 280", length.getText().toString());

        mBridge.setJustification("");
        assertEquals(View.GONE, label.getVisibility());
        assertEquals(View.GONE, input.getVisibility());
        assertEquals(View.GONE, length.getVisibility());
    }

    @Test
    public void testSetButtonsAndAcceptEnabled() {
        mBridge.show();
        PropertyModel model = mModalDialogManager.getShownDialogModel();

        // Cancel is the negative (leftmost) button, and is never disabled.
        mBridge.setButtons("Cancel", "Continue", /* acceptEnabled= */ false);
        assertEquals("Cancel", model.get(ModalDialogProperties.NEGATIVE_BUTTON_TEXT));
        assertEquals("Continue", model.get(ModalDialogProperties.POSITIVE_BUTTON_TEXT));
        assertTrue(model.get(ModalDialogProperties.POSITIVE_BUTTON_DISABLED));
        assertFalse(model.get(ModalDialogProperties.NEGATIVE_BUTTON_DISABLED));

        mBridge.setAcceptButtonEnabled(true);
        assertFalse(model.get(ModalDialogProperties.POSITIVE_BUTTON_DISABLED));

        // Without an accept button, cancel stays the negative button.
        mBridge.setButtons("Close", "", /* acceptEnabled= */ false);
        assertEquals("Close", model.get(ModalDialogProperties.NEGATIVE_BUTTON_TEXT));
        assertEquals("", model.get(ModalDialogProperties.POSITIVE_BUTTON_TEXT));
    }

    @Test
    public void testDismiss_notifiesNativeOnceAndIgnoresSubsequentEvents() {
        mBridge.show();
        View contentView =
                mModalDialogManager.getShownDialogModel().get(ModalDialogProperties.CUSTOM_VIEW);
        TextView learnMore = contentView.findViewById(R.id.content_analysis_learn_more);
        mBridge.setLearnMoreLink("Learn more");

        mBridge.dismiss();

        assertNull(mModalDialogManager.getShownDialogModel());
        verify(mOnDismissed).onResult(DialogDismissalCause.DISMISSED_BY_NATIVE);
        verify(mOnJustificationChanged).destroy();
        verify(mOnMessageLinkClicked).destroy();
        verify(mOnLearnMoreLinkClicked).destroy();

        // Subsequent dismissals or UI callbacks must not invoke any native callbacks.
        mBridge.dismiss();
        learnMore.performClick();
        verifyNoMoreInteractions(
                mOnDismissed,
                mOnJustificationChanged,
                mOnMessageLinkClicked,
                mOnLearnMoreLinkClicked);
    }

    @Test
    public void testDismiss_reentrantDestroyDoesNotDestroyOnDismissed() {
        doAnswer(
                        invocation -> {
                            mBridge.destroy();
                            return null;
                        })
                .when(mOnDismissed)
                .onResult(DialogDismissalCause.POSITIVE_BUTTON_CLICKED);

        mBridge.show();
        mBridge.acceptForTesting();

        verify(mOnDismissed).onResult(DialogDismissalCause.POSITIVE_BUTTON_CLICKED);
        verify(mOnDismissed, never()).destroy();
        verify(mOnJustificationChanged).destroy();
        verify(mOnMessageLinkClicked).destroy();
        verify(mOnLearnMoreLinkClicked).destroy();
        verifyNoMoreInteractions(
                mOnDismissed,
                mOnJustificationChanged,
                mOnMessageLinkClicked,
                mOnLearnMoreLinkClicked);
    }

    @Test
    public void testAcceptForTesting_usesPositiveButtonCause() {
        mBridge.show();
        mBridge.acceptForTesting();

        verify(mOnDismissed).onResult(DialogDismissalCause.POSITIVE_BUTTON_CLICKED);
    }

    @Test
    public void testDestroy_dismissesWithoutNotifyingNative() {
        mBridge.show();
        mBridge.destroy();

        assertNull(mModalDialogManager.getShownDialogModel());
        verify(mOnDismissed).destroy();
        verify(mOnJustificationChanged).destroy();
        verify(mOnMessageLinkClicked).destroy();
        verify(mOnLearnMoreLinkClicked).destroy();
        verifyNoMoreInteractions(
                mOnDismissed,
                mOnJustificationChanged,
                mOnMessageLinkClicked,
                mOnLearnMoreLinkClicked);
    }
}
