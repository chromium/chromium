// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download.home.toolbar;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.View;
import android.widget.FrameLayout;

import androidx.core.view.ViewCompat;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.download.DirectoryOption;
import org.chromium.chrome.browser.download.DirectoryOption.DownloadLocationDirectoryType;
import org.chromium.chrome.browser.download.DownloadDirectoryProvider;
import org.chromium.chrome.browser.download.internal.R;
import org.chromium.components.browser_ui.widget.textbubble.TextBubble;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.Tracker;

import java.util.ArrayList;
import java.util.Set;

/** Unit tests for {@link ToolbarUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ToolbarUtilsTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Tracker mTracker;
    @Mock private DownloadDirectoryProvider mDirectoryProvider;

    private ActivityController<Activity> mActivityController;
    private Activity mActivity;
    private FrameLayout mRootView;
    private View mAnchorView;
    private ArrayList<DirectoryOption> mDirectories;

    @Before
    public void setUp() {
        mActivityController = Robolectric.buildActivity(Activity.class).setup();
        mActivity = mActivityController.get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);

        mRootView = new FrameLayout(mActivity);
        mAnchorView = new View(mActivity);
        mAnchorView.setId(R.id.settings_menu_id);
        mRootView.addView(mAnchorView);

        mActivity.setContentView(
                mRootView,
                new FrameLayout.LayoutParams(
                        FrameLayout.LayoutParams.MATCH_PARENT,
                        FrameLayout.LayoutParams.MATCH_PARENT));
        mActivity.getWindow().getDecorView().layout(0, 0, 1000, 1000);
        mRootView.layout(0, 0, 1000, 1000);
        mAnchorView.layout(100, 100, 200, 200);

        mDirectories = new ArrayList<>();
        doAnswer(
                        invocation -> {
                            Callback<ArrayList<DirectoryOption>> callback =
                                    invocation.getArgument(0);
                            callback.onResult(mDirectories);
                            return null;
                        })
                .when(mDirectoryProvider)
                .getAllDirectoriesOptions(any());
        DownloadDirectoryProvider.getInstance().setDirectoryProviderForTesting(mDirectoryProvider);

        TextBubble.setSkipShowCheckForTesting(/* skip= */ true);
    }

    @After
    public void tearDown() {
        TextBubble.dismissBubbles();
        mActivityController.destroy();
    }

    private void addDirectoryOptions(int count) {
        mDirectories.clear();
        for (int i = 0; i < count; i++) {
            int type =
                    i == 0
                            ? DownloadLocationDirectoryType.DEFAULT
                            : DownloadLocationDirectoryType.ADDITIONAL;
            mDirectories.add(new DirectoryOption("/storage/dir" + i, 1000L, 2000L, type));
        }
    }

    @SuppressWarnings("unchecked")
    private void setupAndInitializeTracker(View toolbar) {
        ToolbarUtils.setupTrackerForDownloadSettingsIph(mTracker, toolbar);
        ArgumentCaptor<Callback<Boolean>> initCaptor = ArgumentCaptor.forClass(Callback.class);
        verify(mTracker).addOnInitializedCallback(initCaptor.capture());
        initCaptor.getValue().onResult(true);
    }

    @Test
    public void testSetupTracker_singleDirectory_doesNotTriggerIph() {
        addDirectoryOptions(1);

        setupAndInitializeTracker(mRootView);

        verify(mTracker, never()).shouldTriggerHelpUi(any());
        assertTrue(TextBubble.getTextBubbleSetForTesting().isEmpty());
        assertNull(mAnchorView.getTag(R.id.highlight_state));
    }

    @Test
    public void testSetupTracker_trackerDeclinesHelpUi_doesNotShowBubbleOrHighlight() {
        addDirectoryOptions(2);
        when(mTracker.shouldTriggerHelpUi(FeatureConstants.DOWNLOAD_SETTINGS_FEATURE))
                .thenReturn(false);

        setupAndInitializeTracker(mRootView);

        verify(mTracker).shouldTriggerHelpUi(FeatureConstants.DOWNLOAD_SETTINGS_FEATURE);
        assertTrue(TextBubble.getTextBubbleSetForTesting().isEmpty());
        assertNull(mAnchorView.getTag(R.id.highlight_state));
    }

    @Test
    public void testSetupTracker_attachedRootView_showsBubbleHighlightsAndDismisses() {
        addDirectoryOptions(2);
        when(mTracker.shouldTriggerHelpUi(FeatureConstants.DOWNLOAD_SETTINGS_FEATURE))
                .thenReturn(true);
        assertTrue(ViewCompat.isAttachedToWindow(mRootView));

        setupAndInitializeTracker(mRootView);

        Set<TextBubble> activeBubbles = TextBubble.getTextBubbleSetForTesting();
        assertEquals(1, activeBubbles.size());
        assertEquals(Boolean.TRUE, mAnchorView.getTag(R.id.highlight_state));

        TextBubble bubble = activeBubbles.iterator().next();
        bubble.dismiss();

        verify(mTracker).dismissed(FeatureConstants.DOWNLOAD_SETTINGS_FEATURE);
        assertEquals(Boolean.FALSE, mAnchorView.getTag(R.id.highlight_state));
        assertTrue(TextBubble.getTextBubbleSetForTesting().isEmpty());
    }

    @Test
    public void testSetupTracker_unattachedRootView_defersUntilAttachedAndShowsOnlyOnce() {
        addDirectoryOptions(2);
        when(mTracker.shouldTriggerHelpUi(FeatureConstants.DOWNLOAD_SETTINGS_FEATURE))
                .thenReturn(true);

        FrameLayout unattachedRoot = new FrameLayout(mActivity);
        View unattachedAnchor = new View(mActivity);
        unattachedAnchor.setId(R.id.settings_menu_id);
        unattachedRoot.addView(unattachedAnchor);
        assertFalse(ViewCompat.isAttachedToWindow(unattachedRoot));

        setupAndInitializeTracker(unattachedRoot);

        assertTrue(TextBubble.getTextBubbleSetForTesting().isEmpty());
        assertNull(unattachedAnchor.getTag(R.id.highlight_state));

        // Attaching shows the bubble and highlights the anchor.
        mRootView.addView(unattachedRoot);
        unattachedRoot.layout(0, 0, 1000, 1000);
        unattachedAnchor.layout(100, 100, 200, 200);

        Set<TextBubble> activeBubbles = TextBubble.getTextBubbleSetForTesting();
        assertEquals(1, activeBubbles.size());
        assertEquals(Boolean.TRUE, unattachedAnchor.getTag(R.id.highlight_state));

        TextBubble bubble = activeBubbles.iterator().next();
        bubble.dismiss();
        verify(mTracker).dismissed(FeatureConstants.DOWNLOAD_SETTINGS_FEATURE);
        assertEquals(Boolean.FALSE, unattachedAnchor.getTag(R.id.highlight_state));

        // Detaching and re-attaching must not show a second bubble because the listener is removed.
        mRootView.removeView(unattachedRoot);
        mRootView.addView(unattachedRoot);

        assertTrue(TextBubble.getTextBubbleSetForTesting().isEmpty());
        assertEquals(Boolean.FALSE, unattachedAnchor.getTag(R.id.highlight_state));
    }
}
