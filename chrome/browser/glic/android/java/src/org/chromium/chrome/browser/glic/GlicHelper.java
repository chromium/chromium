// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.glic;

import android.Manifest;
import android.app.Activity;
import android.content.Context;
import android.content.pm.PackageManager;

import androidx.annotation.IntDef;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ApplicationStatus.ActivityStateListener;
import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.ServiceImpl;
import org.chromium.chrome.browser.activity.GlicTaskSnackbarDelegate;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.ActorUtils;
import org.chromium.chrome.browser.glic.settings.GlicNavigationUtils;
import org.chromium.chrome.browser.glic.settings.GlicSettingsPage;
import org.chromium.chrome.browser.glic.ui.GlicMicPermissionDialogCoordinator;
import org.chromium.chrome.browser.glic.ui.GlicUiUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarButtonVariant;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarFeatures;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarPrefs;
import org.chromium.chrome.browser.ui.bottombar.BottomBarConfigUtils;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager.SnackbarController;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager.SnackbarManageable;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.WeakHashMap;

/** Utility class for Glic-related UI actions. */
@JNINamespace("glic")
@NullMarked
public class GlicHelper {
    @IntDef({Caller.SETTINGS_ACTIVITY, Caller.SNACKBAR_ACTIVITY, Caller.NEW_TAB_PAGE})
    @Retention(RetentionPolicy.SOURCE)
    public @interface Caller {
        int SETTINGS_ACTIVITY = 0;
        int SNACKBAR_ACTIVITY = 1;
        int NEW_TAB_PAGE = 2;
    }

    private static final WeakHashMap<SnackbarManageable, Boolean> sShownSnackbars =
            new WeakHashMap<>();

    /** ServiceLoader implementation for {@link GlicTaskSnackbarDelegate}. */
    @ServiceImpl(GlicTaskSnackbarDelegate.class)
    public static final class TaskSnackbarDelegateImpl implements GlicTaskSnackbarDelegate {
        @Override
        public void maybeShowForSnackbarActivity(
                SnackbarManageable snackbarManageable, Profile profile, Context context) {
            maybeShowGlicTaskInProgressSnackbar(
                    snackbarManageable, profile, context, Caller.SNACKBAR_ACTIVITY);
        }
    }

    /**
     * Returns whether this device can run a Glic task in the background, i.e. {@link
     * ActorUtils#isBackgroundActuationEnabled()}. That also requires Actor notifications while the
     * require-notifications feature param is set, which is the default.
     */
    @CalledByNative
    static boolean canActuateInBackground() {
        return ActorUtils.isBackgroundActuationEnabled();
    }

    /**
     * Shows a snackbar indicating the microphone is disabled, with a settings action button.
     *
     * @param windowAndroid The window hosting the activity.
     */
    @CalledByNative
    static void showMicDisabledSnackbar(WindowAndroid windowAndroid) {
        if (windowAndroid.hasPermission(Manifest.permission.RECORD_AUDIO)) {
            return;
        }
        Activity activity = getLiveActivity(windowAndroid);
        SnackbarManager snackbarManager = getSnackbarManager(activity);
        if (activity == null || snackbarManager == null) {
            return;
        }

        SnackbarController controller =
                new SnackbarController() {
                    @Override
                    public void onAction(@Nullable Object actionData) {
                        RecordUserAction.record(
                                "Glic.Interaction.MicDisabledSnackbar.SettingsClicked");
                        GlicUiUtils.openAppDetailsSettings(ContextUtils.getApplicationContext());
                    }

                    @Override
                    public void onDismissNoAction(@Nullable Object actionData) {}
                };
        snackbarManager.showSnackbar(
                Snackbar.make(
                                activity.getString(R.string.glic_mic_disabled_snackbar),
                                controller,
                                Snackbar.TYPE_ACTION,
                                Snackbar.UMA_GLIC_MIC_DISABLED)
                        .setAction(activity.getString(R.string.settings), null));
    }

