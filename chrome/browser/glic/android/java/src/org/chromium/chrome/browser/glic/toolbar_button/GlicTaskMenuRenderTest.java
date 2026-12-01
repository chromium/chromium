// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.glic.toolbar_button;

import static android.view.ViewGroup.LayoutParams.WRAP_CONTENT;

import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;

import android.app.Activity;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewGroup.LayoutParams;
import android.widget.ListView;

import androidx.appcompat.content.res.AppCompatResources;
import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.BaseActivityTestRule;
import org.chromium.base.test.params.ParameterAnnotations.ClassParameter;
import org.chromium.base.test.params.ParameterAnnotations.UseRunnerDelegate;
import org.chromium.base.test.params.ParameterSet;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.actor.ActorTaskState;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.glic.GlicActivityIcon;
import org.chromium.chrome.browser.glic.GlicKeyedService.GlicInvocationSource;
import org.chromium.chrome.browser.glic.toolbar_button.GlicTaskMenuCoordinator.ButtonSource;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.util.ChromeRenderTestRule;
import org.chromium.ui.test.util.BlankUiTestActivity;
import org.chromium.ui.test.util.NightModeTestUtils;
import org.chromium.ui.test.util.RenderTestRule;

import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.function.Function;

/** Render tests for {@link GlicTaskMenuCoordinator}. */
@RunWith(ParameterizedRunner.class)
@UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
@CommandLineFlags.Add(ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE)
@Batch(Batch.UNIT_TESTS)
public class GlicTaskMenuRenderTest {
    private static final int TAB_ID_1 = 1;
    private static final int TAB_ID_2 = 2;
    private static final int TAB_ID_3 = 3;
    private static final int CLOSED_TAB_ID = 4;
    private static final int RENDER_REVISION = 2;

    private static final String STANDARD_TASK_TITLE = "Book flight to NYC";
    private static final String REVIEW_TASK_TITLE = "Confirm hotel booking";
    private static final String LONG_TASK_TITLE =
            "A very long task title that exceeds the maximum width of the dropdown menu and"
                    + " should be ellipsized cleanly";

    @ClassParameter
    public static List<ParameterSet> sClassParams =
            new NightModeTestUtils.NightModeParams().getParameters();

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public final BaseActivityTestRule<BlankUiTestActivity> mActivityTestRule =
            new BaseActivityTestRule<>(BlankUiTestActivity.class);

    @Rule
    public final ChromeRenderTestRule mRenderTestRule =
            ChromeRenderTestRule.Builder.withPublicCorpus()
                    .setBugComponent(RenderTestRule.Component.UI_BROWSER_GLIC)
                    .setRevision(RENDER_REVISION)
                    .setDescription("Ligatures and contextual alternates disabled in UI text")
                    .build();

    @Mock private TabModelSelector mTabModelSelector;
    @Mock private GlicButtonDelegate mToggleGlicCallback;

    private View mView;

    public GlicTaskMenuRenderTest(boolean nightModeEnabled) {
        NightModeTestUtils.setUpNightModeForBlankUiTestActivity(nightModeEnabled);
        mRenderTestRule.setNightModeEnabled(nightModeEnabled);
    }

    @Before
    public void setUp() {
        mActivityTestRule.launchActivity(null);
        Activity activity = mActivityTestRule.getActivity();
        activity.setTheme(R.style.Theme_BrowserUI_DayNight);
    }

    private void setUpTabModelSelector() {
        Tab tab1 = mock(Tab.class);
        Tab tab2 = mock(Tab.class);
        Tab tab3 = mock(Tab.class);
        doReturn(tab1).when(mTabModelSelector).getTabById(TAB_ID_1);
        doReturn(tab2).when(mTabModelSelector).getTabById(TAB_ID_2);
        doReturn(tab3).when(mTabModelSelector).getTabById(TAB_ID_3);
        doReturn(null).when(mTabModelSelector).getTabById(CLOSED_TAB_ID);
    }

