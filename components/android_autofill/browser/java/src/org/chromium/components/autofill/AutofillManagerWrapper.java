// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.autofill;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.content.ComponentName;
import android.content.Context;
import android.graphics.Rect;
import android.os.Build;
import android.os.Build.VERSION_CODES;
import android.util.SparseArray;
import android.view.View;
import android.view.autofill.AutofillManager;
import android.view.autofill.AutofillValue;
import android.view.autofill.VirtualViewFillInfo;

import androidx.annotation.RequiresApi;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.CollectionUtil;
import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskRunner;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.Contract;
import org.chromium.build.annotations.DoNotInline;
import org.chromium.build.annotations.DoNotStripLogs;
import org.chromium.build.annotations.EnsuresNonNullIf;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.lang.ref.WeakReference;
import java.util.ArrayList;

/** The class to call Android's AutofillManager. */
@NullMarked
public class AutofillManagerWrapper {
    // Don't change TAG, it is used for runtime log.
    // NOTE: As a result of the above, the tag below still references the name of this class from
    // when it was originally developed specifically for Android WebView.
    public static final String TAG = "AwAutofillManager";
    private static final String AWG_PACKAGE_NAME = "com.google.android.gms";

    /** The observer of suggestion window. */
    public interface InputUiObserver {
        void onInputUiShown();
    }

    private static class AutofillInputUiMonitor extends AutofillManager.AutofillCallback {
        private final WeakReference<AutofillManagerWrapper> mManager;

        public AutofillInputUiMonitor(AutofillManagerWrapper manager) {
            mManager = new WeakReference<>(manager);
        }

        @Override
        public void onAutofillEvent(View view, int virtualId, int event) {
            AutofillManagerWrapper manager = mManager.get();
            if (manager == null) return;
            manager.mIsAutofillInputUiShowing = (event == EVENT_INPUT_SHOWN);
            if (event == EVENT_INPUT_SHOWN) manager.notifyInputUiChange();
        }
    }

    private static boolean sIsLoggable;
    // Runs the lookups of the autofill service one at a time, so that they block at most one
    // background thread while they wait for the system.
    private static final TaskRunner sServiceInfoTaskRunner =
            PostTask.createSequencedTaskRunner(TaskTraits.BEST_EFFORT_MAY_BLOCK);
    private String mPackageName = "";
    private @Nullable AutofillManager mAutofillManager;
    // The Activity behind the Context that mAutofillManager was fetched from, if any.
    private @Nullable WeakReference<Activity> mActivityRef;
    private boolean mIsAutofillInputUiShowing;
    private @Nullable AutofillInputUiMonitor mMonitor;
    private volatile boolean mDestroyed;
    private @Nullable ArrayList<WeakReference<InputUiObserver>> mInputUiObservers;
    private @Nullable Runnable mOnServiceInfoUpdated;
    private boolean mHasServiceInfo;
    // Indicates if AwG is the current Android autofill service.
    private boolean mIsAwGCurrentAutofillService;

    @Contract("null -> false")
    public static boolean isEnabled(@Nullable AutofillManager autofillManager) {
        try {
            return autofillManager != null && autofillManager.isEnabled();
        } catch (Exception e) {
            AutofillProviderUMA.recordException(
                    e, AutofillProviderUMA.AutofillManagerMethod.IS_ENABLED);
            return false;
        }
    }

    public static boolean isAutofillSupported(AutofillManager autofillManager) {
        try {
            return autofillManager != null && autofillManager.isAutofillSupported();
        } catch (Exception e) {
            AutofillProviderUMA.recordException(
                    e, AutofillProviderUMA.AutofillManagerMethod.IS_AUTOFILL_SUPPORTED);
            return false;
        }
    }

    private static final class ServiceInfoResult {
        final boolean mSucceeded;
        final @Nullable ComponentName mComponentName;

        private ServiceInfoResult(boolean succeeded, @Nullable ComponentName componentName) {
            mSucceeded = succeeded;
            mComponentName = componentName;
        }

        static ServiceInfoResult failed() {
            return new ServiceInfoResult(/* succeeded= */ false, /* componentName= */ null);
        }

        static ServiceInfoResult succeeded(@Nullable ComponentName componentName) {
            return new ServiceInfoResult(/* succeeded= */ true, componentName);
        }
    }

