// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.media;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;

import androidx.activity.result.ActivityResult;
import androidx.annotation.VisibleForTesting;
import androidx.fragment.app.FragmentActivity;

import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcherProvider;
import org.chromium.chrome.browser.lifecycle.DestroyObserver;
import org.chromium.chrome.browser.lifecycle.StartStopWithNativeObserver;
import org.chromium.chrome.browser.lifecycle.WindowFocusChangedObserver;
import org.chromium.chrome.browser.media.MediaCapturePickerHeadlessFragment.CaptureAction;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.media.capture.ScreenCapture;
import org.chromium.ui.base.WindowAndroid;

/** Stub for the new media capture picker UI. */
@NullMarked
public class MediaCapturePickerInvoker {
    private static final String TAG = "MediaCapture";

    // Upper bound on waiting for host window focus before bringing the tab to front anyway (e.g.
    // another window took focus). The picker's CLOSE transition normally starts well before this;
    // if it hasn't, the tab's window can still stay minimized.
    @VisibleForTesting static final long BRING_TO_FRONT_FOCUS_TIMEOUT_MS = 300;

    /**
     * Shows the new media capture picker UI.
     *
     * @param context The {@link Context} to use.
     * @param params The parameters for showing the media capture picker.
     * @param delegate The delegate to notify of the user's choice.
     */
    public static void show(
            Context context,
            MediaCapturePickerManager.Params params,
            MediaCapturePickerManager.Delegate delegate) {
        MediaCapturePickerDelegate impl =
                ServiceLoaderUtil.maybeCreate(MediaCapturePickerDelegate.class);
        if (impl != null) {
            Activity activity = ContextUtils.activityFromContext(context);
            if (params.webContents.isDestroyed()
                    || delegate.isRequestDestroyed()
                    || MediaCaptureDevicesDispatcherAndroid.isMediaCaptureBlocked(
                            params.webContents)
                    || (activity != null && (activity.isFinishing() || activity.isDestroyed()))) {
                delegate.onCancel();
                return;
            }
            // We should always get a non-null ChromeActivity which is a FragmentActivity.
            // Crash here if this is not true for investigation.
            MediaCapturePickerHeadlessFragment fragment =
                    MediaCapturePickerHeadlessFragment.getInstance(
                            assumeNonNull((FragmentActivity) activity));
            // One prompt per window. Reject before createScreenCaptureIntent().
            if (fragment.hasPendingRequest()) {
                // A capture prompt is already showing, cancel request.
                delegate.onCancel();
                return;
            }
            Intent intent = impl.createScreenCaptureIntent(context, params, delegate);
            if (intent != null) {
                Log.d(
                        TAG,
                        "PickerInvoker: Starting AndroidCapturePrompt for tab/ window/ screen"
                                + " sharing");
                fragment.startAndroidCapturePrompt(
                        (hostActivity, action, result) ->
                                onPickAndroidCapturePrompt(
                                        hostActivity,
                                        action,
                                        result,
                                        params.webContents,
                                        delegate,
                                        impl),
                        intent);
                return;
            }
            Log.e(TAG, "PickerInvoker: Failed to create ScreenCapture Intent, cancel request");
            // The delegate will record pre-show failure in createScreenCaptureIntent() before
            // returning null.
            delegate.onCancel();
            return;
        }
        Log.e(TAG, "PickerInvoker: No PickerDelegate, cancel request");
        MediaCapturePickerManager.recordPreShowFailure(
                MediaCapturePickerManager.PreShowFailure.PICKER_DELEGATE_NULL_ERROR);
        delegate.onCancel();
    }

