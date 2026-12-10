// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.fusebox;

import android.graphics.Rect;
import android.view.View;
import android.view.View.OnLayoutChangeListener;

import androidx.core.view.WindowInsetsCompat;
import androidx.core.view.WindowInsetsCompat.Type;

import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.insets.InsetObserver.WindowInsetObserver;
import org.chromium.ui.util.CommonOnLayoutChangeListeners;
import org.chromium.ui.widget.RectProvider;

/**
 * Provider of the viewport for the fusebox popup window. This implementation treats the entire
 * Activity window (via its root view, excluding top system-bar insets) as available, ignoring e.g.
 * IME insets which can reduce the available height to a very small quantity using PopupWindow's
 * default viewport rect.
 */
@NullMarked
class ViewportRectProvider extends RectProvider implements WindowInsetObserver {
    private final View mRootView;
    private final @Nullable InsetObserver mInsetObserver;
    private final OnLayoutChangeListener mOnLayoutChangeListener =
            CommonOnLayoutChangeListeners.createSizeChangedListener(
                    () -> PostTask.postTask(TaskTraits.UI_DEFAULT, this::updateRect));

    /**
     * @param rootView The Activity's root view whose dimensions define the window bounds.
     * @param insetObserver The {@link InsetObserver} used to read top system-bar insets.
     */
    ViewportRectProvider(View rootView, @Nullable InsetObserver insetObserver) {
        mRootView = rootView;
        mInsetObserver = insetObserver;
        if (mInsetObserver != null) {
            mInsetObserver.addObserver(this);
        }
        mRootView.addOnLayoutChangeListener(mOnLayoutChangeListener);
        updateRect();
    }

    @Override
    public void onInsetChanged() {
        updateRect();
    }

    private int getTopInset() {
        if (mInsetObserver == null) return 0;

        @Nullable WindowInsetsCompat insets = mInsetObserver.getLastRawWindowInsets();
        if (insets == null) return 0;

        return insets.getInsets(Type.systemBars()).top;
    }

    private void updateRect() {
        Rect newRect = new Rect(0, getTopInset(), mRootView.getWidth(), mRootView.getHeight());
        if (!newRect.equals(getRect())) {
            setRect(newRect);
        }
    }

    public void destroy() {
        mRootView.removeOnLayoutChangeListener(mOnLayoutChangeListener);
        if (mInsetObserver != null) {
            mInsetObserver.removeObserver(this);
        }
    }
}
