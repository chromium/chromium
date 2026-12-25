// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.xr.scenecore;

import android.app.Activity;

import androidx.annotation.MainThread;
import androidx.xr.scenecore.Entity;
import androidx.xr.scenecore.Scene;

import org.chromium.base.ActivityLifecycleCallbacksAdapter;
import org.chromium.base.Callback;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/**
 * Prevents the main panel from disappearing when an activity returns to Home Space Mode after being
 * paused in Full Space Mode.
 *
 * <p>SceneCore derives the spatial continuity hint from the key entity. While another activity
 * covers this one, the system may detach its scene, and the hint can then hold an invalid (NaN)
 * pose until the scene is re-attached. Applying that hint makes the main panel disappear. This
 * class clears the hint for the affected switch to Home Space Mode by temporarily unsetting the key
 * entity, so that the system chooses the pose itself. See https://crbug.com/599785944.
 */
@NullMarked
class XrSpatialContinuityHintHelper {
    private final Activity mActivity;
    private final Scene mScene;
    private final NonNullObservableSupplier<Boolean> mIsFullSpaceModeSupplier;
    private final Callback<Boolean> mOnSpaceModeChanged = this::onSpaceModeChanged;
    private final ActivityLifecycleCallbacksAdapter mLifecycleCallbacks =
            new ActivityLifecycleCallbacksAdapter() {
                @Override
                public void onActivityPaused(Activity activity) {
                    if (mIsFullSpaceModeSupplier.get()) mWasPausedInFullSpaceMode = true;
                }
            };

    // Whether the activity has been paused since it last entered Full Space Mode.
    private boolean mWasPausedInFullSpaceMode;
    // The key entity to restore once the switch to Home Space Mode completes.
    private @Nullable Entity mKeyEntityToRestore;

    /**
     * @param activity The activity that owns the scene.
     * @param scene The scene whose key entity provides the hint.
     * @param isFullSpaceModeSupplier Supplies whether the activity is in Full Space Mode.
     */
    XrSpatialContinuityHintHelper(
            Activity activity,
            Scene scene,
            NonNullObservableSupplier<Boolean> isFullSpaceModeSupplier) {
        mActivity = activity;
        mScene = scene;
        mIsFullSpaceModeSupplier = isFullSpaceModeSupplier;
        mActivity.registerActivityLifecycleCallbacks(mLifecycleCallbacks);
        mIsFullSpaceModeSupplier.addSyncObserver(mOnSpaceModeChanged);
    }

    /** Clears the hint if it may be invalid. Call right before requesting Home Space Mode. */
    @MainThread
    void onBeforeHomeSpaceModeRequest() {
        if (!mWasPausedInFullSpaceMode) return;
        Entity keyEntity = mScene.getKeyEntity();
        if (keyEntity == null) return;
        mKeyEntityToRestore = keyEntity;
        mScene.setKeyEntity(null);
    }

    /**
     * Drops the key entity saved for restoring. Call when the key entity is set explicitly, as that
     * takes precedence.
     */
    @MainThread
    void onKeyEntityOverridden() {
        mKeyEntityToRestore = null;
    }

    /** Stops observing the activity and the space mode. */
    void destroy() {
        mActivity.unregisterActivityLifecycleCallbacks(mLifecycleCallbacks);
        mIsFullSpaceModeSupplier.removeObserver(mOnSpaceModeChanged);
        mKeyEntityToRestore = null;
    }

    private void onSpaceModeChanged(boolean isFullSpaceMode) {
        if (isFullSpaceMode) return;
        mWasPausedInFullSpaceMode = false;
        if (mKeyEntityToRestore == null) return;
        mScene.setKeyEntity(mKeyEntityToRestore);
        mKeyEntityToRestore = null;
    }
}
