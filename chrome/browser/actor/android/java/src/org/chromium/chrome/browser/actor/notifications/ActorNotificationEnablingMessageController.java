// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor.notifications;

import android.Manifest;
import android.app.Activity;
import android.content.pm.PackageManager;
import android.os.Build;

import org.chromium.base.TimeUtils;
import org.chromium.base.UnownedUserDataKey;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.actor.ActorMetrics;
import org.chromium.chrome.browser.actor.ActorMetrics.ActorNotificationOptInEligibility;
import org.chromium.chrome.browser.actor.ActorTaskId;
import org.chromium.chrome.browser.actor.ActorUtils;
import org.chromium.chrome.browser.actor.ui.R;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.notifications.permissions.NotificationPermissionChangeNotifier;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.browser_ui.notifications.NotificationProxyUtils;
import org.chromium.components.messages.DismissReason;
import org.chromium.components.messages.MessageBannerProperties;
import org.chromium.components.messages.MessageDispatcher;
import org.chromium.components.messages.MessageIdentifier;
import org.chromium.components.messages.PrimaryActionClickBehavior;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.permissions.PermissionPrefs;

import java.util.concurrent.TimeUnit;

/**
 * Prompts eligible users to turn on Actor notifications via the OS permission prompt.
 *
 * <p>Attached to {@link WindowAndroid} so any window-scoped caller (such as {@link
 * ActorNotificationEnablingTaskObserver} or standalone UI entry points) can evaluate eligibility
 * and enqueue the prompt via {@link #maybeShowMessage()}.
 */
@NullMarked
public class ActorNotificationEnablingMessageController implements Destroyable {
    static final int MAX_IMPRESSIONS = 2;
    static final long COOLDOWN_MS = TimeUnit.DAYS.toMillis(7);

    private static final UnownedUserDataKey<ActorNotificationEnablingMessageController> KEY =
            new UnownedUserDataKey<>();

    /** Observer for opt-in message events tied to an Actor task. */
    public interface Observer {
        /**
         * Called when the user grants notification permission from the message enqueued for {@code
         * taskId}.
         */
        void onPermissionGrantedForTask(@ActorTaskId int taskId);
    }

    private final Activity mActivity;
    private final WindowAndroid mWindowAndroid;
    private final MonotonicObservableSupplier<Profile> mProfileSupplier;
    private final MessageDispatcher mMessageDispatcher;
    private final SettableNonNullObservableSupplier<Boolean> mMessageFullyVisibleSupplier =
            ObservableSuppliers.createNonNull(false);

    private @Nullable PropertyModel mActiveMessageModel;
    private @ActorTaskId int mActiveMessageTaskId = ActorTaskId.INVALID_TASK_ID;
    private boolean mHasRecordedImpression;
    private @Nullable Observer mObserver;

    /**
     * Constructs a controller for the Actor notification enabling message.
     *
     * @param activity The host {@link Activity}.
     * @param windowAndroid The {@link WindowAndroid} used to query and request permissions.
     * @param profileSupplier Supplier for the current {@link Profile}.
     * @param messageDispatcher The {@link MessageDispatcher} used to enqueue the banner message.
     */
    public ActorNotificationEnablingMessageController(
            Activity activity,
            WindowAndroid windowAndroid,
            MonotonicObservableSupplier<Profile> profileSupplier,
            MessageDispatcher messageDispatcher) {
        mActivity = activity;
        mWindowAndroid = windowAndroid;
        mProfileSupplier = profileSupplier;
        mMessageDispatcher = messageDispatcher;
    }

    /**
     * Retrieves the {@link ActorNotificationEnablingMessageController} attached to {@code window}.
     */
    public static @Nullable ActorNotificationEnablingMessageController from(
            @Nullable WindowAndroid window) {
        if (window == null) return null;
        return KEY.retrieveDataFromHost(window.getUnownedUserDataHost());
    }

    /** Attaches {@code controller} to {@code window}. */
    public static void attach(
            WindowAndroid window, ActorNotificationEnablingMessageController controller) {
        KEY.attachToHost(window.getUnownedUserDataHost(), controller);
    }

    /**
     * Returns whether the message is fully visible, so UI it would overlap can step aside. Becomes
     * false when the message is hidden again or removed for any reason.
     */
    public NonNullObservableSupplier<Boolean> getMessageFullyVisibleSupplier() {
        return mMessageFullyVisibleSupplier;
    }

    /** Detaches {@code controller} from any {@link WindowAndroid} hosts. */
    public static void detach(ActorNotificationEnablingMessageController controller) {
        KEY.detachFromAllHosts(controller);
    }

    /** Sets the {@link Observer} for task-tied message events, replacing any previous one. */
    public void setObserver(Observer observer) {
        mObserver = observer;
    }

