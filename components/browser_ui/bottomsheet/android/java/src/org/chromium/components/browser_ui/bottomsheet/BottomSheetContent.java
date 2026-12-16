// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.bottomsheet;

import android.content.Context;
import android.graphics.Color;
import android.view.MotionEvent;
import android.view.View;

import androidx.annotation.ColorInt;
import androidx.annotation.IntDef;
import androidx.annotation.StringRes;

import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.Objects;

/**
 * An interface defining content that can be displayed inside of the bottom sheet for Chrome Home.
 */
@NullMarked
public interface BottomSheetContent {
    /** The maximum height ratio for the sheet content. */
    float MAX_HEIGHT_RATIO = 1.0f;

    /** The different possible height modes for a given state. */
    @IntDef({
        HeightMode.DEFAULT,
        HeightMode.WRAP_CONTENT,
        HeightMode.RESIZE_CONTENT,
        HeightMode.DISABLED
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface HeightMode {
        /**
         * The sheet will use the stock behavior for the {@link BottomSheetController.SheetState}
         * this is used for. Typically this means a pre-defined height ratio, peek being the
         * exception that uses the feature's toolbar height.
         */
        int DEFAULT = 0;

        /**
         * The sheet will set its height so the content is completely visible. This mode cannot
         * be used for the peek state.
         */
        int WRAP_CONTENT = -1;

        /**
         * The sheet will dynamically resize the sheet content to match the sheet offset at FULL /
         * HALF state. Only intended to be used for `getFullHeightRatio`.
         *
         * <p>If half-height is disabled, this mode will just be treated as {@link
         * HeightMode#DEFAULT}.
         */
        int RESIZE_CONTENT = -2;

        /**
         * The state this mode is used for will be disabled. For example, disabling the peek state
         * would cause the sheet to automatically expand when triggered.
         */
        int DISABLED = -3;
    }

    /**
     * The different priorities that the sheet's content can have.
     *
     * @deprecated Prioritization is now determined by {@link BottomSheetType} returned by {@link
     *     #getSheetType()}.
     */
    @Deprecated
    @IntDef({ContentPriority.HIGH, ContentPriority.LOW, ContentPriority.COBROWSE})
    @Retention(RetentionPolicy.SOURCE)
    @interface ContentPriority {
        int HIGH = 0;
        int LOW = 1;
        // This priority level is for cobrowse only and should not be used outside of that feature.
        int COBROWSE = 2;
    }

    /** Carrier class for background glow specifications. */
    public static class GlowSpec {
        /** The different possible shadow sizes for the background glow. */
        @IntDef({ShadowSize.DEFAULT, ShadowSize.LONG})
        @Retention(RetentionPolicy.SOURCE)
        public @interface ShadowSize {
            int DEFAULT = 0;
            int LONG = 1;
        }

        /** The color of the background glow. */
        public final @ColorInt int color;

        /** The size of the background glow. */
        public final @ShadowSize int size;

        /**
         * Creates a new background glow spec.
         *
         * @param color The color of the background glow.
         * @param size The size of the background glow.
         */
        public GlowSpec(@ColorInt int color, @ShadowSize int size) {
            this.color = color;
            this.size = size;
        }

        @Override
        public boolean equals(@Nullable Object obj) {
            if (obj == this) return true;
            if (!(obj instanceof GlowSpec)) return false;
            GlowSpec other = (GlowSpec) obj;
            return color == other.color && size == other.size;
        }

        @Override
        public int hashCode() {
            return Objects.hash(color, size);
        }
    }

    /**
     * Gets the {@link View} that holds the content to be displayed in the Chrome Home bottom sheet.
     *
     * @return The content view.
     */
    View getContentView();

    /**
     * Get the {@link View} that contains the toolbar specific to the content being displayed. If
     * null is returned, the omnibox is used.
     *
     * @return The toolbar view.
     */
    @Nullable View getToolbarView();

    /**
     * @param event The motion event to test.
     * @return Whether a drag gesture starting at this touch event can drag the sheet, even if the
     *     content inside the sheet is scrolled down (e.g. touches on a custom header area or drag
     *     handlebar).
     */
    default boolean canDragSheet(@Nullable MotionEvent event) {
        return false;
    }

    /**
     * @return The vertical scroll offset of the content view.
     */
    int getVerticalScrollOffset();

    /**
     * Called to destroy the {@link BottomSheetContent} when it is dismissed. The means the sheet is
     * in the {@link BottomSheetController.SheetState#HIDDEN} state without being suppressed. This
     * method does not necessarily need to be used but exists for convenience. Cleanup can be done
     * manually via the owning component (likely watching for the sheet hidden event using an
     * observer).
     *
     * <p>When deferred content swapping is enabled, this is also called when the content is dropped
     * from the pending show requests without ever being shown, for example by {@code
     * ManagedBottomSheetController#clearRequestsAndHide()}. Observers are not notified in that
     * case.
     */
    void destroy();

    /**
     * Returns the {@link BottomSheetType} defining the behavioral characteristics (modality,
     * user-initiated trigger, suppressibility, persistence, and user-criticality) of this sheet
     * content.
     *
     * <p>Used by {@link BottomSheetController} to determine prioritization, suppression, and
     * background scrim management.
     *
     * @return The {@link BottomSheetType} for this content.
     */
    BottomSheetType getSheetType();

    /**
     * @return The priority of this content.
     * @deprecated Configure sheet prioritization via {@link BottomSheetType} returned by {@link
     *     #getSheetType()} instead.
     */
    @Deprecated
    default @ContentPriority int getPriority() {
        return ContentPriority.LOW;
    }

    /**
     * @return Whether swiping the sheet down hard enough will cause the sheet to be dismissed.
     */
    boolean swipeToDismissEnabled();

    /**
     * @return Whether the sheet will always skip the half state once it was fully extended.
     */
    default boolean skipHalfStateOnScrollingDown() {
        return true;
    }

    /**
     * @return Whether this content owns its lifecycle. If false, the content will be dismissed
     *         when the user navigates away from the page, switches tabs, or a layout change
     *         occurs.
     *
     * If a BottomSheetContent ever needs to suppress across a layout state change rather than
     * being dismissed this can be addressed by:
     * * Registering a LayoutStateObserver to re-request to be shown when the correct LayoutType
     *   finishes showing.
     * * For LayoutType.BROWSING also registering a TabModelSelectorObserver to dismiss if
     *   a tab switch occurs.
     * * The client is responsible for restoring any previous state of the BottomSheetContent
     *   and the View's it hosts.
     */
    default boolean hasCustomLifecycle() {
        return false;
    }

    /**
     * @return Whether this content owns the scrim lifecycle. If false, a default scrim will be
     *     displayed behind the sheet when this content is shown.
     * @deprecated Define modality via {@link BottomSheetType#isModal()} returned by {@link
     *     #getSheetType()} instead of overriding this method.
     */
    @Deprecated
    default boolean hasCustomScrimLifecycle() {
        return false;
    }

    /**
     * @return Whether this content covers the bottom controls (e.g. bottom navigation bar)
     *         from the bottom of the screen with zero bottom margin, even when unscrimmed.
     */
    default boolean coversBottomControls() {
        return false;
    }

    /**
     * Returns whether this sheet content has a solid background color. Return false when the sheet
     * is showing complex content like tab content / a page preview.
     */
    default boolean hasSolidBackgroundColor() {
        return true;
    }

    /**
     * Whether the sheet uses a custom background color. If color is not overridden (default to
     * {@link Color.TRANSPARENT}), the BottomSheetController will set a default background color for
     * the sheet.
     *
     * <p>Note: This color only used if {@link #hasSolidBackgroundColor()} returns true.
     *
     * @return The custom background color of the sheet.
     */
    default @ColorInt int getSheetBackgroundColorOverride() {
        return Color.TRANSPARENT;
    }

    /**
     * Returns the custom background glow spec of the sheet. If spec is not overridden (default to
     * null), the BottomSheetController will use default glow settings.
     */
    default @Nullable GlowSpec getSheetBackgroundGlowSpecOverride() {
        return null;
    }

    /**
     * @return Whether the sheet background should have rounded top corners when in the {@link
     *     BottomSheetController.SheetState#PEEK} state. Defaults to true.
     */
    default boolean shouldRoundTopCornersAtPeek() {
        return true;
    }

    /**
     * The height of bottom sheet in PEEK mode. The sheet content that wants to show content as PEEK
     * can override this method and provide a non-negative height. This interface by default
     * supplies {@link HeightMode#DISABLED}.
     *
     * @return The height of the peeking state for the content in px or one of the values in {@link
     *     HeightMode}. If {@link HeightMode#DEFAULT}, the system expects {@link #getToolbarView} to
     *     be non-null, where it will then use its height as the peeking height. This method cannot
     *     return {@link HeightMode#WRAP_CONTENT}.
     */
    default int getPeekHeight() {
        return HeightMode.DISABLED;
    }

    /**
     * Gets the height of the half state for the content as a ratio of the height of the content
     * area (ex. 1.f would be full-screen, 0.5f would be half-screen). The returned value can also
     * be one of {@link HeightMode}.
     *
     * <p>If {@link HeightMode#DEFAULT} is returned, the ratio will be a predefined value.
     *
     * <p>If {@link HeightMode#WRAP_CONTENT} is returned by {@link #getFullHeightRatio()}, the half
     * height will be disabled. Half height will also be disabled on small screens. This method
     * cannot return {@link HeightMode#WRAP_CONTENT} or {@link HeightMode#RESIZE_CONTENT}.
     */
    default float getHalfHeightRatio() {
        return HeightMode.DEFAULT;
    }

    /**
     * Gets the height of the full state for the content as a ratio of the height of the content
     * area (ex. 1.f would be full-screen, 0.5f would be half-screen). The returned value can also
     * be one of {@link HeightMode}.
     *
     * <p>If {@link HeightMode#DEFAULT}, the ratio will be a predefined value. This height cannot be
     * disabled.
     *
     * <p>If {@link HeightMode#RESIZE_CONTENT} is returned, the sheet will dynamically resize the
     * sheet content to match the sheet offset. The maximum height will be determined by {@link
     * #getMaxResizeContentHeightRatio()} (in the range (0.0f, 1.0f], defaults to {@link
     * BottomSheet#MAX_HEIGHT_RATIO}) and the minimum height will be the height of the half height
     * ratio.
     *
     * <p>This method cannot return {@link HeightMode#DISABLED}.
     */
    default float getFullHeightRatio() {
        return HeightMode.DEFAULT;
    }

    /**
     * Maximum full-height ratio cap when {@link #getFullHeightRatio()} returns {@link
     * HeightMode#RESIZE_CONTENT}. This method is only used when the sheet is in dynamic resize
     * mode. Must be in the range (0.0f, {@link #MAX_HEIGHT_RATIO}]. Defaults to {@link
     * #MAX_HEIGHT_RATIO}.
     */
    default float getMaxResizeContentHeightRatio() {
        return MAX_HEIGHT_RATIO;
    }

    /**
     * @return Whether the sheet should be hidden when it is in the PEEK/HALF state and the user
     *     scrolls down the page.
     */
    default boolean hideOnScroll() {
        return false;
    }

    /**
     * A means for the content to intercept and handle the back press event. This will be called
     * even if the sheet is in the peeking state. If left {@code false}, the sheet will collapse to
     * its minimum state on back press or do nothing if in the minimum / peeking state.
     * @return Whether the bottom sheet handled the back press.
     */
    default boolean handleBackPress() {
        return false;
    }

    /**
     * @return An observable supplier that will hold true if the content will intercept and handle a
     *     back press event, false otherwise. If left {@code false}, the sheet will collapse to its
     *     minimum state on back press or do nothing if in the minimum / peeking state.
     */
    default NonNullObservableSupplier<Boolean> getBackPressStateChangedSupplier() {
        return ObservableSuppliers.alwaysFalse();
    }

    /**
     * Invoked in the event of a back press that is pre-emptively determined by
     * #getBackPressStateChangedSupplier.
     */
    default void onBackPressed() {}

    /**
     * @deprecated Container-level content descriptions on the bottom sheet cause screen readers
     *     (like TalkBack) to mask and skip non-interactive descendant views. Use {@link
     *     #getSheetFullHeightAccessibilityStringId()} or {@link
     *     #getSheetHalfHeightAccessibilityStringId()} for accessibility pane titles instead.
     */
    @Deprecated
    default @Nullable String getSheetContentDescription(Context context) {
        return null;
    }

    /**
     * @return The resource id of the string announced when the sheet is opened at half height. This
     *     is typically the name of your feature followed by 'opened at half height'.
     */
    @StringRes
    int getSheetHalfHeightAccessibilityStringId();

    /**
     * @return The resource id of the string announced when the sheet is opened at full height. This
     *     is typically the name of your feature followed by 'opened at full height'.
     */
    @StringRes
    int getSheetFullHeightAccessibilityStringId();

    /**
     * @return The resource id of the string announced when the sheet is closed. This is typically
     *     the name of your feature followed by 'closed'.
     */
    @StringRes
    int getSheetClosedAccessibilityStringId();

    /**
     * @return The resource id of the string announced when the sheet is hidden. This is typically
     *     the name of your feature followed by 'hidden' (e.g. 'Tab bottom sheet hidden').
     *     <p><b>Important note on screen reader deduplication:</b> By default, this falls back to
     *     {@link #getSheetClosedAccessibilityStringId()}, which is also announced when entering the
     *     peeking state. If your bottom sheet supports peeking and can be dismissed from peek to
     *     hidden, you <b>must</b> override this method to return a distinct string ID from your
     *     closed/peek string. Otherwise, Android screen readers (e.g., TalkBack) will treat the
     *     consecutive identical strings as duplicate announcements and silently drop the speech
     *     when transitioning from peek to hidden.
     */
    default @StringRes int getSheetHiddenAccessibilityStringId() {
        return getSheetClosedAccessibilityStringId();
    }

    /**
     * @param nextContent The content that is requesting to be shown.
     * @return True if this content should hide when another content is requested to be shown.
     * @deprecated Configure suppressibility and prioritization via {@link BottomSheetType} returned
     *     by {@link #getSheetType()} instead of overriding this method.
     */
    @Deprecated
    default boolean canBeSuppressed(BottomSheetContent nextContent) {
        return false;
    }

    /**
     * Whether the bottom sheet should act as a bottom browser control in the PEEK state,
     * pushing web content up rather than overlaying it.
     *
     * @return True if the bottom sheet should act as a browser control.
     */
    default boolean actsAsBrowserControls() {
        return false;
    }

    /**
     * Whether long press gestures should move the bottom sheet.
     *
     * <p>Should NOT be overridden to return `true` if the bottom sheet contains any UI that
     * responds to long presses. Otherwise bugs will occur when long press is used. See
     * crbug.com/41384419.
     *
     * @return True if long press should move the bottom sheet.
     */
    default boolean shouldLongPressMoveSheet() {
        return false;
    }

    /**
     * Whether snackbars should be shown inside the bottom sheet.
     *
     * <p>This should only be set to false if the bottom sheet is rarely or never full screen height
     * (as otherwise the snackbar will be offscreen) and should only be set when the bottom sheet
     * does not have a scrim in half or full height.
     *
     * @return True if snackbars should be shown inside the bottom sheet.
     */
    default boolean allowInSheetContentSnackbars() {
        return true;
    }

    /**
     * @return Whether the sheet should restore its previous state when returning from suppression.
     *     If false, it will return to its opening state.
     */
    default boolean shouldRestoreStateOnUnsuppress() {
        return true;
    }

    /**
     * @return Whether this content supports rendering specifically configured for large form factor
     *     devices (e.g., width constraints, specific background styling).
     */
    default boolean supportsLargeFormFactor() {
        return true;
    }

    /**
     * @return Whether the bottom sheet should show the drag handlebar. If true, clicking or tapping
     *     the handlebar toggles the bottom sheet between its enabled states (e.g. HALF and FULL).
     *     If the sheet only supports a single open state, clicking the handlebar has no effect.
     *     Defaults to false.
     */
    default boolean showHandlebar() {
        return false;
    }
}
