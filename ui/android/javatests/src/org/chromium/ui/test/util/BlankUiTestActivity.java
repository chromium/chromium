// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.test.util;

import android.content.Context;
import android.content.SharedPreferences;
import android.content.res.Configuration;
import android.os.Bundle;
import android.view.KeyEvent;
import android.view.MotionEvent;

import androidx.annotation.LayoutRes;
import androidx.annotation.StyleRes;
import androidx.appcompat.app.AppCompatActivity;
import androidx.appcompat.app.AppCompatDelegate;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.browser_ui.modaldialog.AppModalPresenter;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogManagerHolder;

/** Simplified activity to test UI components without Chrome browser initialization and natives. */
public class BlankUiTestActivity extends AppCompatActivity implements ModalDialogManagerHolder {
    private static int sTestTheme;
    private static int sTestLayout;
    private static @Nullable Boolean sTestNightMode;

    private final ModalDialogManager mModalDialogManager =
            new ModalDialogManager(new AppModalPresenter(this), ModalDialogType.APP);

    private Callback<MotionEvent> mMotionEventCallback;
    private Callback<KeyEvent> mKeyEventCallback;
    private volatile boolean mRequestedOrientationChanged;

    @Override
    protected void attachBaseContext(Context newBase) {
        super.attachBaseContext(newBase);
        if (sTestNightMode != null) {
            Configuration config = new Configuration();
            config.uiMode =
                    sTestNightMode
                            ? Configuration.UI_MODE_NIGHT_YES
                            : Configuration.UI_MODE_NIGHT_NO;
            // Apply in attachBaseContext() so later configuration changes (e.g. freeform window
            // bounds updates on desktop) preserve the overridden night mode.
            applyOverrideConfiguration(config);
        }
    }

    @Override
    public void onCreate(@Nullable Bundle savedInstanceState) {
        if (sTestNightMode != null) {
            // Keep AppCompatDelegate insulated from later default night mode changes.
            getDelegate()
                    .setLocalNightMode(
                            sTestNightMode
                                    ? AppCompatDelegate.MODE_NIGHT_YES
                                    : AppCompatDelegate.MODE_NIGHT_NO);
        }
        super.onCreate(savedInstanceState);

        if (sTestTheme != 0) {
            setTheme(sTestTheme);
        }
        if (sTestLayout != 0) {
            setContentView(sTestLayout);
        }
    }

    @Override
    public void onDestroy() {
        mModalDialogManager.destroy();
        super.onDestroy();
    }

    /** Required to make preference fragments use InMemorySharedPreferences in tests. */
    @Override
    public SharedPreferences getSharedPreferences(String name, int mode) {
        return ContextUtils.getApplicationContext().getSharedPreferences(name, mode);
    }

    /**
     * Set the base theme for the dummy activity. Note that you can also call mActivity.setTheme()
     * in test code later if you want to set theme after activity launched.
     * @param resid The style resource describing the theme.
     */
    public static void setTestTheme(@StyleRes int resid) {
        sTestTheme = resid;
    }

    /**
     * Set the activity content from a layout resource. Note that you can also call
     * mActivity.setContentView() in test code later if you want to set content view after activity
     * launched.
     * @param layoutResID Resource ID to be inflated.
     */
    public static void setTestLayout(@LayoutRes int layoutResID) {
        sTestLayout = layoutResID;
    }

    static @StyleRes int getTestTheme() {
        return sTestTheme;
    }

    static @LayoutRes int getTestLayout() {
        return sTestLayout;
    }

    /**
     * Sets whether night mode is enabled on BlankUiTestActivities created from now on, or null to
     * follow the default night mode.
     */
    static void setTestNightMode(@Nullable Boolean nightModeEnabled) {
        sTestNightMode = nightModeEnabled;
    }

    // Implementation of ModalDialogManagerHolder
    @Override
    public ModalDialogManager getModalDialogManager() {
        return mModalDialogManager;
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        if (mMotionEventCallback != null) mMotionEventCallback.onResult(event);
        return super.dispatchTouchEvent(event);
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (mKeyEventCallback != null) mKeyEventCallback.onResult(event);
        return super.dispatchKeyEvent(event);
    }

    @Override
    public void setRequestedOrientation(int requestedOrientation) {
        if (requestedOrientation != getRequestedOrientation()) {
            mRequestedOrientationChanged = true;
        }
        super.setRequestedOrientation(requestedOrientation);
    }

    boolean wasRequestedOrientationChanged() {
        return mRequestedOrientationChanged;
    }

    /**
     * Registers a callback for getting a stream of touch events prior to being dispatched to the
     * view tree.
     */
    public void setTouchEventCallback(Callback<MotionEvent> callback) {
        mMotionEventCallback = callback;
    }

    /**
     * Registers a callback for getting a stream of key events prior to being dispatched to the
     * view tree.
     */
    public void setKeyEventCallback(Callback<KeyEvent> callback) {
        mKeyEventCallback = callback;
    }
}
