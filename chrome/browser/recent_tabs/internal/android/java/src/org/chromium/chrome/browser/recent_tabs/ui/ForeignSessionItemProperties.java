// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.recent_tabs.ui;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSession;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModel.ReadableIntPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.ReadableObjectPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableBooleanPropertyKey;

/** Model for a ForeignSession entry in the device detail screen sheet. */
@NullMarked
public class ForeignSessionItemProperties {
    /** The device represented by this entry. */
    public static final ReadableObjectPropertyKey<ForeignSession> SESSION_PROFILE =
            new ReadableObjectPropertyKey<>();

    /** Number of restorable tabs in this session, excluding already-open synced groups. */
    public static final ReadableIntPropertyKey NUM_RESTORABLE_TABS = new ReadableIntPropertyKey();

    /**
     * An indicator of whether this device is the currently selected one. This key is kept in sync
     * by the RestoreTabsMediator.
     */
    public static final WritableBooleanPropertyKey IS_SELECTED = new WritableBooleanPropertyKey();

    /** The function to run when this session item is selected by the user. */
    public static final ReadableObjectPropertyKey<Runnable> ON_CLICK_LISTENER =
            new ReadableObjectPropertyKey<>();

    /** Creates a model for a ForeignSession device. */
    public static PropertyModel create(
            ForeignSession session,
            int numRestorableTabs,
            boolean isSelected,
            Runnable onClickListener) {
        return new PropertyModel.Builder(ALL_KEYS)
                .with(SESSION_PROFILE, session)
                .with(NUM_RESTORABLE_TABS, numRestorableTabs)
                .with(IS_SELECTED, isSelected)
                .with(ON_CLICK_LISTENER, onClickListener)
                .build();
    }

    public static final PropertyKey[] ALL_KEYS = {
        SESSION_PROFILE, NUM_RESTORABLE_TABS, IS_SELECTED, ON_CLICK_LISTENER
    };
}
