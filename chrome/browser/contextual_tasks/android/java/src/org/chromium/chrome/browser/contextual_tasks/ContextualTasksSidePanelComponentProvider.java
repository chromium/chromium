// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.contextual_tasks;

import android.content.Context;
import android.view.View;

import androidx.annotation.ColorInt;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab_bottom_sheet.CoBrowseComponentProvider;
import org.chromium.ui.util.ColorUtils;

import java.lang.ref.WeakReference;

/**
 * Concrete {@link CoBrowseComponentProvider} for the Contextual Tasks side panel on desktop
 * Android. Supplies the native {@link ContextualTasksScrimView} (ghost loader / protected-page
 * error) and keeps its mode in sync across lazy creation and window moves without retaining a
 * destroyed {@link View}.
 */
@NullMarked
@JNINamespace("contextual_tasks")
public class ContextualTasksSidePanelComponentProvider implements CoBrowseComponentProvider {
    private final String mErrorTitle;
    private final String mErrorDescription;
    private boolean mShowErrorPage;
    private boolean mDestroyed;
    private @Nullable WeakReference<ContextualTasksScrimView> mScrimViewRef;

    @CalledByNative
    private static ContextualTasksSidePanelComponentProvider createProvider(
            @JniType("std::u16string") String errorTitle,
            @JniType("std::u16string") String errorDescription) {
        return new ContextualTasksSidePanelComponentProvider(errorTitle, errorDescription);
    }

    ContextualTasksSidePanelComponentProvider(String errorTitle, String errorDescription) {
        mErrorTitle = errorTitle;
        mErrorDescription = errorDescription;
    }

    @Override
    public @Nullable View createScrimView(
            Context context, @ColorInt int backgroundColor, @ColorInt int placeholderElemColor) {
        if (mDestroyed) {
            return null;
        }
        // Use desktop ghost_loader.html / toolbar_app.css colors instead of the bridge's
        // kColorSidePanelContentBackground so there is no seam below the WebUI toolbar.
        boolean isNightMode = ColorUtils.inNightMode(context);
        @ColorInt
        int scrimBackground =
                isNightMode
                        ? ContextualTasksScrimView.BACKGROUND_COLOR_DARK
                        : ContextualTasksScrimView.BACKGROUND_COLOR_LIGHT;
        @ColorInt
        int scrimCardColor =
                isNightMode
                        ? ContextualTasksScrimView.CARD_COLOR_DARK
                        : ContextualTasksScrimView.CARD_COLOR_LIGHT;
        ContextualTasksScrimView view =
                ContextualTasksScrimView.create(
                        context, scrimBackground, scrimCardColor, mErrorTitle, mErrorDescription);
        view.setShowErrorPage(mShowErrorPage);
        mScrimViewRef = new WeakReference<>(view);
        return view;
    }

    @CalledByNative
    void setShowErrorPage(boolean showErrorPage) {
        mShowErrorPage = showErrorPage;
        if (mScrimViewRef == null) {
            return;
        }
        ContextualTasksScrimView view = mScrimViewRef.get();
        if (view != null) {
            view.setShowErrorPage(showErrorPage);
        }
    }

    @Override
    public void destroy() {
        mDestroyed = true;
        mScrimViewRef = null;
    }
}
