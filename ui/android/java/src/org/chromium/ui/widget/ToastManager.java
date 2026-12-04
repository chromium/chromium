// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.widget;

import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.text.TextUtils;

import androidx.annotation.RequiresApi;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.JNINamespace;

import org.chromium.base.Callback;
import org.chromium.base.ResettersForTesting;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.Iterator;
import java.util.PriorityQueue;

/**
 * Manages Android toasts based on their priorities.
 * <ul>
 * <li>Queues the requested toasts and shows them one by one in the order of the requested
 *     time if they have the same priority.</li>
 * <li>Shows the toast with high priority ahead of other queued normal priority ones.</li>
 * <li>Does not show the requested one again if it is already in the queue or currently
 *     showing. Toasts of same text content are regarded as duplicated.</li>
 * </ul>
 */
@JNINamespace("ui")
@NullMarked
public class ToastManager {
    private static final int DURATION_SHORT_MS = 2000;
    private static final int DURATION_LONG_MS = 3500;
    private static final long DURATION_BETWEEN_TOASTS_MS = 500;
    private static @Nullable ToastManager sInstance;

    // A queue for toasts waiting to be shown.
    private final PriorityQueue<Toast> mToastQueue =
            new PriorityQueue<>((toast1, toast2) -> toast1.getPriority() - toast2.getPriority());

    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private final Runnable mShowNextToastRunnable = this::showNextToast;

    // Handles toast events per SDK version.
    private interface ToastEvent {
        void onShow(Toast toast, int showToken);

        void onCancel();
    }

    private final ToastEvent mToastEvent;

    // Toast currently showing. {@code null} if none is showing.
    private @Nullable Toast mToast;
    private int mShowToken;

    static ToastManager getInstance() {
        if (sInstance == null) sInstance = new ToastManager();
        return sInstance;
    }

    /** Override the toast manager for use in testing. */
    public static void setInstanceForTesting(ToastManager manager) {
        ToastManager previousManager = sInstance;
        sInstance = manager;
        ResettersForTesting.register(() -> sInstance = previousManager);
    }

    private ToastManager() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) {
            mToastEvent = new ToastEventPreR(this::scheduleNextToast);
        } else {
            mToastEvent = new ToastEventR(this::onToastHidden);
        }
    }

    /**
     * Request to show a toast.
     *
     * @param toast {@link Toast} object to show.
     */
    public void requestShow(Toast toast) {
        if (toast == null || isDuplicatedToast(toast)) return;
        ResettersForTesting.register(this::resetInternalForTesting);

        mToastQueue.add(toast);

        if (getCurrentToast() == null) showNextToast();
    }

    /**
     * Cancel a toast if it is showing now, or removes it from the queue if found in it.
     * @param toast {@link Toast} to cancel.
     */
    public void cancel(Toast toast) {
        if (toast == getCurrentToast()) {
            cancelAndShowNextToast();
        } else {
            Iterator it = mToastQueue.iterator();
            Toast toastToRemove = null;
            while (it.hasNext()) {
                Toast t = (Toast) it.next();
                if (isSameToast(t, toast)) {
                    toastToRemove = t;
                    break;
                }
            }
            if (toastToRemove != null) mToastQueue.remove(toastToRemove);
        }
    }

    @VisibleForTesting
    @Nullable Toast getCurrentToast() {
        return mToast;
    }

    /** Check if we already have the same Toast object showing on the screen or in the queue. */
    private boolean isDuplicatedToast(Toast toast) {
        assert toast != null;
        Toast ct = getCurrentToast();
        if (ct != null && isSameToast(ct, toast)) {
            return true;
        }

        Iterator it = mToastQueue.iterator();
        while (it.hasNext()) {
            Toast t = (Toast) it.next();
            if (isSameToast(t, toast)) {
                return true;
            }
        }
        return false;
    }

    private static boolean isSameToast(Toast a, Toast b) {
        return a == b || (b.getText() != null && TextUtils.equals(a.getText(), b.getText()));
    }

    private void onToastHidden(int showToken) {
        if (showToken != mShowToken) return;
        scheduleNextToast();
    }

    private void scheduleNextToast() {
        mHandler.removeCallbacks(mShowNextToastRunnable);
        mHandler.postDelayed(mShowNextToastRunnable, DURATION_BETWEEN_TOASTS_MS);
    }

    private void showNextToast() {
        mHandler.removeCallbacks(mShowNextToastRunnable);
        mToast = mToastQueue.poll(); // Retrieves and removes head of the queue.
        if (mToast != null) {
            int showToken = ++mShowToken;
            mToast.getAndroidToast().show();
            mToastEvent.onShow(mToast, showToken);
        }
    }

    private void cancelAndShowNextToast() {
        assert mToast != null : "Current toast cannot be null";
        mToast.getAndroidToast().cancel();
        mToast = null;
        mToastEvent.onCancel();
    }

    private static class ToastEventPreR implements ToastEvent {
        private final Handler mHandler = new Handler();
        private final Runnable mPostToastRunnable;

        ToastEventPreR(Runnable finishRunnable) {
            mPostToastRunnable = finishRunnable;
        }

        @Override
        public void onShow(Toast toast, int showToken) {
            int durationMs =
                    (toast.getDuration() == Toast.LENGTH_SHORT)
                            ? DURATION_SHORT_MS
                            : DURATION_LONG_MS;
            mHandler.postDelayed(mPostToastRunnable, durationMs);
        }

        @Override
        public void onCancel() {
            mHandler.removeCallbacks(mPostToastRunnable);
            mPostToastRunnable.run();
        }
    }

    @RequiresApi(Build.VERSION_CODES.R)
    private static class ToastEventR implements ToastEvent {
        private final Callback<Integer> mFinishCallback;

        ToastEventR(Callback<Integer> finishCallback) {
            mFinishCallback = finishCallback;
        }

        @Override
        public void onShow(Toast toast, int showToken) {
            toast.getAndroidToast()
                    .addCallback(
                            new android.widget.Toast.Callback() {
                                @Override
                                public void onToastHidden() {
                                    toast.getAndroidToast().removeCallback(this);
                                    mFinishCallback.onResult(showToken);
                                }
                            });
        }

        @Override
        public void onCancel() {
            // On R+, Callback#onToastHidden handles |showNextToast| when canceled.
        }
    }

    /**
     * Resets ToastManager state to initial state. Cancels the current toast if present,
     * and clears the queue. This prevernts a test running a toast from interfering another one.
     */
    public static void resetForTesting() {
        getInstance().resetInternalForTesting(); // IN-TEST
    }

    private void resetInternalForTesting() {
        mToastQueue.clear();
        if (mToast != null) cancel(mToast);
        mHandler.removeCallbacksAndMessages(null);
        ++mShowToken;
    }

    boolean isShowingForTesting() {
        return mToast != null;
    }
}
