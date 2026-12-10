// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.features.minimizedcustomtab;

import static org.junit.Assert.assertEquals;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.View;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.ExternalResource;
import org.junit.rules.RuleChain;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.BaseSwitches;
import org.chromium.base.Callback;
import org.chromium.base.library_loader.LibraryLoader;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.customtabs.CustomTabActivity;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.user_education.IphCommand;
import org.chromium.chrome.browser.user_education.UserEducationHelper;
import org.chromium.components.browser_ui.widget.highlight.ViewHighlighter.HighlightShape;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.FeatureProperties;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.feature_engagement.UiFormat;
import org.chromium.ui.test.util.MockitoHelper;
import org.chromium.url.JUnitTestGURLs;

import java.util.function.Supplier;

/** Unit tests for {@link MinimizedCustomTabIphController}. */
@RunWith(BaseRobolectricTestRunner.class)
@CommandLineFlags.Add({
    ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE,
    BaseSwitches.DISABLE_NATIVE_INITIALIZATION
})
public class MinimizedCustomTabIphControllerUnitTest {
    public static class MinimizedFeatureRule extends ExternalResource {
        @Override
        protected void before() throws Throwable {
            MinimizedFeatureUtils.setDeviceEligibleForMinimizedCustomTabForTesting(true);
            LibraryLoader.getInstance().resetForTesting();
        }
    }

    public final ActivityScenarioRule<CustomTabActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(CustomTabActivity.class);

    @Rule
    public RuleChain mRuleChain =
            RuleChain.outerRule(new MinimizedFeatureRule()).around(mActivityScenarioRule);

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private UserEducationHelper mUserEducationHelper;
    @Mock private Profile mProfile;
    @Mock private Tracker mTracker;
    @Mock private Tab mTab;

    private final ActivityTabProvider mActivityTabProvider = new ActivityTabProvider();
    private Supplier<Profile> mProfileSupplier;
    private Activity mActivity;
    private MinimizedCustomTabIphController mController;

    @Before
    public void setUp() {
        mProfileSupplier = () -> mProfile;
        mActivityScenarioRule.getScenario().onActivity(activity -> mActivity = activity);
        TrackerFactory.setTrackerForTests(mTracker);
        mController =
                new MinimizedCustomTabIphController(
                        mActivity, mActivityTabProvider, mUserEducationHelper, mProfileSupplier);
        View minimizeView = mActivity.findViewById(R.id.custom_tabs_minimize_button);
        minimizeView.setVisibility(View.VISIBLE);
    }

    @After
    public void tearDown() {
        TrackerFactory.setTrackerForTests(null);
    }

    @Test
    public void testShowsIphOnPageLoad() {
        when(mTracker.isInitialized()).thenReturn(true);
        when(mTracker.wouldTriggerHelpUi(
                        FeatureConstants.CCT_MINIMIZED_FEATURE,
                        new FeatureProperties(UiFormat.BLUE_BUBBLE)))
                .thenReturn(true);
        var tabObserver = mController.getTabObserverForTesting();
        tabObserver.onPageLoadFinished(mTab, JUnitTestGURLs.EXAMPLE_URL);
        verify(mTracker)
                .wouldTriggerHelpUi(
                        FeatureConstants.CCT_MINIMIZED_FEATURE,
                        new FeatureProperties(UiFormat.BLUE_BUBBLE));
        var captor = ArgumentCaptor.forClass(IphCommand.class);
        verify(mUserEducationHelper).requestShowIph(captor.capture());
        var cmd = captor.getValue();
        assertEquals(FeatureConstants.CCT_MINIMIZED_FEATURE, cmd.featureName);
        assertEquals(R.string.custom_tab_minimize_button_iph_bubble_text, cmd.stringId);
        assertEquals(
                R.string.custom_tab_minimize_button_iph_bubble_text, cmd.accessibilityStringId);
        assertEquals(mActivity.findViewById(R.id.custom_tabs_minimize_button), cmd.anchorView);
        assertEquals(HighlightShape.CIRCLE, cmd.highlightParams.getShape());
    }

    @Test
    public void testNotifyUserEngaged() {
        ArgumentCaptor<Callback<Boolean>> captor = MockitoHelper.callbackCaptor();
        mController.notifyUserEngaged();
        verify(mTracker).addOnInitializedCallback(captor.capture());
        captor.getValue().onResult(true);
        verify(mTracker).notifyEvent(eq(EventConstants.CCT_MINIMIZE_BUTTON_CLICKED));
    }
}
