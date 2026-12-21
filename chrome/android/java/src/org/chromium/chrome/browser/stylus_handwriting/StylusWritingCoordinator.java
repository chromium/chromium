// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.stylus_handwriting;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;

import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.WindowFocusChangedObserver;
import org.chromium.chrome.browser.tab.CurrentTabObserver;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.components.stylus_handwriting.StylusWritingController;
import org.chromium.components.stylus_handwriting.StylusWritingSettingsState;

/**
 * This class coordinates the Tab events and Window focus events required for Stylus handwriting.
 */
@NullMarked
public class StylusWritingCoordinator implements WindowFocusChangedObserver {
    private final Activity mActivity;
    private final CurrentTabObserver mCurrentTabObserver;
    private final ActivityLifecycleDispatcher mLifecycleDispatcher;
    private final StylusWritingController mStylusWritingController;
    private boolean mIsDestroyed;
    private boolean mObserverRegistered;

    public StylusWritingCoordinator(
            Activity activity,
            ActivityLifecycleDispatcher lifecycleDispatcher,
            NullableObservableSupplier<Tab> activityTabProvider) {
        mActivity = activity;
        mStylusWritingController = new StylusWritingController(mActivity.getApplicationContext());
        if (ChromeFeatureList.sOffloadStartupSettingsObservers.isEnabled()) {
            // StylusWritingSettingsState is @AnyThread; initialize its ContentObserver and initial
            // Settings reads off the UI thread so activityStart skips synchronous Binder IPCs.
            PostTask.postTask(
                    TaskTraits.USER_VISIBLE_MAY_BLOCK,
                    () -> {
                        StylusWritingSettingsState state = StylusWritingSettingsState.getInstance();
                        PostTask.postTask(
                                TaskTraits.UI_USER_VISIBLE,
                                () -> {
                                    if (mIsDestroyed) return;
                                    state.registerObserver(mStylusWritingController);
                                    mObserverRegistered = true;
                                });
                    });
        } else {
            StylusWritingSettingsState.getInstance().registerObserver(mStylusWritingController);
            mObserverRegistered = true;
        }

        lifecycleDispatcher.register(this);
        mLifecycleDispatcher = lifecycleDispatcher;
        mCurrentTabObserver =
                new CurrentTabObserver(
                        activityTabProvider,
                        new TabObserver() {
                            @Override
                            public void onContentChanged(Tab tab) {
                                if (tab.getWebContents() == null) return;
                                mStylusWritingController.onWebContentsChanged(tab.getWebContents());
                                assumeNonNull(tab.getContentView())
                                        .setStylusWritingIconSupplier(
                                                mStylusWritingController::resolvePointerIcon);
                            }
                        },
                        /* swap Callback */
                        tab -> {
                            if (tab == null || tab.getWebContents() == null) return;
                            mStylusWritingController.onWebContentsChanged(tab.getWebContents());
                            assumeNonNull(tab.getContentView())
                                    .setStylusWritingIconSupplier(
                                            mStylusWritingController::resolvePointerIcon);
                        });
    }

    public void destroy() {
        mIsDestroyed = true;
        if (mObserverRegistered) {
            StylusWritingSettingsState.getInstance().unregisterObserver(mStylusWritingController);
            mObserverRegistered = false;
        }
        mStylusWritingController.destroy();
        mLifecycleDispatcher.unregister(this);
        mCurrentTabObserver.destroy();
    }

    boolean isObserverRegisteredForTesting() {
        return mObserverRegistered;
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        mStylusWritingController.onWindowFocusChanged(hasFocus);
    }
}
