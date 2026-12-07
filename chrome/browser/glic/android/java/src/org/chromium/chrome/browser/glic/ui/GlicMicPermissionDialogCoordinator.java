// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.glic.ui;

import android.app.Activity;
import android.text.method.LinkMovementMethod;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.ImageView;
import android.widget.TextView;

import org.chromium.base.Callback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.glic.R;
import org.chromium.chrome.browser.glic.settings.GlicNavigationUtils;
import org.chromium.chrome.browser.glic.settings.GlicSettingsPage;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modaldialog.ModalDialogProperties.ButtonStyles;
import org.chromium.ui.modaldialog.SimpleModalDialogController;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.text.ChromeClickableSpan;
import org.chromium.ui.text.SpanApplier;
import org.chromium.ui.text.SpanApplier.SpanInfo;

/**
 * Shows a Chrome-owned modal dialog asking the user for microphone or camera permission for Gemini.
 *
 * <p>This is a pre-prompt shown before the Android OS permission dialog so that the user
 * understands why Gemini needs the microphone or camera. The body text contains a link to the
 * Gemini settings screen, where the permission can also be managed.
 */
// TODO(crbug.com/562991378): Rename to GlicPermissionDialogCoordinator now that it also handles
// the camera.
@NullMarked
public class GlicMicPermissionDialogCoordinator {
    private final Activity mActivity;
    private final ModalDialogManager mModalDialogManager;
    private final boolean mForCamera;

    /**
     * Creates a coordinator for the microphone dialog.
     *
     * @param activity The activity used to inflate the dialog's custom view.
     * @param modalDialogManager The manager the dialog is shown with.
     */
    public GlicMicPermissionDialogCoordinator(
            Activity activity, ModalDialogManager modalDialogManager) {
        this(activity, modalDialogManager, /* forCamera= */ false);
    }

    /**
     * @param activity The activity used to inflate the dialog's custom view.
     * @param modalDialogManager The manager the dialog is shown with.
     * @param forCamera Whether to ask for the camera instead of the microphone.
     */
    public GlicMicPermissionDialogCoordinator(
            Activity activity, ModalDialogManager modalDialogManager, boolean forCamera) {
        mActivity = activity;
        mModalDialogManager = modalDialogManager;
        mForCamera = forCamera;
    }

    /**
     * Shows the dialog.
     *
     * @param callback Invoked exactly once with true if the user taps "Allow", or false if the
     *     dialog is rejected or dismissed for any other reason. Note that this may run after the
     *     caller's owner has gone away (e.g. the dialog is dismissed while the activity is being
     *     destroyed), so callers must not assume their dependencies are still alive.
     */
    public void show(Callback<Boolean> callback) {
        showWithDismissalCause(
                dismissalCause ->
                        callback.onResult(
                                dismissalCause == DialogDismissalCause.POSITIVE_BUTTON_CLICKED));
    }

    /**
     * Shows the dialog.
     *
     * @param callback Invoked exactly once, on dismissal, with the {@link DialogDismissalCause}.
     *     The same caveats as {@link #show(Callback)} apply.
     */
    public void showWithDismissalCause(Callback<Integer> callback) {
        // SimpleModalDialogController dismisses the dialog on button clicks and guarantees the
        // action callback runs exactly once, on dismissal.
        SimpleModalDialogController controller =
                new SimpleModalDialogController(mModalDialogManager, callback);

        View customView =
                LayoutInflater.from(mActivity)
                        .inflate(R.layout.glic_mic_permission_dialog, /* root= */ null);
        if (mForCamera) {
            ImageView illustrationView = customView.findViewById(R.id.mic_dialog_illustration);
            illustrationView.setImageResource(
                    R.drawable.glic_camera_permission_dialog_illustration);
            TextView titleView = customView.findViewById(R.id.mic_dialog_title);
            titleView.setText(R.string.glic_camera_permission_dialog_title);
        }

        PropertyModel dialogModel =
                new PropertyModel.Builder(ModalDialogProperties.ALL_KEYS)
                        .with(ModalDialogProperties.CONTROLLER, controller)
                        .with(ModalDialogProperties.CUSTOM_VIEW, customView)
                        .with(
                                ModalDialogProperties.BUTTON_STYLES,
                                ButtonStyles.PRIMARY_FILLED_NEGATIVE_OUTLINE)
                        .with(ModalDialogProperties.CANCEL_ON_TOUCH_OUTSIDE, true)
                        .with(ModalDialogProperties.WRAP_CUSTOM_VIEW_IN_SCROLLABLE, true)
                        .with(
                                ModalDialogProperties.POSITIVE_BUTTON_TEXT,
                                mActivity.getString(R.string.glic_mic_permission_dialog_allow))
                        .with(
                                ModalDialogProperties.NEGATIVE_BUTTON_TEXT,
                                mActivity.getString(
                                        mForCamera
                                                ? R.string.glic_camera_permission_dialog_deny
                                                : R.string.no_thanks))
                        .build();

        // Linkifies "settings" in the body text. This happens after the model is built so that the
        // span can dismiss the dialog it belongs to.
        ChromeClickableSpan settingsSpan =
                new ChromeClickableSpan(
                        mActivity,
                        v -> {
                            GlicNavigationUtils.showGlicSettings(
                                    mActivity,
                                    GlicSettingsPage.MAIN,
                                    mForCamera
                                            ? GlicNavigationUtils.FIELD_CAMERA_PERMISSION
                                            : GlicNavigationUtils.FIELD_MICROPHONE_PERMISSION);
                            mModalDialogManager.dismissDialog(
                                    dialogModel, DialogDismissalCause.ACTION_ON_CONTENT);
                        });
        TextView messageView = customView.findViewById(R.id.mic_dialog_message);
        messageView.setText(
                SpanApplier.applySpans(
                        mActivity.getString(
                                mForCamera
                                        ? R.string.glic_camera_permission_dialog_message
                                        : R.string.glic_mic_permission_dialog_message),
                        new SpanInfo("<link>", "</link>", settingsSpan)));
        messageView.setMovementMethod(LinkMovementMethod.getInstance());

        mModalDialogManager.showDialog(dialogModel, ModalDialogType.APP);
    }
}