    /**
     * Shows a snackbar indicating camera access for Gemini is off, with a "Manage" action button.
     *
     * @param windowAndroid The window hosting the activity.
     * @param openGlicSettings Whether the action opens Gemini settings at the camera toggle (the
     *     user declined Chrome's camera dialog) rather than Chrome's Android app settings (Android
     *     won't prompt for the camera permission anymore).
     */
    @CalledByNative
    static void showCameraDisabledSnackbar(WindowAndroid windowAndroid, boolean openGlicSettings) {
        Activity activity = getLiveActivity(windowAndroid);
        SnackbarManager snackbarManager = getSnackbarManager(activity);
        if (activity == null || snackbarManager == null) {
            return;
        }

        SnackbarController controller =
                new SnackbarController() {
                    @Override
                    public void onAction(@Nullable Object actionData) {
                        RecordUserAction.record(
                                "Glic.Interaction.CameraDisabledSnackbar.SettingsClicked");
                        if (openGlicSettings) {
                            GlicNavigationUtils.showGlicSettings(
                                    activity,
                                    GlicSettingsPage.MAIN,
                                    GlicNavigationUtils.FIELD_CAMERA_PERMISSION);
                        } else {
                            GlicUiUtils.openAppDetailsSettings(
                                    ContextUtils.getApplicationContext());
                        }
                    }

                    @Override
                    public void onDismissNoAction(@Nullable Object actionData) {}
                };
        snackbarManager.showSnackbar(
                Snackbar.make(
                                activity.getString(
                                        openGlicSettings
                                                ? R.string.glic_camera_disabled_snackbar
                                                // Say which setting to change, since Manage
                                                // opens Android settings, not Gemini's.
                                                : R.string.page_info_android_ar_camera_blocked),
                                controller,
                                Snackbar.TYPE_ACTION,
                                Snackbar.UMA_GLIC_CAMERA_DISABLED)
                        .setAction(
                                activity.getString(R.string.glic_camera_disabled_snackbar_action),
                                null));
    }

    /**
     * Shows a Chrome-owned modal dialog asking the user for microphone permission for Gemini.
     *
     * <p>This is a pre-prompt shown before the Android OS permission dialog so that the user
     * understands why Gemini needs the microphone.
     *
     * @param windowAndroid The window hosting the activity.
     * @param callback Invoked exactly once with true if the user taps "Allow", or false if the
     *     dialog is rejected or dismissed for any other reason. The dialog can outlive the object
     *     that requested it, so the native callback must be bound to a weak pointer (see
     *     glic_helper_android.h).
     */
    @CalledByNative
    static void showMicPermissionDialog(
            WindowAndroid windowAndroid,
            @JniType("base::OnceCallback<void(bool)>&&") Callback<Boolean> callback) {
        Activity activity = getLiveActivity(windowAndroid);
        ModalDialogManager modalDialogManager = windowAndroid.getModalDialogManager();
        if (activity == null || modalDialogManager == null) {
            callback.onResult(false);
            return;
        }

        new GlicMicPermissionDialogCoordinator(activity, modalDialogManager).show(callback);
    }

    /**
     * Shows a Chrome-owned modal dialog asking the user for camera permission for Gemini.
     *
     * <p>This is a pre-prompt shown before the Android OS permission dialog so that the user
     * understands why Gemini needs the camera.
     *
     * @param windowAndroid The window hosting the activity.
     * @param callback Invoked exactly once with a {@link CameraDialogResult}: ALLOWED for "Allow",
     *     DECLINED for "Don't allow", or DISMISSED if the dialog couldn't be shown or was closed
     *     any other way.
     */
    @CalledByNative
    static void showCameraPermissionDialog(
            WindowAndroid windowAndroid,
            @JniType("base::OnceCallback<void(int32_t)>&&") Callback<Integer> callback) {
        Activity activity = getLiveActivity(windowAndroid);
        ModalDialogManager modalDialogManager = windowAndroid.getModalDialogManager();
        if (activity == null || modalDialogManager == null) {
            callback.onResult(CameraDialogResult.DISMISSED);
            return;
        }

        new GlicMicPermissionDialogCoordinator(activity, modalDialogManager, /* forCamera= */ true)
                .showWithDismissalCause(
                        dismissalCause -> {
                            if (dismissalCause == DialogDismissalCause.POSITIVE_BUTTON_CLICKED) {
                                callback.onResult(CameraDialogResult.ALLOWED);
                            } else if (dismissalCause
                                    == DialogDismissalCause.NEGATIVE_BUTTON_CLICKED) {
                                callback.onResult(CameraDialogResult.DECLINED);
                            } else {
                                callback.onResult(CameraDialogResult.DISMISSED);
                            }
                        });
    }

    /**
     * Requests the Android RECORD_AUDIO permission. Android shows its prompt, or denies right away
     * if it won't show it anymore.
     *
     * @param windowAndroid The window hosting the activity.
     * @param callback Run with whether the permission is granted.
     */
    @CalledByNative
    static void requestMicOsPermission(
            WindowAndroid windowAndroid,
            @JniType("base::OnceCallback<void(bool)>&&") Callback<Boolean> callback) {
        requestOsPermission(windowAndroid, Manifest.permission.RECORD_AUDIO, callback);
    }

