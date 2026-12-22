// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.content.res.Resources;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.LayerDrawable;
import android.graphics.drawable.StateListDrawable;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.ImageButton;

import androidx.annotation.DrawableRes;
import androidx.annotation.StringRes;
import androidx.annotation.VisibleForTesting;
import androidx.core.content.ContextCompat;
import androidx.core.content.res.ResourcesCompat;
import androidx.core.view.ViewCompat;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ttc.TtcWaveformView.Mode;
import org.chromium.components.browser_ui.widget.BrowserUiListMenuUtils;
import org.chromium.components.browser_ui.widget.ListItemBuilder;
import org.chromium.components.browser_ui.widget.floating_pill.FloatingPillView;
import org.chromium.ui.listmenu.BasicListMenu;
import org.chromium.ui.listmenu.ListMenuHost;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.widget.AnchoredPopupWindow.HorizontalOrientation;

/**
 * The large-screen TTC voice plate: a floating pill with the session's waveform, a button to mute
 * the microphone, a debug-only button to save the session's trace, and a menu button whose menu
 * turns captions on or off, pins TTC to the toolbar, opens its settings or ends the session. It's a
 * {@link FloatingPillView}, which its owner shows in the window's floating pill container on the
 * bottom edge of the toolbar, next to e.g. auto browse's "Take over task" button.
 */
@NullMarked
class TtcVoicePlateView {
    private final FloatingPillView mPill;
    private final TtcWaveformView mWaveform;
    private final ImageButton mPauseButton;
    private final ImageButton mSaveTraceButton;
    private final ImageButton mMenuButton;
    private final ListMenuHost mMenuHost;
    private View.@Nullable OnClickListener mOnCaptionsClickListener;
    private boolean mCaptionsEnabled;
    // The model of the menu's "Captions" item, once the menu is built, to keep its switch in sync.
    private @Nullable PropertyModel mCaptionsItem;
    private View.@Nullable OnClickListener mOnPinToToolbarClickListener;
    private boolean mPinnedToToolbar;
    private View.@Nullable OnClickListener mOnSettingsClickListener;
    private View.@Nullable OnClickListener mOnCloseClickListener;

    /** Inflates the voice plate, hidden and without a parent. */
    static TtcVoicePlateView create(Context context) {
        return new TtcVoicePlateView(
                (FloatingPillView)
                        LayoutInflater.from(context).inflate(R.layout.ttc_voice_plate, null));
    }

    private TtcVoicePlateView(FloatingPillView pill) {
        Resources res = pill.getResources();

        mPill = pill;
        mWaveform = mPill.findViewById(R.id.ttc_voice_plate_waveform);
        String title = res.getString(R.string.ttc_voice_plate_title);
        // Announced when the plate appears or goes away.
        ViewCompat.setAccessibilityPaneTitle(mPill, title);
        // Lets screen readers focus the waveform, which shows the status, and read the status,
        // which is announced as it changes, see setStatusText(). Only the waveform is a live
        // region, so changes to the pause button aren't announced as status changes.
        mWaveform.setContentDescription(title);
        ViewCompat.setScreenReaderFocusable(mWaveform, true);
        ViewCompat.setAccessibilityLiveRegion(
                mWaveform, ViewCompat.ACCESSIBILITY_LIVE_REGION_POLITE);

        mPauseButton = mPill.findViewById(R.id.ttc_voice_plate_pause_button);
        setMicMuted(false);

        // A debug-only button for developers and dogfooders to save the session's debug trace to a
        // file, before the menu button as on desktop. Hidden until setOnSaveTraceClickListener()
        // gives it a listener.
        mSaveTraceButton =
                mPill.addButton(
                        assumeNonNull(
                                ContextCompat.getDrawable(
                                        pill.getContext(), R.drawable.ic_download)),
                        res.getString(R.string.ttc_voice_plate_save_trace),
                        v -> {});
        mSaveTraceButton.setVisibility(View.GONE);

        // Opens the plate's menu. Added last, so it's at the end of the pill.
        mMenuButton =
                mPill.addButton(
                        assumeNonNull(
                                ContextCompat.getDrawable(
                                        pill.getContext(), R.drawable.ic_more_vert_24dp)),
                        res.getString(R.string.ttc_voice_plate_more_options),
                        this::showMenu);
        // Highlighted while its menu shows (activated), as on desktop. Layered under the pill
        // buttons' usual ripple rather than swapped with it, since a LayerDrawable, unlike a
        // StateListDrawable, lets the borderless ripple draw outside the button as theirs do.
        GradientDrawable circle = new GradientDrawable();
        circle.setShape(GradientDrawable.OVAL);
        circle.setColor(ContextCompat.getColor(pill.getContext(), R.color.control_highlight_color));
        StateListDrawable highlight = new StateListDrawable();
        highlight.addState(new int[] {android.R.attr.state_activated}, circle);
        // Detached first: setBackground() clears the outgoing background's callback, which would
        // otherwise be the ripple's callback to the new layer, and stop it from animating.
        Drawable ripple = assumeNonNull(mMenuButton.getBackground());
        mMenuButton.setBackground(null);
        mMenuButton.setBackground(new LayerDrawable(new Drawable[] {highlight, ripple}));
        mMenuHost = new ListMenuHost(mMenuButton, /* attrs= */ null, mMenuButton::setActivated);
        // As on desktop: below the button rather than covering it, towards the button's end, and
        // a click outside the menu, e.g. on the button again, only closes it.
        mMenuHost.setMenuVerticalOverlapAnchor(false);
        mMenuHost.setMenuHorizontalOrientation(HorizontalOrientation.LAYOUT_DIRECTION);
        mMenuHost.setMenuTouchModal(true);
        // As wide as its widest item, rather than the default width, which the "Captions" switch
        // row doesn't fit.
        mMenuHost.setMenuMaxWidth(
                res.getDimensionPixelSize(R.dimen.ttc_voice_plate_menu_max_width));
        mMenuHost.tryToFitLargestItem(true);
        mMenuHost.setDelegate(this::createMenu, /* overrideOnClickListener= */ false);
    }

