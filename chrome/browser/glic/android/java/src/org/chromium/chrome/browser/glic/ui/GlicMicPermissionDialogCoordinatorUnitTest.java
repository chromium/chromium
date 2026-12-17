// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.glic.ui;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.robolectric.Shadows.shadowOf;

import android.os.Bundle;
import android.text.Spanned;
import android.view.View;
import android.widget.ImageView;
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
import org.robolectric.Robolectric;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.glic.R;
import org.chromium.chrome.browser.glic.settings.GlicNavigationUtils;
import org.chromium.chrome.browser.glic.settings.GlicSettings;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modaldialog.ModalDialogProperties.ButtonType;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.text.ChromeClickableSpan;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for {@link GlicMicPermissionDialogCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class GlicMicPermissionDialogCoordinatorUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private ModalDialogManager.Presenter mPresenterMock;
    @Mock private Callback<Boolean> mCallbackMock;
    @Mock private SettingsNavigation mSettingsNavigationMock;

    @Captor private ArgumentCaptor<Bundle> mFragmentArgsCaptor;

    private TestActivity mActivity;
    private ModalDialogManager mModalDialogManager;
    private GlicMicPermissionDialogCoordinator mCoordinator;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(TestActivity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        SettingsNavigationFactory.setInstanceForTesting(mSettingsNavigationMock);
        mModalDialogManager = new ModalDialogManager(mPresenterMock, ModalDialogType.APP);
        mCoordinator = new GlicMicPermissionDialogCoordinator(mActivity, mModalDialogManager);
    }

    private PropertyModel showDialog() {
        mCoordinator.show(mCallbackMock);
        PropertyModel model = mModalDialogManager.getCurrentDialogForTest();
        assertNotNull("The dialog should be showing.", model);
        return model;
    }

    @Test
    public void testShow_DialogContents() {
        PropertyModel model = showDialog();

        assertEquals(
                mActivity.getString(R.string.glic_mic_permission_dialog_allow),
                model.get(ModalDialogProperties.POSITIVE_BUTTON_TEXT));
        assertEquals(
                mActivity.getString(R.string.no_thanks),
                model.get(ModalDialogProperties.NEGATIVE_BUTTON_TEXT));

        View customView = model.get(ModalDialogProperties.CUSTOM_VIEW);
        assertNotNull(customView);
        TextView titleView = customView.findViewById(R.id.mic_dialog_title);
        assertEquals(
                mActivity.getString(R.string.glic_mic_permission_dialog_title),
                titleView.getText().toString());
    }

    @Test
    public void testShow_AllowButton_ReturnsTrue() {
        PropertyModel model = showDialog();

        model.get(ModalDialogProperties.CONTROLLER).onClick(model, ButtonType.POSITIVE);

        verify(mCallbackMock).onResult(true);
        assertNull(
                "The dialog should be dismissed.", mModalDialogManager.getCurrentDialogForTest());
    }

    @Test
    public void testShow_NoThanksButton_ReturnsFalse() {
        PropertyModel model = showDialog();

        model.get(ModalDialogProperties.CONTROLLER).onClick(model, ButtonType.NEGATIVE);

        verify(mCallbackMock).onResult(false);
        assertNull(
                "The dialog should be dismissed.", mModalDialogManager.getCurrentDialogForTest());
    }

    @Test
    public void testShow_DismissedWithoutButtonClick_ReturnsFalse() {
        PropertyModel model = showDialog();

        // Tapping outside / backing out of an app-modal dialog.
        mModalDialogManager.dismissDialog(
                model, DialogDismissalCause.NAVIGATE_BACK_OR_TOUCH_OUTSIDE);

        verify(mCallbackMock).onResult(false);
    }

    @Test
    public void testShow_CallbackRunsAtMostOnce() {
        PropertyModel model = showDialog();

        model.get(ModalDialogProperties.CONTROLLER).onClick(model, ButtonType.POSITIVE);
        // A second dismissal (e.g. the activity going away) must not re-run the native callback.
        mModalDialogManager.dismissDialog(model, DialogDismissalCause.ACTIVITY_DESTROYED);

        verify(mCallbackMock, times(1)).onResult(anyBoolean());
    }

    @Test
    public void testShow_SettingsLink_OpensGlicSettingsAndDismisses() {
        PropertyModel model = showDialog();
        View customView = model.get(ModalDialogProperties.CUSTOM_VIEW);
        TextView messageView = customView.findViewById(R.id.mic_dialog_message);
        Spanned message = (Spanned) messageView.getText();
        ChromeClickableSpan[] spans =
                message.getSpans(0, message.length(), ChromeClickableSpan.class);
        assertEquals("The message should contain a single link.", 1, spans.length);

        spans[0].onClick(messageView);

        verify(mSettingsNavigationMock)
                .startSettings(
                        eq(mActivity), eq(GlicSettings.class), mFragmentArgsCaptor.capture());
        Bundle fragmentArgs = mFragmentArgsCaptor.getValue();
        assertNotNull("Gemini settings should have been opened with arguments.", fragmentArgs);
        assertEquals(
                GlicNavigationUtils.FIELD_MICROPHONE_PERMISSION,
                fragmentArgs.getString(GlicNavigationUtils.EXTRA_HIGHLIGHT_FIELD));

        assertNull(
                "The dialog should be dismissed.", mModalDialogManager.getCurrentDialogForTest());
        verify(mCallbackMock).onResult(false);
    }

    @Test
    public void testShow_Camera() {
        mCoordinator =
                new GlicMicPermissionDialogCoordinator(
                        mActivity, mModalDialogManager, /* forCamera= */ true);
        PropertyModel model = showDialog();

        View customView = model.get(ModalDialogProperties.CUSTOM_VIEW);
        ImageView illustrationView = customView.findViewById(R.id.mic_dialog_illustration);
        assertEquals(
                R.drawable.glic_camera_permission_dialog_illustration,
                shadowOf(illustrationView.getDrawable()).getCreatedFromResId());
        TextView titleView = customView.findViewById(R.id.mic_dialog_title);
        assertEquals(
                mActivity.getString(R.string.glic_camera_permission_dialog_title),
                titleView.getText().toString());
        assertEquals(
                mActivity.getString(R.string.glic_camera_permission_dialog_deny),
                model.get(ModalDialogProperties.NEGATIVE_BUTTON_TEXT));

        TextView messageView = customView.findViewById(R.id.mic_dialog_message);
        Spanned message = (Spanned) messageView.getText();
        assertEquals(
                mActivity
                        .getString(R.string.glic_camera_permission_dialog_message)
                        .replace("<link>", "")
                        .replace("</link>", ""),
                message.toString());
        ChromeClickableSpan[] spans =
                message.getSpans(0, message.length(), ChromeClickableSpan.class);
        assertEquals("The message should contain a single link.", 1, spans.length);
        spans[0].onClick(messageView);

        verify(mSettingsNavigationMock)
                .startSettings(
                        eq(mActivity), eq(GlicSettings.class), mFragmentArgsCaptor.capture());
        assertEquals(
                GlicNavigationUtils.FIELD_CAMERA_PERMISSION,
                mFragmentArgsCaptor
                        .getValue()
                        .getString(GlicNavigationUtils.EXTRA_HIGHLIGHT_FIELD));
        verify(mCallbackMock).onResult(false);
    }

    @Test
    public void testShowCamera_AllowButton_ReturnsTrue() {
        mCoordinator =
                new GlicMicPermissionDialogCoordinator(
                        mActivity, mModalDialogManager, /* forCamera= */ true);
        PropertyModel model = showDialog();

        model.get(ModalDialogProperties.CONTROLLER).onClick(model, ButtonType.POSITIVE);

        verify(mCallbackMock).onResult(true);
        assertNull(mModalDialogManager.getCurrentDialogForTest());
    }

    @Test
    public void testShowCamera_DontAllowButton_ReturnsFalse() {
        mCoordinator =
                new GlicMicPermissionDialogCoordinator(
                        mActivity, mModalDialogManager, /* forCamera= */ true);
        PropertyModel model = showDialog();

        model.get(ModalDialogProperties.CONTROLLER).onClick(model, ButtonType.NEGATIVE);

        verify(mCallbackMock).onResult(false);
        assertNull(mModalDialogManager.getCurrentDialogForTest());
    }

    @Test
    public void testShowCamera_DismissedWithoutButtonClick_ReturnsFalse() {
        mCoordinator =
                new GlicMicPermissionDialogCoordinator(
                        mActivity, mModalDialogManager, /* forCamera= */ true);
        PropertyModel model = showDialog();

        mModalDialogManager.dismissDialog(
                model, DialogDismissalCause.NAVIGATE_BACK_OR_TOUCH_OUTSIDE);

        verify(mCallbackMock).onResult(false);
    }

    @Test
    public void testShowWithDismissalCause_ReportsCause() {
        List<Integer> causes = new ArrayList<>();
        mCoordinator =
                new GlicMicPermissionDialogCoordinator(
                        mActivity, mModalDialogManager, /* forCamera= */ true);
        mCoordinator.showWithDismissalCause(causes::add);
        PropertyModel model = mModalDialogManager.getCurrentDialogForTest();

        model.get(ModalDialogProperties.CONTROLLER).onClick(model, ButtonType.NEGATIVE);

        assertEquals(List.of(DialogDismissalCause.NEGATIVE_BUTTON_CLICKED), causes);
    }
}