    /**
     * Requests the Android CAMERA permission. Android shows its prompt, or denies right away if it
     * won't show it anymore.
     *
     * @param windowAndroid The window hosting the activity.
     * @param callback Run with whether the permission is granted.
     */
    @CalledByNative
    static void requestCameraOsPermission(
            WindowAndroid windowAndroid,
            @JniType("base::OnceCallback<void(bool)>&&") Callback<Boolean> callback) {
        requestOsPermission(windowAndroid, Manifest.permission.CAMERA, callback);
    }

    private static void requestOsPermission(
            WindowAndroid windowAndroid, String permission, Callback<Boolean> callback) {
        if (windowAndroid.hasPermission(permission)) {
            callback.onResult(true);
            return;
        }
        Activity activity = getLiveActivity(windowAndroid);
        if (activity == null) {
            callback.onResult(false);
            return;
        }
        OsPermissionRequest request = new OsPermissionRequest(activity, callback);
        windowAndroid.requestPermissions(
                new String[] {permission},
                (permissions, grantResults) ->
                        request.finish(
                                grantResults.length > 0
                                        && grantResults[0] == PackageManager.PERMISSION_GRANTED));
    }

    /**
     * Runs the callback for an OS permission request once. Android never answers the request if the
     * activity is destroyed while its prompt is up, so that counts as denied.
     */
    private static class OsPermissionRequest implements ActivityStateListener {
        private @Nullable Callback<Boolean> mCallback;

        OsPermissionRequest(Activity activity, Callback<Boolean> callback) {
            mCallback = callback;
            ApplicationStatus.registerStateListenerForActivity(this, activity);
        }

        @Override
        public void onActivityStateChange(Activity activity, @ActivityState int newState) {
            if (newState == ActivityState.DESTROYED) finish(false);
        }

        void finish(boolean granted) {
            Callback<Boolean> callback = mCallback;
            if (callback == null) return;
            mCallback = null;
            ApplicationStatus.unregisterActivityStateListener(this);
            callback.onResult(granted);
        }
    }

    /**
     * Shows a snackbar indicating Glic is not available in Incognito mode.
     *
     * @param activity The Android activity.
     */
    public static void showNotAvailableInIncognitoSnackbar(Activity activity) {
        SnackbarManager snackbarManager = getSnackbarManager(activity);
        if (snackbarManager == null) return;
        snackbarManager.showSnackbar(
                Snackbar.make(
                        activity.getString(R.string.glic_incognito_not_available),
                        null,
                        Snackbar.TYPE_NOTIFICATION,
                        Snackbar.UMA_GLIC));
    }

    /**
     * Shows a snackbar indicating Glic is unavailable.
     *
     * @param activity The Android activity.
     */
    public static void showUnavailableSnackbar(Activity activity) {
        SnackbarManager snackbarManager = getSnackbarManager(activity);
        if (snackbarManager == null) return;
        snackbarManager.showSnackbar(
                Snackbar.make(
                        activity.getString(R.string.signin_generic_error_dialog_description),
                        null,
                        Snackbar.TYPE_NOTIFICATION,
                        Snackbar.UMA_GLIC));
    }

    /**
     * Shows a snackbar indicating the Glic button was unpinned, with an undo action button.
     *
     * @param activity The Android {@link Activity}.
     * @param profile The current {@link Profile}.
     */
    public static void showUnpinnedSnackbar(Activity activity, Profile profile) {
        SnackbarManager snackbarManager = getSnackbarManager(activity);
        if (snackbarManager == null) return;
        showUnpinnedSnackbar(snackbarManager, activity, profile);
    }

    /** Returns the activity of {@code windowAndroid}, or null if it is gone or shutting down. */
    private static @Nullable Activity getLiveActivity(WindowAndroid windowAndroid) {
        Activity activity = windowAndroid.getActivity().get();
        if (activity == null || activity.isFinishing() || activity.isDestroyed()) return null;
        return activity;
    }

    /** Returns the {@link SnackbarManager} of {@code activity}, or null if it doesn't have one. */
    private static @Nullable SnackbarManager getSnackbarManager(@Nullable Activity activity) {
        if (!(activity instanceof SnackbarManageable snackbarManageable)) return null;
        return snackbarManageable.getSnackbarManager();
    }

    /**
     * Shows a snackbar indicating the Glic button was unpinned, with an undo action button.
     *
     * @param snackbarManager The {@link SnackbarManager} used to show the snackbar.
     * @param context The Android {@link Context}.
     * @param profile The current {@link Profile}.
     */
    public static void showUnpinnedSnackbar(
            SnackbarManager snackbarManager, Context context, Profile profile) {
        SnackbarController controller =
                new SnackbarController() {
                    @Override
                    public void onAction(@Nullable Object actionData) {
                        RecordUserAction.record("Glic.Interaction.TabStripButton.UndoUnpin");
                        GlicUtils.setButtonPinnedToTabStrip(profile, true);
                    }

                    @Override
                    public void onDismissNoAction(@Nullable Object actionData) {}
                };
        snackbarManager.showSnackbar(
                Snackbar.make(
                                context.getString(R.string.glic_button_unpinned),
                                controller,
                                Snackbar.TYPE_ACTION,
                                Snackbar.UMA_GLIC_UNPIN_UNDO)
                        .setAction(context.getString(R.string.undo), null));
    }