    private void showMenu(View view) {
        mMenuHost.showMenu();
    }

    @VisibleForTesting
    BasicListMenu createMenu() {
        // BasicListMenu leaves running an item's CLICK_LISTENER to its delegate, except for the
        // "Captions" switch row, which runs it itself.
        return BrowserUiListMenuUtils.getBasicListMenu(
                mPill.getContext(),
                createMenuItems(),
                (item, view) -> {
                    View.OnClickListener listener = item.get(ListMenuItemProperties.CLICK_LISTENER);
                    if (listener != null) listener.onClick(view);
                });
    }

    /** Returns the menu's items, with the listeners set when the menu opens. */
    @VisibleForTesting
    ModelList createMenuItems() {
        ModelList items = new ModelList();
        // A switch, which leaves the menu open.
        ListItemBuilder captions =
                new ListItemBuilder()
                        .withTitleRes(R.string.ttc_overflow_menu_captions)
                        .withStartIconRes(R.drawable.ic_ttc_closed_caption_24dp)
                        .withSwitch(mCaptionsEnabled);
        captions.withClickListener(
                v -> {
                    if (mOnCaptionsClickListener != null) mOnCaptionsClickListener.onClick(v);
                });
        ListItem captionsItem = captions.build();
        mCaptionsItem = captionsItem.model;
        items.add(captionsItem);
        // Either way, the item opens the toolbar shortcut settings: Android has no toggle.
        items.add(
                createMenuItem(
                        mPinnedToToolbar
                                ? R.string.ttc_overflow_menu_unpin
                                : R.string.ttc_overflow_menu_pin,
                        mPinnedToToolbar ? R.drawable.ic_keep_off_24dp : R.drawable.ic_keep_24dp,
                        mOnPinToToolbarClickListener));
        items.add(BasicListMenu.buildMenuDivider(/* isIncognito= */ false));
        items.add(
                createMenuItem(
                        R.string.ttc_overflow_menu_settings,
                        R.drawable.ic_settings_24dp,
                        mOnSettingsClickListener));
        items.add(
                createMenuItem(
                        R.string.ttc_overflow_menu_close,
                        R.drawable.btn_close,
                        mOnCloseClickListener));
        return items;
    }

    private static ListItem createMenuItem(
            @StringRes int titleId,
            @DrawableRes int iconId,
            View.@Nullable OnClickListener listener) {
        ListItemBuilder item = new ListItemBuilder().withTitleRes(titleId).withStartIconRes(iconId);
        if (listener != null) item.withClickListener(listener);
        return item.build();
    }

