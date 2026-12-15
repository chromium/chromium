// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.hung_renderer;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.drawable.BitmapDrawable;
import android.view.ContextThemeWrapper;
import android.view.View;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.RuntimeEnvironment;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.ui.UiUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modaldialog.ModalDialogProperties.ButtonStyles;
import org.chromium.ui.modaldialog.ModalDialogProperties.ButtonType;
import org.chromium.ui.modelutil.PropertyModel;

import java.lang.ref.WeakReference;

/** Unit tests for {@link HungRendererDialog}. */
@RunWith(BaseRobolectricTestRunner.class)
public class HungRendererDialogUnitTest {
    private static final String TITLE = "Page Unresponsive";
    private static final String MESSAGE =
            "You can wait for it to become responsive or exit the page.";
    private static final String WAIT_LABEL = "Wait";
    private static final String EXIT_LABEL = "Exit page";

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private WindowAndroid mWindowAndroid;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private HungRendererDialog.Delegate mDelegate;
    @Captor private ArgumentCaptor<PropertyModel> mModelCaptor;

    private Context mContext;

    @Before
    public void setUp() {
        mContext =
                new ContextThemeWrapper(
                        RuntimeEnvironment.getApplication(), R.style.Theme_BrowserUI_DayNight);
    }

    private void stubWindowAvailable() {
        when(mWindowAndroid.getContext()).thenReturn(new WeakReference<>(mContext));
        when(mWindowAndroid.getModalDialogManager()).thenReturn(mModalDialogManager);
    }

    private void stubDismissForwarding() {
        doAnswer(
                        invocation -> {
                            PropertyModel model = invocation.getArgument(0);
                            int cause = invocation.getArgument(1);
                            model.get(ModalDialogProperties.CONTROLLER).onDismiss(model, cause);
                            return null;
                        })
                .when(mModalDialogManager)
                .dismissDialog(any(), anyInt());
    }

    private HungRendererDialog showSinglePageDialog() {
        stubWindowAvailable();
        HungRendererDialog dialog =
                HungRendererDialog.show(
                        mWindowAndroid,
                        mDelegate,
                        TITLE,
                        MESSAGE,
                        WAIT_LABEL,
                        EXIT_LABEL,
                        new String[] {"Example Page"},
                        new Bitmap[] {null});
        assertNotNull(dialog);
        verify(mModalDialogManager).showDialog(mModelCaptor.capture(), eq(ModalDialogType.TAB));
        return dialog;
    }

    @Test
    public void testShow_returnsNullWhenContextMissing() {
        when(mWindowAndroid.getContext()).thenReturn(new WeakReference<>(null));
        when(mWindowAndroid.getModalDialogManager()).thenReturn(mModalDialogManager);

        HungRendererDialog dialog =
                HungRendererDialog.show(
                        mWindowAndroid,
                        mDelegate,
                        TITLE,
                        MESSAGE,
                        WAIT_LABEL,
                        EXIT_LABEL,
                        new String[] {"Example"},
                        new Bitmap[] {null});

        assertNull(dialog);
        verify(mModalDialogManager, never()).showDialog(any(), anyInt());
    }

    @Test
    public void testShow_returnsNullWhenModalDialogManagerMissing() {
        when(mWindowAndroid.getContext()).thenReturn(new WeakReference<>(mContext));
        when(mWindowAndroid.getModalDialogManager()).thenReturn(null);

        HungRendererDialog dialog =
                HungRendererDialog.show(
                        mWindowAndroid,
                        mDelegate,
                        TITLE,
                        MESSAGE,
                        WAIT_LABEL,
                        EXIT_LABEL,
                        new String[] {"Example"},
                        new Bitmap[] {null});

        assertNull(dialog);
    }

    @Test
    public void testShow_populatesModalDialogProperties() {
        showSinglePageDialog();
        PropertyModel model = mModelCaptor.getValue();

        assertEquals(TITLE, model.get(ModalDialogProperties.TITLE));
        assertEquals(WAIT_LABEL, model.get(ModalDialogProperties.POSITIVE_BUTTON_TEXT));
        assertEquals(EXIT_LABEL, model.get(ModalDialogProperties.NEGATIVE_BUTTON_TEXT));
        assertEquals(
                ButtonStyles.PRIMARY_FILLED_NEGATIVE_OUTLINE,
                model.get(ModalDialogProperties.BUTTON_STYLES));
        assertEquals(
                UiUtils.PROMPT_INPUT_PROTECTION_SHORT_DELAY_MS,
                model.get(ModalDialogProperties.BUTTON_TAP_PROTECTION_PERIOD_MS));
        assertTrue(model.get(ModalDialogProperties.WRAP_CUSTOM_VIEW_IN_SCROLLABLE));

        View customView = model.get(ModalDialogProperties.CUSTOM_VIEW);
        TextView messageView = customView.findViewById(R.id.hung_renderer_message);
        assertEquals(MESSAGE, messageView.getText().toString());
    }