    @After
    public void tearDown() throws Exception {
        NightModeTestUtils.tearDownNightModeForBlankUiTestActivity();
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testRender_ToolbarMenu() throws Exception {
        setUpTabModelSelector();
        ActorTask standardTask = mock(ActorTask.class);
        doReturn(STANDARD_TASK_TITLE).when(standardTask).getTitle();
        doReturn(ActorTaskState.ACTING).when(standardTask).getState();
        doReturn(Collections.singleton(TAB_ID_1)).when(standardTask).getLastActedTabs();

        ActorTask reviewTask = mock(ActorTask.class);
        doReturn(REVIEW_TASK_TITLE).when(reviewTask).getTitle();
        doReturn(ActorTaskState.WAITING_ON_USER).when(reviewTask).getState();
        doReturn(Collections.singleton(TAB_ID_2)).when(reviewTask).getLastActedTabs();

        ActorTask longTitleTask = mock(ActorTask.class);
        doReturn(LONG_TASK_TITLE).when(longTitleTask).getTitle();
        doReturn(ActorTaskState.ACTING).when(longTitleTask).getState();
        doReturn(Collections.singleton(TAB_ID_3)).when(longTitleTask).getLastActedTabs();

        renderMenu(
                ButtonSource.TOOLBAR,
                Arrays.asList(standardTask, reviewTask, longTitleTask),
                "glic_task_menu_toolbar",
                /* hoveredIndex= */ -1);
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    @DisabledTest(message = "https://crbug.com/566426376")
    public void testRender_TabStripMenu() throws Exception {
        setUpTabModelSelector();
        ActorTask standardTask = mock(ActorTask.class);
        doReturn(STANDARD_TASK_TITLE).when(standardTask).getTitle();
        doReturn(ActorTaskState.ACTING).when(standardTask).getState();
        doReturn(Collections.singleton(TAB_ID_1)).when(standardTask).getLastActedTabs();

        ActorTask reviewTask = mock(ActorTask.class);
        doReturn(REVIEW_TASK_TITLE).when(reviewTask).getTitle();
        doReturn(ActorTaskState.WAITING_ON_USER).when(reviewTask).getState();
        doReturn(Collections.singleton(TAB_ID_2)).when(reviewTask).getLastActedTabs();

        ActorTask closedTabTask = mock(ActorTask.class);
        doReturn(LONG_TASK_TITLE).when(closedTabTask).getTitle();
        doReturn(ActorTaskState.FINISHED).when(closedTabTask).getState();
        doReturn(true).when(closedTabTask).isCompleted();
        doReturn(Collections.singleton(CLOSED_TAB_ID)).when(closedTabTask).getLastActedTabs();

        renderMenu(
                ButtonSource.TAB_STRIP,
                Arrays.asList(standardTask, reviewTask, closedTabTask),
                "glic_task_menu_tab_strip",
                /* hoveredIndex= */ 0);
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testRender_ActivityHubTabStripMenu() throws Exception {
        List<GlicActivityRowData> rows =
                Arrays.asList(
                        GlicActivityRowData.forConversation(
                                "conv-ready",
                                "Understanding USB-C",
                                "Response ready",
                                GlicActivityIcon.TASK_SPARK,
                                /* isHighlighted= */ true),
                        GlicActivityRowData.forTask(
                                /* taskId= */ 1,
                                REVIEW_TASK_TITLE,
                                "Waiting for your help",
                                GlicActivityIcon.HOURGLASS,
                                /* isEnabled= */ true,
                                /* hasTab= */ true,
                                /* needsReview= */ true,
                                /* isHighlighted= */ true,
                                TAB_ID_2),
                        GlicActivityRowData.forConversation(
                                "conv-working",
                                "Summarizing article",
                                "Working…",
                                GlicActivityIcon.CHAT_SPARK,
                                /* isHighlighted= */ true),
                        GlicActivityRowData.forConversation(
                                "conv-idle",
                                "Calendar Conflict Check",
                                "",
                                GlicActivityIcon.CHAT_SPARK,
                                /* isHighlighted= */ false),
                        GlicActivityRowData.forTask(
                                /* taskId= */ 2,
                                "Done task",
                                "Done",
                                GlicActivityIcon.TASK_SPARK,
                                /* isEnabled= */ true,
                                /* hasTab= */ true,
                                /* needsReview= */ false,
                                /* isHighlighted= */ false,
                                TAB_ID_1),
                        GlicActivityRowData.forTask(
                                /* taskId= */ 3,
                                LONG_TASK_TITLE,
                                "Tab closed",
                                GlicActivityIcon.TASK_SPARK,
                                /* isEnabled= */ false,
                                /* hasTab= */ false,
                                /* needsReview= */ false,
                                /* isHighlighted= */ false,
                                Tab.INVALID_TAB_ID));

        renderMenuContent(
                ButtonSource.TAB_STRIP,
                "glic_activity_hub_menu_tab_strip",
                /* hoveredIndex= */ -1,
                coordinator ->
                        coordinator.createContentView(coordinator.buildModelListFromRowData(rows)));
    }

    private void renderMenu(
            @ButtonSource int buttonSource,
            List<ActorTask> tasks,
            String renderId,
            int hoveredIndex)
            throws Exception {
        renderMenuContent(
                buttonSource,
                renderId,
                hoveredIndex,
                coordinator -> coordinator.createContentView(tasks));
    }

    private void renderMenuContent(
            @ButtonSource int buttonSource,
            String renderId,
            int hoveredIndex,
            Function<GlicTaskMenuCoordinator, View> contentViewFactory)
            throws Exception {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Activity activity = mActivityTestRule.getActivity();
                    GlicTaskMenuCoordinator coordinator =
                            new GlicTaskMenuCoordinator(
                                    activity,
                                    () -> mTabModelSelector,
                                    mToggleGlicCallback,
                                    GlicInvocationSource.TOP_CHROME_BUTTON,
                                    buttonSource);

                    mView = contentViewFactory.apply(coordinator);
                    if (mView.getParent() != null) {
                        ((ViewGroup) mView.getParent()).removeView(mView);
                    }
                    mView.setBackground(
                            AppCompatResources.getDrawable(activity, R.drawable.menu_bg_tinted));
                    activity.setContentView(
                            mView,
                            new LayoutParams(coordinator.getMenuWidthPxForTesting(), WRAP_CONTENT));
                });

        CriteriaHelper.pollUiThread(
                () -> mView.getWidth() > 0 && mView.getHeight() > 0, "View not rendered");

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (hoveredIndex >= 0) {
                        ListView listView = mView.findViewById(R.id.menu_list);
                        View hoveredView = listView.getChildAt(hoveredIndex);
                        hoveredView.setHovered(true);
                        hoveredView.jumpDrawablesToCurrentState();
                    }
                    ChromeRenderTestRule.sanitize(mView);
                });

        mRenderTestRule.render(mView, renderId);
    }
}
