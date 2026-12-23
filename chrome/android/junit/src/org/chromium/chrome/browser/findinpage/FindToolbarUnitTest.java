// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.findinpage;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.KeyCharacterMap;
import android.view.KeyEvent;
import android.view.LayoutInflater;
import android.widget.EditText;
import android.widget.FrameLayout;

import org.jni_zero.JniUniquePtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.components.find_in_page.FindInPageBridge;
import org.chromium.components.find_in_page.FindInPageBridgeJni;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.base.WindowAndroid;

import java.util.Collections;

/** Unit tests for {@link FindToolbar}. */
@RunWith(BaseRobolectricTestRunner.class)
public class FindToolbarUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private FindInPageBridge.Natives mFindInPageBridgeJni;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModel mTabModel;
    @Mock private Tab mTab;
    @Mock private WebContents mWebContents;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private KeyboardVisibilityDelegate mKeyboardDelegate;
    @Mock private BrowserControlsStateProvider mBrowserControlsStateProvider;

    private ActivityController<Activity> mActivityController;
    private FindToolbar mFindToolbar;
    private EditText mFindQuery;

    @Before
    public void setUp() {
        FindInPageBridgeJni.setInstanceForTesting(mFindInPageBridgeJni);
        when(mFindInPageBridgeJni.init(eq(mWebContents)))
                .thenAnswer(inv -> JniUniquePtr.createForTesting(1L));
        when(mFindInPageBridgeJni.getPreviousFindText(any())).thenReturn("");

        mActivityController = Robolectric.buildActivity(Activity.class);
        Activity activity = mActivityController.get();
        activity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mActivityController.setup();

        FrameLayout root = new FrameLayout(activity);
        root.setFocusable(true);
        root.setFocusableInTouchMode(true);

        mFindToolbar =
                (FindToolbar)
                        LayoutInflater.from(activity).inflate(R.layout.find_toolbar, root, false);
        root.addView(mFindToolbar);
        activity.setContentView(root);

        mFindQuery = mFindToolbar.findViewById(R.id.find_query);
        assertNotNull(mFindQuery);

        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mTabModel);
        when(mTabModelSelector.getModels()).thenReturn(Collections.singletonList(mTabModel));
        when(mTabModelSelector.getCurrentTabModelSupplier())
                .thenReturn(ObservableSuppliers.createMonotonic(mTabModel));
        when(mTabModelSelector.isIncognitoSelected()).thenReturn(false);

        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mTab.isNativePage()).thenReturn(false);

        mFindToolbar.setTabModelSelector(mTabModelSelector);
        mFindToolbar.setWindowAndroid(mWindowAndroid);
        mFindToolbar.setSecondaryUiContainer(root);
        mFindToolbar.setBrowserControlsStateProvider(mBrowserControlsStateProvider);
    }

    @After
    public void tearDown() {
        mFindToolbar.destroy();
        mActivityController.close();
    }

    private void typeHardwareKeys(String text) {
        KeyCharacterMap keyCharacterMap = KeyCharacterMap.load(KeyCharacterMap.VIRTUAL_KEYBOARD);
        KeyEvent[] events = keyCharacterMap.getEvents(text.toCharArray());
        assertNotNull(events);
        for (KeyEvent event : events) {
            if (!mFindQuery.dispatchKeyEventPreIme(event)) {
                mFindQuery.dispatchKeyEvent(event);
            }
        }
    }

    @Test
    public void testActivateWhenAlreadyShown_queryFocused_selectsAllAndOverwritesOnTyping() {
        mFindToolbar.activate();
        assertTrue(mFindQuery.hasFocus());

        typeHardwareKeys("version");
        assertEquals("version", mFindQuery.getText().toString());
        assertEquals(7, mFindQuery.getSelectionStart());
        assertEquals(7, mFindQuery.getSelectionEnd());

        clearInvocations(mFindInPageBridgeJni);

        // Activating an already-shown toolbar while mFindQuery retains focus should select all
        // existing text without firing a redundant search before the user types.
        mFindToolbar.activate();

        assertTrue(mFindQuery.hasFocus());
        assertEquals(0, mFindQuery.getSelectionStart());
        assertEquals(7, mFindQuery.getSelectionEnd());
        verify(mFindInPageBridgeJni, never())
                .startFinding(any(), any(), anyBoolean(), anyBoolean());

        typeHardwareKeys("Chrome");
        assertEquals("Chrome", mFindQuery.getText().toString());
        verify(mFindInPageBridgeJni).startFinding(any(), eq("Chrome"), eq(true), eq(false));
    }

    @Test
    public void testActivateWhenAlreadyShown_queryUnfocused_regainsFocusAndSelectsAll() {
        when(mWindowAndroid.getKeyboardDelegate()).thenReturn(mKeyboardDelegate);
        mFindToolbar.activate();
        typeHardwareKeys("version");

        mFindQuery.setSelection(2, 5);
        mFindQuery.clearFocus();
        assertFalse(mFindQuery.hasFocus());

        mFindToolbar.activate();

        assertTrue(mFindQuery.hasFocus());
        assertEquals(0, mFindQuery.getSelectionStart());
        assertEquals(7, mFindQuery.getSelectionEnd());

        typeHardwareKeys("new");
        assertEquals("new", mFindQuery.getText().toString());
    }

    @Test
    public void testActivateInitial_withRestoredPreviousFindText_selectsAllText() {
        when(mFindInPageBridgeJni.getPreviousFindText(any())).thenReturn("restored");

        mFindToolbar.activate();

        assertTrue(mFindQuery.hasFocus());
        assertEquals("restored", mFindQuery.getText().toString());
        assertEquals(0, mFindQuery.getSelectionStart());
        assertEquals(8, mFindQuery.getSelectionEnd());
    }
}
