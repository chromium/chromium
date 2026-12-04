// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.history.CriticalActionsProperties.Expansion;
import org.chromium.chrome.browser.history.CriticalActionsProperties.ItemType;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for {@link CriticalActionsMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.CRITICAL_ACTION_HISTORY)
public class CriticalActionsMediatorTest {
    private static final Runnable ACTION_CLICK = () -> {};
    private static final Runnable CHAT_CLICK = () -> {};
    private static final List<CriticalActionItem> ACTIONS =
            List.of(
                    new CriticalActionItem("Filled a form", "Go to Autofill", ACTION_CLICK),
                    new CriticalActionItem(
                            "Used a tool", /* tooltip= */ null, /* onClick= */ null));

    private PropertyModel mModel;
    private ModelList mModelList;
    private CriticalActionsMediator mMediator;
    private final List<Boolean> mExpansionChanges = new ArrayList<>();

    @Before
    public void setUp() {
        mModel = new PropertyModel(CriticalActionsProperties.ALL_KEYS);
        mModelList = new ModelList();
        mMediator =
                new CriticalActionsMediator(
                        ApplicationProvider.getApplicationContext(), mModel, mModelList);
    }

    private void attach(
            List<CriticalActionItem> actions, boolean expanded, boolean selectionActive) {
        mMediator.attachToHistoryItem(
                actions, CHAT_CLICK, expanded, selectionActive, mExpansionChanges::add);
    }

    private void assertChatClickEnabled(boolean enabled) {
        assertEquals(
                enabled ? CHAT_CLICK : null,
                mModel.get(CriticalActionsProperties.CHAT_CLICK_HANDLER));
        assertEquals(
                enabled ? "Go to Gemini chat" : null,
                mModel.get(CriticalActionsProperties.CHAT_CLICK_LABEL));
    }

    private void assertActionClicksEnabled(boolean enabled) {
        PropertyModel clickableItem = mModelList.get(0).model;
        assertEquals(
                enabled ? ACTION_CLICK : null,
                clickableItem.get(CriticalActionsProperties.CLICK_HANDLER));
        assertEquals(
                enabled ? "Go to Autofill" : null,
                clickableItem.get(CriticalActionsProperties.CLICK_LABEL));

        PropertyModel nonClickableItem = mModelList.get(1).model;
        assertNull(nonClickableItem.get(CriticalActionsProperties.CLICK_HANDLER));
        assertNull(nonClickableItem.get(CriticalActionsProperties.CLICK_LABEL));
    }

    private void assertHidden() {
        assertFalse(mModel.get(CriticalActionsProperties.EXPAND_ICON_VISIBLE));
        assertNull(mModel.get(CriticalActionsProperties.EXPAND_ICON_CONTENT_DESCRIPTION));
        assertSame(Expansion.COLLAPSED, mModel.get(CriticalActionsProperties.EXPANSION));
        assertNull(mModel.get(CriticalActionsProperties.EXPAND_ICON_CLICK_HANDLER));
        assertNull(mModel.get(CriticalActionsProperties.EXPAND_ICON_CLICK_ACCESSIBILITY_LABEL));
        assertChatClickEnabled(false);
        assertEquals(0, mModelList.size());
    }

    @Test
    public void testAttach_Collapsed() {
        attach(ACTIONS, /* expanded= */ false, /* selectionActive= */ false);

        assertTrue(mModel.get(CriticalActionsProperties.EXPAND_ICON_VISIBLE));
        assertEquals(
                "2 key browsing actions",
                mModel.get(CriticalActionsProperties.EXPAND_ICON_CONTENT_DESCRIPTION));
        // Attaching shows the state right away.
        assertSame(Expansion.COLLAPSED, mModel.get(CriticalActionsProperties.EXPANSION));
        assertNotNull(mModel.get(CriticalActionsProperties.EXPAND_ICON_CLICK_HANDLER));
        assertEquals(
                "Expand section",
                mModel.get(CriticalActionsProperties.EXPAND_ICON_CLICK_ACCESSIBILITY_LABEL));

        assertEquals(2, mModelList.size());
        for (int i = 0; i < ACTIONS.size(); i++) {
            assertEquals(ItemType.ACTION, mModelList.get(i).type);
            assertEquals(
                    ACTIONS.get(i).label,
                    mModelList.get(i).model.get(CriticalActionsProperties.LABEL));
        }
        assertActionClicksEnabled(true);
        assertChatClickEnabled(true);
        assertTrue(mModel.get(CriticalActionsProperties.CHAT_LINKOUT_AVAILABLE));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CRITICAL_ACTION_HISTORY + ":enable_chat_linkouts/false")
    public void testAttach_ChatLinkoutsDisabled() {
        mMediator =
                new CriticalActionsMediator(
                        ApplicationProvider.getApplicationContext(), mModel, mModelList);
        attach(ACTIONS, /* expanded= */ false, /* selectionActive= */ false);

        // The header opens Gemini Apps Activity instead.
        assertEquals(CHAT_CLICK, mModel.get(CriticalActionsProperties.CHAT_CLICK_HANDLER));
        assertEquals(
                "Review Gemini activity", mModel.get(CriticalActionsProperties.CHAT_CLICK_LABEL));
    }

    @Test
    public void testAttach_NoChatLinkout() {
        mMediator.attachToHistoryItem(
                ACTIONS,
                /* onChatClick= */ null,
                /* expanded= */ false,
                /* selectionActive= */ false,
                mExpansionChanges::add);

        assertFalse(mModel.get(CriticalActionsProperties.CHAT_LINKOUT_AVAILABLE));
        assertChatClickEnabled(false);
    }