    /** Clears the {@link Observer} if it is {@code observer}, leaving a newer one in place. */
    public void removeObserver(Observer observer) {
        if (mObserver == observer) mObserver = null;
    }

    /**
     * Evaluates eligibility and enqueues the Actor notification enabling message if eligible.
     *
     * @return True if the message was enqueued, false otherwise.
     */
    public boolean maybeShowMessage() {
        return maybeShowMessageForTask(ActorTaskId.INVALID_TASK_ID);
    }

    /**
     * Evaluates eligibility and enqueues the Actor notification enabling message for {@code
     * taskId}.
     *
     * @param taskId The associated {@link ActorTaskId}, or {@link ActorTaskId#INVALID_TASK_ID} if
     *     not tied to a task.
     * @return True if the message was enqueued, false otherwise.
     */
    public boolean maybeShowMessageForTask(@ActorTaskId int taskId) {
        @ActorNotificationOptInEligibility int eligibility = evaluateEligibility();
        ActorMetrics.recordNotificationOptInEligibility(eligibility);
        if (eligibility != ActorNotificationOptInEligibility.ELIGIBLE) {
            return false;
        }

        mHasRecordedImpression = false;
        mActiveMessageTaskId = taskId;
        mActiveMessageModel = buildMessageModel();
        mMessageDispatcher.enqueueWindowScopedMessage(
                mActiveMessageModel, /* highPriority= */ false);
        return true;
    }

    /** Dismisses the active message if it was enqueued for {@code taskId}. */
    public void dismissMessageForTask(@ActorTaskId int taskId) {
        if (taskId != ActorTaskId.INVALID_TASK_ID && mActiveMessageTaskId == taskId) {
            dismissActiveMessage(DismissReason.DISMISSED_BY_FEATURE);
        }
    }

    /** Dismisses the currently active message, if any, with {@code dismissReason}. */
    public void dismissActiveMessage(@DismissReason int dismissReason) {
        if (mActiveMessageModel == null) {
            return;
        }
        PropertyModel model = mActiveMessageModel;
        mActiveMessageModel = null;
        mActiveMessageTaskId = ActorTaskId.INVALID_TASK_ID;
        mMessageFullyVisibleSupplier.set(false);
        mMessageDispatcher.dismissMessage(model, dismissReason);
    }

    @Override
    public void destroy() {
        mObserver = null;
        detach(this);
        dismissActiveMessage(DismissReason.ACTIVITY_DESTROYED);
    }

    private @ActorNotificationOptInEligibility int evaluateEligibility() {
        if (!isContextEligible()) {
            return ActorNotificationOptInEligibility.CONTEXT_INELIGIBLE;
        }
        if (mActiveMessageModel != null) {
            return ActorNotificationOptInEligibility.ALREADY_SHOWING;
        }
        // WindowAndroid#hasPermission checks POST_NOTIFICATIONS without IPC and remains true when
        // only the Actor notification channel is disabled in app settings.
        if (mWindowAndroid.hasPermission(Manifest.permission.POST_NOTIFICATIONS)) {
            return ActorNotificationOptInEligibility.ALREADY_GRANTED;
        }
        if (!mWindowAndroid.canRequestPermission(Manifest.permission.POST_NOTIFICATIONS)) {
            return ActorNotificationOptInEligibility.CANNOT_REQUEST_PERMISSION;
        }
        // Evaluated before impression-cap and cooldown checks so enabled users do not stop
        // activating the Finch study on later sessions while control users keep activating.
        if (!ChromeFeatureList.sActorNotificationOptInMessage.isEnabled()) {
            return ActorNotificationOptInEligibility.FEATURE_DISABLED;
        }

        SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();
        int impressionCount =
                prefs.readInt(
                        ChromePreferenceKeys.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_IMPRESSION_COUNT, 0);
        if (impressionCount >= MAX_IMPRESSIONS) {
            return ActorNotificationOptInEligibility.IMPRESSION_CAP_REACHED;
        }

        long nowMs = TimeUtils.currentTimeMillis();
        long lastShownMs =
                prefs.readLong(
                        ChromePreferenceKeys.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_LAST_SHOWN_TIME_MS,
                        0);
        if (lastShownMs > 0 && nowMs - lastShownMs < COOLDOWN_MS) {
            return ActorNotificationOptInEligibility.COOLDOWN_ACTIVE;
        }

        long lastStartupPromptMs = getLastStartupPromptTimestampMs(prefs);
        if (lastStartupPromptMs > 0 && nowMs - lastStartupPromptMs < COOLDOWN_MS) {
            return ActorNotificationOptInEligibility.STARTUP_PROMPT_COOLDOWN;
        }

        return ActorNotificationOptInEligibility.ELIGIBLE;
    }

