// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.bottomsheet;

import androidx.annotation.ColorInt;
import androidx.annotation.IntDef;
import androidx.annotation.Px;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.ui.modelutil.PropertyModel;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/**
 * The public interface for the bottom sheet's controller. Features wishing to show content in the
 * sheet UI must implement {@link BottomSheetContent} and call {@link
 * #requestShowContent(BottomSheetContent, boolean)} which will return true if the content was
 * actually shown (see full doc on method).
 */
@NullMarked
public interface BottomSheetController {
    // LINT.IfChange(SheetState)
    /**
     * The different states that the bottom sheet can have.
     *
     * <p>These values are persisted to logs. Entries should not be renumbered and numeric values
     * should never be reused. Please keep in sync with "BottomSheet.State" in
     * tools/metrics/histograms/metadata/android/enums.xml.
     */
    @IntDef({
        SheetState.NONE,
        SheetState.HIDDEN,
        SheetState.PEEK,
        SheetState.HALF,
        SheetState.FULL,
        SheetState.SCROLLING
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface SheetState {
        /**
         * NONE is for internal use only and indicates the sheet is not currently transitioning
         * between states.
         */
        int NONE = -1;

        // Values are used for indexing mStateRatios, should start from 0
        // and can't have gaps. Additionally order is important for these,
        // they go from smallest to largest.
        int HIDDEN = 0;
        int PEEK = 1;
        int HALF = 2;
        int FULL = 3;

        int SCROLLING = 4;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:BottomSheet.State)

    // LINT.IfChange(StateChangeReason)
    /**
     * The different reasons that the sheet's state can change.
     *
     * <p>Needs to stay in sync with BottomSheet.StateChangeReason in enums.xml. These values are
     * persisted to logs. Entries should not be renumbered and numeric values should never be
     * reused.
     */
    @IntDef({
        StateChangeReason.NONE,
        StateChangeReason.SWIPE,
        StateChangeReason.BACK_PRESS,
        StateChangeReason.TAP_SCRIM,
        StateChangeReason.NAVIGATION,
        StateChangeReason.COMPOSITED_UI,
        StateChangeReason.VR,
        StateChangeReason.PROMOTE_TAB,
        StateChangeReason.OMNIBOX_FOCUS,
        StateChangeReason.INTERACTION_COMPLETE,
        StateChangeReason.CLOSE_BUTTON,
        StateChangeReason.MAX_VALUE
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface StateChangeReason {
        int NONE = 0;
        int SWIPE = 1;
        int BACK_PRESS = 2;
        int TAP_SCRIM = 3;
        int NAVIGATION = 4;
        int COMPOSITED_UI = 5;
        int VR = 6;
        int PROMOTE_TAB = 7;
        int OMNIBOX_FOCUS = 8;
        int INTERACTION_COMPLETE = 9;
        int CLOSE_BUTTON = 10;

        // STOP: Updates here require an update in enums.xml.
        int MAX_VALUE = CLOSE_BUTTON;
    }

    // LINT.ThenChange(//tools/metrics/histograms/enums.xml:BottomSheet.StateChangeReason,
    // //components/browser_ui/adaptive_ui/android/java/src/org/chromium/components/browser_ui/adaptive_ui/DismissReason.java:DismissReason)

    /** The outcome of a {@link #requestShowContentWithResult} call. */
    @IntDef({
        ShowContentResult.UNKNOWN,
        ShowContentResult.SHOWN,
        ShowContentResult.QUEUED,
        ShowContentResult.FAILED,
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface ShowContentResult {
        /** Default/uninitialized value. Never returned by {@link #requestShowContentWithResult}. */
        int UNKNOWN = 0;

        /**
         * The content is being shown (immediately, via content swap, already showing, or queued as
         * next in line during a pending content swap while unsuppressed).
         */
        int SHOWN = 1;

        /**
         * The content was not shown immediately, but is in the sheet's queue and will be shown once
         * higher-precedence content or suppression clears (unless retracted via {@link
         * #hideContent}).
         */
        int QUEUED = 2;

        /**
         * The content could not be shown and was not queued (for example, the bottom sheet failed
         * to initialize because its root view was null, or the content is currently being dismissed
         * during a pending content swap).
         */
        int FAILED = 3;
    }

    /**
     * Requests that some content be shown in the bottom sheet.
     *
     * <p>While the sheet is between hiding one content and showing the next one, e.g. when called
     * from {@link BottomSheetObserver#onSheetStateChanged} for {@link SheetState#HIDDEN}, the
     * content is only queued (unless it is the content currently being dismissed, in which case it
     * is not queued and {@link ShowContentResult#FAILED} is returned).
     *
     * @param content The content to be shown in the bottom sheet.
     * @param animate Whether the appearance of the bottom sheet should be animated.
     * @return A {@link ShowContentResult} indicating whether the content is being shown (including
     *     when queued as next in line during an unsuppressed pending content swap), queued for
     *     later display, or failed without being queued.
     */
    @ShowContentResult
    int requestShowContentWithResult(BottomSheetContent content, boolean animate);

    // TODO(crbug.com/574436138): Remove once all callers migrate to requestShowContentWithResult.
    /**
     * Request that some content be shown in the bottom sheet.
     *
     * <p>While the sheet is between hiding one content and showing the next one, e.g. when called
     * from {@link BottomSheetObserver#onSheetStateChanged} for {@link SheetState#HIDDEN}, the
     * content is only queued.
     *
     * @param content The content to be shown in the bottom sheet.
     * @param animate Whether the appearance of the bottom sheet should be animated.
     * @return True if the content was shown, false if it was suppressed. Content is suppressed if
     *     higher priority content is in the sheet, the sheet is expanded beyond the peeking state,
     *     or the browser is in a mode that does not support showing the sheet. If the content was
     *     only queued, returns whether it is currently next in line.
     */
    boolean requestShowContent(BottomSheetContent content, boolean animate);

    /**
     * Hide content shown in the bottom sheet. If the content is not showing, this call retracts the
     * request to show it.
     *
     * @param content The content to be hidden.
     * @param animate Whether the sheet should animate when hiding.
     * @param hideReason The reason that the content is being hidden.
     */
    void hideContent(
            @Nullable BottomSheetContent content,
            boolean animate,
            @StateChangeReason int hideReason);

    void hideContent(@Nullable BottomSheetContent content, boolean animate);

    /**
     * @param observer The observer to add.
     */
    void addObserver(BottomSheetObserver observer);

    /**
     * @param observer The observer to remove.
     */
    void removeObserver(BottomSheetObserver observer);

    /** Expand the sheet. If there is no content in the sheet, this is a noop. */
    void expandSheet();

    /**
     * Expand the sheet. If there is no content in the sheet, this is a noop.
     *
     * @param animate {@code true} for animation effect.
     */
    void expandSheet(boolean animate);

    /**
     * Collapse the current sheet to peek state. Sheet may not change the state if the state is not
     * allowed.
     *
     * @param animate {@code true} for animation effect.
     * @return {@code true} if the sheet could go to the peek state.
     */
    boolean collapseSheet(boolean animate);

    /**
     * Returns the content currently showing in the bottom sheet. While observers are notified of
     * {@link SheetState#HIDDEN}, this is still the content that was hidden. See {@link
     * BottomSheetObserver#onSheetStateChanged}.
     */
    @Nullable BottomSheetContent getCurrentSheetContent();

    /** Returns the current state of the bottom sheet. */
    @SheetState
    int getSheetState();

    /** Returns the target state of the bottom sheet (usually during animations). */
    @SheetState
    int getTargetSheetState();

    /** Returns whether the bottom sheet is currently open (expanded beyond peek state). */
    boolean isSheetOpen();

    /** Returns whether the bottom sheet is in the process of hiding. */
    boolean isSheetHiding();

    /** Returns the current offset from the bottom of the screen that the sheet is in px. */
    @Px
    int getCurrentOffset();

    /** Returns the maximum offset from the bottom of the screen that the sheet can be at in px. */
    @Px
    int getMaxOffset();

    /**
     * @return The height of the bottom sheet's parent container in px. This is not the bottom sheet
     *     height. This will return 0 if the sheet has not been initialized (content has not been
     *     requested).
     */
    int getContainerHeight();

    /** Returns the resolved PEEK height in pixels for the current content. */
    @Px
    int getCurrentPeekHeightPx();

    /**
     * @return The width of the bottom sheet's parent container in px. his is not the bottom sheet
     *     width. This will return 0 if the sheet has not been initialized (content has not been
     *     requested).
     */
    int getContainerWidth();

    /**
     * @return The maximum width of the bottom sheet. This will return 0 if the sheet has not been
     *     initialized (content has not been requested). Can be used to measure content if needed in
     *     {@link BottomSheetContent#getHalfHeightRatio()} and {@link
     *     BottomSheetContent#getFullHeightRatio()}.
     */
    int getMaxSheetWidth();

    /**
     * @return The maximum allowable height of the bottom sheet in px. This accounts for large form
     *     factor top gaps and bottom margins. Can be used to measure content or compute height
     *     ratios in {@link BottomSheetContent#getHalfHeightRatio()} and {@link
     *     BottomSheetContent#getFullHeightRatio()}.
     */
    @Px
    int getMaxSheetHeight();

    /**
     * Returns the entry point for showing and interacting with scrims. Can be used to customize the
     * bottom sheet's interaction with the scrim if the default behavior is not desired -- fading in
     * behind the sheet as the sheet is expanded.
     */
    @Nullable ScrimManager getScrimManager();

    /**
     * This method provides a property model that can be used to show the scrim behind the bottom
     * sheet. This can be used in conjunction with {@link #getScrimManager()} to customize the
     * scrim's behavior. While this method is not required to show the scrim, this method returns a
     * model set up to appear behnind the sheet. Common usage is the following:
     *
     * <p>PropertyModel params = controller.createScrimParams(); // further modify params
     * controller.getScrimManager().showScrim(params);
     *
     * @return A property model used to show the scrim behind the bottom sheet.
     */
    PropertyModel createScrimParams();

    /**
     * @return The {@link BackPressHandler} that will handle a back press event when the bottom
     *     sheet is open or holds sheet content.
     */
    BackPressHandler getBottomSheetBackPressHandler();

    /**
     * @return Whether the sheet covers the full width of the container, or is limited to only
     *     partial width.
     */
    boolean isFullWidth();

    /**
     * @return Whether the bottom sheet is being shown on a small screen. This disables the half
     *     sheet state.
     */
    boolean isSmallScreen();

    /**
     * Whether the bottom sheet is anchored on top of the browser controls. When false, the bottom
     * sheet will be anchored at the bottom of the window and potentially covering the bottom
     * controls UI.
     */
    boolean isAnchoredToBottomControls();

    /**
     * @return The bottom margin of the sheet's container in pixels. This is space at the bottom of
     *     the sheet covered by UI like the keyboard.
     */
    @Px
    int getContainerBottomMargin();

    /** Whether the bottom sheet has a bottom inset. */
    boolean hasBottomInset();

    /**
     * @return The edge-to-edge bottom inset in pixels, or 0 if the sheet has a non-zero bottom
     *     margin or is covered by the keyboard.
     */
    default @Px int getEdgeToEdgeBottomInset() {
        return 0;
    }

    /**
     * Returns the projected height of the sheet's content container in pixels for the target IME
     * state from the window insets, or 0 if no sheet content is currently shown in HALF or FULL
     * state.
     *
     * @return The projected container height in pixels, or 0 if inactive/hidden.
     */
    default @Px int getProjectedContentHeightForIme() {
        return 0;
    }

    /**
     * Get the current background color for the bottom sheet. If the sheet does not have a solid
     * background color, this will return null.
     */
    @ColorInt
    @Nullable Integer getSheetBackgroundColor();

    /** Called when the sheet background color override is changed. */
    void onSheetBackgroundColorOverrideChanged();

    /**
     * @param content The content prospectively being shown in the bottom sheet.
     * @return Whether the bottom sheet should use the large form factor UI for the given content.
     */
    boolean isLargeFormFactorUiEnabled(@Nullable BottomSheetContent content);

    /**
     * Content that draws its own close button should hide it when this returns true, so that the
     * sheet never shows two close buttons or none at all. Prefer this over re-deriving the rule
     * from {@link #isLargeFormFactorUiEnabled}, which is only half of it.
     *
     * @param content The content prospectively being shown in the bottom sheet.
     * @return Whether the framework supplies a close button for the given content.
     */
    default boolean willShowFrameworkCloseButton(@Nullable BottomSheetContent content) {
        return BottomSheetUtils.shouldShowFrameworkCloseButton(
                isLargeFormFactorUiEnabled(content), content);
    }
}