    @RequiresApi(VERSION_CODES.P)
    private static ServiceInfoResult fetchAutofillServiceComponentName(
            AutofillManager autofillManager) {
        try {
            return ServiceInfoResult.succeeded(autofillManager.getAutofillServiceComponentName());
        } catch (Exception e) {
            AutofillProviderUMA.recordException(
                    e,
                    AutofillProviderUMA.AutofillManagerMethod.GET_AUTOFILL_SERVICE_COMPONENT_NAME);
            return ServiceInfoResult.failed();
        }
    }

    @RequiresApi(VERSION_CODES.P)
    public static @Nullable ComponentName getAutofillServiceComponentName(
            AutofillManager autofillManager) {
        return fetchAutofillServiceComponentName(autofillManager).mComponentName;
    }

    public AutofillManagerWrapper(@Nullable Context context) {
        updateLogStat();
        if (isLoggable()) log("constructor");

        Activity activity = ContextUtils.activityFromContext(context);
        mActivityRef = activity != null ? new WeakReference<>(activity) : null;
        mAutofillManager = retrieveAutofillManager(context);
        if (mAutofillManager == null) {
            if (isLoggable()) log("disabled");
            return;
        }

        updateAutofillServiceInfo();
        mMonitor = new AutofillInputUiMonitor(this);
        try {
            mAutofillManager.registerCallback(mMonitor);
        } catch (Exception e) {
            AutofillProviderUMA.recordException(
                    e, AutofillProviderUMA.AutofillManagerMethod.REGISTER_CALLBACK);
        }
    }

    private static @Nullable AutofillManager retrieveAutofillManager(@Nullable Context context) {
        if (context == null) return null;
        if (context == ContextUtils.getApplicationContext()) {
            if (isLoggable()) log("Created with application context.");
        }
        return context.getSystemService(AutofillManager.class);
    }

    private void updateAutofillServiceInfo() {
        if (mAutofillManager == null || Build.VERSION.SDK_INT < Build.VERSION_CODES.P) {
            mPackageName = "";
            mIsAwGCurrentAutofillService = false;
            return;
        }
        if (AndroidAutofillFeatures.ANDROID_AUTOFILL_FETCH_SERVICE_INFO_ASYNC.isEnabled()) {
            mHasServiceInfo = false;
            updateAutofillServiceInfoAsync();
            return;
        }
        applyAutofillServiceInfo(fetchAutofillServiceComponentName(mAutofillManager));
    }

    @RequiresApi(VERSION_CODES.P)
    private void updateAutofillServiceInfoAsync() {
        WeakReference<AutofillManagerWrapper> weakSelf = new WeakReference<>(this);
        sServiceInfoTaskRunner.execute(() -> fetchAutofillServiceInfoInBackground(weakSelf));
    }

    @RequiresApi(VERSION_CODES.P)
    private static void fetchAutofillServiceInfoInBackground(
            WeakReference<AutofillManagerWrapper> weakSelf) {
        if (isDestroyed(weakSelf)) return;
        ServiceInfoResult result = fetchAutofillServiceComponentNameFromAppContext();
        PostTask.postTask(
                TaskTraits.UI_DEFAULT, () -> onAutofillServiceInfoFetched(weakSelf, result));
    }

    @RequiresApi(VERSION_CODES.P)
    private static ServiceInfoResult fetchAutofillServiceComponentNameFromAppContext() {
        // getAutofillServiceComponentName() returns the user's autofill service regardless of
        // which Context the AutofillManager came from. Query the application's AutofillManager,
        // so that this task doesn't keep an Activity's AutofillManager alive while it is queued or
        // blocked.
        AutofillManager autofillManager =
                ContextUtils.getApplicationContext().getSystemService(AutofillManager.class);
        return autofillManager != null
                ? fetchAutofillServiceComponentName(autofillManager)
                : ServiceInfoResult.failed();
    }

    private static void onAutofillServiceInfoFetched(
            WeakReference<AutofillManagerWrapper> weakSelf, ServiceInfoResult result) {
        AutofillManagerWrapper wrapper = weakSelf.get();
        if (wrapper == null || wrapper.mDestroyed) return;
        wrapper.applyAutofillServiceInfo(result);
    }

    private static boolean isDestroyed(WeakReference<AutofillManagerWrapper> wrapperRef) {
        AutofillManagerWrapper wrapper = wrapperRef.get();
        return wrapper == null || wrapper.mDestroyed;
    }