    @Test
    public void testAttach_Expanded() {
        attach(ACTIONS, /* expanded= */ true, /* selectionActive= */ false);

        assertSame(Expansion.EXPANDED, mModel.get(CriticalActionsProperties.EXPANSION));
        assertEquals(
                "Collapse section",
                mModel.get(CriticalActionsProperties.EXPAND_ICON_CLICK_ACCESSIBILITY_LABEL));
    }

    @Test
    public void testAttach_NoActions() {
        attach(List.of(), /* expanded= */ true, /* selectionActive= */ false);
        assertHidden();
    }

    @Test
    public void testReattach_ClearsPreviousItem() {
        attach(ACTIONS, /* expanded= */ true, /* selectionActive= */ false);
        attach(List.of(), /* expanded= */ false, /* selectionActive= */ false);
        assertHidden();
    }

    @Test
    public void testToggle() {
        attach(ACTIONS, /* expanded= */ false, /* selectionActive= */ false);
        Runnable expandIconClickHandler =
                mModel.get(CriticalActionsProperties.EXPAND_ICON_CLICK_HANDLER);
        assertNotNull(expandIconClickHandler);

        expandIconClickHandler.run();
        assertEquals(List.of(true), mExpansionChanges);
        // Tapping the chevron animates the change.
        assertSame(Expansion.ANIMATE_TO_EXPANDED, mModel.get(CriticalActionsProperties.EXPANSION));
        assertEquals(
                "Collapse section",
                mModel.get(CriticalActionsProperties.EXPAND_ICON_CLICK_ACCESSIBILITY_LABEL));

        expandIconClickHandler.run();
        assertEquals(List.of(true, false), mExpansionChanges);
        assertSame(Expansion.ANIMATE_TO_COLLAPSED, mModel.get(CriticalActionsProperties.EXPANSION));
        assertEquals(
                "Expand section",
                mModel.get(CriticalActionsProperties.EXPAND_ICON_CLICK_ACCESSIBILITY_LABEL));
    }

    @Test
    public void testExpandIconClickHandlerUnchangedByToggleAndSelection() {
        attach(ACTIONS, /* expanded= */ false, /* selectionActive= */ false);
        Runnable expandIconClickHandler =
                mModel.get(CriticalActionsProperties.EXPAND_ICON_CLICK_HANDLER);
        assertNotNull(expandIconClickHandler);

        expandIconClickHandler.run();
        mMediator.setSelectionActive(true);
        assertSame(
                expandIconClickHandler,
                mModel.get(CriticalActionsProperties.EXPAND_ICON_CLICK_HANDLER));
    }

    @Test
    public void testDestroy() {
        attach(ACTIONS, /* expanded= */ false, /* selectionActive= */ false);

        mMediator.destroy();
        assertNull(mModel.get(CriticalActionsProperties.EXPAND_ICON_CLICK_HANDLER));
        assertNull(mModel.get(CriticalActionsProperties.EXPAND_ICON_CLICK_ACCESSIBILITY_LABEL));
        // The action rows, and so their click handlers, are released.
        assertEquals(0, mModelList.size());
        assertChatClickEnabled(false);
    }

    @Test
    public void testReattachAfterToggle_NotAnimated() {
        attach(ACTIONS, /* expanded= */ false, /* selectionActive= */ false);
        Runnable expandIconClickHandler =
                mModel.get(CriticalActionsProperties.EXPAND_ICON_CLICK_HANDLER);
        assertNotNull(expandIconClickHandler);
        expandIconClickHandler.run();
        assertSame(Expansion.ANIMATE_TO_EXPANDED, mModel.get(CriticalActionsProperties.EXPANSION));

        attach(ACTIONS, /* expanded= */ false, /* selectionActive= */ false);
        assertSame(Expansion.COLLAPSED, mModel.get(CriticalActionsProperties.EXPANSION));
    }

    @Test
    public void testSelectionActive() {
        attach(ACTIONS, /* expanded= */ true, /* selectionActive= */ true);
        assertFalse(mModel.get(CriticalActionsProperties.EXPAND_ICON_VISIBLE));
        assertNull(mModel.get(CriticalActionsProperties.EXPAND_ICON_CLICK_ACCESSIBILITY_LABEL));
        // The panel stays expanded while selecting items, but tapping it does nothing.
        assertSame(Expansion.EXPANDED, mModel.get(CriticalActionsProperties.EXPANSION));
        assertActionClicksEnabled(false);
        assertChatClickEnabled(false);
        // The header is still a linkout, so that its title doesn't change.
        assertTrue(mModel.get(CriticalActionsProperties.CHAT_LINKOUT_AVAILABLE));

        mMediator.setSelectionActive(false);
        assertTrue(mModel.get(CriticalActionsProperties.EXPAND_ICON_VISIBLE));
        assertEquals(
                "Collapse section",
                mModel.get(CriticalActionsProperties.EXPAND_ICON_CLICK_ACCESSIBILITY_LABEL));
        assertActionClicksEnabled(true);
        assertChatClickEnabled(true);

        mMediator.setSelectionActive(true);
        assertFalse(mModel.get(CriticalActionsProperties.EXPAND_ICON_VISIBLE));
        assertNull(mModel.get(CriticalActionsProperties.EXPAND_ICON_CLICK_ACCESSIBILITY_LABEL));
        assertActionClicksEnabled(false);
        assertChatClickEnabled(false);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CRITICAL_ACTION_HISTORY)
    public void testFeatureDisabled() {
        attach(ACTIONS, /* expanded= */ true, /* selectionActive= */ false);
        assertHidden();
        assertFalse(CriticalActionsMediator.shouldShowCriticalActions(ACTIONS));
    }
}