    /** Returns the plate's view, to add it to the window's floating pill container. */
    View getView() {
        return mPill;
    }

    void setVisible(boolean visible) {
        mPill.setVisibility(visible ? View.VISIBLE : View.GONE);
        // The menu is for the plate, so it goes away with it, e.g. when the session ends.
        if (!visible) mMenuHost.dismiss();
    }

    /** Sets whether the waveform shows bars that follow the microphone level, or resting dots. */
    void setWaveformMode(@Mode int mode) {
        mWaveform.setMode(mode);
    }

    /** Reports the microphone level, in [0, 1]. Ignored while the waveform is resting. */
    void setAudioLevel(float level) {
        mWaveform.setAudioLevel(level);
    }

    /**
     * Sets the session status (e.g. connecting or listening) read out by accessibility services,
     * which the plate otherwise only conveys visually.
     */
    void setStatusText(@StringRes int statusResId) {
        ViewCompat.setStateDescription(mWaveform, mWaveform.getResources().getString(statusResId));
    }

    /** Shows the mute button as an unmute button while the microphone is muted. */
    void setMicMuted(boolean muted) {
        mPauseButton.setImageResource(
                muted ? R.drawable.ic_mic_off_white_24dp : R.drawable.ic_mic_white_24dp);
        // Shows the error color while muted, see ttc_voice_plate_mute_background_color.
        mPauseButton.setActivated(muted);
        String description =
                mPauseButton
                        .getResources()
                        .getString(
                                muted
                                        ? R.string.ttc_voice_plate_unmute
                                        : R.string.ttc_voice_plate_mute);
        mPauseButton.setContentDescription(description);
        mPauseButton.setTooltipText(description);
    }

    /** Enables the pause button, or disables and dims it, e.g. until muting works. */
    void setPauseEnabled(boolean enabled) {
        mPauseButton.setEnabled(enabled);
        mPauseButton.setAlpha(
                enabled
                        ? 1f
                        : ResourcesCompat.getFloat(
                                mPauseButton.getResources(),
                                org.chromium.ui.R.dimen.default_disabled_alpha));
    }

    void setOnPauseClickListener(View.@Nullable OnClickListener listener) {
        mPauseButton.setOnClickListener(listener);
    }

    /** Shows the "Save trace" button with {@code listener}, or hides it if it's null. */
    void setOnSaveTraceClickListener(View.@Nullable OnClickListener listener) {
        mSaveTraceButton.setOnClickListener(listener);
        mSaveTraceButton.setVisibility(listener != null ? View.VISIBLE : View.GONE);
    }

    /** Sets the listener of the menu's "Captions" switch. */
    void setOnCaptionsClickListener(View.@Nullable OnClickListener listener) {
        mOnCaptionsClickListener = listener;
    }

    /** Sets whether the menu's "Captions" switch is on, including while the menu shows. */
    void setCaptionsEnabled(boolean enabled) {
        mCaptionsEnabled = enabled;
        if (mCaptionsItem != null) mCaptionsItem.set(ListMenuItemProperties.CHECKED, enabled);
    }

    /** Sets the listener of the menu's "Pin to toolbar" or "Unpin from toolbar" item. */
    void setOnPinToToolbarClickListener(View.@Nullable OnClickListener listener) {
        mOnPinToToolbarClickListener = listener;
    }

    /** Sets whether the menu offers to unpin TTC from the toolbar, rather than pin it. */
    void setPinnedToToolbar(boolean pinned) {
        mPinnedToToolbar = pinned;
    }

    /** Sets the listener of the menu's "Settings" item. */
    void setOnSettingsClickListener(View.@Nullable OnClickListener listener) {
        mOnSettingsClickListener = listener;
    }

    /** Sets the listener of the menu's item that ends the session. */
    void setOnCloseClickListener(View.@Nullable OnClickListener listener) {
        mOnCloseClickListener = listener;
    }

    FloatingPillView getPillForTesting() {
        return mPill;
    }

    View getWaveformForTesting() {
        return mWaveform;
    }

    ImageButton getPauseButtonForTesting() {
        return mPauseButton;
    }

    ImageButton getSaveTraceButtonForTesting() {
        return mSaveTraceButton;
    }

    ImageButton getMenuButtonForTesting() {
        return mMenuButton;
    }

    ListMenuHost getMenuHostForTesting() {
        return mMenuHost;
    }
}