    private void applyAutofillServiceInfo(ServiceInfoResult result) {
        String previousPackageName = mPackageName;
        if (result.mComponentName != null) {
            mPackageName = result.mComponentName.getPackageName();
            mIsAwGCurrentAutofillService = AWG_PACKAGE_NAME.equals(mPackageName);
            if (!mPackageName.equals(previousPackageName)) {
                AutofillProviderUMA.logCurrentProvider(mPackageName);
            }
        } else {
            mPackageName = "";
            mIsAwGCurrentAutofillService = false;
        }
        if (!result.mSucceeded) return;
        mHasServiceInfo = true;
        notifyServiceInfoUpdated();
    }

    private void notifyServiceInfoUpdated() {
        Runnable callback = mOnServiceInfoUpdated;
        if (callback != null) {
            callback.run();
        }
    }

    /** Returns whether autofill service info has finished loading. */
    boolean hasServiceInfo() {
        return mHasServiceInfo;
    }

    /** Sets a callback invoked on the UI thread when autofill service info finishes loading. */
    void setOnServiceInfoUpdated(@Nullable Runnable callback) {
        mOnServiceInfoUpdated = callback;
    }

    /**
     * Returns whether the {@link AutofillManager} should be fetched again from {@code context}:
     * either this wrapper was created without an {@link Activity}, is disabled, and {@code context}
     * now wraps one (e.g. after {@link
     * android.content.MutableContextWrapper#setBaseContext(Context)}), or {@code context} now wraps
     * a different {@link Activity} than the one the manager was last fetched from (e.g. after the
     * app recreated its Activity and moved a retained WebView to the new one). In the latter case
     * the old manager may still look enabled, but the framework ignores its events once its
     * Activity is gone.
     */
    public boolean canRefetch(@Nullable Context context) {
        if (mDestroyed) return false;
        Activity activity = ContextUtils.activityFromContext(context);
        if (activity == null) return false;
        return mActivityRef == null ? !isEnabled(mAutofillManager) : activity != mActivityRef.get();
    }

    /**
     * Fetches the {@link AutofillManager} from {@code context} again if {@link
     * #canRefetch(Context)}. Runs at most once per {@link Activity}.
     *
     * <p>Does not register {@link AutofillInputUiMonitor} on the new {@link AutofillManager}, since
     * an {@link AutofillManager} supports only one callback and the app may have registered its
     * own. Consequently, {@link InputUiObserver#onInputUiShown()} will not fire for dropdown or
     * inline suggestions on the refetched manager (so those sessions skip {@code
     * Autofill.WebView.KeyMetrics.FillingAcceptance.*} and record fills under {@code
     * NO_SUGGESTION_FORM_AUTOFILLED_*} in {@code Autofill.WebView.AutofillSession}, while {@code
     * FillingAssistance2.*} and {@code FillAfterInteraction2.*} remain unaffected).
     *
     * @return whether {@code mAutofillManager} was replaced with a different instance.
     */
    public boolean refetch(@Nullable Context context) {
        if (!canRefetch(context)) return false;
        Activity activity = ContextUtils.activityFromContext(context);
        if (activity == null) return false;
        @Nullable Activity previousActivity = mActivityRef != null ? mActivityRef.get() : null;
        mActivityRef = new WeakReference<>(activity);
        @Nullable AutofillManager autofillManager = retrieveAutofillManager(context);
        if (autofillManager == null || autofillManager == mAutofillManager) return false;
        if (isLoggable()) log("refetch: replacing AutofillManager after moving to an Activity");
        // When an Activity is recreated, the new Activity's AutofillManager restores the old one's
        // session, so only cancel the session if the previous Activity is still alive.
        if (previousActivity != null && !previousActivity.isDestroyed()) cancel();
        resetMonitoring();
        boolean hadManager = mAutofillManager != null;
        mAutofillManager = autofillManager;
        // getAutofillServiceComponentName() returns the user's autofill service regardless of which
        // Context the AutofillManager came from and blocks the UI thread on an IPC. Only query it
        // here if the constructor had no AutofillManager to query it from.
        if (!hadManager) {
            updateAutofillServiceInfo();
        }
        return true;
    }

    public String getPackageName() {
        return mPackageName;
    }

