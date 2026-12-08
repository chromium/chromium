// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.features.desktop_popup_header;

import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.graphics.Rect;
import android.os.Build;
import android.view.View;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabwindow.ProfileTabWindowLookup;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTaskUnitTestSupport;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTaskUnitTestSupport.ChromeAndroidTaskWithMockDeps;
import org.chromium.chrome.browser.util.AndroidTaskUtils;
import org.chromium.chrome.browser.util.WindowFeatures;
import org.chromium.components.browser_ui.desktop_windowing.AppHeaderState;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.display.DisplayAndroid;

/** Unit tests for {@link PopupBoundsAdjuster}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(sdk = Build.VERSION_CODES.CINNAMON_BUN)
public class PopupBoundsAdjusterUnitTest {
    private static final int TASK_ID = 10;
    private static final int PARENT_TAB_ID = 42;
    private static final int POPUP_DISPLAY_ID = 1;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private TabWindowManager mTabWindowManager;
    @Mock private ProfileTabWindowLookup mProfileTabWindowLookup;
    @Mock private DesktopWindowStateManager mDesktopWindowStateManager;
    @Mock private Tab mPopupTab;
    @Mock private Tab mParentTab;
    @Mock private Profile mProfile;
    @Mock private WebContents mWebContents;
    @Mock private WindowAndroid mParentWindowAndroid;
    @Mock private DisplayAndroid mParentDisplay;

    private View mPopupRootView;
    private ChromeAndroidTaskWithMockDeps mTaskWithMockDeps;
    private PopupBoundsAdjuster mAdjuster;

    @Before
    public void setUp() {
        AndroidTaskUtils.setCanRepositionSelfWindowsForTesting(true);
        mTaskWithMockDeps =
                ChromeAndroidTaskUnitTestSupport.createChromeAndroidTaskWithMockDeps(
                        TASK_ID, /* isPendingTask= */ false, /* isDesktopMode= */ true);
        when(mTaskWithMockDeps.mActivityWindowAndroidMocks.mMockDisplayAndroid.getDisplayId())
                .thenReturn(POPUP_DISPLAY_ID);

        when(mDesktopWindowStateManager.getAppHeaderState())
                .thenReturn(
                        new AppHeaderState(new Rect(), new Rect(), /* isInDesktopWindow= */ true));
        mPopupRootView = new View(ContextUtils.getApplicationContext());
        mPopupRootView.layout(0, 0, 100, 100);

        when(mPopupTab.getWebContents()).thenReturn(mWebContents);
        when(mWebContents.getWidth()).thenReturn(400);
        when(mWebContents.getHeight()).thenReturn(300);
        when(mPopupTab.getParentId()).thenReturn(PARENT_TAB_ID);
        when(mPopupTab.getProfile()).thenReturn(mProfile);

        when(mParentTab.getWindowAndroid()).thenReturn(mParentWindowAndroid);
        when(mParentWindowAndroid.getDisplay()).thenReturn(mParentDisplay);
        when(mParentDisplay.getDisplayId()).thenReturn(POPUP_DISPLAY_ID);

        mAdjuster =
                new PopupBoundsAdjuster(
                        mTaskWithMockDeps.mActivityWindowAndroidMocks.mMockActivityWindowAndroid,
                        mTabWindowManager,
                        mDesktopWindowStateManager);
    }

    @After
    public void tearDown() {
        mAdjuster.destroy();
    }

    @Test
    public void testAdjust_usesProfileScopedTabLookupForParentDisplay() {
        when(mTabWindowManager.forProfile(mProfile)).thenReturn(mProfileTabWindowLookup);
        when(mProfileTabWindowLookup.getTabById(PARENT_TAB_ID)).thenReturn(mParentTab);
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.MultiWindowMode.PopupBoundsAdjustment.DeltaWidth.Outcome"
                                + ".InDisplay",
                        true);

        mAdjuster.adjust(mPopupRootView, new WindowFeatures(0, 0, 500, 400), mPopupTab);

        verify(mTabWindowManager).forProfile(mProfile);
        verify(mProfileTabWindowLookup).getTabById(PARENT_TAB_ID);
        verify(mTabWindowManager, never()).getTabById(anyInt());
        watcher.assertExpected();
    }
}
