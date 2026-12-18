// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.widget.gesture;

import androidx.activity.BackEventCompat;
import androidx.annotation.IntDef;

import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/**
 * An interface to notify whether the implementer is going to intercept the back press event
 * or not. If the supplier yields false, {@link #handleBackPress()} will never
 * be called; otherwise, when press event is triggered, it will be called, unless any other
 * implementer registered earlier has already consumed the back press event.
 */
@NullMarked
public interface BackPressHandler {
    // The smaller the value is, the higher the priority is.
    // When adding a new identifier, make corresponding changes in the
    // - tools/metrics/histograms/metadata/android/enums.xml: <enum name="BackPressConsumer">
    // - chrome/browser/back_press/android/.../BackPressManager.java: sMetricsMap
    @IntDef({
        Type.TEXT_BUBBLE,
        Type.XR_DELEGATE,
        Type.SCENE_OVERLAY,
        Type.SELECTION_POPUP,
        Type.MANUAL_FILLING,
        Type.TAB_MODAL_HANDLER,
        Type.FULLSCREEN,
        Type.HUB,
        Type.SIDE_PANEL,
        Type.CLOSE_WATCHER,
        Type.FIND_TOOLBAR,
        Type.LOCATION_BAR,
        Type.REALBOX,
        Type.ACTOR_OVERLAY,
        Type.BOTTOM_CONTROLS,
        Type.TAB_HISTORY,
        Type.BOTTOM_SHEET,
        Type.SHOW_READING_LIST,
        Type.SEND_TAB_TO_SELF,
        Type.MINIMIZE_APP_AND_CLOSE_TAB,
        Type.ARCHIVED_TABS_DIALOG,
        Type.NATIVE_PAGE,
        Type.CANCEL_TAB_STRIP_DRAG,
        Type.CANCEL_TAB_SWITCHER_DRAG,
        Type.FUSEBOX_POPUP,
        Type.TAB_SEARCH_OVERLAY
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface Type {
        int TEXT_BUBBLE = 0;
        int XR_DELEGATE = 1;
        int SCENE_OVERLAY = 2;
        int BOTTOM_SHEET = 3;
        int FUSEBOX_POPUP = 4;
        int CANCEL_TAB_SWITCHER_DRAG = 5;
        // The archived tabs dialog is shown on top of the hub, so it must take priority.
        int ARCHIVED_TABS_DIALOG = 6;
        int HUB = 7;
        // Fullscreen must be before selection popup. crbug.com/1454817.
        int FULLSCREEN = 8;
        int SELECTION_POPUP = 9;
        int MANUAL_FILLING = 10;
        int CANCEL_TAB_STRIP_DRAG = 11;
        int LOCATION_BAR = 12;
        int REALBOX = 13;
        int ACTOR_OVERLAY = 14;
        int TAB_MODAL_HANDLER = 15;
        int TAB_SEARCH_OVERLAY = 16;
        // Content in the side panel, e.g. a CloseWatcher in Glic. After tab modals, the Hub,
        // fullscreen and the location bar, like the tab's own CloseWatchers.
        int SIDE_PANEL = 17;
        int CLOSE_WATCHER = 18;
        int FIND_TOOLBAR = 19;
        int BOTTOM_CONTROLS = 20;
        int TAB_HISTORY = 21;
        int NATIVE_PAGE = 22;
        int SHOW_READING_LIST = 23;
        // Send tab to self must take precedence over minimize app and close tab
        // to switch back to the parent tab instead of closing or minimizing.
        int SEND_TAB_TO_SELF = 24;
        int MINIMIZE_APP_AND_CLOSE_TAB = 25;
        int NUM_TYPES = MINIMIZE_APP_AND_CLOSE_TAB + 1;
    }

    /** Result of back press handling. */
    @IntDef({BackPressResult.SUCCESS, BackPressResult.FAILURE, BackPressResult.UNKNOWN})
    @Retention(RetentionPolicy.SOURCE)
    @interface BackPressResult {
        // Successfully intercept the back press and does something to handle the back press,
        // e.g. making a UI change.
        int SUCCESS = 0;
        // Failure usually means intercepting a back press when the handler wasn't supposed to, such
        // as #handleBackPress is called, but nothing is committed by the client. This is an
        // indication something isn't working properly.
        int FAILURE = 1;
        // Do not use unless it is not possible to verify if the back press was correctly handled.
        int UNKNOWN = 2;
        int NUM_TYPES = UNKNOWN + 1;
    }

    /**
     * The modern way to handle back press. This method is only called when {@link
     * #getHandleBackPressChangedSupplier()} returns true; i.e. the back press has been intercepted
     * by chrome and the client must do something to consume the back press. So ideally, this is
     * **always** expected to return {@link BackPressResult#SUCCESS}. A {@link
     * BackPressResult#FAILURE} means the back press is intercepted but somehow the client does not
     * consume; i.e. makes no change. This is usually because the client didn't update {@link
     * #getHandleBackPressChangedSupplier()} such that this method is called even when the client
     * does not want. A Failure means Chrome is now incorrectly working and should be fixed ASAP.
     * The difference between this and the traditional way {@code boolean #onBackPressed} is that
     * the traditional one gives the client an opportunity to test if the client wants to intercept.
     * If it returns false, the tradition way will simply test other clients.
     *
     * @return Whether the back press has been correctly handled.
     */
    default @BackPressResult int handleBackPress() {
        return BackPressResult.UNKNOWN;
    }

    /**
     * When the escape key is pressed, if a View has indicated that it has implemented a non-default
     * behavior via {@link invokeBackActionOnEscape}, then this method will be called. Clients can
     * override this method to perform their custom logic for Escape key presses. If the View does
     * not successfully complete the action, it can return Boolean.False, and the Escape key press
     * will be dispatched to the next handler.
     *
     * @return Whether the Escape key press has been correctly handled.
     */
    default @Nullable Boolean handleEscPress() {
        return null;
    }

    /**
     * A {@link MonotonicObservableSupplier <Boolean>} which notifies of whether the implementer
     * wants to intercept the back gesture.
     *
     * @return An {@link MonotonicObservableSupplier <Boolean>} which yields true if the implementer
     *     wants to intercept the back gesture; otherwise, it should yield false to prevent {@link
     *     #handleBackPress()} from being called.
     */
    default NonNullObservableSupplier<Boolean> getHandleBackPressChangedSupplier() {
        return ObservableSuppliers.alwaysFalse();
    }

    /**
     * When the Escape key is pressed, it will behave the same as the back button by default. If a
     * View wants the Escape key to perform some other action, then the View should override this
     * method and the associated {@link handleEscPress} to manually control the behavior of Escape.
     * If this method is not overridden, then Escape key presses will result in {@link
     * handleBackPress} being called.
     *
     * @return Whether the Escape key should behave the same as the Back button.
     */
    default boolean invokeBackActionOnEscape() {
        return true;
    }

    /**
     * API 34+ only. Triggered when a back press press is cancelled. In this case, {@link
     * #handleBackPress()} must not be triggered any more.
     */
    default void handleOnBackCancelled() {}

    /**
     * API 34+ only. Triggered after a back press is started
     * ({@link #handleOnBackStarted(BackEventCompat)}) and before a back press is released
     * (either {@link #handleBackPress()} or {@link #handleOnBackCancelled()})
     */
    default void handleOnBackProgressed(BackEventCompat backEvent) {}

    /** API 34+ only. Triggered when a back press event is initialized. */
    default void handleOnBackStarted(BackEventCompat backEvent) {}
}