    @Test
    public void testShow_rendersFaviconsAndFallbackForNullFavicon() {
        stubWindowAvailable();
        Bitmap customFavicon = Bitmap.createBitmap(16, 16, Bitmap.Config.ARGB_8888);

        HungRendererDialog.show(
                mWindowAndroid,
                mDelegate,
                "Pages Unresponsive",
                MESSAGE,
                WAIT_LABEL,
                EXIT_LABEL,
                new String[] {"With Icon", "Without Icon"},
                new Bitmap[] {customFavicon, null});

        verify(mModalDialogManager).showDialog(mModelCaptor.capture(), eq(ModalDialogType.TAB));
        LinearLayout pagesList =
                mModelCaptor
                        .getValue()
                        .get(ModalDialogProperties.CUSTOM_VIEW)
                        .findViewById(R.id.hung_renderer_pages_list);
        assertEquals(2, pagesList.getChildCount());

        View firstRow = pagesList.getChildAt(0);
        ImageView firstIcon = firstRow.findViewById(R.id.hung_renderer_page_favicon);
        TextView firstTitle = firstRow.findViewById(R.id.hung_renderer_page_title);
        assertSame(customFavicon, ((BitmapDrawable) firstIcon.getDrawable()).getBitmap());
        assertEquals("With Icon", firstTitle.getText().toString());

        View secondRow = pagesList.getChildAt(1);
        ImageView secondIcon = secondRow.findViewById(R.id.hung_renderer_page_favicon);
        TextView secondTitle = secondRow.findViewById(R.id.hung_renderer_page_title);
        assertNotNull(secondIcon.getDrawable());
        assertEquals("Without Icon", secondTitle.getText().toString());
    }

    @Test
    public void testOnClickPositive_dismissesAndNotifiesOnWait() {
        stubDismissForwarding();
        HungRendererDialog dialog = showSinglePageDialog();
        PropertyModel model = mModelCaptor.getValue();

        dialog.onClick(model, ButtonType.POSITIVE);

        verify(mModalDialogManager)
                .dismissDialog(model, DialogDismissalCause.POSITIVE_BUTTON_CLICKED);
        verify(mDelegate).onWait();
    }

    @Test
    public void testOnClickNegative_dismissesAndNotifiesOnExitPages() {
        stubDismissForwarding();
        HungRendererDialog dialog = showSinglePageDialog();
        PropertyModel model = mModelCaptor.getValue();

        dialog.onClick(model, ButtonType.NEGATIVE);

        verify(mModalDialogManager)
                .dismissDialog(model, DialogDismissalCause.NEGATIVE_BUTTON_CLICKED);
        verify(mDelegate).onExitPages();
    }

    @Test
    public void testOnDismissByUser_notifiesOnUserDismissed() {
        HungRendererDialog dialog = showSinglePageDialog();

        dialog.onDismiss(mModelCaptor.getValue(), DialogDismissalCause.NAVIGATE_BACK);

        verify(mDelegate).onUserDismissed();
    }

    @Test
    public void testOnDismissBySystem_notifiesOnSystemDismissed() {
        HungRendererDialog dialog = showSinglePageDialog();

        dialog.onDismiss(mModelCaptor.getValue(), DialogDismissalCause.TAB_SWITCHED);

        verify(mDelegate).onSystemDismissed();
    }

    @Test
    public void testDismiss_dismissesWithoutDelegateCallback() {
        stubDismissForwarding();
        HungRendererDialog dialog = showSinglePageDialog();
        PropertyModel model = mModelCaptor.getValue();

        dialog.dismiss();

        verify(mModalDialogManager).dismissDialog(model, DialogDismissalCause.DISMISSED_BY_NATIVE);
        verify(mDelegate, never()).onWait();
        verify(mDelegate, never()).onExitPages();
        verify(mDelegate, never()).onUserDismissed();
        verify(mDelegate, never()).onSystemDismissed();
    }
}
