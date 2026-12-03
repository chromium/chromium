// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import static org.chromium.chrome.browser.tasks.tab_management.TabGridDialogProperties.PAGE_KEY_LISTENER;

import android.app.Activity;
import android.view.LayoutInflater;
import android.view.View;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.concurrent.TimeUnit;

/** Robolectric tests for {@link TabGridDialogViewBinder}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabGridDialogViewBinderUnitTest {

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    private ActivityController<Activity> mActivityController;
    private Activity mActivity;
    private TabGridDialogViewBinder.ViewHolder mViewHolder;
    private TabListRecyclerView mContentView;
    @Mock Callback<TabKeyEventData> mPageKeyEventDataCallback;

    @Before
    public void setUp() {
        mActivityController = Robolectric.buildActivity(Activity.class).setup();
        mActivity = mActivityController.get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mContentView = new TabListRecyclerView(mActivity, null);
        mViewHolder =
                new TabGridDialogViewBinder.ViewHolder(
                        new TabGridDialogToolbarView(mActivity, null),
                        mContentView,
                        new TabGridDialogView(mActivity, null));
    }

    @Test
    public void testPageKeyListenerCallback() {
        PropertyModel propertyModel =
                new PropertyModel.Builder(TabGridDialogProperties.ALL_KEYS)
                        .with(PAGE_KEY_LISTENER, mPageKeyEventDataCallback)
                        .build();

        TabGridDialogViewBinder.bind(propertyModel, mViewHolder, PAGE_KEY_LISTENER);

        assertEquals(
                mPageKeyEventDataCallback, mContentView.getPageKeyListenerCallbackForTesting());
    }

    @Test
    public void testUpdateKeyboardVisibility_CanceledWhenKeyboardObscuringWithinDelay() {
        TestKeyboardVisibilityDelegate windowDelegate = new TestKeyboardVisibilityDelegate();
        // Use a distinct no-op global delegate to verify the injected delegate is used.
        KeyboardVisibilityDelegate.setInstanceForTesting(new KeyboardVisibilityDelegate() {});
        TabGridDialogToolbarView toolbarView = createAttachedToolbarView(windowDelegate);
        mActivityController.windowFocusChanged(true);

        toolbarView.updateTitleTextFocus(true);
        toolbarView.updateKeyboardVisibility(true);
        assertTrue(windowDelegate.hasKeyboardVisibilityListenersForTesting());

        ShadowLooper.idleMainLooper(50, TimeUnit.MILLISECONDS);
        windowDelegate.notifyForTesting(true);
        assertFalse(windowDelegate.hasKeyboardVisibilityListenersForTesting());
        windowDelegate.notifyForTesting(false);

        ShadowLooper.idleMainLooper(150, TimeUnit.MILLISECONDS);
        assertEquals(0, windowDelegate.getShowKeyboardCallCount());
        assertFalse(windowDelegate.hasKeyboardVisibilityListenersForTesting());
    }

    @Test
    public void testUpdateKeyboardVisibility_ShowsAfterDelayAndWindowFocusReturns() {
        TestKeyboardVisibilityDelegate windowDelegate = new TestKeyboardVisibilityDelegate();
        KeyboardVisibilityDelegate.setInstanceForTesting(new KeyboardVisibilityDelegate() {});
        TabGridDialogToolbarView toolbarView = createAttachedToolbarView(windowDelegate);

        // Immediate focus path: keyboard does not become obscuring within 150ms.
        mActivityController.windowFocusChanged(true);
        toolbarView.updateTitleTextFocus(true);
        toolbarView.updateKeyboardVisibility(true);
        assertTrue(windowDelegate.hasKeyboardVisibilityListenersForTesting());

        ShadowLooper.idleMainLooper(150, TimeUnit.MILLISECONDS);
        assertEquals(1, windowDelegate.getShowKeyboardCallCount());
        assertFalse(windowDelegate.hasKeyboardVisibilityListenersForTesting());

        // Deferred window focus path: hasWindowFocus() is false at 150ms and then becomes true.
        mActivityController.windowFocusChanged(false);
        toolbarView.updateTitleTextFocus(false);
        toolbarView.updateTitleTextFocus(true);
        toolbarView.updateKeyboardVisibility(true);
        assertTrue(windowDelegate.hasKeyboardVisibilityListenersForTesting());

        ShadowLooper.idleMainLooper(150, TimeUnit.MILLISECONDS);
        assertEquals(1, windowDelegate.getShowKeyboardCallCount());
        assertTrue(windowDelegate.hasKeyboardVisibilityListenersForTesting());

        mActivityController.windowFocusChanged(true);
        ShadowLooper.idleMainLooper();
        assertEquals(2, windowDelegate.getShowKeyboardCallCount());
        assertFalse(windowDelegate.hasKeyboardVisibilityListenersForTesting());
    }

    private TabGridDialogToolbarView createAttachedToolbarView(
            KeyboardVisibilityDelegate keyboardDelegate) {
        TabGridDialogToolbarView toolbarView =
                (TabGridDialogToolbarView)
                        LayoutInflater.from(mActivity)
                                .inflate(R.layout.tab_grid_dialog_toolbar, null);
        toolbarView.setKeyboardVisibilityDelegate(keyboardDelegate);
        mActivity.setContentView(toolbarView);
        return toolbarView;
    }

    private static class TestKeyboardVisibilityDelegate extends KeyboardVisibilityDelegate {
        private int mShowKeyboardCallCount;

        @Override
        public void showKeyboard(View view) {
            mShowKeyboardCallCount++;
        }

        @Override
        public boolean hideKeyboard(View view) {
            return false;
        }

        @Override
        public boolean isKeyboardObscuring(View view) {
            return false;
        }

        void notifyForTesting(boolean isObscuring) {
            notifyListeners(isObscuring);
        }

        boolean hasKeyboardVisibilityListenersForTesting() {
            return hasKeyboardVisibilityListeners();
        }

        int getShowKeyboardCallCount() {
            return mShowKeyboardCallCount;
        }
    }
}
