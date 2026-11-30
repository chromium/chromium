// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.test.util;

import android.app.Activity;
import android.os.Bundle;
import android.view.ViewGroup;

import androidx.fragment.app.Fragment;
import androidx.fragment.app.FragmentManager;
import androidx.fragment.app.FragmentTransaction;

import org.chromium.base.Log;
import org.chromium.base.ThreadUtils;
import org.chromium.base.ui.KeyboardUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.widget.ChromePopupWindow;

import java.util.LinkedHashSet;
import java.util.Set;

/**
 * Stateless helper that scrubs a live BlankUiTestActivity back to its initial empty state between
 * batched tests.
 */
@NullMarked
final class BlankUiStateResetter {
    private static final String TAG = "AutoResetBlankUi";

    private BlankUiStateResetter() {}

    /**
     * Resets the Activity back to the state of a freshly launched BlankUiTestActivity.
     *
     * @return whether the Activity was reset.
     */
    static boolean reset(BlankUiTestActivity activity, FragmentTracker fragmentTracker) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> resetActivityOnUiThread(activity, fragmentTracker));
    }

    static FragmentTracker attachFragmentTrackerOnUiThread(BlankUiTestActivity activity) {
        ThreadUtils.assertOnUiThread();
        FragmentTracker fragmentTracker = new FragmentTracker();
        activity.getSupportFragmentManager()
                .registerFragmentLifecycleCallbacks(fragmentTracker, /* recursive= */ false);
        return fragmentTracker;
    }

    /** Dismisses popups the test left open, including on Activities about to be finished. */
    static void dismissPopups() {
        int dismissedPopups =
                ThreadUtils.runOnUiThreadBlocking(ChromePopupWindow::dismissAllPopupsForTesting);
        if (dismissedPopups > 0) {
            Log.w(TAG, "Dismissed %d lingering ChromePopupWindow(s)", dismissedPopups);
        }
    }

    static boolean isAlive(Activity activity) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> !activity.isFinishing() && !activity.isDestroyed());
    }

    private static boolean resetActivityOnUiThread(
            BlankUiTestActivity activity, FragmentTracker fragmentTracker) {
        ThreadUtils.assertOnUiThread();
        activity.setTouchEventCallback(null);
        activity.setKeyEventCallback(null);
        activity.getModalDialogManager().dismissAllDialogs(DialogDismissalCause.UNKNOWN);
        KeyboardUtils.hideAndroidSoftKeyboard(activity.getWindow().getDecorView());

        if (!removeFragmentsOnUiThread(activity, fragmentTracker)) {
            return false;
        }

        ViewGroup content = activity.findViewById(android.R.id.content);
        content.removeAllViews();
        return true;
    }

    private static boolean removeFragmentsOnUiThread(
            BlankUiTestActivity activity, FragmentTracker fragmentTracker) {
        ThreadUtils.assertOnUiThread();
        FragmentManager fragmentManager = activity.getSupportFragmentManager();
        if (fragmentManager.isStateSaved()) {
            // Fragment transactions are not allowed, e.g. the Activity was stopped.
            return false;
        }
        fragmentManager.popBackStackImmediate(null, FragmentManager.POP_BACK_STACK_INCLUSIVE);
        // getFragments() does not return detached Fragments, which would otherwise stay in the
        // FragmentManager (and keep observing state) for the rest of the class.
        Set<Fragment> fragments = new LinkedHashSet<>(fragmentManager.getFragments());
        for (Fragment fragment : fragmentTracker.mFragments) {
            if (fragment.isDetached() && !fragment.isRemoving()) fragments.add(fragment);
        }
        if (!fragments.isEmpty()) {
            FragmentTransaction transaction = fragmentManager.beginTransaction();
            for (Fragment fragment : fragments) {
                transaction.remove(fragment);
            }
            transaction.commitNow();
        }
        return true;
    }

    /** Tracks the top-level Fragments of a FragmentManager from creation to destruction. */
    static final class FragmentTracker extends FragmentManager.FragmentLifecycleCallbacks {
        private final Set<Fragment> mFragments = new LinkedHashSet<>();

        @Override
        public void onFragmentCreated(
                FragmentManager fragmentManager,
                Fragment fragment,
                @Nullable Bundle savedInstanceState) {
            mFragments.add(fragment);
        }

        @Override
        public void onFragmentDestroyed(FragmentManager fragmentManager, Fragment fragment) {
            mFragments.remove(fragment);
        }
    }
}
