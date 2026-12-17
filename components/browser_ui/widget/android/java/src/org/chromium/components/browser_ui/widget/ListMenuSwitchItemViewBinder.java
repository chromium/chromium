// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.widget;

import android.view.View;
import android.view.accessibility.AccessibilityEvent;
import android.widget.CompoundButton;
import android.widget.Switch;

import androidx.core.view.AccessibilityDelegateCompat;
import androidx.core.view.ViewCompat;
import androidx.core.view.accessibility.AccessibilityNodeInfoCompat;

import org.chromium.build.annotations.NullMarked;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.listmenu.ListMenuItemViewBinder;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;

/**
 * Binds a list menu item with a switch, of type {@link
 * BrowserUiListMenuUtils#MENU_ITEM_WITH_SWITCH}: the {@link ListMenuItemProperties} of a regular
 * item, with {@link ListMenuItemProperties#CHECKED} for the switch.
 *
 * <p>The row runs its {@link ListMenuItemProperties#CLICK_LISTENER} itself, rather than through the
 * menu's delegate, so clicking it doesn't close a menu shown by {@link
 * org.chromium.ui.listmenu.ListMenuHost}, as on desktop. The click listener sets {@link
 * ListMenuItemProperties#CHECKED} to show the new state.
 */
@NullMarked
class ListMenuSwitchItemViewBinder {
    static void bind(PropertyModel model, View view, PropertyKey key) {
        CompoundButton switchView = view.findViewById(R.id.menu_item_switch);
        if (key == ListMenuItemProperties.CHECKED) {
            switchView.setChecked(model.get(ListMenuItemProperties.CHECKED));
            // Reads the switch's state as it changes, so it's only installed once per row.
            if (ViewCompat.getAccessibilityDelegate(view) == null) {
                ViewCompat.setAccessibilityDelegate(
                        view, new SwitchAccessibilityDelegate(switchView));
            }
        } else if (key == ListMenuItemProperties.CHECKABLE
                || key == ListMenuItemProperties.POSITION) {
            // Not a check item or a radio button: ListMenuItemViewBinder would replace the
            // switch's accessibility delegate with theirs.
        } else if (key == ListMenuItemProperties.CLICK_LISTENER) {
            view.setOnClickListener(model.get(ListMenuItemProperties.CLICK_LISTENER));
        } else {
            if (key == ListMenuItemProperties.ENABLED) {
                switchView.setEnabled(model.get(ListMenuItemProperties.ENABLED));
            }
            ListMenuItemViewBinder.binder(model, view, key);
        }
    }

    /** Has the row read as a switch, with the switch's state. */
    private static class SwitchAccessibilityDelegate extends AccessibilityDelegateCompat {
        private final CompoundButton mSwitch;

        SwitchAccessibilityDelegate(CompoundButton switchView) {
            mSwitch = switchView;
        }

        @Override
        public void onInitializeAccessibilityEvent(View host, AccessibilityEvent event) {
            super.onInitializeAccessibilityEvent(host, event);
            // E.g. the click's event, so that the new state is announced.
            event.setClassName(Switch.class.getName());
            event.setChecked(mSwitch.isChecked());
        }

        @Override
        public void onInitializeAccessibilityNodeInfo(View host, AccessibilityNodeInfoCompat info) {
            super.onInitializeAccessibilityNodeInfo(host, info);
            info.setClassName(Switch.class.getName());
            info.setCheckable(true);
            info.setChecked(mSwitch.isChecked());
        }
    }
}
