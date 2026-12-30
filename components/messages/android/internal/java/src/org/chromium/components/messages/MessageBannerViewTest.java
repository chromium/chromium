// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.messages;

import static android.view.View.LAYOUT_DIRECTION_RTL;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static com.google.common.truth.Truth.assertThat;

import android.app.Activity;
import android.content.res.ColorStateList;
import android.content.res.Resources;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.os.SystemClock;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.LayoutInflater;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.ListView;

import androidx.test.filters.MediumTest;
import androidx.test.runner.lifecycle.Stage;

import org.junit.Assert;
import org.junit.Before;
import org.junit.BeforeClass;
import org.junit.ClassRule;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.BaseActivityTestRule;
import org.chromium.base.test.BaseJUnit4ClassRunner;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.components.browser_ui.widget.BrowserUiListMenuUtils;
import org.chromium.components.browser_ui.widget.ListItemBuilder;
import org.chromium.ui.listmenu.BasicListMenu;
import org.chromium.ui.listmenu.ListMenu;
import org.chromium.ui.listmenu.ListMenuButton;
import org.chromium.ui.listmenu.ListMenuDelegate;
import org.chromium.ui.listmenu.ListMenuHost.PopupMenuShownListener;
import org.chromium.ui.modelutil.MVCListAdapter;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;
import org.chromium.ui.test.util.BlankUiTestActivity;
import org.chromium.ui.widget.AnchoredPopupWindow;

import java.util.concurrent.ExecutionException;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;

/** Instrumentation tests for MessageBannerView. */
@RunWith(BaseJUnit4ClassRunner.class)
@Batch(Batch.UNIT_TESTS)
public class MessageBannerViewTest {
    private static final String PRIMARY_BUTTON_TEXT = "PrimaryButtonText";
    private static final String SECONDARY_BUTTON_MENU_TEXT = "SecondaryActionText";

    @ClassRule
    public static BaseActivityTestRule<BlankUiTestActivity> sActivityTestRule =
            new BaseActivityTestRule<>(BlankUiTestActivity.class);

    private static Activity sActivity;
    private static ViewGroup sContentView;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock Runnable mSecondaryActionCallback;

    MessageBannerView mMessageBannerView;
    View mPrimaryButton;
    View mLoadingSpinner;