    private static void onPickAndroidCapturePrompt(
            Activity hostActivity,
            @CaptureAction int action,
            ActivityResult result,
            WebContents webContents,
            MediaCapturePickerManager.Delegate delegate,
            MediaCapturePickerDelegate impl) {
        Log.d(TAG, "PickerInvoker: AndroidCapturePrompt received user action %d", action);
        // Cancel if the user dismissed the prompt or the request/WebContents died, is closing,
        // or became blocked while it was open, so we do not start a projection or arm
        // ScreenCapture with no live requester.
        boolean shouldCancel =
                action == CaptureAction.CAPTURE_CANCELLED
                        || webContents.isDestroyed()
                        || delegate.isRequestDestroyed()
                        || MediaCaptureDevicesDispatcherAndroid.isMediaCaptureBlocked(webContents);
        if (shouldCancel) {
            delegate.onCancel();
            MediaCapturePickerManager.recordResult(MediaCapturePickerManager.Result.CANCELLED);
        } else {
            Tab tab = (action == CaptureAction.CAPTURE_WINDOW) ? impl.getPickedTab() : null;
            if (tab != null) {
                if (tab.isClosing()
                        || tab.isDestroyed()
                        || MediaCaptureDevicesDispatcherAndroid.isMediaCaptureBlocked(
                                tab.getWebContents())) {
                    cancelPickedTabRequest(webContents, delegate, impl);
                    return;
                }
                // User selected from app provided contents, i.e. a tab.
                Log.d(
                        TAG,
                        "PickerInvoker: Tab %d with title '%s' was picked",
                        tab.getId(),
                        tab.getTitle());
                tab.loadIfNeeded(/* forceBackingSize= */ true);
                WebContents pickedTabwebContents = tab.getWebContents();
                // The picked tab comes from picker delegate state, not this request. Don't share
                // it if it's gone or this request's filter excludes it.
                if (pickedTabwebContents == null
                        || pickedTabwebContents.isDestroyed()
                        || MediaCaptureDevicesDispatcherAndroid.isMediaCaptureBlocked(
                                pickedTabwebContents)
                        || delegate.shouldFilterWebContents(pickedTabwebContents)) {
                    cancelPickedTabRequest(webContents, delegate, impl);
                    return;
                }

                // Read the user's audio choice before startAppContentMediaProjection().
                // TODO(crbug.com/574286713): remove the ordering dependency between
                // getPickedTab(), shouldShareAudio() and startAppContentMediaProjection().
                final boolean shouldShareAudio = impl.shouldShareAudio();

                // Bring the tab and its window to front once the picker closes. This is necessary
                // for tabs in a minimized window, or sharing will not be able to start.
                // TODO(crbug.com/454192534): reconsider this behavior when the android system bug
                // is fixed to keep it consistent with desktop Chrome.
                bringTabToFrontAfterPromptCloses(hostActivity, webContents, tab);

                impl.startAppContentMediaProjection(webContents, result);

                Log.d(
                        TAG,
                        "PickerInvoker: call delegate.onPickTab, shareAudio=%b",
                        shouldShareAudio);
                delegate.onPickTab(pickedTabwebContents, shouldShareAudio);
                MediaCapturePickerManager.recordResult(
                        MediaCapturePickerManager.Result.TAB_SELECTED);
            } else {
                // User selected a window or screen.
                Log.d(TAG, "PickerInvoker: A window or screen was picked");
                // Detach any active tab projection session for this WebContents before starting
                // the new window/screen MediaProjection, so the old MediaProjection's onStop()
                // callback will not treat the replacement as a user-initiated stop.
                impl.stopAppContentMediaProjection(webContents);
                if (action == CaptureAction.CAPTURE_SCREEN) {
                    delegate.onPickScreen();
                    MediaCapturePickerManager.recordResult(
                            MediaCapturePickerManager.Result.SCREEN_SELECTED);
                } else {
                    ScreenCapture.onPick(webContents, result);
                    delegate.onPickWindow();
                    MediaCapturePickerManager.recordResult(
                            MediaCapturePickerManager.Result.WINDOW_SELECTED);
                }
            }
        }
        impl.onFinish(webContents);
    }

    private static void cancelPickedTabRequest(
            WebContents webContents,
            MediaCapturePickerManager.Delegate delegate,
            MediaCapturePickerDelegate impl) {
        Log.w(TAG, "PickerInvoker: Picked tab can't be shared, cancel request");
        delegate.onCancel();
        MediaCapturePickerManager.recordResult(MediaCapturePickerManager.Result.CANCELLED);
        impl.onFinish(webContents);
    }

