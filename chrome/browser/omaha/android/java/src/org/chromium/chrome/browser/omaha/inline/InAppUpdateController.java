// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omaha.inline;

import android.app.Activity;
import android.content.Context;
import android.content.IntentSender;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import com.google.android.gms.tasks.OnFailureListener;
import com.google.android.gms.tasks.OnSuccessListener;
import com.google.android.gms.tasks.Task;
import com.google.android.play.core.appupdate.AppUpdateInfo;
import com.google.android.play.core.appupdate.AppUpdateManager;
import com.google.android.play.core.appupdate.AppUpdateManagerFactory;
import com.google.android.play.core.appupdate.AppUpdateOptions;
import com.google.android.play.core.install.InstallStateUpdatedListener;
import com.google.android.play.core.install.model.ActivityResult;
import com.google.android.play.core.install.model.AppUpdateType;
import com.google.android.play.core.install.model.InstallStatus;
import com.google.android.play.core.install.model.UpdateAvailability;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.CommandLine;
import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TimeUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.omaha.inline.InAppUpdatePolicy.DiscoveryMode;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.messages.MessageDispatcher;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.concurrent.TimeUnit;
import java.util.function.Supplier;

/**
 * Controller orchestrating Google Play In-App Updates (Play Core) for Chrome on Android.
 *
 * <p>Chrome integrates the Google Play Core In-App Updates SDK ({@code
 * com.google.android.play:app-update}) using strictly the non-blocking Flexible update flow ({@link
 * AppUpdateType#FLEXIBLE}) to mitigate the mobile patch gap caused by background auto-update gating
 * (AC charging, device idle, unmetered Wi-Fi). Update downloads occur in the background while the
 * user continues browsing. The blocking Immediate flow ({@link AppUpdateType#IMMEDIATE}) is
 * deliberately not implemented.
 *
 * <p><b>Architecture &amp; Decoupling:</b> This controller encapsulates Play Core session
 * management, UI presentation, Activity lifecycle bindings, and listener hygiene. It works in
 * tandem with {@link InAppUpdatePolicy}, a static, dependency-free utility that owns eligibility
 * guards (branded builds, non-automotive devices, feature flag) and backoff arithmetic. This
 * separation enables hermetic host-side Robolectric testing of policy logic without Play Core
 * dependencies on the classpath.
 *
 * <p><b>State Machines:</b> The system coordinates two machines with distinct lifecycles:
 *
 * <ul>
 *   <li><b>Update Lifecycle (Play Core-owned, durable):</b> Tracked via {@link AppUpdateInfo} and
 *       {@link InstallStateUpdatedListener} ({@link InstallStatus}). Persists across app sessions
 *       and process restarts until an update is completed or canceled.
 *   <li><b>Prompt / UI Machine (Activity-scoped, ephemeral):</b> Managed by this controller via
 *       {@link InAppUpdateMessageController} (in {@link DiscoveryMode#MESSAGE} mode), direct Play
 *       dialog launch via {@link #startFlow} (in {@link DiscoveryMode#PLAY_DIALOG} mode), and
 *       {@link InAppUpdateSnackbarController} (restart). Reset on configuration changes (e.g.
 *       rotation). Dismissing the restart snackbar in {@link #destroy()} suppresses telemetry and
 *       backoff writes. The discovery backoff is not affected by teardown, since it starts when the
 *       message becomes visible (in {@link DiscoveryMode#MESSAGE} mode) or when {@link #startFlow}
 *       succeeds (in {@link DiscoveryMode#PLAY_DIALOG} mode).
 * </ul>
 *
 * <p><b>Entry Points:</b> Driven across three primary entry points:
 *
 * <ol>
 *   <li>Post-startup deferred initialization ({@link #checkAndStartUpdateFlow()}): Queries Play
 *       Core after startup without blocking early launch paths.
 *   <li>Foreground resumption ({@link #onResume()}): Re-queries Play Core on Activity resume to
 *       catch downloads completed while Chrome was backgrounded.
 *   <li>App menu "Update Chrome" tap (handled by {@code UpdateMenuItemHelper} in CL 3b): Allows
 *       explicit user-initiated updates, bypassing discovery throttles.
 * </ol>
 *
 * <p><b>Network &amp; Metered Data Policy:</b> Chrome performs no network inspection of its own.
 * When the user confirms an update, Google Play begins downloading immediately over the active
 * connection (including metered cellular data), delegating network data policies entirely to Play
 * Core.
 *
 * <p>See {@code crbug.com/553918188} for full design specifications and state machine details.
 *
 * <p>Note: This class is non-final to allow Mockito mocking in Robolectric unit tests without
 * requiring bytecode manipulation.
 */
@NullMarked
public class InAppUpdateController {
    // Unified logcat tag matching InAppUpdatePolicy for end-to-end tracing during prototype
    // rollout.
    // TODO(crbug.com/553918188): Remove logging once in-app update flow stabilizes.
    public static final String TAG = "InAppUpdateFlow";

    /**
     * Request code passed to Play Core's {@link AppUpdateManager#startUpdateFlowForResult}. The
     * owning {@link TabbedRootUiCoordinator} observes this code via an {@link
     * ActivityResultWithNativeObserver} and forwards the result code to {@link
     * #handleActivityResult(int, int)}.
     */
    public static final int REQUEST_CODE_IN_APP_UPDATE = 9876;

    // UMA Histograms
    @VisibleForTesting
    static final String HISTOGRAM_DOWNLOAD_RESULT = "Android.InAppUpdate.Download.Result";

    @VisibleForTesting
    public static final String HISTOGRAM_APP_MENU_ACTION = "Android.InAppUpdate.AppMenu.Action";

    @VisibleForTesting
    static final String HISTOGRAM_DISCOVERY_EVENT = "Android.InAppUpdate.Discovery.Event";

    @VisibleForTesting
    static final String HISTOGRAM_DISCOVERY_STALENESS_DAYS =
            "Android.InAppUpdate.Discovery.StalenessDays2";

    /**
     * Exclusive upper bound for {@link #HISTOGRAM_DISCOVERY_STALENESS_DAYS}. Values of 0-90 days
     * get their own bucket so that thresholds in the range being considered can be compared
     * precisely; anything older is grouped into the overflow bucket.
     */
    @VisibleForTesting static final int MAX_DISCOVERY_STALENESS_DAYS = 91;

    @VisibleForTesting
    static final String PARAM_RESUME_COOLDOWN_MINUTES = "resume_cooldown_minutes";

