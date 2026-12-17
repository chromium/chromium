// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.hub;

import static org.chromium.base.test.transit.Conditions.booleanCondition;

import android.view.View;

import org.chromium.base.test.transit.ConditionWithResult;
import org.chromium.chrome.browser.hub.PaneId;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.test.transit.ntp.IncognitoNewTabPageStation;

/** Incognito tab switcher pane station. */
public class IncognitoTabSwitcherStation extends TabSwitcherStation {

    public IncognitoTabSwitcherStation() {
        super(/* isIncognito= */ true);

        if (!mIsStandaloneIncognitoWindow) {
            assert incognitoTabsButtonElement != null;
            ConditionWithResult<View> incognitoTabsButton = incognitoTabsButtonElement.present();
            declareEnterCondition(incognitoTabsButton);
            declareEnterCondition(
                    booleanCondition(
                            "Incognito tabs button is selected",
                            incognitoTabsButton,
                            View::isSelected));
        }
    }

    // TODO(crbug.com/428030649): Remove after migrating callers.
    /**
     * @deprecated Use {@link #IncognitoTabSwitcherStation()} instead.
     */
    @Deprecated
    public static IncognitoTabSwitcherStation from(TabModelSelector selector) {
        return new IncognitoTabSwitcherStation();
    }

    @Override
    public @PaneId int getPaneId() {
        return PaneId.INCOGNITO_TAB_SWITCHER;
    }

    @Override
    @SuppressWarnings("unchecked") // Covariant return: raw parent → parameterized subclass.
    public TabSwitcherAppMenuFacility<IncognitoTabSwitcherStation> openAppMenu() {
        return super.openAppMenu();
    }

    /** Open a new tab using the New Tab action button. */
    public IncognitoNewTabPageStation openNewTab() {
        return newTabButtonElement
                .clickTo()
                .reach(IncognitoNewTabPageStation.newBuilder().inNewTab());
    }
}