    /**
     * Shows a snackbar if there are any active Glic tasks for the given profile.
     *
     * @param snackbarManageable The activity or component that can manage snackbars.
     * @param profile The current profile.
     * @param context The Android context.
     * @param caller The caller context invoking this method.
     */
    public static void maybeShowGlicTaskInProgressSnackbar(
            SnackbarManageable snackbarManageable,
            Profile profile,
            Context context,
            @Caller int caller) {
        boolean limitFrequency = caller != Caller.NEW_TAB_PAGE;
        if (limitFrequency && sShownSnackbars.containsKey(snackbarManageable)) {
            return;
        }

        if (maybeShowGlicTaskInProgressSnackbarInternal(snackbarManageable, profile, context)) {
            if (limitFrequency) {
                sShownSnackbars.put(snackbarManageable, true);
            }
        }
    }

    private static boolean maybeShowGlicTaskInProgressSnackbarInternal(
            SnackbarManageable snackbarManageable, Profile profile, Context context) {
        if (profile.isOffTheRecord()) return false;

        ActorKeyedService actorService = ActorKeyedServiceFactory.getForProfile(profile);
        if (actorService != null && actorService.getActiveTasksCount() > 0) {
            snackbarManageable
                    .getSnackbarManager()
                    .showSnackbar(
                            Snackbar.make(
                                    context.getString(R.string.glic_actor_task_in_progress),
                                    null,
                                    Snackbar.TYPE_NOTIFICATION,
                                    Snackbar.UMA_UNKNOWN));
            return true;
        }
        return false;
    }

    /**
     * Returns whether the given {@link WindowAndroid} is backed by a visible, non-finishing,
     * non-Picture-in-Picture {@link Activity}.
     */
    @CalledByNative
    static boolean isWindowVisible(
            @JniType("ui::WindowAndroid*") @Nullable WindowAndroid windowAndroid) {
        if (windowAndroid == null || windowAndroid.getActivity() == null) {
            return false;
        }
        Activity activity = getLiveActivity(windowAndroid);
        if (activity == null || activity.isInPictureInPictureMode()) {
            return false;
        }
        @ActivityState int state = windowAndroid.getActivityState();
        return state == ActivityState.STARTED
                || state == ActivityState.RESUMED
                || state == ActivityState.PAUSED;
    }

    /**
     * Returns a {@link Context} for evaluating the active display's form factor at UMA log time.
     * Prefers the last tracked focused {@link Activity} (retained across backgrounding until
     * destroyed) so foldables and external displays reflect the active display configuration, and
     * falls back to the application context when no {@link Activity} is alive.
     */
    private static Context getContextForFormFactor() {
        Context context = ApplicationStatus.getLastTrackedFocusedActivity();
        return context != null ? context : ContextUtils.getApplicationContext();
    }

    /**
     * Returns the active Android Glic UI entry point for an eligible, post-FRE {@code profile}.
     * Precedence matches Glic settings UI: bottom bar, side-panel tabstrip, adaptive toolbar
     * shortcut, then three-dot menu fallback.
     */
    @CalledByNative
    static @AndroidEntryPoint int getAndroidEntryPoint(@JniType("Profile*") Profile profile) {
        Context context = getContextForFormFactor();
        if (BottomBarConfigUtils.isBottomBarEnabled(context, profile)) {
            return BottomBarConfigUtils.isGlicButtonEnabled(profile)
                    ? AndroidEntryPoint.BOTTOM_BAR
                    : AndroidEntryPoint.THREE_DOT_ONLY;
        }
        if (GlicUtils.isSidePanelFormFactor(context)) {
            return GlicUtils.isButtonPinnedToTabStrip(profile)
                    ? AndroidEntryPoint.TABSTRIP
                    : AndroidEntryPoint.THREE_DOT_ONLY;
        }
        if (AdaptiveToolbarPrefs.isCustomizationPreferenceEnabled(profile)
                && AdaptiveToolbarPrefs.getCustomizationSetting(profile)
                        == AdaptiveToolbarButtonVariant.GLIC
                && AdaptiveToolbarFeatures.isGlicEnabledForAdaptiveToolbar(context, profile)) {
            return AndroidEntryPoint.ADAPTIVE_TOOLBAR;
        }
        return AndroidEntryPoint.THREE_DOT_ONLY;
    }
}
