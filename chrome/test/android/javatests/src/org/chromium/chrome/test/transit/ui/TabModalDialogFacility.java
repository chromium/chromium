// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.ui;

import static org.chromium.base.test.transit.Condition.awaiting;
import static org.chromium.base.test.transit.Condition.error;
import static org.chromium.base.test.transit.Condition.notFulfilled;
import static org.chromium.base.test.transit.Condition.whether;
import static org.chromium.base.test.transit.Condition.whetherEquals;
import static org.chromium.base.test.transit.LogicalElement.uiThreadLogicalElement;
import static org.chromium.build.NullUtil.assertNonNull;

import android.view.View;

import org.chromium.base.test.transit.ActivityElement;
import org.chromium.base.test.transit.Condition;
import org.chromium.base.test.transit.ConditionalState;
import org.chromium.base.test.transit.SimpleConditions;
import org.chromium.base.test.transit.State;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.app.ChromeActivity;
import org.chromium.chrome.browser.modaldialog.ChromeTabModalPresenter;
import org.chromium.chrome.browser.tab.TabObscuringHandler;
import org.chromium.chrome.browser.toolbar.ToolbarManager;
import org.chromium.components.browser_ui.modaldialog.ModalDialogView;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;

import java.util.function.Supplier;

/**
 * Facility for a tab modal {@link ModalDialogView} shown by {@link ChromeTabModalPresenter}.
 *
 * <p>In addition to the dialog view, expects the browser controls to be restricted while the dialog
 * is showing: tab content is obscured, the toolbar is not obscured and the menu button is disabled.
 *
 * <p>On exit, expects these restrictions to be lifted, unless the destination also restricts the
 * browser controls, e.g. when another queued tab modal dialog is shown in its place.
 */
@NullMarked
public class TabModalDialogFacility extends ModalDialogFacility {
    @Override
    public void declareExtraElements() {
        declareTabModalElements(assertNonNull(mHostStation.getActivityElement()));
    }

    private <A extends ChromeActivity> void declareTabModalElements(ActivityElement<A> activity) {
        declareEnterCondition(
                SimpleConditions.<A>uiThreadCondition(
                        "Showing a tab modal dialog",
                        activity,
                        a -> {
                            ModalDialogManager manager = a.getModalDialogManager();
                            if (manager == null) return awaiting("ModalDialogManager is null");
                            if (!manager.isShowing()) return notFulfilled("No dialog showing");
                            return whetherEquals(ModalDialogType.TAB, manager.getCurrentType());
                        }));
        declareBrowserControlsRestricted(this, activity);
    }

    /**
     * Creates a {@link State} expecting the browser controls to be restricted as by a tab modal
     * dialog, for tests that are not driven by Stations.
     */
    public static <A extends ChromeActivity> State newBrowserControlsRestrictedState(
            Supplier<@Nullable A> activity) {
        State state = new State("BrowserControlsRestricted");
        declareBrowserControlsRestricted(state, activity);
        return state;
    }

    /**
     * Declares Elements expecting the browser controls to be restricted as by a tab modal dialog:
     * tab content obscured and menu button disabled. These restrictions are expected to be lifted
     * on exit, unless the destination declares the same Elements. Tab modal dialogs never obscure
     * the toolbar, so that is expected both on enter and on exit.
     */
    private static <A extends ChromeActivity> void declareBrowserControlsRestricted(
            ConditionalState state, Supplier<@Nullable A> activity) {
        state.declareElement(
                uiThreadLogicalElement(
                        "Tab content obscured",
                        a -> {
                            TabObscuringHandler obscuringHandler = a.getTabObscuringHandler();
                            if (obscuringHandler == null) {
                                return error("TabObscuringHandler is null");
                            }
                            return whether(obscuringHandler.isTabContentObscured());
                        },
                        activity));
        state.declareElement(
                uiThreadLogicalElement(
                        "Menu button disabled",
                        a -> {
                            ToolbarManager toolbarManager = a.getToolbarManager();
                            if (toolbarManager == null) return error("ToolbarManager is null");
                            View menu = toolbarManager.getMenuButtonView();
                            if (menu == null) return error("Menu button is null");
                            return whether(!menu.isEnabled());
                        },
                        activity));
        state.declareEnterCondition(newToolbarNotObscuredCondition(activity));
        state.declareExitCondition(newToolbarNotObscuredCondition(activity));
    }

    private static <A extends ChromeActivity> Condition newToolbarNotObscuredCondition(
            Supplier<@Nullable A> activity) {
        return SimpleConditions.<A>uiThreadCondition(
                "Toolbar not obscured",
                activity,
                a -> {
                    TabObscuringHandler obscuringHandler = a.getTabObscuringHandler();
                    if (obscuringHandler == null) return error("TabObscuringHandler is null");
                    return whether(!obscuringHandler.isToolbarObscured());
                });
    }
}