    // TODO(crbug.com/591947354): Remove this deferral once Android unminimizes tasks moved to front
    // before the picker's CLOSE transition starts.
    /**
     * Brings {@code tab} to the front once the system picker has closed.
     *
     * <p>The picker delivers its result before its CLOSE transition starts. A minimized task moved
     * to front before then is folded into that transition and stays minimized, so wait until {@code
     * hostActivity} regains window focus, which happens after the transition starts.
     */
    private static void bringTabToFrontAfterPromptCloses(
            Activity hostActivity, WebContents requestingWebContents, Tab tab) {
        if (!ChromeFeatureList.sMediaCaptureDeferBringTabToFront.isEnabled()) {
            MediaCapturePickerManager.bringTabToFront(hostActivity, tab);
            return;
        }

        // Skip raising another window if the requesting activity is already going away.
        if (hostActivity.isFinishing() || hostActivity.isDestroyed()) {
            Log.d(TAG, "PickerInvoker: skip bringTabToFront because host activity is closing");
            return;
        }

        WindowAndroid tabWindow = tab.getWindowAndroid();
        Activity targetActivity = tabWindow != null ? tabWindow.getActivity().get() : null;
        // No race here: a same-window pick doesn't move another task to front, and a focused host
        // means the picker has already closed.
        if (targetActivity == hostActivity || hostActivity.hasWindowFocus()) {
            MediaCapturePickerManager.bringTabToFront(hostActivity, tab);
            return;
        }

        // Without a lifecycle dispatcher there is no focus signal to wait for, so bring the tab to
        // front right away. Activities extending AsyncInitializationActivity always provide one.
        if (!(hostActivity instanceof ActivityLifecycleDispatcherProvider provider)) {
            MediaCapturePickerManager.bringTabToFront(hostActivity, tab);
            return;
        }

        new DeferredBringToFront(
                        hostActivity, requestingWebContents, tab, provider.getLifecycleDispatcher())
                .start();
    }

    private static final class DeferredBringToFront
            implements WindowFocusChangedObserver, StartStopWithNativeObserver, DestroyObserver {
        private final Activity mHostActivity;
        private final WebContents mRequestingWebContents;
        private final Tab mTab;
        private final ActivityLifecycleDispatcher mDispatcher;
        private boolean mDone;
        private boolean mStopCancelArmed;

        DeferredBringToFront(
                Activity hostActivity,
                WebContents requestingWebContents,
                Tab tab,
                ActivityLifecycleDispatcher dispatcher) {
            mHostActivity = hostActivity;
            mRequestingWebContents = requestingWebContents;
            mTab = tab;
            mDispatcher = dispatcher;
        }

        void start() {
            mDispatcher.register(this);
            // If the host was stopped behind the picker, Android starts it to deliver the result
            // and stops it again in the same message. Ignore stops until the next message so that
            // this one doesn't cancel the deferral.
            PostTask.postTask(TaskTraits.UI_USER_BLOCKING, () -> mStopCancelArmed = true);
            PostTask.postDelayedTask(
                    TaskTraits.UI_USER_BLOCKING,
                    () -> runOnce(/* fromFocus= */ false),
                    BRING_TO_FRONT_FOCUS_TIMEOUT_MS);
        }

        @Override
        public void onWindowFocusChanged(boolean hasFocus) {
            if (hasFocus) {
                runOnce(/* fromFocus= */ true);
            }
        }

        @Override
        public void onStartWithNative() {}

        @Override
        public void onStopWithNative() {
            // Once armed, a stop means the user left the host (e.g. Home, screen lock, or
            // minimize). Cancel so the timeout doesn't raise a window later.
            if (mStopCancelArmed) {
                cancel();
            }
        }

        @Override
        public void onDestroy() {
            cancel();
        }

        private void cancel() {
            mDone = true;
            mDispatcher.unregister(this);
        }

        private void runOnce(boolean fromFocus) {
            if (mDone) return;
            mDone = true;
            mDispatcher.unregister(this);

            boolean targetOrHostGone =
                    mTab.isDestroyed()
                            || mTab.isClosing()
                            || mTab.getWindowAndroid() == null
                            || mRequestingWebContents.isDestroyed()
                            || mHostActivity.isFinishing()
                            || mHostActivity.isDestroyed();
            if (targetOrHostGone) {
                Log.d(TAG, "PickerInvoker: drop deferred bringTabToFront (target or host gone)");
                return;
            }

            Log.d(
                    TAG,
                    "PickerInvoker: deferred bringTabToFront via %s",
                    fromFocus ? "focus" : "timeout");
            MediaCapturePickerManager.bringTabToFront(mHostActivity, mTab);
        }
    }
}
