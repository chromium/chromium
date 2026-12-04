// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import android.text.TextUtils;
import android.util.TypedValue;
import android.view.View;
import android.widget.ImageView;
import android.widget.TextView;

import androidx.core.view.ViewCompat;
import androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.history.CriticalActionsProperties.Expansion;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;

/** ViewBinder for the critical actions section of a history row and its action items. */
@NullMarked
class CriticalActionsViewBinder {
    /** Views and expansion animator of the host history row that {@link #bindRow} updates. */
    static class ViewHolder {
        final ImageView mExpandIcon;
        final CriticalActionsExpansionAnimator mExpansionAnimator;

        ViewHolder(ImageView expandIcon, CriticalActionsExpansionAnimator expansionAnimator) {
            mExpandIcon = expandIcon;
            mExpansionAnimator = expansionAnimator;
        }
    }

    /** Binds the row-level model to the host row's views. */
    static void bindRow(PropertyModel model, ViewHolder holder, PropertyKey key) {
        if (key == CriticalActionsProperties.EXPAND_ICON_VISIBLE) {
            holder.mExpandIcon.setVisibility(
                    model.get(CriticalActionsProperties.EXPAND_ICON_VISIBLE)
                            ? View.VISIBLE
                            : View.GONE);
        } else if (key == CriticalActionsProperties.EXPAND_ICON_CONTENT_DESCRIPTION) {
            holder.mExpandIcon.setContentDescription(
                    model.get(CriticalActionsProperties.EXPAND_ICON_CONTENT_DESCRIPTION));
        } else if (key == CriticalActionsProperties.EXPANSION) {
            Expansion expansion = model.get(CriticalActionsProperties.EXPANSION);
            holder.mExpansionAnimator.setExpanded(expansion.expanded, expansion.animate);
        } else if (key == CriticalActionsProperties.EXPAND_ICON_CLICK_HANDLER) {
            Runnable handler = model.get(CriticalActionsProperties.EXPAND_ICON_CLICK_HANDLER);
            holder.mExpandIcon.setOnClickListener(handler == null ? null : v -> handler.run());
            holder.mExpandIcon.setClickable(handler != null);
        } else if (key == CriticalActionsProperties.EXPAND_ICON_CLICK_ACCESSIBILITY_LABEL) {
            // The chevron is a plain button, so replacing its accessibility delegate is safe.
            ViewCompat.replaceAccessibilityAction(
                    holder.mExpandIcon,
                    AccessibilityActionCompat.ACTION_CLICK,
                    model.get(CriticalActionsProperties.EXPAND_ICON_CLICK_ACCESSIBILITY_LABEL),
                    null);
        }
    }

    /** Binds the row-level model to the header of the lazily inflated panel. */
    static void bindChatHeader(PropertyModel model, View header, PropertyKey key) {
        if (key == CriticalActionsProperties.CHAT_LINKOUT_AVAILABLE) {
            boolean available = model.get(CriticalActionsProperties.CHAT_LINKOUT_AVAILABLE);
            TextView title = header.findViewById(R.id.critical_actions_title);
            title.setText(
                    available
                            ? R.string.history_critical_actions_open_in_gemini
                            : R.string.history_critical_actions_title);
            header.findViewById(R.id.critical_actions_header_icon)
                    .setVisibility(available ? View.VISIBLE : View.GONE);
        } else if (key == CriticalActionsProperties.CHAT_CLICK_HANDLER) {
            bindClickHandler(header, model.get(CriticalActionsProperties.CHAT_CLICK_HANDLER));
        } else if (key == CriticalActionsProperties.CHAT_CLICK_LABEL) {
            // The header is a plain layout, so replacing its accessibility delegate is safe.
            bindClickLabel(header, model.get(CriticalActionsProperties.CHAT_CLICK_LABEL));
        }
    }

    /** Binds an action's model to its row in the panel's list. */
    static void bindActionItem(PropertyModel model, TextView view, PropertyKey key) {
        if (key == CriticalActionsProperties.LABEL) {
            view.setText(model.get(CriticalActionsProperties.LABEL));
        } else if (key == CriticalActionsProperties.CLICK_HANDLER) {
            bindClickHandler(view, model.get(CriticalActionsProperties.CLICK_HANDLER));
        } else if (key == CriticalActionsProperties.CLICK_LABEL) {
            // The row is a plain TextView, so replacing its accessibility delegate is safe.
            bindClickLabel(view, model.get(CriticalActionsProperties.CLICK_LABEL));
        }
    }

    /**
     * Makes {@code view} run {@code handler} when clicked, or makes it non-clickable if null. Only
     * clickable views have a ripple. Taps on other views go to the panel, which would otherwise
     * make them show its pressed state.
     */
    private static void bindClickHandler(View view, @Nullable Runnable handler) {
        view.setOnClickListener(handler == null ? null : v -> handler.run());
        view.setClickable(handler != null);
        view.setFocusable(handler != null);
        setSelectableBackground(view, handler != null);
    }

    /**
     * Sets the tooltip of {@code view}, also announced as its click action. Replaces the view's
     * accessibility delegate, so it must only be used for views without one.
     */
    private static void bindClickLabel(View view, @Nullable CharSequence label) {
        // Fall back to the default click action rather than announcing an empty label.
        if (TextUtils.isEmpty(label)) label = null;
        view.setTooltipText(label);
        ViewCompat.replaceAccessibilityAction(
                view, AccessibilityActionCompat.ACTION_CLICK, label, null);
    }

    private static void setSelectableBackground(View view, boolean selectable) {
        if (!selectable) {
            view.setBackground(null);
            return;
        }
        TypedValue background = new TypedValue();
        view.getContext()
                .getTheme()
                .resolveAttribute(android.R.attr.selectableItemBackground, background, true);
        view.setBackgroundResource(background.resourceId);
    }
}