    @BeforeClass
    public static void setupSuite() {
        sActivityTestRule.launchActivity(null);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    sActivity = sActivityTestRule.getActivity();
                    sContentView = new FrameLayout(sActivity);
                    sActivity.setContentView(sContentView);
                });
        ApplicationTestUtils.waitForActivityState(sActivity, Stage.RESUMED);
    }

    @Before
    public void setupTest() throws Exception {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    sContentView.removeAllViews();
                    mMessageBannerView =
                            (MessageBannerView)
                                    LayoutInflater.from(sActivity)
                                            .inflate(
                                                    R.layout.message_banner_view,
                                                    sContentView,
                                                    false);
                    sContentView.addView(mMessageBannerView);

                    mPrimaryButton = mMessageBannerView.findViewById(R.id.message_primary_button);
                    mLoadingSpinner =
                            mMessageBannerView.findViewById(
                                    R.id.message_primary_progress_indicator);
                });
        CriteriaHelper.pollUiThread(
                () -> sActivity.getWindow().getDecorView().hasWindowFocus(),
                "Activity window did not gain focus.");
    }

    @Test
    @MediumTest
    public void testRtl() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mMessageBannerView.setLayoutDirection(LAYOUT_DIRECTION_RTL);
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(MessageBannerProperties.TITLE, "test")
                                    .with(MessageBannerProperties.DESCRIPTION, "Description")
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                });
        onView(withId(R.id.message_banner)).check(matches(isDisplayed()));
    }

    @Test
    @MediumTest
    public void testCloseButton() throws Exception {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(
                                            MessageBannerProperties.SECONDARY_ICON_RESOURCE_ID,
                                            android.R.drawable.ic_menu_add)
                                    .with(
                                            MessageBannerProperties.ON_SECONDARY_BUTTON_CLICK,
                                            mSecondaryActionCallback)
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                });
        MotionEvent.PointerProperties properties = new MotionEvent.PointerProperties();
        properties.toolType = MotionEvent.TOOL_TYPE_MOUSE;
        MotionEvent.PointerCoords pointerFirstCoords = new MotionEvent.PointerCoords();
        MotionEvent.PointerCoords[] pointerCoords = new MotionEvent.PointerCoords[1];
        pointerFirstCoords.x = 0;
        pointerFirstCoords.y = 0;
        pointerCoords[0] = pointerFirstCoords;

        properties.id = 0;

        MotionEvent mouseEvent =
                MotionEvent.obtain(
                        SystemClock.uptimeMillis(),
                        0,
                        MotionEvent.ACTION_HOVER_ENTER,
                        1,
                        new MotionEvent.PointerProperties[] {properties},
                        pointerCoords,
                        0,
                        0,
                        0f,
                        0f,
                        0,
                        0,
                        2,
                        0);
        mMessageBannerView.enableCloseButton(false);
        ThreadUtils.runOnUiThreadBlocking(() -> mMessageBannerView.dispatchHoverEvent(mouseEvent));
        mMessageBannerView.dispatchHoverEvent(mouseEvent);
        Assert.assertEquals(
                "Close button should be invisible when disabled",
                View.GONE,
                mMessageBannerView.findViewById(R.id.message_close_button).getVisibility());

        mMessageBannerView.enableCloseButton(true);
        ThreadUtils.runOnUiThreadBlocking(() -> mMessageBannerView.dispatchHoverEvent(mouseEvent));
        Assert.assertEquals(
                "Close button should be visible when hovered",
                View.VISIBLE,
                mMessageBannerView.findViewById(R.id.message_close_button).getVisibility());
    }

    @Test
    @MediumTest
    @EnableFeatures({"BlockMouseEventsOnView"})
    public void testOnGenericMotionEvent_BlocksPointerEvents() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(MessageBannerProperties.TITLE, "test")
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                });

        MotionEvent.PointerProperties properties = new MotionEvent.PointerProperties();
        properties.toolType = MotionEvent.TOOL_TYPE_MOUSE;
        properties.id = 0;

        MotionEvent.PointerCoords pointerCoords = new MotionEvent.PointerCoords();
        pointerCoords.x = 0;
        pointerCoords.y = 0;

        MotionEvent mouseEvent =
                MotionEvent.obtain(
                        SystemClock.uptimeMillis(),
                        SystemClock.uptimeMillis(),
                        MotionEvent.ACTION_SCROLL,
                        1,
                        new MotionEvent.PointerProperties[] {properties},
                        new MotionEvent.PointerCoords[] {pointerCoords},
                        0,
                        0,
                        0f,
                        0f,
                        0,
                        0,
                        InputDevice.SOURCE_CLASS_POINTER,
                        0);

        final boolean handled =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mMessageBannerView.onGenericMotionEvent(mouseEvent));
        Assert.assertTrue("Pointer events should be consumed to block pass-through", handled);
    }

    /**
     * Tests that, when SECONDARY_BUTTON_MENU_TEXT is not specified, clicking on secondary button
     * triggers ON_SECONDARY_ACTION callback invocation.
     */
    @Test
    @MediumTest
    public void testSecondaryActionDirectCallback() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(
                                            MessageBannerProperties.SECONDARY_ICON_RESOURCE_ID,
                                            android.R.drawable.ic_menu_add)
                                    .with(
                                            MessageBannerProperties.ON_SECONDARY_BUTTON_CLICK,
                                            mSecondaryActionCallback)
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                });
        onView(withId(R.id.message_secondary_button)).perform(click());
        Mockito.verify(mSecondaryActionCallback).run();
    }

    /**
     * Tests that clicking on secondary button opens a menu with an item with
     * SECONDARY_BUTTON_MENU_TEXT. Clicking on this item triggers ON_SECONDARY_ACTION callback
     * invocation.
     */
    @Test
    @MediumTest
    public void testSecondaryActionMenu() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(
                                            MessageBannerProperties.SECONDARY_ICON_RESOURCE_ID,
                                            android.R.drawable.ic_menu_add)
                                    .with(
                                            MessageBannerProperties.SECONDARY_BUTTON_MENU_TEXT,
                                            SECONDARY_BUTTON_MENU_TEXT)
                                    .with(
                                            MessageBannerProperties.ON_SECONDARY_BUTTON_CLICK,
                                            mSecondaryActionCallback)
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                });
        onView(withId(R.id.message_secondary_button)).perform(click());
        onView(withText(SECONDARY_BUTTON_MENU_TEXT)).perform(click());
        Mockito.verify(mSecondaryActionCallback).run();
    }

    /**
     * Tests that clicking on the secondary button opens a menu with an item with
     * SECONDARY_BUTTON_MENU_TEXT, the message auto-dismiss timer is cancelled at this time and the
     * message banner is shown as long as the menu is open. When the menu is dismissed, the message
     * auto-dismiss timer is (re)started with expected parameters.
     */
    @Test
    @MediumTest
    @DisabledTest(message = "crbug.com/428750594")
    public void testSecondaryActionMenuInvokesPopupMenuEventHandlers() {
        PopupMenuShownListener listener = Mockito.mock(PopupMenuShownListener.class);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(
                                            MessageBannerProperties.SECONDARY_ICON_RESOURCE_ID,
                                            android.R.drawable.ic_menu_add)
                                    .with(
                                            MessageBannerProperties.SECONDARY_BUTTON_MENU_TEXT,
                                            SECONDARY_BUTTON_MENU_TEXT)
                                    .with(
                                            MessageBannerProperties.ON_SECONDARY_BUTTON_CLICK,
                                            mSecondaryActionCallback)
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                    // Simulate the invocation of #setPopupMenuShownListener by the
                    // MessageBannerCoordinator ctor.
                    mMessageBannerView.setPopupMenuShownListener(listener);
                });

        // Click on the secondary icon to open the popup menu, verify that #onPopupMenuShown is
        // invoked.
        onView(withId(R.id.message_secondary_button)).perform(click());
        Mockito.verify(listener).onPopupMenuShown();

        // Click on the message banner view holding the popup menu to dismiss the menu, verify that
        // #onPopupMenuDismissed is invoked.
        onView(withText(SECONDARY_BUTTON_MENU_TEXT)).perform(click());
        Mockito.verify(listener).onPopupMenuDismissed();
    }

    /**
     * Tests that clicking on secondary button opens a menu determined by
     * SECONDARY_MENU_BUTTON_DELEGATE.
     */
    @Test
    @MediumTest
    public void testSecondaryActionMenuWithCustomDelegate() {
        final AtomicBoolean called = new AtomicBoolean();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    MVCListAdapter.ModelList menuItems = new MVCListAdapter.ModelList();
                    menuItems.add(
                            new ListItemBuilder().withTitle(SECONDARY_BUTTON_MENU_TEXT).build());

                    BasicListMenu listMenu =
                            BrowserUiListMenuUtils.getBasicListMenu(
                                    sActivity,
                                    menuItems,
                                    (PropertyModel menuItem, View view) -> {
                                        assertThat(menuItem)
                                                .isSameInstanceAs(menuItems.get(0).model);
                                        called.set(true);
                                    });

                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(
                                            MessageBannerProperties.SECONDARY_ICON_RESOURCE_ID,
                                            android.R.drawable.ic_menu_add)
                                    .with(
                                            MessageBannerProperties.SECONDARY_MENU_BUTTON_DELEGATE,
                                            new ListMenuDelegate() {
                                                @Override
                                                public ListMenu getListMenu() {
                                                    return listMenu;
                                                }
                                            })
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                });
        onView(withId(R.id.message_secondary_button)).perform(click());
        onView(withText(SECONDARY_BUTTON_MENU_TEXT)).perform(click());
        Assert.assertTrue(called.get());
    }

    /**
     * Setting PRIMARY_WIDGET_APPEARANCE to BUTTON_IF_TEXT_IS_SET without setting the
     * PRIMARY_BUTTON_TEXT should mean that no primary widget is visible.
     */
    @Test
    @MediumTest
    public void testPrimaryWidgetAppearanceButtonWithUnsetText() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(
                                            MessageBannerProperties.PRIMARY_WIDGET_APPEARANCE,
                                            PrimaryWidgetAppearance.BUTTON_IF_TEXT_IS_SET)
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                });

        Assert.assertEquals(
                View.GONE,
                mMessageBannerView.findViewById(R.id.message_primary_button).getVisibility());
    }

    /**
     * Setting PRIMARY_WIDGET_APPEARANCE to BUTTON_IF_TEXT_IS_SET with PRIMARY_BUTTON_TEXT set to
     * null should mean that no primary widget is visible.
     */
    @Test
    @MediumTest
    public void testPrimaryWidgetAppearanceButtonWithNullText() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(
                                            MessageBannerProperties.PRIMARY_WIDGET_APPEARANCE,
                                            PrimaryWidgetAppearance.BUTTON_IF_TEXT_IS_SET)
                                    .with(MessageBannerProperties.PRIMARY_BUTTON_TEXT, null)
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                });

        Assert.assertEquals(
                View.GONE,
                mMessageBannerView.findViewById(R.id.message_primary_button).getVisibility());
    }

    /**
     * Setting PRIMARY_WIDGET_APPEARANCE to BUTTON_IF_TEXT_IS_SET with PRIMARY_BUTTON_TEXT set to an
     * empty string should mean that no primary widget is visible.
     */
    @Test
    @MediumTest
    public void testPrimaryWidgetAppearanceButtonWithEmptyText() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(
                                            MessageBannerProperties.PRIMARY_WIDGET_APPEARANCE,
                                            PrimaryWidgetAppearance.BUTTON_IF_TEXT_IS_SET)
                                    .with(MessageBannerProperties.PRIMARY_BUTTON_TEXT, "")
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                });

        Assert.assertEquals(
                View.GONE,
                mMessageBannerView.findViewById(R.id.message_primary_button).getVisibility());
    }

    /**
     * Setting PRIMARY_WIDGET_APPEARANCE to BUTTON_IF_TEXT_IS_SET with PRIMARY_BUTTON_TEXT set to a
     * non-empty string should show the primary action button.
     */
    @Test
    @MediumTest
    public void testPrimaryWidgetAppearanceButtonWithNonEmptyText() {
        final AtomicBoolean called = new AtomicBoolean();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(
                                            MessageBannerProperties.PRIMARY_WIDGET_APPEARANCE,
                                            PrimaryWidgetAppearance.BUTTON_IF_TEXT_IS_SET)
                                    .with(
                                            MessageBannerProperties.PRIMARY_BUTTON_TEXT,
                                            PRIMARY_BUTTON_TEXT)
                                    .with(
                                            MessageBannerProperties.PRIMARY_BUTTON_CLICK_LISTENER,
                                            new View.OnClickListener() {
                                                @Override
                                                public void onClick(View v) {
                                                    called.set(true);
                                                }
                                            })
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                });

        assertIsLoading(false);

        onView(withId(R.id.message_primary_button)).perform(click());
        Assert.assertTrue(called.get());
    }

    /**
     * Changing PRIMARY_BUTTON_TEXT to a non-empty string when PRIMARY_WIDGET_APPEARANCE is set to
     * BUTTON_IF_TEXT_IS_SET should show the primary action button.
     */
    @Test
    @MediumTest
    public void testPrimaryWidgetAppearanceButtonChangeTextFromEmptyToNonEmpty() {
        final AtomicBoolean called = new AtomicBoolean();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(
                                            MessageBannerProperties.PRIMARY_WIDGET_APPEARANCE,
                                            PrimaryWidgetAppearance.BUTTON_IF_TEXT_IS_SET)
                                    .with(MessageBannerProperties.PRIMARY_BUTTON_TEXT, "")
                                    .with(
                                            MessageBannerProperties.PRIMARY_BUTTON_CLICK_LISTENER,
                                            new View.OnClickListener() {
                                                @Override
                                                public void onClick(View v) {
                                                    called.set(true);
                                                }
                                            })
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                    // Change the PRIMARY_BUTTON_TEXT to a non-empty string after the view has
                    // already been put together.
                    propertyModel.set(
                            MessageBannerProperties.PRIMARY_BUTTON_TEXT, PRIMARY_BUTTON_TEXT);
                });

        assertIsLoading(false);

        onView(withId(R.id.message_primary_button)).perform(click());
        Assert.assertTrue(called.get());
    }

    /** Setting PRIMARY_WIDGET_APPEARANCE to PROGRESS_SPINNER should show the progress spinner. */
    @Test
    @MediumTest
    public void testPrimaryWidgetAppearanceProgressSpinner() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(
                                            MessageBannerProperties.PRIMARY_WIDGET_APPEARANCE,
                                            PrimaryWidgetAppearance.PROGRESS_SPINNER)
                                    .with(
                                            MessageBannerProperties.PRIMARY_BUTTON_CLICK_LISTENER,
                                            new View.OnClickListener() {
                                                @Override
                                                public void onClick(View v) {
                                                    Assert.fail();
                                                }
                                            })
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                });
        assertIsLoading(true);
    }

    /** Changing PRIMARY_WIDGET_APPEARANCE to PROGRESS_SPINNER should show the progress spinner. */
    @Test
    @MediumTest
    public void testPrimaryWidgetAppearanceChangeFromButtonToProgressSpinner()
            throws ExecutionException {
        final AtomicBoolean called = new AtomicBoolean();
        var model =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            PropertyModel propertyModel =
                                    new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                            .with(
                                                    MessageBannerProperties.MESSAGE_IDENTIFIER,
                                                    MessageIdentifier.TEST_MESSAGE)
                                            .with(
                                                    MessageBannerProperties
                                                            .PRIMARY_WIDGET_APPEARANCE,
                                                    PrimaryWidgetAppearance.BUTTON_IF_TEXT_IS_SET)
                                            .with(
                                                    MessageBannerProperties.PRIMARY_BUTTON_TEXT,
                                                    PRIMARY_BUTTON_TEXT)
                                            .with(
                                                    MessageBannerProperties
                                                            .PRIMARY_BUTTON_CLICK_LISTENER,
                                                    new View.OnClickListener() {
                                                        @Override
                                                        public void onClick(View v) {
                                                            called.set(true);
                                                        }
                                                    })
                                            .build();
                            PropertyModelChangeProcessor.create(
                                    propertyModel,
                                    mMessageBannerView,
                                    MessageBannerViewBinder::bind);
                            return propertyModel;
                        });

        assertIsLoading(false);

        onView(withId(R.id.message_primary_button)).perform(click());
        Assert.assertTrue(called.get());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Change the PRIMARY_WIDGET_APPEARANCE to PROGRESS_SPINNER after the view has
                    // already been put together.
                    model.set(
                            MessageBannerProperties.PRIMARY_WIDGET_APPEARANCE,
                            PrimaryWidgetAppearance.PROGRESS_SPINNER);
                });

        assertIsLoading(true);
    }

    /** Changing PRIMARY_WIDGET_APPEARANCE to BUTTON_IF_TEXT_IS_SET should show the text. */
    @Test
    @MediumTest
    public void testPrimaryWidgetAppearanceChangeFromProgressSpinnerToButton()
            throws ExecutionException {
        final AtomicBoolean called = new AtomicBoolean();
        var model =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            PropertyModel propertyModel =
                                    new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                            .with(
                                                    MessageBannerProperties.MESSAGE_IDENTIFIER,
                                                    MessageIdentifier.TEST_MESSAGE)
                                            .with(
                                                    MessageBannerProperties
                                                            .PRIMARY_WIDGET_APPEARANCE,
                                                    PrimaryWidgetAppearance.PROGRESS_SPINNER)
                                            .with(
                                                    MessageBannerProperties.PRIMARY_BUTTON_TEXT,
                                                    PRIMARY_BUTTON_TEXT)
                                            .with(
                                                    MessageBannerProperties
                                                            .PRIMARY_BUTTON_CLICK_LISTENER,
                                                    new View.OnClickListener() {
                                                        @Override
                                                        public void onClick(View v) {
                                                            called.set(true);
                                                        }
                                                    })
                                            .build();
                            PropertyModelChangeProcessor.create(
                                    propertyModel,
                                    mMessageBannerView,
                                    MessageBannerViewBinder::bind);
                            return propertyModel;
                        });
        assertIsLoading(true);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Change the PRIMARY_WIDGET_APPEARANCE to PROGRESS_SPINNER after the view has
                    // already been put together.
                    model.set(
                            MessageBannerProperties.PRIMARY_WIDGET_APPEARANCE,
                            PrimaryWidgetAppearance.BUTTON_IF_TEXT_IS_SET);
                });
        assertIsLoading(false);

        onView(withId(R.id.message_primary_button)).perform(click());
        Assert.assertTrue(called.get());
    }

    /**
     * Setting the PRIMARY_BUTTON_TEXT to a non-empty string should not override the
     * PROGRESS_SPINNER appearance, so the progress spinner should be shown.
     */
    @Test
    @MediumTest
    public void testPrimaryWidgetAppearanceProgressSpinnerWithNonEmptyButtonText() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(
                                            MessageBannerProperties.PRIMARY_WIDGET_APPEARANCE,
                                            PrimaryWidgetAppearance.PROGRESS_SPINNER)
                                    .with(
                                            MessageBannerProperties.PRIMARY_BUTTON_TEXT,
                                            PRIMARY_BUTTON_TEXT)
                                    .with(
                                            MessageBannerProperties.PRIMARY_BUTTON_CLICK_LISTENER,
                                            new View.OnClickListener() {
                                                @Override
                                                public void onClick(View v) {
                                                    Assert.fail();
                                                }
                                            })
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                });
        assertIsLoading(true);
    }

    /**
     * With neither PRIMARY_WIDGET_APPEARANCE nor PRIMARY_BUTTON_TEXT set, no primary widget should
     * be visible, since PRIMARY_WIDGET_APPEARANCE should default to BUTTON_IF_TEXT_IS_SET.
     */
    @Test
    @MediumTest
    public void testPrimaryWidgetAppearanceUnsetWithUnsetText() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                });

        Assert.assertEquals(
                View.GONE,
                mMessageBannerView.findViewById(R.id.message_primary_button).getVisibility());
    }

    /**
     * When PRIMARY_WIDGET_APPEARANCE is left unset, it should default to BUTTON_IF_TEXT_IS_SET, so
     * setting PRIMARY_BUTTON_TEXT to a non-empty string should show the primary action button.
     */
    @Test
    @MediumTest
    public void testPrimaryWidgetAppearanceUnsetWithNonEmptyText() {
        final AtomicBoolean called = new AtomicBoolean();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(
                                            MessageBannerProperties.PRIMARY_BUTTON_TEXT,
                                            PRIMARY_BUTTON_TEXT)
                                    .with(
                                            MessageBannerProperties.PRIMARY_BUTTON_CLICK_LISTENER,
                                            new View.OnClickListener() {
                                                @Override
                                                public void onClick(View v) {
                                                    called.set(true);
                                                }
                                            })
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                });

        assertIsLoading(false);

        onView(withId(R.id.message_primary_button)).perform(click());
        Assert.assertTrue(called.get());
    }

    /**
     * Test the content description of secondary icon/button is correctly updated based on the given
     * title and its content description.
     */
    @Test
    @MediumTest
    public void testSecondaryIconContentDescription() {
        PropertyModel model =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(MessageBannerProperties.TITLE, "42")
                                    .build();
                        });
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModelChangeProcessor.create(
                            model, mMessageBannerView, MessageBannerViewBinder::bind);
                });
        Resources res = mMessageBannerView.getResources();
        ListMenuButton btn = mMessageBannerView.getSecondaryButtonForTesting();
        Assert.assertEquals(
                res.getString(R.string.message_more_options, "42"), btn.getContentDescription());

        ThreadUtils.runOnUiThreadBlocking(() -> model.set(MessageBannerProperties.TITLE, "41"));
        Assert.assertEquals(
                "Content description should be up-to-date after title is updated.",
                res.getString(R.string.message_more_options, "41"),
                btn.getContentDescription());

        ThreadUtils.runOnUiThreadBlocking(
                () -> model.set(MessageBannerProperties.TITLE_CONTENT_DESCRIPTION, "-42"));
        Assert.assertEquals(
                "Content description should be up-to-date if title content description is set.",
                res.getString(R.string.message_more_options, "-42"),
                btn.getContentDescription());

        ThreadUtils.runOnUiThreadBlocking(() -> model.set(MessageBannerProperties.TITLE, "40"));
        Assert.assertEquals(
                "Content description should be up-to-date if title content description is set.",
                res.getString(R.string.message_more_options, "-42"),
                btn.getContentDescription());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    model.set(
                            MessageBannerProperties.SECONDARY_ICON_CONTENT_DESCRIPTION,
                            "secondary icon content description");
                });
        Assert.assertEquals(
                "Content description should be up-to-date if secondary icon content description is"
                        + " set.",
                "secondary icon content description",
                btn.getContentDescription());

        ThreadUtils.runOnUiThreadBlocking(() -> model.set(MessageBannerProperties.TITLE, "39"));
        Assert.assertEquals(
                "Content description should be up-to-date if secondary icon content description is"
                        + " set.",
                "secondary icon content description",
                btn.getContentDescription());
    }

    /** Tests that requestFocus prioritizes primary button when it is visible. */
    @Test
    @MediumTest
    public void testRequestFocus_primaryButton() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(
                                            MessageBannerProperties.PRIMARY_WIDGET_APPEARANCE,
                                            PrimaryWidgetAppearance.BUTTON_IF_TEXT_IS_SET)
                                    .with(
                                            MessageBannerProperties.PRIMARY_BUTTON_TEXT,
                                            PRIMARY_BUTTON_TEXT)
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);

                    boolean focused = mMessageBannerView.requestFocus();
                    Assert.assertTrue("Focus should be handled.", focused);
                    Assert.assertTrue(
                            "Primary button should have focus.", mPrimaryButton.hasFocus());
                });
    }

    /** Tests that requestFocus prioritizes secondary button when primary button is not visible. */
    @Test
    @MediumTest
    public void testRequestFocus_secondaryButton() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(
                                            MessageBannerProperties.SECONDARY_ICON_RESOURCE_ID,
                                            android.R.drawable.ic_menu_add)
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);

                    View secondaryButton =
                            mMessageBannerView.findViewById(R.id.message_secondary_button);
                    boolean focused = mMessageBannerView.requestFocus();
                    Assert.assertTrue("Focus should be handled.", focused);
                    Assert.assertTrue(
                            "Secondary button should have focus.", secondaryButton.hasFocus());
                });
    }

    /** Tests that requestFocus focuses close button when action buttons are not visible. */
    @Test
    @MediumTest
    public void testRequestFocus_closeButton() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);

                    mMessageBannerView.enableCloseButton(true);
                    View closeButton = mMessageBannerView.findViewById(R.id.message_close_button);
                    closeButton.setVisibility(View.VISIBLE);

                    boolean focused = mMessageBannerView.requestFocus();
                    Assert.assertTrue("Focus should be handled.", focused);
                    Assert.assertTrue("Close button should have focus.", closeButton.hasFocus());
                });
    }

    /**
     * Tests that dispatchKeyEvent consumes and blocks non-system key events during the tap
     * protection period while allowing system key events to pass through.
     */
    @Test
    @MediumTest
    public void testDispatchKeyEvent_BlocksNonSystemKeysDuringTapProtection() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(MessageBannerProperties.TITLE, "test")
                                    .with(
                                            MessageBannerProperties
                                                    .IS_WITHIN_TAP_PROTECTION_PERIOD_SUPPLIER,
                                            () -> true)
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                });

        KeyEvent enterEvent = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ENTER);
        KeyEvent dpadCenterEvent = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_DPAD_CENTER);
        KeyEvent backEvent = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_BACK);

        boolean enterHandled =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mMessageBannerView.dispatchKeyEvent(enterEvent));
        boolean dpadCenterHandled =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mMessageBannerView.dispatchKeyEvent(dpadCenterEvent));
        boolean backHandled =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mMessageBannerView.dispatchKeyEvent(backEvent));

        Assert.assertTrue(
                "Enter key event should be consumed and blocked during tap protection.",
                enterHandled);
        Assert.assertTrue(
                "D-pad center key event should be consumed and blocked during tap protection.",
                dpadCenterHandled);
        Assert.assertFalse(
                "System key (Back) should not be consumed by tap protection.", backHandled);
    }

    /**
     * Tests that dispatchKeyEvent allows key events to be dispatched normally after the tap
     * protection period expires.
     */
    @Test
    @MediumTest
    public void testDispatchKeyEvent_AllowsKeysAfterTapProtectionExpires() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(MessageBannerProperties.TITLE, "test")
                                    .with(
                                            MessageBannerProperties
                                                    .IS_WITHIN_TAP_PROTECTION_PERIOD_SUPPLIER,
                                            () -> false)
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                });

        KeyEvent enterEvent = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ENTER);
        boolean enterHandled =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mMessageBannerView.dispatchKeyEvent(enterEvent));
        Assert.assertFalse(
                "Key event should not be unconditionally blocked after tap protection expires.",
                enterHandled);
    }

    /** Tests that primary button clicks are ignored during the tap protection period. */
    @Test
    @MediumTest
    public void testPrimaryButtonClick_BlockedDuringTapProtection() {
        final AtomicBoolean called = new AtomicBoolean();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(
                                            MessageBannerProperties.PRIMARY_WIDGET_APPEARANCE,
                                            PrimaryWidgetAppearance.BUTTON_IF_TEXT_IS_SET)
                                    .with(
                                            MessageBannerProperties.PRIMARY_BUTTON_TEXT,
                                            PRIMARY_BUTTON_TEXT)
                                    .with(
                                            MessageBannerProperties.PRIMARY_BUTTON_CLICK_LISTENER,
                                            (v) -> called.set(true))
                                    .with(
                                            MessageBannerProperties
                                                    .IS_WITHIN_TAP_PROTECTION_PERIOD_SUPPLIER,
                                            () -> true)
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                });

        ThreadUtils.runOnUiThreadBlocking(() -> mPrimaryButton.performClick());
        Assert.assertFalse(
                "Primary button click should be ignored during tap protection.", called.get());
    }

    /** Tests that secondary button clicks are ignored during the tap protection period. */
    @Test
    @MediumTest
    public void testSecondaryButtonClick_BlockedDuringTapProtection() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(
                                            MessageBannerProperties.SECONDARY_ICON_RESOURCE_ID,
                                            android.R.drawable.ic_menu_add)
                                    .with(
                                            MessageBannerProperties.ON_SECONDARY_BUTTON_CLICK,
                                            mSecondaryActionCallback)
                                    .with(
                                            MessageBannerProperties
                                                    .IS_WITHIN_TAP_PROTECTION_PERIOD_SUPPLIER,
                                            () -> true)
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                });

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mMessageBannerView
                                .findViewById(R.id.message_secondary_button)
                                .performClick());
        Mockito.verify(mSecondaryActionCallback, Mockito.never()).run();
    }

    /** Tests that close button clicks are ignored during the tap protection period. */
    @Test
    @MediumTest
    public void testCloseButtonClick_BlockedDuringTapProtection() {
        final AtomicBoolean called = new AtomicBoolean();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(
                                            MessageBannerProperties.CLOSE_BUTTON_CLICK_LISTENER,
                                            (v) -> called.set(true))
                                    .with(
                                            MessageBannerProperties
                                                    .IS_WITHIN_TAP_PROTECTION_PERIOD_SUPPLIER,
                                            () -> true)
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                });

        ThreadUtils.runOnUiThreadBlocking(
                () -> mMessageBannerView.findViewById(R.id.message_close_button).performClick());
        Assert.assertFalse(
                "Close button click should be ignored during tap protection.", called.get());
    }

    /**
     * Tests that all clickable elements across the entire MessageBannerView hierarchy are blocked
     * from executing click actions during the tap protection period.
     */
    @Test
    @MediumTest
    public void testAllClickableElements_BlockedDuringTapProtection() {
        final AtomicInteger clickCount = new AtomicInteger();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(MessageBannerProperties.TITLE, "test")
                                    .with(
                                            MessageBannerProperties.PRIMARY_WIDGET_APPEARANCE,
                                            PrimaryWidgetAppearance.BUTTON_IF_TEXT_IS_SET)
                                    .with(
                                            MessageBannerProperties.PRIMARY_BUTTON_TEXT,
                                            PRIMARY_BUTTON_TEXT)
                                    .with(
                                            MessageBannerProperties.PRIMARY_BUTTON_CLICK_LISTENER,
                                            (v) -> clickCount.incrementAndGet())
                                    .with(
                                            MessageBannerProperties.SECONDARY_ICON_RESOURCE_ID,
                                            android.R.drawable.ic_menu_add)
                                    .with(
                                            MessageBannerProperties.ON_SECONDARY_BUTTON_CLICK,
                                            clickCount::incrementAndGet)
                                    .with(MessageBannerProperties.ENABLE_CLOSE_BUTTON, true)
                                    .with(
                                            MessageBannerProperties.CLOSE_BUTTON_CLICK_LISTENER,
                                            (v) -> clickCount.incrementAndGet())
                                    .with(
                                            MessageBannerProperties
                                                    .IS_WITHIN_TAP_PROTECTION_PERIOD_SUPPLIER,
                                            () -> true)
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                });

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        assertNoClickListenersFiredDuringTapProtection(
                                mMessageBannerView, clickCount));
    }

    /**
     * Tests that mutating a tap-protection-resetting property dismisses an open single-item
     * secondary menu, while mutating a non-resetting property keeps it open.
     */
    @Test
    @MediumTest
    public void testResettingPropertyMutationDismissesOpenSecondaryMenu() {
        PopupMenuShownListener listener = Mockito.mock(PopupMenuShownListener.class);
        PropertyModel model =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            PropertyModel propertyModel =
                                    new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                            .with(
                                                    MessageBannerProperties.MESSAGE_IDENTIFIER,
                                                    MessageIdentifier.TEST_MESSAGE)
                                            .with(
                                                    MessageBannerProperties
                                                            .SECONDARY_ICON_RESOURCE_ID,
                                                    android.R.drawable.ic_menu_add)
                                            .with(
                                                    MessageBannerProperties
                                                            .SECONDARY_BUTTON_MENU_TEXT,
                                                    SECONDARY_BUTTON_MENU_TEXT)
                                            .with(
                                                    MessageBannerProperties
                                                            .ON_SECONDARY_BUTTON_CLICK,
                                                    mSecondaryActionCallback)
                                            .build();
                            PropertyModelChangeProcessor.create(
                                    propertyModel,
                                    mMessageBannerView,
                                    MessageBannerViewBinder::bind);
                            mMessageBannerView.setPopupMenuShownListener(listener);
                            return propertyModel;
                        });

        // Open the single-item secondary menu and verify that the shown listener fires.
        ThreadUtils.runOnUiThreadBlocking(
                () -> mMessageBannerView.getSecondaryButtonForTesting().performClick());
        Mockito.verify(listener).onPopupMenuShown();

        // Mutate a tap-protection-resetting property and verify that the open menu is dismissed.
        ThreadUtils.runOnUiThreadBlocking(
                () -> model.set(MessageBannerProperties.DESCRIPTION, "Updated description"));
        Mockito.verify(listener).onPopupMenuDismissed();

        // Reopen the secondary menu and mutate a non-resetting property to verify that the menu
        // remains open.
        ThreadUtils.runOnUiThreadBlocking(
                () -> mMessageBannerView.getSecondaryButtonForTesting().performClick());
        Mockito.verify(listener, Mockito.times(2)).onPopupMenuShown();
        ThreadUtils.runOnUiThreadBlocking(() -> model.set(MessageBannerProperties.ELEVATION, 1f));
        Mockito.verify(listener).onPopupMenuDismissed();
        ThreadUtils.runOnUiThreadBlocking(() -> mMessageBannerView.dismissSecondaryMenuIfShown());
    }

    /**
     * Tests that mutating a tap-protection-resetting property dismisses an open secondary menu
     * backed by a custom {@link ListMenuDelegate}.
     */
    @Test
    @MediumTest
    public void testResettingPropertyMutationDismissesOpenCustomSecondaryMenu() {
        PopupMenuShownListener listener = Mockito.mock(PopupMenuShownListener.class);
        PropertyModel model =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            MVCListAdapter.ModelList menuItems = new MVCListAdapter.ModelList();
                            menuItems.add(
                                    new ListItemBuilder()
                                            .withTitle(SECONDARY_BUTTON_MENU_TEXT)
                                            .build());
                            BasicListMenu listMenu =
                                    BrowserUiListMenuUtils.getBasicListMenu(
                                            sActivity,
                                            menuItems,
                                            (PropertyModel menuItem, View view) -> {});
                            PropertyModel propertyModel =
                                    new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                            .with(
                                                    MessageBannerProperties.MESSAGE_IDENTIFIER,
                                                    MessageIdentifier.TEST_MESSAGE)
                                            .with(
                                                    MessageBannerProperties
                                                            .SECONDARY_ICON_RESOURCE_ID,
                                                    android.R.drawable.ic_menu_add)
                                            .with(
                                                    MessageBannerProperties
                                                            .SECONDARY_MENU_BUTTON_DELEGATE,
                                                    new ListMenuDelegate() {
                                                        @Override
                                                        public ListMenu getListMenu() {
                                                            return listMenu;
                                                        }
                                                    })
                                            .build();
                            PropertyModelChangeProcessor.create(
                                    propertyModel,
                                    mMessageBannerView,
                                    MessageBannerViewBinder::bind);
                            mMessageBannerView.setPopupMenuShownListener(listener);
                            return propertyModel;
                        });

        // Open the custom secondary menu and verify that the shown listener fires.
        ThreadUtils.runOnUiThreadBlocking(
                () -> mMessageBannerView.getSecondaryButtonForTesting().performClick());
        Mockito.verify(listener).onPopupMenuShown();

        // Mutate TITLE and verify that the open custom secondary menu is dismissed.
        ThreadUtils.runOnUiThreadBlocking(
                () -> model.set(MessageBannerProperties.TITLE, "Updated title"));
        Mockito.verify(listener).onPopupMenuDismissed();
    }

    /**
     * Tests that selecting an item in the single-item secondary menu is ignored during the tap
     * protection period and invokes the secondary action callback once tap protection expires.
     */
    @Test
    @MediumTest
    public void testSecondaryMenuItemSelectionBlockedDuringTapProtection() {
        AtomicBoolean isProtected = new AtomicBoolean();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(
                                            MessageBannerProperties.SECONDARY_ICON_RESOURCE_ID,
                                            android.R.drawable.ic_menu_add)
                                    .with(
                                            MessageBannerProperties.SECONDARY_BUTTON_MENU_TEXT,
                                            SECONDARY_BUTTON_MENU_TEXT)
                                    .with(
                                            MessageBannerProperties.ON_SECONDARY_BUTTON_CLICK,
                                            mSecondaryActionCallback)
                                    .with(
                                            MessageBannerProperties
                                                    .IS_WITHIN_TAP_PROTECTION_PERIOD_SUPPLIER,
                                            isProtected::get)
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                });

        // Open the secondary menu while tap protection is inactive, then activate tap protection
        // before selecting the menu item and verify that the menu dismisses without running the
        // callback.
        ThreadUtils.runOnUiThreadBlocking(
                () -> mMessageBannerView.getSecondaryButtonForTesting().performClick());
        isProtected.set(true);
        clickSecondaryMenuItem();
        Mockito.verify(mSecondaryActionCallback, Mockito.never()).run();

        // Deactivate tap protection, reopen the menu, select the item, and verify that the callback
        // runs.
        isProtected.set(false);
        ThreadUtils.runOnUiThreadBlocking(
                () -> mMessageBannerView.getSecondaryButtonForTesting().performClick());
        clickSecondaryMenuItem();
        Mockito.verify(mSecondaryActionCallback).run();
    }

    /**
     * Tests that clicking the secondary button remains blocked during tap protection even after the
     * secondary menu has been shown and dismissed once.
     */
    @Test
    @MediumTest
    public void testSecondaryButtonClickBlockedDuringTapProtectionAfterMenuWasShown() {
        AtomicBoolean isProtected = new AtomicBoolean();
        PopupMenuShownListener listener = Mockito.mock(PopupMenuShownListener.class);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(
                                            MessageBannerProperties.SECONDARY_ICON_RESOURCE_ID,
                                            android.R.drawable.ic_menu_add)
                                    .with(
                                            MessageBannerProperties.SECONDARY_BUTTON_MENU_TEXT,
                                            SECONDARY_BUTTON_MENU_TEXT)
                                    .with(
                                            MessageBannerProperties.ON_SECONDARY_BUTTON_CLICK,
                                            mSecondaryActionCallback)
                                    .with(
                                            MessageBannerProperties
                                                    .IS_WITHIN_TAP_PROTECTION_PERIOD_SUPPLIER,
                                            isProtected::get)
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                    mMessageBannerView.setPopupMenuShownListener(listener);
                });

        // Open and dismiss the secondary menu once while tap protection is inactive.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mMessageBannerView.getSecondaryButtonForTesting().performClick();
                    mMessageBannerView.dismissSecondaryMenuIfShown();
                });
        Mockito.verify(listener).onPopupMenuShown();

        // Activate tap protection and verify that clicking the secondary button does not reopen
        // the menu or invoke the callback.
        isProtected.set(true);
        ThreadUtils.runOnUiThreadBlocking(
                () -> mMessageBannerView.getSecondaryButtonForTesting().performClick());
        Mockito.verify(listener).onPopupMenuShown();
        Mockito.verify(mSecondaryActionCallback, Mockito.never()).run();

        // Deactivate tap protection and verify that clicking the secondary button opens the menu
        // again.
        isProtected.set(false);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mMessageBannerView.getSecondaryButtonForTesting().performClick();
                    mMessageBannerView.dismissSecondaryMenuIfShown();
                });
        Mockito.verify(listener, Mockito.times(2)).onPopupMenuShown();
    }

    /**
     * Tests that replacing the {@link PopupMenuShownListener} unregisters the previous listener so
     * subsequent menu show and dismiss events only notify the new listener.
     */
    @Test
    @MediumTest
    public void testPopupMenuShownListenerReplacementUnregistersPreviousListener() {
        PopupMenuShownListener firstListener = Mockito.mock(PopupMenuShownListener.class);
        PopupMenuShownListener secondListener = Mockito.mock(PopupMenuShownListener.class);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(
                                            MessageBannerProperties.SECONDARY_ICON_RESOURCE_ID,
                                            android.R.drawable.ic_menu_add)
                                    .with(
                                            MessageBannerProperties.SECONDARY_BUTTON_MENU_TEXT,
                                            SECONDARY_BUTTON_MENU_TEXT)
                                    .with(
                                            MessageBannerProperties.ON_SECONDARY_BUTTON_CLICK,
                                            mSecondaryActionCallback)
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);
                    mMessageBannerView.setPopupMenuShownListener(firstListener);
                });

        // Open and dismiss the menu with the first listener installed.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mMessageBannerView.getSecondaryButtonForTesting().performClick();
                    mMessageBannerView.dismissSecondaryMenuIfShown();
                });
        Mockito.verify(firstListener).onPopupMenuShown();
        Mockito.verify(firstListener).onPopupMenuDismissed();

        // Replace with the second listener, open and dismiss the menu again, and verify that only
        // the second listener receives the new events.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mMessageBannerView.setPopupMenuShownListener(secondListener);
                    mMessageBannerView.getSecondaryButtonForTesting().performClick();
                    mMessageBannerView.dismissSecondaryMenuIfShown();
                });
        Mockito.verify(firstListener).onPopupMenuShown();
        Mockito.verify(firstListener).onPopupMenuDismissed();
        Mockito.verify(secondListener).onPopupMenuShown();
        Mockito.verify(secondListener).onPopupMenuDismissed();
    }

    @Test
    @MediumTest
    public void testDefaultIconTintWhenUnsetWithIconResourceId() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(
                                            MessageBannerProperties.ICON_RESOURCE_ID,
                                            android.R.drawable.ic_menu_add)
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);

                    ImageView iconView = mMessageBannerView.findViewById(R.id.message_icon);
                    ColorStateList tint = iconView.getImageTintList();
                    Assert.assertNotNull(tint);
                    Assert.assertEquals(
                            sActivity
                                    .getColorStateList(R.color.default_icon_color_accent1_tint_list)
                                    .getDefaultColor(),
                            tint.getDefaultColor());
                });
    }

    @Test
    @MediumTest
    public void testDefaultIconTintWhenUnsetWithIconDrawable() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(
                                            MessageBannerProperties.ICON,
                                            new ColorDrawable(Color.GREEN))
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);

                    ImageView iconView = mMessageBannerView.findViewById(R.id.message_icon);
                    ColorStateList tint = iconView.getImageTintList();
                    Assert.assertNotNull(tint);
                    Assert.assertEquals(
                            sActivity
                                    .getColorStateList(R.color.default_icon_color_accent1_tint_list)
                                    .getDefaultColor(),
                            tint.getDefaultColor());
                });
    }

    @Test
    @MediumTest
    public void testTintNonePreservesDrawableTint_IconBeforeTint() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TintTrackingDrawable drawable = new TintTrackingDrawable();
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(MessageBannerProperties.ICON, drawable)
                                    .with(
                                            MessageBannerProperties.ICON_TINT_COLOR,
                                            MessageBannerProperties.TINT_NONE)
                                    .build();

                    MessageBannerViewBinder.bind(
                            propertyModel, mMessageBannerView, MessageBannerProperties.ICON);
                    MessageBannerViewBinder.bind(
                            propertyModel,
                            mMessageBannerView,
                            MessageBannerProperties.ICON_TINT_COLOR);

                    ImageView iconView = mMessageBannerView.findViewById(R.id.message_icon);
                    Assert.assertNull(iconView.getImageTintList());
                    Assert.assertFalse(drawable.mSetTintListCalled);
                });
    }

    @Test
    @MediumTest
    public void testTintNonePreservesDrawableTint_TintBeforeIcon() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TintTrackingDrawable drawable = new TintTrackingDrawable();
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(MessageBannerProperties.ICON, drawable)
                                    .with(
                                            MessageBannerProperties.ICON_TINT_COLOR,
                                            MessageBannerProperties.TINT_NONE)
                                    .build();

                    MessageBannerViewBinder.bind(
                            propertyModel,
                            mMessageBannerView,
                            MessageBannerProperties.ICON_TINT_COLOR);
                    MessageBannerViewBinder.bind(
                            propertyModel, mMessageBannerView, MessageBannerProperties.ICON);

                    ImageView iconView = mMessageBannerView.findViewById(R.id.message_icon);
                    Assert.assertNull(iconView.getImageTintList());
                    Assert.assertFalse(drawable.mSetTintListCalled);
                });
    }

    @Test
    @MediumTest
    public void testExplicitIconTintAndDynamicToggleToTintNone() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel propertyModel =
                            new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                                    .with(
                                            MessageBannerProperties.MESSAGE_IDENTIFIER,
                                            MessageIdentifier.TEST_MESSAGE)
                                    .with(
                                            MessageBannerProperties.ICON,
                                            new ColorDrawable(Color.GREEN))
                                    .with(MessageBannerProperties.ICON_TINT_COLOR, Color.RED)
                                    .build();
                    PropertyModelChangeProcessor.create(
                            propertyModel, mMessageBannerView, MessageBannerViewBinder::bind);

                    ImageView iconView = mMessageBannerView.findViewById(R.id.message_icon);
                    ColorStateList redTint = iconView.getImageTintList();
                    Assert.assertNotNull(redTint);
                    Assert.assertEquals(Color.RED, redTint.getDefaultColor());

                    propertyModel.set(
                            MessageBannerProperties.ICON_TINT_COLOR,
                            MessageBannerProperties.TINT_NONE);
                    Assert.assertNull(iconView.getImageTintList());

                    propertyModel.set(MessageBannerProperties.ICON_TINT_COLOR, Color.BLUE);
                    ColorStateList blueTint = iconView.getImageTintList();
                    Assert.assertNotNull(blueTint);
                    Assert.assertEquals(Color.BLUE, blueTint.getDefaultColor());
                });
    }

    private static class TintTrackingDrawable extends ColorDrawable {
        boolean mSetTintListCalled;

        TintTrackingDrawable() {
            super(Color.GREEN);
        }

        @Override
        public void setTintList(ColorStateList tint) {
            mSetTintListCalled = true;
            super.setTintList(tint);
        }
    }

    private void assertNoClickListenersFiredDuringTapProtection(
            View root, AtomicInteger clickCount) {
        if (root.hasOnClickListeners()) {
            root.performClick();
            Assert.assertEquals(
                    "Click on view with id "
                            + root.getId()
                            + " should be blocked during tap protection.",
                    0,
                    clickCount.get());
        }
        if (root instanceof ViewGroup group) {
            for (int i = 0; i < group.getChildCount(); i++) {
                assertNoClickListenersFiredDuringTapProtection(group.getChildAt(i), clickCount);
            }
        }
    }

    private void clickSecondaryMenuItem() {
        ListMenuButton secondaryButton = mMessageBannerView.getSecondaryButtonForTesting();
        CriteriaHelper.pollUiThread(
                () -> {
                    if (!secondaryButton.getHost().isMenuShowing()) return false;
                    AnchoredPopupWindow popup =
                            secondaryButton
                                    .getHost()
                                    .getHierarchicalMenuController()
                                    .getFlyoutController()
                                    .getMainPopup();
                    View contentView = popup.getContentView();
                    if (contentView == null) return false;
                    ListView listView = contentView.findViewById(R.id.menu_list);
                    return listView != null && listView.getChildCount() > 0;
                },
                "Timed out waiting for secondary menu item to be laid out.");
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    View contentView =
                            secondaryButton
                                    .getHost()
                                    .getHierarchicalMenuController()
                                    .getFlyoutController()
                                    .getMainPopup()
                                    .getContentView();
                    Assert.assertNotNull(contentView);
                    ListView listView = contentView.findViewById(R.id.menu_list);
                    Assert.assertTrue(listView.getChildCount() > 0);
                    Assert.assertTrue(listView.getChildAt(0).performClick());
                    Assert.assertFalse(secondaryButton.getHost().isMenuShowing());
                });
    }

    private void assertIsLoading(boolean isLoading) {
        Assert.assertEquals(isLoading ? View.GONE : View.VISIBLE, mPrimaryButton.getVisibility());
        Assert.assertEquals(isLoading ? View.VISIBLE : View.GONE, mLoadingSpinner.getVisibility());
    }
}