    public void notifyVirtualValueChanged(View parent, int childId, AutofillValue value) {
        if (isDisabled() || checkAndWarnIfDestroyed()) return;
        if (isLoggable()) log("notifyVirtualValueChanged");
        try {
            mAutofillManager.notifyValueChanged(parent, childId, value);
        } catch (Exception e) {
            AutofillProviderUMA.recordException(
                    e, AutofillProviderUMA.AutofillManagerMethod.NOTIFY_VALUE_CHANGED);
        }
    }

    public void commit(int submissionSource) {
        if (isDisabled() || checkAndWarnIfDestroyed()) return;
        if (isLoggable()) log("commit source:" + submissionSource);
        try {
            mAutofillManager.commit();
        } catch (Exception e) {
            AutofillProviderUMA.recordException(
                    e, AutofillProviderUMA.AutofillManagerMethod.COMMIT);
        }
    }

    public void cancel() {
        if (isDisabled() || checkAndWarnIfDestroyed()) return;
        if (isLoggable()) log("cancel");
        try {
            mAutofillManager.cancel();
        } catch (Exception e) {
            AutofillProviderUMA.recordException(
                    e, AutofillProviderUMA.AutofillManagerMethod.CANCEL);
        }
    }

    public void notifyVirtualViewsReady(
            View parent, SparseArray<VirtualViewFillInfo> viewFillInfos) {
        // notifyVirtualViewsReady was added in Android U.
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.UPSIDE_DOWN_CAKE) return;
        if (isDisabled() || checkAndWarnIfDestroyed()) return;
        if (isLoggable()) log("notifyVirtualViewsReady");
        try {
            mAutofillManager.notifyVirtualViewsReady(parent, viewFillInfos);
        } catch (Exception e) {
            AutofillProviderUMA.recordException(
                    e, AutofillProviderUMA.AutofillManagerMethod.NOTIFY_VIRTUAL_VIEWS_READY);
        }
    }

    public void notifyVirtualViewEntered(View parent, int childId, Rect absBounds) {
        // Log warning only when the autofill is triggered.
        if (isDisabled()) {
            Log.w(TAG, "Autofill is disabled: AutofillManager isn't available in given Context.");
            return;
        }
        if (checkAndWarnIfDestroyed()) return;
        if (isLoggable()) log("notifyVirtualViewEntered");
        try {
            mAutofillManager.notifyViewEntered(parent, childId, absBounds);
        } catch (Exception e) {
            AutofillProviderUMA.recordException(
                    e, AutofillProviderUMA.AutofillManagerMethod.NOTIFY_VIEW_ENTERED);
        }
    }

    @RequiresApi(VERSION_CODES.TIRAMISU)
    public boolean showAutofillDialog(View parent, int childId) {
        // Log warning only when the autofill is triggered.
        if (isDisabled()) {
            Log.w(TAG, "Autofill is disabled: AutofillManager isn't available in given Context.");
            return false;
        }
        if (checkAndWarnIfDestroyed()) return false;
        if (isLoggable()) log("showAutofillDialog");
        try {
            return mAutofillManager.showAutofillDialog(parent, childId);
        } catch (Exception e) {
            AutofillProviderUMA.recordException(
                    e, AutofillProviderUMA.AutofillManagerMethod.SHOW_AUTOFILL_DIALOG);
            return false;
        }
    }

    public void notifyVirtualViewExited(View parent, int childId) {
        if (isDisabled() || checkAndWarnIfDestroyed()) return;
        if (isLoggable()) log("notifyVirtualViewExited");
        try {
            mAutofillManager.notifyViewExited(parent, childId);
        } catch (Exception e) {
            AutofillProviderUMA.recordException(
                    e, AutofillProviderUMA.AutofillManagerMethod.NOTIFY_VIEW_EXITED);
        }
    }

    public void notifyVirtualViewVisibilityChanged(View parent, int childId, boolean isVisible) {
        // `notifyViewVisibilityChanged` was added in API level 27.
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O_MR1) return;
        if (isDisabled() || checkAndWarnIfDestroyed()) return;
        if (isLoggable()) log("notifyVirtualViewVisibilityChanged");
        try {
            mAutofillManager.notifyViewVisibilityChanged(parent, childId, isVisible);
        } catch (Exception e) {
            AutofillProviderUMA.recordException(
                    e, AutofillProviderUMA.AutofillManagerMethod.NOTIFY_VIEW_VISIBILITY_CHANGED);
        }
    }

    public void requestAutofill(View parent, int virtualId, Rect absBounds) {
        if (isDisabled() || checkAndWarnIfDestroyed()) return;
        if (isLoggable()) log("requestAutofill");
        try {
            mAutofillManager.requestAutofill(parent, virtualId, absBounds);
        } catch (Exception e) {
            AutofillProviderUMA.recordException(
                    e, AutofillProviderUMA.AutofillManagerMethod.REQUEST_AUTOFILL);
        }
    }

    public boolean isAutofillInputUiShowing() {
        if (isDisabled() || checkAndWarnIfDestroyed()) return false;
        if (isLoggable()) log("isAutofillInputUiShowing: " + mIsAutofillInputUiShowing);
        return mIsAutofillInputUiShowing;
    }

    public void destroy() {
        // Unlike other methods, this also runs for disabled AutofillManagers: the callback may
        // still be registered, and refetch() must not bring a destroyed wrapper back.
        if (mDestroyed) return;
        if (isLoggable()) log("destroy");
        resetMonitoring();
        mOnServiceInfoUpdated = null;
        mAutofillManager = null;
        mDestroyed = true;
    }

    /** Stops monitoring the autofill UI of the current AutofillManager. */
    private void resetMonitoring() {
        mIsAutofillInputUiShowing = false;
        if (mAutofillManager == null || mMonitor == null) return;
        try {
            // The binder in the autofill service side might already be dropped,
            // unregisterCallback() will cause various exceptions in this
            // scenario (see crbug.com/1078337), catching RuntimeException here prevents crash.
            mAutofillManager.unregisterCallback(mMonitor);
        } catch (Exception e) {
            AutofillProviderUMA.recordException(
                    e, AutofillProviderUMA.AutofillManagerMethod.UNREGISTER_CALLBACK);
        } finally {
            mMonitor = null;
        }
    }

    @EnsuresNonNullIf(value = "mAutofillManager", result = false)
    public boolean isDisabled() {
        return mDestroyed || !isEnabled(mAutofillManager);
    }

    /**
     * Only work for Android P and beyond. Always return false for Android O.
     *
     * @return if the Autofill with Google is the current autofill service.
     */
    public boolean isAwGCurrentAutofillService() {
        return mIsAwGCurrentAutofillService;
    }

    private boolean checkAndWarnIfDestroyed() {
        if (mDestroyed) {
            Log.w(
                    TAG,
                    "Application attempted to call on a destroyed AutofillManagerWrapper",
                    new Throwable());
        }
        return mDestroyed;
    }

    public void addInputUiObserver(InputUiObserver observer) {
        if (observer == null) return;
        if (mInputUiObservers == null) {
            mInputUiObservers = new ArrayList<>();
        }
        mInputUiObservers.add(new WeakReference<>(observer));
    }

    public void removeInputUiObserver(InputUiObserver observer) {
        if (observer == null || mInputUiObservers == null) return;
        mInputUiObservers.removeIf(observerRef -> observerRef.get() == observer);
    }

    @VisibleForTesting
    public void notifyInputUiChange() {
        assumeNonNull(mInputUiObservers);
        for (InputUiObserver observer : CollectionUtil.strengthen(mInputUiObservers)) {
            observer.onInputUiShown();
        }
    }

    public void notifyNewSessionStarted(boolean hasServerPrediction) {
        updateLogStat();
        if (isLoggable()) log("Session starts, has server prediction = " + hasServerPrediction);
    }

    public void onServerPredictionsAvailable() {
        if (isLoggable()) log("Server predictions available");
    }

    /** Always check isLoggable() before call this method. */
    public static void log(String log) {
        // Log.i() instead of Log.d() is used here because Log.d() is stripped out in release build.
        Log.i(TAG, log);
    }

    public static boolean isLoggable() {
        return sIsLoggable;
    }

    @DoNotStripLogs
    @DoNotInline
    private static void updateLogStat() {
        // Use 'setprop log.tag.AwAutofillManager DEBUG' to enable the log at runtime.
        // NOTE: See the comment on TAG above for why this is still AwAutofillManager.
        // Check the system setting directly.
        sIsLoggable = Log.isLoggable(TAG, Log.DEBUG);
    }
}