    @VisibleForTesting static final int DEFAULT_RESUME_COOLDOWN_MINUTES = 5;

    /** Actions triggered via the App Menu "Update Chrome" item. */
    // These values are persisted to logs. Entries should not be renumbered and
    // numeric values should never be reused.
    //
    // LINT.IfChange(AppMenuAction)
    @IntDef({
        AppMenuAction.TRIGGER_DOWNLOAD,
        AppMenuAction.TRIGGER_RESTART,
        AppMenuAction.INTENT_FALLBACK,
        AppMenuAction.ALREADY_DOWNLOADING,
        AppMenuAction.RESTART_FAILED
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface AppMenuAction {
        int TRIGGER_DOWNLOAD = 0;
        int TRIGGER_RESTART = 1;
        int INTENT_FALLBACK = 2;
        int ALREADY_DOWNLOADING = 3;
        int RESTART_FAILED = 4;
        int COUNT = 5;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:InAppUpdateAppMenuAction)

    /**
     * Outcomes of Play Core update download operations recorded to {@link
     * #HISTOGRAM_DOWNLOAD_RESULT}.
     *
     * <p>Values represent scenario-specific milestones and failure causes across the download
     * lifecycle rather than a generic boolean, allowing fine-grained failure attribution without a
     * secondary histogram. Note that {@link #PROMPT_CANCELED} (user declined the Play dialog) and
     * {@link #DOWNLOAD_CANCELED} (canceled after consent was granted) are recorded separately to
     * distinguish stated user intent from system cancellations.
     */
    // These values are persisted to logs. Entries should not be renumbered and
    // numeric values should never be reused.
    //
    // LINT.IfChange(InAppUpdateDownloadResult)
    @IntDef({
        DownloadResult.FLOW_STARTED,
        DownloadResult.SUCCEEDED,
        DownloadResult.START_FAILED,
        DownloadResult.PLAY_CORE_FAILED,
        DownloadResult.DOWNLOAD_FAILED,
        DownloadResult.PROMPT_CANCELED,
        DownloadResult.DOWNLOAD_CANCELED,
        DownloadResult.SEND_INTENT_FAILED,
        DownloadResult.START_EXCEPTION,
        DownloadResult.PROMPT_ACCEPTED
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface DownloadResult {
        /** In-app update consent dialog successfully displayed by Play Core. */
        int FLOW_STARTED = 0;

        /** Download completed successfully (reached {@link InstallStatus#DOWNLOADED}). */
        int SUCCEEDED = 1;

        /** {@link AppUpdateManager#startUpdateFlowForResult} returned false. */
        int START_FAILED = 2;

        /** Play Core update flow failed with {@link ActivityResult#RESULT_IN_APP_UPDATE_FAILED}. */
        int PLAY_CORE_FAILED = 3;

        /** Download failed after starting (reached {@link InstallStatus#FAILED}). */
        int DOWNLOAD_FAILED = 4;

        /** User dismissed or canceled the Google Play consent dialog (RESULT_CANCELED). */
        int PROMPT_CANCELED = 5;

        /**
         * Download was canceled after consent was given (reached {@link InstallStatus#CANCELED}).
         */
        int DOWNLOAD_CANCELED = 6;

        /**
         * IntentSender threw a {@link IntentSender.SendIntentException} when launching the dialog.
         */
        int SEND_INTENT_FAILED = 7;

        /** Runtime exception occurred when attempting to start the update flow. */
        int START_EXCEPTION = 8;

        /**
         * User accepted the Google Play consent dialog (RESULT_OK). Recorded separately from {@link
         * #SUCCEEDED} because the download may finish after this Activity is gone, in which case
         * {@link #SUCCEEDED} is never recorded.
         */
        int PROMPT_ACCEPTED = 9;

        int COUNT = 10;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:InAppUpdateDownloadResult)

    /** Injected test fake for {@link AppUpdateManager}. */
    private static @Nullable AppUpdateManager sAppUpdateManagerForTesting;

    /** Host Activity context for dialogs and lifecycle checks. */
    private final Activity mActivity;

    /** Supplier for {@link MessageDispatcher}, used when showing the discovery message. */
    private final Supplier<@Nullable MessageDispatcher> mMessageDispatcherSupplier;

    /**
     * Whether a startup promo was shown in this activity session. Available once the startup promo
     * flow has run.
     */
    private final OneshotSupplier<Boolean> mPromoShownSupplier;

    /**
     * Supplies a {@link InAppUpdateDiscoveryEvent} skip reason when competing Chrome UI or launch
     * context should prevent launching Play's modal consent dialog directly on startup, or {@code
     * null} when clear to show. Used only in {@link DiscoveryMode#PLAY_DIALOG} mode.
     */
    private final Supplier<@InAppUpdateDiscoveryEvent @Nullable Integer>
            mDiscoveryUiBlockerSupplier;

    /**
     * Supplier for {@link SnackbarManager}, used when showing the in-app update restart snackbar.
     */
    private final Supplier<@Nullable SnackbarManager> mSnackbarManagerSupplier;

    /** Lazily created Play Core manager instance. */
    private @Nullable AppUpdateManager mAppUpdateManager;

    /**
     * Listener monitoring background download progress. Registered only while a download is in
     * flight or pending, and unregistered upon completion, cancellation, failure, or teardown to
     * prevent leaking the host Activity across configuration changes.
     */
    private @Nullable InstallStateUpdatedListener mInstallListener;

    /**
     * Whether startup discovery was already attempted (message enqueued or Play dialog launch
     * attempted). Discovery is offered at most once per activity.
     */
    private boolean mIsDiscoveryAttempted;

    /** Active restart snackbar controller. Non-null while the restart snackbar is displayed. */
    private @Nullable InAppUpdateSnackbarController mRestartSnackbarController;

    /**
     * Teardown latch set to true during {@link #destroy()}. Suppresses asynchronous callbacks, UI
     * presentations, and telemetry/backoff writes triggered during Activity recreation (e.g.
     * rotation).
     */
    private boolean mIsDestroyed;

    /**
     * In-flight guard set to true while an update flow or metadata query is starting via the app
     * menu or the discovery message. Debounces rapid taps, and keeps the two entry points from
     * starting the flow at the same time.
     */
    private boolean mIsFlowStarting;

    /** Timestamp of the last resume update check in milliseconds. */
    private static long sLastResumeCheckTimestampMs;

    /** Overrides the {@link AppUpdateManager} instance for testing. */
    public static void setAppUpdateManagerForTesting(@Nullable AppUpdateManager manager) {
        sAppUpdateManagerForTesting = manager;
        ResettersForTesting.register(() -> sAppUpdateManagerForTesting = null);
    }

    /**
     * Creates a new controller instance.
     *
     * @param activity The host {@link Activity}.
     * @param messageDispatcherSupplier Supplier for the {@link MessageDispatcher} to enqueue the
     *     discovery message on in {@link DiscoveryMode#MESSAGE} mode.
     * @param promoShownSupplier Whether a startup promo was shown in this activity session,
     *     available once the startup promo flow has run.
     * @param discoveryUiBlockerSupplier Supplies a {@link InAppUpdateDiscoveryEvent} skip reason
     *     when competing Chrome UI or launch context should block Play's discovery dialog in {@link
     *     DiscoveryMode#PLAY_DIALOG} mode, or {@code null} when clear to show.
     * @param snackbarManagerSupplier Supplier for the {@link SnackbarManager} to display the
     *     restart snackbar.
     */
    public InAppUpdateController(
            Activity activity,
            Supplier<@Nullable MessageDispatcher> messageDispatcherSupplier,
            OneshotSupplier<Boolean> promoShownSupplier,
            Supplier<@InAppUpdateDiscoveryEvent @Nullable Integer> discoveryUiBlockerSupplier,
            Supplier<@Nullable SnackbarManager> snackbarManagerSupplier) {
        mActivity = activity;
        mMessageDispatcherSupplier = messageDispatcherSupplier;
        mPromoShownSupplier = promoShownSupplier;
        mDiscoveryUiBlockerSupplier = discoveryUiBlockerSupplier;
        mSnackbarManagerSupplier = snackbarManagerSupplier;
    }

    /**
     * Cleans up listeners, dismisses the restart snackbar, and suppresses late-arriving
     * asynchronous callbacks when the host Activity is destroyed (e.g. during screen rotation or
     * finish). The discovery message is left to the message framework, which dismisses it with the
     * activity.
     *
     * <p>Setting {@link #mIsDestroyed} first ensures that dismissing the restart snackbar here does
     * not record a false user-declined backoff or emit dismissal telemetry.
     */
    public void destroy() {
        mIsDestroyed = true;
        mIsFlowStarting = false;
        unregisterInstallListener();
        if (mRestartSnackbarController != null) {
            mRestartSnackbarController.dismiss();
            mRestartSnackbarController = null;
        }
        mAppUpdateManager = null;
    }

    /**
     * Checks if this controller is destroyed, or if the host Activity is finishing, destroyed, or
     * undergoing a configuration change (e.g. rotation).
     *
     * @return {@code true} if destroyed, finishing, or changing configurations, indicating no
     *     further UI or flow progression should occur on this Activity instance.
     */
    private boolean isDestroyedFinishingOrChangingConfigurations() {
        return mIsDestroyed
                || mActivity.isFinishing()
                || mActivity.isDestroyed()
                || mActivity.isChangingConfigurations();
    }

    /** Resolves the {@link SnackbarManager} from the supplier. */
    private @Nullable SnackbarManager getSnackbarManager() {
        return mSnackbarManagerSupplier.get();
    }

    /**
     * Returns the existing {@link AppUpdateManager} or lazily initializes one via {@link
     * AppUpdateManagerFactory}. Returns {@link #sAppUpdateManagerForTesting} if set.
     */
    private AppUpdateManager getOrCreateAppUpdateManager() {
        if (sAppUpdateManagerForTesting != null) {
            mAppUpdateManager = sAppUpdateManagerForTesting;
            return mAppUpdateManager;
        }
        if (mAppUpdateManager == null) {
            mAppUpdateManager =
                    AppUpdateManagerFactory.create(ContextUtils.getApplicationContext());
        }
        return mAppUpdateManager;
    }

    /**
     * Returns whether the host Activity is currently stopped according to {@link
     * ApplicationStatus}. This checks instantaneous state inside unscoped {@link Task} and
     * exception callbacks without relying on GMS {@code LifecycleCallback} fragments; a full
     * stop-and-resume cycle completing while a short query is in flight will still deliver the
     * callback.
     */
    private boolean isActivityStopped() {
        return ApplicationStatus.isInitialized()
                && ApplicationStatus.getStateForActivity(mActivity) == ActivityState.STOPPED;
    }

    /**
     * Initializes Play Core's {@link AppUpdateManager} and invokes {@link
     * AppUpdateManager#getAppUpdateInfo()} on a {@link TaskTraits#USER_VISIBLE_MAY_BLOCK} worker so
     * Play Core's initial PackageManager IPCs and HandlerThread startup do not block the UI thread.
     * All Play Core background calls share {@code USER_VISIBLE_MAY_BLOCK} to avoid priority
     * inversion on Play Core's internal locks. Unscoped listeners are attached directly on the
     * worker thread (GMS Tasks dispatches them on the main thread) and check instantaneous
     * teardown/stopped state before running.
     *
     * @param onComplete Optional unscoped completion callback invoked on the UI thread even if the
     *     Activity stops or is destroyed while the query is in flight.
     * @param onSuccess Invoked on the UI thread when update metadata is retrieved and the Activity
     *     is not torn down or currently stopped.
     * @param onFailure Invoked on the UI thread when retrieval fails and the Activity is not torn
     *     down or currently stopped.
     */
    private void queryAppUpdateInfo(
            @Nullable Runnable onComplete,
            OnSuccessListener<AppUpdateInfo> onSuccess,
            OnFailureListener onFailure) {
        ThreadUtils.assertOnUiThread();
        AppUpdateManager testManager = sAppUpdateManagerForTesting;
        AppUpdateManager existingManager = mAppUpdateManager;
        Context appContext = ContextUtils.getApplicationContext();
        PostTask.postTask(
                TaskTraits.USER_VISIBLE_MAY_BLOCK,
                () -> {
                    AppUpdateManager manager;
                    Task<AppUpdateInfo> task;
                    try {
                        if (testManager != null) {
                            manager = testManager;
                        } else if (existingManager != null) {
                            manager = existingManager;
                        } else {
                            manager = AppUpdateManagerFactory.create(appContext);
                        }
                        task = manager.getAppUpdateInfo();
                    } catch (RuntimeException e) {
                        PostTask.postTask(
                                TaskTraits.UI_DEFAULT,
                                () -> onAppUpdateInfoQueryException(onComplete, onFailure, e));
                        return;
                    }
                    if (onComplete != null) {
                        // Unscoped so callers can always clear in-flight state even if the host
                        // Activity stops while the query is pending.
                        task.addOnCompleteListener(_ -> onComplete.run());
                    }
                    // Attach unscoped listeners instead of Activity-scoped ones: GMS Tasks
                    // implements Activity scoping via SupportLifecycleFragmentImpl, which
                    // class-loads Fragment/LiveData and commits a FragmentTransaction on the UI
                    // thread (causing ANRs during startup).
                    task.addOnSuccessListener(
                            appUpdateInfo -> {
                                cacheAppUpdateManager(manager);
                                if (!isDestroyedFinishingOrChangingConfigurations()
                                        && !isActivityStopped()) {
                                    onSuccess.onSuccess(appUpdateInfo);
                                }
                            });
                    task.addOnFailureListener(
                            e -> {
                                cacheAppUpdateManager(manager);
                                if (!isDestroyedFinishingOrChangingConfigurations()
                                        && !isActivityStopped()) {
                                    onFailure.onFailure(e);
                                }
                            });
                });
    }

    private void cacheAppUpdateManager(AppUpdateManager manager) {
        ThreadUtils.assertOnUiThread();
        if (!isDestroyedFinishingOrChangingConfigurations()
                && (mAppUpdateManager == null || manager == sAppUpdateManagerForTesting)) {
            mAppUpdateManager = manager;
        }
    }

    private void onAppUpdateInfoQueryException(
            @Nullable Runnable onComplete, OnFailureListener onFailure, RuntimeException e) {
        ThreadUtils.assertOnUiThread();
        if (onComplete != null) {
            onComplete.run();
        }
        if (!isDestroyedFinishingOrChangingConfigurations() && !isActivityStopped()) {
            onFailure.onFailure(e);
        }
    }

    /**
     * Primary entry point invoked during deferred post-startup initialization.
     *
     * <p>Checks eligibility via {@link InAppUpdatePolicy#isEligible}, queries Google Play Core
     * asynchronously for update status, and reacts based on the returned install status:
     *
     * <ul>
     *   <li>If downloading or pending: Registers an {@link InstallStateUpdatedListener} to resume
     *       monitoring progress.
     *   <li>If already downloaded: Starts {@link InAppUpdateRestartScheduler}, evaluates {@link
     *       InAppUpdatePolicy#isRestartPromptAllowed}, and displays the restart snackbar if
     *       allowed. Notice that discovery throttle is NOT checked here; declining a download does
     *       not suppress restarting an already staged update.
     *   <li>If an update is available: Runs startup discovery according to {@link
     *       InAppUpdatePolicy#getDiscoveryMode()}; see {@link #maybeStartDiscovery}.
     * </ul>
     */
    public void checkAndStartUpdateFlow() {
        if (isDestroyedFinishingOrChangingConfigurations()) {
            return;
        }
        if (!InAppUpdatePolicy.isEligible()) {
            return;
        }

        queryAppUpdateInfo(
                /* onComplete= */ null,
                appUpdateInfo -> {
                    if (!handleInstallStatus(appUpdateInfo)) {
                        // Chrome shows at most one startup promo per launch, and update
                        // discovery follows that rule. Waiting for the startup promo flow
                        // keeps discovery from getting ahead of a promo. The outcome is
                        // passed on so that yielding to a promo is recorded as a skip
                        // reason.
                        mPromoShownSupplier.runSyncOrOnAvailable(
                                promoShown -> maybeStartDiscovery(appUpdateInfo, promoShown));
                    }
                },
                e -> {
                    Log.w(
                            TAG,
                            "Failed to retrieve AppUpdateInfo from Google Play Core: %s",
                            e.getMessage(),
                            e);
                });
    }

    /**
     * Persists the downloaded state and reacts to an in-progress or already-downloaded update by
     * either registering the install listener or scheduling/prompting a restart.
     *
     * @return Whether an update is in progress or already downloaded.
     */
    private boolean handleInstallStatus(AppUpdateInfo appUpdateInfo) {
        int installStatus = appUpdateInfo.installStatus();
        InAppUpdatePolicy.setUpdateDownloaded(installStatus == InstallStatus.DOWNLOADED);

        if (installStatus == InstallStatus.DOWNLOADING || installStatus == InstallStatus.PENDING) {
            Log.i(TAG, "Update downloading/pending -> registering listener.");
            registerInstallListener();
            return true;
        } else if (installStatus == InstallStatus.DOWNLOADED) {
            // Restart prompt is evaluated asymmetrically: discovery backoff does not suppress
            // restarting an already-staged update.
            InAppUpdateRestartScheduler.getInstance().start();
            if (InAppUpdatePolicy.isRestartPromptAllowed()) {
                showRestartSnackbar();
            }
            return true;
        }
        return false;
    }

    /**
     * Returns whether Play Core offers a flexible update, the only flow Chrome supports. The
     * command-line force switch overrides Play Core's answer for local testing.
     */
    private static boolean isFlexibleUpdateAvailable(AppUpdateInfo appUpdateInfo) {
        if (InAppUpdatePolicy.isForceUpdate()) {
            return true;
        }
        return appUpdateInfo.updateAvailability() == UpdateAvailability.UPDATE_AVAILABLE
                && appUpdateInfo.isUpdateTypeAllowed(
                        AppUpdateOptions.defaultOptions(AppUpdateType.FLEXIBLE));
    }

    /**
     * Runs startup discovery for an available flexible update according to {@link
     * InAppUpdatePolicy#getDiscoveryMode()}, or records why it was skipped.
     *
     * <p>Nothing is recorded unless Play Core allows a flexible update, no prompt or update is
     * already in progress in this activity, a {@link MessageDispatcher} is available (in {@link
     * DiscoveryMode#MESSAGE} mode), and {@link ChromeSwitches#DISABLE_STARTUP_PROMOS} is not set
     * (in {@link DiscoveryMode#PLAY_DIALOG} mode). Past that point, shared policy and startup-promo
     * gates run in the same order for both modes so buckets {@code 1-4} share an identical eligible
     * denominator: staleness ({@link InAppUpdatePolicy#isStalenessThresholdMet}), backoff ({@link
     * InAppUpdatePolicy#isDiscoveryPromptAllowed}), and a startup promo having been shown.
     *
     * <p>In {@link DiscoveryMode#MESSAGE} mode, the discovery message is enqueued and {@link
     * InAppUpdateMessageController} starts the discovery backoff once visible. In {@link
     * DiscoveryMode#PLAY_DIALOG} mode, foreground/UI-collision guards are checked before launching
     * Play's consent dialog directly via {@link #startFlow}.
     *
     * @param appUpdateInfo Update metadata from the startup check.
     * @param promoShown Whether a startup promo was shown in this activity session.
     */
    private void maybeStartDiscovery(AppUpdateInfo appUpdateInfo, boolean promoShown) {
        // This can run after the startup check, once the startup promo flow has finished.
        if (isDestroyedFinishingOrChangingConfigurations()
                || !isFlexibleUpdateAvailable(appUpdateInfo)) {
            return;
        }
        // Guard against duplicate prompts, active restart prompts, and a download that started, or
        // is being started from the app menu, while this was waiting for the startup promo flow.
        // These cases are rare, so they are not counted.
        if (mIsDiscoveryAttempted
                || mRestartSnackbarController != null
                || mInstallListener != null
                || mIsFlowStarting) {
            return;
        }
        @DiscoveryMode int discoveryMode = InAppUpdatePolicy.getDiscoveryMode();
        if (discoveryMode == DiscoveryMode.PLAY_DIALOG) {
            if (CommandLine.isInitialized()
                    && CommandLine.getInstance().hasSwitch(ChromeSwitches.DISABLE_STARTUP_PROMOS)) {
                // Startup promos are disabled via switch; exit silently in play_dialog mode before
                // recording StalenessDays or Discovery.Event.
                return;
            }
            if (!passesSharedDiscoveryGates(appUpdateInfo, promoShown)) {
                return;
            }
            maybeStartPlayDialogDiscovery(appUpdateInfo);
            return;
        }

        // Without a dispatcher there is nothing to prompt with in message mode, so the check is
        // not counted. Play dialog mode does not use MessageDispatcher.
        MessageDispatcher messageDispatcher = mMessageDispatcherSupplier.get();
        if (messageDispatcher == null) {
            return;
        }
        if (!passesSharedDiscoveryGates(appUpdateInfo, promoShown)) {
            return;
        }
        Log.i(
                TAG,
                "checkAndStartUpdateFlow: Flexible update available -> showing discovery message.");
        InAppUpdateMessageController.show(
                mActivity, messageDispatcher, this::onDiscoveryMessageAccepted);
        mIsDiscoveryAttempted = true;
        logDiscoveryEvent(InAppUpdateDiscoveryEvent.PROMPTED);
    }

    /**
     * Records update staleness and checks the staleness, backoff, and startup-promo gates shared
     * across discovery modes. Records the corresponding skip event and returns {@code false} if
     * discovery should not proceed.
     */
    private boolean passesSharedDiscoveryGates(AppUpdateInfo appUpdateInfo, boolean promoShown) {
        // Recorded before the threshold, backoff and promo checks, so that the distribution covers
        // every offered update whatever threshold is configured. Play does not always report
        // staleness.
        Integer stalenessDays = appUpdateInfo.clientVersionStalenessDays();
        if (stalenessDays != null) {
            RecordHistogram.recordExactLinearHistogram(
                    HISTOGRAM_DISCOVERY_STALENESS_DAYS,
                    stalenessDays,
                    MAX_DISCOVERY_STALENESS_DAYS);
        }

        // Updates younger than the staleness threshold are skipped, since Play auto-update usually
        // installs those without a prompt.
        if (!InAppUpdatePolicy.isStalenessThresholdMet(stalenessDays)) {
            logDiscoveryEvent(
                    stalenessDays == null
                            ? InAppUpdateDiscoveryEvent.SKIPPED_STALENESS_UNKNOWN
                            : InAppUpdateDiscoveryEvent.SKIPPED_BELOW_STALENESS_THRESHOLD);
            return false;
        }
        // Discovery is suppressed if the prompt was shown recently, the user recently declined
        // the download, or a recent download failed.
        if (!InAppUpdatePolicy.isDiscoveryPromptAllowed()) {
            logDiscoveryEvent(InAppUpdateDiscoveryEvent.SKIPPED_BACKOFF);
            return false;
        }
        if (promoShown) {
            logDiscoveryEvent(InAppUpdateDiscoveryEvent.SKIPPED_STARTUP_PROMO);
            return false;
        }
        return true;
    }

    /**
     * Launches Google Play's flexible update consent dialog directly when the host Activity is in
     * the foreground with window focus and no competing Chrome UI or launch context should suppress
     * it.
     */
    private void maybeStartPlayDialogDiscovery(AppUpdateInfo appUpdateInfo) {
        if (ApplicationStatus.getStateForActivity(mActivity) != ActivityState.RESUMED) {
            Log.i(TAG, "Skipping discovery Play dialog: activity not resumed.");
            logDiscoveryEvent(InAppUpdateDiscoveryEvent.SKIPPED_NOT_IN_FOREGROUND);
            return;
        }
        // Evaluate Chrome UI blockers before checking window focus, because Chrome UI such as
        // app-modal dialogs (ComponentDialog) and the app menu (PopupWindow) take window focus away
        // from the host Activity.
        @InAppUpdateDiscoveryEvent Integer uiSkipReason = mDiscoveryUiBlockerSupplier.get();
        if (uiSkipReason != null) {
            Log.i(TAG, "Skipping discovery Play dialog (reason=%d).", uiSkipReason);
            logDiscoveryEvent(uiSkipReason);
            return;
        }
        // Check window focus last to catch non-Chrome overlays (e.g. unfocused multi-window or
        // system popups) without masking the Chrome UI blockers checked above.
        if (!mActivity.hasWindowFocus()) {
            Log.i(TAG, "Skipping discovery Play dialog: activity window unfocused.");
            logDiscoveryEvent(InAppUpdateDiscoveryEvent.SKIPPED_NOT_IN_FOREGROUND);
            return;
        }

        mIsDiscoveryAttempted = true;
        Log.i(TAG, "checkAndStartUpdateFlow: Flexible update available -> starting Play dialog.");
        if (startFlow(appUpdateInfo, AppUpdateType.FLEXIBLE)) {
            InAppUpdatePolicy.recordDiscoveryPromptShown();
            logDiscoveryEvent(InAppUpdateDiscoveryEvent.PROMPTED);
        } else {
            logDiscoveryEvent(InAppUpdateDiscoveryEvent.START_FLOW_FAILED);
        }
    }

    /**
     * Starts the flexible flow after a tap on the discovery message's "Update" button.
     *
     * <p>Play Core is queried again rather than reusing the metadata from the startup check. The
     * message can wait in the queue long after that check, and the update may have started or
     * finished through another window in the meantime.
     */
    private void onDiscoveryMessageAccepted() {
        // A query started from the app menu may still be in flight. It starts the flow itself, so
        // a second query would start the flow twice.
        if (isDestroyedFinishingOrChangingConfigurations() || mIsFlowStarting) {
            return;
        }
        // Makes the app menu item ignore taps until this query completes, as its own query does.
        mIsFlowStarting = true;
        queryAppUpdateInfo(
                () -> mIsFlowStarting = false,
                appUpdateInfo -> {
                    if (handleInstallStatus(appUpdateInfo)
                            || !isFlexibleUpdateAvailable(appUpdateInfo)) {
                        return;
                    }
                    startFlow(appUpdateInfo, AppUpdateType.FLEXIBLE);
                },
                e -> {
                    Log.w(
                            TAG,
                            "Failed to query AppUpdateInfo on message tap: %s",
                            e.getMessage(),
                            e);
                });
    }

    /** Records the outcome of a startup discovery check to UMA. */
    private static void logDiscoveryEvent(@InAppUpdateDiscoveryEvent int event) {
        RecordHistogram.recordEnumeratedHistogram(
                HISTOGRAM_DISCOVERY_EVENT, event, InAppUpdateDiscoveryEvent.COUNT);
    }

    /** Records the outcome of an update download operation to UMA. */
    private static void logDownloadResult(@DownloadResult int result) {
        RecordHistogram.recordEnumeratedHistogram(
                HISTOGRAM_DOWNLOAD_RESULT, result, DownloadResult.COUNT);
    }

    /**
     * Displays the restart snackbar notifying the user that an update has finished downloading and
     * offering to relaunch Chrome.
     *
     * <p>If the user taps "Restart", {@link AppUpdateManager#completeUpdate()} is called to perform
     * the binary swap and relaunch the app. If dismissed without action, {@link
     * InAppUpdateSnackbarController} records a restart decline via {@link
     * InAppUpdatePolicy#recordRestartDeclined()}.
     */
    private void showRestartSnackbar() {
        if (InAppUpdatePolicy.getRestartMode() == InAppUpdatePolicy.RestartMode.BACKGROUND) {
            return;
        }

        // Guard against duplicate prompts and destroyed activity state.
        if (mRestartSnackbarController != null || isDestroyedFinishingOrChangingConfigurations()) {
            return;
        }

        SnackbarManager snackbarManager = getSnackbarManager();
        if (snackbarManager == null) {
            return;
        }

        Log.i(TAG, "Showing restart snackbar.");

        mRestartSnackbarController =
                InAppUpdateSnackbarController.showRestart(
                        mActivity,
                        snackbarManager,
                        () -> {
                            // User clicked "Restart": invoke completeUpdate() to restart Chrome.
                            mRestartSnackbarController = null;
                            if (isDestroyedFinishingOrChangingConfigurations()) {
                                return;
                            }
                            InAppUpdateRestartScheduler.getInstance().cancelTask();
                            AppUpdateManager manager = getOrCreateAppUpdateManager();
                            InAppUpdateInstaller.completeUpdate(manager)
                                    .addOnFailureListener(
                                            e -> {
                                                Log.e(
                                                        TAG,
                                                        "completeUpdate() failed on restart"
                                                                + " action: %s",
                                                        e.getMessage(),
                                                        e);
                                                // Record backoff on failure to prevent
                                                // infinite prompt loops.
                                                InAppUpdatePolicy.recordDownloadFailed();
                                            });
                        },
                        () -> {
                            // Snackbar dismissed without action: clear reference.
                            mRestartSnackbarController = null;
                        });
    }

    /**
     * Requests Google Play Core to launch the in-app update consent dialog via {@link
     * AppUpdateManager#startUpdateFlowForResult}.
     *
     * <p>The install state listener is registered prior to starting the flow to avoid missing early
     * state transitions. Play Core presents a system-managed bottom sheet/dialog to the user.
     *
     * @param appUpdateInfo Current update metadata.
     * @param updateType Flow type to start (strictly {@link AppUpdateType#FLEXIBLE}).
     * @return True if the update flow was successfully initiated; false otherwise.
     */
    private boolean startFlow(AppUpdateInfo appUpdateInfo, int updateType) {
        if (isDestroyedFinishingOrChangingConfigurations()) {
            return false;
        }

        // Attach install listener before initiating update flow to catch early download states.
        registerInstallListener();

        Log.i(TAG, "startFlow: Starting Play Core in-app update flow (type=%d).", updateType);
        try {
            AppUpdateOptions options = AppUpdateOptions.defaultOptions(updateType);
            AppUpdateManager manager = getOrCreateAppUpdateManager();

            boolean started =
                    manager.startUpdateFlowForResult(
                            appUpdateInfo, mActivity, options, REQUEST_CODE_IN_APP_UPDATE);
            if (started) {
                logDownloadResult(DownloadResult.FLOW_STARTED);
                return true;
            } else {
                Log.w(TAG, "startUpdateFlowForResult returned false.");
                logDownloadResult(DownloadResult.START_FAILED);
                InAppUpdatePolicy.recordDownloadFailed();
                unregisterInstallListener();
                return false;
            }
        } catch (IntentSender.SendIntentException e) {
            Log.e(TAG, "SendIntentException in startUpdateFlowForResult: %s", e.getMessage(), e);
            logDownloadResult(DownloadResult.SEND_INTENT_FAILED);
            InAppUpdatePolicy.recordDownloadFailed();
            unregisterInstallListener();
            return false;
        } catch (RuntimeException e) {
            Log.e(TAG, "RuntimeException in startUpdateFlowForResult: %s", e.getMessage(), e);
            logDownloadResult(DownloadResult.START_EXCEPTION);
            InAppUpdatePolicy.recordDownloadFailed();
            unregisterInstallListener();
            return false;
        }
    }

    /**
     * Registers an {@link InstallStateUpdatedListener} with Play Core to monitor flexible download
     * state changes.
     *
     * <p>Only one listener is registered at a time. The listener handles:
     *
     * <ul>
     *   <li>{@link InstallStatus#DOWNLOADED}: Clears restart backoff, displays restart snackbar,
     *       and unregisters listener.
     *   <li>{@link InstallStatus#FAILED}: Records transient failure backoff and unregisters
     *       listener.
     *   <li>{@link InstallStatus#CANCELED}: Records discovery decline backoff and unregisters
     *       listener.
     * </ul>
     */
    private void registerInstallListener() {
        if (isDestroyedFinishingOrChangingConfigurations()) {
            return;
        }
        if (mInstallListener == null) {
            mInstallListener =
                    state -> {
                        if (isDestroyedFinishingOrChangingConfigurations()) {
                            return;
                        }
                        int status = state.installStatus();
                        int errorCode = state.installErrorCode();

                        if (status == InstallStatus.DOWNLOADED) {
                            Log.i(TAG, "InstallState: Update downloaded.");
                            logDownloadResult(DownloadResult.SUCCEEDED);
                            // Clear restart backoff so that newly downloaded updates always get an
                            // unthrottled prompt to relaunch.
                            InAppUpdatePolicy.clearRestartBackoff();
                            InAppUpdatePolicy.setUpdateDownloaded(true);
                            InAppUpdateRestartScheduler.getInstance().start();
                            showRestartSnackbar();
                            unregisterInstallListener();
                        } else if (status == InstallStatus.FAILED) {
                            Log.w(TAG, "InstallState: Download failed (errorCode=%d).", errorCode);
                            logDownloadResult(DownloadResult.DOWNLOAD_FAILED);
                            InAppUpdatePolicy.setUpdateDownloaded(false);
                            // Record failure backoff for transient issues (network drop, disk
                            // space).
                            InAppUpdatePolicy.recordDownloadFailed();
                            unregisterInstallListener();
                        } else if (status == InstallStatus.CANCELED) {
                            Log.i(TAG, "InstallState: Download canceled.");
                            logDownloadResult(DownloadResult.DOWNLOAD_CANCELED);
                            InAppUpdatePolicy.setUpdateDownloaded(false);
                            // User canceled in-flight download: apply discovery backoff.
                            InAppUpdatePolicy.recordUpdateDeclined();
                            unregisterInstallListener();
                        } else if (status == InstallStatus.INSTALLED) {
                            InAppUpdatePolicy.setUpdateDownloaded(false);
                            unregisterInstallListener();
                        } else if (status == InstallStatus.INSTALLING) {
                            // InstallStatus.INSTALLING occurs during completeUpdate() and is
                            // intentionally ignored here.
                        }
                    };
            getOrCreateAppUpdateManager().registerListener(mInstallListener);
        }
    }

    /**
     * Unregisters the {@link InstallStateUpdatedListener} from Play Core and clears its reference.
     * Ensures no dead Activity references or callbacks leak across rotations.
     */
    private void unregisterInstallListener() {
        if (mAppUpdateManager != null && mInstallListener != null) {
            mAppUpdateManager.unregisterListener(mInstallListener);
            mInstallListener = null;
        }
    }

    @Nullable InstallStateUpdatedListener getInstallListenerForTesting() {
        return mInstallListener;
    }

    @Nullable InAppUpdateSnackbarController getRestartSnackbarControllerForTesting() {
        return mRestartSnackbarController;
    }

    static void setLastResumeCheckTimestampMsForTesting(long timestampMs) {
        sLastResumeCheckTimestampMs = timestampMs;
        ResettersForTesting.register(() -> sLastResumeCheckTimestampMs = 0);
    }

    static void resetResumeCooldownForTesting() {
        sLastResumeCheckTimestampMs = 0;
        ResettersForTesting.register(() -> sLastResumeCheckTimestampMs = 0);
    }

    /**
     * Handles the outcome of the Google Play in-app update consent dialog.
     *
     * <p>Called by the owning {@link TabbedRootUiCoordinator}'s {@link
     * ActivityResultWithNativeObserver} when {@code requestCode == REQUEST_CODE_IN_APP_UPDATE}.
     *
     * <ul>
     *   <li>{@link Activity#RESULT_CANCELED}: User dismissed the Play consent dialog without
     *       accepting. Stated user preference -> records discovery backoff via {@link
     *       InAppUpdatePolicy#recordUpdateDeclined()} and unregisters listener.
     *   <li>{@link ActivityResult#RESULT_IN_APP_UPDATE_FAILED}: Play Core failed to start the flow
     *       (internal error) -> records failure backoff via {@link
     *       InAppUpdatePolicy#recordDownloadFailed()} and unregisters listener.
     *   <li>{@link Activity#RESULT_OK}: User consented to the update. Records {@link
     *       DownloadResult#PROMPT_ACCEPTED}. Play Core has started the background download;
     *       progress is tracked by the registered install listener.
     * </ul>
     *
     * @param requestCode The request code supplied to {@link Activity#startIntentSenderForResult}.
     * @param resultCode The result code returned by the child activity.
     */
    public void handleActivityResult(int requestCode, int resultCode) {
        if (requestCode == REQUEST_CODE_IN_APP_UPDATE) {
            if (resultCode == Activity.RESULT_CANCELED) {
                Log.i(
                        TAG,
                        "handleActivityResult: User canceled update prompt -> recording"
                                + " backoff.");
                logDownloadResult(DownloadResult.PROMPT_CANCELED);
                InAppUpdatePolicy.recordUpdateDeclined();
                unregisterInstallListener();
            } else if (resultCode == ActivityResult.RESULT_IN_APP_UPDATE_FAILED) {
                Log.w(
                        TAG,
                        "handleActivityResult: Play Core update flow failed"
                                + " (RESULT_IN_APP_UPDATE_FAILED).");
                logDownloadResult(DownloadResult.PLAY_CORE_FAILED);
                InAppUpdatePolicy.recordDownloadFailed();
                unregisterInstallListener();
            } else if (resultCode == Activity.RESULT_OK) {
                Log.i(TAG, "handleActivityResult: User accepted update prompt (RESULT_OK).");
                logDownloadResult(DownloadResult.PROMPT_ACCEPTED);
                // Ensure listener is registered in case host Activity was recreated while Play
                // consent sheet was active.
                registerInstallListener();
            }
        }
    }

    private boolean isResumeThrottled() {
        ThreadUtils.assertOnUiThread();
        if (sLastResumeCheckTimestampMs <= 0) {
            return false;
        }
        int cooldownMinutes =
                ChromeFeatureList.getFieldTrialParamByFeatureAsInt(
                        ChromeFeatureList.IN_APP_UPDATE_FLOW,
                        PARAM_RESUME_COOLDOWN_MINUTES,
                        DEFAULT_RESUME_COOLDOWN_MINUTES);
        if (cooldownMinutes <= 0) {
            return false;
        }
        long elapsedMs = TimeUtils.elapsedRealtimeMillis() - sLastResumeCheckTimestampMs;
        return elapsedMs >= 0 && elapsedMs < TimeUnit.MINUTES.toMillis(cooldownMinutes);
    }

    /**
     * Activity lifecycle hook called during foreground resumption ({@code onResumeWithNative}).
     *
     * <p>Re-queries Google Play Core to check if an update completed downloading while Chrome was
     * backgrounded.
     *
     * <ul>
     *   <li>If {@link InstallStatus#DOWNLOADED}: Prompts the user with the restart snackbar if
     *       permitted by {@link InAppUpdatePolicy#isRestartPromptAllowed}.
     *   <li>If {@link InstallStatus#DOWNLOADING} or {@link InstallStatus#PENDING}: Ensures the
     *       {@link InstallStateUpdatedListener} is registered to catch download completion.
     * </ul>
     *
     * <p>Note: New update flows are not initiated here; this only monitors in-progress downloads or
     * prompts to restart already-downloaded updates.
     */
    public void onResume() {
        ThreadUtils.assertOnUiThread();
        if (isDestroyedFinishingOrChangingConfigurations()) {
            return;
        }
        if (mRestartSnackbarController != null) {
            return;
        }
        if (!InAppUpdatePolicy.isForceUpdate() && isResumeThrottled()) {
            Log.i(TAG, "onResume: Throttled by resume cooldown.");
            return;
        }
        if (!InAppUpdatePolicy.isEligible()) {
            return;
        }
        sLastResumeCheckTimestampMs = TimeUtils.elapsedRealtimeMillis();

        queryAppUpdateInfo(
                /* onComplete= */ null,
                this::handleInstallStatus,
                e -> {
                    Log.w(TAG, "onResume: Failed to query AppUpdateInfo: %s", e.getMessage(), e);
                });
    }

    /**
     * Handles user clicking the update menu item in the app menu with an optional fallback to start
     * an intent-based update if Play Core update is not available or fails.
     */
    public void onMenuItemClicked(@Nullable Runnable fallback) {
        if (isDestroyedFinishingOrChangingConfigurations()) {
            return;
        }
        if (mIsFlowStarting) {
            Log.i(
                    TAG,
                    "onMenuItemClicked: Update flow already starting -> ignoring duplicate tap.");
            return;
        }
        if (!InAppUpdatePolicy.isEligible()) {
            Log.i(TAG, "onMenuItemClicked: Not eligible for in-app update -> triggering fallback.");
            if (fallback != null) {
                fallback.run();
            }
            return;
        }

        mIsFlowStarting = true;
        queryAppUpdateInfo(
                () -> mIsFlowStarting = false,
                appUpdateInfo -> {
                    int status = appUpdateInfo.installStatus();
                    int availability = appUpdateInfo.updateAvailability();

                    if (status == InstallStatus.DOWNLOADED) {
                        if (mRestartSnackbarController != null) {
                            mRestartSnackbarController.dismiss();
                            mRestartSnackbarController = null;
                        }
                        InAppUpdateRestartScheduler.getInstance().cancelTask();
                        Log.i(
                                TAG,
                                "onMenuItemClicked: Update already downloaded ->"
                                        + " restarting Chrome via completeUpdate().");
                        logAppMenuAction(AppMenuAction.TRIGGER_RESTART);
                        InAppUpdateInstaller.completeUpdate(getOrCreateAppUpdateManager())
                                .addOnFailureListener(e -> onMenuRestartFailed(e, fallback));
                        return;
                    }

                    // If an update download is already in progress, ensure the install
                    // listener is registered to display the restart snackbar upon
                    // completion.
                    if (status == InstallStatus.DOWNLOADING || status == InstallStatus.PENDING) {
                        Log.i(
                                TAG,
                                "onMenuItemClicked: Update already downloading/pending ->"
                                        + " registering listener.");
                        logAppMenuAction(AppMenuAction.ALREADY_DOWNLOADING);
                        registerInstallListener();
                        return;
                    }

                    if (availability == UpdateAvailability.UPDATE_AVAILABLE
                            || InAppUpdatePolicy.isForceUpdate()) {
                        boolean isFlexibleAllowed =
                                InAppUpdatePolicy.isForceUpdate()
                                        || appUpdateInfo.isUpdateTypeAllowed(
                                                AppUpdateOptions.defaultOptions(
                                                        AppUpdateType.FLEXIBLE));
                        if (isFlexibleAllowed) {
                            Log.i(TAG, "onMenuItemClicked: Starting flexible update flow.");
                            if (startFlow(appUpdateInfo, AppUpdateType.FLEXIBLE)) {
                                logAppMenuAction(AppMenuAction.TRIGGER_DOWNLOAD);
                                return;
                            }
                        } else {
                            Log.w(
                                    TAG,
                                    "onMenuItemClicked: Flexible update not allowed by Play Core.");
                        }
                    }
                    Log.i(
                            TAG,
                            "onMenuItemClicked: Update unavailable or ineligible ->"
                                    + " triggering fallback.");
                    triggerFallback(fallback);
                },
                e -> {
                    Log.w(
                            TAG,
                            "Failed to query AppUpdateInfo on menu item click: %s",
                            e.getMessage(),
                            e);
                    triggerFallback(fallback);
                });
    }

    private static void logAppMenuAction(@AppMenuAction int action) {
        RecordHistogram.recordEnumeratedHistogram(
                HISTOGRAM_APP_MENU_ACTION, action, AppMenuAction.COUNT);
    }

    private void triggerFallback(@Nullable Runnable fallback) {
        if (fallback != null) {
            logAppMenuAction(AppMenuAction.INTENT_FALLBACK);
            fallback.run();
        }
    }

    /**
     * Handles a failed {@code completeUpdate()} from the app menu. The pref and metric writes must
     * run regardless of activity state (the listener is not activity-scoped for that reason); only
     * the UI fallback is lifecycle-gated.
     */
    private void onMenuRestartFailed(Exception e, @Nullable Runnable fallback) {
        Log.e(TAG, "completeUpdate() failed on menu click: %s", e.getMessage(), e);
        InAppUpdatePolicy.recordDownloadFailed();
        logAppMenuAction(AppMenuAction.RESTART_FAILED);
        if (fallback != null && !isDestroyedFinishingOrChangingConfigurations()) {
            fallback.run();
        }
    }
}
