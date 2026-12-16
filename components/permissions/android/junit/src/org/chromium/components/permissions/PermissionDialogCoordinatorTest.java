// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.permissions;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.components.content_settings.ContentSetting;
import org.chromium.components.content_settings.ContentSettingsType;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogManagerObserver;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.widget.ButtonCompat;

import java.lang.ref.WeakReference;
import java.util.Collections;

/** Robolectric unit tests for {@link PermissionDialogCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class PermissionDialogCoordinatorTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private PermissionDialogCoordinator.Delegate mCoordinatorDelegate;
    @Mock private PermissionDialogDelegate mDialogDelegate;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private ModalDialogManager mModalDialogManager;

    private PermissionDialogCoordinator mCoordinator;

    @Before
    public void setUp() {
        when(mDialogDelegate.getWindow()).thenReturn(mWindowAndroid);
        mCoordinator = new PermissionDialogCoordinator(mCoordinatorDelegate);
    }

    @Test
    public void testDismissFromNative_whenModalDialogManagerNull() {
        when(mWindowAndroid.getModalDialogManager()).thenReturn(null);
        doAnswer(
                        invocation -> {
                            mCoordinator.dismissFromNative();
                            return null;
                        })
                .when(mDialogDelegate)
                .onDismiss(DismissalType.AUTODISMISS_NO_DIALOG_MANAGER);

        assertFalse(mCoordinator.showDialog(mDialogDelegate));
        verify(mCoordinatorDelegate).onPermissionDialogResult(ContentSetting.DEFAULT);
        verify(mCoordinatorDelegate).onPermissionDialogEnded();
    }

    @Test
    @DisableFeatures({
        PermissionsAndroidFeatureList.ANDROID_CANCEL_PERMISSION_PROMPT_ON_TOUCH_OUTSIDE,
        PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION
    })
    public void testFontFeatureSettingsPreserved() {
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        activity.setTheme(R.style.Theme_BrowserUI_DayNight);

        // Configure a one-time vertical-button prompt so PermissionDialogCoordinator inflates the
        // vertical-buttons custom view and exercises the button_group observer path.
        String messageText = "example.test wants to use your microphone";
        String negativeButtonText = "Don't allow";
        when(mWindowAndroid.getModalDialogManager()).thenReturn(mModalDialogManager);
        when(mWindowAndroid.getContext()).thenReturn(new WeakReference<>(activity));
        when(mDialogDelegate.getEmbeddedPromptVariant())
                .thenReturn(EmbeddedPromptVariant.UNINITIALIZED);
        when(mDialogDelegate.isEmbeddedPromptVariant()).thenReturn(false);
        when(mDialogDelegate.canShowEphemeralOption()).thenReturn(true);
        when(mDialogDelegate.getMessageText()).thenReturn(messageText);
        when(mDialogDelegate.getBoldedRanges()).thenReturn(Collections.emptyList());
        when(mDialogDelegate.getDrawableId()).thenReturn(R.drawable.gm_filled_mic_24);
        when(mDialogDelegate.getPositiveButtonText()).thenReturn("Allow while visiting");
        when(mDialogDelegate.getPositiveEphemeralButtonText()).thenReturn("Allow this time");
        when(mDialogDelegate.getNegativeButtonText()).thenReturn(negativeButtonText);
        when(mDialogDelegate.getContentSettingsTypes())
                .thenReturn(new int[] {ContentSettingsType.MEDIASTREAM_MIC});

        assertTrue(mCoordinator.showDialog(mDialogDelegate));

        ArgumentCaptor<ModalDialogManagerObserver> observerCaptor =
                ArgumentCaptor.forClass(ModalDialogManagerObserver.class);
        verify(mModalDialogManager).addObserver(observerCaptor.capture());

        ArgumentCaptor<PropertyModel> modelCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mModalDialogManager)
                .showDialog(modelCaptor.capture(), eq(ModalDialogManager.ModalDialogType.TAB));

        View customView = modelCaptor.getValue().get(ModalDialogProperties.CUSTOM_VIEW);
        assertNotNull(customView);

        // Confirm the theme's default setting disables both standard ligatures and contextual
        // alternates, and that the inflated prompt text inherits it before the dialog is shown.
        String expectedSettings = activity.getString(R.string.default_font_feature_settings);
        assertNotNull(expectedSettings);
        assertTrue(expectedSettings.contains("\"liga\" 0"));
        assertTrue(expectedSettings.contains("\"calt\" 0"));

        TextView messageTextView = customView.findViewById(R.id.text);
        assertNotNull(messageTextView);
        assertEquals(messageText, messageTextView.getText().toString());
        assertEquals(expectedSettings, messageTextView.getFontFeatureSettings());

        // Assemble a dialog view with an un-laid-out negative button inside R.id.button_group so
        // PermissionModalDialogManagerObserver#onDialogShown() passes its early-return guards and
        // attaches its OnGlobalLayoutListener.
        LinearLayout dialogView = new LinearLayout(activity);
        dialogView.addView(customView);
        LinearLayout buttonGroup = new LinearLayout(activity);
        buttonGroup.setId(R.id.button_group);
        ButtonCompat negativeButton =
                new ButtonCompat(activity, R.style.FilledButton_Tonal_ThemeOverlay_BottomButton);
        negativeButton.setText(negativeButtonText);
        buttonGroup.addView(negativeButton);
        dialogView.addView(buttonGroup);

        assertEquals(expectedSettings, negativeButton.getFontFeatureSettings());
        assertFalse(negativeButton.isLaidOut());

        // Font feature settings must remain intact immediately after onDialogShown() and after the
        // deferred global layout callback runs.
        observerCaptor.getValue().onDialogShown(dialogView);
        assertEquals(expectedSettings, messageTextView.getFontFeatureSettings());
        assertEquals(expectedSettings, negativeButton.getFontFeatureSettings());

        negativeButton.getViewTreeObserver().dispatchOnGlobalLayout();
        assertEquals(expectedSettings, messageTextView.getFontFeatureSettings());
        assertEquals(expectedSettings, negativeButton.getFontFeatureSettings());

        mCoordinator.destroy();
    }
}