    private static long getLastStartupPromptTimestampMs(SharedPreferencesManager prefs) {
        long rationaleMs =
                prefs.readLong(
                        ChromePreferenceKeys.NOTIFICATION_PERMISSION_RATIONALE_TIMESTAMP_KEY, 0);
        long androidRequestMs = PermissionPrefs.getAndroidNotificationPermissionRequestTimestamp();
        return Math.max(rationaleMs, androidRequestMs);
    }

    private boolean isContextEligible() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU) {
            return false;
        }
        if (mActivity.isFinishing() || mActivity.isDestroyed() || mWindowAndroid.isDestroyed()) {
            return false;
        }
        Profile profile = mProfileSupplier.get();
        if (profile == null || profile.isOffTheRecord()) {
            return false;
        }
        return GlicEnabling.isEnabledForProfile(profile)
                && ActorUtils.isBackgroundActuationFeatureEnabled();
    }

    private PropertyModel buildMessageModel() {
        PropertyModel model =
                new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                        .with(
                                MessageBannerProperties.MESSAGE_IDENTIFIER,
                                MessageIdentifier.ACTOR_NOTIFICATION_OPT_IN)
                        .with(
                                MessageBannerProperties.TITLE,
                                mActivity.getString(R.string.actor_notification_prompt_toast_title))
                        .with(
                                MessageBannerProperties.DESCRIPTION,
                                mActivity.getString(R.string.actor_notification_prompt_toast_body))
                        .with(
                                MessageBannerProperties.PRIMARY_BUTTON_TEXT,
                                mActivity.getString(
                                        R.string.actor_notification_prompt_toast_manage_button))
                        .with(
                                MessageBannerProperties.ICON_RESOURCE_ID,
                                R.drawable.ic_spark_blue_24dp)
                        .with(MessageBannerProperties.ON_PRIMARY_ACTION, this::onPrimaryAction)
                        .build();
        model.set(
                MessageBannerProperties.ON_FULLY_VISIBLE,
                (visible) -> onFullyVisible(model, visible));
        model.set(MessageBannerProperties.ON_DISMISSED, (dismissReason) -> onDismissed(model));
        return model;
    }

    private void onFullyVisible(PropertyModel model, boolean visible) {
        if (mActiveMessageModel != model) return;
        mMessageFullyVisibleSupplier.set(visible);
        if (!visible || mHasRecordedImpression) return;
        mHasRecordedImpression = true;
        SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();
        prefs.incrementInt(ChromePreferenceKeys.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_IMPRESSION_COUNT);
        prefs.writeLong(
                ChromePreferenceKeys.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_LAST_SHOWN_TIME_MS,
                TimeUtils.currentTimeMillis());
    }

    private @PrimaryActionClickBehavior int onPrimaryAction() {
        if (!mWindowAndroid.isDestroyed()) {
            // NOTIFICATION_PERMISSION_REQUEST_COUNT is intentionally not incremented because it
            // tracks Chrome's startup promo budget; Actor tracks its own impression count.
            // The message is dismissed before the prompt returns, so its task is captured here.
            @ActorTaskId int taskId = mActiveMessageTaskId;
            mWindowAndroid.requestPermissions(
                    new String[] {Manifest.permission.POST_NOTIFICATIONS},
                    (permissions, grantResults) ->
                            onPermissionRequestResult(taskId, permissions, grantResults));
        }
        return PrimaryActionClickBehavior.DISMISS_IMMEDIATELY;
    }

    private void onDismissed(PropertyModel model) {
        if (mActiveMessageModel == model) {
            mActiveMessageModel = null;
            mActiveMessageTaskId = ActorTaskId.INVALID_TASK_ID;
            mMessageFullyVisibleSupplier.set(false);
        }
    }

    private void onPermissionRequestResult(
            @ActorTaskId int taskId, String[] permissions, int[] grantResults) {
        if (permissions.length != 1
                || grantResults.length != 1
                || !Manifest.permission.POST_NOTIFICATIONS.equals(permissions[0])) {
            return;
        }
        boolean isGranted = grantResults[0] == PackageManager.PERMISSION_GRANTED;
        // Refresh the cached notification status and notify Chrome observers immediately so
        // in-session background actuation sees the grant without requiring an app restart.
        NotificationProxyUtils.setNotificationEnabled(isGranted);
        NotificationPermissionChangeNotifier.notifyAppNotificationPermissionChanged(isGranted);
        ActorMetrics.recordNotificationOptInPermissionPromptResult(isGranted);
        if (isGranted && taskId != ActorTaskId.INVALID_TASK_ID && mObserver != null) {
            mObserver.onPermissionGrantedForTask(taskId);
        }
    }
}
